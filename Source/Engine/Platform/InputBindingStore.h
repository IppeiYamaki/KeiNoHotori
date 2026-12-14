#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "Engine/Platform/InputActions.h"
#include "Engine/Utility/Json.h"

namespace Engine {
    class InputBindingRules;
    class SaveStore;

    /// @brief InputBindingStore::Load の結果。
    enum class InputBindingLoadResult : std::uint8_t {
        NoFile,       ///< ファイルが無いので、既定のまま
        Loaded,       ///< 読めた（捨てた値は無い。本体の代わりに .bak を読んだときも入る）
        Repaired,     ///< 読めたが、使えない値を捨てたか、既定に戻した（理由は Warn）
        UsedDefaults, ///< 読めないので、全部を既定にした（CaptureDefaults の前に呼んだときは、何も変えない）
    };

    /// @brief 替えてよい操作の割り当て（キーとマウスのボタン）を、利用者のフォルダの input_bindings.json に書く・読む・既定に戻す。
    /// @note  使う順は、操作の登録 → CaptureDefaults → Load（1 回ずつ）。替えた後と、終わるときに TrySave を呼ぶ。主のスレッドからだけ使う。
    ///        借りている物（InputActions、SaveStore、InputBindingRules）より先に壊す。割り当てを聞いている間（ListenForNextBinding）は、聞くのをやめてから
    ///        Load・TrySave・ResetToDefaults を呼ぶ。
    ///        形: { "actions": [ { "name": "Move", "bindings": [ { "source": "key", "code": "W", "part": "positiveY", "scale": 1, "pad": 255 } ] } ] }
    ///        （SaveStore の包みの data。版は 1。キーとボタンの名前は InputNames と同じ）。
    ///        - 書くのは、替えてよい操作の、名前のあるキーとマウスのボタンだけ。ほかの割り当て（パッド、マウスの動き、ホイール）は、起動した版の既定を使う
    ///          （動いている間は残す。ファイルにあっても使わず、次の保存で無くなる）。
    ///        - 登録の無い操作の記録は、JSON の読み手が返した値のまま持ち、次の保存で、知っている操作の後ろに元の順で書き戻す（同じ名前の記録も全部。
    ///          中は調べない。既定に戻しても残す）。空白や数の書き方は変わることがあり、2^53 を超える数と、同じ鍵の前の値は残らない。
    ///          読んだ後に登録され、保存で書くようになった操作の分は、書き戻すのをやめる（保存が成功した後に手放す）。
    ///        - 使えない値を捨てるときは、SaveStore::MarkUnreadable を呼ぶ。次の保存は、本体を .broken に写してから置き換える（.broken は 1 つだけで、次に
    ///          写すときに替わる。.bak は前のまま）。保存が成功するまで本体は変わらないが、最後の置き換えだけに失敗したときは、.broken（ふつうの
    ///          保存なら .bak）が先に替わっていることがある。
    ///          .bak から読み、その中の値も捨てたときは、2 回目の保存の後、その値は .bak にも .broken にも残らない（.broken に退くのは、読めなかった本体）。
    ///          知っている操作の記録や data の余分な鍵と、パッドなどの割り当ては、これを呼ばずに、次の保存で無くなる。
    class InputBindingStore final {
    public:
        static constexpr std::string_view kFileName = "input_bindings"; ///< ファイルの名前（input_bindings.json）
        static constexpr std::string_view kFormat = "input_bindings";   ///< 形式の名前
        static constexpr int kVersion = 1;                              ///< 版（上げると、前の版のゲームでは全部の割り当てが既定になる）

        /// @param actions   読んで替える操作（借用）
        /// @param saveStore 読み書きする所（借用）
        /// @param rules     決まり（借用）
        InputBindingStore(InputActions& actions, SaveStore& saveStore, const InputBindingRules& rules);
        InputBindingStore(const InputBindingStore&) = delete;
        InputBindingStore& operator=(const InputBindingStore&) = delete;

        /// @brief 今の割り当てを、替えてよい操作の既定として覚える（全部の操作の登録の後、Load の前に 1 回）。
        /// @note  既定が決まりに合わなければ（InputBindingRules::AreDefaultsValid が false。どれが合わないかも Error に出る）、Error を出してアサートする。
        ///        そのまま続けると、直しても合わないことがあり、オプションを開く操作の守りは効かない。合っていても、この後に操作の登録・既定・決まりか、
        ///        替えない操作の割り当てを変えると、直せないことがある。
        void CaptureDefaults();

        /// @brief 割り当てを既定に戻してから、ファイルを読んで当てる。
        /// @note  もう一度呼ぶと、保存していない割り当てと、前に読んだ登録の無い操作の記録は消える（ファイルの物に入れ替わる）。前の Load が
        ///        MarkUnreadable で付けた印は、SaveStore に残る。
        ///        読めない割り当てが 1 本でもある操作は、その操作の記録ごと使わない。同じ操作の記録が 2 つ以上あれば、後の使える物を使う。
        ///        全部を当てた後に、Esc の決まりに合わない操作 → オプションを開く操作の順に調べ、合わない操作だけを既定に戻す（守りを使うときだけ）。
        ///        CaptureDefaults の前に呼ぶと、Error を出してアサートし、何も変えない（読んだことにしない）。
        InputBindingLoadResult Load();

        /// @brief 今の割り当てを書く。
        /// @return 書けたら true。Load の前なら、Error を出して false（アサートせず、ファイルも変えない。読んでいない保存を、既定で消さないため）。
        ///         書けなければ SaveStore が Error を出し、今の割り当てと、持っている記録はそのまま残る
        /// @note  書く前に、Load と同じ順で決まりを調べ、合わない操作を既定に戻す（書けなくても戻したまま）。登録した既定が決まりに合わず、
        ///        戻しても直らないときは、ほかの割り当てを失わないように、Error を出してそのまま書く。
        [[nodiscard]] bool TrySave();

        /// @brief 替えてよい操作の割り当てを、全部既定に戻す（パッドなども。ファイルは変えず、登録の無い操作の記録は残す）。
        /// @note  CaptureDefaults の前に呼ぶと、Error を出してアサートし、何も変えない。
        void ResetToDefaults();

    private:
        /// @brief 1 つの操作の既定。
        struct DefaultBindings final {
            std::string m_action;
            std::vector<InputBinding> m_bindings;
        };

        /// @brief 1 つの操作を既定に戻す。
        /// @return 割り当てが変わったら true（既定を覚えていない操作なら、何もせず false）
        bool RestoreDefault(InputActionId action);

        /// @brief 決まりに合わない操作を、既定に戻す（Esc の決まり → オプションを開く操作の順に 1 回ずつ）。
        /// @return 割り当てが変わったら true
        bool Repair();

        /// @brief 記録を 1 つずつ当てる（登録の無い操作の記録は、持っておく）。
        /// @return 捨てた値があれば true
        bool ApplyRecords(const JsonArray& records);

        InputActions* m_actions = nullptr;          ///< 借用
        SaveStore* m_saveStore = nullptr;           ///< 借用
        const InputBindingRules* m_rules = nullptr; ///< 借用
        std::vector<DefaultBindings> m_defaults;    ///< 替えてよい操作の既定
        JsonArray m_unknownRecords;                 ///< 登録の無い操作の記録（元の順。次の保存で書き戻す）
        bool m_hasDefaults = false;                 ///< CaptureDefaults を呼んだか
        bool m_isLoaded = false;                    ///< 既定を覚えた後に Load を呼んだか（呼ぶまで書かない）
    };
} // namespace Engine
