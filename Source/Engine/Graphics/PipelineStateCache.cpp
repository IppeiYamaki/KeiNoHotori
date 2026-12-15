#include "Engine/Graphics/PipelineStateCache.h"

#include <chrono>
#include <climits>
#include <cstring>
#include <span>
#include <system_error>
#include <format>
#include <functional>
#include <string>

#include "ThirdParty/DirectX-Headers/include/directx/d3dx12.h"

#include "Engine/Graphics/ComputeShader.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/FileRead.h"
#include "Engine/Utility/FileWrite.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"
#if ENGINE_DEBUG_TOOLS
#include "Engine/Graphics/GraphicsDevice.h"
#endif

namespace Engine {
    namespace {
        /// @brief 影の絵を描くときの、光に対する面の傾きに比べた深度のずらし（D3D12_RASTERIZER_DESC::SlopeScaledDepthBias。FW11 と同じ値）。
        constexpr float kShadowSlopeScaledDepthBias = 1.5f;

        /// @brief 種類ごとのラスタライザーの記述。既定（塗りつぶし、裏を消す、時計回りが表、深度のクリップあり）から違う所だけ直す。
        [[nodiscard]] D3D12_RASTERIZER_DESC MakeRasterizerDesc(RasterizerStateType type) {
            CD3DX12_RASTERIZER_DESC desc(D3D12_DEFAULT);
            switch (type) {
            case RasterizerStateType::CullBack:
                break;
            case RasterizerStateType::CullNone:
                desc.CullMode = D3D12_CULL_MODE_NONE;
                break;
            case RasterizerStateType::CullFront:
                desc.CullMode = D3D12_CULL_MODE_FRONT;
                break;
            case RasterizerStateType::ShadowDepth:
                desc.CullMode = D3D12_CULL_MODE_NONE;
                desc.DepthClipEnable = FALSE;
                desc.SlopeScaledDepthBias = kShadowSlopeScaledDepthBias;
                break;
            default:
                ENGINE_ASSERT(false, "unknown RasterizerStateType.");
                break;
            }
            return desc;
        }

        /// @brief 種類ごとの深度の記述（Disabled のほかは LESS_EQUAL で比べる。ステンシルは使わない）。
        [[nodiscard]] D3D12_DEPTH_STENCIL_DESC MakeDepthStencilDesc(DepthStencilStateType type) {
            CD3DX12_DEPTH_STENCIL_DESC desc(D3D12_DEFAULT);
            desc.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
            switch (type) {
            case DepthStencilStateType::ReadWrite:
                desc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
                break;
            case DepthStencilStateType::ReadOnly:
                desc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
                break;
            case DepthStencilStateType::Disabled:
                // 深度のテストを切る（DepthEnable が FALSE なら DepthFunc と DepthWriteMask は読まれない。書かないことも、ここで明らかにしておく）
                desc.DepthEnable = FALSE;
                desc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
                break;
            default:
                ENGINE_ASSERT(false, "unknown DepthStencilStateType.");
                break;
            }
            return desc;
        }

        /// @brief 種類ごとのブレンドの記述。RenderTarget[0] だけ（IndependentBlendEnable は FALSE）。
        /// @param isAlphaToCoverage true なら AlphaToCoverageEnable を立てる（ピクセルシェーダーの出した A が、多重サンプルの画素のサンプルのうち覆う数になる。9aa）
        [[nodiscard]] D3D12_BLEND_DESC MakeBlendDesc(BlendStateType type, bool isAlphaToCoverage) {
            CD3DX12_BLEND_DESC desc(D3D12_DEFAULT); // 混ぜない。RenderTargetWriteMask は ALL
            desc.AlphaToCoverageEnable = isAlphaToCoverage ? TRUE : FALSE;
            D3D12_RENDER_TARGET_BLEND_DESC& target = desc.RenderTarget[0];
            switch (type) {
            case BlendStateType::Opaque:
                break;
            case BlendStateType::AlphaBlend:
                target.BlendEnable = TRUE;
                target.SrcBlend = D3D12_BLEND_SRC_ALPHA;
                target.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
                target.BlendOp = D3D12_BLEND_OP_ADD;
                target.SrcBlendAlpha = D3D12_BLEND_ONE;
                target.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
                target.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                break;
            case BlendStateType::Additive:
                target.BlendEnable = TRUE;
                target.SrcBlend = D3D12_BLEND_SRC_ALPHA;
                target.DestBlend = D3D12_BLEND_ONE;
                target.BlendOp = D3D12_BLEND_OP_ADD;
                target.SrcBlendAlpha = D3D12_BLEND_ZERO;
                target.DestBlendAlpha = D3D12_BLEND_ONE;
                target.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                break;
            case BlendStateType::PremultipliedAlpha:
                // 出した色 + 描く先 ×（1 − A）。A は描く先のまま
                target.BlendEnable = TRUE;
                target.SrcBlend = D3D12_BLEND_ONE;
                target.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
                target.BlendOp = D3D12_BLEND_OP_ADD;
                target.SrcBlendAlpha = D3D12_BLEND_ZERO;
                target.DestBlendAlpha = D3D12_BLEND_ONE;
                target.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                break;
            case BlendStateType::Multiply:
                // 描く先 × 出した色（0 × 出した色 + 描く先 × 出した色）。A は描く先のまま
                target.BlendEnable = TRUE;
                target.SrcBlend = D3D12_BLEND_ZERO;
                target.DestBlend = D3D12_BLEND_SRC_COLOR;
                target.BlendOp = D3D12_BLEND_OP_ADD;
                target.SrcBlendAlpha = D3D12_BLEND_ZERO;
                target.DestBlendAlpha = D3D12_BLEND_ONE;
                target.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                break;
            case BlendStateType::DualSourceTransmittance:
                // 出力 0（散った光）+ 描く先 × 出力 1（透過。RGB）。A は描く先のまま（9e2w の a⑤）
                target.BlendEnable = TRUE;
                target.SrcBlend = D3D12_BLEND_ONE;
                target.DestBlend = D3D12_BLEND_SRC1_COLOR;
                target.BlendOp = D3D12_BLEND_OP_ADD;
                target.SrcBlendAlpha = D3D12_BLEND_ZERO;
                target.DestBlendAlpha = D3D12_BLEND_ONE;
                target.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                break;
            default:
                ENGINE_ASSERT(false, "unknown BlendStateType.");
                break;
            }
            return desc;
        }

        [[nodiscard]] const wchar_t* ToName(RasterizerStateType type) {
            switch (type) {
            case RasterizerStateType::CullBack:    return L"CullBack";
            case RasterizerStateType::CullNone:    return L"CullNone";
            case RasterizerStateType::CullFront:   return L"CullFront";
            case RasterizerStateType::ShadowDepth: return L"ShadowDepth";
            default:                               return L"?";
            }
        }

        [[nodiscard]] const wchar_t* ToName(DepthStencilStateType type) {
            switch (type) {
            case DepthStencilStateType::ReadWrite: return L"ReadWrite";
            case DepthStencilStateType::ReadOnly:  return L"ReadOnly";
            case DepthStencilStateType::Disabled:  return L"Disabled";
            default:                               return L"?";
            }
        }

        [[nodiscard]] const wchar_t* ToName(BlendStateType type) {
            switch (type) {
            case BlendStateType::Opaque:     return L"Opaque";
            case BlendStateType::AlphaBlend: return L"AlphaBlend";
            case BlendStateType::Additive:   return L"Additive";
            case BlendStateType::PremultipliedAlpha: return L"PremultipliedAlpha";
            case BlendStateType::Multiply:   return L"Multiply";
            case BlendStateType::DualSourceTransmittance: return L"DualSourceTransmittance";
            default:                         return L"?";
            }
        }

        /// @brief ハッシュを 1 つずつ混ぜる（boost の hash_combine の形）。
        void Combine(std::size_t& hash, std::size_t value) noexcept { hash ^= value + 0x9e3779b97f4a7c15ULL + (hash << 6) + (hash >> 2); }

        /// @brief バイトコードをハッシュに足す（長さを先に足す）。
        void AddBytecode(Fnv1a64& hash, const D3D12_SHADER_BYTECODE& code) {
            hash.AddValue(code.BytecodeLength);
            if (code.pShaderBytecode != nullptr && code.BytecodeLength > 0) {
                hash.Add(std::span<const std::byte>(static_cast<const std::byte*>(code.pShaderBytecode), code.BytecodeLength));
            }
        }

        /// @brief 入力レイアウトをハッシュに足す。
        void AddInputLayout(Fnv1a64& hash, const D3D12_INPUT_LAYOUT_DESC& layout) {
            hash.AddValue(layout.NumElements);
            for (UINT index = 0; index < layout.NumElements; ++index) {
                const D3D12_INPUT_ELEMENT_DESC& element = layout.pInputElementDescs[index];
                hash.AddText(element.SemanticName != nullptr ? element.SemanticName : "");
                hash.AddValue(element.SemanticIndex);
                hash.AddValue(static_cast<std::uint64_t>(element.Format));
                hash.AddValue(element.InputSlot);
                hash.AddValue(element.AlignedByteOffset);
                hash.AddValue(static_cast<std::uint64_t>(element.InputSlotClass));
                hash.AddValue(element.InstanceDataStepRate);
            }
        }

        /// @brief 描画の PSO の鍵の、状態と形式の欄をハッシュに足す（シェーダーの番地と版は入れない。回をまたいで同じ値にするため）。
        void AddKeyStates(Fnv1a64& hash, const PipelineStateKey& key) {
            hash.AddValue(static_cast<std::uint64_t>(key.m_isSkinned));
            hash.AddValue(static_cast<std::uint64_t>(key.m_rasterizer));
            hash.AddValue(static_cast<std::uint64_t>(key.m_depthStencil));
            hash.AddValue(static_cast<std::uint64_t>(key.m_blend));
            hash.AddValue(static_cast<std::uint64_t>(key.m_topology));
            hash.AddValue(static_cast<std::uint64_t>(key.m_renderTargetFormat));
            hash.AddValue(static_cast<std::uint64_t>(key.m_depthFormat));
            hash.AddValue(key.m_sampleCount);
            hash.AddValue(static_cast<std::uint64_t>(key.m_isAlphaToCoverage));
            hash.AddValue(static_cast<std::uint64_t>(key.m_isPixelShaderOmitted));
            hash.AddValue(static_cast<std::uint64_t>(key.m_isRayTracedShadow));
            hash.AddValue(static_cast<std::uint64_t>(key.m_isMeshShader));
        }

        /// @brief ライブラリを作れなかった理由のうち、ドライバーか GPU が替わった（よくある。Info で知らせる）物か。
        bool IsExpectedLibraryMismatch(HRESULT result) { return result == D3D12_ERROR_DRIVER_VERSION_MISMATCH || result == D3D12_ERROR_ADAPTER_NOT_FOUND; }
    } // namespace

    std::size_t PipelineStateKeyHash::operator()(const PipelineStateKey& key) const noexcept {
        std::size_t hash = std::hash<const void*>{}(key.m_shader);
        Combine(hash, std::hash<std::uint32_t>{}(key.m_shaderVersion));
        Combine(hash, static_cast<std::size_t>(key.m_isSkinned));
        Combine(hash, static_cast<std::size_t>(key.m_rasterizer));
        Combine(hash, static_cast<std::size_t>(key.m_depthStencil));
        Combine(hash, static_cast<std::size_t>(key.m_blend));
        Combine(hash, static_cast<std::size_t>(key.m_topology));
        Combine(hash, static_cast<std::size_t>(key.m_renderTargetFormat));
        Combine(hash, static_cast<std::size_t>(key.m_depthFormat));
        Combine(hash, static_cast<std::size_t>(key.m_sampleCount));
        Combine(hash, static_cast<std::size_t>(key.m_isAlphaToCoverage));
        Combine(hash, static_cast<std::size_t>(key.m_isPixelShaderOmitted));
        Combine(hash, static_cast<std::size_t>(key.m_isRayTracedShadow));
        Combine(hash, static_cast<std::size_t>(key.m_isMeshShader));
        return hash;
    }

    std::size_t ComputePipelineKeyHash::operator()(const ComputePipelineKey& key) const noexcept {
        std::size_t hash = std::hash<const void*>{}(key.m_shader);
        Combine(hash, std::hash<std::uint32_t>{}(key.m_shaderVersion));
        return hash;
    }

    template <typename LoadFunction, typename CreateFunction>
    Microsoft::WRL::ComPtr<ID3D12PipelineState> PipelineStateCache::LoadOrCreate(const std::wstring& name, LoadFunction&& load, CreateFunction&& create) {
        Microsoft::WRL::ComPtr<ID3D12PipelineState> state;
        // 前の回のライブラリから読む（無い名前か、記述が違えば E_INVALIDARG。どちらも作り直す）。ライブラリはライブラリの鍵で守る
        {
            const std::lock_guard<std::mutex> lock(m_libraryMutex);
            if (m_previousLibrary && FAILED(load(state))) {
                state.Reset();
            }
        }
        const bool isLoaded = state != nullptr;
        if (!isLoaded) {
            state = create(); // ドライバーに作らせる間は、どの鍵も持たない（裏の事前生成が重い PSO を作る間も、描画が別の PSO を作れる）
        }
        const std::lock_guard<std::mutex> lock(m_libraryMutex);
        if (isLoaded) {
            ++m_diskStats.m_loadedCount;
        }
        else if (state) {
            ++m_diskStats.m_compiledCount;
        }
        // この回のライブラリに入れる（同じ名前は 1 回だけ。シェーダーの読み直しで同じ名前に戻ったときなど）
        if (state && m_currentLibrary && m_storedNames.insert(name).second) {
            const HRESULT result = m_currentLibrary->StorePipeline(name.c_str(), state.Get());
            if (FAILED(result)) {
                m_storedNames.erase(name);
                if (!m_hasWarnedStoreFailure) {
                    m_hasWarnedStoreFailure = true;
                    ENGINE_LOG_WARN(std::format("A pipeline state could not be stored in the pipeline cache (hr=0x{:08X}); it is created again in the next run.", static_cast<unsigned int>(result)));
                }
            }
        }
        return state;
    }

    PipelineStateCache::~PipelineStateCache() { Finalize(); }

    bool PipelineStateCache::Initialize(ID3D12Device* device, ID3D12RootSignature* rootSignature, ID3D12RootSignature* computeRootSignature) {
        if (m_device) {
            return true;
        }
        ENGINE_ASSERT(device != nullptr, "device is null.");
        ENGINE_ASSERT(rootSignature != nullptr, "rootSignature is null.");
        m_device = device;
        m_rootSignature = rootSignature;
        m_computeRootSignature = computeRootSignature;
        // メッシュシェーダーの PSO をストリームで作る口（7b）。Windows 10 1709 以降の実行時にはある。取れなければ、メッシュシェーダーの鍵だけ作れない（Create が Error を出す）
        (void)device->QueryInterface(IID_PPV_ARGS(m_streamDevice.GetAddressOf()));
        return true;
    }

    void PipelineStateCache::Finalize() {
        {
            const std::lock_guard<std::mutex> lock(m_libraryMutex);
            CloseDiskCache();
        }
        m_states.clear();
        m_computeStates.clear();
        m_computeRootSignature = nullptr;
        m_createdCount = 0;
        m_streamDevice.Reset(); // 生き残りの報告（ReportLiveDeviceObjects）より前に、デバイスの参照を 1 つ減らす（RenderSystem の Finalize は GraphicsDevice より先）
        m_rootSignature = nullptr;
        m_device = nullptr;
    }

    void PipelineStateCache::Abandon() {
        for (auto& entry : m_states) {
            (void)entry.second.Detach(); // Release しない
        }
        m_states.clear();
        for (auto& entry : m_computeStates) {
            (void)entry.second.Detach();
        }
        m_computeStates.clear();
        m_computeRootSignature = nullptr;
        m_createdCount = 0;
        (void)m_streamDevice.Detach();
        (void)m_previousLibrary1.Detach();
        (void)m_previousLibrary.Detach();
        (void)m_currentLibrary.Detach();
        (void)m_libraryDevice.Detach();
        m_previousBlob.clear();
        m_storedNames.clear();
        m_diskStats = {};
        m_rootSignature = nullptr;
        m_device = nullptr;
    }

    ID3D12PipelineState* PipelineStateCache::FindOrCreate(const PipelineStateKey& key) {
        ENGINE_ASSERT(m_device != nullptr, "PipelineStateCache is not initialized.");
        // 表の読み書きは表の鍵で守る。作る間は鍵を持たない（12。裏の事前生成が重い PSO を作る間も、ほかの鍵を引ける）。同じ鍵を 2 つのスレッドが同時に作ったときは、
        // 先に表に入れた方を使う（後の方は手放す。作るのが 2 回になるだけで、絵は同じ）
        {
            const std::lock_guard<std::mutex> lock(m_mutex);
            const auto found = m_states.find(key);
            if (found != m_states.end()) {
                return found->second.Get(); // 作れなかった鍵は nullptr（Error は作ったときの 1 回だけ）
            }
        }
        const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
        Microsoft::WRL::ComPtr<ID3D12PipelineState> state = Create(key);
        const double milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        {
            const std::lock_guard<std::mutex> lock(m_libraryMutex);
            m_diskStats.m_createMilliseconds += milliseconds;
        }
        const std::lock_guard<std::mutex> lock(m_mutex);
        const auto [inserted, isNew] = m_states.emplace(key, state);
        if (isNew && state) {
            ++m_createdCount;
        }
        return inserted->second.Get();
    }

    ID3D12PipelineState* PipelineStateCache::FindOrCreateCompute(const ComputeShader& shader) {
        ENGINE_ASSERT(m_device != nullptr, "PipelineStateCache is not initialized.");
        ENGINE_ASSERT(m_computeRootSignature != nullptr, "PipelineStateCache::Initialize is called without the compute root signature.");
        const ComputePipelineKey key{ &shader, shader.GetVersion() };
        {
            const std::lock_guard<std::mutex> lock(m_mutex);
            const auto found = m_computeStates.find(key);
            if (found != m_computeStates.end()) {
                return found->second.Get();
            }
        }
        Microsoft::WRL::ComPtr<ID3D12PipelineState> state;
        if (!shader.IsLoaded() || m_computeRootSignature == nullptr) {
            ENGINE_LOG_ERROR(std::format("failed: the compute pipeline state cannot be created because the compute shader is not loaded ({}).", shader.GetName()));
        }
        else {
            D3D12_COMPUTE_PIPELINE_STATE_DESC desc{};
            desc.pRootSignature = m_computeRootSignature;
            desc.CS = shader.GetBytecode();
            // ディスクのキャッシュの名前（CS のバイトコードのハッシュ。12）
            Fnv1a64 hash;
            AddBytecode(hash, desc.CS);
            const std::wstring cacheName = MakePipelineCacheName(L'C', hash.GetValue());
            HRESULT result = S_OK;
            const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
            state = LoadOrCreate(
                cacheName, [&](Microsoft::WRL::ComPtr<ID3D12PipelineState>& out) { return m_previousLibrary->LoadComputePipeline(cacheName.c_str(), &desc, IID_PPV_ARGS(out.GetAddressOf())); },
                [&] {
                    Microsoft::WRL::ComPtr<ID3D12PipelineState> created;
                    result = m_device->CreateComputePipelineState(&desc, IID_PPV_ARGS(created.GetAddressOf()));
                    return created;
                }
            );
            {
                const std::lock_guard<std::mutex> lock(m_libraryMutex);
                m_diskStats.m_createMilliseconds += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            }
            if (FAILED(result) || !state) {
                ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateComputePipelineState ({}, hr=0x{:08X}).", shader.GetName(), static_cast<unsigned int>(result)));
                state.Reset();
            }
            else {
                (void)state->SetName((L"PSO Compute " + shader.GetWideName()).c_str());
            }
        }
        const std::lock_guard<std::mutex> lock(m_mutex);
        const auto [inserted, isNew] = m_computeStates.emplace(key, state);
        if (isNew && state) {
            ++m_createdCount;
        }
        return inserted->second.Get();
    }

#if ENGINE_DEBUG_TOOLS
    std::size_t PipelineStateCache::Invalidate(const ComputeShader& shader, GraphicsDevice& device) {
        const std::lock_guard<std::mutex> lock(m_mutex);
        std::size_t removedCount = 0;
        for (auto it = m_computeStates.begin(); it != m_computeStates.end();) {
            if (it->first.m_shader != &shader) {
                ++it;
                continue;
            }
            if (it->second) {
                device.ReleaseLater(std::move(it->second)); // 今のフレームの命令が参照しているかもしれないので、遅延解放の列へ（Shader の物と同じ）
                --m_createdCount;
            }
            it = m_computeStates.erase(it);
            ++removedCount;
        }
        return removedCount;
    }
#endif

#if ENGINE_DEBUG_TOOLS
    std::size_t PipelineStateCache::Invalidate(const Shader& shader, GraphicsDevice& device) {
        const std::lock_guard<std::mutex> lock(m_mutex);
        std::size_t removedCount = 0;
        for (auto it = m_states.begin(); it != m_states.end();) {
            if (it->first.m_shader != &shader) {
                ++it;
                continue;
            }
            if (it->second) {
                // 今のフレームの命令が参照しているかもしれないので、遅延解放の列へ（出す前に手放すと #921。出した後に即座に手放すと、デバッグレイヤーも GPU 検証も
                // 見つけないまま、GPU の進み次第で壊れる。壊して確かめる 4）
                device.ReleaseLater(std::move(it->second));
                --m_createdCount;
            }
            it = m_states.erase(it);
            ++removedCount;
        }
        return removedCount;
    }
#endif

    Microsoft::WRL::ComPtr<ID3D12PipelineState> PipelineStateCache::Create(const PipelineStateKey& key) {
        if (key.m_shader == nullptr || !key.m_shader->IsLoaded()) {
            ENGINE_LOG_ERROR("failed: the shader of the pipeline state key is null or not loaded.");
            return nullptr;
        }
        if (key.m_shaderVersion != key.m_shader->GetVersion()) {
            ENGINE_LOG_ERROR(std::format("failed: the shader version of the key ({}) does not match the shader ({}).", key.m_shaderVersion, key.m_shader->GetVersion()));
            return nullptr;
        }
        if (key.m_isSkinned && !key.m_isMeshShader && !key.m_shader->HasSkinnedVariant()) {
            ENGINE_LOG_ERROR(std::format("failed: the pipeline state key is skinned, but the shader has no skinned variant ({}).", key.m_shader->GetName()));
            return nullptr;
        }
        if (key.m_isRayTracedShadow && !key.m_shader->HasRayTracedShadowVariant()) {
            ENGINE_LOG_ERROR(std::format("failed: the pipeline state key uses ray-traced shadows, but the shader has no ray-traced shadow variant ({}).", key.m_shader->GetName()));
            return nullptr;
        }
        if (key.m_isMeshShader && !(key.m_isSkinned ? key.m_shader->HasSkinnedMeshShaderVariant() : key.m_shader->HasMeshShaderVariant())) {
            ENGINE_LOG_ERROR(std::format("failed: the pipeline state key uses a mesh shader, but the shader has no {}mesh shader variant ({}).", key.m_isSkinned ? "skinned " : "", key.m_shader->GetName()));
            return nullptr;
        }
        // PS を置かない鍵は、PS を空にする（色を出さず、深度だけを書く。PS が走らないので、早い深度のテストが効く）
        // レイの影の鍵は、レイの影の版のピクセルシェーダーにする（頂点シェーダーと入力レイアウトは同じ。7c）
        const D3D12_SHADER_BYTECODE pixelShader =
            key.m_isPixelShaderOmitted ? D3D12_SHADER_BYTECODE{} : (key.m_isRayTracedShadow ? key.m_shader->GetRayTracedShadowPixelShaderBytecode() : key.m_shader->GetPixelShaderBytecode());
        D3D12_DEPTH_STENCIL_DESC depthStencil = MakeDepthStencilDesc(key.m_depthStencil);
        if (key.m_depthFormat == DXGI_FORMAT_UNKNOWN) {
            depthStencil.DepthEnable = FALSE; // 深度の的が無い（DSVFormat が UNKNOWN）ときは、深度のテストも書き込みもしない
        }
        const UINT renderTargetCount = key.m_renderTargetFormat == DXGI_FORMAT_UNKNOWN ? 0 : 1;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> state;
        HRESULT result = S_OK;
        if (key.m_isMeshShader) {
            // メッシュシェーダーの PSO（7b）は、CreateGraphicsPipelineState では作れない（D3D12_GRAPHICS_PIPELINE_STATE_DESC に MS の欄が無い）。
            // パイプラインの状態のストリーム（部分オブジェクトの列。d3dx12 の CD3DX12_PIPELINE_STATE_STREAM2 で、MS と PS、ブレンド・ラスタライザー・深度・的の形式を
            // VS の鍵と同じ値で置き、VS と入力レイアウトは置かない。三角形の種類も置かず既定（UNDEFINED）のまま: 出力の形はメッシュシェーダーの outputtopology が決める）を
            // ID3D12Device2::CreatePipelineState に渡す
            if (!m_streamDevice) {
                ENGINE_LOG_ERROR(std::format("failed: ID3D12Device2 is not available, so the mesh shader pipeline state cannot be created ({}).", key.m_shader->GetName()));
                return nullptr;
            }
            CD3DX12_PIPELINE_STATE_STREAM2 stream;
            stream.pRootSignature = m_rootSignature;
            // スキンの版は、メッシュシェーダーだけが違う（ピクセルシェーダーは同じ）
            stream.MS = key.m_isSkinned ? key.m_shader->GetSkinnedMeshShaderBytecode() : key.m_shader->GetMeshShaderBytecode();
            // 増幅シェーダーの版のある Shader（標準の Lit などの、モデルのメッシュシェーダーの道。DOD-2 の ⑩）は、スキンでない鍵の前段に置く（塊を選んで MS を起こす）。
            // 輪郭線の MS は版が無いので置かない（空のバイトコードは「段なし」）
            if (!key.m_isSkinned) {
                stream.AS = key.m_shader->GetAmplificationShaderBytecode();
            }
            stream.PS = pixelShader;
            stream.BlendState = CD3DX12_BLEND_DESC(MakeBlendDesc(key.m_blend, key.m_isAlphaToCoverage));
            stream.SampleMask = UINT_MAX;
            stream.RasterizerState = CD3DX12_RASTERIZER_DESC(MakeRasterizerDesc(key.m_rasterizer));
            stream.DepthStencilState = CD3DX12_DEPTH_STENCIL_DESC1(depthStencil);
            D3D12_RT_FORMAT_ARRAY renderTargetFormats{};
            renderTargetFormats.NumRenderTargets = renderTargetCount;
            renderTargetFormats.RTFormats[0] = key.m_renderTargetFormat;
            stream.RTVFormats = renderTargetFormats;
            stream.DSVFormat = key.m_depthFormat;
            stream.SampleDesc = DXGI_SAMPLE_DESC{ key.m_sampleCount, 0 };
            const D3D12_PIPELINE_STATE_STREAM_DESC streamDesc{ sizeof(stream), &stream };
            // ディスクのキャッシュの名前（12）: MS と PS のバイトコードと、鍵の状態と形式
            Fnv1a64 hash;
            hash.AddValue('M');
            // AS は有る時だけ足す（AS の無い輪郭線の PSO のキャッシュの名前を前と同じに保つ）
            const D3D12_SHADER_BYTECODE amplificationShader = stream.AS;
            if (amplificationShader.BytecodeLength > 0) {
                hash.AddValue('A');
                AddBytecode(hash, amplificationShader);
            }
            AddBytecode(hash, stream.MS);
            AddBytecode(hash, pixelShader);
            AddKeyStates(hash, key);
            const std::wstring cacheName = MakePipelineCacheName(L'G', hash.GetValue());
            state = LoadOrCreate(
                cacheName,
                [&](Microsoft::WRL::ComPtr<ID3D12PipelineState>& out) {
                    return m_previousLibrary1 ? m_previousLibrary1->LoadPipeline(cacheName.c_str(), &streamDesc, IID_PPV_ARGS(out.GetAddressOf())) : E_NOINTERFACE;
                },
                [&] {
                    Microsoft::WRL::ComPtr<ID3D12PipelineState> created;
                    result = m_streamDevice->CreatePipelineState(&streamDesc, IID_PPV_ARGS(created.GetAddressOf()));
                    return created;
                }
            );
        }
        else {
            // D3D11 の「個別の Set」が、ここで全部 1 つの記述になる。的の形式と入力レイアウトとシェーダーもここに入る
            D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
            desc.pRootSignature = m_rootSignature;
            // スキンの版は、頂点シェーダーと入力レイアウトだけが違う（ピクセルシェーダーは同じ。FW11 の BindSkinned と同じ組）
            desc.VS = key.m_isSkinned ? key.m_shader->GetSkinnedVertexShaderBytecode() : key.m_shader->GetVertexShaderBytecode();
            desc.PS = pixelShader;
            desc.BlendState = MakeBlendDesc(key.m_blend, key.m_isAlphaToCoverage);
            desc.SampleMask = UINT_MAX;
            desc.RasterizerState = MakeRasterizerDesc(key.m_rasterizer);
            desc.DepthStencilState = depthStencil;
            desc.InputLayout = key.m_isSkinned ? key.m_shader->GetSkinnedInputLayout() : key.m_shader->GetInputLayout();
            desc.PrimitiveTopologyType = key.m_topology;
            desc.NumRenderTargets = renderTargetCount;
            desc.RTVFormats[0] = key.m_renderTargetFormat;
            desc.DSVFormat = key.m_depthFormat;
            // 描く先のサンプルの数（多重サンプルの的は 2 以上。9aa）。品質は 0（標準の並び。RenderTarget も 0 で作る）
            desc.SampleDesc.Count = key.m_sampleCount;
            desc.SampleDesc.Quality = 0;
            desc.NodeMask = 0;
            desc.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;
            // ディスクのキャッシュの名前（12）: VS と PS のバイトコード、入力レイアウト、鍵の状態と形式
            Fnv1a64 hash;
            hash.AddValue('V');
            AddBytecode(hash, desc.VS);
            AddBytecode(hash, desc.PS);
            AddInputLayout(hash, desc.InputLayout);
            AddKeyStates(hash, key);
            const std::wstring cacheName = MakePipelineCacheName(L'G', hash.GetValue());
            state = LoadOrCreate(
                cacheName, [&](Microsoft::WRL::ComPtr<ID3D12PipelineState>& out) { return m_previousLibrary->LoadGraphicsPipeline(cacheName.c_str(), &desc, IID_PPV_ARGS(out.GetAddressOf())); },
                [&] {
                    Microsoft::WRL::ComPtr<ID3D12PipelineState> created;
                    result = m_device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(created.GetAddressOf()));
                    return created;
                }
            );
        }
        if (FAILED(result) || !state) {
            ENGINE_LOG_ERROR(std::format(
                "failed: {} (shader={}, skinned={}, mesh={}, rasterizer={}, depth={}, blend={}, topology={}, rtv={}, dsv={}, samples={}, a2c={}, ps={}, hr=0x{:08X}).",
                key.m_isMeshShader ? "ID3D12Device2::CreatePipelineState" : "ID3D12Device::CreateGraphicsPipelineState", key.m_shader->GetName(), key.m_isSkinned, key.m_isMeshShader,
                static_cast<int>(key.m_rasterizer), static_cast<int>(key.m_depthStencil), static_cast<int>(key.m_blend), static_cast<int>(key.m_topology), static_cast<int>(key.m_renderTargetFormat),
                static_cast<int>(key.m_depthFormat), key.m_sampleCount, key.m_isAlphaToCoverage, key.m_isPixelShaderOmitted ? "none" : (key.m_isRayTracedShadow ? "ray-traced shadow" : "shader"),
                static_cast<unsigned int>(result)
            ));
            return nullptr;
        }
        // デバッグレイヤーの文と PIX に出る名前（Release でも付ける。安い）。多重サンプルの物は終わりに「MSAA<数>x」を、アルファ・トゥ・カバレッジの物は「A2C」も付ける（9aa）
        const std::wstring sampleSuffix = (key.m_sampleCount > 1 ? std::format(L" MSAA{}x", key.m_sampleCount) : std::wstring()) + (key.m_isAlphaToCoverage ? L" A2C" : L"");
        const std::wstring name = std::format(L"PSO {}{}{} {} {} {}{}{}", key.m_shader->GetWideName(), key.m_isSkinned ? L" Skinned" : L"", key.m_isMeshShader ? (key.m_isSkinned || !key.m_shader->HasAmplificationShaderVariant() ? L" MS" : L" AS+MS") : L"",
            ToName(key.m_rasterizer), ToName(key.m_depthStencil), ToName(key.m_blend), key.m_isPixelShaderOmitted ? L" NoPS" : (key.m_isRayTracedShadow ? L" RtShadow" : L""), sampleSuffix);
        (void)state->SetName(name.c_str());
        return state;
    }
    void PipelineStateCache::OpenDiskCache(const std::filesystem::path& path, const PipelineCacheIdentity& identity) {
        ENGINE_ASSERT(m_device != nullptr, "PipelineStateCache is not initialized.");
        const std::lock_guard<std::mutex> lock(m_libraryMutex);
        CloseDiskCache();
        if (FAILED(m_device->QueryInterface(IID_PPV_ARGS(m_libraryDevice.GetAddressOf())))) {
            ENGINE_LOG_INFO("Pipeline cache: not used (ID3D12Device1 is not available).");
            return;
        }
        D3D12_FEATURE_DATA_SHADER_CACHE shaderCache{};
        if (FAILED(m_device->CheckFeatureSupport(D3D12_FEATURE_SHADER_CACHE, &shaderCache, sizeof(shaderCache))) ||
            (shaderCache.SupportFlags & D3D12_SHADER_CACHE_SUPPORT_LIBRARY) == 0) {
            ENGINE_LOG_INFO("Pipeline cache: not used (this GPU or driver does not support pipeline libraries).");
            m_libraryDevice.Reset();
            return;
        }
        m_diskCachePath = path;
        m_diskCacheIdentity = identity;
        const std::string pathText = WideToUtf8(path.native());
        std::error_code existsError;
        if (std::filesystem::exists(path, existsError)) {
            if (const std::optional<std::string> text = TryReadFile(path)) {
                const std::span<const std::byte> bytes = std::as_bytes(std::span<const char>(text->data(), text->size()));
                const PipelineCacheFileView view = TryReadPipelineCacheFile(bytes, identity);
                if (view.m_status == PipelineCacheFileStatus::Ok) {
                    // ライブラリは塊を写さずに指すので、ライブラリが生きている間、塊を持ち続ける
                    m_previousBlob.assign(view.m_blob.begin(), view.m_blob.end());
                    const HRESULT result = m_libraryDevice->CreatePipelineLibrary(m_previousBlob.data(), m_previousBlob.size(), IID_PPV_ARGS(m_previousLibrary.GetAddressOf()));
                    if (FAILED(result)) {
                        m_previousLibrary.Reset();
                        m_previousBlob.clear();
                        if (IsExpectedLibraryMismatch(result)) {
                            ENGINE_LOG_INFO(std::format("Pipeline cache: {} is for another driver or GPU (hr=0x{:08X}); it is rebuilt.", pathText, static_cast<unsigned int>(result)));
                        }
                        else {
                            ENGINE_LOG_WARN(std::format("Pipeline cache: {} could not be opened (hr=0x{:08X}); it is rebuilt.", pathText, static_cast<unsigned int>(result)));
                        }
                    }
                    else {
                        (void)m_previousLibrary->QueryInterface(IID_PPV_ARGS(m_previousLibrary1.GetAddressOf()));
                    }
                }
                else if (view.m_status == PipelineCacheFileStatus::IdentityMismatch || view.m_status == PipelineCacheFileStatus::BadVersion) {
                    ENGINE_LOG_INFO(std::format("Pipeline cache: {} is {}; it is rebuilt.", pathText, GetPipelineCacheFileStatusName(view.m_status)));
                }
                else {
                    ENGINE_LOG_WARN(std::format("Pipeline cache: {} is {}; it is rebuilt.", pathText, GetPipelineCacheFileStatusName(view.m_status)));
                }
            }
            else {
                ENGINE_LOG_WARN(std::format("Pipeline cache: {} could not be read; it is rebuilt.", pathText));
            }
        }
        const HRESULT result = m_libraryDevice->CreatePipelineLibrary(nullptr, 0, IID_PPV_ARGS(m_currentLibrary.GetAddressOf()));
        if (FAILED(result)) {
            ENGINE_LOG_INFO(std::format("Pipeline cache: not used (an empty pipeline library cannot be created, hr=0x{:08X}).", static_cast<unsigned int>(result)));
            CloseDiskCache();
            return;
        }
        m_diskStats.m_isEnabled = true;
        ENGINE_LOG_INFO(std::format("Pipeline cache: {} ({}).", pathText, m_previousLibrary ? std::format("{} KB from the previous run", (m_previousBlob.size() + 1023) / 1024) : std::string("empty")));
    }

    bool PipelineStateCache::SaveDiskCache() {
        const std::lock_guard<std::mutex> lock(m_libraryMutex);
        if (!m_currentLibrary) {
            return false;
        }
        const SIZE_T size = m_currentLibrary->GetSerializedSize();
        std::vector<std::byte> blob(size);
        if (size > 0) {
            const HRESULT result = m_currentLibrary->Serialize(blob.data(), size);
            if (FAILED(result)) {
                ENGINE_LOG_ERROR(std::format("failed: ID3D12PipelineLibrary::Serialize (hr=0x{:08X}).", static_cast<unsigned int>(result)));
                return false;
            }
        }
        const std::vector<std::byte> file = BuildPipelineCacheFile(m_diskCacheIdentity, blob);
        std::error_code directoryError;
        std::filesystem::create_directories(m_diskCachePath.parent_path(), directoryError);
        FileWriteError writeError;
        if (!TryWriteFileAtomically(m_diskCachePath, std::span<const std::byte>(file), {}, &writeError)) {
            ENGINE_LOG_ERROR(std::format("failed: the pipeline cache could not be written to {} ({}).", WideToUtf8(m_diskCachePath.native()), DescribeFileWriteError(writeError)));
            return false;
        }
        ENGINE_LOG_INFO(std::format("Pipeline cache: {} pipeline states loaded, {} compiled ({:.1f} ms in total); saved {} pipeline states ({} KB).", m_diskStats.m_loadedCount,
            m_diskStats.m_compiledCount, m_diskStats.m_createMilliseconds, m_storedNames.size(), (file.size() + 1023) / 1024));
        return true;
    }

    void PipelineStateCache::CloseDiskCache() {
        m_previousLibrary1.Reset();
        m_previousLibrary.Reset();
        m_previousBlob.clear();
        m_currentLibrary.Reset();
        m_storedNames.clear();
        m_libraryDevice.Reset();
        m_diskStats.m_isEnabled = false;
        m_hasWarnedStoreFailure = false;
    }
} // namespace Engine
