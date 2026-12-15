#pragma once

#include <string>
#include <vector>
#include <string_view>

#include "Engine/Render/MeshShaderPath.h"
#include "Engine/Scene/QualitySettings.h"
#include "Engine/Utility/Json.h"

namespace Engine {
    /// @brief Engine の設定ファイル（<利用者のフォルダ>/settings.json）の中身（8b）。窓の大きさ、全画面、最大化（8d）、VSync、場面の的の MSAA のサンプルの数（9aa）、
    ///        LOD の品質の偏り（DOD-2a の ③）、音量、デバッグ表示の言語。
    /// @note  Application::Initialize が窓を作る前に読んで当て（無ければ既定の値で 1 回書く）、Application::SaveSettings() が今の値を集めて書く。
    ///        ファイルは SaveStore の包み（format "engine_settings"、version 1）の data に、次の形で入る:
    ///          { "window": { "width": 1280, "height": 720, "fullscreen": false, "maximized": false }, "vsync": true, "graphics": { "msaa": 4, "lodBias": 1, "frameLatencyWaitable": false, "maxFrameLatency": 1, "gpuUploadHeap": false, "renderGraph": false, "presentInterval": 0, "meshShaderPath": "auto" },
    ///            "audio": { "master": 1, "music": 1, "effects": 1 }, "debug": { "language": "japanese", "codeEditor": "auto" } }
    ///        無い項目と型の違う項目は既定の値、範囲の外の値は収めて Warn（項目は足す方向にだけ変え、version は形が変わったときに進める。FW12-SAV-001）。
    ///        窓の幅と高さは、ふつうの大きさ（最大化でも全画面でもないとき）のクライアント領域の画素（物理の画素。8d）。全画面（枠なしの最大化）と最大化（8d で
    ///        足した window.maximized。無ければ false。足すだけなので版は 1 のまま）は、起動の時に窓の形として当てる。
    ///        言語は文字列で持ち、Release でも読んで書き戻す（DebugLanguage は Debug だけの型のため）。
    ///        debug.codeEditor（9 の段のレーン J）は、Debug のプロジェクトの窓がコードを開く既定のエディターの名前（"auto"、"visualstudio:<大きい版>"、"vscode"、
    ///        "notepad"）。文字列のまま持ち、Release でも読んで書き戻す（名前が正しいかは、Debug の窓が見つけたエディターと比べて決める）。足すだけなので版は 1 のまま。
    ///        graphics.frameLatencyWaitable と graphics.maxFrameLatency（Backlog 14）は、入力の遅れを抑える DXGI のフレーム待機（待てるスワップチェーン）を使うか
    ///        （既定 false。次の起動から効く）と、その最大の先行フレーム数（既定 1。1〜3 の外は収めて Warn）。足すだけなので版は 1 のまま。
    ///        graphics.gpuUploadHeap（Backlog 15）は、物の表を GPU Upload Heap（VRAM の中で CPU から書けるヒープ）に置くか（既定 false。次の起動から効く。
    ///        GPU と OS が対応していなければ使わない）。足すだけなので版は 1 のまま。
    ///        graphics.renderGraph（Backlog 16）は、後処理（ブルームと合成と FXAA）を Render Graph の道で描くか（既定 false。起動から効き、Debug の Render Graph の窓で
    ///        その回だけ切り替えられる）。足すだけなので版は 1 のまま。
    ///        graphics.presentInterval は、VSync のときに画面の書き換えの何回に 1 回出すか（0 が自動、1 が毎回、2 が 2 回に 1 回。既定は自動。0〜2 の外は自動にして Warn。
    ///        自動は、1 回の書き換えに間に合わない間だけ 2 にして、画面に出る長さをそろえる。PresentIntervalController）。VSync を切ったときは見ない。足すだけなので版は 1 のまま。
    ///        graphics.msaa（9aa）は、場面の的の多重サンプル（MSAA）の 1 画素のサンプルの数（1、2、4、8。1 は MSAA なし）。1〜8 の外は収め、2 の累乗でない数は下の
    ///        2 の累乗にして Warn（GPU が扱えるかは、起動のときに RenderSystem が見て、扱えなければ下げて Warn）。
    ///        graphics.lodBias（DOD-2a の ③）は、LOD の品質の偏り（QualitySettings::m_lodBias。LodGroup の画面の大きさに掛ける。1 が既定で、小さいほど早く粗い段に
    ///        なる）。0.1〜4 の外は収めて Warn。足すだけなので版は 1 のまま。
    ///        graphics.meshShaderPath（DOD-2 の ⑩）は、不透明の物をメッシュシェーダーの道で描くか（"auto"・"on"・"off"。auto は今は off と同じ。知らない文字は auto に
    ///        して Warn。起動から効き、Debug のプロファイラーの窓で変えた値も SaveSettings が書く）。足すだけなので版は 1 のまま。
    struct EngineSettings {
        static constexpr std::string_view kName = "settings";          ///< SaveStore の name（ファイルは settings.json）
        static constexpr std::string_view kFormat = "engine_settings"; ///< SaveStore の format
        static constexpr int kVersion = 1;
        static constexpr int kMinWindowSize = 320;    ///< 窓の幅と高さの下限（収める）
        static constexpr int kMaxWindowSize = 16384;  ///< 窓の幅と高さの上限（収める。D3D12 の的の上限）
        static constexpr int kMinMsaaSampleCount = 1; ///< MSAA のサンプルの数の下限（MSAA なし）
        static constexpr int kMaxMsaaSampleCount = 8; ///< MSAA のサンプルの数の上限（収める）
        static constexpr int kMinMaxFrameLatency = 1; ///< 最大の先行フレーム数の下限（graphics.maxFrameLatency。Backlog 14）
        static constexpr int kMaxMaxFrameLatency = 3; ///< 最大の先行フレーム数の上限（裏のバッファの枚数 GraphicsDevice::kFrameCount と同じ）
        static constexpr int kPresentIntervalAuto = 0; ///< graphics.presentInterval の自動（間に合わない間は 2 にする。PresentIntervalController）
        static constexpr int kMaxPresentInterval = 2;  ///< graphics.presentInterval の上限（0 が自動、1 が毎回の書き換え、2 が 2 回に 1 回）
        static constexpr std::string_view kLanguageJapanese = "japanese";
        static constexpr std::string_view kLanguageEnglish = "english";
        static constexpr std::string_view kCodeEditorAuto = "auto"; ///< debug.codeEditor の既定（一番新しい Visual Studio、無ければ VS Code、無ければメモ帳）

        int m_windowWidth = 1280;
        int m_windowHeight = 720;
        bool m_isFullscreen = false;
        bool m_isMaximized = false; ///< 最大化していたか（8d。window.maximized。全画面の間に書くときは、入る前の形。幅と高さは最大化の前の大きさ）
        bool m_isVSyncEnabled = true;
        int m_msaaSampleCount = 4;                                      ///< 場面の的の MSAA のサンプルの数（1、2、4、8。Application が起動のときに RenderSystem に渡し、SaveSettings が今の数を書く。9aa）
        float m_lodBias = QualitySettings{}.m_lodBias;                  ///< LOD の品質の偏り（graphics.lodBias。Application が起動のときに当て、SaveSettings が今の値を書く。DOD-2a の ③）
        bool m_isFrameLatencyWaitable = false;                          ///< 待てるスワップチェーンで作るか（graphics.frameLatencyWaitable。次の起動から効く。既定は切る。Backlog 14）
        int m_maxFrameLatency = 1;                                      ///< 待てるスワップチェーンの最大の先行フレーム数（graphics.maxFrameLatency。1〜3。動いている間も変えられる。Backlog 14）
        bool m_isGpuUploadHeapEnabled = false;                          ///< 物の表を GPU Upload Heap に置くか（graphics.gpuUploadHeap。次の起動から効く。対応していなければ使わない。既定は切る。Backlog 15）
        bool m_isRenderGraphEnabled = false;                            ///< 後処理を Render Graph の道で描くか（graphics.renderGraph。既定は今の道。Backlog 16）
        MeshShaderPathMode m_meshShaderPath = MeshShaderPathMode::Auto; ///< メッシュシェーダーの道の選び（graphics.meshShaderPath。DOD-2 の ⑩）
        int m_presentInterval = kPresentIntervalAuto;                   ///< VSync のときに画面の書き換えの何回に 1 回出すか（graphics.presentInterval。0 が自動、1、2。動いている間も変えられる）
        float m_masterVolume = 1.0f;
        float m_musicVolume = 1.0f;
        float m_effectsVolume = 1.0f;
        std::string m_debugLanguage = std::string(kLanguageJapanese); ///< kLanguageJapanese か kLanguageEnglish
        std::string m_debugCodeEditor = std::string(kCodeEditorAuto); ///< Debug のプロジェクトの窓の既定のエディターの名前（debug.codeEditor。レーン J）
        std::vector<std::string> m_debugRecentScenes; ///< 最近開いた・保存した Scene のファイル（debug.recentScenes。Assets からの相対パス。新しい順に kMaxRecentScenes まで。エンジン化の E2 ⑤）

        static constexpr std::size_t kMaxRecentScenes = 5; ///< debug.recentScenes の数の上限

        /// @brief SaveStore の data にする JSON（上の形）。
        [[nodiscard]] JsonValue ToJson() const;

        /// @brief SaveStore の data から読む（無い項目と型の違う項目は defaults、範囲の外は収めて Warn、知らない言語は defaults の言語で Warn）。
        ///        MSAA のサンプルの数は ClampMsaaSampleCount で、LOD の品質の偏りは QualitySettings::kMinLodBias〜kMaxLodBias に収める。
        [[nodiscard]] static EngineSettings FromJson(const JsonValue& data, const EngineSettings& defaults);

        /// @brief MSAA のサンプルの数を、1〜8 の 2 の累乗（1、2、4、8）に収める（範囲の外は端へ、2 の累乗でない数は下の 2 の累乗へ。3 → 2、6 → 4、16 → 8）。
        [[nodiscard]] static constexpr int ClampMsaaSampleCount(int sampleCount) {
            int clamped = kMinMsaaSampleCount;
            while (clamped * 2 <= sampleCount && clamped * 2 <= kMaxMsaaSampleCount) {
                clamped *= 2;
            }
            return clamped;
        }

        [[nodiscard]] bool operator==(const EngineSettings& other) const = default;
    };
} // namespace Engine
