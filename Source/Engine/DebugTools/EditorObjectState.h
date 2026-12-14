#pragma once

#if ENGINE_DEBUG_TOOLS
#include <memory>
#include <string>
#include <vector>

#include "Engine/Scene/ObjectId.h"
#include "Engine/Utility/Json.h"

namespace Engine {
    class Component;
    class EditorCommandHistory;
    class GameObject;
    class Scene;

    /// @brief 物 1 つの値の写し（有効、Transform、Component ごとの有効と欄。エンジン化の E3 ②。元に戻すの欄の変更。問 2 の A）。
    /// @note  資産の欄は、写しが資産を持つ（"#u<番号>"。Scene の中の Material の共有を崩さない）。物の欄は物の ID。名前と子は写さない（名前は名前を変える命令）。
    struct EditorObjectState final {
        ObjectId m_objectId;  ///< 物の ID
        JsonValue m_json;     ///< 値（{ "active", "transform", "components": [ { "type", "index", "enabled", "fields" } ] }）
        std::shared_ptr<std::vector<std::shared_ptr<const void>>> m_assets; ///< 欄が指す資産（"#u<番号>" の番号で引く）
    };

    /// @brief Component 1 つの値の写し（型の名前、有効、欄。外した Component を元に戻す。エンジン化の E3 ③）。
    struct EditorComponentState final {
        std::string m_type;     ///< 型の名前
        bool m_isEnabled = true;
        JsonValue m_fields;     ///< 欄（資産は "#u<番号>"、物は ID）
        std::shared_ptr<std::vector<std::shared_ptr<const void>>> m_assets; ///< 欄が指す資産
    };

    /// @brief Component の今の値を写す。
    [[nodiscard]] EditorComponentState CaptureComponentState(const Component& component);

    /// @brief 写した値を component に入れる（有効と欄）。
    void ApplyComponentState(Scene& scene, Component& component, const EditorComponentState& state);

    /// @brief 物の今の値を写す。
    [[nodiscard]] EditorObjectState CaptureObjectState(GameObject& object);

    /// @brief 写した値を、同じ ID の物へ戻す（Component は、型の名前と同じ型の何番目かで合わせる。無い Component の値は捨てる）。
    /// @return 戻した物（無ければ nullptr）
    GameObject* ApplyObjectState(Scene& scene, const EditorObjectState& state);

    /// @brief 2 つの写しの値が同じか。
    [[nodiscard]] bool IsSameObjectState(const EditorObjectState& lhs, const EditorObjectState& rhs);

    /// @brief 値の変更を、元に戻すの列に積む（before と after が同じなら積まない）。
    /// @param label        日本語の名前（「値を変える（<物の名前>）」など）
    /// @param labelEnglish 英語の名前
    void PushObjectStateChange(EditorCommandHistory& history, EditorObjectState before, EditorObjectState after, std::string label, std::string labelEnglish);
} // namespace Engine
#endif
