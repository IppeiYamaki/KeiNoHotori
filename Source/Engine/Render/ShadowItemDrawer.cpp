#include "Engine/Render/ShadowItemDrawer.h"

#include <algorithm>
#include <cstddef>

#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/MeshletResources.h"
#include "Engine/Graphics/PipelineStateCache.h"
#include "Engine/Graphics/RenderTarget.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Graphics/Texture.h"
#include "Engine/Render/AutoInstancing.h"
#include "Engine/Render/FrustumCulling.h"
#include "Engine/Render/MeshletCullDebug.h"
#include "Engine/Render/MeshShaderPath.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/Math/ColorSpace.h"

namespace Engine {
    bool ShadowItemDrawer::Initialize(RenderSystem& renderSystem, const RenderTarget& target) {
        // シェーダー、PSO の表、白は、RenderSystem が持つものを借りる（RenderSystem はパスを終えてから手放す）
        m_shader = renderSystem.GetStandardShader(StandardShader::Shadow);
        if (m_shader == nullptr) {
            ENGINE_LOG_ERROR("failed: the standard Shadow shader is not loaded.");
            Finalize();
            return false;
        }
        m_renderSystem = &renderSystem;
        m_pipelineStates = &renderSystem.GetPipelineStateCache();
        m_whiteTexture = &renderSystem.GetWhiteTexture();
        // よく使う PSO（PS を置かない深度だけの物と、切り抜きの物。スキンの版があれば、その 2 つも）を作っておく
        PipelineStateKey key{};
        key.m_shader = m_shader.get();
        key.m_shaderVersion = m_shader->GetVersion();
        key.m_rasterizer = RasterizerStateType::ShadowDepth;
        key.m_depthStencil = DepthStencilStateType::ReadWrite;
        key.m_blend = BlendStateType::Opaque;
        key.m_renderTargetFormat = target.GetColorFormat();
        key.m_depthFormat = target.GetDepthFormat();
        key.m_sampleCount = target.GetSampleCount();
        for (const bool isSkinned : { false, true }) {
            if (isSkinned && !m_shader->HasSkinnedVariant()) {
                continue;
            }
            key.m_isSkinned = isSkinned;
            for (const bool isPixelShaderOmitted : { true, false }) {
                key.m_isPixelShaderOmitted = isPixelShaderOmitted;
                if (m_pipelineStates->FindOrCreate(key) == nullptr) {
                    Finalize();
                    return false; // Error は PipelineStateCache が出す
                }
            }
        }
        return true;
    }

    void ShadowItemDrawer::Finalize() {
        m_whiteTexture = nullptr;
        m_pipelineStates = nullptr;
        m_renderSystem = nullptr;
        m_shader.reset();
    }

    bool ShadowItemDrawer::Draw(RenderContext& context, std::span<const RenderItem> items, const ShadowItemTiles& tiles) {
        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        UploadRing& ring = context.m_device.GetUploadRing();
        // スキンの要求の b4 とスロット 3 の覚えを消す（前のパスが別の物を置いているかもしれない）
        m_skinBindings.NewPass();
#if ENGINE_DEBUG_TOOLS
        // メッシュシェーダーの道の塊の数え札（メインの視点だけ。DOD-2 の ⑫b）
        MeshletCullDebug::Scope meshletCullDebug(context);
#endif

        PipelineStateKey key{};
        key.m_shader = m_shader.get();
        key.m_shaderVersion = m_shader->GetVersion();
        key.m_rasterizer = RasterizerStateType::ShadowDepth;
        key.m_depthStencil = DepthStencilStateType::ReadWrite;
        key.m_blend = BlendStateType::Opaque;
        key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        key.m_renderTargetFormat = context.GetTargetColorFormat();
        key.m_depthFormat = context.GetTargetDepthFormat();
        key.m_sampleCount = context.GetTargetSampleCount();
        ID3D12PipelineState* boundPipelineState = nullptr;
        const Material* boundMaterial = nullptr;
        const Mesh* boundMesh = nullptr;
        bool isMeshBoundSkinned = false; // boundMesh を、スロット 2 の重みと一緒に置いたか
        // 物を外、枠を内に回す（枠を外に回すと、スキンの物が 2 つ以上あるとき、48 KB の骨の行を枠ごとに書き直すことになる）。
        // 影の頂点のシェーダーは Material によらず ShadowVS なので、まとめるときに Material のシェーダーは問わない。深度だけを LESS_EQUAL で書くので、
        // 描く順は影の絵を変えない
        const auto castsShadows = [](const RenderItem& item) { return item.m_shouldCastShadows; };
        std::size_t itemIndex = 0;
        while (itemIndex < items.size()) {
            const RenderItem& item = items[itemIndex];
            if (!item.m_shouldCastShadows) {
                ++itemIndex;
                continue;
            }
            const std::span<const RenderItem> run = items.subspan(itemIndex, CountInstanceRun(items.subspan(itemIndex), castsShadows));
            itemIndex += run.size(); // 下の continue は、まとめた要求を全部飛ばす（PSO と置く物は、まとめた要求のどれでも同じ）
            // 枠ごとの、枠の箱に入るか（視錐台のカリング。空なら入る。DOD-2a の ①）。まとめのどの要求も、どの枠にも入らなければ、置く物も無く飛ばす
            std::uint32_t tileMask = 0;
            for (std::uint32_t tile = 0; tile < tiles.m_tileCount; ++tile) {
                const std::span<const std::uint8_t> casters = tiles.m_casterObjects[tile];
                if (std::ranges::any_of(run, [casters](const RenderItem& member) { return IsObjectVisible(casters, member.m_objectIndex); })) {
                    tileMask |= 1u << tile;
                }
            }
            if (tileMask == 0) {
                continue;
            }
            const bool isSkinned = !item.m_skinRows.empty();
            if (isSkinned && !m_shader->HasSkinnedVariant()) {
                continue;
            }
            // メッシュシェーダーの道（DOD-2 の ⑩b）: 組の塊の範囲と、AS のグループの数（1 つ = インスタンス 1 つの塊 32 個）
            const bool isMeshShader = !isSkinned && CanDrawWithMeshShader(context, run);
            MeshletRange meshletRange{};
            std::uint32_t meshletGroupCount = 0;
            if (isMeshShader) {
                meshletRange = item.m_mesh->FindMeshletResources()->GetSubMeshRanges()[item.m_subMeshIndex];
                meshletGroupCount = (meshletRange.m_count + kModelMeshletsPerAmplificationGroup - 1) / kModelMeshletsPerAmplificationGroup;
                if (meshletRange.m_count == 0) {
                    continue;
                }
                // 上限を超える組は描かない（起こらない大きさ。RenderItemDrawer と同じ）
                if (!FitsDispatchMeshLimits(meshletGroupCount, static_cast<std::uint32_t>(run.size()))) {
                    ENGINE_ASSERT(false, "the shadow mesh shader path got too many amplification groups.");
                    continue;
                }
            }
            // 切り抜きの物だけ PS を置いて穴を開ける。ほかは PS を置かない PSO で深度だけ描く（PS が走らないので、早い深度のテストが効く）
            const bool isCutout = item.m_material->GetAlphaMode() == AlphaMode::Cutout;
            key.m_isPixelShaderOmitted = !isCutout;
            key.m_isSkinned = isSkinned;
            key.m_isMeshShader = isMeshShader;
            ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreate(key);
            if (pipelineState == nullptr) {
                continue; // 作れない鍵（Error は PipelineStateCache が鍵ごとに 1 回出す）
            }
            if (pipelineState != boundPipelineState) {
                commandList->SetPipelineState(pipelineState);
                boundPipelineState = pipelineState;
            }
            if (isCutout && item.m_material != boundMaterial) {
                MaterialCB materialConstants{};
                materialConstants.g_baseColor = ToShaderColor(item.m_material->GetBaseColor()); // 影の切り抜きは A だけを読むが、色の欄は決まりどおり直して書く（9e1）
                materialConstants.g_alphaCutoff = item.m_material->GetAlphaCutoff();
                if (!m_materialConstants.WriteAndBind(ring, commandList, kRootParameterMaterialCB, materialConstants)) {
                    return false;
                }
                const Texture* const baseColor = item.m_material->FindBaseColorTexture();
                const std::uint32_t baseColorIndex = baseColor != nullptr && baseColor->IsCreated() ? baseColor->GetSrvIndex() : m_whiteTexture->GetSrvIndex();
                commandList->SetGraphicsRoot32BitConstant(kRootParameterTextureIndices, baseColorIndex, kBaseColorTextureSlot);
                boundMaterial = item.m_material;
            }
            // 同じ Mesh の静的な物とスキンの物が続いても、スキンの要求ではスロット 2 を必ず置くように、(Mesh, スキンか) の組で見る（RenderItemDrawer と同じ）
            // メッシュシェーダーの道は入力アセンブラーを使わない（頂点は MS が塊のバッファから読む）ので、Mesh を置かない
            if (!isMeshShader && (item.m_mesh != boundMesh || isSkinned != isMeshBoundSkinned)) {
                item.m_mesh->Bind(commandList);
                if (isSkinned) {
                    SkinnedDrawBindings::BindSkinWeights(commandList, *item.m_mesh);
                }
                boundMesh = item.m_mesh;
                isMeshBoundSkinned = isSkinned;
            }
            // スロット 3 の差分（物ごと）と b4 の骨の行（枠のループの前に 1 回。全部の枠で同じ骨の行を使う）
            if (isSkinned && !m_skinBindings.BindItem(ring, commandList, item)) {
                return false;
            }
            // 要求のサブメッシュの範囲だけを、枠ごとに、その枠の矩形と行列で描く（番号が範囲の中にあることは RenderQueue::Submit で確かめてある）
            const SubMesh& subMesh = item.m_mesh->GetSubMeshes()[item.m_subMeshIndex];
            if (!isMeshShader && subMesh.m_indexCount == 0) {
                continue;
            }
            // メッシュシェーダーの道は、塊のバッファと範囲（b10）を組ごとに 1 回書いて置く（枠と範囲によらない。試しは枠の箱だけ）
            if (isMeshShader) {
                const MeshletResources& meshlets = *item.m_mesh->FindMeshletResources();
                MeshletCB meshletConstants{};
                meshletConstants.g_meshletVertexBufferIndex = meshlets.GetVertexBufferSrvIndex();
                meshletConstants.g_meshletOutlineScaleIndex = meshlets.GetOutlineScaleSrvIndex();
                meshletConstants.g_meshletOutlineNormalIndex = meshlets.GetOutlineNormalSrvIndex();
                meshletConstants.g_meshletTableIndex = meshlets.GetTableSrvIndex();
                meshletConstants.g_meshletVertexIndexOffset = meshlets.GetVertexIndexOffset();
                meshletConstants.g_meshletTriangleOffset = meshlets.GetTriangleOffset();
                meshletConstants.g_meshletFirst = meshletRange.m_first;
                meshletConstants.g_meshletCount = meshletRange.m_count;
                meshletConstants.g_meshletBoundsOffset = meshlets.GetBoundsOffset();
                meshletConstants.g_meshletCullFlags = kMeshletCullFrustum;
#if ENGINE_DEBUG_TOOLS
                meshletConstants.g_meshletDebugOffset = meshletCullDebug.WriteBlock(MeshletCullSlot::Shadow);
#endif
                if (!m_meshletConstants.WriteAndBind(ring, commandList, kRootParameterMeshletCB, meshletConstants)) {
                    return false;
                }
            }
            for (std::uint32_t tile = 0; tile < tiles.m_tileCount; ++tile) {
                if ((tileMask & (1u << tile)) == 0) {
                    continue; // この枠の箱の外（枠に影を落とさない）
                }
                commandList->RSSetViewports(1, &tiles.m_viewports[tile]);
                commandList->RSSetScissorRects(1, &tiles.m_scissors[tile]);
                tiles.m_casterConstants[tile].Bind(commandList, kRootParameterShadowCasterCB);
                // この枠の箱に入る要求が続く範囲ごとに、頭の物の番号を置いて 1 回で描く（ワールド行列は、Draw の頭で RenderSystem が書いた物の表から、シェーダーが
                // 番号にインスタンスの番号を足して読む。DOD-1 の ③ と DOD-2a の ②）
                const std::span<const std::uint8_t> casters = tiles.m_casterObjects[tile];
                std::size_t first = 0;
                while (first < run.size()) {
                    if (!IsObjectVisible(casters, run[first].m_objectIndex)) {
                        ++first;
                        continue;
                    }
                    std::size_t end = first + 1;
                    while (end < run.size() && IsObjectVisible(casters, run[end].m_objectIndex)) {
                        ++end;
                    }
                    if (!context.BindObject(run[first].m_objectIndex)) {
                        return false; // 物の表を書けなかったフレーム（リングが溢れた。Error は UploadRing が出す）。ここから後は描かない
                    }
                    if (isMeshShader) {
                        context.m_meshShaderCommandList->DispatchMesh(meshletGroupCount, static_cast<std::uint32_t>(end - first), 1);
                    } else {
                        commandList->DrawIndexedInstanced(subMesh.m_indexCount, static_cast<std::uint32_t>(end - first), subMesh.m_startIndex, 0, 0);
                    }
                    first = end;
                }
            }
        }
        return true;
    }

    bool ShadowItemDrawer::CanDrawWithMeshShader(const RenderContext& context, std::span<const RenderItem> run) const {
        if (context.m_meshShaderCommandList == nullptr || m_renderSystem == nullptr ||
            !IsMeshShaderPathActive(m_renderSystem->GetMeshShaderPathMode(), context.m_device.IsMeshShaderSupported())) {
            return false;
        }
        if (!m_shader->HasMeshShaderVariant() || !m_shader->HasAmplificationShaderVariant()) {
            return false;
        }
        const MeshletResources* const meshlets = run.front().m_mesh->FindMeshletResources();
        if (meshlets == nullptr || !meshlets->IsCreated()) {
            return false;
        }
        return std::ranges::all_of(run, IsMeshShaderPathItem);
    }
} // namespace Engine
