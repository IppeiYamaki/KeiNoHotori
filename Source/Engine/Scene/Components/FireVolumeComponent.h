#pragma once

#include <cstdint>
#include <memory>

#include "Engine/Graphics/FireVolume/FireVolumeHeat.h"
#include "Engine/Graphics/FireVolume/FireVolumeSettings.h"
#include "Engine/Scene/Component.h"
#include "Engine/Scene/IRenderable.h"

namespace Engine {
    /// @brief 体積の火（GPU の流体の計算）の Component。値と時間を持ち、FireVolumeItem を積む。計算と描画は FireVolumePass が行う。
    /// @note  GameObject の位置は、火の箱の底の真ん中（箱の大きさは FireVolumeSettings.h の格子 × 1 マス）。回転と拡大は使わない。
    ///        Update で固定の刻みを数えるので、Debug の停止の間は計算も止まる。1 フレームに描く火は 1 つ。
    class FireVolumeComponent final : public Component, public IRenderable {
    public:
        FireVolumeComponent();

        void SetSettings(const FireVolumeSettings& settings) { m_settings = settings; }
        [[nodiscard]] const FireVolumeSettings& GetSettings() const { return m_settings; }

        /// @brief 描く値（色の表の引き方と明るさ）。
        void SetRenderSettings(const FireVolumeRenderSettings& settings) { m_renderSettings = settings; }
        [[nodiscard]] const FireVolumeRenderSettings& GetRenderSettings() const { return m_renderSettings; }

        /// @brief 断面の表示を選ぶ（Debug の欄と同じ値。ENGINE_DEBUG_TOOLS の無い構成では無視する）。
        void SetSliceMode(FireVolumeSliceMode mode);
        [[nodiscard]] FireVolumeSliceMode GetSliceMode() const { return m_sliceMode; }

        /// @brief パスが読み戻した熱（明かりの強さと高さに使う。数フレーム遅れる。まだ読めていなければ m_isValid が false。H4）。
        [[nodiscard]] const FireVolumeHeatStats& GetHeatStats() const { return m_heatFeedback->m_stats; }

        /// @brief 火の要求を積む。
        void Submit(RenderQueue& queue) const override;

    private:
        void Update(float deltaTime) override;

#if ENGINE_DEBUG_TOOLS
        /// @brief 描く明るさと温度の範囲、重さの値（計算の刻み・圧力の回数・歩数など）、断面の種類と位置を選ぶ欄を出す。
        void OnDebugGui(IDebugGui& gui) override;
#endif

        FireVolumeSettings m_settings;
        FireVolumeRenderSettings m_renderSettings;
        FireVolumeStepClock m_clock;
        std::uint64_t m_volumeId = 0;   ///< Component ごとの番号（1 から）
        std::uint64_t m_stepSerial = 0; ///< 刻みを進めるたびに増える番号
        std::uint32_t m_stepCount = 0;  ///< 最後に進めた刻みの数
        std::uint64_t m_frameSerial = 0; ///< Update のたびに増える番号
        float m_frameSeconds = 0.0f;    ///< 最後の Update の経った時間（秒。上限は 1 フレームの最大の刻みの分）
        FireVolumeSliceMode m_sliceMode = FireVolumeSliceMode::None;
        float m_slicePosition = 0.5f;   ///< 断面の奥行きの位置（0〜1）
        std::shared_ptr<FireVolumeHeatFeedback> m_heatFeedback = std::make_shared<FireVolumeHeatFeedback>(); ///< パスが読み戻した熱
    };
} // namespace Engine
