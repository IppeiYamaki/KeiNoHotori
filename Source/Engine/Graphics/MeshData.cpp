#include "Engine/Graphics/MeshData.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <utility>

#include "Engine/Graphics/Animation/ModelMorphs.h"
#include "Engine/Graphics/Animation/ModelPhysics.h"
#include "Engine/Graphics/Animation/ModelSkeleton.h"
#include "Engine/Graphics/Animation/ModelSpringBones.h"
#include "Engine/Graphics/OutlineNormals.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    bool ValidateMeshSource(std::span<const VertexPositionNormalTexture> vertices, std::span<const std::uint32_t> indices, std::span<const SubMesh> subMeshes,
        std::span<const float> outlineScales, std::span<const VertexSkinWeights> skinWeights, const ModelSkeleton* skeleton, const ModelMorphs* morphs, const ModelPhysics* physics) {
        // 表の誤り（読み込みの誤りなど）で、黙って違う範囲を描かないように、作る前に確かめる（8e の ① で Mesh::Create から移した。文と順はそのまま）
        if (subMeshes.empty()) {
            ENGINE_LOG_ERROR("failed: sub-mesh table is empty.");
            return false;
        }
        for (std::size_t i = 0; i < subMeshes.size(); ++i) {
            const SubMesh& subMesh = subMeshes[i];
            // 32 ビットどうしの和があふれないように、64 ビットで足す
            const std::uint64_t endIndex = static_cast<std::uint64_t>(subMesh.m_startIndex) + subMesh.m_indexCount;
            if (endIndex > indices.size()) {
                ENGINE_LOG_ERROR(std::format("failed: sub-mesh {} is out of the index range (start {} + count {} > {} indices).", i, subMesh.m_startIndex, subMesh.m_indexCount, indices.size()));
                return false;
            }
            if (subMesh.m_indexCount % 3 != 0) {
                ENGINE_LOG_ERROR(std::format("failed: index count of sub-mesh {} is not a multiple of 3 ({}).", i, subMesh.m_indexCount));
                return false;
            }
        }
        // 倍率は頂点の番号で読まれるので、数が違えば、頂点と違う倍率を黙って読まないように断る
        if (!outlineScales.empty() && outlineScales.size() != vertices.size()) {
            ENGINE_LOG_ERROR(std::format("failed: outline scale count ({}) does not match the vertex count ({}).", outlineScales.size(), vertices.size()));
            return false;
        }
        // 重みの骨の番号は、一緒に渡す骨の表の番号なので、片方だけでは使えない
        if (skinWeights.empty() != (skeleton == nullptr)) {
            ENGINE_LOG_ERROR(std::format("failed: skin weights ({}) and a skeleton ({}) must be given together.", skinWeights.size(), skeleton != nullptr ? "given" : "none"));
            return false;
        }
        if (!skinWeights.empty() && skinWeights.size() != vertices.size()) {
            ENGINE_LOG_ERROR(std::format("failed: skin weight count ({}) does not match the vertex count ({}).", skinWeights.size(), vertices.size()));
            return false;
        }
        // 範囲の外の番号は、シェーダーが骨の行の外を読むので、作る前に断る（使わない枠の番号も 0 にしてある前提で、4 つとも見る）
        if (skeleton != nullptr) {
            const std::size_t boneCount = skeleton->GetBones().size();
            for (std::size_t i = 0; i < skinWeights.size(); ++i) {
                for (const std::uint16_t boneIndex : skinWeights[i].m_boneIndices) {
                    if (boneIndex >= boneCount) {
                        ENGINE_LOG_ERROR(std::format("failed: skin weight of vertex {} names bone {}, but the skeleton has {} bones.", i, boneIndex, boneCount));
                        return false;
                    }
                }
            }
        }
        // モーフは、骨の表と一緒にだけ持つ（モーフはスキンする物にだけ当てる）。モーフの番号は頂点とサブメッシュの番号なので、
        // 表を読んだモデルと数が違えば、違う頂点と材質を黙って動かさないように断る
        if (morphs != nullptr) {
            if (skeleton == nullptr) {
                ENGINE_LOG_ERROR("failed: a morph table was given without a skeleton (morphs are kept only with a skeleton).");
                return false;
            }
            if (morphs->GetVertexCount() != vertices.size()) {
                ENGINE_LOG_ERROR(std::format("failed: the morph table was read for {} vertices, but the mesh has {} vertices.", morphs->GetVertexCount(), vertices.size()));
                return false;
            }
            if (morphs->GetMaterialCount() != subMeshes.size()) {
                ENGINE_LOG_ERROR(std::format("failed: the morph table was read for {} materials, but the mesh has {} sub-meshes.", morphs->GetMaterialCount(), subMeshes.size()));
                return false;
            }
        }
        // 物理の表も、骨の表と一緒にだけ持つ（剛体は骨に付いて動き、骨を動かす）。剛体の骨の番号は骨の表の番号なので、表を作った骨の数が違えば、
        // 違う骨を黙って動かさないように断る
        if (physics != nullptr) {
            if (skeleton == nullptr) {
                ENGINE_LOG_ERROR("failed: a physics table was given without a skeleton (physics is kept only with a skeleton).");
                return false;
            }
            if (physics->GetBoneCount() != skeleton->GetBones().size()) {
                ENGINE_LOG_ERROR(std::format("failed: the physics table was made for {} bones, but the skeleton has {} bones.", physics->GetBoneCount(), skeleton->GetBones().size()));
                return false;
            }
        }
        if (vertices.empty() || indices.empty()) {
            ENGINE_LOG_ERROR("failed: vertices or indices are empty.");
            return false;
        }
        return true;
    }

    MeshLocalBounds ComputeMeshLocalBounds(std::span<const VertexPositionNormalTexture> vertices) {
        MeshLocalBounds bounds;
        bool hasFiniteVertex = false;
        for (const VertexPositionNormalTexture& vertex : vertices) {
            const Vector3& position = vertex.m_position;
            if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z)) {
                continue;
            }
            if (!hasFiniteVertex) {
                bounds.m_min = position;
                bounds.m_max = position;
                hasFiniteVertex = true;
                continue;
            }
            bounds.m_min = Vector3(std::min(bounds.m_min.x, position.x), std::min(bounds.m_min.y, position.y), std::min(bounds.m_min.z, position.z));
            bounds.m_max = Vector3(std::max(bounds.m_max.x, position.x), std::max(bounds.m_max.y, position.y), std::max(bounds.m_max.z, position.z));
        }
        return bounds;
    }

    std::optional<PreparedMeshData> TryPrepareMeshData(MeshSourceData source, bool shouldBuildMeshlets) {
        if (!ValidateMeshSource(source.m_vertices, source.m_indices, source.m_subMeshes, source.m_outlineScales, source.m_skinWeights, source.m_skeleton.get(), source.m_morphs.get(),
                source.m_physics.get())) {
            return std::nullopt;
        }
        // 揺れものの表（9m3）は、同じ骨の表から作った物だけ（骨の数で見る）
        if (source.m_springBones != nullptr && (source.m_skeleton == nullptr || source.m_springBones->GetBoneCount() != source.m_skeleton->GetBones().size())) {
            ENGINE_LOG_ERROR(std::format("failed: the spring bone table was made for {} bones, but the skeleton has {} bones.", source.m_springBones->GetBoneCount(),
                source.m_skeleton != nullptr ? source.m_skeleton->GetBones().size() : 0));
            return std::nullopt;
        }
        PreparedMeshData prepared;
        // Mesh::Create が主のスレッドで作っていた物（同じ関数を同じ材料で呼ぶので、値は同じ）
        prepared.m_outlineNormals = BuildOutlineNormals(source.m_vertices);
        if (shouldBuildMeshlets) {
            // 三角形を塊の順に並べ替える（DOD-2 の ⑨。頂点シェーダーの道も同じ順で描く）
            prepared.m_meshlets = BuildMeshlets(source.m_vertices, source.m_indices, source.m_subMeshes);
        }
        prepared.m_localBounds = ComputeMeshLocalBounds(source.m_vertices);
        prepared.m_source = std::move(source);
        return prepared;
    }
} // namespace Engine
