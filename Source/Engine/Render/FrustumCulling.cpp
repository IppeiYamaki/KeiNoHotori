#include "Engine/Render/FrustumCulling.h"

#include <algorithm>
#include <limits>

#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Render/RenderItem.h"

namespace Engine {
    namespace {
        /// @brief 切らない囲む球（半径 +inf。Frustum::Intersects は、有限でない半径の球をいつも見える扱いにする）。
        [[nodiscard]] BoundingSphere MakeUnculledSphere() {
            BoundingSphere sphere;
            sphere.m_radius = std::numeric_limits<float>::infinity();
            return sphere;
        }
    } // namespace

    BoundingSphere MakeItemBoundingSphere(const RenderItem& item, std::span<const Shader* const> cullableShaders) {
        if (item.m_mesh == nullptr || item.m_material == nullptr || !item.m_skinRows.empty()) {
            return MakeUnculledSphere();
        }
        const Shader* const shader = &item.m_material->GetShader();
        if (std::ranges::find(cullableShaders, shader) == cullableShaders.end()) {
            return MakeUnculledSphere();
        }
        return MakeWorldBoundingSphere(item.m_mesh->GetLocalBoundsMin(), item.m_mesh->GetLocalBoundsMax(), item.m_world);
    }

    void BuildObjectBoundingSpheres(std::span<const RenderItem> opaqueItems, std::span<const RenderItem> transparentItems, std::uint32_t objectCount,
        std::span<const Shader* const> cullableShaders, std::vector<BoundingSphere>& outSpheres) {
        outSpheres.assign(objectCount, MakeUnculledSphere());
        for (const std::span<const RenderItem> items : { opaqueItems, transparentItems }) {
            for (const RenderItem& item : items) {
                if (item.m_objectIndex < objectCount) {
                    outSpheres[item.m_objectIndex] = MakeItemBoundingSphere(item, cullableShaders);
                }
            }
        }
    }

    std::uint32_t CullObjects(std::span<const BoundingSphere> spheres, const Frustum& frustum, bool isNearPlaneIgnored, std::vector<std::uint8_t>& outVisible) {
        outVisible.resize(spheres.size());
        std::uint32_t visibleCount = 0;
        for (std::size_t object = 0; object < spheres.size(); ++object) {
            const bool isVisible = isNearPlaneIgnored ? frustum.IntersectsIgnoringNearPlane(spheres[object]) : frustum.Intersects(spheres[object]);
            outVisible[object] = isVisible ? 1 : 0;
            visibleCount += isVisible ? 1u : 0u;
        }
        return visibleCount;
    }
} // namespace Engine
