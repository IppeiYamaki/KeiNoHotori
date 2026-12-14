#include "Engine/Render/ParticlePass.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <numeric>
#include <optional>

#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/PipelineStateCache.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief 粒ごとの頂点をリングから切り出すときの境界（頂点バッファに 256 の境界は要らない。ParticleInstance の 32 バイトも 16 の倍数）。
        constexpr std::uint32_t kInstanceAlignment = 16;
        static_assert(sizeof(ParticleInstance) % kInstanceAlignment == 0, "ParticleInstance must be a multiple of the instance alignment.");

        /// @brief 区画の終わりに、粒が必ず残す大きさ（定数の 1 枠。256 バイト）。粒の後の PostEffectPass は、区画の残りを数えずに PostEffectCB を
        ///        切り出し、切り出せないと場面の的を写さずに出力へ戻る（場面が消える）。粒の後の使用がこの大きさまでなら、256 の境界へ
        ///        切り上げても PostEffectCB は入る（区画の大きさは 512 の倍数。UploadRing::Initialize が確かめる）。
        constexpr std::uint64_t kReservedTailBytes = UploadRing::kDefaultAlignment;
        static_assert(sizeof(PostEffectCB) <= kReservedTailBytes, "The reserved tail must hold one PostEffectCB.");

        /// @brief 丸い粒のテクスチャの画素（RGB は白、A は中心で 1、縁で 0。間は smoothstep で滑らかに落とす）。
        [[nodiscard]] std::vector<std::uint8_t> MakeDefaultParticlePixels() {
            constexpr std::uint32_t size = ParticlePass::kDefaultTextureSize;
            constexpr float halfSize = static_cast<float>(size) * 0.5f;
            std::vector<std::uint8_t> pixels(static_cast<std::size_t>(size) * size * 4);
            for (std::uint32_t y = 0; y < size; ++y) {
                for (std::uint32_t x = 0; x < size; ++x) {
                    // 画素の中心の、板の中心からの距離（縁の内側に接する円で 1）
                    const float dx = (static_cast<float>(x) + 0.5f - halfSize) / halfSize;
                    const float dy = (static_cast<float>(y) + 0.5f - halfSize) / halfSize;
                    const float t = std::clamp(1.0f - std::sqrt(dx * dx + dy * dy), 0.0f, 1.0f);
                    const float alpha = t * t * (3.0f - 2.0f * t);
                    const std::size_t index = (static_cast<std::size_t>(y) * size + x) * 4;
                    pixels[index + 0] = 255;
                    pixels[index + 1] = 255;
                    pixels[index + 2] = 255;
                    pixels[index + 3] = static_cast<std::uint8_t>(std::lround(alpha * 255.0f));
                }
            }
            return pixels;
        }

        /// @brief 混ぜ方に合うブレンドの状態の種類。
        [[nodiscard]] BlendStateType ToBlendStateType(ParticleBlendMode mode) {
            return mode == ParticleBlendMode::AlphaBlend ? BlendStateType::AlphaBlend : BlendStateType::Additive;
        }

        /// @brief 粒の PSO の鍵（両面 + 深度は読むだけ + 混ぜ方 + 三角形 + 描く先の形式とサンプルの数。版はシェーダーの今の版）。
        /// @note  描く先は場面の的（Rgba16Float + D24S8。多重サンプルなら 2 以上。9aa。9e1 からは、作れたフレームはいつも）、作れないフレームは出力（裏のバッファか、
        ///        Debug の最後の的か編集用の的）。形式とサンプルの数は決め打ちせず、RenderContext の今の描く先から取る（決め打ちすると、描く先と合わない Draw ごとにデバッグレイヤーが #613 を出す）。
        [[nodiscard]] PipelineStateKey MakePipelineStateKey(const Shader& shader, ParticleBlendMode mode, const RenderContext& context) {
            PipelineStateKey key{};
            key.m_shader = &shader;
            key.m_shaderVersion = shader.GetVersion();
            key.m_rasterizer = RasterizerStateType::CullNone;
            key.m_depthStencil = DepthStencilStateType::ReadOnly;
            key.m_blend = ToBlendStateType(mode);
            key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            key.m_renderTargetFormat = context.GetTargetColorFormat();
            key.m_depthFormat = context.GetTargetDepthFormat();
            key.m_sampleCount = context.GetTargetSampleCount();
            return key;
        }
    } // namespace

    ParticlePass::~ParticlePass() { Finalize(); }

    bool ParticlePass::Initialize(GraphicsDevice& device, RenderSystem& renderSystem) {
        if (m_pipelineStates != nullptr) {
            return true;
        }
        m_shader = renderSystem.GetStandardShader(StandardShader::Particle);
        if (m_shader == nullptr) {
            ENGINE_LOG_ERROR("failed: the standard Particle shader is not loaded.");
            Finalize();
            return false;
        }
        // 丸い粒は資産のファイルにせず、ここで作る（遠くでちらつかないように、ミップも作る。失敗の Error は Texture が出す）
        const std::vector<std::uint8_t> pixels = MakeDefaultParticlePixels();
        // 色の絵として作る（粒のテクスチャは色。白で A だけが変わるので、RGB はどちらの SRV で読んでも 1。9e1）
        if (!m_defaultTexture.Create(device, kDefaultTextureSize, kDefaultTextureSize, pixels, true, L"ParticleDefaultTexture", TextureColorSpace::Color)) {
            Finalize();
            return false;
        }
        // PSO の表は、RenderSystem が持つ物を借りる（RenderSystem はパスを終えてから手放す）。PSO は作っておかない（描く先の形式で、最初に描くときに作る）
        m_pipelineStates = &renderSystem.GetPipelineStateCache();
        m_hasWarnedOverflow = false;
        return true;
    }

    void ParticlePass::Finalize() {
        m_sortDistances.clear();
        m_sortOrder.clear();
        // 丸い粒は遅延解放の列へ（GraphicsDevice::Finalize が GPU を待った後に手放す。落ちたデバイスでは AbandonResources が捨てる）
        m_defaultTexture.Destroy();
        m_pipelineStates = nullptr;
        m_shader.reset();
    }

    void ParticlePass::Draw(RenderContext& context) {
        ENGINE_ASSERT(m_pipelineStates != nullptr && m_shader != nullptr, "ParticlePass is not initialized.");
        const std::span<const ParticleItem> items = context.m_frame.m_queue.GetParticleItems();
        // 粒が無ければ、命令を何も積まない
        if (items.empty()) {
            return;
        }
        // 描く粒の数は、上限と、区画の残り（後の物のために残す枠を除く。RenderContext::GetUsableRingBytes。Debug で編集用の視点を描くフレームの、メインの視点では、
        // 編集用の視点の定数の分を除く。8c-2）から終わりの 1 枠（kReservedTailBytes）を除いた分の小さい方まで（後ろの要求から落とす）。GetRemainingBytes は
        // TryAllocate と同じ切り上げで数えるので、数えた分は必ず切り出せ、溢れの Error は出ない。終わりの 1 枠は、後に区画の残りを数えずに定数を
        // 切り出すパス（PostEffectPass）の分。上限は、前のパスが区画をあまり使わないフレームで、後の SpritePass と DebugLinePass の分を残すため
        std::size_t totalCount = 0;
        for (const ParticleItem& item : items) {
            totalCount += item.m_particles.size();
        }
        UploadRing& ring = context.m_device.GetUploadRing();
        const std::uint64_t remainingBytes = context.GetUsableRingBytes(kInstanceAlignment);
        const std::uint64_t usableBytes = remainingBytes > kReservedTailBytes ? remainingBytes - kReservedTailBytes : 0;
        const std::size_t fitCount = static_cast<std::size_t>(usableBytes / sizeof(ParticleInstance));
        const std::size_t count = std::min({ totalCount, kMaxInstanceCount, fitCount });
        if (count < totalCount && !m_hasWarnedOverflow) {
            // どちらで切ったかを分けて出す（直す所が違う。上限なら粒を減らし、区画なら前のパスの区画の使用を見る）
            if (count == fitCount) {
                ENGINE_LOG_WARN(std::format("ParticlePass draws {} of {} particles: the rest do not fit in the UploadRing segment ({} bytes per frame).", count,
                    totalCount, ring.GetBytesPerFrame()));
            }
            else {
                ENGINE_LOG_WARN(std::format("ParticlePass draws {} of {} particles: the rest exceed {} particles per frame.", count, totalCount, kMaxInstanceCount));
            }
            m_hasWarnedOverflow = true;
        }
        if (count == 0) {
            return; // 区画が残っていない（大きさ 0 の切り出しも Error になるので、切り出さない）
        }
        const std::uint64_t bytes = static_cast<std::uint64_t>(count) * sizeof(ParticleInstance);
        const std::optional<UploadAllocation> allocation = ring.TryAllocate(bytes, kInstanceAlignment);
        if (!allocation) {
            return; // 切り出せなかった（残りを数えてから切り出すので、ふつうは起きない。Error は UploadRing が出す）
        }

        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        // 板の 4 つの角（三角形の帯）を、粒ごとに 1 つ進める。帯は PSO に入らない（PSO は三角形の種類だけ）コマンドリストの状態なので、ここで置く
        // （置き忘れても文は出ず、前のパスの三角形のリストのまま描かれ、板が三角形の半分になる）。粒ごとの頂点は、このフレームの区画に書く
        // （この区画は、GraphicsDevice::BeginFrame がこの組のフェンスを待った後に頭に戻してあるので、GPU はもう読んでいない）
        commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        D3D12_VERTEX_BUFFER_VIEW vertexBufferView{};
        vertexBufferView.BufferLocation = allocation->m_gpu;
        vertexBufferView.SizeInBytes = static_cast<UINT>(bytes);
        vertexBufferView.StrideInBytes = sizeof(ParticleInstance);
        commandList->IASetVertexBuffers(0, 1, &vertexBufferView);

        ParticleInstance* const instances = static_cast<ParticleInstance*>(allocation->m_cpu);
        // 混ぜ方とテクスチャは、最初の要求で必ず置く（テクスチャの番号 0 は前のパスの値が残るので、置かないと前の物のテクスチャで描かれる）
        std::optional<ParticleBlendMode> boundBlendMode;
        std::optional<const Texture*> boundTexture;
        std::size_t written = 0;
        for (const ParticleItem& item : items) {
            if (written == count) {
                break;
            }
            // 要求の粒を、切り出しの続きに写す（上限か区画で切った要求は、頭から入る分だけ）
            const std::size_t itemCount = std::min(item.m_particles.size(), count - written);
            ParticleInstance* const destination = instances + written;
            if (item.m_blendMode == ParticleBlendMode::AlphaBlend) {
                SortBackToFront(item.m_particles, context.GetView().m_position);
                for (std::size_t i = 0; i < itemCount; ++i) {
                    destination[i] = item.m_particles[m_sortOrder[i]];
                }
            }
            else {
                std::memcpy(destination, item.m_particles.data(), itemCount * sizeof(ParticleInstance));
            }
            const std::size_t firstInstance = written;
            written += itemCount;

            if (item.m_blendMode != boundBlendMode) {
                // シェーダーの読み直しで版が進んだら、ここで新しい版の PSO を作る
                ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreate(MakePipelineStateKey(*m_shader, item.m_blendMode, context));
                if (pipelineState == nullptr) {
                    continue; // 作れない鍵（Error は PipelineStateCache が鍵ごとに 1 回出す）。その要求は描かない（前のパスの PSO のまま描かない。次の要求で、もう一度置く）
                }
                commandList->SetPipelineState(pipelineState);
                boundBlendMode = item.m_blendMode;
            }
            // 作っていない Texture（Create の前か失敗）を渡すと、FW11 では粒が見えなくなった（0 を読む）ので、アサートで知らせる。
            // D3D12 では枡の無い表は置けないので、その要求は描かない（見え方は FW11 と同じ）
            const Texture* const texture = item.m_texture;
            ENGINE_ASSERT(texture == nullptr || texture->IsCreated(), "ParticleItem texture is not created.");
            if (texture != nullptr && !texture->IsCreated()) {
                continue;
            }
            if (boundTexture != texture) {
                commandList->SetGraphicsRoot32BitConstant(kRootParameterTextureIndices, (texture != nullptr ? *texture : m_defaultTexture).GetSrvIndex(), kBaseColorTextureSlot);
                boundTexture = texture;
            }
            commandList->DrawInstanced(4, static_cast<UINT>(itemCount), 0, static_cast<UINT>(firstInstance));
        }
        // 状態を戻す物は無い（PSO に焼いてある。次のパスは自分の PSO と頂点のバッファとトポロジーを置く）
    }

    void ParticlePass::SortBackToFront(std::span<const ParticleInstance> particles, const Vector3& cameraPosition) {
        m_sortDistances.resize(particles.size());
        for (std::size_t i = 0; i < particles.size(); ++i) {
            m_sortDistances[i] = (particles[i].m_position - cameraPosition).LengthSquared();
        }
        m_sortOrder.resize(particles.size());
        std::iota(m_sortOrder.begin(), m_sortOrder.end(), 0u);
        std::stable_sort(m_sortOrder.begin(), m_sortOrder.end(), [this](std::uint32_t lhs, std::uint32_t rhs) { return m_sortDistances[lhs] > m_sortDistances[rhs]; });
    }
} // namespace Engine
