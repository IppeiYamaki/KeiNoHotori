#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

#include "Engine/Platform/Window.h"
#include "Engine/Utility/DebugLanguage.h"

namespace Engine {
    /// @brief Application を起動するときの設定。
    struct ApplicationSettings {
        HINSTANCE m_instance = nullptr;
        int m_cmdShow = 1;
        std::wstring m_gameName;                     ///< ゲームの名前（ログのファイルの頭の行に出す。Main.cpp が GameVersion::kGameName を渡す。9e4b）
        std::wstring m_gameVersion;                  ///< 版（同じく GameVersion::kGameVersion。9e4b）
        WindowDesc m_window;                         ///< 窓（大きさは、settings.json が無いとき（初回）の既定。8b）
        bool m_isDpiAware = true;                    ///< 窓を作る前に、プロセスを Per-Monitor V2 の DPI に対応させるか（8d。false なら DPI を知らないプロセスのままで、
                                                     ///< 100 % より大きい画面では Windows が絵を引き伸ばしてぼける。壊して確かめる用）
        bool m_isVSyncEnabled = true;                ///< VSync の既定（settings.json が無いとき（初回）だけ使う。8b）
        bool m_shouldLogGpuMemory = false;           ///< Scene の切り替えの前後で VRAM の 1 行をファイルのログに書くか（Main.cpp が環境変数 FW12_VRAM_LOG が 1 のときだけ true にする。Backlog 13）
        bool m_shouldLogFrameLatency = false;        ///< フレームの流れの測りの 1 行を 1 秒ごとにファイルのログに書くか（Main.cpp が環境変数 FW12_LATENCY_LOG が 1 のときだけ true にする。Backlog 14）
        std::uint32_t m_msaaSampleCount = 4;         ///< 場面の的の多重サンプル（MSAA）のサンプルの数の既定（1、2、4、8。1 は MSAA なし。settings.json に graphics.msaa が
                                                     ///< 無いときだけ使う。9aa）
        std::filesystem::path m_engineAssetRoot;     ///< Engine が要求する資産（標準のシェーダーなど）のフォルダ。実行ファイルの隣の EngineAssets を想定する
        std::filesystem::path m_projectAssetRoot;    ///< Game の資産（テクスチャなど）のフォルダ。実行ファイルの隣の Assets を想定する
        float m_fixedDeltaTime = 1.0f / 60.0f;       ///< FixedUpdate の間隔（秒）
        int m_maxFixedSteps = 5;                     ///< 1 フレームに回す FixedUpdate の最大の回数
        std::filesystem::path m_screenshotDirectory; ///< Application::RequestScreenshot() が自動の名前で書くフォルダ（空なら撮らない）。実行ファイルの隣の Screenshots を想定する
        std::filesystem::path m_userDataDirectory;   ///< 設定とセーブを書くフォルダ（SaveStore が受ける。8b。FW12-SAV-002）。Main.cpp が %LOCALAPPDATA%\<ゲームの名前> にする
                                                     ///< （環境変数 FW12_USER_DATA_DIR があればそのフォルダ）。空なら起動しない

        std::filesystem::path m_regressionCasePath;        ///< 性能と描画の回帰テストの組のファイル（.json。Backlog の 11。Main.cpp が環境変数 FW12_REGRESSION_CASE から
                                                           ///< 決める）。m_regressionOutputDirectory と両方あるときだけ、回帰テストとして走る（RegressionRun。全構成）
        bool m_isPipelineCacheEnabled = true;              ///< PSO のディスクのキャッシュ（m_userDataDirectory の PipelineCache.bin。12）を使うか。Main.cpp が、環境変数
                                                           ///< FW12_PIPELINE_CACHE が 0 のときだけ切る（測りと壊す確かめ用）
        bool m_isAssetCacheEnabled = true;                 ///< 画像の変換の置き場（m_userDataDirectory の Cache/Texture。Backlog の 18）を使うか。Main.cpp が、
                                                           ///< 環境変数 FW12_ASSET_CACHE が 0 のときだけ切る（測りと壊す確かめ用）
        std::filesystem::path m_regressionOutputDirectory; ///< 回帰テストの出力のフォルダ（frames.csv、run.json、shots/。環境変数 FW12_REGRESSION_OUT）
#if ENGINE_DEBUG_TOOLS
        std::filesystem::path m_imGuiIniPath;                    ///< ImGui の窓の配置を保存するファイル（空なら保存しない。ENGINE_DEBUG_TOOLS のときだけある）
        DebugLanguage m_debugLanguage = DebugLanguage::Japanese; ///< デバッグ表示の言語の既定（settings.json が無いとき（初回）だけ使う。8b。ENGINE_DEBUG_TOOLS のときだけある）
        std::filesystem::path m_engineShaderSourceDirectory;     ///< シェーダーの読み直し（Application::RequestShaderReload）で読む、標準のシェーダーの元の .hlsl と .hlsli の
                                                                 ///< フォルダ（空なら読み直さない。ENGINE_DEBUG_TOOLS のときだけある）。リポジトリの EngineAssets/Shaders を想定する
        std::filesystem::path m_projectAssetSourceDirectory;     ///< 資産の窓のテクスチャの読み直し（AssetManager::ReloadPendingTextures）と、Game のシェーダーの読み直し（RenderSystem::ReloadShaders。8h）で読む、Game の資産の元のフォルダ
                                                                 ///< （空なら、テクスチャは m_projectAssetRoot から読み、Game のシェーダーは読み直さない（元の .hlsl は実行ファイルの隣に
                                                                 ///< 写さないため）。ENGINE_DEBUG_TOOLS のときだけある）。リポジトリの Assets を想定する
        std::filesystem::path m_engineAssetSourceDirectory;      ///< プロジェクトの窓（8c-3）が木に出す、リポジトリの元の EngineAssets のフォルダ（無ければ、窓に「見つからない」と出す。
                                                                 ///< ENGINE_DEBUG_TOOLS のときだけある）
        std::filesystem::path m_projectCodeSourceDirectory;      ///< プロジェクトの窓が木に出す、リポジトリの Source のフォルダ（C++ のコード。ダブルクリックでエディターで開く。
                                                                 ///< 空なら根に出さない。ENGINE_DEBUG_TOOLS のときだけある。9 の段のレーン J）
        std::filesystem::path m_componentCodeDirectory;          ///< プロジェクトの窓の「作る > C++ の Component」が雛形を書くフォルダ（例: リポジトリの Source/Game/Components。
                                                                 ///< include の起点は m_projectCodeSourceDirectory。空なら作れない。ENGINE_DEBUG_TOOLS のときだけある。作った物の名前の C4）
        std::filesystem::path m_componentProjectFile;            ///< その雛形を足す .vcxproj（例: リポジトリの Game.vcxproj。隣の .filters にも足す。空なら作れない。C4）
        std::string m_componentCategory;                         ///< その雛形の ENGINE_REGISTER_COMPONENT の分類（例: "Game"。空なら作れない。C4）
        bool m_shouldStartPlaying = false;                       ///< 起動のときに再生の状態で始めるか（false なら停止（編集）で始める。Main.cpp が環境変数 FW12_PLAY_ON_START から決める。8c-2b。
                                                                 ///< ENGINE_DEBUG_TOOLS のときだけある。Release はいつも再生）
        bool m_isGpuBasedValidationEnabled = false;              ///< D3D12 の GPU ベースの検証を有効にするか（デバッグレイヤーの上に、GPU 側でバリアと資源の状態とディスクリプタの誤りを
                                                                 ///< 見つける。重いので既定は切る。Main.cpp が、環境変数 FW12_GPU_BASED_VALIDATION が 1 のときだけ入れる。
                                                                 ///< デバッグレイヤーが取れたときだけ効く。ENGINE_DEBUG_TOOLS のときだけある）
        bool m_isD3D12DebugLayerEnabled = true;                  ///< D3D12 のデバッグレイヤー（と、その文を Logger に流すこと）を入れるか。Main.cpp が、Debug 構成ではいつも true、
                                                                 ///< Development 構成では環境変数 FW12_D3D12_DEBUG_LAYER が 1 のときだけ true にする（エンジン化の E0 ③。
                                                                 ///< ENGINE_DEBUG_TOOLS のときだけある。false なら GPU ベースの検証も入らない）
        std::string m_startupSceneName;                          ///< 起動のときに開く Scene の名前（空なら Game の既定の Scene。Main.cpp が起動の引数 --scene=<名前> から
                                                                 ///< 決める。名前から Scene を引くのは Game（Application::FindStartupSceneName）。ENGINE_DEBUG_TOOLS のときだけある）
#endif

        /// @brief 起動に必要な値がそろっているか。
        [[nodiscard]] bool IsValid() const {
            return m_instance != nullptr && m_window.m_clientWidth > 0 && m_window.m_clientHeight > 0 && !m_engineAssetRoot.empty() && !m_projectAssetRoot.empty() && !m_userDataDirectory.empty() && m_fixedDeltaTime > 0.0f && m_maxFixedSteps > 0;
        }
    };
} // namespace Engine
