#include "Engine/Render/AmbientOcclusionPass.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <format>
#include <optional>
#include <string>
#include <utility>

#include "Engine/Graphics/GpuMarkerScope.h"
#include "Engine/Graphics/GpuMemoryTracker.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/PipelineStateCache.h"
#include "Engine/Graphics/RenderTarget.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Render/SceneTargetPass.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/FileRead.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

#include "ThirdParty/DirectX-Headers/include/directx/d3dx12.h"

namespace Engine {
    namespace {
        // 計算のルートシグネチャ（DispatchRays の大域のルートシグネチャと、ぼかしの計算シェーダーで共用）のパラメーターの番号と register。
        // 描画の表（ShaderConstants.h）とは別のルートシグネチャなので、番号はここにだけ書く（FW12-GPU-001。7c-1 のスキンの計算と同じ決まり）
        constexpr UINT kParameterConstants = 0; ///< b11 の AO の定数（ルート CBV。AmbientOcclusionCB）
        constexpr UINT kParameterCount = 1;
        constexpr UINT kConstantsRegister = 11; ///< AmbientOcclusion.hlsli の AmbientOcclusionBuffer の b の番号（b10 はスキンの計算（RaytracingScene）が使っている）

        // 状態オブジェクトの export の名前（AmbientOcclusionLib.hlsl の [shader("...")] の関数の名前）と、空のヒットグループの名前
        constexpr const wchar_t* kRayGenerationExport = L"AmbientOcclusionRayGen";
        constexpr const wchar_t* kMissExport = L"AmbientOcclusionMiss";
        constexpr const wchar_t* kHitGroupExport = L"AmbientOcclusionHitGroup";
        constexpr UINT kPayloadSize = sizeof(float);       ///< AmbientOcclusionPayload（float 1 つ。シェーダーの設定の MaxPayloadSizeInBytes）
        constexpr UINT kAttributeSize = sizeof(float) * 2; ///< 三角形の当たりの属性（BuiltInTriangleIntersectionAttributes の重心の 2 つ。呼ばないが、設定には要る）
        constexpr UINT kMaxRecursionDepth = 1;             ///< レイ生成から TraceRay を 1 段だけ（ミスからは飛ばさない）

        // シェーダーテーブル（記録は識別子だけ。表の頭は D3D12_RAYTRACING_SHADER_TABLE_BYTE_ALIGNMENT（64）の倍数、記録の幅は
        // D3D12_RAYTRACING_SHADER_RECORD_BYTE_ALIGNMENT（32）の倍数。崩すと DispatchRays の記録で #1161）
        constexpr UINT kShaderRecordSize = D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES;
        constexpr UINT kShaderTableAlignment = D3D12_RAYTRACING_SHADER_TABLE_BYTE_ALIGNMENT;
        constexpr UINT kRayGenerationRecordOffset = 0;
        constexpr UINT kMissRecordOffset = kShaderTableAlignment;
        constexpr UINT kHitGroupRecordOffset = kShaderTableAlignment * 2;
        constexpr UINT kShaderTableSize = kShaderTableAlignment * 3;
        static_assert(kShaderRecordSize % D3D12_RAYTRACING_SHADER_RECORD_BYTE_ALIGNMENT == 0);
        static_assert(kShaderRecordSize <= kShaderTableAlignment);

        constexpr DXGI_FORMAT kOcclusionFormat = DXGI_FORMAT_R8_UNORM; ///< AO の的の形式（届いた割合の 0〜1。8 ビットで足りる）
        constexpr std::uint32_t kBlurGroupSize = 8;                    ///< ぼかしの計算シェーダーの 1 つのグループの画素の数（1 辺。AmbientOcclusion.hlsli の AO_BLUR_GROUP_SIZE と同じ）
        constexpr UINT kFullScreenVertexCount = 3;                     ///< 全画面の三角形の頂点の数（FullScreenVS が SV_VertexID 0〜2 から作る）
        static_assert(PostEffectSettings::kMaxAmbientOcclusionRayCount == 16, "AmbientOcclusion.hlsli の AO_MAX_RAY_COUNT と同じにする");
        static_assert(sizeof(AmbientOcclusionCB) <= UploadRing::kDefaultAlignment, "AO の定数は、リングの定数の 1 枠（256 バイト）に収める（Draw が枠の数で残りを数える）");
    } // namespace

    AmbientOcclusionPass::AmbientOcclusionPass(SceneTargetPass& sceneTargetPass) : m_sceneTargetPass(&sceneTargetPass) {}

    AmbientOcclusionPass::~AmbientOcclusionPass() { Finalize(); }

    bool AmbientOcclusionPass::Initialize(GraphicsDevice& device, RenderSystem& renderSystem) {
        m_applyShader = renderSystem.GetStandardShader(StandardShader::AmbientOcclusion);
        if (m_applyShader == nullptr) {
            ENGINE_LOG_ERROR("failed: the standard ambient occlusion shader is not loaded.");
            Finalize();
            return false;
        }
        m_pipelineStates = &renderSystem.GetPipelineStateCache();
        m_device = &device;
        if (!device.IsRayQuerySupported()) {
            // 対応していない GPU（内蔵の Intel など）: 専用のパイプラインも的も作らない（Draw は何もしない。AO を頼まれたら RenderSystem が Warn を 1 回出して off にする）
            ENGINE_LOG_INFO("Ambient occlusion pipeline: not created (the GPU does not support raytracing).");
            return true;
        }
        const std::filesystem::path& shaderDirectory = renderSystem.GetShaderDirectory();
        if (!CreateRootSignature() || !CreateStateObject(shaderDirectory) || !CreateShaderTable() || !CreateBlurPipelineState(shaderDirectory) || !CreateApplyPipelineStates() ||
            !CreateTextures(RenderViewId::Main, renderSystem.GetOutputWidth(), renderSystem.GetOutputHeight())) {
            Finalize();
            return false;
        }
        ENGINE_LOG_INFO("Ambient occlusion pipeline: created (a state object with a ray generation shader, a miss shader and an empty hit group; a 192-byte shader table).");
#if ENGINE_DEBUG_TOOLS
        // 途中の的の窓に、メインの視点の AO の的（生とぼかした物。R8）を出す（9e1 の a⑤。AO を描かないフレームは、前に描いた中身のまま）
        const auto registerOcclusion = [this, &renderSystem](const char* name, OcclusionTexture ViewTextures::* member) {
            renderSystem.RegisterDebugTarget({ name, DebugTargetViewMode::SingleChannel, [this, member] {
                                                  ViewTextures& textures = m_viewTextures[static_cast<std::size_t>(RenderViewId::Main)];
                                                  OcclusionTexture& texture = textures.*member;
                                                  return texture.m_tracked.m_resource != nullptr ? DebugTargetSource{ &texture.m_tracked, texture.m_srv.m_index, textures.m_width, textures.m_height } : DebugTargetSource{};
                                              } });
        };
        registerOcclusion("AmbientOcclusionRaw", &ViewTextures::m_rawOcclusion);
        registerOcclusion("AmbientOcclusionBlurred", &ViewTextures::m_blurredOcclusion);
#endif
        return true;
    }

    void AmbientOcclusionPass::Finalize() {
        if (m_device != nullptr) {
            // GPU がまだ使っているかもしれないので、全部を遅延解放で手放す（FW12-GPU-003。落ちたデバイスの物は ReleaseLater が捨てる）
            for (ViewTextures& textures : m_viewTextures) {
                ReleaseTextures(textures);
                textures.m_hasWarnedResizeFailure = false;
            }
            m_device->ReleaseLater(std::move(m_blurPipelineState));
            m_device->ReleaseLater(std::move(m_shaderTable));
            m_device->ReleaseLater(std::move(m_stateObject));
            m_device->ReleaseLater(std::move(m_rootSignature));
        }
        m_blurPipelineState.Reset();
        m_shaderTable.Reset();
        m_stateObject.Reset();
        m_rootSignature.Reset();
        m_applyShader.reset();
        m_pipelineStates = nullptr;
        m_device = nullptr;
    }

    void AmbientOcclusionPass::Draw(RenderContext& context) {
        const RenderView& view = context.GetView();
        // AO の的は、今の視点の組（8c-2）
        ViewTextures& textures = m_viewTextures[static_cast<std::size_t>(context.m_viewFrame.m_id)];
        // AO が off、対応していない GPU、的を作り直せていない、場面の TLAS が無い（RenderSystem が印を下ろしている）フレームは、D3D12 を 1 回も呼ばない
        if (!context.m_viewFrame.m_isAmbientOcclusionActive || !IsPipelineCreated() || !HasTextures(textures) || !context.m_sceneAccelerationStructureSrvIndex) {
            return;
        }
        RenderTarget* const sceneTarget = m_sceneTargetPass->FindActiveTarget(context);
        if (sceneTarget == nullptr) {
            return; // 場面の的が無い（作り直しに失敗した）フレームは、場面を出力に描いていて、深度を読めない
        }
        // パスの並びの誤り（場面の物を描くパスの後、PostEffectPass の前）を見つける: 今の描く先は場面の的のはず
        ENGINE_ASSERT(context.m_target == sceneTarget, "AmbientOcclusionPass must be drawn onto the scene target (register it after the scene passes and before PostEffectPass).");
        const RenderTargetDesc& targetDesc = sceneTarget->GetDesc();
        if (targetDesc.m_width != textures.m_width || targetDesc.m_height != textures.m_height) {
            return; // 的の大きさが場面の的と違う（作り直しの途中）フレームは描かない
        }
        // 投影の逆行列が作れないカメラ（投影が壊れている）では描かない（SkyPass と同じ）
        bool isInvertible = false;
        const Matrix inverseViewProjection = (view.m_view * view.m_projection).Inverse(&isInvertible);
        if (!isInvertible) {
            return;
        }
        const PostEffectSettings& settings = view.m_postEffects;
        ID3D12GraphicsCommandList4* const commandList = context.m_raytracingCommandList;
        ResourceStateTracker& tracker = context.m_stateTracker;

        // 1. 定数（b11）をリングに書く（DispatchRays とぼかしの Dispatch が同じ物を読む）
        AmbientOcclusionCB constants;
        constants.g_aoInverseViewProjection = inverseViewProjection;
        constants.g_aoView = view.m_view;
        constants.g_aoCameraPosition = view.m_position;
        constants.g_aoRadius = settings.m_ambientOcclusionRadius;
        constants.g_aoStrength = settings.m_ambientOcclusionStrength;
        constants.g_aoRayCount = std::clamp(settings.m_ambientOcclusionRayCount, 1u, PostEffectSettings::kMaxAmbientOcclusionRayCount);
        constants.g_aoWidth = textures.m_width;
        constants.g_aoHeight = textures.m_height;
        // 深さ 1 の所の 1 画素のワールドの大きさ（RenderSystem が FrameCB に書く式と同じ。原点のずらしに掛ける）
        const float projectionScaleY = view.m_projection.Get(1, 1);
        constants.g_aoPixelSizePerDepth = projectionScaleY > 0.0f ? 2.0f / (projectionScaleY * static_cast<float>(textures.m_height)) : 0.0f;
        constants.g_aoAccelerationStructureIndex = *context.m_sceneAccelerationStructureSrvIndex;
        constants.g_aoOutputTextureIndex = textures.m_rawOcclusion.m_uav.m_index;
        constants.g_aoSourceTextureIndex = textures.m_rawOcclusion.m_srv.m_index;
        constants.g_aoBlurOutputTextureIndex = textures.m_blurredOcclusion.m_uav.m_index;
        // 区画の残りを数えてから切り出す: 粒（ParticlePass）が区画の終わりに残す定数の 1 枠（PostEffectPass の PostEffectCB の分）を、間に入ったこのパスが
        // 使わないように、自分の 1 枠と後の 1 枠の 2 枠に足りなければ、このフレームは AO を描かない（Warn を 1 回。FW12-GPU-004。7c-2 のレビューの直し）。
        // 残りは、後の物のために残す枠（Debug で編集用の視点を描くフレームの、メインの視点では、編集用の視点の定数の分。8c-2）を除いて数える
        UploadRing& ring = context.m_device.GetUploadRing();
        if (context.GetUsableRingBytes(UploadRing::kDefaultAlignment) < 2 * UploadRing::kDefaultAlignment) {
            if (!m_hasWarnedRingFull) {
                ENGINE_LOG_WARN("The upload ring is nearly full; ambient occlusion is skipped for the frames that have no room for its constants.");
                m_hasWarnedRingFull = true;
            }
            return;
        }
        const std::optional<UploadAllocation> allocation = ring.TryAllocate(sizeof(AmbientOcclusionCB));
        if (!allocation) {
            return; // リングが溢れた（Error は UploadRing が出す。上で数えたので、ふつうは起きない）。このフレームは AO なし
        }
        // 深度は 1 サンプルの的で読む（レイ生成は Texture2D で読む）。多重サンプル（MSAA）の場面は、深度のサンプル 0 を 1 サンプルの深度の的へ写してから読む
        // （SceneTargetPass::ResolveDepth。区切りは MsaaDepthResolve。9aa。写した後の描く先は深度の的なので、4. で場面の的を置き直す）。1 サンプルの場面は、場面の的の
        // 深度をそのまま読む（何も記録しない）
        RenderTarget& depthSource = m_sceneTargetPass->ResolveDepth(context, *sceneTarget);
        constants.g_aoDepthTextureIndex = depthSource.GetDepthSrvIndex();
        std::memcpy(allocation->m_cpu, &constants, sizeof(constants));

        // 2. DispatchRays: 読む深度を読む状態へ（DSV に置いたままでよい。Dispatch は描く先を見ない）、生の AO を書く状態へ遷移させてから、
        //    計算のルートシグネチャ、状態オブジェクト、定数を置いて、画素ごとに光線を飛ばす（レイ生成 1 記録、ミス 1 記録、ヒットグループ 1 記録）
        {
            const GpuMarkerScope marker(context.m_device, context.m_commandList, L"AmbientOcclusionRays");
            tracker.Transition(depthSource.GetDepth(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            tracker.Transition(textures.m_rawOcclusion.m_tracked, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            tracker.Flush(context.m_commandList);
            commandList->SetComputeRootSignature(m_rootSignature.Get());
            commandList->SetPipelineState1(m_stateObject.Get());
            commandList->SetComputeRootConstantBufferView(kParameterConstants, allocation->m_gpu);
            const D3D12_GPU_VIRTUAL_ADDRESS table = m_shaderTable->GetGPUVirtualAddress();
            D3D12_DISPATCH_RAYS_DESC dispatch{};
            dispatch.RayGenerationShaderRecord = { table + kRayGenerationRecordOffset, kShaderRecordSize };
            dispatch.MissShaderTable = { table + kMissRecordOffset, kShaderRecordSize, kShaderRecordSize };
            dispatch.HitGroupTable = { table + kHitGroupRecordOffset, kShaderRecordSize, kShaderRecordSize };
            dispatch.Width = textures.m_width;
            dispatch.Height = textures.m_height;
            dispatch.Depth = 1;
            commandList->DispatchRays(&dispatch);
        }

        // 3. ぼかし: 生の AO を読む状態へ（書き終わりを待つ遷移）、ぼかした AO を書く状態へ遷移させて、計算シェーダーを流す（ルートシグネチャと定数は置いたまま）
        {
            const GpuMarkerScope marker(context.m_device, context.m_commandList, L"AmbientOcclusionBlur");
            tracker.Transition(textures.m_rawOcclusion.m_tracked, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            tracker.Transition(textures.m_blurredOcclusion.m_tracked, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            tracker.Flush(context.m_commandList);
            commandList->SetPipelineState(m_blurPipelineState.Get());
            commandList->Dispatch((textures.m_width + kBlurGroupSize - 1) / kBlurGroupSize, (textures.m_height + kBlurGroupSize - 1) / kBlurGroupSize, 1);
        }

        // 4. 掛ける: ぼかした AO を PS で読む状態へ遷移させ、場面の的を描く先に置き直し（BindTarget が、深度の DEPTH_WRITE への遷移と一緒に 1 回で出す。多重サンプルの場面は、
        //    深度を解決で読んだ PIXEL_SHADER_RESOURCE から戻し、全画面の三角形が画素の全部のサンプルに同じ AO を掛ける）、
        //    番号 5 にぼかした AO を置いて、掛け算のブレンドの全画面の三角形を描く（「AO だけを見る」なら、混ぜずにそのまま出す）
        {
            const GpuMarkerScope marker(context.m_device, context.m_commandList, L"AmbientOcclusionApply");
            tracker.Transition(textures.m_blurredOcclusion.m_tracked, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            context.BindTarget(*sceneTarget);
            context.m_commandList->SetGraphicsRoot32BitConstant(kRootParameterTextureIndices, textures.m_blurredOcclusion.m_srv.m_index, kPostEffectSourceTextureSlot);
            context.m_commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            PipelineStateKey key{};
            key.m_shader = m_applyShader.get();
            key.m_shaderVersion = m_applyShader->GetVersion();
            key.m_rasterizer = RasterizerStateType::CullBack;
            key.m_depthStencil = DepthStencilStateType::ReadOnly;
            key.m_blend = settings.m_shouldShowAmbientOcclusionOnly ? BlendStateType::Opaque : BlendStateType::Multiply;
            key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            key.m_renderTargetFormat = context.GetTargetColorFormat();
            key.m_depthFormat = context.GetTargetDepthFormat();
            key.m_sampleCount = context.GetTargetSampleCount();
            ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreate(key);
            if (pipelineState == nullptr) {
                return; // 作れない鍵（Error は PipelineStateCache が鍵ごとに 1 回出す）
            }
            context.m_commandList->SetPipelineState(pipelineState);
            context.m_commandList->DrawInstanced(kFullScreenVertexCount, 1, 0, 0);
        }
        // ここで描く先は場面の的のまま（深度は DEPTH_WRITE）。生の AO は NON_PIXEL_SHADER_RESOURCE、ぼかした AO は PIXEL_SHADER_RESOURCE で終わる（次のフレームが遷移させる。
        // 多重サンプルの場面の、解決した深度の的は NON_PIXEL_SHADER_RESOURCE で終わる）
    }

    void AmbientOcclusionPass::OnResize(RenderViewId view, int width, int height) {
        if (m_device == nullptr || !IsPipelineCreated() || view >= RenderViewId::Count) {
            return; // 対応していない GPU では的を持たない
        }
        // view の視点の組を作り直す（編集用の視点の組は、最初の呼び出しで作る。8c-2）
        ViewTextures& textures = m_viewTextures[static_cast<std::size_t>(view)];
        const bool isReady = CreateTextures(view, width, height);
        if (!isReady && !textures.m_hasWarnedResizeFailure) {
            ENGINE_LOG_WARN(std::format("the ambient occlusion textures ({} view) cannot be resized for {} x {}; ambient occlusion is skipped until they can be.", GetRenderViewName(view), width, height));
        }
        textures.m_hasWarnedResizeFailure = !isReady;
    }

    bool AmbientOcclusionPass::CreateRootSignature() {
        // ルート CBV 1 本（b11 の AO の定数）だけ。深度、TLAS、AO の的は Bindless で引くので、記述子テーブルは置かない（旗が要る。7a と同じ。
        // 付け忘れると、状態オブジェクトの作成が #1194 で失敗する）。サンプラーは使わない（画素どおりに Load で読む）
        CD3DX12_ROOT_PARAMETER1 parameter{};
        parameter.InitAsConstantBufferView(kConstantsRegister);
        CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC desc{};
        desc.Init_1_1(kParameterCount, &parameter, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED);
        Microsoft::WRL::ComPtr<ID3DBlob> blob;
        Microsoft::WRL::ComPtr<ID3DBlob> error;
        HRESULT result = D3DX12SerializeVersionedRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1_1, blob.GetAddressOf(), error.GetAddressOf());
        if (FAILED(result)) {
            const std::string reason = error ? std::string(static_cast<const char*>(error->GetBufferPointer()), error->GetBufferSize()) : std::string();
            ENGINE_LOG_ERROR(std::format("failed: D3DX12SerializeVersionedRootSignature for ambient occlusion (hr=0x{:08X}). {}", static_cast<unsigned int>(result), reason));
            return false;
        }
        result = m_device->GetDevice()->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(m_rootSignature.GetAddressOf()));
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateRootSignature for ambient occlusion (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            return false;
        }
        (void)m_rootSignature->SetName(L"AmbientOcclusionRootSignature");
        return true;
    }

    bool AmbientOcclusionPass::CreateStateObject(const std::filesystem::path& shaderDirectory) {
        const std::filesystem::path path = shaderDirectory / "AmbientOcclusionLib.cso";
        const std::optional<std::string> code = TryReadFile(path);
        if (!code) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the ambient occlusion library ({}).", PathToUtf8(path)));
            return false;
        }
        // 専用のパイプラインは、PSO ではなく状態オブジェクト（サブオブジェクトの束）で作る。描画の PSO の「1 本の VS と 1 本の PS」と違い、ライブラリの中の
        // 関数（export）を名前で選び、当たりのシェーダーはヒットグループにまとめ、ペイロードの大きさと再帰の深さを設定として渡す
        CD3DX12_STATE_OBJECT_DESC desc(D3D12_STATE_OBJECT_TYPE_RAYTRACING_PIPELINE);
        auto* const library = desc.CreateSubobject<CD3DX12_DXIL_LIBRARY_SUBOBJECT>();
        const D3D12_SHADER_BYTECODE bytecode{ code->data(), code->size() };
        library->SetDXILLibrary(&bytecode);
        library->DefineExport(kRayGenerationExport);
        library->DefineExport(kMissExport);
        // 空のヒットグループ（シェーダーを持たない）。光線は FORCE_OPAQUE（any hit を呼ばない）と SKIP_CLOSEST_HIT_SHADER（クローゼストヒットを呼ばない）で
        // 飛ばすので、当たった光線はペイロードをそのまま（0 = 届かなかった）返す。表に識別子を置くために、名前だけ持つ
        auto* const hitGroup = desc.CreateSubobject<CD3DX12_HIT_GROUP_SUBOBJECT>();
        hitGroup->SetHitGroupExport(kHitGroupExport);
        hitGroup->SetHitGroupType(D3D12_HIT_GROUP_TYPE_TRIANGLES);
        auto* const shaderConfig = desc.CreateSubobject<CD3DX12_RAYTRACING_SHADER_CONFIG_SUBOBJECT>();
        shaderConfig->Config(kPayloadSize, kAttributeSize);
        auto* const pipelineConfig = desc.CreateSubobject<CD3DX12_RAYTRACING_PIPELINE_CONFIG_SUBOBJECT>();
        pipelineConfig->Config(kMaxRecursionDepth);
        auto* const globalRootSignature = desc.CreateSubobject<CD3DX12_GLOBAL_ROOT_SIGNATURE_SUBOBJECT>();
        globalRootSignature->SetRootSignature(m_rootSignature.Get());
        const HRESULT result = m_device->GetRaytracingDevice()->CreateStateObject(desc, IID_PPV_ARGS(m_stateObject.GetAddressOf()));
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device5::CreateStateObject for ambient occlusion (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            return false;
        }
        (void)m_stateObject->SetName(L"AmbientOcclusionStateObject");
        return true;
    }

    bool AmbientOcclusionPass::CreateShaderTable() {
        // 識別子（export ごとの 32 バイト）を、状態オブジェクトから取って表に並べる。局所のルートシグネチャが無いので、記録は識別子だけ
        Microsoft::WRL::ComPtr<ID3D12StateObjectProperties> properties;
        HRESULT result = m_stateObject.As(&properties);
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12StateObjectProperties is not available (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            return false;
        }
        std::array<std::byte, kShaderTableSize> table{};
        for (const auto& [exportName, offset] : { std::pair{ kRayGenerationExport, kRayGenerationRecordOffset }, std::pair{ kMissExport, kMissRecordOffset }, std::pair{ kHitGroupExport, kHitGroupRecordOffset } }) {
            const void* const identifier = properties->GetShaderIdentifier(exportName);
            if (identifier == nullptr) {
                ENGINE_LOG_ERROR(std::format("failed: ID3D12StateObjectProperties::GetShaderIdentifier ({}) returned null.", WideToUtf8(exportName)));
                return false;
            }
            std::memcpy(table.data() + offset, identifier, kShaderRecordSize);
        }
        // アップロードのヒープのバッファ 1 本に 1 回書く（GPU は DispatchRays のたびに読む。識別子は状態オブジェクトが生きている間は変わらない）
        const CD3DX12_HEAP_PROPERTIES heap(D3D12_HEAP_TYPE_UPLOAD);
        const CD3DX12_RESOURCE_DESC desc = CD3DX12_RESOURCE_DESC::Buffer(kShaderTableSize);
        result = m_device->GetDevice()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(m_shaderTable.GetAddressOf()));
        TrackGpuMemory(m_shaderTable.Get(), GpuMemoryCategory::Upload); // 見積もりに数える（失敗して空なら何もしない。Backlog 13）
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommittedResource for the ambient occlusion shader table (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            return false;
        }
        (void)m_shaderTable->SetName(L"AmbientOcclusionShaderTable");
        void* mapped = nullptr;
        result = m_shaderTable->Map(0, nullptr, &mapped);
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Resource::Map for the ambient occlusion shader table (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            return false;
        }
        std::memcpy(mapped, table.data(), table.size());
        m_shaderTable->Unmap(0, nullptr);
        return true;
    }

    bool AmbientOcclusionPass::CreateBlurPipelineState(const std::filesystem::path& shaderDirectory) {
        const std::filesystem::path path = shaderDirectory / "AmbientOcclusionBlurCS.cso";
        const std::optional<std::string> code = TryReadFile(path);
        if (!code) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the ambient occlusion blur compute shader ({}).", PathToUtf8(path)));
            return false;
        }
        D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline{};
        pipeline.pRootSignature = m_rootSignature.Get();
        pipeline.CS = { code->data(), code->size() };
        const HRESULT result = m_device->GetDevice()->CreateComputePipelineState(&pipeline, IID_PPV_ARGS(m_blurPipelineState.GetAddressOf()));
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateComputePipelineState for the ambient occlusion blur (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            return false;
        }
        (void)m_blurPipelineState->SetName(L"PSO AmbientOcclusionBlurCS");
        return true;
    }

    bool AmbientOcclusionPass::CreateApplyPipelineStates() {
        // 掛ける PSO（Multiply）と「AO だけを見る」の PSO（Opaque）を、場面の的の形式で作っておく（最初のフレームの遅れを避ける。Draw の鍵は今の描く先から取る）
        const RenderTarget& sceneTarget = m_sceneTargetPass->GetSceneTarget();
        if (!sceneTarget.IsCreated()) {
            return true; // 場面の的を作れていない（起動のときに多重サンプルの的を作れなかった。9aa）: 形式が無いので作らない（作れたら、最初に描くときに作る）
        }
        for (const BlendStateType blend : { BlendStateType::Multiply, BlendStateType::Opaque }) {
            PipelineStateKey key{};
            key.m_shader = m_applyShader.get();
            key.m_shaderVersion = m_applyShader->GetVersion();
            key.m_rasterizer = RasterizerStateType::CullBack; // 全画面の三角形は画面の上で時計回り（表）
            key.m_depthStencil = DepthStencilStateType::ReadOnly;
            key.m_blend = blend;
            key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            key.m_renderTargetFormat = sceneTarget.GetColorFormat();
            key.m_depthFormat = sceneTarget.GetDepthFormat();
            key.m_sampleCount = sceneTarget.GetSampleCount();
            if (m_pipelineStates->FindOrCreate(key) == nullptr) {
                return false; // Error は PipelineStateCache が出す
            }
        }
        return true;
    }

    bool AmbientOcclusionPass::CreateTextures(RenderViewId view, int width, int height) {
        ViewTextures& textures = m_viewTextures[static_cast<std::size_t>(view)];
        ReleaseTextures(textures);
        if (width <= 0 || height <= 0) {
            ENGINE_LOG_ERROR(std::format("failed: the ambient occlusion textures need a positive size ({} x {}).", width, height));
            return false;
        }
        // 資源の名前（PIX と RenderDoc で見分ける）は、視点ごとに分ける（8c-2）
        const bool isEditorView = view == RenderViewId::Editor;
        if (!CreateTexture(textures.m_rawOcclusion, static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), isEditorView ? L"AmbientOcclusionRawEditor" : L"AmbientOcclusionRaw") ||
            !CreateTexture(textures.m_blurredOcclusion, static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height),
                isEditorView ? L"AmbientOcclusionBlurredEditor" : L"AmbientOcclusionBlurred")) {
            ReleaseTextures(textures);
            return false;
        }
        textures.m_width = static_cast<std::uint32_t>(width);
        textures.m_height = static_cast<std::uint32_t>(height);
        return true;
    }

    bool AmbientOcclusionPass::CreateTexture(OcclusionTexture& texture, std::uint32_t width, std::uint32_t height, const wchar_t* name) {
        ID3D12Device* const device = m_device->GetDevice();
        // レイ生成と計算シェーダーが UAV で書き、計算シェーダーと掛ける PS が SRV で読む。UNORDERED_ACCESS で作り、遷移は Draw が Tracker で張る
        // （テクスチャはバッファと違って COMMON へ減衰しないので、状態を TrackedResource で追う。FW12-GPU-005）
        const CD3DX12_HEAP_PROPERTIES heap(D3D12_HEAP_TYPE_DEFAULT);
        const CD3DX12_RESOURCE_DESC desc = CD3DX12_RESOURCE_DESC::Tex2D(kOcclusionFormat, width, height, 1, 1, 1, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
        const HRESULT result = device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(texture.m_tracked.m_resource.GetAddressOf()));
        TrackGpuMemory(texture.m_tracked.m_resource.Get(), GpuMemoryCategory::RenderTarget); // 見積もりに数える（失敗して空なら何もしない。Backlog 13）
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommittedResource for an ambient occlusion texture ({} x {}, hr=0x{:08X}).", width, height, static_cast<unsigned int>(result)));
            return false;
        }
        texture.m_tracked.m_state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        (void)texture.m_tracked.m_resource->SetName(name);
        const std::optional<GpuDescriptor> srv = m_device->GetGpuDescriptorHeap().TryAllocate();
        const std::optional<GpuDescriptor> uav = srv ? m_device->GetGpuDescriptorHeap().TryAllocate() : std::nullopt;
        if (!uav) {
            if (srv) {
                m_device->FreeDescriptorLater(*srv);
            }
            return false; // Error は GpuDescriptorHeap が出す
        }
        texture.m_srv = *srv;
        texture.m_uav = *uav;
        device->CreateShaderResourceView(texture.m_tracked.m_resource.Get(), nullptr, texture.m_srv.m_cpu);
        D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
        uavDesc.Format = kOcclusionFormat;
        uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
        device->CreateUnorderedAccessView(texture.m_tracked.m_resource.Get(), nullptr, &uavDesc, texture.m_uav.m_cpu);
        return true;
    }

    void AmbientOcclusionPass::ReleaseTextures(ViewTextures& textures) {
        ENGINE_ASSERT(m_device != nullptr, "AmbientOcclusionPass::ReleaseTextures is called before Initialize.");
        for (OcclusionTexture* const texture : { &textures.m_rawOcclusion, &textures.m_blurredOcclusion }) {
            m_device->FreeDescriptorLater(texture->m_srv);
            m_device->FreeDescriptorLater(texture->m_uav);
            m_device->ReleaseLater(std::move(texture->m_tracked.m_resource));
            *texture = OcclusionTexture{};
        }
        textures.m_width = 0;
        textures.m_height = 0;
    }

    bool AmbientOcclusionPass::HasTextures(const ViewTextures& textures) { return textures.m_rawOcclusion.m_tracked.m_resource != nullptr && textures.m_blurredOcclusion.m_tracked.m_resource != nullptr; }
} // namespace Engine
