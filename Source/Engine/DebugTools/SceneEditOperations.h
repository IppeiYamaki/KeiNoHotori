#pragma once

#if ENGINE_DEBUG_TOOLS
#include <array>
#include <cstdint>
#include <optional>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "Engine/Utility/Json.h"

#include "Engine/Scene/GameObjectHandle.h"
#include "Engine/Utility/DebugLanguage.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class Component;
    class EditorCommandHistory;
    class GameObject;
    class Scene;

    /// @brief エディターで作る物の種類（メニューの帯の「GameObject」と、階層の右クリックの「作る」。エンジン化の E3 ①）。
    enum class CreateObjectKind : std::uint8_t {
        Empty,            ///< 空の物
        Cube,             ///< 立方体（MeshRenderer、builtin:cube、Lit の Material）
        Sphere,           ///< 球
        Cylinder,         ///< 円柱
        Plane,            ///< 平面
        Capsule,          ///< カプセル
        DirectionalLight, ///< 平行光
        PointLight,       ///< 点光源
        SpotLight,        ///< スポット
        Camera,           ///< カメラ
    };

    /// @brief メニューに並べる順。
    inline constexpr std::array<CreateObjectKind, 10> kCreateObjectKinds{ CreateObjectKind::Empty, CreateObjectKind::Cube, CreateObjectKind::Sphere,
        CreateObjectKind::Cylinder, CreateObjectKind::Plane, CreateObjectKind::Capsule, CreateObjectKind::DirectionalLight, CreateObjectKind::PointLight,
        CreateObjectKind::SpotLight, CreateObjectKind::Camera };

    /// @brief 作る物の、メニューの名前（FW12-DBG-002 の形。"<日本語>###<英語>"）。
    [[nodiscard]] const char* GetCreateObjectLabel(CreateObjectKind kind, DebugLanguage language);

    /// @brief 作る物が、メニューのどの下のメニューに入るか（0: 直に並べる、1: 基本形 ▸、2: 光 ▸）。
    [[nodiscard]] int GetCreateObjectGroup(CreateObjectKind kind);

    /// @brief object が、プレハブを置いた物の中の物か（根は含まない）。中の物は、消す・複製・子を作るができない（「プレハブを外す」の後にする。問 6 の A）。
    [[nodiscard]] bool IsInsidePrefabInstance(const GameObject& object);

    /// @brief object がプレハブを置いた物の根か。
    [[nodiscard]] bool IsPrefabInstanceRoot(const GameObject& object);

    //============================================================
    // 操作（どれも、して、元に戻すの列に積む。エンジン化の E3 ①）
    //============================================================

    /// @brief 物を作る。parent があればその子にして親の原点に、無ければ根にして worldPosition に置く（問 11 の A）。
    /// @return 作った物（選ぶ）
    GameObjectHandle CreateSceneObject(Scene& scene, EditorCommandHistory& history, CreateObjectKind kind, GameObject* parent, const Vector3& worldPosition);

    /// @brief 物と子孫を消す（元に戻すと、同じ ID・同じ親・同じ並びで作り直し、消した物を指していたほかの物の欄も指し直す。問 5 の A）。
    /// @return 消したら true（破棄の予約が済んだ物と、プレハブの中の物は消さずに Warn）
    bool DeleteSceneObject(Scene& scene, EditorCommandHistory& history, GameObject& object);

    /// @brief 物と子孫を複製し、同じ親の、元のすぐ後に置く。名前は「<元の名前> (<番号>)」（問 9 の A）。
    /// @return 複製した物（選ぶ）。プレハブの中の物は複製せずに空
    GameObjectHandle DuplicateSceneObject(Scene& scene, EditorCommandHistory& history, GameObject& object);

    /// @brief 物の名前を変える（同じ名前なら何もしない）。
    void RenameSceneObject(Scene& scene, EditorCommandHistory& history, GameObject& object, std::string name);

    /// @brief 作った直後の物の名前を変える（C1。作った直後の名前の欄から）。元に戻すの列の数が、作った直後と同じ（間に別の命令が無い）なら、
    ///        「作る」と「名前を変える」を「作る（<新しい名前>）」の 1 つの命令にまとめる（元に戻す 1 回で消える。問 2 の A）。数が違うか、最後の命令が
    ///        この物の「作る（<今の名前>）」でなければ RenameSceneObject と同じ。
    /// @param undoCountAfterCreate 作った直後の、元に戻すの列の数（EditorCommandHistory::GetUndoCount）
    /// @return 名前を変えたか（同じ名前と、消す途中の物は変えない）
    bool RenameCreatedSceneObject(Scene& scene, EditorCommandHistory& history, GameObject& object, std::string name, std::size_t undoCountAfterCreate);

    /// @brief プレハブを置いた物を、普通の物にする（「プレハブを外す」。今の値のまま。問 6 の A）。
    /// @return 外した後の根（選ぶ）。根でなければ空
    GameObjectHandle UnpackPrefabInstance(Scene& scene, EditorCommandHistory& history, GameObject& root);

    /// @brief object の Component を足す・外す・動かすができるか（プレハブを置いた物の根と中の物はできない。「プレハブを外す」の後にする。エンジン化の E3 ③）。
    [[nodiscard]] bool CanEditComponents(const GameObject& object);

    /// @brief Component を名前から足す（最後に付く。その場で OnAwake）。
    /// @return 足した Component（足せなければ nullptr）
    Component* AddSceneComponent(Scene& scene, EditorCommandHistory& history, GameObject& object, std::string_view typeName);

    /// @brief Component を外す（元に戻すと、同じ型・同じ並びの所に、同じ値で足し直す）。
    /// @return 外したら true
    bool RemoveSceneComponent(Scene& scene, EditorCommandHistory& history, Component& component);

    /// @brief Component を、並び（GetComponents の順）の index 番目に動かす（インスペクターの「上へ」「下へ」）。
    /// @return 動かしたら true
    bool MoveSceneComponent(Scene& scene, EditorCommandHistory& history, Component& component, std::size_t index);

    /// @brief 物を newParent の子にする（nullptr なら根）。世界の位置・回転・大きさは保つ（Unity と同じ。エンジン化の E3 ④）。
    /// @param siblingIndex 新しい親の子の中の番号（無ければ最後。根に置くときは使わない。根の並びは作った順のまま）
    /// @return 変えたら true（自分か子孫の下、プレハブを置いた物の中へ・中からは動かさずに Warn）
    bool ReparentSceneObject(Scene& scene, EditorCommandHistory& history, GameObject& object, GameObject* newParent, std::optional<std::size_t> siblingIndex);

    /// @brief ほかの所で作った物の木（プレハブを置く、形を置く）を、元に戻すの列に「作る」として積む（エンジン化の E3 ⑤）。
    void PushCreatedObject(Scene& scene, EditorCommandHistory& history, GameObject& root, std::string label, std::string labelEnglish);

    /// @brief 写した物の木（WriteObjectTreeJson の JSON）を、新しい ID で貼る（parent の子の siblingIndex 番目に。parent が nullptr なら根）。
    /// @return 貼った物（選ぶ）。プレハブの中には貼らない
    GameObjectHandle PasteObjectTree(Scene& scene, EditorCommandHistory& history, const JsonValue& tree, GameObject* parent, std::optional<std::size_t> siblingIndex);

    /// @brief 選んだ物のうち、祖先が選ばれていない物だけを残す（子は親と一緒に動くので、二重に消したり写したりしない）。並びは元のまま。
    [[nodiscard]] std::vector<GameObject*> FilterTopMostObjects(const std::vector<GameObject*>& objects);

    /// @brief 複製の名前（「Cube」→「Cube (1)」、「Cube (1)」→「Cube (2)」。兄弟に同じ名前があれば番号を進める）。
    [[nodiscard]] std::string MakeDuplicateName(const GameObject& source);
} // namespace Engine
#endif
