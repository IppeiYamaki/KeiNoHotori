#include "Engine/Scene/GameObjectBounds.h"

#include <algorithm>

#include "Engine/Graphics/Mesh.h"
#include "Engine/Scene/ComponentTypeId.h"
#include "Engine/Scene/Components/MeshRenderer.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Math/FiniteChecks.h"
#include "Engine/Utility/Math/Matrix.h"

namespace Engine {
    bool TryAddMeshWorldBounds(const GameObject& object, MeshWorldBounds& bounds) {
        bool isAdded = false;
        const Matrix& world = object.GetTransform().GetWorldMatrix();
        for (const Component* component : object.GetComponents()) {
            // 型は ComponentTypeId で見る（FW12-ARC-004）。止まっている MeshRenderer は描かれないので入れない
            if (component->GetTypeId() != ComponentTypeId::Get<MeshRenderer>() || !component->IsActiveAndEnabled()) {
                continue;
            }
            // Mesh の無いものと、作る前の Mesh は描かれないので入れない
            const Mesh* mesh = static_cast<const MeshRenderer*>(component)->FindMesh();
            if (mesh == nullptr || mesh->GetVertexCount() == 0) {
                continue;
            }
            // 回した物と、ゆがんだ行列の下の物も囲めるように、箱の 8 隅を写す（写した箱は、元の形より大きくなることがある）
            const Vector3& localMin = mesh->GetLocalBoundsMin();
            const Vector3& localMax = mesh->GetLocalBoundsMax();
            for (int corner = 0; corner < 8; ++corner) {
                const Vector3 localCorner((corner & 1) != 0 ? localMax.x : localMin.x, (corner & 2) != 0 ? localMax.y : localMin.y, (corner & 4) != 0 ? localMax.z : localMin.z);
                const Vector3 point = world.TransformPoint(localCorner);
                if (!IsFinite(point)) {
                    bounds.m_isFinite = false;
                }
                bounds.m_min = Vector3(std::min(bounds.m_min.x, point.x), std::min(bounds.m_min.y, point.y), std::min(bounds.m_min.z, point.z));
                bounds.m_max = Vector3(std::max(bounds.m_max.x, point.x), std::max(bounds.m_max.y, point.y), std::max(bounds.m_max.z, point.z));
            }
            isAdded = true;
        }
        for (const Transform* child : object.GetTransform().GetChildren()) {
            // 子は必ず辿る（|| の右に置くと、前が true のときに辿らない）
            const bool isChildAdded = TryAddMeshWorldBounds(child->GetGameObject(), bounds);
            isAdded = isAdded || isChildAdded;
        }
        return isAdded;
    }

    std::optional<Vector3> TryComputeMeshWorldCenter(const GameObject& object) {
        MeshWorldBounds bounds;
        if (!TryAddMeshWorldBounds(object, bounds) || !bounds.m_isFinite) {
            return std::nullopt;
        }
        const Vector3 center = (bounds.m_min + bounds.m_max) * 0.5f;
        return IsFinite(center) ? std::optional<Vector3>(center) : std::nullopt;
    }
} // namespace Engine
