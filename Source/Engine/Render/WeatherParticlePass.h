#pragma once

#include <cstdint>
#include <memory>

#include "Engine/Render/IRenderPass.h"

namespace Engine {
    class ComputeShader;
    class GpuParticlePass;
    class PipelineStateCache;

    /// @brief 天気の粒（雨と雪）を、GPU の粒の土台（GpuParticlePass）に生むパス（天気の見た目の w2。計画の問 3 の A と、H の答え）。
    /// @note  RenderFrame::m_weatherParticles（Scene の天気の値）を読み、メインの視点で 1 フレーム 1 回、計算シェーダー WeatherEmitCS を流す。カメラの周りの箱
    ///        （横 2 × kBoxHalfWidth、雨は高さ kRainBoxHeight、雪は kSnowBoxHeight）の中に一様に候補を置き、その点の強さ（降る場所の円と縁）の割合だけ生む。
    ///        1 秒あたりの候補の数は、雨 kRainCandidatesPerSecond × 強さ、雪 kSnowCandidatesPerSecond × 強さ。1 フレームの候補は kMaxCandidatesPerFrame まで。
    ///        生む前に粒の空きの数を読み、kMinFreeParticles を切ったら、そのフレームは生まない（土台の「生めなかった数」の Warn を出さない。滴の枠を残す）。
    ///        当たりの入れ物（GpuParticlePass::SetHitTarget）は使わない（濡れの流れの物）。GpuParticlePass のすぐ前に足す（同じ後の束）。
    class WeatherParticlePass final : public IRenderPass {
    public:
        /// @param gpuParticles GPU の粒の土台（借用。このパスより長く生きること）
        explicit WeatherParticlePass(GpuParticlePass& gpuParticles);
        ~WeatherParticlePass() override;
        WeatherParticlePass(const WeatherParticlePass&) = delete;
        WeatherParticlePass& operator=(const WeatherParticlePass&) = delete;

        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        void PrepareFrame(const RenderFrame& frame) override;
        void Draw(RenderContext& context) override;
        [[nodiscard]] bool IsReplacedByPathTrace() const override { return true; } ///< パストレースの視点では生まない（土台も描かない）
        void OnResize([[maybe_unused]] RenderViewId view, [[maybe_unused]] int width, [[maybe_unused]] int height) override {}
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"WeatherParticlePass"; }

        /// @brief 箱の横の半分の幅（m。GpuParticles.hlsli の GPU_PARTICLE_WEATHER_BOX_HALF と同じ）。
        static constexpr float kBoxHalfWidth = 20.0f;
        /// @brief 雨の箱の高さ（m。カメラの 10 m 下から 20 m 上まで）と、雪の箱の高さ（カメラの 4 m 下から 6 m 上まで。命が土台の kIdleFrames より短くなる高さ）。
        static constexpr float kRainBoxHeight = 30.0f;
        static constexpr float kSnowBoxHeight = 10.0f;
        /// @brief 1 秒あたりの候補の数（強さ 1 のとき。箱の全部が降る場所の中なら、全部生む）。
        static constexpr float kRainCandidatesPerSecond = 6000.0f;
        static constexpr float kSnowCandidatesPerSecond = 2500.0f;
        /// @brief 1 フレームの候補の数の上限（雨と雪の合計）。
        static constexpr std::uint32_t kMaxCandidatesPerFrame = 512;
        /// @brief 生む前に要る空きの数（滴の分 2,048 + 1 フレームの上限。H の答えの 2）。
        static constexpr std::uint32_t kMinFreeParticles = 2048 + kMaxCandidatesPerFrame;
        /// @brief 降る場所の数の上限（WeatherSystem::kMaxAreas と同じ）。
        static constexpr std::uint32_t kMaxAreas = 16;
        /// @brief 火の粉の出どころの数の上限（FireLightComponent::kMaxEmberSources と同じ。天気の見た目の w5）と、1 フレームの火の粉の候補の上限。
        static constexpr std::uint32_t kMaxEmberSources = 32;
        static constexpr std::uint32_t kMaxEmbersPerFrame = 128;
        /// @brief 水しぶきの出どころの数の上限（カメラの、線への最短の距離が近い順。R の水しぶき。r1 で 32 から 64 に）と、1 フレームの水しぶきの候補の上限。
        static constexpr std::uint32_t kMaxSpraySources = 64;
        static constexpr std::uint32_t kMaxSprayPerFrame = 384;

        /// @brief 出どころの組の 1 フレームの候補の数（毎秒の数の和 × 時間 + 端数。上限で止め、そのときは端数を持ち越さない）。テスト用に公開する。
        [[nodiscard]] static std::uint32_t ComputeSourceCount(float ratePerSecond, float deltaTime, float& carry, std::uint32_t maxPerFrame);

        /// @brief 線か奥行きのある水しぶきの出どころの、毎秒の数に掛ける割合（境目の手前でなめらかに 0 にする。r1）。テスト用に公開する。
        /// @param distance 出どころの線への最短の距離（m）
        /// @param boundary 境目（m。その Component の出す距離と、選ばれなかった中で一番近い出どころの距離の、近い方）
        /// @return 境目より kSprayFadeWidth（境目の 1/4 の方が短ければ、そちら）手前までは 1、境目で 0（smoothstep）。境目が 0 以下か、値が有限でなければ 0
        [[nodiscard]] static float ComputeSprayFade(float distance, float boundary);
        /// @brief 線か奥行きのある出どころを薄くする幅の上限（m。r1）。
        static constexpr float kSprayFadeWidth = 8.0f;

        /// @brief 火の粉の 1 フレームの候補の数（出どころの毎秒の数の和 × 時間 + 端数。上限で止め、そのときは端数を持ち越さない）。テスト用に公開する。
        [[nodiscard]] static std::uint32_t ComputeEmberCount(float ratePerSecond, float deltaTime, float& carry);

        /// @brief 雨と雪の 1 フレームの候補の数を決める（時間 × 毎秒の数に、前のフレームの端数を足す。合計が上限を超えたら比で縮める）。テスト用に公開する。
        /// @param carry 前のフレームの端数（雨、雪。書き替える）
        static void ComputeCandidateCounts(float rainIntensity, float snowIntensity, float deltaTime, float (&carry)[2], std::uint32_t& outRain, std::uint32_t& outSnow);

    private:
        GpuParticlePass* m_gpuParticles = nullptr;      ///< 借用
        PipelineStateCache* m_pipelineStates = nullptr; ///< 借用
        std::shared_ptr<ComputeShader> m_emitShader;    ///< WeatherEmitCS
        std::uint64_t m_frameSerial = 0;                ///< PrepareFrame ごとに増える番号
        std::uint64_t m_lastEmitFrame = 0;              ///< 最後に流したフレーム（1 フレーム 1 回）
        std::uint32_t m_seed = 0;                       ///< 乱数の種（流すたびに増える）
        float m_carry[2] = { 0.0f, 0.0f };              ///< 候補の数の端数（雨、雪）
        float m_sprayCarry = 0.0f;                      ///< 水しぶきの候補の数の端数
        float m_emberCarry = 0.0f;                      ///< 火の粉の候補の数の端数
    };
} // namespace Engine
