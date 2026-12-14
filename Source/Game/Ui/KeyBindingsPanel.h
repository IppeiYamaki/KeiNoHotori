#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "Engine/Platform/InputActions.h"
#include "Engine/Platform/InputBindingRules.h"
#include "Engine/Platform/InputRebinder.h"
#include "Engine/Scene/Component.h"
#include "Engine/Scene/GameObjectHandle.h"

namespace Engine {
    class Font;
    class InputBindingStore;
} // namespace Engine

/// @brief キーの割り当てを替える口（GameMain が持つ物を借りる。SceneFlow::FindKeyBindings で場面に渡す。G01a ④）。
struct KeyBindingAccess final {
    Engine::InputActions* m_actions = nullptr;          ///< 替える操作（Application の物。Component の GetInputActions は const なので、ここから借りる）
    const Engine::InputBindingRules* m_rules = nullptr; ///< 決まり（GameInput::MakeBindingRulesDesc）
    Engine::InputBindingStore* m_store = nullptr;       ///< 利用者のフォルダの input_bindings.json（保存と既定に戻す）

    /// @brief 3 つとも渡されているか。
    [[nodiscard]] bool IsReady() const { return m_actions != nullptr && m_rules != nullptr && m_store != nullptr; }
};

/// @brief キーの割り当ての画面（G01a ④。Game00 の KeyBindingsPanel の形を手本に、Engine の InputRebinder と InputBindingStore で作り直した）。
/// @note  OptionsMenu と同じ GameObject に付き、オプションの「キーの割り当て」で開く（OptionsMenu::Setup が付ける）。
///        行は GameInput::GetBindingRows（3 つの頁）。行ごとに主と副の 2 つの札（キーかマウスのボタン）を出し、札を左クリック（MenuClick）すると、次に押した物に
///        替える（ふつうの行は Esc でやめる。オプションの行は Esc も割り当てられ、マウスのボタンでやめる）。札を右クリック（MenuRemove）すると消す
///        （行の最後の 1 本は消さない）。断った時と消さなかった時は、理由を案内の行に出す。ほかの行と重なった割り当ては、行の右に赤で「重なり」と出す。
///        「既定に戻す」で全部を既定にする（確かめは挟まない）。「閉じる」・MenuBack（Esc）・オプションを開く操作で、この画面だけを閉じてオプションに戻る。
///        閉じる時と、開いたまま場面が下りる時に、input_bindings.json へ書く（InputBindingStore::TrySave）。パッドの割り当ては出さず、触らない。
///        開いている間と閉じたフレームは、OptionsMenu がボタンと Esc を読まない（IsBlockingInput）。
class KeyBindingsPanel final : public Engine::Component {
public:
    /// @brief 字体と、割り当てを替える口を渡す（AddComponent の直後に呼ぶ）。画面の物を作る（初めは閉じている）。
    /// @param font   字体（nullptr なら字は出ない。札と開閉は動く）
    /// @param access 割り当てを替える口（IsReady でなければ開かない）
    void Setup(std::shared_ptr<Engine::Font> font, const KeyBindingAccess& access);

    /// @brief 開く（オプションの「キーの割り当て」から。開いたフレームのクリックでは、札を押さない）。
    void Open();

    /// @brief 開いているか。
    [[nodiscard]] bool IsOpen() const { return m_isOpen; }

    /// @brief オプションが操作を読まないか（開いている間と、閉じたフレーム）。
    [[nodiscard]] bool IsBlockingInput() const;

private:
    /// @brief 押せる部品 1 つ（地の四角と字）。
    struct Button final {
        Engine::GameObjectHandle m_image;
        Engine::GameObjectHandle m_text;
    };

    /// @brief 1 行（操作と、その向き）。
    struct Row final {
        std::size_t m_definition = 0;        ///< GameInput::GetBindingRows の番号
        Engine::InputActionId m_action;      ///< 操作
        Engine::GameObjectHandle m_label;    ///< 名前
        std::array<Button, 2> m_slots;       ///< 主と副の札
        Engine::GameObjectHandle m_warning;  ///< 重なりの知らせ
    };

    void OnStart() override;
    void OnDestroy() override;
    void Update(float deltaTime) override;

    /// @brief 閉じる（聞いていればやめ、割り当てを書く）。
    void Close();
    /// @brief 頁を替える。
    void ShowPage(std::size_t page);
    /// @brief 行の札の、操作の割り当ての番号（InputRebinder::GetSlots）。
    [[nodiscard]] std::vector<std::size_t> GetSlots(const Row& row) const;
    /// @brief 部品の上にマウスがいるか（出していない部品は当たらない）。
    [[nodiscard]] bool IsOver(Engine::GameObjectHandle image) const;
    /// @brief 字と色を、今の割り当てに合わせる（重なりも数える）。
    void Refresh();
    /// @brief 画面を出すか消す（行は今の頁だけ出す）。
    void ShowScreen(bool isVisible);

    KeyBindingAccess m_access;
    std::unique_ptr<Engine::InputRebinder> m_rebinder; ///< 聞く手順（借りている InputActions より先に壊す。場面が下りる時）
    Engine::InputActionId m_clickAction;  ///< 操作 MenuClick（左ボタン）
    Engine::InputActionId m_removeAction; ///< 操作 MenuRemove（右ボタン）
    Engine::InputActionId m_backAction;   ///< 操作 MenuBack（Esc）
    Engine::InputActionId m_optionsAction; ///< 操作 Options（既定は Esc。替えてよい）

    std::vector<Engine::GameObjectHandle> m_frameObjects; ///< 幕・板・見出し・案内（開いている間ずっと出す物）
    std::vector<Button> m_tabs;   ///< 頁の札
    std::vector<Row> m_rows;
    Engine::GameObjectHandle m_status; ///< 案内の行
    Button m_resetButton;
    Button m_closeButton;
    std::size_t m_page = 0;
    std::optional<std::size_t> m_listeningRow;  ///< 聞いている行（m_rows の番号）
    std::size_t m_listeningSlot = 0;            ///< 聞いている札（0 が主、1 が副）
    Engine::InputBindingRefusal m_lastRefusal = Engine::InputBindingRefusal::None; ///< 最後に断った理由（次に札を押すまで案内に出す）
    bool m_isOpen = false;
    std::uint64_t m_openedFrame = 0; ///< 開いたフレーム（このフレームのクリックでは押さない）
    std::optional<std::uint64_t> m_closedFrame; ///< 閉じたフレーム
};
