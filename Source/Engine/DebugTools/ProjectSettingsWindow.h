#pragma once

#if ENGINE_DEBUG_TOOLS
#include <cstdint>
#include <functional>

namespace Engine {
    class AudioSystem;
    class DebugImGuiSystem;
    class InputActions;
    class RenderSystem;
    class Window;

    /// @brief 「プロジェクトの設定」の窓が読み書きする物（Application が渡す。Application の setter は関数で受ける。DebugTools は Application を知らない）。
    struct ProjectSettingsTargets final {
        InputActions* m_inputActions = nullptr;      ///< 入力の操作（組の有効・無効と割り当ての付け替え。借用）
        const Window* m_window = nullptr;            ///< ゲームの窓（IME と大きさと拡大率を読む。借用）
        AudioSystem* m_audioSystem = nullptr;        ///< 音量（借用）
        RenderSystem* m_renderSystem = nullptr;      ///< MSAA のサンプルの数（借用）
        std::function<bool()> m_isFullscreen;        ///< 全画面か
        std::function<void(bool)> m_setFullscreen;   ///< 全画面を切り替える（F11、Alt+Enter と同じ）
        std::function<bool()> m_isVSyncEnabled;      ///< VSync か
        std::function<void(bool)> m_setVSyncEnabled; ///< VSync を切り替える
        std::function<bool()> m_isTearingSupported;  ///< ティアリングを許す旗が使えるか
        std::function<int()> m_getPresentIntervalMode;       ///< VSync のときの同期の間隔の選び（0 が自動、1、2）
        std::function<void(int)> m_setPresentIntervalMode;   ///< 同期の間隔の選びを変える
        std::function<std::uint32_t()> m_getPresentInterval; ///< 今の同期の間隔（1 か 2）
        std::function<unsigned int()> m_getDisplayRefreshRate; ///< 窓のある画面の書き換えの速さ（Hz。0 は取れない）
        std::function<bool(int, int)> m_setWindowClientSize; ///< 窓のクライアント領域の大きさを変える
        std::function<float()> m_getLodBias;         ///< LOD の品質の偏り
        std::function<void(float)> m_setLodBias;     ///< LOD の品質の偏りを変える
    };

    /// @brief 「編集 > プロジェクトの設定」の窓（Unity の Project Settings。配置の頼み 2026-11-25 の ②）。左に分類（入力・音・時間・画面・品質）、右に中身を出す。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。中身は「デバッグ」の窓の▷から移した物で、値と働きは変えない（settings.json に残る値は、終了時と
    ///        「ファイル > 設定を保存」で書く）。浮いた窓で出す（既定の配置の節に入れない。Unity と同じ）。起動時は出さない。
    class ProjectSettingsWindow final {
    public:
        /// @brief 窓の ID（題名の ### の後ろ。imgui.ini の窓の名前）。
        static constexpr const char* kWindowId = "Project Settings";

        /// @brief 分類（左の一覧の並び）。
        enum class Category : std::uint8_t {
            Input,   ///< 入力（操作の組と割り当て）
            Audio,   ///< 音（音量）
            Time,    ///< 時間（倍率）
            Display, ///< 画面（全画面、VSync、窓の大きさ）
            Quality, ///< 品質（MSAA、LOD の偏り）
        };

        /// @param imGuiSystem 言語を読む（借用。自分より長く生きる）
        /// @param targets     読み書きする物（借用の物は自分より長く生きる）
        ProjectSettingsWindow(DebugImGuiSystem& imGuiSystem, ProjectSettingsTargets targets);
        ProjectSettingsWindow(const ProjectSettingsWindow&) = delete;
        ProjectSettingsWindow& operator=(const ProjectSettingsWindow&) = delete;

        /// @brief 窓を出す（毎フレーム 1 回。出さない間は何もしない）。
        void Show();

        /// @brief 窓を出すか（メニューの帯の「編集 > プロジェクトの設定」と、窓の × で切り替える）。出すときは前に出す。
        void SetEnabled(bool isEnabled);
        [[nodiscard]] bool IsEnabled() const { return m_isEnabled; }

    private:
        void ShowInput();
        void ShowAudio();
        void ShowTime();
        void ShowDisplay();
        void ShowQuality();

        DebugImGuiSystem* m_imGuiSystem = nullptr; ///< 借用
        ProjectSettingsTargets m_targets;          ///< 読み書きする物
        Category m_category = Category::Input;     ///< 選んでいる分類（保存しない）
        bool m_isEnabled = false;                  ///< 窓を出すか
        bool m_isFocusRequested = false;           ///< 次に出すとき前に出す
    };
} // namespace Engine
#endif
