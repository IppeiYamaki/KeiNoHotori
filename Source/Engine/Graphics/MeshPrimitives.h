#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "Engine/Graphics/VertexTypes.h"

namespace Engine {
    class GraphicsDevice;
    class Mesh;

    /// @brief コードで作る形の頂点とインデックス（Mesh を作る前の、CPU の側の値）。
    /// @note  どの形も、中心は原点、外から見て時計回りが表、法線は長さ 1。UV は左上が (0, 0) で、立方体の面と同じく、外から見て鏡に映らない向き
    ///        （u が右へ、v が下へ増える）。面積 0 の三角形は作らない。
    struct MeshGeometry {
        std::vector<VertexPositionNormalTexture> m_vertices;
        std::vector<std::uint32_t> m_indices; ///< 3 つで 1 つの三角形（外から見て時計回りが表）
    };

    /// @brief segments（円周を分ける数）の最小。
    inline constexpr std::uint32_t kMinMeshSegments = 3;
    /// @brief segments の最大（いちばん大きいトーラスでも約 105 万頂点に収め、誤って大きな数を渡してもメモリを食い尽くさないため）。
    inline constexpr std::uint32_t kMaxMeshSegments = 1024;
    /// @brief segments の既定（球の緯度は 16 になる）。
    inline constexpr std::uint32_t kDefaultMeshSegments = 32;

    /// @brief 1 辺が size の立方体の頂点を作る。中心は原点で、面ごとに 4 頂点と法線を持つ。各面にテクスチャ全体を貼り、絵の上を面の上の向きにする。
    /// @return size が 0 以下か有限でなければ、Error を出して std::nullopt
    [[nodiscard]] std::optional<MeshGeometry> TryBuildCubeGeometry(float size = 1.0f);

    /// @brief 半径 radius の UV 球の頂点を作る。緯度の帯は segments の半分（2 以上）。
    /// @note  u は Y 軸の周りに 0 → 1（継ぎ目は +Z の側。-Z の真ん中が 0.5）、v は上の極が 0、下の極が 1。極の頂点は列ごとに 1 つ（u は列の真ん中）。
    /// @return radius が 0 以下か有限でないか、segments が kMinMeshSegments〜kMaxMeshSegments の外なら、Error を出して std::nullopt
    [[nodiscard]] std::optional<MeshGeometry> TryBuildSphereGeometry(float radius = 0.5f, std::uint32_t segments = kDefaultMeshSegments);

    /// @brief カプセルの頂点を作る（ローカルの Y 軸の向き。Collider::SetCapsule と同じ数の意味）。半球ごとの緯度の帯は segments の 4 分の 1（1 以上）。
    /// @param radius 半径（0 より大きい）
    /// @param height 両端の半球を含む高さ（0 以上）。半径の 2 倍以下なら、球と同じ形になる（胴の帯を作らない）
    /// @note  UV は球と同じ向き。v は、横から見た輪郭の長さ（半球の弧と胴の長さ）に比例させる。
    /// @return 値が誤っていれば、Error を出して std::nullopt
    [[nodiscard]] std::optional<MeshGeometry> TryBuildCapsuleGeometry(float radius = 0.5f, float height = 2.0f, std::uint32_t segments = kDefaultMeshSegments);

    /// @brief 円柱の頂点を作る（ローカルの Y 軸の向き。中心は高さの真ん中）。側面は帯 1 つで、上と下の蓋は中心の頂点からの扇。
    /// @param height 全体の高さ（0 より大きい）
    /// @note  蓋の縁の頂点は側面と分ける（法線が分かれるので、頂点の法線で押す輪郭線（Material::SetOutlineAveragedNormalsEnabled を off にした物）の殻は、
    ///        蓋の縁で割れる。既定の on なら割れない）。側面の UV は球と同じ向きで、蓋の UV は、立方体の上と下の面と
    ///        同じ向きの平らな投影。
    /// @return 値が誤っていれば、Error を出して std::nullopt
    [[nodiscard]] std::optional<MeshGeometry> TryBuildCylinderGeometry(float radius = 0.5f, float height = 2.0f, std::uint32_t segments = kDefaultMeshSegments);

    /// @brief 1 辺が size の正方形の平面の頂点を作る（y = 0 で +Y を向く。片面なので、下からは見えない）。UV は立方体の上の面と同じ向き。
    /// @return size が 0 以下か有限でなければ、Error を出して std::nullopt
    [[nodiscard]] std::optional<MeshGeometry> TryBuildPlaneGeometry(float size = 1.0f);

    /// @brief トーラスの頂点を作る（輪は XZ 平面にあり、穴は Y 軸）。輪の周りと管の周りを、どちらも segments に分ける。
    /// @param majorRadius 中心から管の中心までの半径
    /// @param minorRadius 管の半径（0 より大きく、majorRadius より小さい）
    /// @note  u は輪の周り（継ぎ目は +Z の側）、v は管の周り（継ぎ目は穴の側。v = 0.25 が管の上）。
    /// @return 値が誤っていれば、Error を出して std::nullopt
    [[nodiscard]] std::optional<MeshGeometry> TryBuildTorusGeometry(float majorRadius = 0.5f, float minorRadius = 0.2f, std::uint32_t segments = kDefaultMeshSegments);

    /// @brief 1 辺が size の立方体のメッシュを作る（TryBuildCubeGeometry の頂点）。
    /// @return 失敗したら nullptr
    [[nodiscard]] std::shared_ptr<Mesh> CreateCubeMesh(GraphicsDevice& device, float size = 1.0f);

    /// @brief 球のメッシュを作る（TryBuildSphereGeometry の頂点）。
    /// @return 失敗したら nullptr（値の誤りの Error は TryBuildSphereGeometry が出す。ほかの Create も同じ）
    [[nodiscard]] std::shared_ptr<Mesh> CreateSphereMesh(GraphicsDevice& device, float radius = 0.5f, std::uint32_t segments = kDefaultMeshSegments);

    /// @brief カプセルのメッシュを作る（TryBuildCapsuleGeometry の頂点）。Collider::SetCapsule と同じ数で作ると、デバッグの線と面が重なる。
    /// @return 失敗したら nullptr
    [[nodiscard]] std::shared_ptr<Mesh> CreateCapsuleMesh(GraphicsDevice& device, float radius = 0.5f, float height = 2.0f, std::uint32_t segments = kDefaultMeshSegments);

    /// @brief 円柱のメッシュを作る（TryBuildCylinderGeometry の頂点）。
    /// @return 失敗したら nullptr
    [[nodiscard]] std::shared_ptr<Mesh> CreateCylinderMesh(GraphicsDevice& device, float radius = 0.5f, float height = 2.0f, std::uint32_t segments = kDefaultMeshSegments);

    /// @brief 平面のメッシュを作る（TryBuildPlaneGeometry の頂点）。
    /// @return 失敗したら nullptr
    [[nodiscard]] std::shared_ptr<Mesh> CreatePlaneMesh(GraphicsDevice& device, float size = 1.0f);

    /// @brief トーラスのメッシュを作る（TryBuildTorusGeometry の頂点）。
    /// @return 失敗したら nullptr
    [[nodiscard]] std::shared_ptr<Mesh> CreateTorusMesh(GraphicsDevice& device, float majorRadius = 0.5f, float minorRadius = 0.2f, std::uint32_t segments = kDefaultMeshSegments);
} // namespace Engine
