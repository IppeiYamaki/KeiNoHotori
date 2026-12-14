#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "Engine/Graphics/Mesh.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    struct VertexPositionNormalTexture;

    /// @brief メッシュレット 1 つの頂点と三角形の上限（HLSL の MESHLET_MAX_VERTICES と MESHLET_MAX_TRIANGLES（Common.hlsli）と同じ値にする。BuildMeshlets の区切りと、
    ///        OutlineMS の出力の配列の大きさ。128 スレッドのグループが、頂点と三角形を 1 回ずつで書ける数。メッシュシェーダーで広く勧められる目安）。
    inline constexpr std::uint32_t kMeshletMaxVertices = 64;
    inline constexpr std::uint32_t kMeshletMaxTriangles = 126;
    // OutlineMS / OutlineSkinnedMS は numthreads(128) のスレッドが頂点と三角形を 1 回ずつ書く（ループは無い）ので 128 以下。局所の番号を 8 ビットに詰める（PackMeshletTriangle）
    // ので 256 以下も要るが、128 以下に含まれる。Meshlet.hlsli の _Static_assert と対（HLSL の値だけを変えてもビルドで止まる）
    static_assert(kMeshletMaxVertices >= 1 && kMeshletMaxVertices <= 128 && kMeshletMaxTriangles >= 1 && kMeshletMaxTriangles <= 128, "the mesh shaders write each vertex and triangle once with 128 threads.");

    /// @brief メッシュシェーダーが引くバッファの枡の番号で「無い」を表す値（MeshletCB の欄（ShaderConstants.h）と HLSL の MESHLET_NO_BUFFER（Common.hlsli）と同じ値にする）。
    ///        倍率を持たない Mesh の倍率は 1.0、差分の無い物の差分は 0 として読まれる。
    inline constexpr std::uint32_t kMeshletNoBuffer = 0xFFFFFFFFu;

    /// @brief メッシュレット 1 つ（Meshlet.hlsli の Meshlet と同じ 16 バイト。頂点の番号の表と三角形の表の中の、このメッシュレットの範囲）。
    struct Meshlet {
        std::uint32_t m_vertexOffset = 0;   ///< 頂点の番号の表（MeshletData::m_vertexIndices）の中の、このメッシュレットの頭
        std::uint32_t m_vertexCount = 0;    ///< 頂点の数（1〜kMeshletMaxVertices）
        std::uint32_t m_triangleOffset = 0; ///< 三角形の表（MeshletData::m_triangles）の中の、このメッシュレットの頭
        std::uint32_t m_triangleCount = 0;  ///< 三角形の数（1〜kMeshletMaxTriangles）
    };
    static_assert(sizeof(Meshlet) == 16, "Meshlet must match the 16-byte layout that Meshlet.hlsli reads.");

    /// @brief メッシュレット 1 つの境界（DOD-2 の ⑨。増幅シェーダーが塊ごとに試す。Mesh の局所の座標）。
    /// @note  32 バイト。輪郭線の MS が読む塊の表（Meshlet）とは別の並び（境界の表）に置く（答え 9-3）。
    ///        錐の試し（裏を向く塊）: 視点の位置 c から、dot(normalize(m_coneApex - c), 軸) >= 開き なら、塊の三角形は全部裏を向いている（UnpackMeshletCone で軸と開きを読む）。
    ///        錐を使えない塊（三角形の向きがそろわない）は、軸が 0 で開きが 1 なので、どの視点でも試しが通らない（必ず描く）。
    struct MeshletBounds {
        Vector3 m_center;               ///< 囲む球の中心
        float m_radius = 0.0f;          ///< 囲む球の半径（塊の全部の頂点を包む）
        Vector3 m_coneApex;             ///< 法線の錐の頂点（錐の試しで、視点からの向きを測る点）
        std::uint32_t m_packedCone = 0; ///< 法線の錐（軸の x・y・z と開きを、符号付きの 8 ビット（127 で 1）ずつ詰めた物。PackMeshletCone）
    };
    static_assert(sizeof(MeshletBounds) == 32, "MeshletBounds must be 32 bytes (two float4 for the amplification shader).");

    /// @brief 法線の錐を 32 ビットに詰める（軸の各成分と開きは -1〜1。符号付きの 8 ビットで 127 が 1。UnpackMeshletCone と対）。
    [[nodiscard]] std::uint32_t PackMeshletCone(std::int32_t axisX, std::int32_t axisY, std::int32_t axisZ, std::int32_t cutoff) noexcept;

    /// @brief 詰めた法線の錐を読む（軸は長さ 1 に直す。軸が 0 の詰め（錐を使えない塊）は、軸 0 と開き 1 のまま返す）。
    struct MeshletCone {
        Vector3 m_axis;        ///< 長さ 1 の軸（錐を使えない塊は 0）
        float m_cutoff = 1.0f; ///< 開き（dot(視点からの向き, 軸) がこれ以上なら裏）
    };
    [[nodiscard]] MeshletCone UnpackMeshletCone(std::uint32_t packedCone) noexcept;

    /// @brief サブメッシュ 1 つ分のメッシュレットの範囲（MeshletData::m_meshlets の番号）。
    struct MeshletRange {
        std::uint32_t m_first = 0; ///< 最初のメッシュレットの番号
        std::uint32_t m_count = 0; ///< メッシュレットの数（三角形の無いサブメッシュは 0）
    };

    /// @brief BuildMeshlets の結果（MeshletResources が 1 本のバッファに写し、OutlineMS が Bindless で読む）。
    struct MeshletData {
        std::vector<Meshlet> m_meshlets;            ///< メッシュレットの表（サブメッシュの順）
        std::vector<std::uint32_t> m_vertexIndices; ///< メッシュレットの頂点 → Mesh の頂点の番号（メッシュレットごとに、使う頂点を初めて現れた順に 1 回ずつ）
        std::vector<std::uint32_t> m_triangles;     ///< 三角形（メッシュレットの中の局所の番号 3 つを PackMeshletTriangle で詰めた物）
        std::vector<MeshletRange> m_subMeshRanges;  ///< サブメッシュごとの範囲（表の番号 = サブメッシュの番号）
        std::vector<MeshletBounds> m_bounds;        ///< メッシュレットごとの境界（m_meshlets と同じ数と順。DOD-2 の ⑨）
    };

    /// @brief 三角形の局所の番号 3 つ（それぞれ kMeshletMaxVertices 未満）を 1 つの 32 ビットに詰める（Meshlet.hlsli の UnpackMeshletTriangle と対）。
    [[nodiscard]] constexpr std::uint32_t PackMeshletTriangle(std::uint32_t index0, std::uint32_t index1, std::uint32_t index2) noexcept { return index0 | (index1 << 8) | (index2 << 16); }

    /// @brief インデックスを、サブメッシュごとにメッシュレットに分け、インデックスの三角形をメッシュレットの順に並べ替える（純粋な関数。GPU には触れない。
    ///        Mesh の CPU の段（TryPrepareMeshData）と Mesh::Create が、メッシュシェーダーのある GPU でだけ呼ぶ）。
    /// @param vertices  頂点（位置で塊の球と錐を作る）
    /// @param indices   32 ビットのインデックス（3 つで 1 つの三角形）。サブメッシュの範囲の中の三角形を、メッシュレットの順に並べ替えて書き戻す（頂点の番号と
    ///                  三角形の巻き方は変えない）。サブメッシュの範囲が重なっているときだけは、並べ替えない
    /// @param subMeshes サブメッシュの表（最初のインデックスと数。範囲が indices の中で、数が 3 の倍数であることは、呼ぶ側が確かめてある）
    /// @return メッシュレットの表と、頂点の番号の表と、三角形の表と、サブメッシュごとの範囲と、境界の表
    /// @note  分け方（DOD-2 の ⑨。自作）: 三角形の隣（頂点を分け合う三角形）をたどって塊を育てる。足す三角形は、増える頂点の数が少なく、法線の向きが塊とそろい、
    ///        塊の中心に近い物を選ぶ（同じ点なら、元の順で前の三角形）。塊の中の三角形は元のインデックスの順を保つ（読み込みの最適化（MeshOptimizer）の順を崩さない）。
    ///        並べ替えた後のインデックスの順と、メッシュレットの三角形の順が同じなので、メッシュシェーダーで描いた絵の混ざり方が、頂点シェーダーの絵と同じになる。
    ///        同じ番号を 2 つ以上持つ（つぶれた）三角形も、そのまま 1 つの三角形として入れる（錐には数えない）。頂点の数以上の番号の頂点は、位置を原点として扱う
    ///        （Mesh のバッファの生の SRV は頂点の数の大きさで作るので、範囲の外は 0 を返す）。
    [[nodiscard]] MeshletData BuildMeshlets(std::span<const VertexPositionNormalTexture> vertices, std::span<std::uint32_t> indices, std::span<const SubMesh> subMeshes);
} // namespace Engine
