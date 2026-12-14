#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "Engine/Platform/InputActions.h"
#include "Engine/Platform/InputBindingRules.h"

namespace Engine {
    /// @brief 割り当てを聞き終えた結果（InputRebinder::Update が返す）。
    struct InputRebindResult final {
        enum class Kind : std::uint8_t {
            Accepted,  ///< 割り当てた
            Cancelled, ///< やめた（前の割り当てと同じ物を押した、ほかの人が割り当てを替えたので札に触らなかった、も入る）
            Refused,   ///< 断って、前の割り当てに戻した（足した札なら消した）
        };

        Kind m_kind = Kind::Cancelled;
        InputBindingRefusal m_refusal = InputBindingRefusal::None; ///< 断った理由（Refused のときだけ）
    };

    /// @brief キーの割り当ての画面の手順（次に押した物を割り当てる、断って戻す、消す）。画面の Component が持ち、毎フレーム Update を呼ぶ。
    /// @note  行は、操作と向き（InputAxisPart）の組。札は、その行のキーかマウスのボタンの割り当てで、番号は GetSlots の並び（0 が主、1 が副）。
    ///        - 1 つの InputActions に、同時に使う InputRebinder は 1 つまで。借りている物（InputActions、InputBindingRules）より先に壊す
    ///          （壊すときに Cancel するので、先に InputActions を壊さない）。主のスレッドからだけ使う。
    ///        - 聞いている間（IsListening）は、Cancel してから InputBindingStore の Load・TrySave・ResetToDefaults を呼び、割り当てを直に替えない。
    ///        - Update は、InputActions::Update の後に毎フレーム呼ぶ。InputActions は、断る物も先に割り当てへ入れ、Update がそれを調べて戻す。
    ///          画面の Update が動かない間（⏸、無効の Component など）は、断る物が入ったままになる。
    ///        受け取ったとみなすのは、操作の割り当ての数と、札の部分と倍率が変わらず、札の元（キーかボタンなど）かコードだけが変わったとき。
    ///        札を戻す・消すのも、数と部分と倍率が変わっていないときだけで、変わっていれば触らない（足した空の札が残ることがある。空の札は、保存されず、
    ///        使えるキーにも数えない）。
    ///        **見分けられない場合:** InputActions の待ちには、だれの物かの印が無い。エディターの「プロジェクトの設定」などが、聞いている間に
    ///        別の待ちを始めると、こちらの待ちは無くなるが、それを見分けられない。
    ///        - 受け取って札が変わった後に始まった別の待ちは、見分けて止めない。札が変わる前（前と同じ物を押して、変わらないときも）の
    ///          Cancel は、別の待ちも止める。
    ///        - 別の待ちなどが、同じ札の元かコードだけを替えると、こちらが受け取った物として調べる（断るときと Cancel では、前の値に戻す）。
    ///        - 別の待ちが続く間は、こちらも聞いたままになる（別の待ちが終わるか、Cancel するまで）。
    ///        - 割り当てを直に替えて、数・部分・倍率が同じまま、並びか、札と同じ番号の割り当てが替わると、受け取ったとみなすことがある。断るときと
    ///          Cancel では、ほかの人の値を前の値で上書きしたり、足した札でない物を消したりすることがある。聞いている間は、割り当てを直に替えない。
    class InputRebinder final {
    public:
        /// @param actions 替える操作（借用）
        /// @param rules   決まり（借用）
        InputRebinder(InputActions& actions, const InputBindingRules& rules);
        ~InputRebinder(); ///< Cancel を呼ぶ
        InputRebinder(const InputRebinder&) = delete;
        InputRebinder& operator=(const InputRebinder&) = delete;

        /// @brief 行の札の、操作の割り当ての番号を、並びの順に返す（空の札も入る。無効の持ち手なら空）。
        [[nodiscard]] std::vector<std::size_t> GetSlots(InputActionId action, InputAxisPart part) const;

        /// @brief 次に押した物を、札に割り当てる（聞き始める）。ふつうの操作は Esc でやめる。オプションを開く操作は、Esc も割り当てられ、
        ///        マウスのどのボタンでもやめる。
        /// @param slot 札の番号。札の数と同じなら、操作の割り当ての最後に空の札を足して聞く（やめるか断ると消す）。
        ///             札の数より大きければ false（空の副の札などは、札の数を渡す）
        /// @return 聞き始めたら true。操作か番号が使えない、替えない操作、聞いている間（結果を Update で返す前と、別の待ちも）は、何も変えずに false
        [[nodiscard]] bool TryBegin(InputActionId action, InputAxisPart part, std::size_t slot);

        /// @brief 聞いた結果を調べる。受け取った物は InputBindingRules::CheckNew で調べ、断るなら前の割り当てに戻す（足した札なら消す。
        ///        戻せないことや、ほかの人の値に触ることもある（クラスの説明の「見分けられない場合」））。
        /// @return 聞き終わったときに 1 回だけ結果（聞いていないときと、まだのときは std::nullopt）
        [[nodiscard]] std::optional<InputRebindResult> Update();

        /// @brief 聞くのをやめ、前の割り当てに戻す（足した札なら消す。聞いていなければ何もしない）。
        /// @note  受け取っていても、Update が調べる前なら、断らない物でも前に戻す。Update が Accepted を返した後なら、戻さない。
        ///        別の待ちを止めることや、戻せないこと、ほかの人の値に触ることもある（クラスの説明の「見分けられない場合」）。
        void Cancel();

        /// @brief 聞いているか（TryBegin から、Update が結果を返すか Cancel するまで）。
        [[nodiscard]] bool IsListening() const { return m_listening.has_value(); }

        /// @brief 札の割り当てを 1 本消す（ほかの割り当ての並びと値は変えない）。
        /// @return 消したら None。行の最後の 1 本なら LastBinding。操作か札が無い、替えない操作、今は替えられない（聞いている間（結果を Update で
        ///         返す前と、別の待ちも））なら NotRebindable。None のほかは、何も変えない
        /// @note  最後の 1 本は、行（操作と向き）ごとに数え、ほかの向きでは補わない。ふつうの操作は、名前のあるキーとマウスのボタンを数える
        ///        （前の保存にある Alt も 1 本）。オプションを開く操作は、CheckNew で断らない物だけを数える。
        ///        数えない物（空の札、オプションの行のマウスのボタン・Alt・ほかの操作と重なったキー）は、いつでも消せる。
        ///        使えるキーが初めから無い行では、消しても守りは戻らない（直すのは、InputBindingStore の Load か TrySave）。
        [[nodiscard]] InputBindingRefusal TryRemove(InputActionId action, InputAxisPart part, std::size_t slot);

    private:
        /// @brief 聞いている札。
        struct Listening final {
            InputActionId m_action;
            std::size_t m_index = 0; ///< 操作の割り当ての番号
            std::size_t m_count = 0; ///< 聞き始めたときの、操作の割り当ての数（足した札も入る）
            InputBinding m_original; ///< 聞き始めたときの札（足した札なら、空の割り当て）
            bool m_isAdded = false;  ///< 聞くために足した札か
        };

        /// @brief 登録があり、替えてよい操作か。
        [[nodiscard]] bool IsRebindable(InputActionId action) const;

        /// @brief オプションを開く操作か（守りを使わなければ false）。
        [[nodiscard]] bool IsOptions(InputActionId action) const;

        /// @brief 最後の 1 本の数に入れる割り当てか。
        [[nodiscard]] bool IsUsable(InputActionId action, const InputBinding& binding) const;

        /// @brief 札が、聞き始めたときの場所にあるとみなせるか（割り当ての数と、札の部分と倍率が変わっていない）。
        [[nodiscard]] bool IsInPlace(const Listening& listening) const;

        /// @brief 札が受け取ったとみなせるか（場所が同じで、元かコードが変わった）。
        [[nodiscard]] bool IsTaken(const Listening& listening) const;

        /// @brief 聞き終える（判断して、要れば札を戻す）。
        /// @param canAccept 受け取った物を調べて割り当てるか（false なら、いつも戻す）
        InputRebindResult Finish(bool canAccept);

        /// @brief 操作の割り当てを番号で 1 本消す（並びを保つ）。
        void Erase(InputActionId action, std::size_t index);

        InputActions* m_actions = nullptr;          ///< 借用
        const InputBindingRules* m_rules = nullptr; ///< 借用
        std::optional<Listening> m_listening;
    };
} // namespace Engine
