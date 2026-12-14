#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "Engine/Graphics/MeshData.h"

namespace Engine {
    /// @brief 頂点キャッシュの外れを数える模型の大きさ（先に入った物から追い出す FIFO の頂点の数）。比べる値（ComputeVertexCacheStats）の既定。
    inline constexpr std::uint32_t kMeshOptimizerStatsCacheSize = 16;

    /// @brief 頂点キャッシュの外れの数（ComputeVertexCacheStats の結果）。
    struct VertexCacheStats final {
        std::uint32_t m_triangleCount = 0; ///< 三角形の数
        std::uint32_t m_vertexCount = 0;   ///< インデックスが使う頂点の数（重ねない）
        std::uint32_t m_missCount = 0;     ///< キャッシュの外れの数（頂点のシェーダーが走る数の目安）
        float m_acmr = 0.0f;               ///< 三角形あたりの外れ（0.5 が下限の目安、3 が上限）
        float m_atvr = 0.0f;               ///< 使う頂点あたりの外れ（1 が下限）
    };

    /// @brief 並べ替えの前と後の値（OptimizeMeshForGpu の結果。Tests12 と比べる道具が表に出す）。
    struct MeshOptimizeStats final {
        VertexCacheStats m_before;           ///< 並べ替えの前
        VertexCacheStats m_after;            ///< 並べ替えの後
        std::uint32_t m_vertexCountBefore = 0; ///< 頂点のバッファの頂点の数（前）
        std::uint32_t m_vertexCountAfter = 0;  ///< 同じ（後。使われない頂点を落とした分だけ減る）
    };

    /// @brief 読み込みのときに並べ替えるか（AssetDecoding と MeshLodBuilder が OptimizeMeshForGpu を呼ぶかを決める。既定 true。並べ替えの前の形と比べるときは、
    ///        この値を false にしたビルドと比べる。値を変えられる状態にしないのは、static な状態を Time と Logger だけにするため（FW12-ARC-006））。
    inline constexpr bool kShouldOptimizeLoadedMeshes = true;

    /// @brief インデックスの頂点キャッシュの外れを数える（先に入った物から追い出す FIFO の模型。cacheSize が 0 なら全部外れ）。
    [[nodiscard]] VertexCacheStats ComputeVertexCacheStats(std::span<const std::uint32_t> indices, std::uint32_t vertexCount,
        std::uint32_t cacheSize = kMeshOptimizerStatsCacheSize);

    /// @brief 三角形の順を、頂点キャッシュに合う順に並べ替える（頂点ごとに「キャッシュの中の新しさ」と「残りの三角形の数」で点を付け、点の高い三角形から出す。
    ///        三角形の 3 つの番号の並びと巻き方は変えない。三角形の集まりは同じ）。indices の数は 3 の倍数、どの番号も vertexCount より小さいこと（違えば何もせず空を返す）。
    [[nodiscard]] std::vector<std::uint32_t> OptimizeVertexCacheOrder(std::span<const std::uint32_t> indices, std::uint32_t vertexCount);

    /// @brief 頂点を、インデックスで初めて使う順に番号を振り直す表を作る（remap[古い番号] = 新しい番号。使われない頂点は kMeshOptimizerUnusedVertex）。
    /// @return 使う頂点の数（新しい番号の数）
    std::uint32_t BuildVertexFetchRemap(std::span<const std::uint32_t> indices, std::uint32_t vertexCount, std::vector<std::uint32_t>& remap);

    /// @brief BuildVertexFetchRemap の、使われない頂点の印。
    inline constexpr std::uint32_t kMeshOptimizerUnusedVertex = 0xFFFFFFFFu;

    /// @brief Mesh の材料を GPU に合う順にする（オフラインのメッシュの最適化。Backlog 19）。サブメッシュごとに三角形を頂点キャッシュに合う順へ並べ替え
    ///        （サブメッシュの範囲と順は変えない。並べ替えで kMeshOptimizerStatsCacheSize の模型の外れが増える範囲は、元の順のまま）、頂点を初めて使う順に並べ直す（位置・法線・UV と輪郭線の倍率をそろえて動かし、使われない頂点は落とす）。
    ///        形・UV・法線・材質の境は変わらないので、絵は変わらない（同じ深さの面の勝ち方だけは、三角形の順で変わりうる）。
    /// @note  並べ替えないで false を返す物: スキンの重みか骨の表かモーフの表を持つ物（頂点の番号で引く表を並べ直さない。
    ///        計画の問 M1 の A）、インデックスの数が 3 の倍数でない物、頂点の数を超える番号のある物、サブメッシュの範囲がインデックスの外の物（材料の誤りは
    ///        TryPrepareMeshData が Error を出す）。CPU だけ。どのスレッドで呼んでもよい。呼ぶのは模型を読んだ所と LOD の段を作った所（TryPrepareMeshData の前）。
    /// @param stats 前と後の値を書く（nullptr なら数えない）
    /// @return 並べ替えたら true
    bool OptimizeMeshForGpu(MeshSourceData& source, MeshOptimizeStats* stats = nullptr);
} // namespace Engine
