#include "Engine/Render/RootSignature.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <string>

#include "ThirdParty/DirectX-Headers/include/directx/d3dx12.h"

#include "Engine/Graphics/PipelineCacheFile.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief static sampler の記述（FW11 の StateCache のサンプラーの値を写した物。ピクセルシェーダーだけが読む）。
        [[nodiscard]] D3D12_STATIC_SAMPLER_DESC MakeStaticSampler(
            std::uint32_t shaderRegister, D3D12_FILTER filter, D3D12_TEXTURE_ADDRESS_MODE address, D3D12_COMPARISON_FUNC comparison,
            D3D12_STATIC_BORDER_COLOR borderColor, float maxLod
        ) {
            D3D12_STATIC_SAMPLER_DESC desc{};
            desc.Filter = filter;
            desc.AddressU = address;
            desc.AddressV = address;
            desc.AddressW = address;
            desc.MipLODBias = 0.0f;
            desc.MaxAnisotropy = 1; // 異方性のフィルターは使わない（FW11 と同じ）
            desc.ComparisonFunc = comparison;
            desc.BorderColor = borderColor;
            desc.MinLOD = 0.0f;
            desc.MaxLOD = maxLod;
            desc.ShaderRegister = shaderRegister;
            desc.RegisterSpace = 0;
            desc.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
            return desc;
        }

        /// @brief ルートシグネチャ全体の印を組む。
        /// @note  シェーダーから見えるヒープを番号で引く（ResourceDescriptorHeap。Bindless。SM 6.6。FW12-GPU-001）印と、頂点バッファを入力レイアウトで
        ///        読む印を立て、Engine が使わないハル・ドメイン・ジオメトリの段からの root access を拒む（拒むと、その段の分の検査が減る）。メッシュと
        ///        増幅の段は拒まない（7b のメッシュシェーダーが b0〜b4 と b10 を読む）。番号で引くルートシグネチャは、SetDescriptorHeaps の後に置く
        ///        （GraphicsDevice::BeginFrame がヒープを置き、RenderSystem::Draw がその後にこれを置く）。
        [[nodiscard]] D3D12_ROOT_SIGNATURE_FLAGS MakeRootSignatureFlags() {
            D3D12_ROOT_SIGNATURE_FLAGS flags = D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED | D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
            flags |= D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS;
            flags |= D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS;
            flags |= D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS;
            return flags;
        }

        /// @brief 直列化に使う版。1.1 を使えるかを問い、ランタイムが答えられなければ 1.0 にする（1.1 の記述は、1.0 しか無ければ d3dx12 が 1.0 の形に直す）。
        /// @note  1.1 で印を付けない（FLAG_NONE）のは「何も約束しない」ではなく既定の約束: ルート CBV のデータは DATA_STATIC_WHILE_SET_AT_EXECUTE（置いてから、
        ///        それを読む Draw が終わるまで変えない）、テーブルは枡が static（置く命令を記録する時点で枡が書けていて、そのコマンドリストの実行が終わるまで
        ///        書き換えない）でデータは同じ約束。UploadRing は「新しい区画に書いてから置き、フェンスが進むまで上書きしない」ので満たす。
        ///        GpuDescriptorHeap の固定の枡も「作ってから置き、GPU が使い終わるまで（FreeDescriptorLater）書き換えない」ので満たす。1.0 と同じ緩さにするなら DESCRIPTORS_VOLATILE と DATA_VOLATILE を明示する
        [[nodiscard]] D3D_ROOT_SIGNATURE_VERSION QueryRootSignatureVersion(ID3D12Device& device) {
            D3D12_FEATURE_DATA_ROOT_SIGNATURE support{ D3D_ROOT_SIGNATURE_VERSION_1_1 };
            const HRESULT result = device.CheckFeatureSupport(D3D12_FEATURE_ROOT_SIGNATURE, &support, sizeof(support));
            return SUCCEEDED(result) ? support.HighestVersion : D3D_ROOT_SIGNATURE_VERSION_1_0;
        }

        /// @brief 記述を、この GPU のランタイムが受け付ける版で直列化し、その結果からルートシグネチャを作る（描画の物と計算の物の共通の所）。
        /// @return 作れなければ Error を出して nullptr
        /// @param outSerializedHash 直列化した塊のハッシュ（PSO のディスクのキャッシュの見出しに入る。12）
        [[nodiscard]] Microsoft::WRL::ComPtr<ID3D12RootSignature> SerializeAndCreate(ID3D12Device& device, const CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC& desc, const wchar_t* name,
            std::uint64_t& outSerializedHash) {
            Microsoft::WRL::ComPtr<ID3DBlob> blob;
            Microsoft::WRL::ComPtr<ID3DBlob> error;
            HRESULT result = D3DX12SerializeVersionedRootSignature(&desc, QueryRootSignatureVersion(device), blob.GetAddressOf(), error.GetAddressOf());
            if (FAILED(result)) {
                const std::string reason = error ? std::string(static_cast<const char*>(error->GetBufferPointer()), error->GetBufferSize()) : std::string();
                ENGINE_LOG_ERROR(std::format("failed: D3DX12SerializeVersionedRootSignature (hr=0x{:08X}). {}", static_cast<unsigned int>(result), reason));
                return nullptr;
            }
            Fnv1a64 hash;
            hash.Add(std::span<const std::byte>(static_cast<const std::byte*>(blob->GetBufferPointer()), blob->GetBufferSize()));
            outSerializedHash = hash.GetValue();
            Microsoft::WRL::ComPtr<ID3D12RootSignature> rootSignature;
            result = device.CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(rootSignature.GetAddressOf()));
            if (FAILED(result)) {
                ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateRootSignature (hr=0x{:08X}).", static_cast<unsigned int>(result)));
                return nullptr;
            }
            (void)rootSignature->SetName(name);
            return rootSignature;
        }
    } // namespace

    RootSignature::~RootSignature() { Finalize(); }

    bool RootSignature::Initialize(ID3D12Device* device) {
        if (m_rootSignature) {
            return true;
        }
        ENGINE_ASSERT(device != nullptr, "device is null.");

        // パラメーター 0 と 2〜8: b0 と b2〜b8 のルート CBV（番号 = b の番号。ShaderConstants.h の kRootParameter*）。VS と PS の両方から読める（FW11 が両方に置いていたのと同じ）
        std::array<CD3DX12_ROOT_PARAMETER1, kRootParameterCount> parameters{};
        for (std::uint32_t slot = 0; slot < kRootCbvCount; ++slot) {
            if (slot == kObjectBufferSlot) {
                continue;
            }
            parameters[slot].InitAsConstantBufferView(slot, 0, D3D12_ROOT_DESCRIPTOR_FLAG_NONE, D3D12_SHADER_VISIBILITY_ALL);
        }
        // パラメーター 1: b1 の物の表（32 ビットの値 kObjectConstantCount 個（3 個）のルート定数: 表の枡の番号、表の頭、描く物の番号。DOD-1 の ③）。頂点シェーダー・
        // メッシュシェーダー（輪郭線の 7b）・ピクセルシェーダー（影を受ける印）が読むので ALL（visibility の訳は下の b10 と同じ）。描く物ごとに RenderContext::BindObject が置く
        parameters[kRootParameterObjectConstants].InitAsConstants(kObjectConstantCount, kObjectBufferSlot, 0, D3D12_SHADER_VISIBILITY_ALL);
        // パラメーター 9: b9 のテクスチャの番号（32 ビットの値 kTextureIndexCount 個（15 個）のルート定数。値の位置 7 と 8（0 始まり。kSceneAccelerationStructureSlot と kRaytracingGeometryTableSlot）は場面の TLAS と幾何の表の番号、9〜11 は PBR の材質のテクスチャ（金属と粗さ、遮蔽、発光。9e1b）、12〜13 は環境の光（キューブマップと球面調和。9e1c）、14 は苔の絵（岩 R2）。ピクセルシェーダーだけが読む）。描く側は、Texture か的の枡（GpuDescriptorHeap の
        // 固定の枡）の番号を SetGraphicsRoot32BitConstant で置き、シェーダーは ResourceDescriptorHeap[番号] で引く（Bindless。SM 6.6。FW12-GPU-001）
        parameters[kRootParameterTextureIndices].InitAsConstants(kTextureIndexCount, kTextureIndexBufferSlot, 0, D3D12_SHADER_VISIBILITY_PIXEL);
        // パラメーター 10: b10 のメッシュシェーダーが引く物（ルート CBV。読むのはメッシュシェーダーだけ。OutlinePass がメッシュシェーダーの要求ごとに書いて置く。7b）。
        // visibility は ALL にする: MESH にすると、メッシュシェーダーの無い GPU（この PC の内蔵の Intel）で CreateRootSignature が E_FAIL（0x80004005）になり、
        // 起動できない（7b で確かめた）。ルートシグネチャはどの GPU でも同じ 1 本なので、段ごとの visibility には頼らない。b0〜b4 も ALL なので、メッシュシェーダーから読める
        parameters[kRootParameterMeshletCB].InitAsConstantBufferView(kMeshletBufferSlot, 0, D3D12_ROOT_DESCRIPTOR_FLAG_NONE, D3D12_SHADER_VISIBILITY_ALL);

        // static sampler: s0 線形で繰り返す、s1 線形で端を伸ばす、s2 影の絵を比べて読む（LESS_EQUAL、端の外は 1 = 光が当たる、ミップは 0 段だけ）
        const std::array<D3D12_STATIC_SAMPLER_DESC, 3> samplers = { {
            MakeStaticSampler(kLinearWrapSamplerSlot, D3D12_FILTER_MIN_MAG_MIP_LINEAR, D3D12_TEXTURE_ADDRESS_MODE_WRAP, D3D12_COMPARISON_FUNC_NEVER, D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE, D3D12_FLOAT32_MAX),
            MakeStaticSampler(kLinearClampSamplerSlot, D3D12_FILTER_MIN_MAG_MIP_LINEAR, D3D12_TEXTURE_ADDRESS_MODE_CLAMP, D3D12_COMPARISON_FUNC_NEVER, D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE, D3D12_FLOAT32_MAX),
            MakeStaticSampler(kShadowComparisonSamplerSlot, D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT, D3D12_TEXTURE_ADDRESS_MODE_BORDER, D3D12_COMPARISON_FUNC_LESS_EQUAL, D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE, 0.0f),
        } };

        CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC desc{};
        desc.Init_1_1(static_cast<UINT>(parameters.size()), parameters.data(), static_cast<UINT>(samplers.size()), samplers.data(), MakeRootSignatureFlags());

        // 記述を組んでから、この GPU のランタイムが受け付ける版で直列化し、その結果からルートシグネチャを作る
        m_rootSignature = SerializeAndCreate(*device, desc, L"RootSignature", m_serializedHash);
        return m_rootSignature != nullptr;
    }

    void RootSignature::Finalize() { m_rootSignature.Reset(); }

    void RootSignature::Abandon() { (void)m_rootSignature.Detach(); }

    ComputeRootSignature::~ComputeRootSignature() { Finalize(); }

    bool ComputeRootSignature::Initialize(ID3D12Device* device) {
        if (m_rootSignature) {
            return true;
        }
        ENGINE_ASSERT(device != nullptr, "device is null.");

        // パラメーター 0: b0 の FrameCB、1: b11 の計算の定数（どちらもルート CBV）、2: b12 の資源の番号（32 ビットの値 kComputeIndexCount 個のルート定数）。
        // 計算シェーダーは段ごとの visibility を持たないので ALL
        std::array<CD3DX12_ROOT_PARAMETER1, kComputeRootParameterCount> parameters{};
        parameters[kComputeRootParameterFrameCB].InitAsConstantBufferView(kFrameBufferSlot, 0, D3D12_ROOT_DESCRIPTOR_FLAG_NONE, D3D12_SHADER_VISIBILITY_ALL);
        parameters[kComputeRootParameterConstants].InitAsConstantBufferView(kComputeConstantsSlot, 0, D3D12_ROOT_DESCRIPTOR_FLAG_NONE, D3D12_SHADER_VISIBILITY_ALL);
        parameters[kComputeRootParameterIndices].InitAsConstants(kComputeIndexCount, kComputeIndicesSlot, 0, D3D12_SHADER_VISIBILITY_ALL);

        // static sampler: 描画の物と同じ s0 と s1（テクスチャを読む CS のため。影の比べのサンプラーは要らない）
        std::array<D3D12_STATIC_SAMPLER_DESC, 2> samplers = { {
            MakeStaticSampler(kLinearWrapSamplerSlot, D3D12_FILTER_MIN_MAG_MIP_LINEAR, D3D12_TEXTURE_ADDRESS_MODE_WRAP, D3D12_COMPARISON_FUNC_NEVER, D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE, D3D12_FLOAT32_MAX),
            MakeStaticSampler(kLinearClampSamplerSlot, D3D12_FILTER_MIN_MAG_MIP_LINEAR, D3D12_TEXTURE_ADDRESS_MODE_CLAMP, D3D12_COMPARISON_FUNC_NEVER, D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE, D3D12_FLOAT32_MAX),
        } };
        for (D3D12_STATIC_SAMPLER_DESC& sampler : samplers) {
            sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        }

        // 印は直の索引（ResourceDescriptorHeap。Bindless）だけ（入力アセンブラーは使わない）
        CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC desc{};
        desc.Init_1_1(static_cast<UINT>(parameters.size()), parameters.data(), static_cast<UINT>(samplers.size()), samplers.data(), D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED);
        m_rootSignature = SerializeAndCreate(*device, desc, L"ComputeRootSignature", m_serializedHash);
        return m_rootSignature != nullptr;
    }

    void ComputeRootSignature::Finalize() { m_rootSignature.Reset(); }

    void ComputeRootSignature::Abandon() { (void)m_rootSignature.Detach(); }
} // namespace Engine
