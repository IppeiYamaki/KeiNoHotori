#pragma once

#if ENGINE_DEBUG_TOOLS
#include <cstddef>
#include <deque>
#include <functional>
#include <string>

#include "Engine/Scene/GameObjectHandle.h"
#include "Engine/Utility/DebugLanguage.h"

namespace Engine {
    class Scene;

    /// @brief エディターの命令 1 つ（元に戻すと、やり直す。エンジン化の E3）。
    /// @note  命令は物を生ポインタで指さず、物の ID で指す（作り直しても、ずれない。問 2 の A）。関数は、選ぶ物（無ければ空）を返す。
    struct EditorCommand final {
        std::string m_label;        ///< 日本語の名前（「編集 > 元に戻す（<名前>）」）
        std::string m_labelEnglish; ///< 英語の名前
        std::function<GameObjectHandle(Scene&)> m_undo; ///< 元に戻す
        std::function<GameObjectHandle(Scene&)> m_redo; ///< やり直す
    };

    /// @brief 元に戻すの列（Ctrl+Z / Ctrl+Y。エンジン化の E3。問 2〜4 の A）。Application が持つ。
    /// @note  長さは kMaxCommands まで（古い物から捨てる）。場面の切り替えと ▷・□ で空にする（Application が Clear を呼ぶ）。保存では空にしない。
    ///        命令は、した後に Push する（Push は、やり直すの列を捨てる）。
    class EditorCommandHistory final {
    public:
        static constexpr std::size_t kMaxCommands = 100; ///< 覚える命令の数

        /// @brief した命令を積む（やり直すの列は捨てる）。
        void Push(EditorCommand command);

        /// @brief 1 つ元に戻す。
        /// @return 選ぶ物（戻す命令が無いか、選ぶ物が無ければ空）
        GameObjectHandle Undo(Scene& scene);

        /// @brief 1 つやり直す。
        GameObjectHandle Redo(Scene& scene);

        void Clear();

        /// @brief 最後に積んだ count 個の命令を、1 つの命令にまとめる（複数選びの操作。元に戻すは後ろから、やり直すは前から。エンジン化の E3 ⑤）。
        void MergeLast(std::size_t count, std::string label, std::string labelEnglish);

        [[nodiscard]] bool CanUndo() const { return !m_undo.empty(); }
        [[nodiscard]] bool CanRedo() const { return !m_redo.empty(); }

        /// @brief 次に元に戻す命令の名前（無ければ空）。
        [[nodiscard]] std::string GetUndoLabel(DebugLanguage language) const;
        [[nodiscard]] std::string GetRedoLabel(DebugLanguage language) const;

        /// @brief 元に戻すの列の命令の数（試し用）。
        [[nodiscard]] std::size_t GetUndoCount() const { return m_undo.size(); }

    private:
        std::deque<EditorCommand> m_undo; ///< 元に戻す列（後ろが新しい）
        std::deque<EditorCommand> m_redo; ///< やり直す列（後ろが次にやり直す物）
    };
} // namespace Engine
#endif
