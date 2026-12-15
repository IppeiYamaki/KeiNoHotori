#pragma once

#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

#include "Engine/Core/ApplicationSettings.h"
#include "Engine/Core/FrameLatencyMeter.h"
#include "Engine/Core/PresentIntervalController.h"
#include "Engine/Core/EngineSettings.h"
#include "Engine/Platform/ComApartment.h"
#include "Engine/Scene/QualitySettings.h"
#include "Engine/Scene/ViewportInfo.h"

#if ENGINE_DEBUG_TOOLS
// ShaderReloadResult のため（D3D12 の型を含まない。D3D12 を含む RenderSystem.h は include しない。FW12-ARC-002 の趣旨）
#include "Engine/Graphics/ShaderCompiler.h"
// Game の窓の最大表示の状態（値で持つ）
#include "Engine/DebugTools/GameViewState.h"
// 再生と停止の状態（値で持つ。8c-2b）
#include "Engine/DebugTools/PlayModeState.h"
// Scene の窓の道具の値（値で持つ。8c-2c）
#include "Engine/DebugTools/SceneEditTools.h"
// 元に戻すの列（値で持つ。エンジン化の E3 ①）
#include "Engine/DebugTools/EditorCommands.h"
// 写した物の木（エンジン化の E3 ⑤）
#include "Engine/Utility/Json.h"
#include <vector>
// 一番上の帯の言語（Game の窓に重ねる説明の文の関数の引数）
#include "Engine/Utility/DebugLanguage.h"
#include <functional>
#include <string>
#endif

namespace Engine {
    class AssetManager;
    class AudioSystem;
#if ENGINE_DEBUG_TOOLS
    class AssetDebugPanel;
    class RenderTargetDebugPanel;
    class GpuMemoryDebugPanel;
    class FrameLatencyDebugPanel;
    class RenderGraphDebugPanel;
    class DebugDraw;
    class MaterialPlaySnapshot;
    class EditorPicking;
    class DebugImGuiSystem;
    class EditorIcons;
    class GameViewPanel;
    class AboutWindow;
    struct SceneEditRequest;
    class InputDebugWindow;
    class WetnessDebugWindow;
    class LightingDebugWindow;
    class ProfilerWindow;
    class ProjectSettingsWindow;
    class SceneFileCommands;
    class ComponentFileCommands;
    class LogPanel;
    class PlayModeToolbar;
    class ProjectPanel;
    class Scene;
    class SceneDebugPanel;
    class SceneViewPanel;
#endif
    class GpuCompute;
    class GpuMemorySceneLog;
    class GraphicsDevice;
    class IGame;
    class ImageWriter;
    class Input;
    class InputActions;
    class ModelPhysicsRuntime;
    class RenderSystem;
    struct RenderFrame;
    class SaveStore;
    class PrefabLibrary;
    class RegressionRun;
    class Window;
    class World;

    /// @brief 組み立ての場所（composition root）。サブシステムの生成・初期化の順・終了の順・メインループを持つ。
    /// @note  Engine で唯一すべてのレイヤーを知る。Game の具象型は知らない（IGame を通す）。
    class Application final {
    public:
        Application();
        ~Application();
        Application(const Application&) = delete;
        Application& operator=(const Application&) = delete;

        /// @brief サブシステムを決まった順に生成して初期化する。
        /// @return 成功したら true。途中で失敗したら、作ったものを片付けて false（揺れものの物理の準備（ModelPhysicsRuntime）の失敗では止めない。
        ///         準備が Error を出し、Animator は揺らさない。揺れものはゲームに無くても動く部品のため。音（AudioSystem）の失敗でも止めない。
        ///         音の機器が無い PC でも、音を鳴らさずに動くようにするため。設定ファイル（settings.json）を読めない・書けないときも止めない。
        ///         Error を出し、既定の値で起動する（8b））
        [[nodiscard]] bool Initialize(const ApplicationSettings& settings);

        /// @brief サブシステムを Initialize と逆の順に終了する。何度呼んでもよい。
        void Finalize();

        /// @brief メインループを回す。終了が要求されるまで戻らない。
        /// @return プロセスの終了コード（0 = ふつうに終わった、1 = 初期化の失敗か、描くのを止めた（描画のデバイスが落ちたか、フレームの記録に失敗した））
        int Run(IGame& game);

        /// @brief 性能と描画の回帰テストの最初の Scene の名前（ApplicationSettings::m_regressionCasePath の組の scene。回帰テストでなければ nullptr）。
        /// @note  Game は IGame::OnInitialize で、これがあれば、ふだんの最初の Scene の代わりに、この名前の Scene を最初の Scene にする（Engine は Game の
        ///        Scene の名前を知らないため）。知らない名前なら、Error を出して OnInitialize で false を返す（回帰テストは失敗になる）。
        [[nodiscard]] const std::string* FindRegressionSceneName() const;

#if ENGINE_DEBUG_TOOLS
        /// @brief 起動のときに開く Scene の名前（ApplicationSettings::m_startupSceneName。起動の引数 --scene=<名前>。無ければ nullptr。ENGINE_DEBUG_TOOLS のときだけある）。
        /// @note  Game は IGame::OnInitialize で、回帰テストの名前（FindRegressionSceneName）が無く、これがあれば、ふだんの最初の Scene の代わりに、この名前の
        ///        Scene を最初の Scene にする（Engine は Game の Scene の名前を知らないため）。知らない名前なら、Error を出してふだんの Scene で始める。
        [[nodiscard]] const std::string* FindStartupSceneName() const { return m_settings.m_startupSceneName.empty() ? nullptr : &m_settings.m_startupSceneName; }
#endif

        /// @brief ゲームから終わりを頼む。
        /// @note  エディターの無い Release では、今のフレームの終わりでメインループを抜ける。エディターのある構成（ENGINE_DEBUG_TOOLS）ではアプリを閉じず、
        ///        再生の間（1 フレーム進めるのフレームも）なら、そのフレームの終わりに再生を止めて編集に戻る（□ と同じ）。停止と一時停止の間の頼みは捨てる。
        ///        エディターが閉じるのは、メニューの「終わる」、窓を閉じる操作、回帰テストの終わり、描画を続けられないときだけ。
        void RequestQuit();

        /// @brief このフレームの絵を、名前を自動で付けて PNG に撮る（ApplicationSettings::m_screenshotDirectory に Screenshot_<日時>.png。同じ名前が
        ///        あれば _2 などを付ける。フォルダが無ければ作る）。
        /// @note  このフレームの Draw で、全部のパスを描いた後に出力（Release は裏のバッファ、Debug は最後の的。Debug の絵は Game の窓の中身で、ImGui の窓は入らない。8c-1）を読み戻しのバッファへ写し、Present の後に GPU を待って読み、
        ///        Draw の後に書いて、保存したパスを Info に出す。1 フレームに 1 枚まで（同じフレームの 2 回目は Warn を出して捨てる）。フォルダの設定が空なら
        ///        Warn を出して何もしない。撮るフレームは GPU を待ち、PNG を書く分も止まる。Release にも置く（FW12-DBG-001）。どのキーで撮るかは Game が決める
        ///        （見本は GameMain の F9）。最後の Draw の後（IGame::OnFinalize の中など）に頼むと撮らない（Finalize が Warn を出して捨てる）。描けなかった
        ///        フレーム（Resize に失敗した後など）と、デバイスが落ちて周回を抜けたフレームも撮らない（どちらも Warn を出して捨てる）。
        void RequestScreenshot();

        /// @brief このフレームの絵を path に PNG で撮る（同じ名前のファイルがあれば上書きする。親のフォルダが無ければ作る）。
        /// @param path 書くファイル
        /// @note  撮る時と決まりは RequestScreenshot() と同じ。
        void RequestScreenshot(const std::filesystem::path& path);

        /// @brief 全画面（枠なしの最大化）にするか戻す（8d。Debug でも Release でも。DXGI の排他の全画面は使わない）。大きさが変わると、次のフレームの頭で
        ///        スワップチェーンと出力が合う。Info で 1 行知らせる。Initialize の前と Finalize の後は Error で何もしない。Alt+Enter は Window が受けて、
        ///        フレームの頭でこれを呼ぶ（WindowDesc::m_isAltEnterFullscreenEnabled）。
        void SetFullscreen(bool isFullscreen);

        /// @brief 全画面か（8d）。Initialize の前と Finalize の後は false。
        [[nodiscard]] bool IsFullscreen() const;

        /// @brief 窓のクライアント領域を width × height の画素にする（8d。窓のある画面の DPI の外枠で求め、位置は変えない）。全画面と最大化と最小化の間は何もしない。
        /// @return 変えたら true（Initialize の前と Finalize の後は Error で false）
        bool SetWindowClientSize(int width, int height);

        /// @brief VSync を切り替える（8d。次の Present から効く。ティアリングを許す旗が使える PC では、切ると画面の更新を待たずに出す）。Info で 1 行知らせる。
        ///        Initialize の前と Finalize の後は Error で何もしない。
        void SetVSyncEnabled(bool isEnabled);

        /// @brief VSync が入っているか（8d）。Initialize の前と Finalize の後は、今当てている設定の値。
        [[nodiscard]] bool IsVSyncEnabled() const;

        /// @brief VSync のときに画面の書き換えの何回に 1 回出すかの選びを変える（PresentIntervalController::kModeAuto（0）・kModeEvery（1）・kModeHalf（2）。
        ///        範囲の外は自動。次のフレームから効く。終了時と SaveSettings で settings.json の graphics.presentInterval に残る）。Info で 1 行知らせる。
        void SetPresentIntervalMode(int mode);

        /// @brief 同期の間隔の選び（0 が自動、1、2。settings.json の値か、SetPresentIntervalMode で置いた値）。
        [[nodiscard]] int GetPresentIntervalMode() const { return m_presentIntervalController.GetMode(); }

        /// @brief 今の Present の同期の間隔（1 か 2。自動のときは、そのときの判断）。
        [[nodiscard]] std::uint32_t GetPresentInterval() const { return m_presentIntervalController.GetInterval(); }

        /// @brief 窓のある画面の書き換えの速さ（Hz。取れなければ 0。自動の判断が使っている値）。
        [[nodiscard]] unsigned int GetDisplayRefreshRate() const { return m_displayRefreshRate; }

        /// @brief LOD の品質の偏りを置く（QualitySettings::m_lodBias。次のフレームの集めの段の選びから効く。QualitySettings::kMinLodBias〜kMaxLodBias に収める。
        ///        有限でなければアサートで止め、何もしない。終了時と SaveSettings で settings.json の graphics.lodBias に残る。DOD-2a の ③）。
        ///        Initialize の前と Finalize の後は Error で何もしない（Initialize が settings.json の値を当てるので、前に置いた値は残らないため）。
        void SetLodBias(float bias);

        /// @brief LOD の品質の偏り（settings.json の値か、SetLodBias で置いた値。Scene 層は EngineServices::GetQualitySettings で読む）。
        [[nodiscard]] float GetLodBias() const { return m_qualitySettings.m_lodBias; }

        /// @brief ティアリングを許す旗が使えるか（8d。GraphicsDevice::IsTearingSupported。Initialize の前と Finalize の後は false）。
        [[nodiscard]] bool IsTearingSupported() const;

        /// @brief 今の設定（窓のクライアント領域、全画面、最大化、VSync、MSAA の数、音量、デバッグ表示の言語）を、利用者のフォルダの settings.json に書く（8b。FW12-SAV-001）。
        /// @return 書けたら true（書けなければ SaveStore が Error を出してある）
        /// @note  いつ書くかは Game が決める（見本は GameMain::OnFinalize と「デバッグ」の窓の「設定を保存」）。窓の大きさは、ふつうの大きさ（最大化・全画面・最小化で
        ///        ないとき）の最後の大きさ。最大化していたか（全画面の間は、入る前の形）と、全画面と VSync は今の値（8d）。Initialize の前と Finalize の後は Error で false。
        bool SaveSettings();

        /// @brief 今当てている設定（起動時に settings.json から読んで当てた値か、最後の SaveSettings で集めた値。書けたかは SaveSettings の戻り値）。
        /// @note  MSAA の数は、起動のときに GPU が下げた数と、SetMsaaSampleCount で替えた数を、次の SaveSettings まで持たない（今の数は RenderSystem::GetMsaaSampleCount）。
        [[nodiscard]] const EngineSettings& GetEngineSettings() const { return m_engineSettings; }

#if ENGINE_DEBUG_TOOLS
        /// @brief Engine の標準のシェーダーと Game のシェーダー（AssetManager::LoadShader。8h）を、元の .hlsl から読み直す頼み（シェーダーの読み直し。ENGINE_DEBUG_TOOLS のときだけある。FW12-DBG-001）。
        /// @note  このフレームの Draw の後に RenderSystem::ReloadShaders で読み直す（入れ替えは次のフレームの Draw から効く。古い PSO は遅延解放）。
        ///        元のフォルダは ApplicationSettings::m_engineShaderSourceDirectory（空なら Warn を出して何もしない）と、Game の物は m_projectAssetSourceDirectory の Shaders。同じフレームの 2 回目は 1 回にまとめる。
        ///        Initialize の前は Error。全部の .hlsl をコンパイルするので止まる（表の本数による。本数と時間は README の「シェーダーの読み直し」の
        ///        「止まる時間」）。どのキーで頼むかは Game が決める（見本は GameMain の F5）。
        void RequestShaderReload();

        /// @brief Game の窓の絵の左上に重ねる説明の文を作る関数を渡す（撮影用の Scene の説明。空の文の間は重ねない。GameViewPanel::SetOverlayTextSource。
        ///        配置の頼み 2026-11-25 の問 D3 の A）。Initialize の後に呼ぶ。
        void SetGameViewOverlayTextSource(std::function<std::string(DebugLanguage)> source);

        /// @brief 最後の読み直しの結果（まだ読み直していなければ nullptr。Finalize で消える）。
        [[nodiscard]] const ShaderReloadResult* FindLastShaderReloadResult() const;
#endif

        // 以下の Get は、Initialize が成功してから Finalize までの間だけ使える

        /// @brief Scene の切り替えなど、Engine 側の更新の司令塔（最初の Scene の予約に使う）。
        [[nodiscard]] World& GetWorld();
        [[nodiscard]] const World& GetWorld() const;

        /// @brief 入力（Scene の外にいるもの用。Scene の中からは EngineServices を通す）。
        [[nodiscard]] Input& GetInput();
        [[nodiscard]] const Input& GetInput() const;

        /// @brief 名前付きの操作（登録と割り当ての変更は Scene の外（IGame::OnInitialize）で行う。Scene の中からは EngineServices を通して読むだけ）。
        [[nodiscard]] InputActions& GetInputActions();
        [[nodiscard]] const InputActions& GetInputActions() const;

        /// @brief ウィンドウ（大きさの取得用）。
        [[nodiscard]] Window& GetWindow();
        [[nodiscard]] const Window& GetWindow() const;

        /// @brief 描画のデバイス（コードで作る資源（CreateCubeMesh など）用。ファイルの資産は GetAssetManager() で読む）。
        [[nodiscard]] GraphicsDevice& GetGraphicsDevice();
        [[nodiscard]] const GraphicsDevice& GetGraphicsDevice() const;

        /// @brief Game の資産の読み込み（Scene の外にいるもの用。Scene の中からは EngineServices を通す）。
        [[nodiscard]] AssetManager& GetAssetManager();
        [[nodiscard]] const AssetManager& GetAssetManager() const;

        /// @brief 音（Scene の外にいるもの用。バスの音量の欄、シーンをまたぐ BGM を持つ Game のサービスなど。Scene の中からは EngineServices を通す）。
        [[nodiscard]] AudioSystem& GetAudioSystem();
        [[nodiscard]] const AudioSystem& GetAudioSystem() const;

        /// @brief 設定とセーブ（Scene の外にいるもの用。利用者のフォルダのパス（GetDirectory）もここから。Scene の中からは EngineServices を通す）。
        [[nodiscard]] SaveStore& GetSaveStore();
        [[nodiscard]] const SaveStore& GetSaveStore() const;

        /// @brief 描画の統括（標準のシェーダーの取得用）。
        [[nodiscard]] RenderSystem& GetRenderSystem();
        [[nodiscard]] const RenderSystem& GetRenderSystem() const;

#if ENGINE_DEBUG_TOOLS
        /// @brief ImGui の土台（デバッグ表示の言語の取得と、言語の切り替えの部品用。ENGINE_DEBUG_TOOLS のときだけある）。
        [[nodiscard]] DebugImGuiSystem& GetDebugImGuiSystem();
        [[nodiscard]] const DebugImGuiSystem& GetDebugImGuiSystem() const;

        /// @brief Scene の中身を見て直すデバッグの窓（出す・消すの切り替え用。ENGINE_DEBUG_TOOLS のときだけある）。
        [[nodiscard]] SceneDebugPanel& GetSceneDebugPanel();
        [[nodiscard]] const SceneDebugPanel& GetSceneDebugPanel() const;

        /// @brief 編集用のカメラから見た場面を出す Scene の窓（出す・消すの切り替え用。8c-2。ENGINE_DEBUG_TOOLS のときだけある）。
        [[nodiscard]] SceneViewPanel& GetSceneViewPanel();
        [[nodiscard]] const SceneViewPanel& GetSceneViewPanel() const;

        /// @brief AssetManager のキャッシュを見る資産の窓（出す・消すの切り替え用。ENGINE_DEBUG_TOOLS のときだけある）。
        [[nodiscard]] AssetDebugPanel& GetAssetDebugPanel();
        [[nodiscard]] const AssetDebugPanel& GetAssetDebugPanel() const;

        /// @brief 途中の的を 1 枚ずつ選んで見る窓（出す・消すの切り替え用。9e1 の a⑤。ENGINE_DEBUG_TOOLS のときだけある）。
        [[nodiscard]] RenderTargetDebugPanel& GetRenderTargetDebugPanel();

        /// @brief リポジトリの Assets と EngineAssets と利用者のフォルダを木で見るプロジェクトの窓（出す・消すの切り替え用と、Game が場面の項目を並べる用。8c-3。
        ///        ENGINE_DEBUG_TOOLS のときだけある）。
        [[nodiscard]] ProjectPanel& GetProjectPanel();
        [[nodiscard]] const ProjectPanel& GetProjectPanel() const;
#endif

    private:
        /// @brief 撮る頼み（RequestScreenshot）。
        struct PendingScreenshot {
            std::filesystem::path m_path; ///< 自動の名前なら書くフォルダ、そうでなければ書くファイル
            bool m_isAutoNamed = false;   ///< 名前を自動で付けるか（RequestScreenshot() のとき true）
        };

        /// @brief 撮る頼みを受ける（1 フレームに 1 枚まで）。RenderSystem に、次の Draw で出力を読ませる。
        void QueueScreenshot(const std::filesystem::path& path, bool isAutoNamed);

        /// @brief Draw の後に、撮る頼みがあれば、読んだ絵を PNG に書く（フォルダを作り、自動の名前なら空いた名前にし、保存したパスを Info に出す）。
        void WritePendingScreenshot();

        /// @brief 回帰テストの組のファイルを読む（Initialize から。読めなければ Error を出して false）。
        [[nodiscard]] bool LoadRegressionCase();

        /// @brief 回帰テストの窓の大きさ・VSync・MSAA を当てる（Initialize の終わりから）。
        void ApplyRegressionCase();

        /// @brief 今のフレームの終わりでメインループを抜ける（エディターの「終わる」と回帰テストの終わりと、エディターの無い構成の RequestQuit）。
        void QuitMainLoop() { m_isQuitRequested = true; }

#if ENGINE_DEBUG_TOOLS
        /// @brief 閉じる頼みの 2 段目（帯・窓・OnDebugGui・ゲームの終わる頼みの後、Draw の前）。1 段目で予定にした時だけ決める。
        void DecideEditorQuit();
#endif

        /// @brief 回帰テストの 1 フレームの終わりに、時間を足し、終える頼みに従う（Draw と撮った絵の書き出しの後）。
        void EndRegressionFrame(std::chrono::steady_clock::time_point& inOutLastFrameEnd, bool isFirstFrame, bool shouldQuit);

        /// @brief 回帰テストの出力（frames.csv と run.json）を書き、プロセスの終了コードを返す（失敗なら 3。書けなければ Error を出して 3）。
        [[nodiscard]] int FinishRegressionRun(int exitCode);

        /// @brief settings.json を読んで m_engineSettings に入れる（無ければ既定の値で 1 回書く。壊れていれば Error を出して settings.json.bak を読み（Warn）、
        ///        .bak も読めないか、形式か版が違えば既定の値。どれも上書きしない（読めなかった本体は、次の SaveSettings で settings.json.broken に退く））。
        /// @param settings 既定の値（窓の大きさ、VSync、MSAA の数、言語）の出どころ
        void LoadEngineSettings(const ApplicationSettings& settings);

        /// @brief 今の値を集める（SaveSettings 用。窓の大きさ、MSAA の数（RenderSystem の今の数）、音量、言語）。
        [[nodiscard]] EngineSettings CollectEngineSettings() const;

        /// @brief 画面の大きさ（m_viewport。EngineServices::GetViewport）と、マウスの位置の原点（Input::SetPointerOffset）を決める（8c-1）。
        /// @note  Release は窓のクライアント領域と 0。Debug は出力の大きさ（Game の窓の的）と、前のフレームに Game の窓に出した絵の左上（的が無ければ Release と同じ）。
        ///        Initialize（World の前）と、毎フレームの頭（出力の大きさを合わせた後、Scene の更新の前）に呼ぶ。
        /// @brief 待てるスワップチェーンの合図を待ちながら窓のメッセージを処理し、最後にもう一度メッセージを処理する（周回の頭。入力を読む前に待つ。Backlog 14）。
        ///        待てないとき、最小化の間、描画が止まった後は待たない。待っている間にメッセージが来たら処理して待ち続ける（リサイズ・終了で固まらない）。
        ///        念のための上限（kFrameLatencyWaitLimitMilliseconds）で抜ける。
        /// @return 終わる頼み（WM_QUIT）が来たら false
        [[nodiscard]] bool WaitForFrameLatencyAndProcessMessages();

        /// @brief このフレームの Present の後に、フレームの流れの測りを入れる（Backlog 14）。
        void UpdateFrameLatencyMeasurements();
        /// @brief このフレームの重さ（GPU のフレーム全体の時間と、CPU の仕事の時間の大きいほう）を PresentIntervalController に渡し、返った同期の間隔を
        ///        GraphicsDevice に当てる（VSync を切っている間は判断を止める）。周回の終わりに呼ぶ。
        void UpdatePresentInterval();

        void UpdateViewport();

#if ENGINE_DEBUG_TOOLS
        /// @brief Draw の後に、読み直しの頼みがあれば、標準のシェーダーを読み直して結果を覚える。
        void ReloadPendingShaders();

        /// @brief □（停止）のフレームに、▷ の時に取っておいた Scene の作り直しを予約する（再生の間に入った切り替えの予約は、Warn を出さずに捨てる。8c-2b）。
        ///        取っておいた Scene が無ければ（CreateFreshCopy が nullptr の Scene）、Warn を 1 回出して、作り直さずに止める（このときは、再生の間に入った
        ///        切り替えの予約を捨てない。作り直さない Scene は、頼んだ切り替えを頼み直さないことがあるため。予約は停止の間でも、裏読みが済めば入る）。
        void RequestSceneResetForStop();

        /// @brief □ で戻した Scene に、▷ の時の保存していない変更の印を置く（Scene の切り替えのすぐ後に、毎フレーム呼ぶ）。
        /// @note  Scene の印だけ。Material の資産は MaterialPlaySnapshot が戻し（R2）、閉じる時は SceneFileCommands::CollectQuitMaterials が数える（R7）。
        void RestoreUnsavedEditsAfterStop();

        /// @brief 切り替えの後に、□ のための Scene を取っておく（m_shouldCaptureSceneForStop が立っていて、今の Scene があるときだけ。8c-2b）。
        void CaptureSceneForStopIfNeeded();

        /// @brief メニューの帯に Engine の項目を足す（ファイル > 終わる、窓 > Engine の窓の出し入れと配置と言語、ヘルプ > この版について・README を開く。
        ///        エンジン化の E0b）。Debug の窓を全部作った後に、Initialize が 1 回呼ぶ。
        /// @param readmePath リポジトリの README.md（無ければ「README を開く」を押せなくする）
        void RegisterEditorMenuItems(const std::filesystem::path& readmePath);

        /// @brief 場面の物の操作の頼み（階層の右クリック、キー、メニューの帯）を行い、元に戻すの列に積む。した物を階層で選び、場面を変えた印を立てる（エンジン化の E3 ①）。
        void ApplySceneEdit(const SceneEditRequest& request);

        /// @brief インスペクターに出している Material の資産の、保存していない印と「保存」を押せるかを置く（M2）。
        /// @param isForced 前に比べてから 0.5 秒たっていなくても、ファイルと比べ直す（選んだ時・直した時・保存の後）
        void RefreshInspectedMaterialState(bool isForced);
#endif

        ApplicationSettings m_settings;
        ComApartment m_comApartment; ///< COM（WIC などが要る）。メンバの後片付けの順でも最後に終わるように、資源を持つメンバより前に置く
        std::unique_ptr<Input> m_input;
        std::unique_ptr<InputActions> m_inputActions; ///< 名前付きの操作（Input を借りる。EngineServices に貸す）
        std::unique_ptr<SaveStore> m_saveStore;       ///< 設定とセーブ（利用者のフォルダ。EngineServices に貸す。8b）
        std::unique_ptr<Window> m_window;
        std::unique_ptr<GraphicsDevice> m_graphicsDevice;
        std::unique_ptr<AssetManager> m_assetManager;               ///< Game の資産（EngineServices に貸す）
        std::unique_ptr<ImageWriter> m_imageWriter;                 ///< スクリーンショットを PNG に書く（WIC。作れなくても起動は続ける）
        std::unique_ptr<ModelPhysicsRuntime> m_modelPhysicsRuntime; ///< 揺れもの（Jolt）のプロセスに 1 回の準備（EngineServices に貸す。準備に失敗した物も貸す）
        std::unique_ptr<AudioSystem> m_audioSystem;                 ///< 音（XAudio2。EngineServices に貸す。初期化に失敗した物も貸す）
#if ENGINE_DEBUG_TOOLS
        std::unique_ptr<DebugDraw> m_debugDraw; ///< デバッグの線（DebugLinePass、EngineServices、SceneDebugPanel に貸す）
        std::unique_ptr<EditorPicking> m_editorPicking; ///< Scene の窓のクリックで物を選ぶ口と、選んだ物の縁の口（EditorPickPass、階層とインスペクターに貸す。レーン E）
#endif
        std::unique_ptr<RenderSystem> m_renderSystem;
        std::unique_ptr<GpuCompute> m_gpuCompute; ///< Game の計算の口（RenderSystem と EngineServices に貸す。9e4）
#if ENGINE_DEBUG_TOOLS
        std::unique_ptr<DebugImGuiSystem> m_debugImGuiSystem;             ///< ImGui の土台（ImGuiPass は RenderSystem が持つ）
        std::unique_ptr<GameViewPanel> m_gameViewPanel;                   ///< Game の窓（RenderSystem の最後の的を出し、中身の大きさに出力を合わせる元。8c-1）
        std::unique_ptr<SceneViewPanel> m_sceneViewPanel;                 ///< Scene の窓（RenderSystem の編集用の的を出し、中身の大きさに編集用の出力を合わせる元。編集用のカメラの姿勢を持つ。8c-2）
        std::unique_ptr<SceneDebugPanel> m_sceneDebugPanel;               ///< 階層とインスペクターの窓
        std::unique_ptr<AssetDebugPanel> m_assetDebugPanel;               ///< 資産の窓（AssetManager と AudioSystem を借りる）
        std::unique_ptr<RenderTargetDebugPanel> m_renderTargetDebugPanel; ///< 途中の的の窓（RenderSystem を借りる。9e1 の a⑤）
        std::unique_ptr<GpuMemoryDebugPanel> m_gpuMemoryDebugPanel;       ///< VRAM の窓（GraphicsDevice を借りる。Backlog 13）
        std::unique_ptr<FrameLatencyDebugPanel> m_frameLatencyDebugPanel; ///< フレームの流れの窓（GraphicsDevice と m_frameLatencyMeter を借りる。Backlog 14）
        std::unique_ptr<RenderGraphDebugPanel> m_renderGraphDebugPanel;   ///< Render Graph の窓（RenderSystem を借りる。Backlog 16）
        std::unique_ptr<LogPanel> m_logPanel;                             ///< ログの窓（Logger の溜めを出す。8c-1）
        std::unique_ptr<ProjectPanel> m_projectPanel;                     ///< プロジェクトの窓（リポジトリの Assets と EngineAssets と利用者のフォルダの木。AssetManager と AudioSystem を借りる。8c-3）
        std::unique_ptr<EditorIcons> m_editorIcons;                       ///< Debug の道具のアイコンのテクスチャ（窓と帯が借りる。8c-2c）
        std::unique_ptr<PlayModeToolbar> m_playModeToolbar;               ///< 画面の一番上の帯の中身（再生と停止の印とショートカット。8c-2b）
        std::unique_ptr<AboutWindow> m_aboutWindow;                       ///< 「この版について」の窓（ヘルプのメニュー。エンジン化の E0b）
        std::unique_ptr<ProjectSettingsWindow> m_projectSettingsWindow;   ///< 「編集 > プロジェクトの設定」の窓（配置の頼み 2026-11-25 の ②）
        std::unique_ptr<ProfilerWindow> m_profilerWindow;                 ///< 「窓 > 分析 > プロファイラー」の窓（同じ）
        std::unique_ptr<InputDebugWindow> m_inputDebugWindow;             ///< 「窓 > 分析 > 入力の様子」の窓（同じ）
        std::unique_ptr<WetnessDebugWindow> m_wetnessDebugWindow;         ///< 「窓 > 分析 > 濡れ」の窓（濡れの仕組みの wt5）
        std::unique_ptr<LightingDebugWindow> m_lightingDebugWindow;       ///< 「窓 > 描画 > 光」の窓（同じ）
        IGame* m_runningGame = nullptr;                                   ///< Run の間の Game（「ファイル > 設定を保存」で OnBeforeSaveSettings を呼ぶ。借用）
        std::unique_ptr<SceneFileCommands> m_sceneFileCommands;           ///< Scene のファイルの操作（新しい・開く・保存・名前を付けて保存・最近の Scene・保存していない変更の確かめ。エンジン化の E2 ⑤）
        std::unique_ptr<ComponentFileCommands> m_componentFileCommands;   ///< プロジェクトの窓の「作る > C++ の Component」（雛形を書き、Game の .vcxproj に足す。作った物の名前の C4）
        GameQuitRequest m_gameQuitRequest;                                ///< ゲームの終わる頼み（RequestQuit。フレームの終わりに 1 回だけ見る）
        PlayModeState m_playMode;                                         ///< 再生と停止の状態（Initialize で、起動のときの状態にする。フレームの頭で BeginFrame。8c-2b）
        GameViewState m_gameViewState;                                    ///< Game の窓の最大表示の状態（GameViewPanel が頼みを出し、フレームの頭で BeginFrame）
        SceneEditTools m_sceneEditTools;                                  ///< Scene の窓の道具の値（SceneViewPanel と SceneDebugPanel が借りる。保存しない。8c-2c）
        std::vector<JsonValue> m_objectClipboard;                         ///< 写した物の木（Ctrl+C。エディターの中だけ。OS のクリップボードには入れない。エンジン化の E3 ⑤）
        EditorCommandHistory m_editorCommands;                            ///< 元に戻すの列（場面の切り替えと ▷・□ で空にする。エンジン化の E3 ①。問 4 の A）
        GameObjectHandle m_createdForRename;                              ///< 前の頼みで作った物（次の頼みが、この物の名前を変える時だけ「作る」にまとめる。C1）
        std::size_t m_undoCountAfterCreate = 0;                           ///< m_createdForRename を作った直後の、元に戻すの列の数（C1）
        std::chrono::steady_clock::time_point m_inspectedMaterialCheckTime; ///< インスペクターの Material をファイルと比べた時（既定の値なら次に比べる。M2）
        bool m_isInspectedMaterialUnsaved = false;                        ///< その結果（ファイルと違うか）
        std::chrono::steady_clock::time_point m_unsavedMaterialMarksTime; ///< プロジェクトの窓の木の、保存していない Material の印を見直した時（既定の値なら次に見直す。M3）
        bool m_wasStoppedForCommands = true;                              ///< 前のフレームが停止の間だったか（▷・□ を見つけて、元に戻すの列を空にする）
        UnsavedEditsAcrossPlay m_unsavedEditsAcrossPlay;                  ///< ▷ の時の、保存していない変更の印（□ で戻した Scene に置く）
        const Scene* m_sceneRestoredForStop = nullptr;                    ///< □ で予約した、▷ の時の写しの Scene（比べるだけで触らない。当てたら空にする）
        bool m_isEditorQuitAsked = false;                                 ///< メニューの「終わる」を選んだか、2 段目で見送ったか（窓を閉じる頼みと同じ所で見る）
        EditorQuitPlan m_quitPlan;                                        ///< 閉じる頼みの二段の確かめ（1 段目で予定にし、フレームの終わりの 2 段目で決める）
        const Scene* m_sceneOfEdits = nullptr;                            ///< 場面を変えた印（SceneEditTools::m_hasUnsavedSceneEdits）が指す場面（比べるだけで触らない。替わったら印を下ろす。レーン J）
        std::unique_ptr<Scene> m_sceneForStop;                            ///< □ で作り直す Scene（▷ の後の、切り替えの後の Scene の CreateFreshCopy。まだ OnLoad を呼んでいない。8c-2b）
        std::unique_ptr<MaterialPlaySnapshot> m_materialPlaySnapshot;     ///< ▷ の時の Material の資産の値（m_sceneForStop を取った時に覚え、□ で戻して比べる。AssetManager より先に壊す）
        bool m_shouldCaptureSceneForStop = false;                         ///< m_sceneForStop を、次に Scene がある切り替えの後で取るか（▷ のフレームと、再生で起動したとき）
        bool m_hasWarnedSceneNotResettable = false;                       ///< 作り直せない Scene の □ を Warn で知らせたか（1 回だけ）
#endif
        FrameLatencyMeter m_frameLatencyMeter;            ///< フレームの流れの測り（待機・フェンスの待ち・入力から表示までの遅れ。Backlog 14）
        std::int64_t m_frameInputQpc = 0;                  ///< このフレームの入力を読み終えた時刻（QueryPerformanceCounter。0 はまだ無い）
        PresentIntervalController m_presentIntervalController; ///< VSync のときの Present の同期の間隔を決める（settings.json の graphics.presentInterval）
        unsigned int m_displayRefreshRate = 0;             ///< 窓のある画面の書き換えの速さ（Hz。UpdatePresentInterval が毎フレーム Window から読む）
        std::int64_t m_frameLatencyLogQpc = 0;             ///< フレームの流れの 1 行を最後に書いた時刻（m_shouldLogFrameLatency のとき）
        std::int64_t m_frameLatencyWaitBalance = 0;        ///< 待機の合図の貸し借り（正 = 余り、負 = 取りすぎ。-kFrameCount〜kFrameCount。Backlog 14）
        std::uint32_t m_frameLatencyLastPresentCount = 0;  ///< 前の周に見た Present の番号（GetLastPresentCount）
        bool m_hasTakenFrameLatencySignal = false;         ///< 前の周の待ちで合図を取ったか
        bool m_shouldLogFrameLatency = false;              ///< フレームの流れの 1 行を 1 秒ごとにファイルのログに書くか（FW12_LATENCY_LOG。Backlog 14）
        std::unique_ptr<GpuMemorySceneLog> m_gpuMemorySceneLog; ///< Scene の切り替えの前後の VRAM の 1 行（FW12_VRAM_LOG が 1 のときだけある。Backlog 13）
        std::unique_ptr<PrefabLibrary> m_prefabLibrary; ///< 読んだプレハブ（World より先に作り、World の後に壊す。EngineServices::GetPrefabs で貸す。エンジン化の E2 ⑥）
        std::unique_ptr<World> m_world;
        std::unique_ptr<RenderFrame> m_renderFrame; ///< 1 フレーム分の描画の入力（World::CollectRender が埋め、RenderSystem::Draw が読む）
        ViewportInfo m_viewport;                    ///< 画面の大きさ（UpdateViewport。EngineServices に貸す。8c-1）
        QualitySettings m_qualitySettings;          ///< 描画の品質の設定（settings.json の graphics.lodBias から。EngineServices に貸す。DOD-2a の ③）
        bool m_isInitialized = false;
        bool m_isQuitRequested = false; ///< メインループを抜けるか（QuitMainLoop が立てる）

        std::unique_ptr<RegressionRun> m_regression;               ///< 性能と描画の回帰テスト（組のファイルがあるときだけ。Backlog の 11）
        double m_initializeMilliseconds = -1.0;                    ///< Initialize の時間（回帰テストの run.json に書く）
        double m_regressionProcessToFirstFrameMilliseconds = -1.0; ///< プロセスが始まってから最初のフレームを描き終えるまで（回帰テストの run.json に書く）

        EngineSettings m_engineSettings;                      ///< 今当てている設定（settings.json から読んだ値か、最後に SaveSettings で集めた値）
        std::optional<PendingScreenshot> m_pendingScreenshot; ///< このフレームの撮る頼み（Draw の後に書いて空にする）
#if ENGINE_DEBUG_TOOLS
        bool m_isShaderReloadRequested = false;                     ///< このフレームの読み直しの頼み（Draw の後に読み直して消す）
        std::optional<ShaderReloadResult> m_lastShaderReloadResult; ///< 最後の読み直しの結果（窓に出す）
#endif
    };
} // namespace Engine
