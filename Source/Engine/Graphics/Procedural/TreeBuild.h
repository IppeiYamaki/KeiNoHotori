#pragma once

// 木の生成器の中だけで使う形（TreeGenerator.cpp、TreeSkeletonBuilder.cpp、TreeMeshBuilder.cpp が include する。ほかから include しない）。
// 試作 tree_proto.html の生成器（<script id="tree-core">）の値と関数を、同じ名前の考え方で C++ に移した物。小数は double。

#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <vector>

#include "Engine/Graphics/Procedural/TreeGenerator.h"
#include "Engine/Graphics/Procedural/TreeType.h"

namespace Engine {
    /// @brief 生成器の中の 3 つの小数（double）。
    struct TreeVec final {
        double x = 0.0;
        double y = 0.0;
        double z = 0.0;

        [[nodiscard]] TreeVec operator+(const TreeVec& rhs) const { return { x + rhs.x, y + rhs.y, z + rhs.z }; }
        [[nodiscard]] TreeVec operator-(const TreeVec& rhs) const { return { x - rhs.x, y - rhs.y, z - rhs.z }; }
        [[nodiscard]] TreeVec operator*(double scale) const { return { x * scale, y * scale, z * scale }; }
        [[nodiscard]] double Dot(const TreeVec& rhs) const { return x * rhs.x + y * rhs.y + z * rhs.z; }
        [[nodiscard]] TreeVec Cross(const TreeVec& rhs) const { return { y * rhs.z - z * rhs.y, z * rhs.x - x * rhs.z, x * rhs.y - y * rhs.x }; }
        [[nodiscard]] Vector3 ToFloat() const { return Vector3(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)); }
    };

    inline constexpr double kTreeTau = 6.283185307179586;
    inline constexpr double kTreeDegree = 3.141592653589793 / 180.0;
    /// @brief 「枯れない」の年齢（double）。
    inline constexpr double kTreeNever = kTreeNeverDies;
    /// @brief これより遅く枯れる物は、枯れない物にする（年齢 1 で形がそろうように）。
    inline constexpr double kTreeLatestDeath = 0.92;
    /// @brief 節の数の上限（つまみを極端にしたときの止め）。
    inline constexpr int kTreeMaxNodes = 24000;
    /// @brief 空間の植民の回す回数の上限。
    inline constexpr int kTreeMaxIterations = 1000;

    /// @brief 乱数の列の番号（作る段ごとに別の列。試作の S_*）。
    enum class TreeStream : std::uint32_t {
        Trunk = 1,
        Crown = 2,
        Lumps = 3,
        Whorl = 4,
        Juvenile = 5,
        Break = 6,
        Leaf = 7,
        Flower = 8,
        Wind = 9,
        Stems = 10,
        Forest = 11,
        Twig = 12,
        Root = 13, ///< 根（N5。ほかの列は変わらないので、根の無い木の形は前と同じ）
    };

    [[nodiscard]] inline double TreeClamp(double value, double lo, double hi) { return value < lo ? lo : (value > hi ? hi : value); }
    [[nodiscard]] inline double TreeClamp01(double value) { return value < 0.0 ? 0.0 : (value > 1.0 ? 1.0 : value); }
    [[nodiscard]] inline double TreeFract(double value) { return value - std::floor(value); }
    /// @brief 長さ 1 にする（長さが 1e-12 以下なら (0, 1, 0)。試作の norm3）。
    [[nodiscard]] inline TreeVec TreeNormalize(double x, double y, double z) {
        const double length = std::sqrt(x * x + y * y + z * z);
        return length > 1e-12 ? TreeVec{ x / length, y / length, z / length } : TreeVec{ 0.0, 1.0, 0.0 };
    }
    [[nodiscard]] inline TreeVec TreeNormalize(const TreeVec& v) { return TreeNormalize(v.x, v.y, v.z); }
    /// @brief axis（長さ 1）の周りに v を angle だけ回す（ロドリゲスの式）。
    [[nodiscard]] TreeVec TreeRotateAround(const TreeVec& v, const TreeVec& axis, double angle);

    /// @brief 冠の高さの割合 t（0 = 下端、1 = 上端）での、横の半径の割合（0〜1。試作の profile）。
    [[nodiscard]] double TreeCrownProfile(TreeCrownShape shape, double t);

    /// @brief 型と種から決まる、木の形の土台（試作の makeContext。幹の芯の曲がりと冠の凸凹）。
    class TreeContext final {
    public:
        TreeContext(const TreeType& type, std::uint32_t seed);

        /// @brief 幹の芯の、高さ y での横のずれ（x と z。傾き + ゆるい 2 つの波）。
        [[nodiscard]] std::array<double, 2> Axis(double y) const;
        /// @brief 冠の凸凹（向き az と高さの割合 t のなめらかな関数。−1〜1 くらい）。
        [[nodiscard]] double Lumps(double az, double t) const;
        /// @brief 冠の縁までの横の距離（m。冠の高さの外は 0）。
        [[nodiscard]] double EnvelopeRadius(double y, double az) const;
        /// @brief 陰（ごく簡単な遮蔽。冠の芯ほど暗い。冠の下は少し暗い。1 = 陰なし）。
        [[nodiscard]] double ShadeAt(double x, double y, double z) const;

        const TreeType& m_type;
        std::uint32_t m_seed = 0;
        double m_height = 0.0;     ///< H
        double m_crownBase = 0.0;  ///< cb
        double m_crownRadius = 0.0; ///< R
        TreeCrownShape m_shape = TreeCrownShape::Ellipsoid;
        double m_lumpAmount = 0.0;

    private:
        struct LumpWave {
            double m_m = 0.0;
            double m_n = 0.0;
            double m_p = 0.0;
            double m_q = 0.0;
            double m_a = 0.0;
        };
        std::array<LumpWave, 4> m_lumpWaves{};
        double m_lumpSum = 0.0;
        double m_axisDirectionX = 0.0; ///< 傾きの向き（ex）
        double m_axisDirectionZ = 0.0; ///< 傾きの向き（ez）
        double m_tanLean = 0.0;
        double m_bend = 0.0;
        double m_bendWaves = 0.0;
        double m_phase1 = 0.0;
        double m_phase2 = 0.0;
    };

    /// @brief 骨組み（節の木）。値ごとの並び（試作の Skeleton）。
    struct TreeSkeleton final {
        std::vector<double> m_x, m_y, m_z;
        std::vector<double> m_dx, m_dy, m_dz; ///< 親から来た向き（長さ 1）
        std::vector<std::int32_t> m_parent;
        std::vector<std::uint8_t> m_flag;
        std::vector<double> m_juvenileHeight; ///< 若木の下枝の付け根の高さ（若木の下枝でなければ −1）
        std::vector<std::int32_t> m_childCount;

        [[nodiscard]] std::int32_t GetCount() const { return static_cast<std::int32_t>(m_x.size()); }
        [[nodiscard]] TreeVec GetPosition(std::int32_t i) const { return { m_x[i], m_y[i], m_z[i] }; }
        [[nodiscard]] TreeVec GetDirection(std::int32_t i) const { return { m_dx[i], m_dy[i], m_dz[i] }; }
        [[nodiscard]] bool IsJuvenile(std::int32_t i) const { return (m_flag[i] & static_cast<std::uint8_t>(TreeNodeFlag::Juvenile)) != 0; }
        [[nodiscard]] bool HasFlag(std::int32_t i, TreeNodeFlag flag) const { return (m_flag[i] & static_cast<std::uint8_t>(flag)) != 0; }
        void AddFlag(std::int32_t i, TreeNodeFlag flag) { m_flag[i] = static_cast<std::uint8_t>(m_flag[i] | static_cast<std::uint8_t>(flag)); }
        /// @brief 節を足す（向きは親から来た向き。根なら (0, 1, 0)）。
        std::int32_t Add(double x, double y, double z, std::int32_t parent, std::uint8_t flag);
        /// @brief 節を足す（向きを渡す）。
        std::int32_t Add(double x, double y, double z, std::int32_t parent, std::uint8_t flag, const TreeVec& direction, double juvenileHeight = -1.0);
    };

    /// @brief 若木でない親の和（管の決まり、いちばん長い道）には、若木の下枝を入れない（試作の countsForParent）。
    [[nodiscard]] inline bool TreeCountsForParent(const TreeSkeleton& skeleton, std::int32_t parent, std::int32_t child) {
        return !skeleton.IsJuvenile(child) || skeleton.IsJuvenile(parent);
    }

    /// @brief 鎖（枝。分かれ目ごとに、いちばん長い道を続きにした節の並び）。
    struct TreeChain final {
        std::int32_t m_id = 0;
        std::int32_t m_start = 0;          ///< 付け根の節（親の鎖の上）
        std::vector<std::int32_t> m_nodes; ///< 鎖の節（付け根の次から先まで）
        std::int32_t m_order = 0;          ///< 次数（幹 0）
        double m_length = 0.0;
        bool m_isJuvenile = false;
        std::int32_t m_parent = -1;        ///< 親の鎖（幹は −1）
        double m_ts = 0.0;                 ///< 付け根の節が生まれた年齢
        double m_tc = 1.0;                 ///< 伸び終わる年齢
        double m_phase = 0.0;              ///< 枝の揺れの位相
    };

    /// @brief 鎖の表と、節ごとの長さの値（試作の buildChains の戻り値）。
    struct TreeStructure final {
        std::vector<double> m_segment;         ///< 親の節からの長さ
        std::vector<double> m_lengthToTip;     ///< いちばん長い道の、先までの長さ
        std::vector<std::int32_t> m_continue;  ///< 鎖の中の次の節（先なら −1）
        std::vector<TreeChain> m_chains;
        std::vector<std::int32_t> m_chainOf;   ///< 節が入る鎖
        std::vector<double> m_along;           ///< 鎖の付け根からの長さ
    };

    /// @brief 節ごとの生まれる年齢（試作の buildTimeline の戻り値）。
    struct TreeTimeline final {
        std::vector<double> m_time;  ///< T
        std::vector<double> m_start; ///< t0
        std::vector<double> m_end;   ///< t1
        std::vector<double> m_death;
    };

    /// @brief 節ごとの風の欄（枝の重みと位相）。
    struct TreeWind final {
        std::vector<double> m_branchWeight;
        std::vector<double> m_phase;
    };

    /// @brief 葉か花の板 1 枚（試作の placeCards の 1 項目）。
    struct TreeCard final {
        std::int32_t m_node = 0;
        TreeVec m_center;
        TreeVec m_normal;
        TreeVec m_up;    ///< u
        TreeVec m_right; ///< rt
        double m_width = 0.0;
        double m_height = 0.0;
        double m_random = 0.0;  ///< r
        double m_random2 = 0.0; ///< r2（LOD1 で残すかの値）
        double m_colorValue = 0.0; ///< cv
        double m_death = kTreeNever;
    };

    /// @brief 生成の途中の全部（試作の G）。
    struct TreeBuildState final {
        TreeBuildState(const TreeType& type, std::uint32_t seed) : m_type(type), m_seed(seed), m_context(type, seed) {}

        const TreeType& m_type;
        std::uint32_t m_seed = 0;
        TreeContext m_context;
        TreeSkeleton m_skeleton;
        std::vector<std::vector<std::int32_t>> m_children;
        std::vector<double> m_radius;
        TreeStructure m_structure;
        double m_tipRadius = 0.0;
        TreeTimeline m_timeline;
        TreeWind m_wind;
        std::vector<TreeCard> m_leaves;
        std::vector<TreeCard> m_flowers;
        std::uint32_t m_removedNodeCount = 0;
        std::function<double(double, double)> m_groundHeight; ///< 根を置く地面の高さ（TreeGenerateOptions から。空なら 0）
    };

    /// @brief 骨組みから、太さ・鎖・折れ・年齢・風・葉と花の板までを作る（TreeSkeletonBuilder.cpp）。
    void BuildTreeStructure(TreeBuildState& state);

    /// @brief 1 つの LOD の形を作る（TreeMeshBuilder.cpp）。
    [[nodiscard]] TreeMeshLod BuildTreeMeshLod(const TreeBuildState& state, std::uint32_t lod);
} // namespace Engine
