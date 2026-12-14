#include "Engine/DebugTools/EditorCommands.h"

#if ENGINE_DEBUG_TOOLS

#include <memory>
#include <utility>
#include <vector>

namespace Engine {
    void EditorCommandHistory::Push(EditorCommand command) {
        m_redo.clear();
        m_undo.push_back(std::move(command));
        while (m_undo.size() > kMaxCommands) {
            m_undo.pop_front();
        }
    }

    GameObjectHandle EditorCommandHistory::Undo(Scene& scene) {
        if (m_undo.empty()) {
            return {};
        }
        EditorCommand command = std::move(m_undo.back());
        m_undo.pop_back();
        const GameObjectHandle selected = command.m_undo ? command.m_undo(scene) : GameObjectHandle{};
        m_redo.push_back(std::move(command));
        return selected;
    }

    GameObjectHandle EditorCommandHistory::Redo(Scene& scene) {
        if (m_redo.empty()) {
            return {};
        }
        EditorCommand command = std::move(m_redo.back());
        m_redo.pop_back();
        const GameObjectHandle selected = command.m_redo ? command.m_redo(scene) : GameObjectHandle{};
        m_undo.push_back(std::move(command));
        return selected;
    }

    void EditorCommandHistory::MergeLast(std::size_t count, std::string label, std::string labelEnglish) {
        if (count < 2 || count > m_undo.size()) {
            return;
        }
        auto commands = std::make_shared<std::vector<EditorCommand>>();
        for (std::size_t i = m_undo.size() - count; i < m_undo.size(); ++i) {
            commands->push_back(std::move(m_undo[i]));
        }
        m_undo.erase(m_undo.end() - static_cast<std::ptrdiff_t>(count), m_undo.end());
        m_undo.push_back({ std::move(label), std::move(labelEnglish),
            [commands](Scene& scene) {
                GameObjectHandle selected;
                for (auto it = commands->rbegin(); it != commands->rend(); ++it) {
                    const GameObjectHandle handle = it->m_undo ? it->m_undo(scene) : GameObjectHandle{};
                    selected = handle != GameObjectHandle{} ? handle : selected;
                }
                return selected;
            },
            [commands](Scene& scene) {
                GameObjectHandle selected;
                for (EditorCommand& command : *commands) {
                    const GameObjectHandle handle = command.m_redo ? command.m_redo(scene) : GameObjectHandle{};
                    selected = handle != GameObjectHandle{} ? handle : selected;
                }
                return selected;
            } });
    }

    void EditorCommandHistory::Clear() {
        m_undo.clear();
        m_redo.clear();
    }

    std::string EditorCommandHistory::GetUndoLabel(DebugLanguage language) const {
        return m_undo.empty() ? std::string() : (language == DebugLanguage::Japanese ? m_undo.back().m_label : m_undo.back().m_labelEnglish);
    }

    std::string EditorCommandHistory::GetRedoLabel(DebugLanguage language) const {
        return m_redo.empty() ? std::string() : (language == DebugLanguage::Japanese ? m_redo.back().m_label : m_redo.back().m_labelEnglish);
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
