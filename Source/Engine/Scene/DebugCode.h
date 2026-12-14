#pragma once

#if ENGINE_DEBUG_TOOLS

#include <string>
#include <vector>

namespace Engine {
    /// @brief Component の今の値を、Scene の OnLoad に貼れるコードにするための束（Component::BuildDebugCode が返す）。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。文字は CodeLiteral の関数で作る（FW12-NAM-003 の形になる）。
    ///        受け手（<変数名>.GetComponent<型>().）、行の終わりの ;、コメントの // は SceneDebugPanel が付ける。
    struct DebugCode final {
        std::vector<std::string> m_calls;         ///< 貼れば効くセッターの呼び出し（例: "SetMass(1.0f)"）
        std::vector<std::string> m_snapshotCalls; ///< その瞬間の状態を入れる呼び出し（例: "SetVelocity(...)"）。コメントにして出す
        std::vector<std::string> m_comments;      ///< コードにできない値の文（例: "Material の基本色 = Engine::Vector4(...)"）
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
