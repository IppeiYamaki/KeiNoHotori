#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <span>

#include "Engine/Render/IRenderPass.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class ComputeShader;
    class GpuParticlePass;
    class PipelineStateCache;
    struct WaterfallItem;

    /// @brief 滝つぼのしぶきと霧を、GPU の粒の土台（GpuParticlePass）に生むパス（9 の段の 9e2w の c⑤。問 c5-3 の A。R の WeatherParticlePass と同じ形）。
    /// @note  滝の要求（RenderQueue::GetWaterfallItems）を読み、メインの視点で 1 フレーム 1 回、計算シェーダー WaterfallEmitCS を流す。滝ごとに、滝つぼの当たる線の上に
    ///        しぶき（跳ねて落ちる白い粒）と霧（大きく薄い板）を生む。1 秒あたりの数は、当たる線の幅 × 量 × 見た目の倍率 × 距離の掛け値
    ///        （カメラから kFullDistance までは 1、kMaxDistance で 0）。1 フレームの候補は kMaxCandidatesPerFrame まで、滝は kMaxWaterfalls 本まで。
    ///        生む前に粒の空きの数を読み、kMinFreeParticles を切ったら、そのフレームは生まない（土台の「生めなかった数」の Warn を出さない。天気と同じ余白）。
    ///        GpuParticlePass のすぐ前に足す（同じ後の束。WeatherParticlePass の後）。
    class WaterfallParticlePass final : public IRenderPass {
    public:
        /// @param gpuParticles GPU の粒の土台（借用。このパスより長く生きること）
        explicit WaterfallParticlePass(GpuParticlePass& gpuParticles);
        ~WaterfallParticlePass() override;
        WaterfallParticlePass(const WaterfallParticlePass&) = delete;
        WaterfallParticlePass& operator=(const WaterfallParticlePass&) = delete;

        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        void PrepareFrame(const RenderFrame& frame) override;
        void Draw(RenderContext& context) override;
        [[nodiscard]] bool IsReplacedByPathTrace() const override { return true; } ///< パストレースの視点では生まない（土台も描かない）
        void OnResize([[maybe_unused]] RenderViewId view, [[maybe_unused]] int width, [[maybe_unused]] int height) override {}
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"WaterfallParticlePass"; }

        /// @brief 粒を生む滝の数の上限（WaterfallEmitCS の WATERFALL_EMIT_MAX と同じ）。
        static constexpr std::uint32_t kMaxWaterfalls = 8;
        /// @brief 当たる線 1 m・量 1・倍率 1 の、1 秒あたりのしぶきと霧の数。
        ///        霧は大きな板が重なるので、数を少なくして 1 つを濃くする（内蔵の GPU で、落差 18 m の滝 2 本の霧が画面を覆っても重くならない数）。
        static constexpr float kSprayPerSecondPerMeter = 40.0f;
        static constexpr float kMistPerSecondPerMeter = 0.6f;
        /// @brief 距離の掛け値が 1 の距離と、0 になる距離（m。カメラから滝つぼの当たる線の真ん中まで）。
        static constexpr float kFullDistance = 60.0f;
        static constexpr float kMaxDistance = 150.0f;
        /// @brief 1 フレームの候補の数の上限（全部の滝の合計）。
        static constexpr std::uint32_t kMaxCandidatesPerFrame = 256;
        /// @brief 生む前に要る空きの数（滴の分 2,048 + 1 フレームの上限。天気と同じ決まり）。
        static constexpr std::uint32_t kMinFreeParticles = 2048 + kMaxCandidatesPerFrame;

        /// @brief 滝 1 本の 1 フレームの候補の数（しぶき、霧）。
        struct EmitCounts {
            std::uint32_t m_spray = 0;
            std::uint32_t m_mist = 0;
        };

        /// @brief 滝ごとの 1 フレームの候補の数を決める（毎秒の数 × 時間 + 前のフレームの端数。合計が上限を超えたら比で縮め、そのフレームは端数を持ち越さない）。
        ///        テスト用に公開する。
        /// @param carry 滝の並びの番号ごとの端数（しぶき、霧。書き替える。並びより後の番号の端数は 0 に戻す）
        static void ComputeEmitCounts(std::span<const WaterfallItem> waterfalls, const Vector3& cameraPosition, float deltaTime,
            std::array<std::array<float, 2>, kMaxWaterfalls>& carry, std::array<EmitCounts, kMaxWaterfalls>& outCounts);

    private:
        GpuParticlePass* m_gpuParticles = nullptr;                  ///< 借用
        PipelineStateCache* m_pipelineStates = nullptr;             ///< 借用
        std::shared_ptr<ComputeShader> m_emitShader;                ///< WaterfallEmitCS
        std::uint64_t m_frameSerial = 0;                            ///< PrepareFrame ごとに増える番号
        std::uint64_t m_lastEmitFrame = 0;                          ///< 最後に流したフレーム（1 フレーム 1 回）
        std::uint32_t m_seed = 0;                                   ///< 乱数の種（流すたびに増える）
        std::array<std::array<float, 2>, kMaxWaterfalls> m_carry{}; ///< 候補の数の端数（滝の並びの番号ごとの、しぶきと霧）
    };
} // namespace Engine
