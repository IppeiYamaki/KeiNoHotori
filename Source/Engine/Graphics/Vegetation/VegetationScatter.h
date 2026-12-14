#pragma once

#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

#include "Engine/Graphics/Vegetation/VegetationInstances.h"

namespace Engine {
    class TerrainHeightField;
    struct TerrainRiverField;

    /// @brief 草木を散らす決まり（1 つの型のぶん。TryScatterVegetation に渡す）。
    /// @note  範囲（傾き、高さ、水際からの距離）は、どれも「最小以上、最大以下」の所に置く。範囲の両端が有限なら、端の近くは m_edgeFalloff で密度を落とす
    ///        （境が線に見えないように）。傾きの 0 度と 90 度の端、片方が無限の範囲の端は、落とさない。
    struct VegetationScatterRule final {
        /// @brief m_density の最大（1 m² あたり 16 本 = 0.25 m ごと。それより細かい草は、GPU が置く草の葉の仕事）。
        static constexpr float kMaxDensity = 16.0f;
        /// @brief m_variantCount の最大（インスタンスの変種の番号は 8 ビット）。
        static constexpr std::uint32_t kMaxVariantCount = 256;

        float m_density = 0.05f;                                             ///< 条件に合う所に置く密度（1 m² あたりの本数。0 より大きく kMaxDensity 以下）
        float m_minSlopeDegrees = 0.0f;                                      ///< 置く地面の傾きの最小（度。0 = 水平）
        float m_maxSlopeDegrees = 35.0f;                                     ///< 置く地面の傾きの最大（度。90 = 垂直）
        float m_minHeight = -std::numeric_limits<float>::infinity();       ///< 置く地面の高さの最小（地形のローカルの y。メートル）
        float m_maxHeight = std::numeric_limits<float>::infinity();        ///< 置く地面の高さの最大
        float m_minShoreDistance = 0.5f;                                     ///< 置く、水際からの距離の最小（メートル。水の中は負。川の値を渡したときだけ見る）
        float m_maxShoreDistance = std::numeric_limits<float>::infinity(); ///< 置く、水際からの距離の最大
        float m_edgeFalloff = 0.2f;        ///< 範囲の端で密度を落とす幅（範囲の幅に対する割合 0〜1。端から「幅 × この値 ÷ 2」だけ内側までを、0 から 1 に上げる）
        float m_clusterScale = 0.0f;       ///< 群れの大きさ（メートル。0 なら、むらなし。置くなら 0.01 以上）
        float m_clusterStrength = 0.0f;    ///< 群れの強さ（0〜1。0 = 一様。1 = 群れの外には置かない。群れの中と外は、およそ半分ずつ）
        float m_minScale = 0.8f;           ///< 大きさの倍率の最小（0 より大きい）
        float m_maxScale = 1.2f;           ///< 大きさの倍率の最大
        float m_minAge = 1.0f;             ///< 年齢の最小（0〜1。手続きの木だけが使う）
        float m_maxAge = 1.0f;             ///< 年齢の最大
        float m_sinkDepth = 0.0f;          ///< 地面に埋める深さ（メートル。0 以上。大きさの倍率を掛けた分だけ、位置の y を下げる。石など）
        float m_footprintRadius = 0.0f;    ///< 足元の半径（メートル。0 以上。大きさの倍率を掛ける。0 なら見ない。石の接地。9e2n の続きの岩 R1）: 足元の周りの 6 点の地面が、
                                           ///< 置く傾き（m_groundAlignment で混ぜた面）より低い所があれば、その差のいちばん大きい分だけ下げる（傾いた所や尾根で片側が浮かない）
        float m_groundAlignment = 0.0f;    ///< 地面に沿わせる度合い（0〜1。0 = まっすぐ立てる（木）。1 = 上向きの軸を地面の法線に合わせる（石、落ち葉））
        std::uint32_t m_variantCount = 1;  ///< 変種の数（1〜kMaxVariantCount。変種の番号を、0 から この値 − 1 までから選ぶ）
        std::uint32_t m_seed = 1;          ///< 乱数の種（型ごとに変える。同じ種の 2 つの型は、同じ所に置かれる）
        float m_minX = -std::numeric_limits<float>::infinity(); ///< 置く範囲の x の最小（地形のローカル。メートル。既定は地形の全部）
        float m_maxX = std::numeric_limits<float>::infinity();  ///< 置く範囲の x の最大（この値は含まない。範囲を分けて呼んでも、境の点が 2 回入らない）
        float m_minZ = -std::numeric_limits<float>::infinity(); ///< 置く範囲の z の最小
        float m_maxZ = std::numeric_limits<float>::infinity();  ///< 置く範囲の z の最大（この値は含まない）
    };

    /// @brief 決まりに合う所へ、草木（木、低木、石など）のインスタンスを散らす（9 の段の 9e2n。D3D12 に触れない CPU の値。VegetationComponent::SetInstances に渡す）。
    /// @param field      地形の高さ（位置の y と、傾きを取る）
    /// @param riverField 川の値（TryComputeTerrainRiverField。水際からの距離を見る。nullptr なら、距離の範囲は見ない）
    /// @param rule       決まり
    /// @return 置いたインスタンス（位置は地形のローカルの空間。草木の GameObject を地形と同じ位置に置けば、そのまま使える）。誤り（決まりの値が範囲の外、
    ///         川の値の点の数が地形と合わない、川の値の測った範囲が決まりの距離に足りない、候補か置いた数が多すぎる）なら、Error を出して std::nullopt
    /// @note  置き方: 1 辺が「1 ÷ √密度」メートルの升ごとに、候補の点を 1 つ（升の中の乱数の位置。升の縁から 1 割あける）取り、条件の重み（傾き、高さ、
    ///        水際からの距離、群れ）を確率にして置く。乱数は、升の番号と種から作る（自作の ProceduralRandom）。同じ入力なら同じ結果になり、置く範囲を
    ///        分けて呼んでも、全部を 1 回で呼んだときと同じ点になる。
    ///        向き（Y 軸の周り）、大きさ、年齢、変種、色のゆらぎ、風の位相も、同じ乱数から決める。傾き（上向きの軸）は、まっすぐ上と地面の法線を
    ///        m_groundAlignment で混ぜた向き。
    ///        型どうしの重なりは見ない（型ごとに種を変えて呼ぶ。木の根元に別の型が重なることがある）。
    ///        川の値を渡すときは、測った範囲（TerrainRiverField::m_maxDistance）を、決まりの距離の範囲より広く取る（足りなければ Error）。
    [[nodiscard]] std::optional<std::vector<VegetationInstance>> TryScatterVegetation(const TerrainHeightField& field, const TerrainRiverField* riverField,
        const VegetationScatterRule& rule);
} // namespace Engine
