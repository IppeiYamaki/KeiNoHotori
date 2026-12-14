#pragma once

#include <cstdint>

namespace Engine {
    /// @brief イージングの曲線（0〜1 の時間の進みを、動きの進みに変える形）。Robert Penner の Easing Equations の 30 の曲線と線形。
    /// @note  In は始めがゆっくり、Out は終わりがゆっくり、InOut は始めと終わりがゆっくり。Back と Elastic の値は 0〜1 の外にはみ出す。
    ///        Back のはみ出しの量と Elastic の周期と振幅は、Penner の既定に固定している（Ease.cpp）。
    enum class Ease : std::uint8_t {
        Linear,       ///< 線形（そのまま）
        InQuad,       ///< 2 乗
        OutQuad,      ///< 2 乗
        InOutQuad,    ///< 2 乗
        InCubic,      ///< 3 乗
        OutCubic,     ///< 3 乗
        InOutCubic,   ///< 3 乗
        InQuart,      ///< 4 乗
        OutQuart,     ///< 4 乗
        InOutQuart,   ///< 4 乗
        InQuint,      ///< 5 乗
        OutQuint,     ///< 5 乗
        InOutQuint,   ///< 5 乗
        InSine,       ///< 正弦
        OutSine,      ///< 正弦
        InOutSine,    ///< 正弦
        InExpo,       ///< 2 の累乗
        OutExpo,      ///< 2 の累乗
        InOutExpo,    ///< 2 の累乗
        InCirc,       ///< 円
        OutCirc,      ///< 円
        InOutCirc,    ///< 円
        InElastic,    ///< 減っていく揺れ（0〜1 の外にはみ出す）
        OutElastic,   ///< 減っていく揺れ（0〜1 の外にはみ出す）
        InOutElastic, ///< 減っていく揺れ（0〜1 の外にはみ出す）
        InBack,       ///< 一度戻ってから進む（0〜1 の外に約 10% はみ出す）
        OutBack,      ///< 行き過ぎてから戻る（0〜1 の外に約 10% はみ出す）
        InOutBack,    ///< 戻ってから進み、行き過ぎてから戻る（0〜1 の外にはみ出す）
        InBounce,     ///< 弾む
        OutBounce,    ///< 弾んで止まる
        InOutBounce,  ///< 弾む
    };

    /// @brief 0〜1 の時間の進みを、曲線に通す。
    /// @param ease 曲線
    /// @param t    時間の進み（0 が始まり、1 が終わり）。範囲の外は [0, 1] に収める。NaN はアサートで止め、Release では 0 として扱う
    /// @return 動きの進み（t = 0 で 0、t = 1 で 1 とビットまで同じ）。Back と Elastic では、途中の値が 0〜1 の外にはみ出す
    /// @note  範囲の外の ease（static_cast で作った値）はアサートで止め、Release では Linear として扱う。
    [[nodiscard]] float EvaluateEase(Ease ease, float t);
} // namespace Engine
