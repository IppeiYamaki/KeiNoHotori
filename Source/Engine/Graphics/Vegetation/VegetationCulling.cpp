#include "Engine/Graphics/Vegetation/VegetationCulling.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace Engine {
    namespace {
        /// @brief 面の法線の長さが、これ以下ならつぶれた面（遠い面のほかは、つぶれた行列として断る）。
        constexpr float kMinPlaneNormalLength = 1.0e-6f;
        /// @brief 視錐台の面の並び（左・右・下・上・近い・遠い）の、遠い面の番号。
        constexpr std::size_t kFarPlaneIndex = 5;

        /// @brief 行列の 16 個の値が全部有限か。
        [[nodiscard]] bool IsFiniteMatrix(const Matrix& matrix) {
            const float* const data = matrix.GetData();
            return std::all_of(data, data + 16, [](float value) { return std::isfinite(value); });
        }

        /// @brief 行列の列 column（4 つの値）。
        [[nodiscard]] Vector4 GetColumn(const Matrix& matrix, int column) { return { matrix.Get(0, column), matrix.Get(1, column), matrix.Get(2, column), matrix.Get(3, column) }; }

        /// @brief 行列の行 row の xyz の長さ（軸の拡大）。
        [[nodiscard]] float GetAxisLength(const Matrix& matrix, int row) { return Vector3(matrix.Get(row, 0), matrix.Get(row, 1), matrix.Get(row, 2)).Length(); }
    } // namespace

    std::optional<std::array<Vector4, kVegetationFrustumPlaneCount>> TryMakeVegetationFrustumPlanes(const Matrix& viewProjection) {
        if (!IsFiniteMatrix(viewProjection)) {
            return std::nullopt;
        }
        const Vector4 x = GetColumn(viewProjection, 0);
        const Vector4 y = GetColumn(viewProjection, 1);
        const Vector4 z = GetColumn(viewProjection, 2);
        const Vector4 w = GetColumn(viewProjection, 3);
        std::array<Vector4, kVegetationFrustumPlaneCount> planes = { w + x, w - x, w + y, w - y, z, w - z };
        for (std::size_t index = 0; index < planes.size(); ++index) {
            Vector4& plane = planes[index];
            const float length = Vector3(plane.x, plane.y, plane.z).Length();
            if (!(length > kMinPlaneNormalLength)) {
                if (index != kFarPlaneIndex) {
                    return std::nullopt;
                }
                // 遠い面（w − z）の法線の長さは、透視投影では near ÷ (far − near)。far ÷ near がとても大きいカメラでは 0 に近くなるので、
                // 断らずに「いつも内側」の面にする（遠い側は切らない。残りの 5 面と、描く距離で切る）
                plane = Vector4(0.0f, 0.0f, 0.0f, 1.0f);
                continue;
            }
            plane = plane * (1.0f / length);
        }
        return planes;
    }

    bool IsValidVegetationThinning(const VegetationThinning& thinning) {
        return std::isfinite(thinning.m_startDistance) && std::isfinite(thinning.m_endDistance) && thinning.m_startDistance >= 0.0f && thinning.m_endDistance >= 0.0f &&
               thinning.m_endKeep >= 0.0f && thinning.m_endKeep <= 1.0f;
    }

    std::optional<VegetationCullCB> TryMakeVegetationCullConstants(const VegetationCullDesc& desc) {
        if (!IsFiniteMatrix(desc.m_world)) {
            return std::nullopt;
        }
        const std::optional<std::array<Vector4, kVegetationFrustumPlaneCount>> planes = TryMakeVegetationFrustumPlanes(desc.m_viewProjection);
        if (!planes) {
            return std::nullopt;
        }
        VegetationCullCB constants;
        constants.g_cullWorld = desc.m_world;
        constants.g_cullFrustumPlanes = *planes;
        constants.g_cullCameraPosition = desc.m_cameraPosition;
        // 球の半径には、ワールド行列のいちばん大きい軸の拡大を掛けておく（軸ごとに違う拡大でも、球が形を包む）
        const float worldScale = std::max({ GetAxisLength(desc.m_world, 0), GetAxisLength(desc.m_world, 1), GetAxisLength(desc.m_world, 2) });
        constants.g_cullBoundingRadius = std::max(desc.m_boundingRadius, 0.0f) * worldScale;
        constants.g_cullLodDistances = Vector3(desc.m_lodDistances[0], desc.m_lodDistances[1], desc.m_lodDistances[2]);
        constants.g_cullMaxDistance = desc.m_maxDistance > 0.0f ? desc.m_maxDistance : std::numeric_limits<float>::max();
        constants.g_cullInstanceCount = desc.m_instanceCount;
        constants.g_cullInstanceCapacity = desc.m_instanceCapacity;
        constants.g_cullVariantCount = std::max(desc.m_variantCount, 1u);
        constants.g_cullLodCount = std::clamp(desc.m_lodCount, 1u, kVegetationMaxLodCount);
        // 間引き（置いてよくない値なら間引かない）
        if (IsValidVegetationThinning(desc.m_thinning)) {
            constants.g_cullThinStart = desc.m_thinning.m_startDistance;
            constants.g_cullThinEnd = desc.m_thinning.m_endDistance;
            constants.g_cullThinKeep = desc.m_thinning.m_endKeep;
        }
        if (desc.m_hiZ) {
            constants.g_cullHiZView = desc.m_hiZ->m_view;
            constants.g_cullHiZProjection = Vector4(desc.m_hiZ->m_projectionScaleX, desc.m_hiZ->m_projectionScaleY, desc.m_hiZ->m_depthScale, desc.m_hiZ->m_depthOffset);
            constants.g_cullHiZScreenWidth = static_cast<float>(desc.m_hiZ->m_screenWidth);
            constants.g_cullHiZScreenHeight = static_cast<float>(desc.m_hiZ->m_screenHeight);
            constants.g_cullHiZNearZ = desc.m_hiZ->m_nearZ;
            constants.g_cullHiZMipCount = desc.m_hiZ->m_mipCount;
        }
        return constants;
    }

    std::optional<HiZTestParams> FindVegetationCullHiZParams(const VegetationCullCB& constants) {
        if (constants.g_cullHiZMipCount == 0) {
            return std::nullopt;
        }
        HiZTestParams params;
        params.m_view = constants.g_cullHiZView;
        params.m_projectionScaleX = constants.g_cullHiZProjection.x;
        params.m_projectionScaleY = constants.g_cullHiZProjection.y;
        params.m_depthScale = constants.g_cullHiZProjection.z;
        params.m_depthOffset = constants.g_cullHiZProjection.w;
        params.m_nearZ = constants.g_cullHiZNearZ;
        params.m_screenWidth = static_cast<std::uint32_t>(constants.g_cullHiZScreenWidth);
        params.m_screenHeight = static_cast<std::uint32_t>(constants.g_cullHiZScreenHeight);
        params.m_mipCount = constants.g_cullHiZMipCount;
        return params;
    }

    VegetationCullResult CullVegetationInstance(const VegetationCullCB& constants, const VegetationInstance& instance, const HiZCpuPyramid* pyramid) {
        // 決まりは VegetationCulling.h の頭のとおり（VegetationCullCS.hlsl と同じ順）
        if (!(instance.m_scale > 0.0f)) {
            return {};
        }
        const Vector3 center = constants.g_cullWorld.TransformPoint(instance.m_position);
        const float radius = constants.g_cullBoundingRadius * instance.m_scale;
        for (const Vector4& plane : constants.g_cullFrustumPlanes) {
            if (plane.x * center.x + plane.y * center.y + plane.z * center.z + plane.w < -radius) {
                return {};
            }
        }
        const float distance = (center - constants.g_cullCameraPosition).Length();
        if (distance - radius > constants.g_cullMaxDistance) {
            return {};
        }
        if (pyramid != nullptr) {
            if (const std::optional<HiZTestParams> hiZ = FindVegetationCullHiZParams(constants); hiZ && IsSphereOccludedByHiZ(*hiZ, *pyramid, center, radius)) {
                return {};
            }
        }
        // 間引き（決まり 3c）
        std::uint32_t shrink = 0;
        if (constants.g_cullThinKeep < 1.0f) {
            const float keep = ComputeVegetationThinningKeep({ constants.g_cullThinStart, constants.g_cullThinEnd, constants.g_cullThinKeep }, distance);
            shrink = ComputeVegetationThinningShrink(keep, HashVegetationInstancePosition(instance.m_position));
            if (shrink >= 255u) {
                return {};
            }
        }
        const std::array<float, kVegetationMaxLodCount - 1> lodDistances = { constants.g_cullLodDistances.x, constants.g_cullLodDistances.y, constants.g_cullLodDistances.z };
        // 手で作った定数でも列の外を読まないように、ここでも数を収める（TryMakeVegetationCullConstants は、もう収めてある）
        const std::uint32_t lodCount = std::clamp(constants.g_cullLodCount, 1u, kVegetationMaxLodCount);
        std::uint32_t lod = 0;
        for (std::uint32_t i = 0; i + 1 < lodCount; ++i) {
            if (distance >= lodDistances[i]) {
                lod = i + 1;
            }
        }
        const std::uint32_t variant = std::min(UnpackVegetationInstanceExtras(instance.m_packed).m_variant, std::max(constants.g_cullVariantCount, 1u) - 1);
        return { true, variant * lodCount + lod, shrink };
    }
} // namespace Engine
