#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>
#include <vector>

#include "Game/River/ValleyData.h"

/// @brief 渡る所の種類（R5。2026-12-10 のユーザーの頼み「川に何か所か岩や倒木を使って渡れるところを用意して川の反対側に渡れるようにしたい」）。
enum class RiverCrossingKind {
    kStones, ///< 飛び石（平たい頭の岩を、川を横切る線に並べる）
    kLog,    ///< 倒木の橋（両岸に端を掛けた倒木 1 本）
};

/// @brief 渡る所 1 つ（両岸の歩ける点を結ぶ線。試作の座標（x が東、z が南。m）で書く）。
struct RiverCrossing final {
    RiverCrossingKind m_kind = RiverCrossingKind::kStones;
    float m_fromX = 0.0f; ///< 東の岸の点（拠点の側）
    float m_fromZ = 0.0f;
    float m_toX = 0.0f;   ///< 西の岸の点
    float m_toZ = 0.0f;
};

/// @brief 飛び石 1 つ（Engine の座標）。
struct RiverCrossingStone final {
    float m_x = 0.0f;
    float m_z = 0.0f;
    float m_top = 0.0f;    ///< 乗った時の足の高さ（m）
    float m_bed = 0.0f;    ///< 足元の一番低い地面（m。岩の底をここより下にする）
    float m_radius = 0.0f; ///< 歩きの当たりの円の半径（m）
};

/// @brief 渡る所の置き方（D3D12 にも Scene にも触れない CPU の値。R5）。
/// @note  置き場所は、焼いた谷の水深と歩ける所から選んだ（キャンプの西の淵、北の淵、南の 2 か所）。値はどれも仮。
namespace RiverCrossings {
    /// @brief 渡る所の表（飛び石 2 つと倒木の橋 2 本。段の落ち口から 3 m 以上離す）。
    inline constexpr std::array<RiverCrossing, 4> kTable{ {
        { RiverCrossingKind::kStones, 92.5f, 148.0f, 82.0f, 148.0f }, // キャンプの西の淵（水深 0.8〜2 m。前の z 150 は間に中州があり、石から中州へ上がれなかった。2026-12-11 のユーザーの答え「中州の無い所へ移す」）
        { RiverCrossingKind::kLog, 114.0f, 94.0f, 104.0f, 94.0f },     // 北の段（z 88）の下の淵（水深 1.3 m）
        { RiverCrossingKind::kStones, 82.0f, 215.0f, 74.0f, 215.0f },  // 南の平瀬（水深 0.3〜0.7 m）
        { RiverCrossingKind::kLog, 62.5f, 290.0f, 53.5f, 290.0f },     // 南の滝（z 280）の下の淵（水深 1.4 m）
    } };

    /// @brief 飛び石の真ん中どうしの一番長い間（m）。歩きの円（半径 + 体の半径）が重なり、歩いて渡れる長さにする。
    inline constexpr float kStoneMaxSpacing = 1.2f;
    /// @brief 飛び石を置き始める水深（m。これより浅い所は歩いて入れるので置かない）。
    inline constexpr float kStoneMinDepth = 0.05f;
    /// @brief 水の無い所でも石を置く、両岸を結ぶ線からの地面の下がり（m。水際の急な乾いた所で、岸から最初の石へ届かず止まった。2026-12-11 の z 148）。
    inline constexpr float kStoneGapDrop = 0.3f;
    /// @brief 飛び石の頭の、水面からの最小の高さ（m。跳ばずに岸から乗れるよう、岸の高さに近づける）。
    inline constexpr float kStoneAboveWater = 0.12f;
    /// @brief 歩きの当たりの円の半径（m。並べた石の円が重なる大きさ）。
    inline constexpr float kStoneWalkRadius = 0.5f;

    /// @brief 試作の座標の点を、Engine の座標にする。
    [[nodiscard]] constexpr std::array<float, 2> ToEngine(float prototypeX, float prototypeZ) { return { prototypeX, ToEngineValleyZ(prototypeZ) }; }

    /// @brief 飛び石を並べる。
    /// @param crossing 渡る所（m_kind は見ない）
    /// @param ground   地面の高さ（m）を返す (x, z) -> float（Engine の座標）
    /// @param water    水面の高さ（m。水が無ければ ValleyData::kNoWater）を返す (x, z) -> float
    /// @return 東の岸から西の岸への順の石（水が kStoneMinDepth より深い所か、地面が両岸を結ぶ線より kStoneGapDrop 以上低い所の、始めから終わりまで。
    ///         kStoneMaxSpacing 以下の等しい間。間の、そのどちらでもない所（線に近い高さの中州など）には置かない）。そういう所が無ければ空
    /// @note  頭の高さは、両岸の地面の高さを線の上で直線に結び、水面 + kStoneAboveWater より下にしない（岸の高さの差を少しずつ上る）。
    template <class Ground, class Water>
    [[nodiscard]] std::vector<RiverCrossingStone> LayoutStones(const RiverCrossing& crossing, Ground ground, Water water) {
        const auto [fromX, fromZ] = ToEngine(crossing.m_fromX, crossing.m_fromZ);
        const auto [toX, toZ] = ToEngine(crossing.m_toX, crossing.m_toZ);
        const float length = std::hypot(toX - fromX, toZ - fromZ);
        std::vector<RiverCrossingStone> stones;
        if (length <= 0.0f) {
            return stones;
        }
        const float dirX = (toX - fromX) / length;
        const float dirZ = (toZ - fromZ) / length;
        const auto depthAt = [&](float along) {
            const float x = fromX + dirX * along;
            const float z = fromZ + dirZ * along;
            const float level = water(x, z);
            return level == ValleyData::kNoWater ? 0.0f : level - ground(x, z);
        };
        const float fromGround = ground(fromX, fromZ);
        const float toGround = ground(toX, toZ);
        const auto needsStone = [&](float along) {
            if (depthAt(along) > kStoneMinDepth) {
                return true;
            }
            const float lineTop = fromGround + (toGround - fromGround) * along / length;
            return ground(fromX + dirX * along, fromZ + dirZ * along) < lineTop - kStoneGapDrop;
        };
        constexpr float kProbeStep = 0.1f;
        float first = -1.0f;
        float last = -1.0f;
        for (float along = 0.0f; along <= length; along += kProbeStep) {
            if (needsStone(along)) {
                first = first < 0.0f ? along : first;
                last = along;
            }
        }
        if (first < 0.0f) {
            return stones;
        }
        const float span = last - first;
        const auto count = static_cast<std::size_t>(std::max(1.0f, std::ceil(span / kStoneMaxSpacing)));
        const float spacing = span / static_cast<float>(count);
        for (std::size_t i = 0; i < count; ++i) {
            const float along = count == 1 ? 0.5f * (first + last) : first + spacing * (static_cast<float>(i) + 0.5f);
            if (!needsStone(along)) {
                continue; // 線に近い高さの中州や浅い所は歩けるので置かない
            }
            RiverCrossingStone stone;
            stone.m_x = fromX + dirX * along;
            stone.m_z = fromZ + dirZ * along;
            const float level = water(stone.m_x, stone.m_z);
            const float lineTop = fromGround + (toGround - fromGround) * along / length;
            stone.m_top = std::max(lineTop, level + kStoneAboveWater);
            stone.m_bed = ground(stone.m_x, stone.m_z);
            for (int k = 0; k < 8; ++k) {
                const float angle = static_cast<float>(k) * 0.785398f;
                stone.m_bed = std::min(stone.m_bed, ground(stone.m_x + std::cos(angle) * kStoneWalkRadius, stone.m_z + std::sin(angle) * kStoneWalkRadius));
            }
            stone.m_radius = kStoneWalkRadius;
            stones.push_back(stone);
        }
        return stones;
    }
} // namespace RiverCrossings
