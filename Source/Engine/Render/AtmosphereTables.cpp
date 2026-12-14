#include "Engine/Render/AtmosphereTables.h"

#include <cmath>
#include <cstring>
#include <format>
#include <optional>
#include <string>
#include <utility>

#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/ResourceStateTracker.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/SkyPass.h"
#include "Engine/Utility/FileRead.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"
#include "ThirdParty/DirectX-Headers/include/directx/d3dx12.h"

namespace Engine {
    namespace {
        constexpr UINT kParameterBuild = 0;       ///< b13 の定数（ルート CBV。AtmosphereBuildCB）
        constexpr UINT kParameterCount = 1;
        constexpr std::uint32_t kTableGroupSize = 8; ///< 2D の表の [numthreads(8, 8, 1)]
        constexpr std::uint32_t kHazeGroupSize = 4;  ///< 霞の [numthreads(4, 4, 1)]
        /// @brief 表を読む状態（空のピクセルシェーダーと、環境の光の計算シェーダーの両方が読む）。
        constexpr D3D12_RESOURCE_STATES kReadState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        constexpr std::size_t kMaxDispatchCount = 5;
        static_assert(sizeof(Matrix) == sizeof(std::array<float, 16>));

        [[nodiscard]] std::uint32_t GetGroupCount(std::uint32_t size, std::uint32_t groupSize) { return (size + groupSize - 1) / groupSize; }

        [[nodiscard]] std::unique_ptr<ComputeTexture> CreateTable(GraphicsDevice& device, ComputeTextureDimension dimension, std::uint32_t width, std::uint32_t height, std::uint32_t depth, const wchar_t* name) {
            ComputeTextureDesc desc;
            desc.m_dimension = dimension;
            desc.m_format = ComputeTextureFormat::R16G16B16A16Float;
            desc.m_width = width;
            desc.m_height = height;
            desc.m_depth = depth;
            desc.m_name = name;
            return ComputeTexture::Create(device, desc);
        }
    } // namespace

    AtmosphereTables::~AtmosphereTables() { Finalize(); }

    void AtmosphereTables::Initialize(GraphicsDevice& device, const std::filesystem::path& shaderDirectory) {
        m_device = &device;
        m_shaderDirectory = shaderDirectory;
    }

    void AtmosphereTables::Finalize() {
        if (m_device == nullptr) {
            return;
        }
        m_moonSkyView.reset();
        m_cloudNoise.reset();
        m_hazeTransmittance.reset();
        m_haze.reset();
        m_skyView.reset();
        m_multiScatter.reset();
        m_transmittance.reset();
        const auto releaseState = [this](Microsoft::WRL::ComPtr<ID3D12PipelineState>& state) {
            if (state != nullptr) {
                m_device->ReleaseLater(std::move(state));
            }
        };
        releaseState(m_cloudNoiseState);
        releaseState(m_hazeState);
        releaseState(m_skyViewState);
        releaseState(m_multiScatterState);
        releaseState(m_transmittanceState);
        if (m_rootSignature != nullptr) {
            m_device->ReleaseLater(std::move(m_rootSignature));
        }
        m_isCreated = false;
        m_hasCreateFailed = false;
        m_isBuilt = false;
        m_isHazeBuilt = false;
        m_hasMoonCreateFailed = false;
        m_isMoonBuilt = false;
        m_hasCloudCreateFailed = false;
        m_isCloudNoiseBuilt = false;
        m_device = nullptr;
    }

    void AtmosphereTables::EnsureCreated(const SkySettings& sky) {
        if (m_device == nullptr || !IsRequested(sky)) {
            return;
        }
        if (!m_isCreated && !m_hasCreateFailed) {
            if (Create()) {
                m_isCreated = true;
            }
            else {
                // 作りかけを手放して、空を黒のまま動く（Error は作る所が出してある）
                m_hasCreateFailed = true;
                m_hazeTransmittance.reset();
                m_haze.reset();
                m_skyView.reset();
                m_multiScatter.reset();
                m_transmittance.reset();
            }
        }
        // 月の表は、月が on になって初めて作る（a④。月を使わない場面では増やさない）
        if (m_isCreated && m_moonSkyView == nullptr && !m_hasMoonCreateFailed && IsSkyMoonRequested(sky)) {
            m_moonSkyView = CreateTable(*m_device, ComputeTextureDimension::Texture2D, kSkyViewWidth, kSkyViewHeight, 1, L"AtmosphereMoonSkyView");
            m_hasMoonCreateFailed = m_moonSkyView == nullptr;
        }
        // 雲の模様の絵は、雲の量が初めて 0 より大きくなって作る（b①。雲を使わない場面では資源も PSO も増やさない）
        if (m_isCreated && m_cloudNoise == nullptr && !m_hasCloudCreateFailed && IsCloudRequested(sky)) {
            ComputeTextureDesc desc;
            desc.m_dimension = ComputeTextureDimension::Texture2D;
            desc.m_format = ComputeTextureFormat::R8G8Unorm;
            desc.m_width = kCloudNoiseSize;
            desc.m_height = kCloudNoiseSize;
            desc.m_depth = 1;
            desc.m_name = L"CloudNoise";
            m_cloudNoise = ComputeTexture::Create(*m_device, desc);
            if (m_cloudNoise == nullptr || !CreatePipelineState("CloudNoiseCS.cso", L"PSO CloudNoiseCS", m_cloudNoiseState)) {
                m_cloudNoise.reset(); // Error は作る所が出してある
                m_hasCloudCreateFailed = true;
            }
        }
    }

    bool AtmosphereTables::Create() {
        m_transmittance = CreateTable(*m_device, ComputeTextureDimension::Texture2D, kTransmittanceWidth, kTransmittanceHeight, 1, L"AtmosphereTransmittance");
        m_multiScatter = CreateTable(*m_device, ComputeTextureDimension::Texture2D, kMultiScatterSize, kMultiScatterSize, 1, L"AtmosphereMultiScatter");
        m_skyView = CreateTable(*m_device, ComputeTextureDimension::Texture2D, kSkyViewWidth, kSkyViewHeight, 1, L"AtmosphereSkyView");
        m_haze = CreateTable(*m_device, ComputeTextureDimension::Texture3D, kHazeSize, kHazeSize, kHazeSize, L"AtmosphereHaze");
        m_hazeTransmittance = CreateTable(*m_device, ComputeTextureDimension::Texture3D, kHazeSize, kHazeSize, kHazeSize, L"AtmosphereHazeTransmittance");
        return m_transmittance != nullptr && m_multiScatter != nullptr && m_skyView != nullptr && m_haze != nullptr && m_hazeTransmittance != nullptr && CreateRootSignature() &&
            CreatePipelineState("AtmosphereTransmittanceCS.cso", L"PSO AtmosphereTransmittanceCS", m_transmittanceState) &&
            CreatePipelineState("AtmosphereMultiScatterCS.cso", L"PSO AtmosphereMultiScatterCS", m_multiScatterState) &&
            CreatePipelineState("AtmosphereSkyViewCS.cso", L"PSO AtmosphereSkyViewCS", m_skyViewState) &&
            CreatePipelineState("AtmosphereHazeCS.cso", L"PSO AtmosphereHazeCS", m_hazeState);
    }

    void AtmosphereTables::Update(ID3D12GraphicsCommandList* commandList, ResourceStateTracker& tracker, const RenderView& view, const LightData& light) {
        if (!m_isCreated || !IsRequested(view.m_sky)) {
            return;
        }
        if (IsCloudRequested(view.m_sky)) {
            BuildCloudNoise(commandList, tracker);
        }
        const AtmosphereParameters parameters = MakeAtmosphereParameters(view.m_sky);
        const Vector3 sunDirection = ResolveSkySunDirection(view.m_sky, light);
        Matrix inverseViewProjection;
        const bool hasView = TryMakeSkyInverseViewProjection(view, inverseViewProjection);
        const bool shouldBuildBase = !m_isBuilt || !IsSameAtmosphereParameters(parameters, m_builtParameters);
        // 視点の半径はカメラの高さから作る。太陽の高さはビットで比べ、視点の高さは幅を持たせて比べる（9e2w の追加の問 6。幅より小さい動きでは作り直さない）
        const float cameraViewRadius = MakeAtmosphereViewRadius(parameters.m_groundRadius, view.m_position.y);
        const bool shouldBuildSkyView = shouldBuildBase || std::memcmp(&sunDirection.y, &m_builtSunHeight, sizeof(float)) != 0 ||
                                        ShouldRebuildAtmosphereViewRadius(parameters.m_groundRadius, m_builtViewRadius, cameraViewRadius);
        // 霞と月の表は、空の見え方の表と同じ視点の半径で作る（表どうしの高さをそろえる）
        const float viewRadius = shouldBuildSkyView ? cameraViewRadius : m_builtViewRadius;
        const bool shouldBuildHaze =
            hasView && (shouldBuildSkyView || !m_isHazeBuilt || std::memcmp(&sunDirection, &m_builtHazeSunDirection, sizeof(Vector3)) != 0 ||
                           std::memcmp(&inverseViewProjection, m_builtInverseViewProjection.data(), sizeof(Matrix)) != 0);
        // 月の表は太陽の表と同じ形なので、月の高さか大気の値が変わったときだけ作る（月の方位は読む側が差を取る）
        const bool isMoonRequested = m_moonSkyView != nullptr && IsSkyMoonRequested(view.m_sky);
        const Vector3 moonDirection = view.m_sky.m_moonDirection;
        const bool shouldBuildMoon = isMoonRequested && (shouldBuildBase || !m_isMoonBuilt || std::memcmp(&moonDirection.y, &m_builtMoonHeight, sizeof(float)) != 0 || std::memcmp(&viewRadius, &m_builtMoonViewRadius, sizeof(float)) != 0);
        if (!shouldBuildSkyView && !shouldBuildHaze && !shouldBuildMoon) {
            return;
        }

        // 定数を先に全部切り出す（足りなければ何も記録せず、前に作った表を使う）
        AtmosphereBuildCB base;
        base.g_atmosphereInverseViewProjection = inverseViewProjection;
        base.g_atmosphereRayleighScattering = parameters.m_rayleighScattering;
        base.g_atmosphereMieScattering = parameters.m_mieScattering;
        base.g_atmosphereOzoneAbsorption = parameters.m_ozoneAbsorption;
        base.g_atmosphereMieAbsorption = parameters.m_mieAbsorption;
        base.g_atmosphereGroundAlbedo = parameters.m_groundAlbedo;
        base.g_atmosphereSunDirection = sunDirection;
        base.g_atmosphereTransmittanceIndex = m_transmittance->GetSrvIndex();
        base.g_atmosphereMultiScatterIndex = m_multiScatter->GetSrvIndex();
        base.g_atmosphereGroundRadius = parameters.m_groundRadius;
        base.g_atmosphereViewRadius = viewRadius;
        UploadRing& ring = m_device->GetUploadRing();
        std::array<D3D12_GPU_VIRTUAL_ADDRESS, kMaxDispatchCount> addresses{};
        const std::array<const ComputeTexture*, kMaxDispatchCount> outputs = { m_transmittance.get(), m_multiScatter.get(), m_skyView.get(), m_haze.get(), m_moonSkyView.get() };
        const std::array<bool, kMaxDispatchCount> shouldBuild = { shouldBuildBase, shouldBuildBase, shouldBuildSkyView, shouldBuildHaze, shouldBuildMoon };
        constexpr std::size_t kHazeDispatch = 3;
        constexpr std::size_t kMoonDispatch = 4;
        for (std::size_t index = 0; index < kMaxDispatchCount; ++index) {
            if (!shouldBuild[index]) {
                continue;
            }
            const std::optional<UploadAllocation> allocation = ring.TryAllocate(sizeof(AtmosphereBuildCB));
            if (!allocation) {
                return; // リングが溢れた（Error は UploadRing が出す）
            }
            AtmosphereBuildCB constants = base;
            const ComputeTextureDesc& desc = outputs[index]->GetDesc();
            constants.g_atmosphereOutputIndex = outputs[index]->GetUavIndex();
            constants.g_atmosphereOutputWidth = desc.m_width;
            constants.g_atmosphereOutputHeight = desc.m_height;
            constants.g_atmosphereOutputDepth = desc.m_depth;
            if (index == kMoonDispatch) {
                constants.g_atmosphereSunDirection = moonDirection; // 同じ計算シェーダーを、月を光源にして流す
            }
            if (index == kHazeDispatch) {
                constants.g_atmosphereSecondOutputIndex = m_hazeTransmittance->GetUavIndex(); // 霞は透過（RGB）の表にも書く（a⑤）
            }
            std::memcpy(allocation->m_cpu, &constants, sizeof(constants));
            addresses[index] = allocation->m_gpu;
        }

        commandList->SetComputeRootSignature(m_rootSignature.Get());
        // 後の表が前の表を読むので、順に「書く状態へ → 流す → 読む状態へ」を張る（読む状態への遷移が、書き終わりを待つ）
        // 霞は 2 枚目（透過（RGB）の表）も一緒に遷移させる（a⑤）
        const auto dispatchTable = [&](std::size_t index, ComputeTexture& texture, ID3D12PipelineState* state, std::uint32_t groupsX, std::uint32_t groupsY,
                                       ComputeTexture* secondTexture = nullptr) {
            tracker.Transition(texture.GetTrackedResource(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            if (secondTexture != nullptr) {
                tracker.Transition(secondTexture->GetTrackedResource(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            }
            tracker.Flush(commandList);
            commandList->SetPipelineState(state);
            commandList->SetComputeRootConstantBufferView(kParameterBuild, addresses[index]);
            commandList->Dispatch(groupsX, groupsY, 1);
            tracker.Transition(texture.GetTrackedResource(), kReadState);
            if (secondTexture != nullptr) {
                tracker.Transition(secondTexture->GetTrackedResource(), kReadState);
            }
            tracker.Flush(commandList);
        };
        if (shouldBuildBase) {
            dispatchTable(0, *m_transmittance, m_transmittanceState.Get(), GetGroupCount(kTransmittanceWidth, kTableGroupSize), GetGroupCount(kTransmittanceHeight, kTableGroupSize));
            dispatchTable(1, *m_multiScatter, m_multiScatterState.Get(), GetGroupCount(kMultiScatterSize, kTableGroupSize), GetGroupCount(kMultiScatterSize, kTableGroupSize));
            m_builtParameters = parameters;
            m_isMoonBuilt = false; // 月の表は前の大気の値で作ってある（月が on なら下で作り直す）
        }
        if (shouldBuildSkyView) {
            dispatchTable(2, *m_skyView, m_skyViewState.Get(), GetGroupCount(kSkyViewWidth, kTableGroupSize), GetGroupCount(kSkyViewHeight, kTableGroupSize));
            m_builtSunHeight = sunDirection.y;
            m_builtViewRadius = viewRadius;
            ++m_revision;
            m_isBuilt = true;
        }
        if (shouldBuildHaze) {
            dispatchTable(kHazeDispatch, *m_haze, m_hazeState.Get(), GetGroupCount(kHazeSize, kHazeGroupSize), GetGroupCount(kHazeSize, kHazeGroupSize), m_hazeTransmittance.get());
            std::memcpy(m_builtInverseViewProjection.data(), &inverseViewProjection, sizeof(Matrix));
            m_builtHazeSunDirection = sunDirection;
            m_isHazeBuilt = true;
        }
        if (shouldBuildMoon) {
            dispatchTable(kMoonDispatch, *m_moonSkyView, m_skyViewState.Get(), GetGroupCount(kSkyViewWidth, kTableGroupSize), GetGroupCount(kSkyViewHeight, kTableGroupSize));
            m_builtMoonHeight = moonDirection.y;
            m_builtMoonViewRadius = viewRadius;
            m_isMoonBuilt = true;
            ++m_revision; // 環境の光は月の散乱も読むので、作り直しを知らせる
        }
    }

    Vector2 MakeCloudPatternOffset(const SkySettings& sky) {
        // 0 から引く（符号だけを変えると、風の無い時に −0 になる）
        return Vector2(0.0f - sky.m_cloudOffsetX, 0.0f - sky.m_cloudOffsetZ);
    }

    void AtmosphereTables::ApplyToSkyConstants(const SkySettings& sky, const LightData& light, SkyCB& constants) const {
        if (!m_isBuilt || !IsRequested(sky)) {
            return;
        }
        constants.g_skyAtmosphereEnabled = 1;
        constants.g_skyAtmosphereViewIndex = m_skyView->GetSrvIndex();
        constants.g_skyAtmosphereTransmittanceIndex = m_transmittance->GetSrvIndex();
        constants.g_skyAtmosphereRevision = m_revision;
        // 半径は、今の設定ではなく表を作ったときの値を渡す（表の引き方と表の中身をそろえる。編集用の視点も、メインの視点の高さで作った表を読む）
        constants.g_skyAtmosphereGroundRadius = m_builtParameters.m_groundRadius;
        constants.g_skyAtmosphereViewRadius = m_builtViewRadius;
        // 太陽の向きの口は表を読むフレームだけで効かせる（表がまだ無いフレームは空が黒なので、平行光源の逆向きのままでよい）
        constants.g_skySunDirection = ResolveSkySunDirection(sky, light);
        constants.g_skyStarIntensity = sky.m_starIntensity;
        constants.g_skyStarRotationSin = std::sin(sky.m_starRotation);
        constants.g_skyStarRotationCos = std::cos(sky.m_starRotation);
        constants.g_skyNightFloor = kSkyNightFloor;
        // 雲の層（b②）。模様の絵があり、雲の量が 0 より大きいときだけ（ずれは風の分だけ。カメラの水平の位置は SkyPass が足す）
        if (m_isCloudNoiseBuilt && sky.m_cloudCoverage > 0.0f) {
            constants.g_skyCloudNoiseIndex = m_cloudNoise->GetSrvIndex();
            constants.g_skyCloudCoverage = sky.m_cloudCoverage;
            constants.g_skyCloudHeight = sky.m_cloudHeight * kAtmosphereWorldUnitToKm;
            constants.g_skyCloudInvScale = 1.0f / sky.m_cloudScale;
            const Vector2 patternOffset = MakeCloudPatternOffset(sky);
            constants.g_skyCloudOffsetX = patternOffset.x;
            constants.g_skyCloudOffsetZ = patternOffset.y;
            constants.g_skyCloudThickness = sky.m_cloudThickness;
        }
        if (IsSkyMoonRequested(sky)) {
            constants.g_skyMoonDirection = sky.m_moonDirection;
            constants.g_skyMoonDiskIntensity = sky.m_moonIntensity * kSkyMoonDiskIntensity;
            // 月の表がまだ無いフレームは、円盤だけを描く（散乱は 0）
            if (m_isMoonBuilt) {
                constants.g_skyMoonScatter = sky.m_moonIntensity * kSkyMoonScatterScale;
                constants.g_skyMoonViewIndex = m_moonSkyView->GetSrvIndex();
            }
        }
    }

    void AtmosphereTables::BuildCloudNoise(ID3D12GraphicsCommandList* commandList, ResourceStateTracker& tracker) {
        if (m_cloudNoise == nullptr || m_isCloudNoiseBuilt) {
            return;
        }
        const std::optional<UploadAllocation> allocation = m_device->GetUploadRing().TryAllocate(sizeof(AtmosphereBuildCB));
        if (!allocation) {
            return; // リングが溢れた（Error は UploadRing が出す）。次のフレームに書く
        }
        // 大気の表と同じ定数の形で、書く先と大きさだけを渡す（模様は大気の値によらない）
        AtmosphereBuildCB constants;
        constants.g_atmosphereOutputIndex = m_cloudNoise->GetUavIndex();
        constants.g_atmosphereOutputWidth = kCloudNoiseSize;
        constants.g_atmosphereOutputHeight = kCloudNoiseSize;
        constants.g_atmosphereOutputDepth = 1;
        std::memcpy(allocation->m_cpu, &constants, sizeof(constants));
        commandList->SetComputeRootSignature(m_rootSignature.Get());
        tracker.Transition(m_cloudNoise->GetTrackedResource(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        tracker.Flush(commandList);
        commandList->SetPipelineState(m_cloudNoiseState.Get());
        commandList->SetComputeRootConstantBufferView(kParameterBuild, allocation->m_gpu);
        commandList->Dispatch(GetGroupCount(kCloudNoiseSize, kTableGroupSize), GetGroupCount(kCloudNoiseSize, kTableGroupSize), 1);
        tracker.Transition(m_cloudNoise->GetTrackedResource(), kReadState);
        tracker.Flush(commandList);
        m_isCloudNoiseBuilt = true;
    }

    bool AtmosphereTables::IsHazeActive(const SkySettings& sky) const { return m_isHazeBuilt && IsRequested(sky) && sky.m_hazeDistanceScale > 0.0f; }

    void AtmosphereTables::ApplyHazeToFrameConstants(const SkySettings& sky, FrameCB& constants) const {
        if (!IsHazeActive(sky)) {
            return;
        }
        constants.g_hazeScatterIndex = m_haze->GetSrvIndex();
        constants.g_hazeTransmittanceIndex = m_hazeTransmittance->GetSrvIndex();
        // 霞の距離の倍率は、表を引く距離に掛ける（色は大気の式のまま。追加の問 7）。露出は空と同じ値（空の色と霞の色をそろえる）
        constants.g_hazeDistanceScale = kAtmosphereWorldUnitToKm * sky.m_hazeDistanceScale;
        constants.g_hazeExposure = sky.m_exposure;
    }

    void AtmosphereTables::ApplyCloudShadowToFrameConstants(const SkySettings& sky, const LightData& light, FrameCB& constants) const {
        if (!m_isCloudNoiseBuilt || !IsCloudRequested(sky) || sky.m_cloudShadowStrength <= 0.0f || ResolveSkySunDirection(sky, light).y <= 0.0f) {
            return;
        }
        constants.g_cloudShadowNoiseIndex = m_cloudNoise->GetSrvIndex();
        constants.g_cloudShadowCoverage = sky.m_cloudCoverage;
        constants.g_cloudShadowHeight = sky.m_cloudHeight - kAtmosphereBaseViewAltitudeKm / kAtmosphereWorldUnitToKm;
        constants.g_cloudShadowInvScale = 1.0f / sky.m_cloudScale;
        const Vector2 patternOffset = MakeCloudPatternOffset(sky);
        constants.g_cloudShadowOffsetX = patternOffset.x;
        constants.g_cloudShadowOffsetZ = patternOffset.y;
        constants.g_cloudShadowThickness = sky.m_cloudThickness;
        constants.g_cloudShadowStrength = sky.m_cloudShadowStrength;
    }

    bool AtmosphereTables::CreateRootSignature() {
        // ルート CBV 1 本（b13）だけ。表は Bindless で引く（環境の光と同じ形）
        std::array<CD3DX12_ROOT_PARAMETER1, kParameterCount> parameters{};
        parameters[kParameterBuild].InitAsConstantBufferView(kAtmosphereBuildBufferSlot);
        CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC desc{};
        desc.Init_1_1(kParameterCount, parameters.data(), 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED);
        Microsoft::WRL::ComPtr<ID3DBlob> blob;
        Microsoft::WRL::ComPtr<ID3DBlob> error;
        HRESULT result = D3DX12SerializeVersionedRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1_1, blob.GetAddressOf(), error.GetAddressOf());
        if (FAILED(result)) {
            const std::string reason = error ? std::string(static_cast<const char*>(error->GetBufferPointer()), error->GetBufferSize()) : std::string();
            ENGINE_LOG_ERROR(std::format("failed: D3DX12SerializeVersionedRootSignature for the atmosphere tables (hr=0x{:08X}). {}", static_cast<unsigned int>(result), reason));
            return false;
        }
        result = m_device->GetDevice()->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(m_rootSignature.GetAddressOf()));
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateRootSignature for the atmosphere tables (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            return false;
        }
        (void)m_rootSignature->SetName(L"AtmosphereTablesRootSignature");
        return true;
    }

    bool AtmosphereTables::CreatePipelineState(const char* fileName, const wchar_t* name, Microsoft::WRL::ComPtr<ID3D12PipelineState>& outState) {
        const std::filesystem::path path = m_shaderDirectory / fileName;
        const std::optional<std::string> code = TryReadFile(path);
        if (!code) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the atmosphere compute shader ({}).", PathToUtf8(path)));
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
