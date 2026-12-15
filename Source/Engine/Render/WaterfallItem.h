#pragma once

#include <cstdint>

#include "Engine/Graphics/Water/WaterfallShape.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief 滝の見た目（Waterfall の欄。色は見た目の色で、WaterPass が線形に直す。9 の段の 9e2w の c⑤）。
    struct WaterfallLook final {
        Vector3 m_color = Vector3(0.93f, 0.96f, 0.97f); ///< 白い水の色（光に掛ける）
        float m_streakScale = 1.0f;                     ///< 筋の模様の大きさの倍率（1 で、横 0.35 m・縦 2.5 m ほど）
        float m_foamStrength = 1.0f;                    ///< 滝つぼの泡の強さ（0 で泡なし）
        float m_sprayStrength = 1.0f;                   ///< しぶきの粒の数の倍率（0 で生まない）
        float m_mistStrength = 1.0f;                    ///< 霧の粒の数の倍率（0 で生まない）
        float m_density = 1.0f;                         ///< 幕の覆いの濃さ（0〜1。1 で今の見た目。下げると穴が増えて薄くなり、後ろが透けて筋が残る）
    };

    /// @brief 滝の要求（Waterfall が積み、WaterPass が幕を描いて滝つぼの泡を水面に足し、WaterfallParticlePass がしぶきと霧を生む。9e2w の c⑤）。1 フレームだけ生きる値型。
    struct WaterfallItem final {
        WaterfallShape m_shape; ///< 形（TryComputeWaterfallShape で作った物。量が 0 の滝は積まない）
        WaterfallLook m_look;
        float m_time = 0.0f; ///< 筋の模様を流す時間（秒）
    };
} // namespace Engine
