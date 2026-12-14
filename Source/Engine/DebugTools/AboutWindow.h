#pragma once

#if ENGINE_DEBUG_TOOLS

#include <string>
#include <utility>

#include "Engine/Utility/DebugLanguage.h"

namespace Engine {
    /// @brief 「この版について」の窓（ヘルプのメニュー。エンジン化の E0b）。FW12 のコミットと構成（ビルドのときに埋めた物）、GPU の名前、
    ///        取り込んだライブラリ（Dear ImGui、Jolt Physics）の版を出す。Application が値で持ち、毎フレーム Show を呼ぶ（開いている間だけ出る）。
    class AboutWindow final {
    public:
        /// @param adapterName GPU の名前（GraphicsDevice::GetAdapterName。窓を出す間だけ使う値の写し）
        explicit AboutWindow(std::string adapterName) : m_adapterName(std::move(adapterName)) {}

        /// @brief 次の Show で窓を開く（メニューの項目から呼ぶ）。
        void Open() { m_isOpenRequested = true; }

        /// @brief 開いていれば窓を出す（ImGui のフレームの中で、1 フレームに 1 回）。
        void Show(DebugLanguage language);

    private:
        std::string m_adapterName;
        bool m_isOpenRequested = false; ///< 次の Show で ImGui::OpenPopup を呼ぶか
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
