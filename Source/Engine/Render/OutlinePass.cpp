#include "Engine/Render/OutlinePass.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <format>
#include <optional>
#include <span>

#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/MeshletResources.h"
#include "Engine/Graphics/MorphOffsetStream.h"
#include "Engine/Graphics/PipelineStateCache.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/Math/ColorSpace.h"

namespace Engine {
    namespace {
        /// @brief 倍率を持たない Mesh に置く 1.0 を切り出す境界（頂点バッファに 256 の境界は要らない。SkinnedDrawBindings の 0 の差分と同じ）。
        constexpr std::uint32_t kOutlineScaleOneAlignment = 16;

        /// @brief DispatchMesh の 1 つの軸のグループの数の上限（D3D12 の決まり。サブメッシュのメッシュレットがこれより多ければ描かない。人の大きさのモデルでは起きない）。
        constexpr std::uint32_t kMaxDispatchMeshGroups = 65535;

        /// @brief 倍率を持たない Mesh のスロット 1 に置く 1.0 を、このフレームのリングに 1 つ書く。
        /// @return GPU の番地。リングが溢れたら 0（Error は UploadRing が出す）
        [[nodiscard]] std::uint64_t WriteOutlineScaleOne(UploadRing& ring) {
            const std::optional<UploadAllocation> allocation = ring.TryAllocate(sizeof(float), kOutlineScaleOneAlignment);
            if (!allocation) {
                return 0;
            }
            const float one = 1.0f;
            std::memcpy(allocation->m_cpu, &one, sizeof(one));
            return allocation->m_gpu;
        }

        /// @brief メッシュシェーダーの要求の MeshletCB（Mesh の生の SRV の番号と、描くサブメッシュのメッシュレットの範囲。スキンの要求は、頂点モーフの差分の
        ///        リングの中の位置も（差分の無い物と、このフレームに写していない物は kMeshletNoBuffer で、0 を読む）。7b）。
        [[nodiscard]] MeshletCB MakeMeshletConstants(const MeshletResources& meshlets, const MeshletRange& range, const GraphicsDevice& device, const RenderItem& item, std::uint64_t frameNumber) {
            MeshletCB constants{};
            constants.g_meshletVertexBufferIndex = meshlets.GetVertexBufferSrvIndex();
            constants.g_meshletOutlineScaleIndex = meshlets.GetOutlineScaleSrvIndex();
            constants.g_meshletOutlineNormalIndex = meshlets.GetOutlineNormalSrvIndex();
            constants.g_meshletTableIndex = meshlets.GetTableSrvIndex();
            constants.g_meshletVertexIndexOffset = meshlets.GetVertexIndexOffset();
            constants.g_meshletTriangleOffset = meshlets.GetTriangleOffset();
            constants.g_meshletFirst = range.m_first;
            constants.g_meshletCount = range.m_count;
            constants.g_meshletSkinWeightIndex = meshlets.GetSkinWeightSrvIndex();
            const std::uint64_t morphOffsetGpu = item.m_morphOffsets != nullptr ? item.m_morphOffsets->FindGpuAddress(frameNumber) : 0;
            if (morphOffsetGpu != 0) {
                constants.g_meshletMorphOffsetIndex = device.GetUploadRingSrvIndex();
                constants.g_meshletMorphOffsetByteOffset = device.GetUploadRingByteOffset(morphOffsetGpu);
                constants.g_meshletMorphOffsetByteSize = item.m_morphOffsets->GetVertexCount() * static_cast<std::uint32_t>(sizeof(Vector3)); // 列の外を読まないための大きさ
            }
            return constants;
        }
    } // namespace

    OutlinePass::~OutlinePass() { Finalize(); }

    bool OutlinePass::Initialize([[maybe_unused]] GraphicsDevice& device, RenderSystem& renderSystem) {
        if (m_pipelineStates != nullptr) {
            return true;
        }
        // シェーダーと PSO の表は、RenderSystem が持つ物を借りる（RenderSystem はパスを終えてから手放す）。PSO は RenderSystem の起動時の表で作ってある
        m_shader = renderSystem.GetStandardShader(StandardShader::Outline);
        if (m_shader == nullptr) {
            ENGINE_LOG_ERROR("failed: the standard Outline shader is not loaded.");
            Finalize();
            return false;
        }
        m_pipelineStates = &renderSystem.GetPipelineStateCache();
        m_hasWarnedNoSkinnedVariant = false;
        m_hasWarnedMeshShaderUnsupported = false;
        m_hasWarnedTooManyMeshlets = false;
        return true;
    }

    void OutlinePass::Finalize() {
        m_pipelineStates = nullptr;
        m_shader.reset();
    }

    void OutlinePass::Draw(RenderContext& context) {
        ENGINE_ASSERT(m_pipelineStates != nullptr && m_shader != nullptr, "OutlinePass is not initialized.");
        // 混ぜて描く Material は、透明の列にだけ積まれるので、不透明の列だけを見る
        const std::span<const RenderItem> items = context.m_frame.m_queue.GetOpaqueItems();
        // 輪郭線を描く物が無ければ、何もしない（リングも使わない）
        if (std::ranges::none_of(items, [](const RenderItem& item) { return item.m_material->ShouldDrawOutline(); })) {
            return;
        }
        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        // メッシュシェーダーを流す口（7b。使えない GPU では nullptr。メッシュシェーダーの要求を頂点シェーダーの道にする印にも使う）
        ID3D12GraphicsCommandList6* const meshShaderCommandList = context.m_meshShaderCommandList;
        UploadRing& ring = context.m_device.GetUploadRing();
        // 倍率を持たない Mesh のスロット 1 に置く 1.0（このフレームの区画に 1 つ書く。番地はこの Draw の間だけ使い、フレームをまたいで覚えない）
        const std::uint64_t scaleOneGpu = WriteOutlineScaleOne(ring);
        if (scaleOneGpu == 0) {
            return; // リングが溢れた（Error は UploadRing が出す）。輪郭線を描かない
        }
        // スキンの要求の b4 とスロット 3 の覚えを消す（前のパスが別の物を置いているかもしれない）
        m_skinBindings.NewPass();

        // 表を消して殻の裏の面だけを描き（本体の手前の殻の面は消え、シルエットの外にはみ出した裏の面だけが残る）、深度を LESS_EQUAL で比べて書き
        // （後の透明の物が、輪郭線の奥で隠れるように）、色の A で後ろと混ぜる。形式は今の描く先（場面の的か出力）から取る
        PipelineStateKey key{};
        key.m_shader = m_shader.get();
        key.m_shaderVersion = m_shader->GetVersion();
        key.m_rasterizer = RasterizerStateType::CullFront;
        key.m_depthStencil = DepthStencilStateType::ReadWrite;
        key.m_blend = BlendStateType::AlphaBlend;
        key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        key.m_renderTargetFormat = context.GetTargetColorFormat();
        key.m_depthFormat = context.GetTargetDepthFormat();
        key.m_sampleCount = context.GetTargetSampleCount(); // 多重サンプルの場面の的なら、殻の外の縁と本体との境もサンプルごとに描かれる（9aa）
        ID3D12PipelineState* boundPipelineState = nullptr;
        const Material* boundMaterial = nullptr;
        const Mesh* boundMesh = nullptr;
        bool isMeshBoundSkinned = false; // boundMesh を、スロット 2 の重みと一緒に置いたか
        for (const RenderItem& item : items) {
            // LOD の段の替わり目の帯の中は、割合の大きい方の段だけに輪郭線を描く（DOD-2a の ④）
            if (!item.m_material->ShouldDrawOutline() || item.m_isLodFadeSecondary || item.m_isLodFadeUnpaired) {
                continue;
            }
            const bool isSkinRequested = !item.m_skinRows.empty();
            // メッシュシェーダーで描くか（7b）: Material の技法が MeshShader で、GPU が使え、Shader に版（スキンの要求はスキンの版）があり、Mesh がメッシュレットを持つとき。
            // 頼まれたが GPU が使えなければ、Warn を 1 回出して頂点シェーダーで描く（版かメッシュレットが無い要求も、文を出さずに頂点シェーダー）
            const bool isMeshShaderRequested = item.m_material->GetOutlineTechnique() == OutlineTechnique::MeshShader;
            if (isMeshShaderRequested && meshShaderCommandList == nullptr && !m_hasWarnedMeshShaderUnsupported) {
                ENGINE_LOG_WARN("Mesh shader outlines are requested, but the GPU does not support mesh shaders (tier 1); the vertex shader outlines are drawn instead.");
                m_hasWarnedMeshShaderUnsupported = true;
            }
            const MeshletResources* const meshlets = isMeshShaderRequested && meshShaderCommandList != nullptr ? item.m_mesh->FindMeshletResources() : nullptr;
            const bool isMeshShader = meshlets != nullptr && (isSkinRequested ? m_shader->HasSkinnedMeshShaderVariant() : m_shader->HasMeshShaderVariant());
            const bool isSkinned = isSkinRequested && (isMeshShader || m_shader->HasSkinnedVariant());
            if (isSkinRequested && !isSkinned && !m_hasWarnedNoSkinnedVariant) {
                ENGINE_LOG_WARN("the Outline shader has no skinned variant (Shader::LoadSkinnedVariant); skinned outlines are drawn without skinning.");
                m_hasWarnedNoSkinnedVariant = true;
            }
            // 「スキンか」と「メッシュシェーダーか」で PSO を引き、変わったときだけ置く（D3D11 の、VS と入力レイアウトを置き直す形の代わり。PS は同じ）
            key.m_isSkinned = isSkinned;
            key.m_isMeshShader = isMeshShader;
            ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreate(key);
            if (pipelineState == nullptr) {
                continue; // 作れない鍵（Error は PipelineStateCache が鍵ごとに 1 回出す）。その要求は描かない
            }
            if (pipelineState != boundPipelineState) {
                commandList->SetPipelineState(pipelineState);
                boundPipelineState = pipelineState;
            }
            // 並べ替えてあるので、同じ Material が続く間は書き直さない
            if (item.m_material != boundMaterial) {
                OutlineCB outlineConstants{};
                outlineConstants.g_outlineColor = ToShaderColor(item.m_material->GetOutlineColor()); // 色はシェーダーの値に（9e1）
                outlineConstants.g_outlineSize = item.m_material->GetOutlineSize();
                outlineConstants.g_outlineAveragedNormals = item.m_material->IsOutlineAveragedNormalsEnabled() ? 1u : 0u;
                outlineConstants.g_outlineLightingMix = item.m_material->GetOutlineLightingMix();
                // 画面の太さの形は、太さを今の出力の高さのピクセル数にする（シェーダーが、その深さの 1 ピクセルのワールドの大きさを掛ける。9m8c）
                if (item.m_material->GetOutlineWidthSpace() == OutlineWidthSpace::Screen) {
                    outlineConstants.g_outlineScreenPixels =
                        item.m_material->GetOutlineSize() * kOutlineScreenHeightRatioPerSize * static_cast<float>(std::max(context.m_outputHeight, 0));
                }
                if (!m_outlineConstants.WriteAndBind(ring, commandList, kRootParameterOutlineCB, outlineConstants)) {
                    return; // リングが溢れた（Error は UploadRing が出す）。この要求から後は描かない
                }
                boundMaterial = item.m_material;
            }
            if (isMeshShader) {
                // メッシュシェーダーの要求（7b）: 入力アセンブラーのスロットは置かない（置いてある物は読まれない。boundMesh の覚えもそのまま）。スキンの要求は、b4 の骨の行を
                // 頂点シェーダーの道と同じ SkinnedDrawBindings で置く（スロット 3 の差分も置かれるが、メッシュシェーダーは読まない）
                if (isSkinned && !m_skinBindings.BindItem(ring, commandList, item)) {
                    return; // リングが溢れた（Error は UploadRing が出す）。この要求から後は描かない
                }
                // 物の番号（ワールド行列は、物の表からメッシュシェーダーが読む。DOD-1 の ③）
                if (!context.BindObject(item.m_objectIndex)) {
                    return; // 物の表を書けなかったフレーム（リングが溢れた。Error は UploadRing が出す）
                }
                // 要求のサブメッシュのメッシュレットの範囲だけを描く（番号が範囲の中にあることは RenderQueue::Submit で確かめてある）
                const MeshletRange range = meshlets->GetSubMeshRanges()[item.m_subMeshIndex];
                if (range.m_count == 0) {
                    continue;
                }
                if (range.m_count > kMaxDispatchMeshGroups) {
                    if (!m_hasWarnedTooManyMeshlets) {
                        ENGINE_LOG_WARN(std::format("a sub-mesh has {} meshlets, more than DispatchMesh can take ({}); its mesh shader outline is not drawn.", range.m_count, kMaxDispatchMeshGroups));
                        m_hasWarnedTooManyMeshlets = true;
                    }
                    continue;
                }
                if (!m_meshletConstants.WriteAndBind(ring, commandList, kRootParameterMeshletCB, MakeMeshletConstants(*meshlets, range, context.m_device, item, ring.GetFrameNumber()))) {
                    return;
                }
                // グループ 1 つがメッシュレット 1 つ（OutlineMS の numthreads(128) が、頂点 64 と三角形 126 までを 1 回ずつで出す）
                meshShaderCommandList->DispatchMesh(range.m_count, 1, 1);
                continue;
            }
            // 同じ Mesh の静的な物とスキンの物が続いても、スキンの要求ではスロット 2 を必ず置くように、(Mesh, スキンか) の組で見る（FW11 と同じ）。
            // 入力レイアウトが読むスロット 0（と三角形の列）、1、4 は、ここで一緒に置く（置き忘れたスロットは、デバッグレイヤーが何も言わずに読まれる）
            if (item.m_mesh != boundMesh || isSkinned != isMeshBoundSkinned) {
                item.m_mesh->Bind(commandList);
                item.m_mesh->BindOutlineScales(commandList, scaleOneGpu);
                item.m_mesh->BindOutlineNormals(commandList);
                if (isSkinned) {
                    SkinnedDrawBindings::BindSkinWeights(commandList, *item.m_mesh);
                }
                boundMesh = item.m_mesh;
                isMeshBoundSkinned = isSkinned;
            }
            // スロット 3 の差分（物ごと）と b4 の骨の行
            if (isSkinned && !m_skinBindings.BindItem(ring, commandList, item)) {
                return; // リングが溢れた（Error は UploadRing が出す）。この要求から後は描かない
            }
            // 物の番号（ワールド行列は、物の表から頂点シェーダーが読む。DOD-1 の ③）
            if (!context.BindObject(item.m_objectIndex)) {
                return; // 物の表を書けなかったフレーム（リングが溢れた。Error は UploadRing が出す）
            }
            // 要求のサブメッシュの範囲だけを描く（番号が範囲の中にあることは RenderQueue::Submit で確かめてある）
            const SubMesh& subMesh = item.m_mesh->GetSubMeshes()[item.m_subMeshIndex];
            if (subMesh.m_indexCount == 0) {
                continue;
            }
            commandList->DrawIndexedInstanced(subMesh.m_indexCount, 1, subMesh.m_startIndex, 0, 0);
        }
        // 戻す物も外す物も無い（ラスタライザー、ブレンド、深度は PSO の中にあり、後のパスは自分の PSO を置く。スロット 1 と 4 は、後の PSO の入力レイアウトが
        // 読まない。スロット 2・3 と b4 は、スキンの要求を描く後のパスが、SkinnedDrawBindings::NewPass から置き直す。b10 は、ほかのパスが読まない）
    }
} // namespace Engine
