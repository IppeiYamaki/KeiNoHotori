#include "Engine/Render/SpritePass.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>

#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/PipelineStateCache.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Graphics/Texture.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief 四角ごとの頂点をリングから切り出すときの境界（頂点バッファに 256 の境界は要らない。SpriteInstance の 96 バイトも 16 の倍数）。
        constexpr std::uint32_t kInstanceAlignment = 16;

        /// @brief 2 つの描き方（PSO を作っておく物）。
        constexpr std::array<SpriteShading, 2> kShadings = { SpriteShading::Texture, SpriteShading::DistanceFieldText };

        /// @brief 画面の画素（左上が原点、y は下）を、出力のクリップ空間の xy（真ん中が原点、y は上）にする。
        ///        画素の縁（整数）は、クリップ空間の画素の縁にそのまま写る（倍率 1 の四角の縁が、半画素にじまない）。
        [[nodiscard]] Vector2 ToClipSpace(const Vector2& pixel, float width, float height) { return { pixel.x / width * 2.0f - 1.0f, 1.0f - pixel.y / height * 2.0f }; }

        /// @brief 四角の PSO の鍵（両面 + 深度は読むだけ + アルファで混ぜる + 三角形。版はシェーダーの今の版）。
        /// @note  描き方は、画面に重ねる UI の決まり（深度を書かない、両面、乗算済みでないアルファ）。
        ///        アルファの式は ONE / INV_SRC_ALPHA（AlphaBlend）。深度は z = 0 に描いて LESS_EQUAL で比べるので、どの深度でも通る。
        [[nodiscard]] PipelineStateKey MakePipelineStateKey(const Shader& shader, DXGI_FORMAT renderTargetFormat, DXGI_FORMAT depthFormat, std::uint32_t sampleCount) {
            PipelineStateKey key{};
            key.m_shader = &shader;
            key.m_shaderVersion = shader.GetVersion();
            key.m_rasterizer = RasterizerStateType::CullNone;
            key.m_depthStencil = DepthStencilStateType::ReadOnly;
            key.m_blend = BlendStateType::AlphaBlend;
            key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            // 描く先の形式とサンプルの数は、呼ぶ側が今の描く先から渡す（Draw は RenderContext から。ポストエフェクトの後に描くので、ふつうは出力で 1 サンプル）
            key.m_renderTargetFormat = renderTargetFormat;
            key.m_depthFormat = depthFormat;
            key.m_sampleCount = sampleCount;
            return key;
        }
    } // namespace

    SpritePass::~SpritePass() { Finalize(); }

    bool SpritePass::Initialize([[maybe_unused]] GraphicsDevice& device, RenderSystem& renderSystem) {
        if (m_pipelineStates != nullptr) {
            return true;
        }
        m_shader = renderSystem.GetStandardShader(StandardShader::Sprite);
        m_textShader = renderSystem.GetStandardShader(StandardShader::SpriteText);
        if (m_shader == nullptr || m_textShader == nullptr) {
            ENGINE_LOG_ERROR("failed: the standard Sprite or SpriteText shader is not loaded.");
            Finalize();
            return false;
        }
        // PSO の表と 1×1 の白は、RenderSystem が持つ物を借りる（RenderSystem はパスを終えてから手放す）
        m_pipelineStates = &renderSystem.GetPipelineStateCache();
        m_whiteTexture = &renderSystem.GetWhiteTexture();
        // 2 つの描き方の PSO は起動時に作っておく（最初に UI を描くフレームの遅れを避ける。シェーダーの読み直しで版が進んだら、Draw が新しい鍵で作り直す）
        for (const SpriteShading shading : kShadings) {
            // 起動時は、描く先がいつも出力（裏のバッファと同じ形式）なので、その形式で作る
            if (m_pipelineStates->FindOrCreate(MakePipelineStateKey(GetShader(shading), GraphicsDevice::kBackBufferFormat, GraphicsDevice::kDepthFormat, 1)) == nullptr) {
                Finalize(); // Error は PipelineStateCache が出す
                return false;
            }
        }
        m_hasWarnedOverflow = false;
        return true;
    }

    void SpritePass::Finalize() {
        m_whiteTexture = nullptr;
        m_pipelineStates = nullptr;
        m_textShader.reset();
        m_shader.reset();
    }

    void SpritePass::Draw(RenderContext& context) {
        ENGINE_ASSERT(m_pipelineStates != nullptr && m_shader != nullptr && m_textShader != nullptr, "SpritePass is not initialized.");
        const std::span<const SpriteItem> items = context.m_frame.m_queue.GetSpriteItems();
        const int width = context.m_outputWidth;
        const int height = context.m_outputHeight;
        // 四角が無いか、出力が 0 の大きさなら、命令を何も積まない（窓の無い使い手と、大きさを作り直せなかったときの守り）
        if (items.empty() || width <= 0 || height <= 0) {
            return;
        }
        // 区画の残り（後の物のために残す枠を除く。RenderContext::GetUsableRingBytes。8c-2）に入る分だけ描く（GetRemainingBytes は TryAllocate と同じ切り上げで数えるので、
        // 切った数は必ず切り出せ、溢れの Error は出ない）
        UploadRing& ring = context.m_device.GetUploadRing();
        const std::size_t count = static_cast<std::size_t>(std::min<std::uint64_t>(items.size(), context.GetUsableRingBytes(kInstanceAlignment) / sizeof(SpriteInstance)));
        if (count < items.size() && !m_hasWarnedOverflow) {
            ENGINE_LOG_WARN(std::format("SpritePass draws {} of {} sprites: the rest do not fit in the UploadRing segment ({} bytes per frame).", count, items.size(), ring.GetBytesPerFrame()));
            m_hasWarnedOverflow = true;
        }
        if (count == 0) {
            return;
        }
        const std::uint64_t bytes = count * sizeof(SpriteInstance);
        const std::optional<UploadAllocation> allocation = ring.TryAllocate(bytes, kInstanceAlignment);
        if (!allocation) {
            return; // 切り出せなかった（残りを数えてから切り出すので、ふつうは起きない。Error は UploadRing が出す）
        }
        // 四角ごとの頂点はこのフレームの区画に書く（この区画は、GraphicsDevice::BeginFrame がこの組のフェンスを待った後に頭に戻してあるので、GPU はもう読んでいない）
        const float widthPixels = static_cast<float>(width);
        const float heightPixels = static_cast<float>(height);
        SpriteInstance* const instances = static_cast<SpriteInstance*>(allocation->m_cpu);
        for (std::size_t i = 0; i < count; ++i) {
            const SpriteItem& item = items[i];
            SpriteInstance& instance = instances[i];
            for (std::size_t corner = 0; corner < instance.m_corners.size(); ++corner) {
                instance.m_corners[corner] = ToClipSpace(item.m_corners[corner], widthPixels, heightPixels);
            }
            instance.m_uvRect = item.m_uvRect;
            instance.m_color = item.m_color;
            instance.m_outlineColor = item.m_outlineColor;
            instance.m_textParams = Vector4(item.m_outlineEdge, item.m_overlayFillAlpha, 0.0f, 0.0f);
        }

        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        D3D12_VERTEX_BUFFER_VIEW vertexBufferView{};
        vertexBufferView.BufferLocation = allocation->m_gpu;
        vertexBufferView.SizeInBytes = static_cast<UINT>(bytes);
        vertexBufferView.StrideInBytes = sizeof(SpriteInstance);
        commandList->IASetVertexBuffers(0, 1, &vertexBufferView);

        std::size_t runStart = 0;
        // PSO は、描き方が前の続きと違うときだけ置き直す（全部がテクスチャの四角なら、始めに 1 回だけ）
        std::optional<SpriteShading> boundShading;
        while (runStart < count) {
            // テクスチャと描き方が同じ続きを 1 つにまとめる（並べた順は変えない）
            const Texture* texture = items[runStart].m_texture;
            const SpriteShading shading = items[runStart].m_shading;
            std::size_t runEnd = runStart + 1;
            while (runEnd < count && items[runEnd].m_texture == texture && items[runEnd].m_shading == shading) {
                ++runEnd;
            }
            const std::size_t runStartIndex = runStart;
            runStart = runEnd;
            if (shading != boundShading) {
                // シェーダーの読み直しで版が進んだら、ここで新しい版の PSO を作る
                ID3D12PipelineState* const pipelineState =
                    m_pipelineStates->FindOrCreate(MakePipelineStateKey(GetShader(shading), context.GetTargetColorFormat(), context.GetTargetDepthFormat(), context.GetTargetSampleCount()));
                if (pipelineState == nullptr) {
                    continue; // 作れない鍵の続きは描かない（Error は PipelineStateCache が鍵ごとに 1 回出す。次の続きで、もう一度置く）
                }
                commandList->SetPipelineState(pipelineState);
                boundShading = shading;
            }
            // 作っていない Texture（Create の前か失敗）を渡すと、FW11 では四角が見えなくなった（0 を読む）ので、アサートで知らせる。
            // D3D12 では中身の無い Texture の番号はどの枡も指さないので、その続きは描かない（見え方は FW11 と同じ）
            ENGINE_ASSERT(texture == nullptr || texture->IsCreated(), "SpriteItem texture is not created.");
            if (texture != nullptr && !texture->IsCreated()) {
                continue;
            }
            // UI は合成の後に見た目の色で出力へ描くので、見た目の値のまま読む SRV を置く（9e1。字のアトラスの R8 は SRV が 1 つで、同じ番号）
            commandList->SetGraphicsRoot32BitConstant(kRootParameterTextureIndices, (texture != nullptr ? *texture : *m_whiteTexture).GetDisplaySrvIndex(), kBaseColorTextureSlot);
            // 四角の 4 つの角（三角形の帯）を、四角ごとに 1 つ進める（続きの頭の四角から）
            commandList->DrawInstanced(4, static_cast<UINT>(runEnd - runStartIndex), 0, static_cast<UINT>(runStartIndex));
        }
        // 状態を戻す物は無い（PSO に焼いてある。次のパスは自分の PSO と頂点のバッファを置く）
    }

    const Shader& SpritePass::GetShader(SpriteShading shading) const { return shading == SpriteShading::DistanceFieldText ? *m_textShader : *m_shader; }
} // namespace Engine
