#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace Engine {
    /// @brief 1 チャンネルの SDF（符号付きの距離の場）の画素（BuildSignedDistanceField の結果）。
    struct SignedDistanceFieldImage {
        std::uint32_t m_width = 0;
        std::uint32_t m_height = 0;
        std::vector<std::uint8_t> m_pixels; ///< 1 画素 1 バイト。上の行から、行の間に隙間なし。縁が 128 付近（0.5）、字の中が大きく、外が小さい
    };

    /// @brief 1 ビットの画素（形の中か外か）から、supersample 分の 1 の大きさの SDF を作る（字のアトラスが使う）。
    /// @param mask        形の画素（1 画素 1 バイト。0 が外、0 でなければ中。上の行から、隙間なし。width × height バイト）
    /// @param width       mask の幅（supersample の倍数）
    /// @param height      mask の高さ（supersample の倍数）
    /// @param supersample mask の 1 辺が、SDF の 1 画素の何画素分か（1〜16）
    /// @param spread      SDF の画素で数えた、縁から内と外へ測る距離（0 より大きい）。縁から spread 離れた所が 0 と 1（255）になる
    /// @return SDF（width / supersample × height / supersample）。各画素の値は 0.5 + 距離 ÷ (2 × spread) を 0〜1 に収めて 0〜255 にした物で、
    ///         距離は、SDF の画素の真ん中に近い mask の画素から、いちばん近い反対側の画素まで（中は正、外は負。画素の真ん中どうしの距離から半画素引く）。
    ///         引数が上の決まりに合わないときはアサートして、空の画像を返す
    /// @note  状態を持たない。mask が全部中か全部外なら、全部 1 か 0 になる。
    [[nodiscard]] SignedDistanceFieldImage BuildSignedDistanceField(std::span<const std::uint8_t> mask, std::uint32_t width, std::uint32_t height,
        std::uint32_t supersample, float spread);
} // namespace Engine
