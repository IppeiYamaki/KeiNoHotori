#pragma once

#include <cstdint>

namespace Engine {
    /// @brief 出口の曲線（トーンマップ）の方式（CameraComponent の欄と、RenderFrame の PostEffectSettings。合成が、露出を掛けた場面の色に掛ける。9e1）。
    ///        Scene の CameraComponent.h が include するので、ほかの型を含まない。番号は ToneMapping.hlsli の TONE_MAPPING_* と同じ（PostEffectPass.cpp の static_assert）。
    enum class ToneMappingMode : std::uint8_t {
        None,     ///< 切るだけ（1 を超える値は、8 ビットの出す先に書くときに 1 に切れる。Engine の既定）
        Shoulder, ///< 肩の曲線（肩の始まりまでは変えず、その上を 1 へ近づくように縮める）
        Filmic,   ///< 有理式の S 字（中間の灰色 0.18 を変えず、明るさ 8 で白。暗い所の足と明るい所の肩を持つ。写実の屋外向け）
    };
} // namespace Engine
