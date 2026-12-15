#include "Engine/Render/RenderItemDrawer.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>

#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/MeshletResources.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Render/AutoInstancing.h"
#include "Engine/Render/FrustumCulling.h"
#include "Engine/Render/MaterialBindings.h"
#include "Engine/Render/MeshletCullDebug.h"
#include "Engine/Render/MeshShaderPath.h"
#include "Engine/Render/OcclusionCulling.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    bool IsMeshShaderPathItem(const RenderItem& item) {
        return item.m_skinRows.empty() && item.m_morphOffsets == nullptr;
    }

    RenderItemDrawer::~RenderItemDrawer() { Finalize(); }

    bool RenderItemDrawer::Initialize([[maybe_unused]] GraphicsDevice& device, RenderSystem& renderSystem) {
        // PSO の表と、テクスチャの無い Material に置く 1×1 の白は、RenderSystem が持つ物を借りる（RenderSystem はパスを終えてから手放す）
        m_pipelineStates = &renderSystem.GetPipelineStateCache();
        m_renderSystem = &renderSystem;
        m_whiteTexture = &renderSystem.GetWhiteTexture();
        // 自動のインスタンス化（DOD-2a の ②）でまとめてよい Material のシェーダー。標準の 5 つは、頂点のシェーダーの LitVS がインスタンスの番号を物の番号に足し、
        // ピクセルのシェーダーが頂点から渡った番号で物の表を読む（Common.hlsli の s_objectInstance）
        m_instancingShaders = { renderSystem.GetStandardShader(StandardShader::Lit).get(), renderSystem.GetStandardShader(StandardShader::Toon).get(),
            renderSystem.GetStandardShader(StandardShader::Unlit).get(), renderSystem.GetStandardShader(StandardShader::Pbr).get(),
            renderSystem.GetStandardShader(StandardShader::MToon).get() };
        // LOD の段の替わり目をディザで分けて描ける Material のシェーダー（Lit・Toon・Pbr・MToon のピクセルシェーダーの入口が LodDither.hlsli を呼ぶ。Unlit は捨てを持たない
        // ままにするので、替わり目でポップする。DOD-2a の ④）
        m_ditherShaders = { renderSystem.GetStandardShader(StandardShader::Lit).get(), renderSystem.GetStandardShader(StandardShader::Toon).get(),
            renderSystem.GetStandardShader(StandardShader::Pbr).get(), renderSystem.GetStandardShader(StandardShader::MToon).get() };
        m_hasWarnedNoSkinnedVariant = false;
        return true;
    }

    void RenderItemDrawer::Finalize() {
        m_instancingShaders = {};
        m_ditherShaders = {};
        m_whiteTexture = nullptr;
        m_renderSystem = nullptr;
        m_pipelineStates = nullptr;
    }

    bool RenderItemDrawer::IsInstancingShader(const Shader& shader) const { return std::ranges::find(m_instancingShaders, &shader) != m_instancingShaders.end(); }

    PipelineStateKey RenderItemDrawer::MakePassKey(const RenderContext& context, DepthStencilStateType depthStencil, BlendStateType blend) {
        // PSO の鍵のうち、パスで決まる欄（深度、ブレンド、形）と、今の描く先の形式とサンプルの数（場面の的（Rgba16Float + D24S8。多重サンプルなら 2 以上。9aa）か出力
        // （裏のバッファと同じ形式）。PSO の RTVFormats と DSVFormat と SampleDesc が描く先と食い違うと、デバッグレイヤーが Draw で止める。壊して確かめる 2）
        PipelineStateKey key{};
        key.m_depthStencil = depthStencil;
        key.m_blend = blend;
        key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        key.m_renderTargetFormat = context.GetTargetColorFormat();
        key.m_depthFormat = context.GetTargetDepthFormat();
        key.m_sampleCount = context.GetTargetSampleCount();
        return key;
    }

    RenderItemDrawer::BindResult RenderItemDrawer::BindItem(RenderContext& context, PipelineStateKey& key, BoundState& bound, const RenderItem& item, BlendStateType blend) {
        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        UploadRing& ring = context.m_device.GetUploadRing();
        const Shader& shader = item.m_material->GetShader();
        const bool isSkinRequested = !item.m_skinRows.empty();
        const bool isSkinned = isSkinRequested && shader.HasSkinnedVariant();
        if (isSkinRequested && !isSkinned && !m_hasWarnedNoSkinnedVariant) {
            ENGINE_LOG_WARN("The material's shader has no skinned variant (Shader::LoadSkinnedVariant); skinned items are drawn without skinning.");
            m_hasWarnedNoSkinnedVariant = true;
        }
        // Material ごとの欄（シェーダーとスキンの版か、両面なら裏も描く）。並べ替えてあるので、同じ Material が続く間は同じ PSO に当たる
        key.m_shader = &shader;
        key.m_shaderVersion = shader.GetVersion();
        key.m_isSkinned = isSkinned;
        // レイの影のフレームは、レイの影の版のある Material（Lit・Toon・Pbr・MToon）を、その版の PS で描く（7c。RenderSystem が、GPU が RayQuery を使えるときだけ立てる）
        key.m_isRayTracedShadow = context.m_frame.m_isRayTracedShadowActive && shader.HasRayTracedShadowVariant();
        key.m_rasterizer = item.m_material->IsDoubleSided() ? RasterizerStateType::CullNone : RasterizerStateType::CullBack;
        // 多重サンプルの的に描く、不透明の切り抜きの Material は、アルファ・トゥ・カバレッジで描く（PS が出した A を、PSO が画素のサンプルのうち覆う数にするので、
        // 穴の縁がなめらかになる。1 サンプルの的と、混ぜて描くパスでは立てず、今までどおり clip で捨てる。Material ごとの値なので、MaterialCB の印も同じ値で書く。9aa）
        const bool isAlphaToCoverage = key.m_sampleCount > 1 && blend == BlendStateType::Opaque && item.m_material->GetAlphaMode() == AlphaMode::Cutout;
        key.m_isAlphaToCoverage = isAlphaToCoverage;
        // 混ぜて描く透明の物は、自分のシェーダーで霞を掛ける（MaterialCB の印。9e2w の a⑤）
        const bool isTransparent = blend == BlendStateType::AlphaBlend;
        ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreate(key);
        if (pipelineState == nullptr) {
            return BindResult::Skip; // 作れない鍵（Error は PipelineStateCache が鍵ごとに 1 回出す）。その要求は描かない
        }
        if (pipelineState != bound.m_pipelineState) {
            commandList->SetPipelineState(pipelineState);
            bound.m_pipelineState = pipelineState;
        }
        if (item.m_material != bound.m_material) {
            // MaterialCB は Material が変わるたびに全部書くので、前の Material の値は残らない（リングの新しい区画に書くので、前の Draw の値は壊さない）
            if (!m_materialConstants.WriteAndBind(ring, commandList, kRootParameterMaterialCB, MakeMaterialConstants(*item.m_material, isAlphaToCoverage, isTransparent))) {
                return BindResult::Stop; // リングが溢れた（Error は UploadRing が出す）
            }
            // テクスチャの番号 0〜3 と 9〜11（基本色、トゥーン、スフィア、法線マップ、金属と粗さ、遮蔽、発光）に、枡の番号を置く（無いテクスチャには白。全部を毎回置くので、
            // 前の Material の番号は残らない）。見た目の色で計算するシェーダー（標準の Toon）には、見た目の値のまま読む SRV を置く（MaterialBindings.h。9e1）
            BindMaterialTextureIndices(commandList, *item.m_material, *m_whiteTexture, shader.IsDisplayColorShading());
            bound.m_material = item.m_material;
        }
        // 同じ Mesh の静的な物とスキンの物が続いても、スキンの要求ではスロット 2 を必ず置くように、(Mesh, スキンか) の組で見る（FW11 と同じ）
        if (item.m_mesh != bound.m_mesh || isSkinned != bound.m_isMeshSkinned) {
            item.m_mesh->Bind(commandList);
            if (isSkinned) {
                SkinnedDrawBindings::BindSkinWeights(commandList, *item.m_mesh);
            }
            bound.m_mesh = item.m_mesh;
            bound.m_isMeshSkinned = isSkinned;
        }
        // スロット 3 の差分（物ごと）と b4 の骨の行
        if (isSkinned && !m_skinBindings.BindItem(ring, commandList, item)) {
            return BindResult::Stop; // リングが溢れた（Error は UploadRing が出す）
        }
        return BindResult::Bound;
    }

    void RenderItemDrawer::Draw(RenderContext& context, std::span<const RenderItem> items, DepthStencilStateType depthStencil, BlendStateType blend, OcclusionCulling* occlusion) {
        ENGINE_ASSERT(m_pipelineStates != nullptr && m_whiteTexture != nullptr, "RenderItemDrawer is not initialized.");
        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        PipelineStateKey key = MakePassKey(context, depthStencil, blend);
        // スキンの要求の b4 とスロット 3 の覚えを消す（前のパスが別の物を置いているかもしれない）
        m_skinBindings.NewPass();
        BoundState bound;
#if ENGINE_DEBUG_TOOLS
        MeshletCullDebug::Scope meshletCullDebug(context); // 塊の数え札（メインの視点だけ。DOD-2 の ⑫b）
#endif
        // 今の視点の視錐台で見える物の印（RenderSystem::Draw が物の表の後に作る。空なら全部描く。DOD-2a の ①）
        const std::span<const std::uint8_t> visibleObjects = context.m_viewFrame.m_visibleObjects;
        const auto isVisible = [visibleObjects](const RenderItem& item) { return IsObjectVisible(visibleObjects, item.m_objectIndex); };
        std::size_t itemIndex = 0;
        while (itemIndex < items.size()) {
            const RenderItem& item = items[itemIndex];
            if (!isVisible(item)) {
                ++itemIndex;
                continue; // 視錐台の外（置く物も描く物も無い）
            }
            const Shader& shader = item.m_material->GetShader();
            // LOD の段の替わり目の帯の中の、割合の小さい方の段は、ディザで分けて描けるシェーダーのときだけ描く（ほかは割合の大きい方の段だけを描く。DOD-2a の ④）
            const bool canDither = std::ranges::find(m_ditherShaders, &shader) != m_ditherShaders.end();
            if (item.m_isLodFadeSecondary && !canDither) {
                ++itemIndex;
                continue;
            }
            const auto isJoinable = [&isVisible, canDither](const RenderItem& next) { return isVisible(next) && (canDither || !next.m_isLodFadeSecondary); };
            // 続く要求のうち、同じ Mesh のサブメッシュと Material の、スキンでない、見えている、物の番号が続く物を、1 回の描画にまとめる（自動のインスタンス化。
            // DOD-2a の ②。PSO も Material の値も Mesh も同じなので、頭の要求で置き、物の番号は頭の番号を置く。標準のシェーダーだけ）。ここで先へ進めるので、
            // 下の continue は、まとめた要求を全部飛ばす（PSO を作れない鍵は、まとめた要求のどれでも同じ）
            const bool isInstancingShader = IsInstancingShader(shader);
            const std::uint32_t instanceCount = isInstancingShader ? CountInstanceRun(items.subspan(itemIndex), isJoinable) : 1u;
            const std::span<const RenderItem> run = items.subspan(itemIndex, instanceCount);
            itemIndex += instanceCount;
            // メッシュシェーダーの道（DOD-2 の ⑩。設定で on のときだけ）に載せられる組は、増幅シェーダーが塊を選んで描く。⑧' の遮蔽より先に取る（Q10a の A:
            // ⑪ までは既定 off で、on のときは MS の道だけで測る）。まとめない標準のシェーダー（Terrain。⑩c）も、版があれば 1 つずつ載せる
            if (CanDrawWithMeshShader(context, run, blend)) {
                // 遮蔽の 1 段目（DOD-2 の ⑪）: 前のフレームの山で塊を試し、組を 2 段目のために覚えさせる（試さない視点は全部描く）
                const std::uint32_t occlusionOffset = occlusion != nullptr ? occlusion->AddMeshShaderRun(context, run).value_or(kMeshletNoBuffer) : kMeshletNoBuffer;
                std::uint32_t debugOffset = kMeshletNoBuffer;
#if ENGINE_DEBUG_TOOLS
                debugOffset = meshletCullDebug.WriteBlock(MeshletCullSlot::OpaqueEarly);
#endif
                if (DrawWithMeshShader(context, key, bound, run, blend, occlusionOffset, debugOffset) == BindResult::Stop) {
                    return;
                }
                continue;
            }
            // 遮蔽のカリングに載せられる組は、ここでは描かず、パスが後で 2 段に描く（DOD-2 の ⑧'）
            if (occlusion != nullptr && isInstancingShader && occlusion->TryAddRun(context, run)) {
                continue;
            }
            const BindResult result = BindItem(context, key, bound, item, blend);
            if (result == BindResult::Stop) {
                return;
            }
            if (result == BindResult::Skip) {
                continue;
            }
            // 物の番号（ワールド行列と影を受ける印は、Draw の頭で RenderSystem が書いた物の表から、シェーダーが読む。DOD-1 の ③）。まとめた描画では頭の番号で、
            // インスタンス k は、シェーダーが番号に k を足した物を読む（DOD-2a の ②）
            if (!context.BindObject(item.m_objectIndex)) {
                return; // 物の表を書けなかったフレーム（リングが溢れた。Error は UploadRing が出す）。描く要求を描かない
            }
            // 要求のサブメッシュの範囲だけを描く（番号が範囲の中にあることは RenderQueue::Submit で確かめてある）
            const SubMesh& subMesh = item.m_mesh->GetSubMeshes()[item.m_subMeshIndex];
            if (subMesh.m_indexCount == 0) {
                continue;
            }
            commandList->DrawIndexedInstanced(subMesh.m_indexCount, instanceCount, subMesh.m_startIndex, 0, 0);
        }
    }

    bool RenderItemDrawer::CanDrawWithMeshShader(const RenderContext& context, std::span<const RenderItem> run, BlendStateType blend) const {
        if (blend != BlendStateType::Opaque || context.m_meshShaderCommandList == nullptr || m_renderSystem == nullptr ||
            !IsMeshShaderPathActive(m_renderSystem->GetMeshShaderPathMode(), context.m_device.IsMeshShaderSupported())) {
            return false;
        }
        const RenderItem& head = run.front();
        const Shader& shader = head.m_material->GetShader();
        if (!shader.HasMeshShaderVariant() || !shader.HasAmplificationShaderVariant()) {
            return false;
        }
        const MeshletResources* const meshlets = head.m_mesh->FindMeshletResources();
        if (meshlets == nullptr || !meshlets->IsCreated()) {
            return false;
        }
        return std::ranges::all_of(run, IsMeshShaderPathItem);
    }

    void RenderItemDrawer::DrawMeshShaderRuns(RenderContext& context, std::span<const std::span<const RenderItem>> runs, DepthStencilStateType depthStencil, BlendStateType blend,
        std::uint32_t occlusionOffset) {
        ENGINE_ASSERT(m_pipelineStates != nullptr && m_whiteTexture != nullptr, "RenderItemDrawer is not initialized.");
        PipelineStateKey key = MakePassKey(context, depthStencil, blend);
        m_skinBindings.NewPass();
        BoundState bound;
#if ENGINE_DEBUG_TOOLS
        MeshletCullDebug::Scope meshletCullDebug(context); // 塊の数え札（メインの視点だけ。DOD-2 の ⑫b）
#endif
        for (const std::span<const RenderItem> run : runs) {
            std::uint32_t debugOffset = kMeshletNoBuffer;
#if ENGINE_DEBUG_TOOLS
            debugOffset = meshletCullDebug.WriteBlock(MeshletCullSlot::OpaqueLate);
#endif
            if (DrawWithMeshShader(context, key, bound, run, blend, occlusionOffset, debugOffset) == BindResult::Stop) {
                return;
            }
        }
    }

    RenderItemDrawer::BindResult RenderItemDrawer::DrawWithMeshShader(RenderContext& context, PipelineStateKey& key, BoundState& bound, std::span<const RenderItem> run, BlendStateType blend,
        std::uint32_t occlusionOffset, std::uint32_t debugOffset) {
        const RenderItem& item = run.front();
        const MeshletResources& meshlets = *item.m_mesh->FindMeshletResources();
        const MeshletRange range = meshlets.GetSubMeshRanges()[item.m_subMeshIndex];
        const std::uint32_t instanceCount = static_cast<std::uint32_t>(run.size());
        const std::uint32_t groupCount = (range.m_count + kModelMeshletsPerAmplificationGroup - 1) / kModelMeshletsPerAmplificationGroup;
        if (range.m_count == 0) {
            return BindResult::Skip;
        }
        // DispatchMesh の上限を超える組（とても大きいサブメッシュか、とても多いインスタンス）は、頂点シェーダーの道で描く代わりに、ここでは描かない（起こらない大きさ。
        // 頂点シェーダーの道へ戻すと、Draw の流れが 2 つに分かれるため）
        if (!FitsDispatchMeshLimits(groupCount, instanceCount)) {
            ENGINE_ASSERT(false, "the mesh shader path got too many amplification groups.");
            return BindResult::Skip;
        }
        // PSO はメッシュシェーダーの版（Shader の増幅シェーダーの版が前段に入る）。鍵の印は、この組だけ立てて戻す
        key.m_isMeshShader = true;
        const BindResult result = BindItem(context, key, bound, item, blend);
        key.m_isMeshShader = false;
        if (result != BindResult::Bound) {
            return result;
        }
        if (!context.BindObject(item.m_objectIndex)) {
            return BindResult::Stop;
        }
        MeshletCB constants{};
        constants.g_meshletVertexBufferIndex = meshlets.GetVertexBufferSrvIndex();
        constants.g_meshletOutlineScaleIndex = meshlets.GetOutlineScaleSrvIndex();
        constants.g_meshletOutlineNormalIndex = meshlets.GetOutlineNormalSrvIndex();
        constants.g_meshletTableIndex = meshlets.GetTableSrvIndex();
        constants.g_meshletVertexIndexOffset = meshlets.GetVertexIndexOffset();
        constants.g_meshletTriangleOffset = meshlets.GetTriangleOffset();
        constants.g_meshletFirst = range.m_first;
        constants.g_meshletCount = range.m_count;
        constants.g_meshletBoundsOffset = meshlets.GetBoundsOffset();
        // 試し: 視錐台はいつも。法線の錐は、裏を消す Material（両面でない）を透視の視点で描くときだけ（平行投影は目の位置から向きを測れない。鏡の物は AS が外す）
        constants.g_meshletCullFlags = kMeshletCullFrustum;
        const bool isPerspective = context.GetView().m_projection.Get(2, 3) != 0.0f;
        if (key.m_rasterizer == RasterizerStateType::CullBack && isPerspective) {
            constants.g_meshletCullFlags |= kMeshletCullCone;
        }
        constants.g_meshletOcclusionIndex = occlusionOffset;
        constants.g_meshletDebugOffset = debugOffset;
#if ENGINE_DEBUG_TOOLS
        // Debug の試しごとの切り（メインの視点だけ。DOD-2 の ⑫b）
        if (context.m_viewFrame.m_meshletCullDebug != nullptr) {
            constants.g_meshletCullFlags &= context.m_viewFrame.m_meshletCullDebug->GetCullFlagMask();
        }
#endif
        if (!m_meshletConstants.WriteAndBind(context.m_device.GetUploadRing(), context.m_commandList, kRootParameterMeshletCB, constants)) {
            return BindResult::Stop;
        }
        // AS のグループ 1 つ = インスタンス 1 つの塊 32 個（ModelAS）
        context.m_meshShaderCommandList->DispatchMesh(groupCount, instanceCount, 1);
        return BindResult::Bound;
    }

    void RenderItemDrawer::DrawIndirect(RenderContext& context, std::span<const IndirectDraw> draws, DepthStencilStateType depthStencil, BlendStateType blend,
        ID3D12CommandSignature* commandSignature, ID3D12Resource* arguments, ID3D12Resource* counts) {
        ENGINE_ASSERT(m_pipelineStates != nullptr && m_whiteTexture != nullptr, "RenderItemDrawer is not initialized.");
        PipelineStateKey key = MakePassKey(context, depthStencil, blend);
        m_skinBindings.NewPass();
        BoundState bound; // 組の間で覚える（同じ PSO・Material・Mesh は置き直さない）
        for (const IndirectDraw& draw : draws) {
            const BindResult result = BindItem(context, key, bound, *draw.m_item, blend);
            if (result == BindResult::Stop) {
                return;
            }
            if (result == BindResult::Skip) {
                continue;
            }
            // 物の表のバッファと頭（b1 の 0 と 1）を置き、物の番号（b1 の 2）は命令が上書きする（前の ExecuteIndirect の後の b1 は決まらないので、組ごとに置く）
            if (!context.BindObject(draw.m_item->m_objectIndex)) {
                return;
            }
            context.m_commandList->ExecuteIndirect(commandSignature, draw.m_maxCommandCount, arguments, draw.m_argumentOffset, counts, draw.m_countOffset);
        }
    }
} // namespace Engine
