#include "Engine/Render/WorldTextPass.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>

#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/PipelineStateCache.h"
#include "Engine/Graphics/RenderTarget.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Graphics/Texture.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Render/RenderContext.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Render/SceneTargetPass.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Render/SpritePass.h"
#include "Engine/Render/WorldTextProjection.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief 四角ごとの頂点をリングから切り出すときの境界（SpritePass と同じ）。
        constexpr std::uint32_t kInstanceAlignment = 16;

        /// @brief WorldTextPS の印（SpriteInstance::m_textParams の w）。
        constexpr float kFlagBackground = 1.0f;  ///< 地の板（色だけ）
        constexpr float kFlagNoOcclusion = 2.0f; ///< 物の陰に隠れない

        /// @brief 画面の画素（左上が原点、y は下）を、出力のクリップ空間の xy にする（SpritePass と同じ式）。
        [[nodiscard]] Vector2 ToClipSpace(const Vector2& pixel, float width, float height) { return { pixel.x / width * 2.0f - 1.0f, 1.0f - pixel.y / height * 2.0f }; }

        /// @brief 字の四角の PSO の鍵（SpritePass と同じ描き方: 両面 + 深度は読むだけ（z = 0）+ アルファで混ぜる + 三角形）。
        [[nodiscard]] PipelineStateKey MakePipelineStateKey(const Shader& shader, DXGI_FORMAT renderTargetFormat, DXGI_FORMAT depthFormat, std::uint32_t sampleCount) {
            PipelineStateKey key{};
            key.m_shader = &shader;
            key.m_shaderVersion = shader.GetVersion();
            key.m_rasterizer = RasterizerStateType::CullNone;
            key.m_depthStencil = DepthStencilStateType::ReadOnly;
            key.m_blend = BlendStateType::AlphaBlend;
            key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            key.m_renderTargetFormat = renderTargetFormat;
            key.m_depthFormat = depthFormat;
            key.m_sampleCount = sampleCount;
            return key;
        }
    } // namespace

    WorldTextPass::~WorldTextPass() { Finalize(); }

    bool WorldTextPass::Initialize([[maybe_unused]] GraphicsDevice& device, RenderSystem& renderSystem) {
        if (m_pipelineStates != nullptr) {
            return true;
        }
        m_shader = renderSystem.GetStandardShader(StandardShader::WorldText);
        if (m_shader == nullptr) {
            ENGINE_LOG_ERROR("failed: the standard WorldText shader is not loaded.");
            Finalize();
            return false;
        }
        m_pipelineStates = &renderSystem.GetPipelineStateCache();
        m_whiteTexture = &renderSystem.GetWhiteTexture();
        // PSO は起動時に作っておく（最初に字を描くフレームの遅れを避ける。描く先はいつも出力なので、その形式で作る）
        if (m_pipelineStates->FindOrCreate(MakePipelineStateKey(*m_shader, GraphicsDevice::kBackBufferFormat, GraphicsDevice::kDepthFormat, 1)) == nullptr) {
            Finalize(); // Error は PipelineStateCache が出す
            return false;
        }
        m_hasWarnedOverflow = false;
        return true;
    }

    void WorldTextPass::Finalize() {
        m_projected.clear();
        m_whiteTexture = nullptr;
        m_pipelineStates = nullptr;
        m_shader.reset();
    }

    void WorldTextPass::PrepareFrame(const RenderFrame& frame) {
        if (m_sceneTargetPass == nullptr) {
            return;
        }
        const std::span<const WorldTextItem> items = frame.m_queue.GetWorldTextItems();
        if (std::any_of(items.begin(), items.end(), [](const WorldTextItem& item) { return item.m_isOccluded; })) {
            m_sceneTargetPass->RequireDepthResolveTarget();
        }
    }

    void WorldTextPass::Draw(RenderContext& context) {
        ENGINE_ASSERT(m_pipelineStates != nullptr && m_shader != nullptr, "WorldTextPass is not initialized.");
        const std::span<const WorldTextItem> items = context.m_frame.m_queue.GetWorldTextItems();
        const std::span<const WorldTextGlyph> glyphs = context.m_frame.m_queue.GetWorldTextGlyphs();
        const int width = context.m_outputWidth;
        const int height = context.m_outputHeight;
        // 塊が無い、編集用の視点、出力が 0 の大きさなら、命令を何も積まない
        if (items.empty() || context.m_viewFrame.m_id != RenderViewId::Main || width <= 0 || height <= 0) {
            return;
        }
        const RenderView& view = context.GetView();
        const Vector2 outputSize(static_cast<float>(width), static_cast<float>(height));

        // 1. 塊を写し、カメラから遠い順に並べる（写せない塊は描かない）
        m_projected.clear();
        std::vector<WorldTextProjection> projections(items.size());
        bool needsDepth = false;
        for (std::size_t index = 0; index < items.size(); ++index) {
            const std::optional<WorldTextProjection> projection = TryProjectWorldText(items[index], view.m_view, view.m_projection, view.m_position, outputSize);
            if (!projection) {
                continue;
            }
            projections[index] = *projection;
            m_projected.push_back(ProjectedItem{ static_cast<std::uint32_t>(index), projection->m_viewDepth });
            needsDepth = needsDepth || items[index].m_isOccluded;
        }
        if (m_projected.empty()) {
            return;
        }
        std::stable_sort(m_projected.begin(), m_projected.end(), [](const ProjectedItem& a, const ProjectedItem& b) { return a.m_viewDepth > b.m_viewDepth; });

        // 2. 場面の深度（隠れる塊があるときだけ）。読めないフレームは、隠れる塊も隠さずに描く
        std::optional<std::uint32_t> depthSrvIndex;
        if (needsDepth && m_sceneTargetPass != nullptr) {
            if (RenderTarget* const sceneTarget = m_sceneTargetPass->FindActiveTarget(context); sceneTarget != nullptr && m_sceneTargetPass->CanResolveDepth(context, *sceneTarget)) {
                RenderTarget& depthSource = m_sceneTargetPass->ResolveDepth(context, *sceneTarget);
                context.m_stateTracker.Transition(depthSource.GetDepth(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                depthSrvIndex = depthSource.GetDepthSrvIndex();
                // 解決で描く先が深度の的に変わることがあるので、出力へ戻す（遷移はここで 1 回で出す）
                context.BindBackBuffer();
            }
        }

        // 3. 四角の数を数え、リングの区画の残りに入る分だけ切り出す
        std::size_t total = 0;
        for (const ProjectedItem& projected : m_projected) {
            total += items[projected.m_itemIndex].m_glyphCount;
        }
        UploadRing& ring = context.m_device.GetUploadRing();
        const std::size_t count = static_cast<std::size_t>(std::min<std::uint64_t>(total, context.GetUsableRingBytes(kInstanceAlignment) / sizeof(SpriteInstance)));
        if (count < total && !m_hasWarnedOverflow) {
            ENGINE_LOG_WARN(std::format("WorldTextPass draws {} of {} quads: the rest do not fit in the UploadRing segment ({} bytes per frame).", count, total, ring.GetBytesPerFrame()));
            m_hasWarnedOverflow = true;
        }
        if (count == 0) {
            return;
        }
        const std::uint64_t bytes = count * sizeof(SpriteInstance);
        const std::optional<UploadAllocation> allocation = ring.TryAllocate(bytes, kInstanceAlignment);
        if (!allocation) {
            return; // Error は UploadRing が出す
        }

        // 4. 四角ごとの頂点を書く（並べた塊の順、塊の中は積んだ順）。続きの頭の四角のテクスチャを覚えておく
        SpriteInstance* const instances = static_cast<SpriteInstance*>(allocation->m_cpu);
        std::vector<const Texture*> textures(count, nullptr);
        std::size_t written = 0;
        for (const ProjectedItem& projected : m_projected) {
            const WorldTextItem& item = items[projected.m_itemIndex];
            const WorldTextProjection& projection = projections[projected.m_itemIndex];
            // 深度を読めないフレームは、隠れる塊も隠れない印で描く
            const bool isOccluded = item.m_isOccluded && depthSrvIndex.has_value();
            for (std::uint32_t g = 0; g < item.m_glyphCount && written < count; ++g) {
                const WorldTextGlyph& glyph = glyphs[item.m_firstGlyph + g];
                const float left = projection.m_screenAnchor.x + glyph.m_rect.x * projection.m_pixelsPerUnit;
                const float top = projection.m_screenAnchor.y + glyph.m_rect.y * projection.m_pixelsPerUnit;
                const float right = projection.m_screenAnchor.x + glyph.m_rect.z * projection.m_pixelsPerUnit;
                const float bottom = projection.m_screenAnchor.y + glyph.m_rect.w * projection.m_pixelsPerUnit;
                SpriteInstance& instance = instances[written];
                instance.m_corners = { ToClipSpace(Vector2(left, top), outputSize.x, outputSize.y), ToClipSpace(Vector2(right, top), outputSize.x, outputSize.y),
                    ToClipSpace(Vector2(left, bottom), outputSize.x, outputSize.y), ToClipSpace(Vector2(right, bottom), outputSize.x, outputSize.y) };
                instance.m_uvRect = glyph.m_uvRect;
                instance.m_color = Vector4(glyph.m_color.x, glyph.m_color.y, glyph.m_color.z, glyph.m_color.w * projection.m_fadeAlpha);
                instance.m_outlineColor = Vector4(glyph.m_outlineColor.x, glyph.m_outlineColor.y, glyph.m_outlineColor.z, glyph.m_outlineColor.w * projection.m_fadeAlpha);
                const float flags = (glyph.m_texture == nullptr ? kFlagBackground : 0.0f) + (isOccluded ? 0.0f : kFlagNoOcclusion);
                instance.m_textParams = Vector4(glyph.m_outlineEdge, glyph.m_overlayFillAlpha * projection.m_fadeAlpha, projection.m_depth, flags);
                textures[written] = glyph.m_texture;
                ++written;
            }
        }

        // 5. テクスチャが同じ続きごとに描く（並べた順は変えない）
        ID3D12PipelineState* const pipelineState =
            m_pipelineStates->FindOrCreate(MakePipelineStateKey(*m_shader, context.GetTargetColorFormat(), context.GetTargetDepthFormat(), context.GetTargetSampleCount()));
        if (pipelineState == nullptr) {
            return; // Error は PipelineStateCache が鍵ごとに 1 回出す
        }
        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        commandList->SetPipelineState(pipelineState);
        commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        D3D12_VERTEX_BUFFER_VIEW vertexBufferView{};
        vertexBufferView.BufferLocation = allocation->m_gpu;
        vertexBufferView.SizeInBytes = static_cast<UINT>(bytes);
        vertexBufferView.StrideInBytes = sizeof(SpriteInstance);
        commandList->IASetVertexBuffers(0, 1, &vertexBufferView);
        // 場面の深度は番号 5（隠れる塊が無いか読めないフレームは、白を置く。印で読まない）
        commandList->SetGraphicsRoot32BitConstant(kRootParameterTextureIndices, depthSrvIndex.value_or(m_whiteTexture->GetDisplaySrvIndex()), kPostEffectSourceTextureSlot);
        std::size_t runStart = 0;
        while (runStart < written) {
            const Texture* const texture = textures[runStart];
            std::size_t runEnd = runStart + 1;
            while (runEnd < written && textures[runEnd] == texture) {
                ++runEnd;
            }
            const std::size_t runStartIndex = runStart;
            runStart = runEnd;
            ENGINE_ASSERT(texture == nullptr || texture->IsCreated(), "WorldTextGlyph texture is not created.");
            if (texture != nullptr && !texture->IsCreated()) {
                continue;
            }
            // 字は合成の後に見た目の色で出力へ描くので、見た目の値のまま読む SRV を置く（SpritePass と同じ）
            commandList->SetGraphicsRoot32BitConstant(kRootParameterTextureIndices, (texture != nullptr ? *texture : *m_whiteTexture).GetDisplaySrvIndex(), kBaseColorTextureSlot);
            commandList->DrawInstanced(4, static_cast<UINT>(runEnd - runStartIndex), 0, static_cast<UINT>(runStartIndex));
        }
        // 状態を戻す物は無い（PSO に焼いてある。FW12-GPU-002）
    }
} // namespace Engine
