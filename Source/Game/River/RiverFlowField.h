#pragma once

#include <cstdint>
#include <vector>

#include "Game/River/RiverShallowWater.h"
#include "Game/River/ValleyData.h"

/// @brief 川のある点の値（RiverFlowField::Sample が返す）。
struct RiverFlowSample final {
    bool m_hasWater = false;  ///< 水があるか（false なら、ほかの値は 0）
    float m_flowX = 0.0f;     ///< 流れの x の速さ（m/s）
    float m_flowZ = 0.0f;     ///< 流れの z の速さ（m/s）
    float m_depth = 0.0f;     ///< 焼いた水深（m）
    float m_foam = 0.0f;      ///< 泡の多さ（0〜1）
    float m_surface = 0.0f;   ///< 水面の高さ（m）
};

/// @brief 焼いた流れを読む（浮きなどが使う。D3D12 にも Scene にも触れない CPU の値。本物の水面に替えても残す）。
class RiverFlowField final {
public:
    /// @param data 谷の格子の値（借用。この物より長く生きる）
    explicit RiverFlowField(const ValleyData& data) : m_data(&data) {}

    /// @brief 浅い水の計算の今の水を使う（nullptr なら焼いた流れだけ）。流れの速さと深さは計算の値、水面の高さと泡は焼いた値（見える水面）にする。
    ///        計算で水が浅い所（kLiveMinDepth より浅い）は、水が無いとする（浮きは岩の手前や岸で止まる。釣りを戻す段の問 1）。
    void SetLiveWater(const RiverShallowWater* water) { m_live = water; }

    /// @brief 計算の水で、水があるとみなす深さ（m）。
    static constexpr float kLiveMinDepth = 0.05f;

    /// @brief (x, z) の値（枡の 4 隅のうち、水のある隅だけを重みで混ぜる。谷の外は水なし）。
    /// @param x ワールドの x（m）
    /// @param z ワールドの z（m）
    /// @return 値
    [[nodiscard]] RiverFlowSample Sample(float x, float z) const;

private:
    const ValleyData* m_data = nullptr;
    const RiverShallowWater* m_live = nullptr;
};

/// @brief 仮の水面の頂点（水深を持つ）。
struct RiverWaterVertex final {
    float m_x = 0.0f;
    float m_y = 0.0f;
    float m_z = 0.0f;
    float m_depth = 0.0f; ///< 水深（m。0 以上）
};

/// @brief 仮の水面の形。
struct RiverWaterGeometry final {
    std::vector<RiverWaterVertex> m_vertices;
    std::vector<std::uint32_t> m_indices;
};

/// @brief 水のある枡だけの水面を作る（水の無い隅は、周りの水位の平均まで延ばして、岸の地面の下へ潜らせる）。
/// @param data 谷の格子の値
/// @return 形（三角形は上から見て時計回り）
[[nodiscard]] RiverWaterGeometry BuildRiverWaterGeometry(const ValleyData& data);
