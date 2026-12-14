#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/Meshlets.h"
#include "Engine/Graphics/VertexTypes.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class ModelBodyColliders;
    class ModelMorphs;
    class ModelPhysics;
    class ModelSkeleton;
    class ModelSpringBones;

    /// @brief Mesh を作る材料（CPU の値。Mesh::Create の 9 引数の版に渡す物に、揺れものの表（9m3）とファイルの情報（9m7）を足した物。TryPrepareMeshData に渡す。8e の ①）。
    struct MeshSourceData final {
        std::vector<VertexPositionNormalTexture> m_vertices;
        std::vector<std::uint32_t> m_indices;
        std::vector<SubMesh> m_subMeshes;                          ///< サブメッシュの表（空はだめ。全体を 1 つにするなら、名前の無い 1 項目を入れる）
        std::vector<float> m_outlineScales;                        ///< 頂点ごとの輪郭線の倍率（空なら持たない）
        std::vector<VertexSkinWeights> m_skinWeights;              ///< 頂点のスキンの重み（空なら持たない。m_skeleton と一緒に）
        std::shared_ptr<const ModelSkeleton> m_skeleton;           ///< 重みの番号が指す骨の表（重みが無ければ nullptr）
        std::shared_ptr<const ModelMorphs> m_morphs;               ///< モーフの表（無ければ nullptr。あれば骨の表も要る）
        std::shared_ptr<const ModelSpringBones> m_springBones;     ///< 揺れものの表（VRM の SpringBone。無ければ nullptr。あれば骨の表も要る。9m3）
        std::shared_ptr<const ModelPhysics> m_physics;             ///< 剛体とジョイントの表（無ければ nullptr。あれば骨の表も要る）
        std::shared_ptr<const ModelBodyColliders> m_bodyColliders; ///< 体の当たりの表（腕を体から出す押し出し。読むときに頂点から作る。作れなければ nullptr。あれば骨の表も要る）
        MeshFileInfo m_fileInfo;                                   ///< 読んだファイルの情報（形式と VRM の meta。資産の窓に出す。9m7）
    };

    /// @brief ローカルの境界の箱（軸にそろった箱。ComputeMeshLocalBounds が返す）。
    struct MeshLocalBounds final {
        Vector3 m_min; ///< 成分ごとの最小
        Vector3 m_max; ///< 成分ごとの最大
    };

    /// @brief CPU で作り終えた Mesh の中身（確かめた材料と、輪郭線の平均した法線、メッシュレット、境界の箱）。TryPrepareMeshData が作り、
    ///        Mesh::Create(device, std::move(data)) が既定のヒープに写す（8e の ①。読み込みを CPU の段と GPU の段に分けた）。
    /// @note  GPU に触れない値なので、どのスレッドで作って渡してもよい（8e の裏読みの働き手が作り、主のスレッドが Mesh にする）。
    struct PreparedMeshData final {
        MeshSourceData m_source;                           ///< 確かめた材料
        std::vector<VertexOutlineNormal> m_outlineNormals; ///< 輪郭線の平均した法線（BuildOutlineNormals。頂点と同じ数と順）
        std::optional<MeshletData> m_meshlets;             ///< メッシュレット（BuildMeshlets。作るように頼んだときだけ）
        MeshLocalBounds m_localBounds;                     ///< ローカルの境界の箱（ComputeMeshLocalBounds）
    };

    /// @brief Mesh の材料の誤りを確かめる（Mesh::Create の 9 引数の版と TryPrepareMeshData が使う。誤りの文と順は、どちらも同じ）。
    /// @param vertices      頂点
    /// @param indices       インデックス
    /// @param subMeshes     サブメッシュの表
    /// @param outlineScales 頂点ごとの輪郭線の倍率（空なら持たない）
    /// @param skinWeights   頂点のスキンの重み（空なら持たない。skeleton と一緒に）
    /// @param skeleton      重みの番号が指す骨の表（無ければ nullptr）
    /// @param morphs        モーフの表（無ければ nullptr）
    /// @param physics       剛体とジョイントの表（無ければ nullptr）
    /// @return 誤りがなければ true。誤りなら、最初の 1 つの Error を出して false（サブメッシュの表が空、範囲がインデックスの外か数が 3 の倍数でない、倍率と重みの数が
    ///         頂点の数と違う、重みと骨の表の片方だけ、骨の番号が骨の数以上、モーフか物理の表があって骨の表が無いか数が合わない、頂点かインデックスが空）
    [[nodiscard]] bool ValidateMeshSource(std::span<const VertexPositionNormalTexture> vertices, std::span<const std::uint32_t> indices, std::span<const SubMesh> subMeshes,
        std::span<const float> outlineScales, std::span<const VertexSkinWeights> skinWeights, const ModelSkeleton* skeleton, const ModelMorphs* morphs, const ModelPhysics* physics);

    /// @brief 有限な位置の頂点だけで、ローカルの境界の箱を取る（有限でない位置は、箱を無限に広げるか NaN にするので使わない）。
    /// @param vertices 頂点
    /// @return 箱（有限な位置の頂点が無ければ、最小と最大とも 0）
    [[nodiscard]] MeshLocalBounds ComputeMeshLocalBounds(std::span<const VertexPositionNormalTexture> vertices);

    /// @brief 材料を確かめ、輪郭線の平均した法線、メッシュレット（頼めば）、境界の箱を作る（CPU の段。D3D12 に触れない。どのスレッドから呼んでもよい）。
    /// @param source              材料（受け取って PreparedMeshData に移す）
    /// @param shouldBuildMeshlets メッシュレットを作るか（メッシュシェーダーのある GPU なら true。頼む側（主のスレッド）が GraphicsDevice::IsMeshShaderSupported を読んで渡す）
    /// @return 材料に誤りがあれば Error を出して std::nullopt（ValidateMeshSource）
    [[nodiscard]] std::optional<PreparedMeshData> TryPrepareMeshData(MeshSourceData source, bool shouldBuildMeshlets);
} // namespace Engine
