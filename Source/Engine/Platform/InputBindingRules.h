#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Engine/Platform/InputActions.h"

namespace Engine {
    /// @brief InputBindingRules に渡す、ゲームの操作の決まり（操作の名前は、InputActions に登録した名前）。
    /// @note  既定は「替えてよく、保存する」。替えない操作だけを m_fixedActions に並べる（「画面に行が無い = 替えない・保存しない」ではない）。
    struct InputBindingRulesDesc final {
        std::vector<std::string> m_fixedActions;        ///< 替えず、保存しない操作（画面の部品を押す左ボタンなど）
        std::vector<std::string> m_keyboardOnlyActions; ///< マウスのボタンを付けない操作（場面を替える操作など）

        /// @brief 画面に行が無い操作（開発の道具のキーなど）。重なりの印（InputBindingRules::HasOverlap）だけで、調べる側にも相手にも数えない。
        ///        替えてよいか・保存と読み込み・CheckNew と IsOptionsValid の「使っている」は、ここに並べても変わらない。
        std::vector<std::string> m_unlistedActions;

        /// @brief 重なりの印を出さない操作の組（2 つの名前の順は問わない）。オプションを開く操作との重なりを断る決まりは、ここに並べても変わらない。
        std::vector<std::pair<std::string, std::string>> m_allowedOverlaps;

        /// @brief オプションを開く操作。守り（必ず 1 本残す、ほかの操作と重ねない、マウスのボタンと Alt を付けない）を使うなら、m_backAction と一緒に渡す
        ///        （両方とも空なら、守りも Esc の決まりも使わない）。登録する既定は、Esc だけにする。
        std::string m_optionsAction;

        /// @brief 画面を 1 つ戻る操作。Esc に登録し、m_fixedActions にも並べる（替えず、保存しない）。オプションを開く操作と Esc を分け合ってよい。
        std::string m_backAction;
    };

    /// @brief 割り当てを断る理由（画面が、遊ぶ人に見せる字を選ぶ）。
    enum class InputBindingRefusal : std::uint8_t {
        None,           ///< 断らない
        NotRebindable,  ///< 替えない操作、無効の持ち手、割り当てられない物（マウスの動き、ホイール、スティック、名前の無いキーなど）
        Gamepad,        ///< パッドのボタン
        Alt,            ///< Alt（Alt+Tab や Alt+Enter の押し始めなので、使わない）
        MouseButton,    ///< この操作には、マウスのボタンを付けない
        EscapeReserved, ///< Esc は、画面を戻る操作とオプションを開く操作だけに使う
        UsedByAction,   ///< オプションを開く操作に、ほかの操作が使っている物を付けようとした
        UsedByOptions,  ///< ほかの操作に、オプションを開く操作が使っている物を付けようとした
        LastBinding,    ///< 最後の 1 本なので、消さない
    };

    /// @brief 操作の割り当てを替えるときの決まり（何を替えてよいか、何を断るか、オプションを開く操作が使えるか）。値は持たず、InputActions を読むだけ。
    /// @note  「前の保存で読んでよいか」は IsSavedBindingAllowed、「新しく割り当ててよいか」は CheckNew で見る（別の物。前の保存にある Alt は読むが、
    ///        新しくは付けない、など。前の保存を今までどおり読むため）。組の有効・無効によらず、全部の操作を調べる。
    ///        割り当てを聞くための空の割り当て（キーの 0）は、使っている物に数えない。
    class InputBindingRules final {
    public:
        explicit InputBindingRules(InputBindingRulesDesc desc);

        /// @brief 替えて、保存してよい操作か（m_fixedActions と m_backAction のほかは true。登録してあるかは見ない）。
        [[nodiscard]] bool IsRebindable(std::string_view action) const;

        /// @brief オプションを開く操作の名前（守りを使わなければ空）。
        [[nodiscard]] std::string_view GetOptionsAction() const { return m_desc.m_optionsAction; }

        /// @brief 前の保存にあった割り当てを、読んでよいか（キーだけの操作の、マウスのボタンだけを断る）。新しく付けてよいかは CheckNew で見る。
        /// @param action  操作の名前
        /// @param binding 保存にあった割り当て
        [[nodiscard]] bool IsSavedBindingAllowed(std::string_view action, const InputBinding& binding) const;

        /// @brief 割り当てを、この操作に新しく付けてよいか。前の保存を読むときには使わない（IsSavedBindingAllowed で見る）。
        /// @param actions 今の割り当て（この操作の中の重なりは見ないので、binding を入れた後に調べてもよい）
        /// @param action  付ける操作
        /// @param binding 付ける割り当て
        /// @return 断る理由（付けてよければ None）
        [[nodiscard]] InputBindingRefusal CheckNew(const InputActions& actions, InputActionId action, const InputBinding& binding) const;

        /// @brief 重なりの印を出すか（同じキーかマウスのボタンを、画面に行のあるほかの割り当ても使っているか。断るかは CheckNew で見る）。
        /// @param bindingIndex 調べる割り当ての番号（範囲の外なら false）
        /// @note  数えない物: 替えない操作と m_unlistedActions（調べる側でも相手でも）、m_allowedOverlaps の組、聞くための空の割り当て、
        ///        同じ操作の同じ向き（InputAxisPart）の割り当て（1 つの行の主と副）。同じ操作でも、向きが違えば数える。
        ///        操作のどの向きに行があるかは知らないので、行の無い向きに割り当てがあれば（手で直した保存など）、それも数える。
        [[nodiscard]] bool HasOverlap(const InputActions& actions, InputActionId action, std::size_t bindingIndex) const;

        /// @brief 替えてよい操作（オプションを開く操作を除く）に、Esc が割り当てられているか（m_backAction が空なら、いつも false）。
        [[nodiscard]] bool UsesReservedEscape(const InputActions& actions, InputActionId action) const;

        /// @brief オプションを開く操作を、キーで使えるか（キーが 1 本以上あり、マウスのボタンと Alt と名前の無いキーが無く、どのキーもほかの操作と
        ///        重ならない。画面を戻る操作の Esc とは重なってよい。守りを使わなければ、いつも true）。
        [[nodiscard]] bool IsOptionsValid(const InputActions& actions) const;

        /// @brief 登録した割り当てを、オプションを開く操作の守りの既定にしてよいか（InputBindingStore::CaptureDefaults が呼ぶ。合わない物は、どれも Error に出す）。
        /// @return m_optionsAction と m_backAction が両方とも空なら（守りを使わない）true。そうでなければ、次の全部がそろうとき true
        ///         - 両方を渡し、名前が違い、どちらの操作も登録してある。
        ///         - オプションを開く操作は、m_fixedActions に無く、キーは Esc の 1 本だけで、マウスのボタンが無い（パッドなどと、聞くための空の割り当ては見ない）。
        ///         - 画面を戻る操作は、m_fixedActions にあり、Esc がある。
        ///         - ほかの操作（替えない操作、行の無い操作、無効の組の操作も）は、Esc を使わない。
        /// @note  true なら、Esc を使うほかの操作を既定に戻し、その後にオプションを開く操作を既定に戻す順で、守りに合う形に戻せる。
        ///        これは、調べた後に操作の登録と既定と決まりを変えず、替えない操作の割り当ても変えないときだけ
        ///        （InputActions を直に変えた後は、戻せないことがある）。
        [[nodiscard]] bool AreDefaultsValid(const InputActions& actions) const;

    private:
        /// @brief 重なりの印を出す行がある操作か（替えない操作と m_unlistedActions のほか）。
        [[nodiscard]] bool HasRow(std::string_view action) const;

        /// @brief action のほかに、binding と同じ物を使う操作があるか（オプションを開く操作を調べるとき。画面を戻る操作の Esc は数えない）。
        [[nodiscard]] bool IsUsedByAnotherAction(const InputActions& actions, InputActionId action, const InputBinding& binding) const;

        InputBindingRulesDesc m_desc;
    };
} // namespace Engine
