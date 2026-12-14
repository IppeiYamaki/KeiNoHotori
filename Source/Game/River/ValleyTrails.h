#pragma once

#include <array>
#include <cstddef>
#include <vector>

#include "Game/Player/ValleyWalkRules.h"
#include "Game/River/ValleyData.h"

/// @brief 獣道（拠点から川と森の奥へ延びる、踏まれて土の出た細い道。森の段 h2b-7。D3D12 にも Scene にも触れない CPU の値）。
/// @note  歩ける点の上で、傾きと水際を避ける費用の一番安い道を、拠点から行き先へ探す（道は根元を共有して枝分かれする）。
///        地形の塗り分けは道を土にし、森の置き方は道に物を置かない。
struct ValleyTrails final {
    /// @brief 道の半分の幅（m）。
    static constexpr float kHalfWidth = 0.45f;
    /// @brief 行き先の数（川の近く 3 つ、森の奥 2 つ）。
    static constexpr std::size_t kTargetCount = 5;
    /// @brief 距離の上限（m。これより遠い点は、この値にする）。
    static constexpr float kMaxDistance = 10.0f;

    std::vector<std::vector<std::array<float, 2>>> m_paths; ///< 道ごとの真ん中の線（Engine の x, z。拠点から行き先へ）
    std::vector<float> m_distances;                         ///< 点ごとの、一番近い道の真ん中の線までの距離（m。kMaxDistance まで）

    /// @brief 道を探す。
    /// @param data 谷の格子の値
    /// @param camp 拠点の真ん中（Engine の座標）
    /// @return 格子の大きさが合わないか、拠点が歩ける所でなければ、道の無い値（距離はどこも kMaxDistance）
    [[nodiscard]] static ValleyTrails Compute(const ValleyData& data, const WalkPosition& camp);

    /// @brief 位置の道までの距離（一番近い点の値。範囲の外か、道が無ければ kMaxDistance）。
    [[nodiscard]] float DistanceAt(float x, float z) const;
};
