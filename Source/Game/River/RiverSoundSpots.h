#pragma once

#include <cstdint>
#include <vector>

#include "Game/River/ValleyData.h"

/// @brief 川の音を鳴らす 1 か所（ワールドの位置と、その所の音量の倍率）。
struct RiverSoundSpot final {
    float m_x = 0.0f;
    float m_y = 0.0f;      ///< 水面の高さ（m）
    float m_z = 0.0f;
    float m_volume = 0.0f; ///< 0〜1（浅瀬の速い所が大きく、淵が小さい）
};

/// @brief 滝の音を鳴らす 1 か所（滝の下の水面のワールドの位置と、落ちる高さ）。
struct WaterfallSoundSpot final {
    float m_x = 0.0f;
    float m_y = 0.0f;
    float m_z = 0.0f;
    float m_height = 0.0f; ///< 落ちる高さ（m）
};

/// @brief 川の音の置き場所を決める（F2 の段 f の f3。D3D12 にも Scene にも触れない CPU の値）。
/// @note  水のある枡ごとに「やかましさ」（流れが速いほど大きく、深いほど小さい）を出し、やかましい所から順に、
///        ほかの置き場所から kSpotSpacing 以上離れた所を kMaxSpots まで選ぶ。流れの速い所ほど多く選ばれる。
namespace RiverSoundSpots {
    inline constexpr int kMaxSpots = 16;            ///< 置く数の上限
    inline constexpr float kSpotSpacing = 14.0f;    ///< 置き場所どうしの最小の間（m）
    inline constexpr float kQuietFlow = 0.3f;       ///< これより遅い流れは一番静か（m/s）
    inline constexpr float kLoudFlow = 2.0f;        ///< これより速い流れは一番やかましい（m/s）
    inline constexpr float kShallowDepth = 0.4f;    ///< これより浅いと深さで静かにしない（m）
    inline constexpr float kDeepDepth = 1.5f;       ///< これより深いと一番静かにする（m）
    inline constexpr float kQuietVolume = 0.25f;    ///< 一番静かな所の音量（淵）
    inline constexpr float kMinWaterDepth = 0.05f;  ///< 置く水の一番浅い深さ（m）

    /// @brief 流れの速さと水深から、やかましさ（0〜1）を出す。
    [[nodiscard]] float ComputeLoudness(float flowSpeed, float depth);

    /// @brief 置き場所を決める（やかましい順）。
    [[nodiscard]] std::vector<RiverSoundSpot> Compute(const ValleyData& data);

    /// @brief 滝とみなす水面の段差（m。隣の枡との差）と、大きい滝とみなす高さ（m）と、滝の置き場所どうしの最小の間（m）と、置く数の上限。
    inline constexpr float kWaterfallMinDrop = 2.0f;
    inline constexpr float kBigWaterfallHeight = 5.0f;
    inline constexpr float kWaterfallSpacing = 15.0f;
    inline constexpr int kMaxWaterfalls = 6;
    /// @brief 段差を見る遠さ（枡）。
    inline constexpr std::int64_t kWaterfallReach = 3;

    /// @brief 滝の置き場所を決める（水面が kWaterfallReach 枡までの所より kWaterfallMinDrop 以上高い枡を、段差の大きい順に。置くのは段差の下の水面。計画 plan_sounds.md の 15）。
    [[nodiscard]] std::vector<WaterfallSoundSpot> ComputeWaterfalls(const ValleyData& data);
} // namespace RiverSoundSpots
