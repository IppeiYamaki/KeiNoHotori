#pragma once

#include <optional>
#include <span>

#include "Engine/Graphics/Terrain/TerrainValueLayer.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class TerrainHeightField;
    struct TerrainRiverField;

    /// @brief 歩ける範囲の層を作る決まり（TryBuildTerrainWalkableLayer に渡す）。
    struct TerrainWalkableRule final {
        float m_maxSlopeDegrees = 35.0f; ///< 歩ける地面の傾きの最大（度。0〜90）
        float m_maxWaterDepth = 0.2f;    ///< 歩ける水の深さの最大（メートル。0 以上。川の値を渡したときだけ見る）
    };

    /// @brief 地形の傾き・水の深さ・範囲の線から、歩ける範囲の層を作る（9 の段の 9e2n。D3D12 に触れない CPU の値。TerrainComponent::SetWalkableLayer に渡す）。
    /// @param field      地形の高さ
    /// @param riverField 川の値（TryComputeTerrainRiverField。水の深さを見る。nullptr なら、水の深さは見ない）
    /// @param boundary   歩ける範囲を囲む閉じた線の角（地形のローカルの x と z。y は見ない。最後の点から最初の点へ閉じる。空なら、地形の全部が範囲の中）
    /// @param rule       決まり
    /// @return 点ごとの値の層（歩ける点は 255、歩けない点は 0。点の数と枡の大きさは field と同じ）。誤り（決まりの値が範囲の外、川の値の点の数が
    ///         地形と合わない、範囲の線の角が 1 つか 2 つ、有限でない角）なら、Error を出して std::nullopt
    /// @note  点は、次のどれかなら歩けない。
    ///        - 範囲の線の外（線が自分と交わる所は、偶数回くぐった所が外。線の上の点は、x と z の小さい側の辺だけ中）。
    ///        - 周りの枡（その点を角に持つ枡）に、傾きが m_maxSlopeDegrees より急な三角形がある（急な面の縁の点も歩けないので、境は、急な面の
    ///          半枡ほど手前になる）。
    ///        - 水の中の点（水際までの距離が負）で、水の深さ（川の値の水位 − 高さ）が m_maxWaterDepth より深い。
    ///        川で彫った地形に使うときは、彫った後の高さの field と、同じ川の線の川の値を渡す。
    [[nodiscard]] std::optional<TerrainValueLayer> TryBuildTerrainWalkableLayer(const TerrainHeightField& field, const TerrainRiverField* riverField,
        std::span<const Vector3> boundary, const TerrainWalkableRule& rule);
} // namespace Engine
