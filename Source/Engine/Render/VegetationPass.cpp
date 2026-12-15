#include "Engine/Render/VegetationPass.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include <d3d12.h>

#include "Engine/Graphics/ComputeShader.h"
#include "Engine/Graphics/GpuBuffer.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/PipelineStateCache.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Graphics/Texture.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Graphics/Vegetation/VegetationWind.h"
#include "Engine/Render/HiZPass.h"
#include "Engine/Render/MaterialBindings.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/Math/ColorSpace.h"

namespace Engine {
    namespace {
        // 引数の並びは D3D12 の物と同じ（ExecuteIndirect が、バッファの中身をそのまま読む）
        static_assert(sizeof(VegetationDrawArguments) == sizeof(D3D12_DRAW_INDEXED_ARGUMENTS) &&
                      offsetof(VegetationDrawArguments, m_indexCount) == offsetof(D3D12_DRAW_INDEXED_ARGUMENTS, IndexCountPerInstance) &&
                      offsetof(VegetationDrawArguments, m_instanceCount) == offsetof(D3D12_DRAW_INDEXED_ARGUMENTS, InstanceCount) &&
                      offsetof(VegetationDrawArguments, m_startIndex) == offsetof(D3D12_DRAW_INDEXED_ARGUMENTS, StartIndexLocation) &&
                      offsetof(VegetationDrawArguments, m_baseVertex) == offsetof(D3D12_DRAW_INDEXED_ARGUMENTS, BaseVertexLocation) &&
                      offsetof(VegetationDrawArguments, m_startInstance) == offsetof(D3D12_DRAW_INDEXED_ARGUMENTS, StartInstanceLocation) &&
                      kVegetationDrawInstanceCountOffset == offsetof(D3D12_DRAW_INDEXED_ARGUMENTS, InstanceCount),
            "VegetationDrawArguments must match D3D12_DRAW_INDEXED_ARGUMENTS.");

        /// @brief カリングの計算シェーダーの、1 つの群のスレッドの数（VegetationCullCS.hlsl の VEGETATION_CULL_GROUP_SIZE と同じ）。
        constexpr std::uint32_t kCullThreadGroupSize = 64;
        /// @brief カリングの計算シェーダーの資源の番号（b12）の並び（VegetationCullCS.hlsl の VEGETATION_CULL_*_SLOT と同じ）。
        constexpr std::uint32_t kCullInstancesSlot = 0;
        constexpr std::uint32_t kCullVisibleSlot = 1;
        constexpr std::uint32_t kCullArgumentsSlot = 2;
        constexpr std::uint32_t kCullHiZSlot = 3; ///< 深度の山（SRV。山の無いフレームは 0 を置き、シェーダーは読まない。DOD-2 の ⑦）
        constexpr std::uint32_t kCullIndexCount = 4;
        static_assert(kCullIndexCount <= kComputeIndexCount, "the cull shader uses more resource indices than the compute root signature has.");
        // 流す群の数（インスタンスの数 ÷ スレッドの数の切り上げ）は、1 つの次元の上限に収まる
        static_assert((VegetationInstanceTable::kMaxInstances + kCullThreadGroupSize - 1) / kCullThreadGroupSize <= D3D12_CS_DISPATCH_MAX_THREAD_GROUPS_PER_DIMENSION,
            "the cull dispatch must fit in one dimension.");

        /// @brief 要求のバッファが、要る大きさを持つか（持たない要求は描かない。Component の作り方の誤りを、範囲の外の読み書きにしない）。
        [[nodiscard]] bool HasEnoughBufferSpace(const VegetationItem& item, std::uint32_t groupCount) {
            const std::uint64_t visibleCount = static_cast<std::uint64_t>(item.m_instanceCapacity) * groupCount;
            return item.m_instances->GetElementSize() == sizeof(VegetationInstance) && item.m_instances->GetElementCount() >= item.m_instanceCount &&
                   item.m_visibleInstances->IsUnorderedAccess() && item.m_visibleInstances->GetElementSize() == sizeof(std::uint32_t) && item.m_visibleInstances->GetElementCount() >= visibleCount &&
                   item.m_drawArguments->IsUnorderedAccess() && item.m_drawArguments->GetKind() == GpuBufferKind::Raw &&
                   item.m_drawArguments->GetByteSize() >= static_cast<std::uint64_t>(groupCount) * sizeof(VegetationDrawArguments) &&
                   item.m_drawArgumentsTemplate != nullptr && item.m_drawArgumentsTemplate->GetKind() == GpuBufferKind::Raw &&
                   item.m_drawArgumentsTemplate->GetByteSize() >= static_cast<std::uint64_t>(groupCount) * sizeof(VegetationDrawArguments);
        }
    } // namespace

    VegetationPass::~VegetationPass() { Finalize(); }

    bool VegetationPass::Initialize(GraphicsDevice& device, RenderSystem& renderSystem) {
        if (m_device != nullptr) {
            return true;
        }
        m_device = &device;
        // シェーダーと PSO の表と白は、RenderSystem が持つ物を借りる（RenderSystem はパスを終えてから手放す）。PSO は最初に描くときに作る
        m_shader = renderSystem.GetStandardShader(StandardShader::Vegetation);
        m_pipelineStates = &renderSystem.GetPipelineStateCache();
        m_whiteTexture = &renderSystem.GetWhiteTexture();
        if (m_shader == nullptr) {
            ENGINE_LOG_ERROR("failed: the standard vegetation shader is not loaded.");
            Finalize();
            return false;
        }
        // 草木の影の深度のシェーダー（b③。無ければ影を落とさない。Error は出さない: 標準のシェーダーの読み込みが、無い .cso を Error にする）
        m_shadowShader = renderSystem.GetStandardShader(StandardShader::VegetationShadow);
        // 木の版（b③ の風。無ければ木の型を描かない。Error は標準のシェーダーの読み込みが出す）
        m_treeShader = renderSystem.GetStandardShader(StandardShader::VegetationTree);
        m_treeShadowShader = renderSystem.GetStandardShader(StandardShader::VegetationTreeShadow);
        // 流れるノイズの絵（作れなければ Error を出し、波なしで揺らす）
        {
            const std::vector<std::uint8_t> pixels = BuildVegetationWindNoise(0x9E2Bu);
            auto noise = std::make_unique<Texture>();
            if (noise->Create(device, kVegetationWindNoiseSize, kVegetationWindNoiseSize, pixels, false, L"VegetationWindNoise", TextureColorSpace::Data)) {
                m_windNoise = std::move(noise);
            }
        }
        m_cullShader = renderSystem.LoadEngineComputeShader("VegetationCullCS");
        if (m_cullShader == nullptr) {
            Finalize(); // Error は RenderSystem が出す
            return false;
        }
        // ExecuteIndirect の形: 引数は DrawIndexedInstanced の 1 つだけ（ルートの引数を変えないので、ルートシグネチャは渡さない）
        D3D12_INDIRECT_ARGUMENT_DESC argument{};
        argument.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED;
        D3D12_COMMAND_SIGNATURE_DESC signatureDesc{};
        signatureDesc.ByteStride = sizeof(VegetationDrawArguments);
        signatureDesc.NumArgumentDescs = 1;
        signatureDesc.pArgumentDescs = &argument;
        const HRESULT result = device.GetDevice()->CreateCommandSignature(&signatureDesc, nullptr, IID_PPV_ARGS(m_commandSignature.GetAddressOf()));
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommandSignature for the vegetation pass (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            Finalize();
            return false;
        }
        (void)m_commandSignature->SetName(L"VegetationPass.DrawIndexed");
        // 影を落とす描き手として登録する（ShadowPass が影の束で呼ぶ。b③）
        if (m_shadowShader != nullptr) {
            renderSystem.AddShadowCasterDrawer(this);
            m_renderSystem = &renderSystem;
        }
        return true;
    }

    void VegetationPass::Finalize() {
        if (m_renderSystem != nullptr) {
            m_renderSystem->RemoveShadowCasterDrawer(this);
            m_renderSystem = nullptr;
        }
        m_shadowShader.reset();
        m_treeShader.reset();
        m_treeShadowShader.reset();
        m_windNoise.reset();
        if (m_device != nullptr) {
            // GPU がまだ使っているかもしれないので、遅延解放で手放す（FW12-GPU-003）
            m_device->ReleaseLater(std::move(m_commandSignature));
        }
        m_commandSignature.Reset();
        m_prepared.clear();
        m_cullShader.reset();
        m_shader.reset();
        m_whiteTexture = nullptr;
        m_pipelineStates = nullptr;
        m_device = nullptr;
    }

    void VegetationPass::Draw(RenderContext& context) {
        const std::span<const VegetationItem> items = context.m_frame.m_queue.GetVegetationItems();
        if (items.empty()) {
            return; // 草木の無いフレームは、D3D12 を呼ばない
        }
        ENGINE_ASSERT(m_device != nullptr && m_commandSignature != nullptr, "VegetationPass is not initialized.");
        ID3D12PipelineState* const cullPipelineState = m_pipelineStates->FindOrCreateCompute(*m_cullShader);
        if (cullPipelineState == nullptr) {
            return; // Error は PipelineStateCache が出す（同じ鍵の 2 回目からは出さない）
        }
        // この視点のカリングの定数を作る（作れない視点（つぶれた ビュー × 射影）と、バッファの足りない要求は描かない）
        const RenderView& view = context.GetView();
        const Matrix viewProjection = view.m_view * view.m_projection;
        // メインの視点で、このフレームの深度の山があれば、遮蔽でも試す（DOD-2 の ⑦）
        const HiZFrame* const hiZ = m_hiZPass != nullptr ? m_hiZPass->FindFrame(context) : nullptr;
        m_hiZSrvIndex = hiZ != nullptr ? hiZ->m_srvIndex : 0;
        m_prepared.clear();
        for (const VegetationItem& item : items) {
            const std::uint32_t groupCount = item.m_variantCount * item.m_lodCount;
            if (groupCount == 0 || groupCount > kVegetationMaxGroupCount || item.m_groupMeshes.size() != groupCount || !HasEnoughBufferSpace(item, groupCount)) {
                ENGINE_ASSERT(false, "VegetationItem does not match its GPU buffers (group count, mesh slots, or buffer sizes).");
                continue;
            }
            VegetationCullDesc desc;
            desc.m_world = item.m_world;
            desc.m_viewProjection = viewProjection;
            desc.m_cameraPosition = view.m_position;
            desc.m_boundingRadius = item.m_boundingRadius;
            desc.m_lodDistances = item.m_lodDistances;
            desc.m_maxDistance = item.m_maxDistance;
            desc.m_thinning = item.m_thinning;
            desc.m_instanceCount = item.m_instanceCount;
            desc.m_instanceCapacity = item.m_instanceCapacity;
            desc.m_variantCount = item.m_variantCount;
            desc.m_lodCount = item.m_lodCount;
            if (hiZ != nullptr) {
                desc.m_hiZ = hiZ->m_params;
            }
            const std::optional<VegetationCullCB> constants = TryMakeVegetationCullConstants(desc);
            if (!constants) {
                continue;
            }
            m_prepared.push_back({ *constants, &item, groupCount, false, &item.m_visibleInstances->GetTrackedResource(), &item.m_drawArguments->GetTrackedResource(),
                &item.m_drawArgumentsTemplate->GetTrackedResource() });
        }
        if (m_prepared.empty()) {
            return;
        }
        RecordCulling(context, cullPipelineState, m_hiZSrvIndex, m_prepared);
        RecordDraws(context);
        ReturnBuffersToCommon(context, m_prepared);
    }

    void VegetationPass::ReturnBuffersToCommon(RenderContext& context, std::span<const PreparedItem> prepared) {
        // 見える列と引数とひな形を COMMON へ戻す（GpuBuffer の状態の決まり。次の視点と次のフレームと、ほかの束が、COMMON から移す）
        for (const PreparedItem& item : prepared) {
            context.m_stateTracker.Transition(*item.m_visibleState, D3D12_RESOURCE_STATE_COMMON);
            context.m_stateTracker.Transition(*item.m_argumentsState, D3D12_RESOURCE_STATE_COMMON);
            context.m_stateTracker.Transition(*item.m_templateState, D3D12_RESOURCE_STATE_COMMON);
        }
        context.m_stateTracker.Flush(context.m_commandList);
    }

    void VegetationPass::RecordCulling(RenderContext& context, ID3D12PipelineState* cullPipelineState, std::uint32_t hiZSrvIndex, std::span<PreparedItem> preparedItems) {
        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        ResourceStateTracker& tracker = context.m_stateTracker;
        // 1. 引数を「描く数 0」に戻す。ひな形（群ごとに「形のインデックスの数、描く数 0」）を、引数のバッファへ GPU の中で写す（リングを使わないので、
        //    区画の残りを数えなくてよい。FW12-GPU-004）。先に全部の状態を移してから写す
        for (const PreparedItem& prepared : preparedItems) {
            tracker.Transition(*prepared.m_templateState, D3D12_RESOURCE_STATE_COPY_SOURCE);
            tracker.Transition(*prepared.m_argumentsState, D3D12_RESOURCE_STATE_COPY_DEST);
        }
        tracker.Flush(commandList);
        for (PreparedItem& prepared : preparedItems) {
            const VegetationItem& item = *prepared.m_item;
            commandList->CopyBufferRegion(item.m_drawArguments->GetResource(), 0, item.m_drawArgumentsTemplate->GetResource(), 0,
                static_cast<std::uint64_t>(prepared.m_groupCount) * sizeof(VegetationDrawArguments));
            prepared.m_isReady = true;
        }
        // 2. 計算で書く状態へ移して流す（遷移は、最初の DispatchCompute が出す。流さなかった要求の分も、下の 3 で読む状態へ移す）
        for (const PreparedItem& prepared : preparedItems) {
            tracker.Transition(*prepared.m_visibleState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            tracker.Transition(*prepared.m_argumentsState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        }
        if (context.BindComputePipeline(cullPipelineState)) {
            for (PreparedItem& prepared : preparedItems) {
                if (!prepared.m_isReady) {
                    continue;
                }
                const VegetationItem& item = *prepared.m_item;
                if (!context.SetComputeConstants(std::as_bytes(std::span<const VegetationCullCB>(&prepared.m_constants, 1)))) {
                    prepared.m_isReady = false; // リングが溢れた（引数は「描く数 0」のまま）
                    continue;
                }
                std::array<std::uint32_t, kCullIndexCount> indices{};
                indices[kCullInstancesSlot] = item.m_instances->GetSrvIndex();
                indices[kCullVisibleSlot] = item.m_visibleInstances->GetUavIndex();
                indices[kCullArgumentsSlot] = item.m_drawArguments->GetUavIndex();
                indices[kCullHiZSlot] = hiZSrvIndex;
                context.SetComputeIndices(indices);
                context.DispatchCompute((item.m_instanceCount + kCullThreadGroupSize - 1) / kCullThreadGroupSize);
            }
        }
        else {
            for (PreparedItem& prepared : preparedItems) {
                prepared.m_isReady = false;
            }
        }
        // 3. 描くための状態へ移す（見える列は頂点シェーダーが読み、引数は ExecuteIndirect が読む。UNORDERED_ACCESS からの遷移が、計算の書き込みの終わりを待つ）
        for (const PreparedItem& prepared : preparedItems) {
            tracker.Transition(*prepared.m_visibleState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            tracker.Transition(*prepared.m_argumentsState, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
        }
        tracker.Flush(commandList);
    }

    void VegetationPass::RecordDraws(RenderContext& context) {
        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        UploadRing& ring = context.m_device.GetUploadRing();
        const std::uint32_t noiseSrvIndex = m_windNoise != nullptr ? m_windNoise->GetSrvIndex() : 0;
        // PSO の鍵のうち、パスで決まる欄（深度は比べて書き、混ぜない）と、今の描く先の形式とサンプルの数（RenderItemDrawer と同じ決まり）
        PipelineStateKey key{};
        key.m_depthStencil = DepthStencilStateType::ReadWrite;
        key.m_blend = BlendStateType::Opaque;
        key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        key.m_renderTargetFormat = context.GetTargetColorFormat();
        key.m_depthFormat = context.GetTargetDepthFormat();
        key.m_sampleCount = context.GetTargetSampleCount();
        ID3D12PipelineState* boundPipelineState = nullptr;
        const Mesh* boundMesh = nullptr;
        for (const PreparedItem& prepared : m_prepared) {
            if (!prepared.m_isReady) {
                continue;
            }
            const VegetationItem& item = *prepared.m_item;
            const Material& material = *item.m_material;
            // 木の型は木の版のシェーダー（風の重みの流れを読む）。無ければ描かない
            const Shader* const itemShader = item.m_hasTreeWind ? m_treeShader.get() : m_shader.get();
            if (itemShader == nullptr) {
                continue;
            }
            const Shader& shader = *itemShader;
            key.m_shader = &shader;
            key.m_shaderVersion = shader.GetVersion();
            // レイの影のフレームは、レイの影の版の PS で描く（草木は影を受ける。7c）
            key.m_isRayTracedShadow = context.m_frame.m_isRayTracedShadowActive && shader.HasRayTracedShadowVariant();
            key.m_rasterizer = material.IsDoubleSided() ? RasterizerStateType::CullNone : RasterizerStateType::CullBack;
            // 多重サンプルの的に描く切り抜きの Material は、アルファ・トゥ・カバレッジで描く（RenderItemDrawer と同じ。MaterialCB の印も同じ値で書く。9aa）
            const bool isAlphaToCoverage = key.m_sampleCount > 1 && material.GetAlphaMode() == AlphaMode::Cutout;
            key.m_isAlphaToCoverage = isAlphaToCoverage;
            ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreate(key);
            if (pipelineState == nullptr) {
                continue; // 作れない鍵（Error は PipelineStateCache が鍵ごとに 1 回出す）。その要求は描かない
            }
            if (pipelineState != boundPipelineState) {
                commandList->SetPipelineState(pipelineState);
                boundPipelineState = pipelineState;
            }
            // 物の行列と影を受ける印は、物の表の、この要求の行（b1 に番号を置く。インスタンスの位置は、その行列のローカル。DOD-1 の ③）
            if (!context.BindObject(item.m_objectIndex)) {
                return; // 物の表を書けなかったフレーム（リングが溢れた。Error は UploadRing が出す）。描かない
            }
            BindMaterialTextureIndices(commandList, material, *m_whiteTexture, shader.IsDisplayColorShading());
            // MaterialCB は群ごとに書く（g_custom[0] の群の番号が違う）。番号は float の値で渡す（どれも 2^24 より小さい整数。VegetationVS.hlsl が uint に直す）
            MaterialCB materialConstants = MakeMaterialConstants(material, isAlphaToCoverage, false);
            WriteWindConstants(materialConstants, item, noiseSrvIndex);
            for (std::uint32_t group = 0; group < prepared.m_groupCount; ++group) {
                const Mesh* const mesh = item.m_groupMeshes[group];
                if (mesh == nullptr || mesh->GetIndexCount() == 0) {
                    continue;
                }
                materialConstants.g_custom[0] = Vector4(static_cast<float>(item.m_instances->GetSrvIndex()), static_cast<float>(item.m_visibleInstances->GetSrvIndex()),
                    static_cast<float>(group), static_cast<float>(item.m_instanceCapacity));
                // この群の LOD の段（群 = 変種 × 段の数 + 段。「色分け: LOD の段」の色。写しだけに書き、Material の値は変えない）
                materialConstants.g_custom[1].x = static_cast<float>(group % item.m_lodCount);
                if (!m_materialConstants.WriteAndBind(ring, commandList, kRootParameterMaterialCB, materialConstants)) {
                    return;
                }
                if (mesh != boundMesh) {
                    mesh->Bind(commandList);
                    if (item.m_hasTreeWind) {
                        mesh->BindVegetationWind(commandList); // スロット 5 の風の重み（木の版の入力）
                    }
                    boundMesh = mesh;
                }
                // 描く数は、計算シェーダーが引数に書いた数（0 なら、GPU が何も描かない）
                commandList->ExecuteIndirect(m_commandSignature.Get(), 1, item.m_drawArguments->GetResource(), static_cast<UINT64>(group) * sizeof(VegetationDrawArguments), nullptr, 0);
            }
        }
    }
    void VegetationPass::WriteWindConstants(MaterialCB& constants, const VegetationItem& item, std::uint32_t noiseSrvIndex) {
        // 並びは VegetationWind.hlsli の LoadVegetationWind（[1].x は群の LOD の段なので、yzw から）。番号は float の値で渡す（2^24 より小さい整数）
        constants.g_custom[1].y = item.m_windDirection.x;
        constants.g_custom[1].z = item.m_windDirection.y;
        constants.g_custom[1].w = item.m_windStrength;
        constants.g_custom[2] = Vector4(item.m_windFlow.x, item.m_windFlow.y, item.m_windBend, item.m_windBendHeight);
        constants.g_custom[3] = Vector4(static_cast<float>(noiseSrvIndex), 0.0f, 0.0f, 0.0f);
    }

    bool VegetationPass::HasShadowCasters(const RenderFrame& frame) const {
        return m_shadowShader != nullptr && std::ranges::any_of(frame.m_queue.GetVegetationItems(), [](const VegetationItem& item) { return item.m_shouldCastShadows; });
    }

    void VegetationPass::DrawShadowCasters(RenderContext& context, const ShadowCasterTargets& targets) const {
        // 影の束（ワーカー）で呼ばれる: パスの持ち物は読むだけにし、要求の列とカリングの準備は、この関数の中で持つ（場面の束の Draw と同時に走る。b③）
        if (m_shadowShader == nullptr || targets.m_cascadeCount == 0) {
            return;
        }
        const std::span<const VegetationItem> items = context.m_frame.m_queue.GetVegetationItems();
        if (std::ranges::none_of(items, [](const VegetationItem& item) { return item.m_shouldCastShadows; })) {
            return; // 影を落とす型の無いフレームは、D3D12 を呼ばない
        }
        ID3D12PipelineState* const cullPipelineState = m_pipelineStates->FindOrCreateCompute(*m_cullShader);
        if (cullPipelineState == nullptr) {
            return;
        }
        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        UploadRing& ring = context.m_device.GetUploadRing();
        // LOD の段と描く距離は、メインの視点（この束の視点）のカメラの位置で選ぶ（影と本体の形をそろえる。B-Q3 の A）
        const Vector3 cameraPosition = context.GetView().m_position;
        const std::uint32_t noiseSrvIndex = m_windNoise != nullptr ? m_windNoise->GetSrvIndex() : 0;
        PipelineStateKey key{};
        key.m_rasterizer = RasterizerStateType::ShadowDepth;
        key.m_depthStencil = DepthStencilStateType::ReadWrite;
        key.m_blend = BlendStateType::Opaque;
        key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        key.m_renderTargetFormat = context.GetTargetColorFormat();
        key.m_depthFormat = context.GetTargetDepthFormat();
        key.m_sampleCount = context.GetTargetSampleCount();
        ConstantBuffer<MaterialCB> materialConstantBuffer; // リングに書いて置くだけ（資源を持たない。ワーカーの持ち物）
        // 影を落とす型と、そのバッファの状態の写し（3 つずつ。COMMON から始め、終わりに COMMON へ戻す）。場面の束が同時にバッファの状態を書くので、
        // この束はバッファの TrackedResource を書かない（ResourceStateTracker.h の決まり。束は影 → 場面の順に GPU へ出すので、GPU の状態は合う）
        std::vector<std::array<TrackedResource, 3>> states;
        std::vector<PreparedItem> candidates;
        states.reserve(items.size()); // 写しの番地を動かさない
        for (const VegetationItem& item : items) {
            const std::uint32_t groupCount = item.m_variantCount * item.m_lodCount;
            if (!item.m_shouldCastShadows || groupCount == 0 || groupCount > kVegetationMaxGroupCount || item.m_groupMeshes.size() != groupCount ||
                !HasEnoughBufferSpace(item, groupCount)) {
                continue; // 合わない要求は、場面の束の Draw がアサートで知らせる
            }
            std::array<TrackedResource, 3>& copy = states.emplace_back();
            copy[0].m_resource = item.m_visibleInstances->GetTrackedResource().m_resource;
            copy[1].m_resource = item.m_drawArguments->GetTrackedResource().m_resource;
            copy[2].m_resource = item.m_drawArgumentsTemplate->GetTrackedResource().m_resource;
            candidates.push_back({ VegetationCullCB{}, &item, groupCount, false, &copy[0], &copy[1], &copy[2] });
        }
        std::vector<PreparedItem> prepared;
        for (std::uint32_t cascade = 0; cascade < targets.m_cascadeCount; ++cascade) {
            // 1. この段の光の箱で切る定数（近い面では切らない。光の手前の木も影を落とす）
            prepared.clear();
            for (const PreparedItem& candidate : candidates) {
                const VegetationItem& item = *candidate.m_item;
                VegetationCullDesc desc;
                desc.m_world = item.m_world;
                desc.m_viewProjection = targets.m_viewProjections[cascade];
                desc.m_cameraPosition = cameraPosition;
                desc.m_boundingRadius = item.m_boundingRadius;
                desc.m_lodDistances = ShiftVegetationLodDistances(item.m_lodDistances, item.m_shadowLodShift); // 影は型の段だけ粗く（T1）
                desc.m_maxDistance = item.m_maxDistance;
                desc.m_thinning = item.m_thinning;
                desc.m_instanceCount = item.m_instanceCount;
                desc.m_instanceCapacity = item.m_instanceCapacity;
                desc.m_variantCount = item.m_variantCount;
                desc.m_lodCount = item.m_lodCount;
                std::optional<VegetationCullCB> constants = TryMakeVegetationCullConstants(desc);
                if (!constants) {
                    continue;
                }
                RemoveVegetationNearPlane(*constants);
                PreparedItem& entry = prepared.emplace_back(candidate);
                entry.m_constants = *constants;
            }
            if (prepared.empty()) {
                continue;
            }
            // 2. カリング（計算。PSO が替わるので、描く前に影の PSO を置き直す）
            // 深度の山（メインの視点から見た遮蔽）では試さない（光から見て隠れていない木は、カメラから隠れていても影を落とす。desc の m_hiZ も置かない）
            RecordCulling(context, cullPipelineState, 0, prepared);
            // 3. 段の枠と行列で、群ごとに ExecuteIndirect で深度だけを描く
            commandList->RSSetViewports(1, &targets.m_viewports[cascade]);
            commandList->RSSetScissorRects(1, &targets.m_scissors[cascade]);
            targets.m_casterConstants[cascade].Bind(commandList, kRootParameterShadowCasterCB);
            ID3D12PipelineState* boundPipelineState = nullptr;
            const Mesh* boundMesh = nullptr;
            for (const PreparedItem& entry : prepared) {
                if (!entry.m_isReady) {
                    continue;
                }
                const VegetationItem& item = *entry.m_item;
                const Material& material = *item.m_material;
                // 切り抜きの Material だけ PS を置いて葉の穴を開ける（木漏れ日）。ほかは PS を置かない PSO で深度だけ（ShadowPass と同じ）
                const bool isCutout = material.GetAlphaMode() == AlphaMode::Cutout;
                // 木の型は木の版の影のシェーダー（本体と同じ風で揺らす）。無ければ影を落とさない
                const Shader* const shadowShader = item.m_hasTreeWind ? m_treeShadowShader.get() : m_shadowShader.get();
                if (shadowShader == nullptr) {
                    continue;
                }
                key.m_shader = shadowShader;
                key.m_shaderVersion = shadowShader->GetVersion();
                key.m_isPixelShaderOmitted = !isCutout;
                ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreate(key);
                if (pipelineState == nullptr) {
                    continue;
                }
                if (pipelineState != boundPipelineState) {
                    commandList->SetPipelineState(pipelineState);
                    boundPipelineState = pipelineState;
                }
                if (!context.BindObject(item.m_objectIndex)) {
                    ReturnBuffersToCommon(context, candidates);
                    return; // 物の表を書けなかったフレーム（Error は UploadRing が出す）
                }
                MaterialCB materialConstants{};
                if (isCutout) {
                    // 影の切り抜きは A だけを読むが、色の欄は決まりどおり直して書く（ShadowPass と同じ）
                    materialConstants.g_baseColor = ToShaderColor(material.GetBaseColor());
                    materialConstants.g_alphaCutoff = material.GetAlphaCutoff();
                    const Texture* const baseColor = material.FindBaseColorTexture();
                    const std::uint32_t baseColorIndex = baseColor != nullptr && baseColor->IsCreated() ? baseColor->GetSrvIndex() : m_whiteTexture->GetSrvIndex();
                    commandList->SetGraphicsRoot32BitConstant(kRootParameterTextureIndices, baseColorIndex, kBaseColorTextureSlot);
                }
                WriteWindConstants(materialConstants, item, noiseSrvIndex);
                for (std::uint32_t group = 0; group < entry.m_groupCount; ++group) {
                    const Mesh* const mesh = item.m_groupMeshes[group];
                    if (mesh == nullptr || mesh->GetIndexCount() == 0) {
                        continue;
                    }
                    // バッファの番号と群（VegetationShadowVS が読む。場面の描画と同じ並び）
                    materialConstants.g_custom[0] = Vector4(static_cast<float>(item.m_instances->GetSrvIndex()), static_cast<float>(item.m_visibleInstances->GetSrvIndex()),
                        static_cast<float>(group), static_cast<float>(item.m_instanceCapacity));
                    if (!materialConstantBuffer.WriteAndBind(ring, commandList, kRootParameterMaterialCB, materialConstants)) {
                        ReturnBuffersToCommon(context, candidates);
                        return; // リングが溢れた（Error は UploadRing が出す）
                    }
                    if (mesh != boundMesh) {
                        mesh->Bind(commandList);
                        if (item.m_hasTreeWind) {
                            mesh->BindVegetationWind(commandList);
                        }
                        boundMesh = mesh;
                    }
                    commandList->ExecuteIndirect(m_commandSignature.Get(), 1, item.m_drawArguments->GetResource(), static_cast<UINT64>(group) * sizeof(VegetationDrawArguments), nullptr, 0);
                }
            }
        }
        // 4. 見える列と引数とひな形を COMMON へ戻す（場面の束の草木の Draw は、COMMON から移す。準備しなかった要求は COMMON のままで、バリアを出さない）
        ReturnBuffersToCommon(context, candidates);
    }
} // namespace Engine
