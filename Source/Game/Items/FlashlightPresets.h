#pragma once

/// @brief 懐中電灯の光の値（スポット）。
struct FlashlightValues final {
    float m_intensity = 0.0f;  ///< 強さ
    float m_range = 0.0f;      ///< 届く距離（m）
    float m_outerAngle = 0.0f; ///< 外側の全角（ラジアン）
    float m_innerAngle = 0.0f; ///< 内側の全角（ラジアン）
};

/// @brief 懐中電灯の光の値（D3D12 にも Scene にも触れない CPU の値。見た目の計画 plan_settings_look.md の S3 の続き）。
namespace FlashlightPresets {
    /// @brief 今の値（手の確かめで、ユーザーが案 V を選んだ。2026-12-10「V に決める」）。
    ///        S3 の 12・30 m から、X・Y（広く強く）、Z・W（明るく縁をはっきり）を経て、「もう少し暗く、縁はもう少しあいまいに、光の直径をもう少し狭く /
    ///        近いものの方が照らせて、遠くに行くほど暗く」に合わせた値。縁の帯は、外と内の半角の差（FW12 は cos の間で直線に落とす）。
    inline constexpr FlashlightValues kCurrent{ 45.0f, 25.0f, 0.85f, 0.45f };
} // namespace FlashlightPresets
