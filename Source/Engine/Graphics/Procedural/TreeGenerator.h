#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

#include "Engine/Graphics/Procedural/TreeType.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief 木の LOD の段の数（0 全部の形、1 小枝を刈った形、2 葉を塊にした形）。遠くの板（9e2n の c④）は別。
    inline constexpr std::size_t kTreeLodCount = 3;
    /// @brief 「枯れない」の年齢（頂点の欄に入れる。年齢は 0〜1 なので、2 より大きければ枯れない）。
    inline constexpr float kTreeNeverDies = 99.0f;
    /// @brief 枯れてから消えるまでの年齢の幅。
    inline constexpr float kTreeDieSpan = 0.04f;

    /// @brief 頂点の種類（TreeVertex::m_kind の値）。
    enum class TreeVertexKind : std::uint8_t {
        Bark = 0,   ///< 樹皮
        Leaf = 1,   ///< 葉の板
        Flower = 2, ///< 花の板
        Clump = 3,  ///< 葉の塊の板（LOD2）
    };

    /// @brief 節の印（TreeSkeletonData::m_flags のビット）。
    enum class TreeNodeFlag : std::uint8_t {
        Trunk = 1,    ///< 幹の節
        Juvenile = 2, ///< 若木の下枝（育つうちに枯れて落ちる）
        Leader = 4,   ///< 芯の先
        Broken = 8,   ///< 折れた所（その先を切った）
        Root = 16,    ///< 根（つまみ root.count。幹の根元から地面を這う。葉と花と風は付けない。N5）
    };

    /// @brief 木の頂点（試作の 26 個の小数と同じ並び。104 バイト。tree_rules.md の「頂点に持たせる欄」）。GPU へ送るときは 56 バイトに詰める（c②）。
    struct TreeVertex final {
        Vector3 m_center;               ///< 0〜2: 年齢 1 の輪の中心（板は板の中心）
        Vector3 m_offset;               ///< 3〜5: 中心から頂点まで（年齢 1。樹皮は半径の向き × 太さ（根元の広がり込み）、板は角へ）
        Vector3 m_normal;               ///< 6〜8: 法線（樹皮は半径の向き、板は面の向き）
        Vector3 m_anchor;               ///< 9〜11: 縮む先（生まれる前と枯れた後に中心が寄る点）
        float m_growStart = 0.0f;       ///< 12: 伸び始める年齢（t0）
        float m_growEnd = 0.0f;         ///< 13: 伸び終わる年齢（t1）
        float m_death = kTreeNeverDies; ///< 14: 枯れる年齢（kTreeNeverDies = 枯れない）
        float m_tipFraction = 1.0f;     ///< 15: 先の太さ ÷ この節の太さ（樹皮。板は 1）
        float m_branchWeight = 0.0f;    ///< 16: 枝の揺れの重み（0〜2.5）
        float m_phase = 0.0f;           ///< 17: 枝の揺れの位相（0〜1）
        float m_leafWeight = 0.0f;      ///< 18: 葉のはためきの重み（板の外側の角 1、枝側の角 0.35、樹皮 0）
        float m_trunkWeight = 0.0f;     ///< 19: 幹のしなりの重み（(高さ ÷ 木の高さ)²）
        float m_kind = 0.0f;            ///< 20: 種類（TreeVertexKind の値）
        float m_random = 0.0f;          ///< 21: 葉ごとの 0〜1（樹皮は鎖ごと）
        float m_shade = 1.0f;           ///< 22: 陰（0〜1。1 = 陰なし）
        float m_colorValue = 0.0f;      ///< 23: 色の値（樹皮は高さ ÷ 木の高さ、板は −1〜1 の色の幅）
        Vector2 m_texCoord;             ///< 24〜25: UV（樹皮は周りと長さ、板は 0〜1 の角）
    };
    static_assert(sizeof(TreeVertex) == 26 * sizeof(float), "TreeVertex must be 26 floats (the prototype's vertex layout).");

    /// @brief 1 つの LOD の形（CPU の値）。
    /// @note  添字は [樹皮のうち年齢 1 でも生きている物 | 樹皮のうち年齢 1 より前に枯れる物（枯れる年齢の遅い順）| 板のうち年齢 1 でも生きている物 |
    ///        板のうち年齢 1 より前に枯れる物（遅い順）] と並ぶ。年齢 a で描く数は ComputeTreeDrawCounts（枯れた三角形は縮みきって面積 0 なので、描かなくても絵は同じ）。
    struct TreeMeshLod final {
        std::vector<TreeVertex> m_vertices;
        std::vector<std::uint32_t> m_indices;
        std::uint32_t m_barkIndexCount = 0;      ///< 樹皮の添字の数（前の 2 つの区画）
        std::uint32_t m_cardIndexCount = 0;      ///< 板の添字の数（後ろの 2 つの区画）
        std::uint32_t m_barkAliveIndexCount = 0; ///< 樹皮のうち年齢 1 でも生きている添字の数
        std::uint32_t m_cardAliveIndexCount = 0; ///< 板のうち年齢 1 でも生きている添字の数
        std::vector<float> m_barkDeaths;         ///< 樹皮の枯れる三角形の、枯れる年齢（遅い順。三角形ごと）
        std::vector<float> m_cardDeaths;         ///< 板の枯れる三角形の、枯れる年齢（遅い順。三角形ごと）
        std::uint32_t m_leafTriangleCount = 0;   ///< 葉と葉の塊の板の三角形の数
        std::uint32_t m_flowerTriangleCount = 0; ///< 花の板の三角形の数
        // 確かめ用（LOD0 だけ。管の決まりを頂点から測る）
        std::vector<std::int32_t> m_nodeRingFirstVertex;  ///< 節ごとの、その節の輪の最初の頂点（輪が無ければ −1）
        std::vector<float> m_nodeFlare;                   ///< 節ごとの、根元の広がりの倍率
        std::vector<std::int32_t> m_chainRingFirstVertex; ///< 鎖ごとの、付け根の輪の最初の頂点（筒を作らなかった鎖は −1）
    };

    /// @brief 年齢 a で描く添字の数（樹皮と板）。
    struct TreeDrawCounts final {
        std::uint32_t m_barkIndexCount = 0;
        std::uint32_t m_cardIndexCount = 0;
    };

    /// @brief 骨組み（節の木。確かめと骨組みの線と、置き方の参考）。値ごとの並び（節の番号の順）。
    struct TreeSkeletonData final {
        std::vector<Vector3> m_positions;     ///< 節の位置（年齢 1）
        std::vector<std::int32_t> m_parents;  ///< 親の節（根は −1。親は子より前の番号）
        std::vector<std::uint8_t> m_flags;    ///< TreeNodeFlag のビット
        std::vector<double> m_radii;          ///< 年齢 1 の太さ（半径。管の決まり。根元の広がりの前）
        std::vector<float> m_growStart;       ///< 伸び始める年齢（t0）
        std::vector<float> m_growEnd;         ///< 伸び終わる年齢（t1）
        std::vector<float> m_death;           ///< 枯れる年齢（kTreeNeverDies = 枯れない）
        std::vector<std::int32_t> m_chainOf;  ///< 節が入る鎖（枝）の番号
        std::vector<std::int32_t> m_continue; ///< 鎖の中の次の節（先なら −1）
        std::vector<std::uint8_t> m_chainOrder; ///< 鎖ごとの次数（幹 0、そこから出た枝 1 …。根は幹から出た 1、その枝分かれは 2。根の鎖は幹と枝の鎖の後ろに並ぶ）
    };

    /// @brief 生成した木の数（試作の stats と同じ項目）。
    struct TreeStats final {
        std::uint32_t m_nodeCount = 0;          ///< 節の数
        std::uint32_t m_tipCount = 0;           ///< 枝の先の数
        std::uint32_t m_chainCount = 0;         ///< 鎖（枝）の数
        std::uint32_t m_juvenileNodeCount = 0;  ///< 若木の下枝の節の数
        std::uint32_t m_removedNodeCount = 0;   ///< 折れで切った節の数
        std::uint32_t m_leafCount = 0;          ///< 葉の板の数
        std::uint32_t m_flowerCount = 0;        ///< 花の板の数
        double m_tipRadius = 0.0;               ///< 先の太さ（半径。m）
        double m_height = 0.0;                  ///< 高さ（年齢 1 の節と、年齢 1 まで残る葉の外箱の上端）
        double m_crownWidth = 0.0;              ///< 冠の幅（外箱の x と z の大きい方）
        Vector3 m_boundsMin;                    ///< 外箱の最小（y は 0 から。根があれば、地面の下の根の節まで）
        Vector3 m_boundsMax;                    ///< 外箱の最大
    };

    /// @brief 生成した木（骨組み、LOD ごとの形、数）。CPU の値なので、8e の働き手で作って値で返してよい（FW12-THR-001）。
    struct TreeModelData final {
        TreeSkeletonData m_skeleton;
        std::array<std::optional<TreeMeshLod>, kTreeLodCount> m_lods;
        TreeStats m_stats;
    };

    /// @brief 生成の頼み。
    struct TreeGenerateOptions final {
        std::array<bool, kTreeLodCount> m_buildLods{ true, true, true }; ///< 作る LOD
        /// @brief 根（つまみ root.count）を置く地面の高さ。木のローカルの (x, z)（m）を渡すと、木の原点を 0 とした地面の高さ（m）を返す。空なら平ら（0）。
        /// @note  呼ぶ側は、木の置き場所を足した位置で TerrainComponent::TryGetHeight を引き、置き場所の高さを引いて返せる。形は木ごとに作るので、
        ///        同じ形を別の場所へ使い回すと、根が浮くか埋まる。根が無い型では呼ばない。
        std::function<double(double, double)> m_groundHeight;
    };

    /// @brief 型と種から木を作る（試作の generate と同じ決まり。D3D12 に触れないので、どのスレッドから呼んでもよい）。
    /// @note  同じ型と種なら、同じ exe ではいつも同じ形になる（回す順は全部決まった順。標準ライブラリの分布と時計は使わない）。小数は double で計算し、
    ///        頂点は float にする。試作（JavaScript）とは、数学の関数の最後の桁が違いうるので、節の数などは近いが同じとは限らない。
    [[nodiscard]] TreeModelData GenerateTree(const TreeType& type, std::uint32_t seed, const TreeGenerateOptions& options = {});

    /// @brief 年齢 age で描く添字の数（枯れる三角形は、枯れる年齢 + kTreeDieSpan が age より大きい物だけ。2 分探索）。
    [[nodiscard]] TreeDrawCounts ComputeTreeDrawCounts(const TreeMeshLod& mesh, float age);

    /// @brief 頂点の、年齢 age の位置（頂点シェーダーと同じ育ちの式。風・季節・焼けは入れない。CPU の確かめ用）。
    /// @param growExponent 太りの指数（つまみ ThickGrow）
    [[nodiscard]] Vector3 ComputeTreeGrownPosition(const TreeVertex& vertex, float age, float growExponent);

    /// @brief 形の要約の値（FNV-1a 32 ビットを、頂点の列のバイト、添字の列のバイトの順にかける。試作の hashMesh と同じ形）。
    [[nodiscard]] std::uint32_t HashTreeMeshLod(const TreeMeshLod& mesh);
} // namespace Engine
