#include "Engine/Render/EditorPickItemDrawer.h"

#if ENGINE_DEBUG_TOOLS

#include <bit>

#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Graphics/Texture.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Render/RenderContext.h"
#include "Engine/Render/RenderItem.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/Math/ColorSpace.h"

namespace Engine {
    namespace {
        /// @brief 定数の大きさを、ルート CBV の境界へ切り上げる。
        [[nodiscard]] constexpr std::uint64_t AlignToConstantBuffer(std::uint64_t byteSize) {
            constexpr std::uint64_t alignment = UploadRing::kDefaultAlignment;
            return (byteSize + alignment - 1) / alignment * alignment;
        }
    } // namespace

    bool EditorPickItemDrawer::Initialize(RenderSystem& renderSystem) {
        m_shader = renderSystem.GetStandardShader(StandardShader::EditorPick);
        if (m_shader == nullptr) {
            ENGINE_LOG_ERROR("failed: the standard EditorPick shader is not loaded.");
            Finalize();
            return false;
        }
        m_pipelineStates = &renderSystem.GetPipelineStateCache();
        m_whiteTexture = &renderSystem.GetWhiteTexture();
        m_hasWarnedNoSkinnedVariant = false;
        return true;
    }

    void EditorPickItemDrawer::Finalize() {
        m_pipelineStates = nullptr;
        m_whiteTexture = nullptr;
        m_shader.reset();
    }

    bool EditorPickItemDrawer::Draw(RenderContext& context, const RenderItem& item, std::uint32_t value, DepthStencilStateType depthStencil) {
        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        UploadRing& ring = context.m_device.GetUploadRing();
        const Material& material = *item.m_material;
        const bool isSkinRequested = !item.m_skinRows.empty();
        const bool isSkinned = isSkinRequested && m_shader->HasSkinnedVariant();
        if (isSkinRequested && !isSkinned && !m_hasWarnedNoSkinnedVariant) {
            ENGINE_LOG_WARN("the EditorPick shader has no skinned variant; skinned items are picked and outlined without skinning.");
            m_hasWarnedNoSkinnedVariant = true;
        }
        PipelineStateKey key{};
        key.m_shader = m_shader.get();
        key.m_shaderVersion = m_shader->GetVersion();
        key.m_isSkinned = isSkinned;
        key.m_rasterizer = material.IsDoubleSided() ? RasterizerStateType::CullNone : RasterizerStateType::CullBack;
        key.m_depthStencil = depthStencil;
        key.m_blend = BlendStateType::Opaque;
        key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        key.m_renderTargetFormat = context.GetTargetColorFormat();
        key.m_depthFormat = context.GetTargetDepthFormat();
        key.m_sampleCount = context.GetTargetSampleCount();
        ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreate(key);
        if (pipelineState == nullptr) {
            return true; // 作れない鍵（Error は PipelineStateCache が鍵ごとに 1 回出す）。この要求は描かない
        }
        commandList->SetPipelineState(pipelineState);
        // 基本色の A と切り抜きの境目（切り抜きの Material だけ）と、値（g_custom[0].x に asfloat で）。基本色のテクスチャの番号（無ければ白）
        MaterialCB materialConstants{};
        materialConstants.g_baseColor = ToShaderColor(material.GetBaseColor()); // 読むのは A だけだが、色の欄は決まりどおり直して書く（FW12-COL-001）
        materialConstants.g_alphaCutoff = material.GetAlphaMode() == AlphaMode::Cutout ? material.GetAlphaCutoff() : 0.0f;
        materialConstants.g_custom[0].x = std::bit_cast<float>(value);
        if (!m_materialConstants.WriteAndBind(ring, commandList, kRootParameterMaterialCB, materialConstants)) {
            return false;
        }
        const Texture* baseColorTexture = material.FindBaseColorTexture();
        const Texture& texture = baseColorTexture != nullptr && baseColorTexture->IsCreated() ? *baseColorTexture : *m_whiteTexture;
        commandList->SetGraphicsRoot32BitConstant(kRootParameterTextureIndices, texture.GetSrvIndex(), kBaseColorTextureSlot);
        item.m_mesh->Bind(commandList);
        if (isSkinned) {
            SkinnedDrawBindings::BindSkinWeights(commandList, *item.m_mesh);
            if (!m_skinBindings.BindItem(ring, commandList, item)) {
                return false;
            }
        }
        // 物の番号（ワールド行列は、Draw の頭で RenderSystem が書いた物の表から、シェーダーが読む。DOD-1 の ③）
        if (!context.BindObject(item.m_objectIndex)) {
            return false; // 物の表を書けなかったフレーム（リングが溢れた。Error は UploadRing が出す）。この要求から後は描かない
        }
        const SubMesh& subMesh = item.m_mesh->GetSubMeshes()[item.m_subMeshIndex];
        if (subMesh.m_indexCount > 0) {
            commandList->DrawIndexedInstanced(subMesh.m_indexCount, 1, subMesh.m_startIndex, 0, 0);
        }
        return true;
    }

    EditorPickItemDrawer::~EditorPickItemDrawer() { Finalize(); }

    std::uint64_t EditorPickItemDrawer::EstimateRingBytes(const RenderItem& item, const RenderItem* previousItem) {
        std::uint64_t bytes = AlignToConstantBuffer(sizeof(MaterialCB)); // 物の番号（b1）はルート定数なので、リングから切り出さない（DOD-1 の ③）
        // スキンの要求は、SkinnedDrawBindings::BindItem が、前に描いた要求と骨の行（場所か数）が違うときだけ、SkinCB を丸ごと切り出す
        const bool isNewSkinRows = previousItem == nullptr || previousItem->m_skinRows.data() != item.m_skinRows.data() ||
            previousItem->m_skinRows.size() != item.m_skinRows.size();
        if (!item.m_skinRows.empty() && isNewSkinRows) {
            bytes += AlignToConstantBuffer(sizeof(SkinCB));
        }
        return bytes;
    }

    std::uint64_t EditorPickItemDrawer::EstimatePassRingBytes() {
        // 差分の無いスキンの要求のスロット 3 に置く 0（SkinnedDrawBindings がパスで 1 回書く。境界は定数の 1 枠で数える）
        return UploadRing::kDefaultAlignment;
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
