#include "Engine/Render/EnvironmentLighting.h"

#include <array>
#include <cstring>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/ResourceStateTracker.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Render/AtmosphereTables.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/SkyPass.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/FileRead.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"
#include "ThirdParty/DirectX-Headers/include/directx/d3dx12.h"

namespace Engine {
    namespace {
        constexpr UINT kParameterSky = 0;   ///< b7 の空の値（ルート CBV。SkyCB。描画と同じ番号）
        constexpr UINT kParameterBuild = 1; ///< b12 の作る側の定数（ルート CBV。EnvironmentBuildCB）
        constexpr UINT kParameterCount = 2;
        constexpr UINT kBuildRegister = 12;     ///< EnvironmentBuild.hlsli の EnvironmentBuildBuffer の b の番号（描画の b0〜b10、AO の b11 と重ならない）
        constexpr UINT kPrefilterGroupSize = 8; ///< EnvironmentPrefilterCS の [numthreads(8, 8, 1)]
    } // namespace

    EnvironmentLighting::~EnvironmentLighting() { Finalize(); }

    bool EnvironmentLighting::Initialize(GraphicsDevice& device, const std::filesystem::path& shaderDirectory) {
        if (m_device != nullptr) {
            return true; // 初期化済み（作り直すときは、Finalize してから呼ぶ。CPP-VOC-004）
        }
        m_device = &device;
        m_builtSky = std::make_unique<SkyCB>();
        if (!m_map.Create(device) || !CreateRootSignature() ||
            !CreatePipelineState(shaderDirectory, "EnvironmentPrefilterCS.cso", L"PSO EnvironmentPrefilterCS", m_prefilterPipelineState) ||
            !CreatePipelineState(shaderDirectory, "EnvironmentHarmonicsCS.cso", L"PSO EnvironmentHarmonicsCS", m_harmonicsPipelineState)) {
            Finalize(); // 作った物を片付ける（CPP-ERR-003）
            return false;
        }
        return true;
    }

    void EnvironmentLighting::Finalize() {
        if (m_device == nullptr) {
            return;
        }
        m_map.Destroy();
        if (m_prefilterPipelineState != nullptr) {
            m_device->ReleaseLater(std::move(m_prefilterPipelineState));
        }
        if (m_harmonicsPipelineState != nullptr) {
            m_device->ReleaseLater(std::move(m_harmonicsPipelineState));
        }
        if (m_rootSignature != nullptr) {
            m_device->ReleaseLater(std::move(m_rootSignature));
        }
        m_builtSky.reset();
        m_isBuilt = false;
        m_device = nullptr;
    }

    bool EnvironmentLighting::IsRequested(const SkySettings& sky) { return sky.m_isEnabled && sky.m_isEnvironmentLightingEnabled && sky.m_environmentIntensity > 0.0f; }

    bool EnvironmentLighting::ShouldBuild(const SkySettings& sky, const LightData& light, const AtmosphereTables& atmosphere, double nowSeconds) const {
        if (m_device == nullptr || !IsRequested(sky)) {
            return false;
        }
        if (!m_isBuilt) {
            return true;
        }
        SkyCB constants;
        MakeSkyEnvironmentConstants(sky, light, constants);
        atmosphere.ApplyToSkyConstants(sky, light, constants);
        if (IsSameSkyEnvironment(constants, *m_builtSky)) {
            return false;
        }
        // 大気の表を読む空なら、前に作ってから間隔がたつまで待たせる（カメラの高さや太陽が動き続けても、作り直しは間隔に 1 回。時刻が戻ったときは待たせない。off は今までどおり）
        const double elapsedSeconds = nowSeconds - m_builtSeconds;
        return !(AtmosphereTables::IsRequested(sky) && elapsedSeconds >= 0.0 && elapsedSeconds < kRebuildIntervalSeconds);
    }

    bool EnvironmentLighting::Build(ID3D12GraphicsCommandList* commandList, ResourceStateTracker& tracker, const SkySettings& sky, const LightData& light, const AtmosphereTables& atmosphere, double nowSeconds) {
        ENGINE_ASSERT(m_device != nullptr, "EnvironmentLighting::Build is called before Initialize.");
        if (m_device == nullptr) {
            return false;
        }
        // 空の値（逆行列は使わない。空の式は向きだけを読む）と、ミップごとの定数 7 つと球面調和の 1 つを、先に全部切り出す（どれかが足りなければ、何も記録しない）
        SkyCB skyConstants;
        MakeSkyEnvironmentConstants(sky, light, skyConstants);
        atmosphere.ApplyToSkyConstants(sky, light, skyConstants); // 環境の光も空と同じ表を読む（9e2w の a③）
        UploadRing& ring = m_device->GetUploadRing();
        const std::optional<UploadAllocation> skyAllocation = ring.TryAllocate(sizeof(SkyCB));
        if (!skyAllocation) {
            return false; // リングが溢れた（Error は UploadRing が出す）。前に作った物（あれば）を使う
        }
        std::memcpy(skyAllocation->m_cpu, &skyConstants, sizeof(skyConstants));
        std::array<D3D12_GPU_VIRTUAL_ADDRESS, EnvironmentMap::kMipCount + 1> buildAddresses{};
        for (std::uint32_t index = 0; index <= EnvironmentMap::kMipCount; ++index) {
            const std::optional<UploadAllocation> allocation = ring.TryAllocate(sizeof(EnvironmentBuildCB));
            if (!allocation) {
                return false;
            }
            EnvironmentBuildCB constants;
            if (index < EnvironmentMap::kMipCount) {
                constants.g_environmentOutputIndex = m_map.GetCubeMipUavIndex(index);
                constants.g_environmentOutputSize = EnvironmentMap::kCubeSize >> index;
                constants.g_environmentRoughness = static_cast<float>(index) / kMaxMipLevel;
                constants.g_environmentSampleCount = kPrefilterSampleCounts[index];
            }
            else {
                constants.g_environmentOutputIndex = m_map.GetHarmonicsUavIndex();
            }
            std::memcpy(allocation->m_cpu, &constants, sizeof(constants));
            buildAddresses[index] = allocation->m_gpu;
        }
        // 書く状態へ（前のフレームで読んだ後。同じキューなので、遷移が読み終わりを待つ）
        tracker.Transition(m_map.GetCube(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        tracker.Transition(m_map.GetHarmonics(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        tracker.Flush(commandList);
        commandList->SetComputeRootSignature(m_rootSignature.Get());
        commandList->SetComputeRootConstantBufferView(kParameterSky, skyAllocation->m_gpu);
        // 流す順は、1 スレッドが長く順に計算する物（球面調和、画素の少ないミップ）を先に、画素の多いミップ（ミップ 1、ミップ 0）を後にする。
        // 書く先がどれも違い、互いを読まないので、間に UAV のバリアは要らず、Dispatch は重なって走る。長い物を先に始めると、内蔵の Intel で
        // 全体が 0.29 ms から 0.23 ms になった（ミップ 0 から順に流し、球面調和を最後に流す形との比べ。9e1c の c③ で測った。FW12-GPU-011）
        // 球面調和（1 つの組の 144 スレッド。係数 9 × 16）
        commandList->SetPipelineState(m_harmonicsPipelineState.Get());
        commandList->SetComputeRootConstantBufferView(kParameterBuild, buildAddresses[EnvironmentMap::kMipCount]);
        commandList->Dispatch(1, 1, 1);
        // キューブのミップごと（一番小さいミップから。Z が面）
        commandList->SetPipelineState(m_prefilterPipelineState.Get());
        for (std::uint32_t index = 0; index < EnvironmentMap::kMipCount; ++index) {
            const std::uint32_t mip = EnvironmentMap::kMipCount - 1 - index;
            const std::uint32_t size = EnvironmentMap::kCubeSize >> mip;
            const std::uint32_t groups = (size + kPrefilterGroupSize - 1) / kPrefilterGroupSize;
            commandList->SetComputeRootConstantBufferView(kParameterBuild, buildAddresses[mip]);
            commandList->Dispatch(groups, groups, EnvironmentMap::kFaceCount);
        }
        // 読む状態へ（書き終わりを待つ遷移。影と場面の束のピクセルシェーダーと、Debug のパストレースの計算シェーダー（PT3）が読むので、両方の読み）
        constexpr D3D12_RESOURCE_STATES kReadState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        tracker.Transition(m_map.GetCube(), kReadState);
        tracker.Transition(m_map.GetHarmonics(), kReadState);
        tracker.Flush(commandList);
        *m_builtSky = skyConstants;
        m_builtSeconds = nowSeconds;
        m_isBuilt = true;
#if ENGINE_DEBUG_TOOLS
        ++m_buildCount;
#endif
        return true;
    }

    bool EnvironmentLighting::CreateRootSignature() {
        // ルート CBV 2 本（b7 の空の値と b12 の作る側の定数）だけ。書く先の UAV は Bindless で引くので、記述子テーブルは置かない（旗が要る。AO と同じ）
        std::array<CD3DX12_ROOT_PARAMETER1, kParameterCount> parameters{};
        parameters[kParameterSky].InitAsConstantBufferView(kSkyBufferSlot);
        parameters[kParameterBuild].InitAsConstantBufferView(kBuildRegister);
        CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC desc{};
        desc.Init_1_1(kParameterCount, parameters.data(), 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED);
        Microsoft::WRL::ComPtr<ID3DBlob> blob;
        Microsoft::WRL::ComPtr<ID3DBlob> error;
        HRESULT result = D3DX12SerializeVersionedRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1_1, blob.GetAddressOf(), error.GetAddressOf());
        if (FAILED(result)) {
            const std::string reason = error ? std::string(static_cast<const char*>(error->GetBufferPointer()), error->GetBufferSize()) : std::string();
            ENGINE_LOG_ERROR(std::format("failed: D3DX12SerializeVersionedRootSignature for environment lighting (hr=0x{:08X}). {}", static_cast<unsigned int>(result), reason));
            return false;
        }
        result = m_device->GetDevice()->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(m_rootSignature.GetAddressOf()));
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateRootSignature for environment lighting (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            return false;
        }
        (void)m_rootSignature->SetName(L"EnvironmentLightingRootSignature");
        return true;
    }

    bool EnvironmentLighting::CreatePipelineState(
        const std::filesystem::path& shaderDirectory, const char* fileName, const wchar_t* name, Microsoft::WRL::ComPtr<ID3D12PipelineState>& outState
    ) {
        const std::filesystem::path path = shaderDirectory / fileName;
        const std::optional<std::string> code = TryReadFile(path);
        if (!code) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the environment lighting compute shader ({}).", PathToUtf8(path)));
            return false;
        }
        D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline{};
        pipeline.pRootSignature = m_rootSignature.Get();
        pipeline.CS = { code->data(), code->size() };
        const HRESULT result = m_device->GetDevice()->CreateComputePipelineState(&pipeline, IID_PPV_ARGS(outState.GetAddressOf()));
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateComputePipelineState for {} (hr=0x{:08X}).", PathToUtf8(path), static_cast<unsigned int>(result)));
            return false;
        }
        (void)outState->SetName(name);
        return true;
    }
} // namespace Engine
