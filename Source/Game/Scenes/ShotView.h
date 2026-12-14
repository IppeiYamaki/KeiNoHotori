#pragma once

#include <optional>

#include "Game/Player/ValleyWalkRules.h"

/// @brief 撮る視点（位置と向き）。
struct ShotView final {
    WalkPosition m_position;
    float m_yaw = 0.0f;   ///< 左右の向き（ラジアン。0 が +Z、正が +X の側）
    float m_pitch = 0.0f; ///< 上下の向き（ラジアン。正が下）
};

/// @brief 景色の前と後を同じ所で撮るための視点（景色の段の s0-7。渓流への作り直しの g2-7 で、新しい谷の 4 か所にした。D3D12 にも Scene にも触れない CPU の値）。
/// @note  撮りの道具が環境変数 G01_SHOT_VIEW（1〜8）を渡したときだけ使う。ふだんの起動では使わない。
///        1 拠点（ふだんの始まりと同じ）、2 段の続く所（拠点の下流の段を、東の岸から見下ろす）、3 小さな滝（試作の z 138 の 3.5 m の滝を、下の淵の東の岸から見上げる）、
///        4 滝つぼ（南の浜から二股の滝を見上げる。試作の見せ場 morning_falls と同じ所）、
///        5 拠点に近い大木の根元の張り根を、西から見下ろす、6 拠点の北のキノコの群れを、南から見下ろす（5 はモデルの見直し 6 回目、6 は森の彩り）、
///        7 拠点のタープを、たき火と反対の側から見る（天気の段の問 7）、
///        8 タープの下から、テントと反対の側を斜め上に見上げる（天気の段の直し。タープの下と、見上げた雨の筋）。
///        位置は、試作の書き出し（渓流）の歩ける所から選んだ Engine の座標（final_gorge_stream.md の g2-7）。
namespace ShotViews {
    inline constexpr int kViewCount = 8;

    /// @brief 2〜4 の決まった視点（Engine の座標。x, z, 左右の向き, 上下の向き）。
    inline constexpr ShotView kStepsView{ { 83.0f, 154.0f }, -0.675f, 0.25f };
    inline constexpr ShotView kSmallFallsView{ { 96.0f, 202.0f }, -0.558f, -0.10f };
    inline constexpr ShotView kPlungeView{ { 88.0f, 284.0f }, 0.0f, -0.31f };
    /// @brief 5・6 の視点（森の床の物を近くで見る）。
    inline constexpr ShotView kRootView{ { 147.0f, 197.5f }, 1.571f, 0.35f };
    inline constexpr ShotView kMushroomView{ { 136.1f, 216.6f }, 0.0f, 0.75f };

    /// @brief 環境変数の値（"1"〜"8"）を番号にする（ほかは std::nullopt）。
    [[nodiscard]] std::optional<int> ParseIndex(const char* value);

    /// @brief 番号の視点を決める。
    /// @param index      1〜8
    /// @param start      ふだんの始まりの位置
    /// @param startYaw   ふだんの始まりの左右の向き
    /// @param startPitch ふだんの始まりの上下の向き
    /// @return 視点（番号が範囲の外なら std::nullopt）
    [[nodiscard]] std::optional<ShotView> Compute(int index, const WalkPosition& start, float startYaw, float startPitch);
} // namespace ShotViews
