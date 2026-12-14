#include "Engine/Scene/Reflection/EngineFields.h"

#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Reflection/TypeBuilder.h"
#include "Engine/Scene/Transform.h"

namespace Engine {
    FieldList MakeTransformFields() {
        FieldList list;
        TypeBuilder<Transform> t(list);
        ENGINE_PROPERTY(t, "position", GetLocalPosition, SetLocalPosition).Label("位置", "Position").Speed(0.01f);
        ENGINE_PROPERTY(t, "rotation", GetLocalRotation, SetLocalRotation).Label("回転", "Rotation");
        ENGINE_PROPERTY(t, "scale", GetLocalScale, SetLocalScale).Label("大きさ", "Scale").Speed(0.01f);
        return list;
    }

    FieldList MakeGameObjectFields() {
        FieldList list;
        TypeBuilder<GameObject> t(list);
        ENGINE_PROPERTY(t, "name", GetName, SetName).Label("名前", "Name");
        ENGINE_PROPERTY(t, "active", IsActive, SetActive).Label("有効", "Active");
        return list;
    }
} // namespace Engine
