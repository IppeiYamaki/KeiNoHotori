#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief 川の線の 1 点（上流から下流の順に並べる。地形と同じローカルの空間）。
    struct RiverPathPoint final {
        Vector3 m_position;         ///< 中心線の点（x と z）と、その点の水位（y。水面の高さ。メートル）
        float m_width = 4.0f;       ///< 水面の幅（メートル。0 より大きい）
        float m_depth = 0.5f;       ///< 中心の深さ（水位から川床まで。メートル。0 以上）
        float m_bankWidth = 4.0f;   ///< 岸の幅（水際から、元の地形に戻るまでの水平の距離。メートル。0 以上。0 なら岸を直さない）
        bool m_isWaterfall = false; ///< この点のすぐ下流が滝か（true なら、この点から次の点までの区間は、水位・幅・深さ・岸の幅が次の点の値になる）
    };

    /// @brief 川の線の上の一番近い点（RiverPath::TryFindNearest が返す）。
    struct RiverPathNearest final {
        RiverPathPoint m_point;       ///< 一番近い点の値（位置の y は水位。m_isWaterfall は、その点のある区間が滝か）
        Vector3 m_flowDirection;      ///< 流れの向き（下流へ。水平で長さ 1。y は 0）
        float m_distance = 0.0f;      ///< 中心線までの水平の距離（メートル。0 以上）
        float m_distanceAlong = 0.0f; ///< 線の始まりから一番近い点までの、線に沿った水平の距離（メートル）
        std::size_t m_segment = 0;    ///< 一番近い点のある区間（点 m_segment から点 m_segment + 1）
    };

    /// @brief 川の線（中心線の折れ線と、点ごとの水位・水面の幅・深さ・岸の幅。9 の段の 9e2n。D3D12 に触れない CPU の値）。
    /// @note  地形を彫る所（TryCarveTerrainRivers）と、水面を作る所と、ゲームの問い合わせ（浅瀬か深みか、浮きの流れる向き）が、同じ線を使う。
    ///        点は上流から下流の順。区間 k は、点 k から点 k + 1。区間の中は、位置・水位・幅・深さ・岸の幅を 2 点の間で線形に補う。
    ///        滝の印（RiverPathPoint::m_isWaterfall）のある点から次の点までの区間は、水位・幅・深さ・岸の幅が次の点の値で一定
    ///        （印の点で水位が落ち、その先は滝つぼ。位置だけ 2 点の間を補う）。
    ///        なめらかな曲線にするときは、SubdivideRiverPathPoints で細かい折れ線にしてから渡す。
    class RiverPath final {
    public:
        /// @brief 点の数の最小（区間が 1 つ）。
        static constexpr std::size_t kMinPointCount = 2;
        /// @brief 点の数の最大。
        static constexpr std::size_t kMaxPointCount = 65536;
        /// @brief 水面の幅・深さ・岸の幅の最大（メートル）。
        static constexpr float kMaxExtent = 1000.0f;
        /// @brief 隣り合う点の水平の距離の最小（メートル。これより近い 2 点は、区間の向きが決まらないので受けない）。
        static constexpr float kMinSegmentLength = 0.01f;

        /// @brief 川の線を作る。
        /// @param points 点（上流から下流の順。kMinPointCount〜kMaxPointCount 個）
        /// @return 誤り（点の数が範囲の外、有限でない位置、幅が 0 以下か kMaxExtent を超える、深さか岸の幅が負か kMaxExtent を超える、
        ///         隣り合う点の水平の距離が kMinSegmentLength より近い、最後の点に滝の印）なら、最初の 1 つの Error を出して std::nullopt
        /// @note  下流の点の水位が上流の点より高い区間があれば、Warn を 1 行出す（作りはする。彫る計算はそのまま動くが、水は下流へ流れない）。
        [[nodiscard]] static std::optional<RiverPath> TryCreate(std::vector<RiverPathPoint> points);

        [[nodiscard]] std::span<const RiverPathPoint> GetPoints() const { return m_points; }
        /// @brief 区間の数（点の数 − 1）。
        [[nodiscard]] std::size_t GetSegmentCount() const { return m_points.size() - 1; }
        /// @brief 線の水平の長さ（メートル）。
        [[nodiscard]] float GetLength() const { return m_distancesAlong.back(); }

        /// @brief 区間 segment の中の位置 t の値（決まりはクラスの説明）。
        /// @param segment 区間の番号（範囲の外ならアサートで止め、Release では最後の区間に収める）
        /// @param t       区間の中の位置（0 = 上流の点、1 = 下流の点。0〜1 に収める。NaN は 0）
        /// @return 位置（y は水位）・幅・深さ・岸の幅。m_isWaterfall は、この区間が滝か
        [[nodiscard]] RiverPathPoint Evaluate(std::size_t segment, float t) const;

        /// @brief (x, z) に一番近い、線の上の点（水平の距離で比べる。同じ距離なら上流の側の区間）。
        /// @return x か z が有限でなければ std::nullopt
        /// @note  全部の区間を順に見る（時間は区間の数に比例。足元や浮きの位置を毎フレーム数回引く使い方を見込む）。
        ///        格子の全部の点の値が要るときは、TryComputeTerrainRiverField を使う。
        [[nodiscard]] std::optional<RiverPathNearest> TryFindNearest(float x, float z) const;

    private:
        RiverPath() = default;

        std::vector<RiverPathPoint> m_points;
        std::vector<float> m_distancesAlong; ///< 点ごとの、線の始まりからの水平の距離（点 0 は 0）
    };

    /// @brief 制御点を通るなめらかな曲線を、約 spacing ごとの点の折れ線にする（RiverPath::TryCreate に渡す点を作る）。
    /// @param controlPoints 制御点（上流から下流の順。2 点以上）
    /// @param spacing       出す点の間隔の目安（メートル。0 より大きい。制御点の間ごとに、2 点の距離 ÷ spacing を切り上げた数に等分する）
    /// @return 折れ線の点（制御点は必ず入る）。制御点が 2 点より少ない、spacing が 0 以下か有限でない、出す点が RiverPath::kMaxPointCount を
    ///         超えるときは、Error を出して空
    /// @note  位置（x と z）は、制御点を通る Catmull-Rom の曲線（求心の形。制御点の間隔が不ぞろいでも、輪や行き過ぎが出にくい）。
    ///        水位・幅・深さ・岸の幅は、制御点の間を線形に補う（曲線の行き過ぎで、水位が上がらないように）。
    ///        滝の印のある制御点から次の制御点までは分けない（2 点のまま。印も残す）。値の確かめは RiverPath::TryCreate がする。
    [[nodiscard]] std::vector<RiverPathPoint> SubdivideRiverPathPoints(std::span<const RiverPathPoint> controlPoints, float spacing);
} // namespace Engine
