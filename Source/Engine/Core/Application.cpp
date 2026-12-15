#include "Engine/Core/Application.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <format>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include <Windows.h>

#include "Engine/Core/GpuMemorySceneLog.h"
#include "Engine/Core/IGame.h"
#include "Engine/Core/RegressionRun.h"
#include "Engine/Core/ScreenshotFiles.h"
#include "Engine/Core/StandardRenderPasses.h"
#include "Engine/Graphics/Animation/ModelPhysicsRuntime.h"
#include "Engine/Graphics/GpuCompute.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/Resources/AssetManager.h"
#include "Engine/Graphics/Resources/ImageData.h"
#include "Engine/Graphics/Resources/ImageWriter.h"
#include "Engine/Platform/Audio/AudioSystem.h"
#include "Engine/Platform/CrashLog.h"
#include "Engine/Platform/Input.h"
#include "Engine/Platform/InputActions.h"
#include "Engine/Platform/SaveStore.h"
#include "Engine/Platform/SystemInfo.h"
#include "Engine/Platform/Time.h"
#include "Engine/Platform/Window.h"
#include "Engine/Render/FrameTimings.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/Reflection/TypeRegistry.h" // 登録した Component の型の数を起動のログに出す（エンジン化の E1）
#include "Engine/Scene/DataScene.h" // Scene のファイルの場面（エンジン化の E2 ④）
#include "Engine/Scene/Serialization/MaterialFile.h" // Material の資産の読み手（エンジン化の E2 ③）
#include "Engine/Scene/PrefabLibrary.h"
#include "Engine/Scene/SceneManager.h"
#include "Engine/Scene/World.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/FileRead.h"
#include "Engine/Utility/FileWrite.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"
#if ENGINE_DEBUG_TOOLS
#include "Engine/DebugTools/AboutWindow.h"
#include "Engine/DebugTools/InputDebugWindow.h"
#include "Engine/DebugTools/WetnessDebugWindow.h"
#include "Engine/DebugTools/LightingDebugWindow.h"
#include "Engine/DebugTools/ProfilerWindow.h"
#include "Engine/DebugTools/ProjectSettingsWindow.h"
#include "Engine/DebugTools/AssetDebugPanel.h"
#include "Engine/DebugTools/BuildInfo.h"
#include "Engine/DebugTools/FrameLatencyDebugPanel.h"
#include "Engine/DebugTools/GpuMemoryDebugPanel.h"
#include "Engine/DebugTools/RenderGraphDebugPanel.h"
#include "Engine/DebugTools/RenderTargetDebugPanel.h"
#include "Engine/DebugTools/DebugImGuiSystem.h"
#include "Engine/DebugTools/EditorIcons.h"
#include "Engine/DebugTools/EditorMenu.h"
#include "Engine/DebugTools/ExternalEditor.h"
#include "Engine/DebugTools/GameViewPanel.h"
#include "Engine/DebugTools/LogPanel.h"
#include "Engine/DebugTools/PlayModeToolbar.h"
#include "Engine/DebugTools/ProjectPanel.h"
#include "Engine/DebugTools/SceneDebugPanel.h"
#include "Engine/Graphics/Material.h"
#include "Engine/Platform/AssetFileStore.h"
#include "Engine/Platform/UserDataFolder.h"
#include "Engine/DebugTools/SceneFileCommands.h"
#include "Engine/DebugTools/ComponentFileCommands.h"
#include "Engine/DebugTools/ScenePlacement.h" // プロジェクトの窓の「場面に置く」「選んだ物に付ける」（9m7）
#include "Engine/DebugTools/SceneViewPanel.h"
#include "Engine/Scene/Serialization/SceneFile.h" // 写す（物の木。エンジン化の E3 ⑤）
#include "ThirdParty/imgui/imgui.h" // メニューの帯の「Component」の一覧（エンジン化の E3 ③）
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/MeshletResources.h"
#include "Engine/Render/DebugDraw.h"
#include "Engine/Render/EditorPicking.h"
#include "Engine/Render/PathTracePass.h"
#include "Engine/Scene/Components/Animator.h" // 階層で選んでいる物が、骨のある Animator を持つか（9m7）
#include "Engine/Scene/Components/MeshRenderer.h" // 選んだ物の塊の球の線（DOD-2 の ⑫b）
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Scene.h" // □ のために取っておく Scene（CreateFreshCopy。8c-2b）
#endif

namespace Engine {
    namespace {
#if ENGINE_DEBUG_TOOLS
        /// @brief settings.json の言語の文字列を DebugLanguage にする（EngineSettings::FromJson が japanese か english に収めてある）。
        [[nodiscard]] DebugLanguage ToDebugLanguage(std::string_view language) { return language == EngineSettings::kLanguageEnglish ? DebugLanguage::English : DebugLanguage::Japanese; }

        /// @brief DebugLanguage を settings.json の言語の文字列にする。
        [[nodiscard]] std::string_view ToSettingsLanguage(DebugLanguage language) { return language == DebugLanguage::English ? EngineSettings::kLanguageEnglish : EngineSettings::kLanguageJapanese; }
#endif

        /// @brief settings.json が無いときと、項目が無いときの値（ApplicationSettings の窓の大きさと VSync と MSAA のサンプルの数と言語。音量は 1）。
        [[nodiscard]] EngineSettings MakeDefaultEngineSettings(const ApplicationSettings& settings) {
            EngineSettings defaults;
            defaults.m_windowWidth = settings.m_window.m_clientWidth;
            defaults.m_windowHeight = settings.m_window.m_clientHeight;
            defaults.m_isFullscreen = settings.m_window.m_isFullscreen; // 全画面と最大化も、settings.json が無いとき（初回）の既定（8d。レビュー）
            defaults.m_isMaximized = settings.m_window.m_isMaximized;
            defaults.m_isVSyncEnabled = settings.m_isVSyncEnabled;
            defaults.m_msaaSampleCount = EngineSettings::ClampMsaaSampleCount(static_cast<int>(settings.m_msaaSampleCount));
#if ENGINE_DEBUG_TOOLS
            defaults.m_debugLanguage = std::string(ToSettingsLanguage(settings.m_debugLanguage));
#endif
            return defaults;
        }

        /// @brief World の 1 フレームの CPU の時間を、描画の時間の区切りの形にする（名前は FrameTimings の区切りの名前。CPU だけの区切り。DOD-1 の ①）。
        [[nodiscard]] std::array<FrameTimingSample, 8> MakeWorldTimingSamples(const WorldTimings& timings) {
            return { {
                { L"SceneStart", timings.m_startMilliseconds },
                { L"SceneFixedUpdate", timings.m_fixedUpdateMilliseconds },
                { L"ScenePhysics", timings.m_physicsMilliseconds },
                { L"SceneUpdate", timings.m_updateMilliseconds },
                { L"SceneCoroutines", timings.m_coroutineMilliseconds },
                { L"SceneLateUpdate", timings.m_lateUpdateMilliseconds },
                { L"SceneFlush", timings.m_flushMilliseconds },
                { L"SceneCollect", timings.m_collectMilliseconds },
            } };
        }

        /// @brief プロセスが始まってからの ms（GetProcessTimes の作られた時刻から。取れなければ空）。
        [[nodiscard]] std::optional<double> TryGetMillisecondsSinceProcessStart() {
            FILETIME creation{};
            FILETIME exit{};
            FILETIME kernel{};
            FILETIME user{};
            FILETIME current{};
            if (::GetProcessTimes(::GetCurrentProcess(), &creation, &exit, &kernel, &user) == 0) {
                return std::nullopt;
            }
            ::GetSystemTimePreciseAsFileTime(&current);
            const auto toTicks = [](const FILETIME& time) { return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime; };
            const std::uint64_t creationTicks = toTicks(creation);
            const std::uint64_t currentTicks = toTicks(current);
            if (currentTicks < creationTicks) {
                return std::nullopt;
            }
            return static_cast<double>(currentTicks - creationTicks) / 10000.0; // 100 ns の刻み
        }

#if ENGINE_DEBUG_TOOLS
        /// @brief 選んだ物の Mesh の塊の囲む球を、線で描く（CPU の境界の写しから、多くて 512 個。メッシュシェーダーの無い GPU では Mesh に塊が無いので描かない。
        ///        DOD-2 の ⑫b。MeshRenderer の Mesh（LOD 0）だけ）。
        void DrawSelectedMeshletSpheres(const GameObject& object, DebugDraw& debugDraw) {
            constexpr std::size_t kMaxSpheres = 512;
            const MeshRenderer* const renderer = object.FindComponent<MeshRenderer>();
            const Mesh* const mesh = renderer != nullptr ? renderer->FindMesh() : nullptr;
            const MeshletResources* const meshlets = mesh != nullptr ? mesh->FindMeshletResources() : nullptr;
            if (meshlets == nullptr) {
                return;
            }
            const Matrix& world = object.GetTransform().GetWorldMatrix();
            // 半径はワールドの行列の、いちばん大きい軸の倍率で広げる（AS の試しと同じ）
            const Vector3 origin = world.TransformPoint(Vector3{});
            float scale = 0.0f;
            for (const Vector3& axis : { Vector3{ 1.0f, 0.0f, 0.0f }, Vector3{ 0.0f, 1.0f, 0.0f }, Vector3{ 0.0f, 0.0f, 1.0f } }) {
                scale = std::max(scale, (world.TransformPoint(axis) - origin).Length());
            }
            const std::span<const MeshletBounds> bounds = meshlets->GetDebugBounds();
            for (std::size_t index = 0; index < std::min(bounds.size(), kMaxSpheres); ++index) {
                // 隣の塊と見分けられるように、番号で 3 色を回す
                static constexpr std::array<Vector4, 3> kColors = { Vector4{ 0.2f, 0.9f, 1.0f, 1.0f }, Vector4{ 1.0f, 0.8f, 0.2f, 1.0f }, Vector4{ 0.9f, 0.3f, 1.0f, 1.0f } };
                debugDraw.Sphere(world.TransformPoint(bounds[index].m_center), bounds[index].m_radius * scale, kColors[index % kColors.size()]);
            }
        }
#endif
    } // namespace

    Application::Application() = default;

    Application::~Application() { Finalize(); }

    // 初期化の順: COM（ComApartment）→ Time → Input → InputActions → SaveStore（settings.json を読む）→ Window → GraphicsDevice → AssetManager → ImageWriter → ModelPhysicsRuntime → AudioSystem → DebugDraw → RenderSystem
    //             （AddStandardRenderPasses で、標準のパスのうちどの構成にもある物を足す）→ DebugImGuiSystem（AddStandardDebugRenderPasses で、
    //             デバッグの線のパスと ImGui のパスを足す）→ 最後の的（RenderSystem::CreateFinalTarget。8c-1）→ EditorIcons（8c-2c）→ GameViewPanel → SceneViewPanel → SceneDebugPanel → PlayModeToolbar
    //             → AssetDebugPanel → LogPanel → World → RenderFrame（DebugDraw、DebugImGuiSystem、最後の的、EditorIcons、GameViewPanel、SceneViewPanel、SceneDebugPanel、PlayModeToolbar、AssetDebugPanel、
    //             LogPanel は ENGINE_DEBUG_TOOLS のときだけ）
    // 終了の順は Finalize に、この逆の順で並べて書く（CPP-VOC-002）
    bool Application::Initialize(const ApplicationSettings& settings) {
        if (m_isInitialized) {
            return true;
        }
        if (!settings.IsValid()) {
            ENGINE_LOG_ERROR("failed: ApplicationSettings is invalid.");
            return false;
        }
        m_settings = settings;
        const std::chrono::steady_clock::time_point initializeStart = std::chrono::steady_clock::now();

        // ログのファイル（9e4b）: 利用者のフォルダの log.txt に、Warn と Error を書く（前の回の物は log.old.txt に残す）。ほかより先に開き、Main.cpp が出した行も書く。
        // 開けなくても止めない（Warn を出して、ファイルなしで続ける）
        (void)Logger::OpenFile(settings.m_userDataDirectory.native());
        // 性能と描画の回帰テストの組（Backlog の 11）。読めなければ起動しない（書き間違いの組で、ふだんの起動のまま測らないため）
        if (!LoadRegressionCase()) {
            return false;
        }
        // 落ちたときの 1 行（9e4b。ログのファイルを開いた後に置く）
        InstallCrashLog();
        {
            SYSTEMTIME startTime{};
            ::GetLocalTime(&startTime);
            // 構成の名前（_DEBUG を見るのは ENGINE_ASSERT_ENABLED を決める所だけ。FW12-DBG-001）。ENGINE_DEBUG_TOOLS の構成のうち、Debug だけに
            // 定義される ENGINE_D3D12_DEBUG_LAYER_BY_DEFAULT（Directory.Build.props）で、Debug と Development（最適化ありでエディターを使う構成。
            // エンジン化の E0 ③）を分ける
#if ENGINE_DEBUG_TOOLS && defined(ENGINE_D3D12_DEBUG_LAYER_BY_DEFAULT) && ENGINE_D3D12_DEBUG_LAYER_BY_DEFAULT
            constexpr std::string_view configuration = "Debug";
#elif ENGINE_DEBUG_TOOLS
            constexpr std::string_view configuration = "Development";
#else
            constexpr std::string_view configuration = "Release";
#endif
            ENGINE_LOG_INFO_TO_FILE(std::format("{} {} ({}), started {:04}-{:02}-{:02} {:02}:{:02}:{:02} (local time).", settings.m_gameName.empty() ? "unknown" : WideToUtf8(settings.m_gameName),
                settings.m_gameVersion.empty() ? "unknown" : WideToUtf8(settings.m_gameVersion), configuration, startTime.wYear, startTime.wMonth, startTime.wDay, startTime.wHour,
                startTime.wMinute, startTime.wSecond));
        }

        // 窓を作る前に、プロセスを Per-Monitor V2 の DPI に対応させる（8d。窓の大きさとスワップチェーンは物理の画素になり、100 % より大きい画面でもぼけない）。
        // COM（STA は隠れた窓を作る）より先に呼ぶ。対応できなくても止めない（DPI を知らないプロセスのまま、Windows が絵を引き伸ばす）
        const bool isDpiAware = settings.m_isDpiAware && TryEnablePerMonitorDpiAwareness();
        if (settings.m_isDpiAware && !isDpiAware) {
            ENGINE_LOG_WARN("failed: SetProcessDpiAwarenessContext (per-monitor v2). Windows scales the window on displays above 100%.");
        }
        // 起動のときの機器の情報（9e4b。OS、CPU とメモリ、画面。DPI の対応の後に集める。ログのファイルにも書く）
        for (const std::string& line : DescribeSystemInfo(QuerySystemInfo())) {
            ENGINE_LOG_INFO_TO_FILE(line);
        }

        // COM は、ほかのサブシステムより先に初期化する（WIC（AssetManager が画像を読み、ImageWriter が PNG を書くのに使う）などの COM のオブジェクトを使う物より先）
        if (!m_comApartment.Initialize()) {
            Finalize();
            return false;
        }

        Time::Reset();

        m_input = std::make_unique<Input>();
        m_inputActions = std::make_unique<InputActions>(*m_input);

        // 設定とセーブ（利用者のフォルダ。FW12-SAV-002）。窓を作る前に settings.json を読み、窓の大きさと VSync と言語に当てる（音量は AudioSystem の後）
        m_saveStore = std::make_unique<SaveStore>();
        if (!m_saveStore->Initialize(settings.m_userDataDirectory)) {
            Finalize();
            return false;
        }
        LoadEngineSettings(settings);

        WindowDesc windowDesc = settings.m_window;
        windowDesc.m_clientWidth = m_engineSettings.m_windowWidth;
        windowDesc.m_clientHeight = m_engineSettings.m_windowHeight;
        // 最大化と全画面で終えた窓は、その形で出す（8d。全画面はスワップチェーンを作る前に入るので、スワップチェーンは全画面の大きさで作る）
        windowDesc.m_isMaximized = m_engineSettings.m_isMaximized;
        windowDesc.m_isFullscreen = m_engineSettings.m_isFullscreen;
        m_window = std::make_unique<Window>();
        if (!m_window->Initialize(settings.m_instance, windowDesc, settings.m_cmdShow)) {
            Finalize();
            return false;
        }
        m_window->SetInput(m_input.get());
        ENGINE_LOG_INFO_TO_FILE(std::format("DPI awareness: {}. The window is on a display at {} DPI ({:.0f}%).", isDpiAware ? "per-monitor v2" : "unaware", m_window->GetDpi(),
            m_window->GetDpiScale() * 100.0f));

        GraphicsDeviceDesc graphicsDesc;
        graphicsDesc.m_window = m_window->GetNativeHandle();
        graphicsDesc.m_width = m_window->GetClientWidth();
        graphicsDesc.m_height = m_window->GetClientHeight();
        graphicsDesc.m_isVSyncEnabled = m_engineSettings.m_isVSyncEnabled; // settings.json の値（無ければ ApplicationSettings の値）
        // 入力の遅れを抑える DXGI のフレーム待機（settings.json の graphics.frameLatencyWaitable と maxFrameLatency。既定は切る。Backlog 14）
        graphicsDesc.m_isFrameLatencyWaitable = m_engineSettings.m_isFrameLatencyWaitable;
        graphicsDesc.m_maxFrameLatency = static_cast<std::uint32_t>(m_engineSettings.m_maxFrameLatency);
        // VSync のときの同期の間隔の選び（settings.json の graphics.presentInterval。既定は自動。GraphicsDevice へは周回の UpdatePresentInterval が当てる）
        m_presentIntervalController.SetMode(m_engineSettings.m_presentInterval);
        // 物の表を GPU Upload Heap に置くか（settings.json の graphics.gpuUploadHeap。既定は切る。Backlog 15）
        graphicsDesc.m_isGpuUploadHeapEnabled = m_engineSettings.m_isGpuUploadHeapEnabled;
#if ENGINE_DEBUG_TOOLS
        graphicsDesc.m_isGpuBasedValidationEnabled = settings.m_isGpuBasedValidationEnabled;
        graphicsDesc.m_isDebugLayerEnabled = settings.m_isD3D12DebugLayerEnabled;
#endif
        m_graphicsDevice = std::make_unique<GraphicsDevice>();
        if (!m_graphicsDevice->Initialize(graphicsDesc)) {
            Finalize();
            return false;
        }

        // Game のシェーダー（AssetManager::LoadShader。8h）が Engine の標準の .hlsl と組めるように、Engine のシェーダー（.cso）のフォルダも渡す（RenderSystem と同じ EngineAssets/Shaders）
        m_assetManager = std::make_unique<AssetManager>();
        // 画像の変換の置き場は利用者のフォルダの下（消しても、次に読むときに作り直す。FW12-SAV-002。Backlog の 18）
        std::filesystem::path textureCacheFolder;
        if (!settings.m_isAssetCacheEnabled) {
            ENGINE_LOG_INFO("Texture cache: off (FW12_ASSET_CACHE=0).");
        }
        else if (!settings.m_userDataDirectory.empty()) {
            textureCacheFolder = settings.m_userDataDirectory / "Cache" / "Texture";
        }
        if (!m_assetManager->Initialize(*m_graphicsDevice, settings.m_projectAssetRoot, settings.m_engineAssetRoot / "Shaders", textureCacheFolder)) {
            Finalize();
            return false;
        }
        // Material の資産（.material.json）の読み手（Scene の層の欄の表で読む。エンジン化の E2 ③）
#if ENGINE_DEBUG_TOOLS
        // エディターは、▷ の後に読んだ資産の値も覚える（覚える部品がまだ無い間と、もう無い時は、何もしない。読み手は AssetManager::Finalize が外す）
        InstallMaterialFileReader(*m_assetManager, [this](const std::filesystem::path& path, const JsonValue& json, const std::shared_ptr<Material>& material) {
            if (m_materialPlaySnapshot != nullptr) {
                m_materialPlaySnapshot->OnMaterialRead(path, json, material);
            }
        });
#else
        InstallMaterialFileReader(*m_assetManager);
#endif
        // 粗い LOD の段の置き場（利用者のフォルダの下。消しても、次に頼んだときに作り直す。DOD-2 の ⑥）
        if (!settings.m_userDataDirectory.empty()) {
            m_assetManager->SetMeshLodCacheFolder(settings.m_userDataDirectory / "Cache" / "MeshLod");
        }

        // スクリーンショットを PNG に書く（WIC）。作れなくても止めない（Error は Initialize が出してある。その間に撮る頼みが来たら、書くときに Error を出す）
        m_imageWriter = std::make_unique<ImageWriter>();
        [[maybe_unused]] const bool isImageWriterReady = m_imageWriter->Initialize();

        // 揺れもの（PMX の剛体とジョイント）の Jolt Physics の準備。失敗しても止めない（Error は Initialize が出してある。準備の無い物も
        // EngineServices で貸し、Animator は IsInitialized を見て、Error を 1 回出して揺らさない）
        m_modelPhysicsRuntime = std::make_unique<ModelPhysicsRuntime>();
        [[maybe_unused]] const bool isModelPhysicsReady = m_modelPhysicsRuntime->Initialize();

        // 音（XAudio2）。COM の後に作る。音の機器が無くても止めない（Warn か Error は Initialize が出してある。初期化していない物も
        // EngineServices で貸し、その口は何もしない）
        m_audioSystem = std::make_unique<AudioSystem>();
        [[maybe_unused]] const bool isAudioReady = m_audioSystem->Initialize();
        // 音量は settings.json の値（初期化に失敗した AudioSystem も、値は覚える）
        m_audioSystem->SetMasterVolume(m_engineSettings.m_masterVolume);
        m_audioSystem->SetBusVolume(AudioBus::Music, m_engineSettings.m_musicVolume);
        m_audioSystem->SetBusVolume(AudioBus::Effects, m_engineSettings.m_effectsVolume);

#if ENGINE_DEBUG_TOOLS
        m_debugDraw = std::make_unique<DebugDraw>();
#endif

        // 標準のパスの並びと理由は、StandardRenderPasses.h に書く。Game のパス（IGame::OnInitialize は Run の頭）より先に足す
        m_renderSystem = std::make_unique<RenderSystem>();
        // 場面の的の MSAA のサンプルの数は settings.json の値（無ければ ApplicationSettings の値。この GPU が扱えない数は、RenderSystem が下げて Warn を出す。9aa）
        // PSO のディスクのキャッシュは利用者のフォルダに置く（FW12-SAV-002。12）
        const std::filesystem::path pipelineCachePath = settings.m_isPipelineCacheEnabled ? settings.m_userDataDirectory / "PipelineCache.bin" : std::filesystem::path();
        if (!settings.m_isPipelineCacheEnabled) {
            ENGINE_LOG_INFO("Pipeline cache: off (FW12_PIPELINE_CACHE=0).");
        }
        if (!m_renderSystem->Initialize(*m_graphicsDevice, settings.m_engineAssetRoot / "Shaders", static_cast<std::uint32_t>(m_engineSettings.m_msaaSampleCount), m_assetManager.get(),
                pipelineCachePath) ||
            !AddStandardRenderPasses(*m_renderSystem)) {
            Finalize();
            return false;
        }
        // Game の計算の口（9e4）。Component は EngineServices::GetGpuCompute で頼みを積み、RenderSystem が Draw の前の束で記録する
        m_gpuCompute = std::make_unique<GpuCompute>();
        m_gpuCompute->Initialize(*m_graphicsDevice);
        m_renderSystem->SetGpuCompute(m_gpuCompute.get());
        // 後処理を Render Graph の道で描くか（Backlog 16。settings.json の graphics.renderGraph。Debug の Render Graph の窓でその回だけ切り替えられる）
        m_renderSystem->SetRenderGraphEnabled(m_engineSettings.m_isRenderGraphEnabled);
        // 不透明の物をメッシュシェーダーの道で描くか（DOD-2 の ⑩。settings.json の graphics.meshShaderPath。Debug のプロファイラーの窓で変えられる）
        m_renderSystem->SetMeshShaderPathMode(m_engineSettings.m_meshShaderPath);
#if ENGINE_DEBUG_TOOLS
        // ImGuiPass は ImGui のコンテキストが要るので、デバッグ表示のパス（DebugLinePass → ImGuiPass）は DebugImGuiSystem の後に足す
        m_debugImGuiSystem = std::make_unique<DebugImGuiSystem>();
        // Scene の窓のクリックで物を選ぶ口（レーン E。番号の的のパスと、階層とインスペクターが借りる）
        m_editorPicking = std::make_unique<EditorPicking>();
        m_editorPicking->Initialize(*m_graphicsDevice);
        if (!m_debugImGuiSystem->Initialize(*m_window, *m_graphicsDevice, settings.m_imGuiIniPath, ToDebugLanguage(m_engineSettings.m_debugLanguage)) ||
            !AddStandardDebugRenderPasses(*m_renderSystem, *m_debugDraw, *m_editorPicking)) {
            Finalize();
            return false;
        }
        // Debug の画面の倍率は、窓のある画面の拡大率（8d。最初の NewFrame の前に当てる。imgui.ini に残した倍率と違えば、最初の NewFrame が選んでいる配置を作り直す）
        m_debugImGuiSystem->SetDpiScale(m_window->GetDpiScale());
        // Debug の出力は最後の的（8c-1）。それを読む ImGuiPass を足した後に作り、Game の窓に出す（窓の既定の場所は、パネルが作るときに登録する）
        if (!m_renderSystem->CreateFinalTarget()) {
            Finalize();
            return false;
        }
        // Debug の道具のアイコン（8c-2c）。窓と帯が借りるので、窓の前に作る（実行ファイルの隣の EngineAssets/Editor/Icons の PNG。読めない印は Warn を 1 回出して、文字か図形で出す）
        m_editorIcons = std::make_unique<EditorIcons>();
        m_editorIcons->Initialize(*m_graphicsDevice, settings.m_engineAssetRoot / "Editor" / "Icons");
        // Game の窓の最大表示の状態（Game の窓の帯の印と選びと、Shift + Space が頼みを出す）は、起動のたびに「最大表示でない」から始める
        m_gameViewState = GameViewState{};
        m_gameViewPanel = std::make_unique<GameViewPanel>(*m_debugImGuiSystem, *m_renderSystem, *m_editorIcons, *m_audioSystem, m_gameViewState);
        // Scene の窓（8c-2）は、Game の窓の後に作る（既定の配置で、同じ真ん中の場所の、Game の右のタブになる）。編集用の的は、窓が最初に見えた次のフレームに作る
        // Scene の窓と、階層とインスペクターは、道具の値（手・移動・回転・拡大など。8c-2c）を共有する
        m_sceneEditTools = SceneEditTools{};
        m_sceneViewPanel = std::make_unique<SceneViewPanel>(*m_debugImGuiSystem, *m_renderSystem, m_sceneEditTools, *m_editorIcons);
        m_sceneDebugPanel = std::make_unique<SceneDebugPanel>(*m_debugImGuiSystem, *m_debugDraw, *m_gameViewPanel, *m_sceneViewPanel, m_sceneEditTools, *m_editorIcons, *m_editorPicking);
        m_sceneDebugPanel->SetCommandHistory(&m_editorCommands); // 欄の値の変更も、元に戻すの列に積む（エンジン化の E3 ②）
        // 再生と停止の状態と、一番上の帯の中身（8c-2b）。起動のときの状態は、Main.cpp が環境変数から決めた値
        m_playMode = PlayModeState(settings.m_shouldStartPlaying ? PlayState::Playing : PlayState::Stopped);
        m_playModeToolbar = std::make_unique<PlayModeToolbar>(*m_debugImGuiSystem, *m_editorIcons, settings.m_fixedDeltaTime);
        // 再生で起動したときは、最初の Scene を □ のために取っておく（最初の Scene は、Run の最初のフレームの切り替えで入る）
        m_shouldCaptureSceneForStop = settings.m_shouldStartPlaying;
        m_assetDebugPanel = std::make_unique<AssetDebugPanel>(*m_debugImGuiSystem, *m_assetManager, *m_audioSystem);
        // 途中の的の窓（9e1 の a⑤。4 列の配置では Scene の隣のタブ、従来の配置では資産とログの間のタブになる。起動時から出す）
        m_renderTargetDebugPanel = std::make_unique<RenderTargetDebugPanel>(*m_debugImGuiSystem, *m_renderSystem);
        // VRAM の窓（Backlog 13。途中の的の右のタブ）
        m_gpuMemoryDebugPanel = std::make_unique<GpuMemoryDebugPanel>(*m_debugImGuiSystem, *m_graphicsDevice);
        // フレームの流れの窓（Backlog 14。VRAM の右のタブ）
        m_frameLatencyDebugPanel = std::make_unique<FrameLatencyDebugPanel>(*m_debugImGuiSystem, *m_graphicsDevice, m_frameLatencyMeter);
        // Render Graph の窓（Backlog 16。フレームの流れの右のタブ）
        m_renderGraphDebugPanel = std::make_unique<RenderGraphDebugPanel>(*m_debugImGuiSystem, *m_renderSystem);
        // ログの窓（Logger の溜めは起動の初めの行から残っているので、作るのはここでよい。8c-1）
        m_logPanel = std::make_unique<LogPanel>(*m_debugImGuiSystem, *m_editorIcons);
        // プロジェクトの窓（8c-3）。木は元（リポジトリ）のフォルダで、写し（実行ファイルの隣）があるかを詳細に出す。キャッシュと照らし合わせるのは Assets だけ
        {
            std::vector<ProjectRootDesc> roots;
            // リポジトリの Source（C++ のコード。写しは無い。コードはダブルクリックでエディターで開く。9 の段のレーン J）
            if (!settings.m_projectCodeSourceDirectory.empty()) {
                roots.push_back(ProjectRootDesc{ "Source", settings.m_projectCodeSourceDirectory, {}, ProjectRootKind::Source });
            }
            roots.push_back(ProjectRootDesc{ "Assets", settings.m_projectAssetSourceDirectory, settings.m_projectAssetRoot, ProjectRootKind::GameAssets });
            roots.push_back(ProjectRootDesc{ "EngineAssets", settings.m_engineAssetSourceDirectory, settings.m_engineAssetRoot, ProjectRootKind::EngineAssets });
            // 利用者のフォルダ（設定とセーブ。写しは無く、読むだけ）
            roots.push_back(ProjectRootDesc{ "UserData", m_saveStore->GetDirectory(), {}, ProjectRootKind::UserData });
            m_projectPanel = std::make_unique<ProjectPanel>(*m_debugImGuiSystem, *m_assetManager, *m_audioSystem, std::move(roots));
            // 既定のエディター（settings.json の debug.codeEditor。窓の右クリックで替えると、終わるときに保存する。レーン J）
            m_projectPanel->SetCodeEditorSetting(m_engineSettings.m_debugCodeEditor);
            // Assets/Scenes/ の Scene のファイルを「場面」の一覧に並べ、裏読みしてから切り替える（エンジン化の E2 ④）
            m_projectPanel->SetSceneFileOpener([this](const std::filesystem::path& path) { static_cast<void>(RequestSceneFile(m_world->GetSceneManager(), *m_assetManager, path)); },
                [this] { return !m_world->GetSceneManager().HasPendingRequest(); });
        }
        // 資産の窓のテクスチャの読み直し（と Game のシェーダーの読み直し。8h）は、リポジトリの元の Assets を読む（空なら実行ファイルの隣の Assets）
        m_assetManager->SetAssetReloadRoot(settings.m_projectAssetSourceDirectory);
        // Scene のファイルの操作（エンジン化の E2 ⑤）。書くのはソースの Assets（正本）と実行ファイルの隣の写し。ソースの Assets が無ければ、保存の項目は押せない
        {
            SceneFileCommands::Hooks hooks;
            hooks.m_sceneManager = [this]() -> SceneManager& { return m_world->GetSceneManager(); };
            hooks.m_isStopped = [this] { return m_playMode.GetState() == PlayState::Stopped; };
            hooks.m_hasUnsavedEdits = [this] { return m_sceneEditTools.m_hasUnsavedSceneEdits; };
            hooks.m_setUnsavedEdits = [this](bool hasEdits) { m_sceneEditTools.m_hasUnsavedSceneEdits = hasEdits; };
            hooks.m_revealScenesFolder = [this] { m_projectPanel->RevealScenesFolder(); };
            hooks.m_quit = [this] { QuitMainLoop(); };
            hooks.m_scheduleQuit = [this] { m_quitPlan.Schedule(m_playMode.GetState()); };
            hooks.m_quitCheck = [this] { return m_unsavedEditsAcrossPlay.GetQuitCheck(m_playMode.GetState(), m_sceneEditTools.m_hasUnsavedSceneEdits); };
            hooks.m_setPlayHeld = [this](bool isHeld) {
                m_playMode.SetHeld(isHeld);
                if (!isHeld) {
                    // 動き出した後に、確かめの間から押したままのキー（やめるに使った Esc など）で、ゲームの操作が続かないようにする
                    m_input->SuppressDownKeysUntilReleased();
                }
            };
            // 再生中の「保存して終わる」（R6）: 止めて、□ の戻し（場面の作り直し・印・Material）が済んだフレームに書く
            hooks.m_requestStop = [this] { m_playMode.RequestStop(); };
            hooks.m_isStopSettled = [this] {
                return m_playMode.GetState() == PlayState::Stopped && !m_playMode.HasPendingTransition() && m_sceneRestoredForStop == nullptr;
            };
            hooks.m_onFilesWritten = [this] {
                m_projectPanel->RequestRescan();
                m_inspectedMaterialCheckTime = {}; // インスペクターの Material の印を、次のフレームに比べ直す（M2）
                m_unsavedMaterialMarksTime = {};   // プロジェクトの窓の木の印も（M3）
            };
            hooks.m_inspectedMaterial = [this] { return m_sceneDebugPanel->GetInspectedMaterial(); };
            hooks.m_selectProjectFile = [this](const std::filesystem::path& path) { m_projectPanel->SelectGameAsset(path); };
            hooks.m_materialEdits = [this] { return m_materialPlaySnapshot.get(); };
            hooks.m_refreshMaterialEdits = [this] {
                if (m_materialPlaySnapshot != nullptr) {
                    m_materialPlaySnapshot->RefreshKeptEdits();
                }
            };
            hooks.m_onMaterialSavedAsAsset = [this](const std::filesystem::path& path, const std::shared_ptr<Material>& material) {
                if (m_materialPlaySnapshot != nullptr) {
                    m_materialPlaySnapshot->OnMaterialSavedAsAsset(path, material);
                }
            };
            m_sceneFileCommands = std::make_unique<SceneFileCommands>(*m_debugImGuiSystem, *m_assetManager,
                AssetFileStore(settings.m_projectAssetSourceDirectory, settings.m_projectAssetRoot), m_engineSettings.m_debugRecentScenes, std::move(hooks));
            // 写し（exe の隣。ゲームが読む方）を読む口: 写しのフォルダを元にした AssetFileStore（書かない。元と同じフォルダか、無ければ渡さない。R4）
            MaterialPlaySnapshot::SourceReader readCopy;
            std::error_code sameError;
            if (!settings.m_projectAssetSourceDirectory.empty() && !settings.m_projectAssetRoot.empty() &&
                !std::filesystem::equivalent(settings.m_projectAssetSourceDirectory, settings.m_projectAssetRoot, sameError)) {
                readCopy = [copy = AssetFileStore(settings.m_projectAssetRoot, {})](const std::filesystem::path& path) { return copy.TryReadText(path); };
            }
            m_materialPlaySnapshot = std::make_unique<MaterialPlaySnapshot>(*m_assetManager,
                [store = AssetFileStore(settings.m_projectAssetSourceDirectory, settings.m_projectAssetRoot)](const std::filesystem::path& path) { return store.TryReadText(path); },
                std::move(readCopy));
            m_projectPanel->SetSceneFileActions([this] { return m_sceneFileCommands->SaveCurrentScene(); }, [this] { m_sceneFileCommands->RequestCreateSceneFile(); });
            m_projectPanel->SetMaterialCreator([this] { m_sceneFileCommands->RequestCreateMaterialFile(); }, [this] { return m_sceneFileCommands->CanCreateMaterialFile(); });
            // 作る → C++ の Component（C4）: 書く場所は Main.cpp が決める。作ったら木を調べ直し、既定のエディターで .cpp を開く
            {
                ComponentFileCommands::Target target;
                target.m_codeDirectory = settings.m_componentCodeDirectory;
                target.m_includeRoot = settings.m_projectCodeSourceDirectory;
                target.m_projectFile = settings.m_componentProjectFile;
                target.m_category = settings.m_componentCategory;
                ComponentFileCommands::Hooks componentHooks;
                componentHooks.m_onFilesWritten = [this] { m_projectPanel->RequestRescan(); };
                componentHooks.m_openInEditor = [this](const std::filesystem::path& path) { m_projectPanel->OpenInDefaultCodeEditor(path); };
                m_componentFileCommands = std::make_unique<ComponentFileCommands>(std::move(target), std::move(componentHooks));
                m_projectPanel->SetComponentCreator([this] { m_componentFileCommands->RequestCreate(); }, [this] { return m_componentFileCommands->IsAvailable(); });
            }
            m_sceneDebugPanel->SetSaveMaterialAsAsset([this](std::shared_ptr<Material> material) { m_sceneFileCommands->RequestSaveMaterialAsAsset(std::move(material)); });
            m_debugImGuiSystem->GetEditorMenu().SetStatusTextSource([this](DebugLanguage language) { return m_sceneFileCommands->MakeSceneStatusText(language); });
            // プレハブ（エンジン化の E2 ⑥）: プロジェクトの窓のダブルクリックで編集の場面を開き、帯の「Scene に戻る」で戻る
            m_projectPanel->SetPrefabOpener([this](const std::filesystem::path& path) { m_sceneFileCommands->OpenPrefabForEdit(path); });
            m_debugImGuiSystem->GetEditorMenu().SetStatusButton([this](DebugLanguage language) { return m_sceneFileCommands->MakeStatusButtonLabel(language); },
                [this] { m_sceneFileCommands->ReturnFromPrefab(); });
        }
        // メニューの帯（エンジン化の E0b）。README はリポジトリの根（元の Assets の親）にある
        m_aboutWindow = std::make_unique<AboutWindow>(m_graphicsDevice->GetAdapterName());
        // 「デバッグ」の窓の▷から移した窓（配置の頼み 2026-11-25 の ②。起動時は出さない。メニューの帯から出す）
        {
            ProjectSettingsTargets targets;
            targets.m_inputActions = m_inputActions.get();
            targets.m_window = m_window.get();
            targets.m_audioSystem = m_audioSystem.get();
            targets.m_renderSystem = m_renderSystem.get();
            targets.m_isFullscreen = [this] { return IsFullscreen(); };
            targets.m_setFullscreen = [this](bool isFullscreen) { SetFullscreen(isFullscreen); };
            targets.m_isVSyncEnabled = [this] { return IsVSyncEnabled(); };
            targets.m_setVSyncEnabled = [this](bool isEnabled) { SetVSyncEnabled(isEnabled); };
            targets.m_isTearingSupported = [this] { return IsTearingSupported(); };
            targets.m_getPresentIntervalMode = [this] { return GetPresentIntervalMode(); };
            targets.m_setPresentIntervalMode = [this](int mode) { SetPresentIntervalMode(mode); };
            targets.m_getPresentInterval = [this] { return GetPresentInterval(); };
            targets.m_getDisplayRefreshRate = [this] { return GetDisplayRefreshRate(); };
            targets.m_setWindowClientSize = [this](int width, int height) { return SetWindowClientSize(width, height); };
            targets.m_getLodBias = [this] { return GetLodBias(); };
            targets.m_setLodBias = [this](float bias) { SetLodBias(bias); };
            m_projectSettingsWindow = std::make_unique<ProjectSettingsWindow>(*m_debugImGuiSystem, std::move(targets));
        }
        m_profilerWindow = std::make_unique<ProfilerWindow>(*m_debugImGuiSystem, *m_input, *m_renderSystem);
        m_inputDebugWindow = std::make_unique<InputDebugWindow>(*m_debugImGuiSystem, *m_input);
        m_wetnessDebugWindow = std::make_unique<WetnessDebugWindow>(*m_debugImGuiSystem);
        m_lightingDebugWindow = std::make_unique<LightingDebugWindow>(*m_debugImGuiSystem, *m_renderSystem);
        RegisterEditorMenuItems(settings.m_projectAssetSourceDirectory.empty() ? std::filesystem::path() : settings.m_projectAssetSourceDirectory.parent_path() / "README.md");
#endif

        // 画面の大きさ（Scene 層と Game が EngineServices::GetViewport で読む。8c-1）。最初の値は窓のクライアント領域（Debug は出力の大きさ。今は同じ）
        UpdateViewport();
        m_world = std::make_unique<World>();
        // Scene の切り替えの前後の VRAM の 1 行（環境変数 FW12_VRAM_LOG が 1 のときだけ。Backlog 13）
        m_shouldLogFrameLatency = settings.m_shouldLogFrameLatency; // フレームの流れの 1 行（FW12_LATENCY_LOG。Backlog 14）
        if (settings.m_shouldLogGpuMemory) {
            m_gpuMemorySceneLog = std::make_unique<GpuMemorySceneLog>();
        }
        // 読んだプレハブ（Scene の層。EngineServices::GetPrefabs で貸す。エンジン化の E2 ⑥）
        m_prefabLibrary = std::make_unique<PrefabLibrary>(*m_assetManager);
        // 描画の品質の設定（settings.json の値。Debug の窓のつまみで変わり、SaveSettings が書く。Scene 層は EngineServices::GetQualitySettings で読む。DOD-2a の ③）
        m_qualitySettings.m_lodBias = m_engineSettings.m_lodBias;
        EngineServicesDesc services{
            .m_input = m_input.get(),
            .m_window = m_window.get(),
            .m_assetManager = m_assetManager.get(),
            .m_modelPhysicsRuntime = m_modelPhysicsRuntime.get(),
            .m_audioSystem = m_audioSystem.get(),
            .m_saveStore = m_saveStore.get(),
            .m_inputActions = m_inputActions.get(),
            .m_viewport = &m_viewport,
            .m_gpuCompute = m_gpuCompute.get(),
            .m_qualitySettings = &m_qualitySettings,
            .m_prefabs = m_prefabLibrary.get(),
            .m_isRayQuerySupported = m_graphicsDevice->IsRayQuerySupported(), // 起動時に調べた印（T1。Game が草木の影の印などを選ぶのに読む）
        };
#if ENGINE_DEBUG_TOOLS
        services.m_debugDraw = m_debugDraw.get();
#endif
        m_world->Initialize(EngineServices(services), settings.m_fixedDeltaTime, settings.m_maxFixedSteps);

        m_renderFrame = std::make_unique<RenderFrame>();

        m_isInitialized = true;
        m_isQuitRequested = false;
#if ENGINE_DEBUG_TOOLS
        m_gameQuitRequest.Reset();
        m_unsavedEditsAcrossPlay.Clear();
        m_sceneRestoredForStop = nullptr;
        m_isEditorQuitAsked = false;
        m_quitPlan.Reset();
#endif
        ApplyRegressionCase();
        m_initializeMilliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - initializeStart).count();
        ENGINE_LOG_INFO(std::format("Registered component types: {}.", TypeRegistry::GetComponentCount()));
        ENGINE_LOG_INFO("Initialized.");
        return true;
    }

    void Application::Finalize() {
        // 最後の Draw の後（IGame::OnFinalize の中など）に頼まれた撮る頼みは、読む Draw が無いので捨てる（初期化し直した後に残さない）
        if (m_pendingScreenshot) {
            ENGINE_LOG_WARN("The screenshot is not taken because the application is finalized before the next Draw.");
            m_pendingScreenshot.reset();
        }
#if ENGINE_DEBUG_TOOLS
        // 読み直しの頼みも同じく捨て、最後の結果も消す（初期化し直した後に残さない）
        if (m_isShaderReloadRequested) {
            ENGINE_LOG_WARN("The shaders are not reloaded because the application is finalized before the next frame.");
            m_isShaderReloadRequested = false;
        }
        m_lastShaderReloadResult.reset();
#endif
        m_renderFrame.reset();
        m_gpuMemorySceneLog.reset();
        if (m_world) {
            m_world->Finalize();
            m_world.reset();
        }
        // プレハブの Material を、AssetManager の Finalize より先に手放す（エンジン化の E2 ⑥）
        m_prefabLibrary.reset();
#if ENGINE_DEBUG_TOOLS
        // DebugImGuiSystem と DebugDraw を借りているので、それより先に壊す
        // 資産の窓とプロジェクトの窓は、試しの音の声と縮小のテクスチャ（プロジェクトの窓は、試しに読んだ物の持ち手も）を持つので、AudioSystem と AssetManager の
        // Finalize より先に壊す（作る順の逆で、階層とインスペクターより先）
        m_materialPlaySnapshot.reset(); // 覚えた Material とテクスチャを、AssetManager の Finalize より先に手放す
        m_sceneFileCommands.reset();
        m_componentFileCommands.reset(); // プロジェクトの窓を口に持つので、それより先に壊す（C4）
        m_lightingDebugWindow.reset();
        m_inputDebugWindow.reset();
        m_wetnessDebugWindow.reset();
        m_profilerWindow.reset();
        m_projectSettingsWindow.reset();
        m_projectPanel.reset();
        m_logPanel.reset();
        m_renderGraphDebugPanel.reset();
        m_frameLatencyDebugPanel.reset();
        m_gpuMemoryDebugPanel.reset();
        m_renderTargetDebugPanel.reset();
        m_assetDebugPanel.reset();
        m_playModeToolbar.reset();
        m_sceneDebugPanel.reset();
        m_sceneViewPanel.reset();
        m_gameViewPanel.reset();
        // アイコンのテクスチャは、窓と帯が借りているので、それより後に手放す（資源と枡は遅延解放の列へ。8c-2c）
        if (m_editorIcons) {
            m_editorIcons->Finalize();
            m_editorIcons.reset();
        }
        // DX12 のバックエンドはデバイスとキューの参照を持ち、Shutdown で資源を即座に手放すので、GPU を全部待ってから RenderSystem と GraphicsDevice より先に終える
        // （ウィンドウのメッセージの関数も、ここで外れる。デバイスが落ちた後は、バックエンドを Shutdown せずに捨てる）
        if (m_debugImGuiSystem) {
            m_debugImGuiSystem->Finalize();
            m_debugImGuiSystem.reset();
        }
#endif
        // Game の計算の口（9e4）は、借りている World（Component のバッファ）の後、RenderSystem の前に手放す（ためた頼みと読み戻しのバッファは遅延解放の列へ）
        if (m_gpuCompute) {
            if (m_renderSystem) {
                m_renderSystem->SetGpuCompute(nullptr);
            }
            m_gpuCompute->Finalize();
            m_gpuCompute.reset();
        }
        if (m_renderSystem) {
            m_renderSystem->Finalize();
            m_renderSystem.reset();
        }
#if ENGINE_DEBUG_TOOLS
        // DebugLinePass（RenderSystem が持つ）が借りているので、RenderSystem の後に壊す
        m_debugDraw.reset();
        // EditorPickPass（RenderSystem が持つ）と階層とインスペクターが借りているので、その後に壊す（読み戻しのバッファは遅延解放の列へ。GraphicsDevice より先。レーン E）
        if (m_editorPicking) {
            m_editorPicking->Finalize();
            m_editorPicking.reset();
        }
#endif
        // 声（AudioSource の AudioPlayback）は World と一緒に、Game のサービスの声は game.OnFinalize で壊れているので、その後に XAudio2 を外す。
        // 声が持つ音（SoundClip）を AssetManager の Finalize より先に手放すため、AssetManager より先に終える
        if (m_audioSystem) {
            m_audioSystem->Finalize();
            m_audioSystem.reset();
        }
        // Jolt の物（Animator の物理の世界）は World と一緒に壊れているので、その後に外す
        if (m_modelPhysicsRuntime) {
            m_modelPhysicsRuntime->Finalize();
            m_modelPhysicsRuntime.reset();
        }
        // WIC のファクトリを持つので、COM（ComApartment）より先に終える
        if (m_imageWriter) {
            m_imageWriter->Finalize();
            m_imageWriter.reset();
        }
        // デバイスを借りているので、GraphicsDevice より先に終える（まだ使われているテクスチャや Mesh があれば、ここで Warn を出す。Scene が持っていた Mesh は
        // World::Finalize で手放され、遅延解放の列に入っている）
        if (m_assetManager) {
            m_assetManager->Finalize();
            m_assetManager.reset();
        }
        if (m_graphicsDevice) {
            m_graphicsDevice->Finalize();
            m_graphicsDevice.reset();
        }
        if (m_window) {
            m_window->SetInput(nullptr);
            m_window->Finalize();
            m_window.reset();
        }
        if (m_saveStore) {
            m_saveStore->Finalize();
            m_saveStore.reset();
        }
        m_engineSettings = EngineSettings{};
        m_inputActions.reset();
        m_input.reset();
        // COM は最後に終える（AssetManager が持つ WIC のファクトリなど、COM のオブジェクトを手放した後にする）
        m_comApartment.Finalize();
        // ログのファイルは一番最後に閉じる（9e4b。終わりの Warn と Error も書く。上限で書かなかった行があれば、その数を 1 行書いてから）
        Logger::CloseFile();
        m_isInitialized = false;
    }

    World& Application::GetWorld() {
        ENGINE_ASSERT(m_world != nullptr, "Application is not initialized.");
        return *m_world;
    }

    const World& Application::GetWorld() const {
        ENGINE_ASSERT(m_world != nullptr, "Application is not initialized.");
        return *m_world;
    }

    Input& Application::GetInput() {
        ENGINE_ASSERT(m_input != nullptr, "Application is not initialized.");
        return *m_input;
    }

    const Input& Application::GetInput() const {
        ENGINE_ASSERT(m_input != nullptr, "Application is not initialized.");
        return *m_input;
    }

    InputActions& Application::GetInputActions() {
        ENGINE_ASSERT(m_inputActions != nullptr, "Application is not initialized.");
        return *m_inputActions;
    }

    const InputActions& Application::GetInputActions() const {
        ENGINE_ASSERT(m_inputActions != nullptr, "Application is not initialized.");
        return *m_inputActions;
    }

    Window& Application::GetWindow() {
        ENGINE_ASSERT(m_window != nullptr, "Application is not initialized.");
        return *m_window;
    }

    const Window& Application::GetWindow() const {
        ENGINE_ASSERT(m_window != nullptr, "Application is not initialized.");
        return *m_window;
    }

    GraphicsDevice& Application::GetGraphicsDevice() {
        ENGINE_ASSERT(m_graphicsDevice != nullptr, "Application is not initialized.");
        return *m_graphicsDevice;
    }

    const GraphicsDevice& Application::GetGraphicsDevice() const {
        ENGINE_ASSERT(m_graphicsDevice != nullptr, "Application is not initialized.");
        return *m_graphicsDevice;
    }

    AssetManager& Application::GetAssetManager() {
        ENGINE_ASSERT(m_assetManager != nullptr, "Application is not initialized.");
        return *m_assetManager;
    }

    const AssetManager& Application::GetAssetManager() const {
        ENGINE_ASSERT(m_assetManager != nullptr, "Application is not initialized.");
        return *m_assetManager;
    }

    AudioSystem& Application::GetAudioSystem() {
        ENGINE_ASSERT(m_audioSystem != nullptr, "Application is not initialized.");
        return *m_audioSystem;
    }

    const AudioSystem& Application::GetAudioSystem() const {
        ENGINE_ASSERT(m_audioSystem != nullptr, "Application is not initialized.");
        return *m_audioSystem;
    }

    SaveStore& Application::GetSaveStore() {
        ENGINE_ASSERT(m_saveStore != nullptr, "Application is not initialized.");
        return *m_saveStore;
    }

    const SaveStore& Application::GetSaveStore() const {
        ENGINE_ASSERT(m_saveStore != nullptr, "Application is not initialized.");
        return *m_saveStore;
    }

    RenderSystem& Application::GetRenderSystem() {
        ENGINE_ASSERT(m_renderSystem != nullptr, "Application is not initialized.");
        return *m_renderSystem;
    }

    const RenderSystem& Application::GetRenderSystem() const {
        ENGINE_ASSERT(m_renderSystem != nullptr, "Application is not initialized.");
        return *m_renderSystem;
    }

#if ENGINE_DEBUG_TOOLS
    DebugImGuiSystem& Application::GetDebugImGuiSystem() {
        ENGINE_ASSERT(m_debugImGuiSystem != nullptr, "Application is not initialized.");
        return *m_debugImGuiSystem;
    }

    const DebugImGuiSystem& Application::GetDebugImGuiSystem() const {
        ENGINE_ASSERT(m_debugImGuiSystem != nullptr, "Application is not initialized.");
        return *m_debugImGuiSystem;
    }

    SceneDebugPanel& Application::GetSceneDebugPanel() {
        ENGINE_ASSERT(m_sceneDebugPanel != nullptr, "Application is not initialized.");
        return *m_sceneDebugPanel;
    }

    const SceneDebugPanel& Application::GetSceneDebugPanel() const {
        ENGINE_ASSERT(m_sceneDebugPanel != nullptr, "Application is not initialized.");
        return *m_sceneDebugPanel;
    }

    SceneViewPanel& Application::GetSceneViewPanel() {
        ENGINE_ASSERT(m_sceneViewPanel != nullptr, "Application is not initialized.");
        return *m_sceneViewPanel;
    }
    const SceneViewPanel& Application::GetSceneViewPanel() const {
        ENGINE_ASSERT(m_sceneViewPanel != nullptr, "Application is not initialized.");
        return *m_sceneViewPanel;
    }
    AssetDebugPanel& Application::GetAssetDebugPanel() {
        ENGINE_ASSERT(m_assetDebugPanel != nullptr, "Application is not initialized.");
        return *m_assetDebugPanel;
    }

    const AssetDebugPanel& Application::GetAssetDebugPanel() const {
        ENGINE_ASSERT(m_assetDebugPanel != nullptr, "Application is not initialized.");
        return *m_assetDebugPanel;
    }

    RenderTargetDebugPanel& Application::GetRenderTargetDebugPanel() {
        ENGINE_ASSERT(m_renderTargetDebugPanel != nullptr, "Application is not initialized.");
        return *m_renderTargetDebugPanel;
    }

    ProjectPanel& Application::GetProjectPanel() {
        ENGINE_ASSERT(m_projectPanel != nullptr, "Application is not initialized.");
        return *m_projectPanel;
    }

    const ProjectPanel& Application::GetProjectPanel() const {
        ENGINE_ASSERT(m_projectPanel != nullptr, "Application is not initialized.");
        return *m_projectPanel;
    }
#endif

    int Application::Run(IGame& game) {
        if (!m_isInitialized) {
            ENGINE_LOG_ERROR("failed: Application is not initialized.");
            return 1;
        }
        if (!game.OnInitialize(*this)) {
            ENGINE_LOG_ERROR("failed: IGame::OnInitialize returned false.");
            return 1;
        }
#if ENGINE_DEBUG_TOOLS
        m_runningGame = &game;
#endif

        int exitCode = 0;
        Time::Reset();
        // 回帰テストの 1 フレームの時間（前のフレームの終わりから、このフレームの終わりまでの壁時計）
        std::chrono::steady_clock::time_point regressionLastFrameEnd = std::chrono::steady_clock::now();
        bool isFirstFrame = true;
        while (!m_isQuitRequested) {
            m_input->NewFrame();
            // 待てるスワップチェーンなら、入力を読む前に合図を待つ（待つ間に来たメッセージも、このフレームの入力にする。Backlog 14）
            if (!WaitForFrameLatencyAndProcessMessages()) {
                break;
            }
            // メッセージの後に読む（このフレームのつなぎ替えとフォーカスの変化が、このフレームのパッドに効く）
            m_input->UpdateGamepads();

            // 窓が別の拡大率の画面へ動いた（8d。窓の大きさは WM_DPICHANGED で Windows が勧める矩形になり、下のリサイズで出力が合う）
            float dpiScale = 1.0f;
            // Alt+Enter（8d。Window がメッセージの一番先で受け、ゲームの Enter にしない）で全画面を切り替える。大きさの変化は、すぐ下のリサイズで合う
            if (m_window->TryTakeFullscreenToggle()) {
                SetFullscreen(!m_window->IsFullscreen());
            }
            if (m_window->TryTakeDpiChange(dpiScale)) {
                ENGINE_LOG_INFO(std::format("The window moved to a display at {} DPI ({:.0f}%).", m_window->GetDpi(), dpiScale * 100.0f));
#if ENGINE_DEBUG_TOOLS
                m_debugImGuiSystem->SetDpiScale(dpiScale);
#endif
            }

            int width = 0;
            int height = 0;
            if (m_window->TryTakePendingResize(width, height) && m_graphicsDevice->Resize(width, height)) {
#if ENGINE_DEBUG_TOOLS
                // Debug の出力は最後の的で、下で Game の窓の中身に合わせる（窓の大きさが変わってもスワップチェーンだけ。8c-1）。的を作れなかったときは窓に合わせる
                if (!m_renderSystem->IsFinalTargetEnabled()) {
                    m_renderSystem->ResizeOutput(width, height);
                }
#else
                m_renderSystem->ResizeOutput(width, height);
#endif
            }
#if ENGINE_DEBUG_TOOLS
            // Debug の出力（最後の的）を、前のフレームの Game の窓の中身の大きさに合わせる（フレームの外。窓が見えない間（ほかのタブの裏、畳んだ）と
            // 最初のフレームは 0 × 0 なので変えない（見えない間は、下の m_isMainViewHidden でメインの視点を描かない。撮る頼み（F9）のフレームだけ、前の大きさで描く）。8c-1、8c-2）
            const int gameViewWidth = m_gameViewPanel->GetContentWidth();
            const int gameViewHeight = m_gameViewPanel->GetContentHeight();
            if (m_renderSystem->IsFinalTargetEnabled() && gameViewWidth > 0 && gameViewHeight > 0 &&
                (gameViewWidth != m_renderSystem->GetOutputWidth() || gameViewHeight != m_renderSystem->GetOutputHeight())) {
                m_renderSystem->ResizeOutput(gameViewWidth, gameViewHeight);
            }
            // 編集用の視点の出力（編集用の的。8c-2）も、前のフレームの Scene の窓の中身の大きさに合わせる（フレームの外。窓が見えない間と閉じている間は 0 × 0 なので
            // 変えない。最初に見えた次のフレームに、ここで的を作る。作るのに失敗した大きさでは、大きさが変わるまで呼び直さない）
            const int sceneViewWidth = m_sceneViewPanel->GetContentWidth();
            const int sceneViewHeight = m_sceneViewPanel->GetContentHeight();
            if (sceneViewWidth > 0 && sceneViewHeight > 0 &&
                (sceneViewWidth != m_renderSystem->GetEditorOutputWidth() || sceneViewHeight != m_renderSystem->GetEditorOutputHeight())) {
                m_renderSystem->ResizeEditorOutput(sceneViewWidth, sceneViewHeight);
            }
#endif
            // 画面の大きさとマウスの位置の原点を、このフレームの Scene の更新の前に決める（8c-1。同じフレームの中では変えない）
            UpdateViewport();

            // 回帰テストの間は、時刻を固定の刻みで進める（フレームの速さに関わらず、毎フレーム同じ量の仕事にする）
            if (m_regression) {
                Time::TickFixed(static_cast<float>(m_regression->GetCase().m_fixedStepSeconds));
            }
            else {
                Time::Tick();
            }
            const float deltaTime = Time::GetDeltaTime();
#if ENGINE_DEBUG_TOOLS
            // ImGui のフレームを始め、ImGui がキーボードを使っていればゲームにキーを渡さず、マウスを使っていればゲームにマウスを渡さない。
            // ここで始めたフレームは、RenderSystem::Draw（ImGuiPass）まで進めて閉じる（描けずに閉じなかったフレームは、次の NewFrame が閉じて Warn を出す）
            // Game の窓の最大表示（このフレームの配置）は、前のフレームの頭で決めた形にする（配置は ImGui のフレームの初めに決まるので、このフレームの頭の
            // GameViewState::BeginFrame で変わった形は、次のフレームの配置から効く。このフレームの間は、ここで読んだ値を使い続ける）
            const bool isGameViewMaximized = m_gameViewState.IsMaximized();
            const bool areEditorBarsHidden = m_gameViewState.AreBarsHidden();
            m_debugImGuiSystem->SetGameViewMaximized(isGameViewMaximized, areEditorBarsHidden);
            m_debugImGuiSystem->NewFrame();
            // Game の窓の入力の段（imgui.ini に残した「再生のとき」の選びを最初に当てる。Shift + Space で最大表示の切り替えを頼む）。Shift + Space の Space は、
            // 離すまでゲームに渡さない（この後の InputActions::Update が、押されたと数えないように。エディターのショートカットでゲームの操作を起こさない）
            if (m_gameViewPanel->HandleInput()) {
                m_input->SuppressKeyUntilReleased(Key::Space);
            }
            m_input->SetCaptured(m_debugImGuiSystem->IsCapturingKeyboard());
            // 階層とインスペクターのギズモで掴んでいる間も、ゲームにマウスを渡さない（ギズモは、前のフレームに描いた絵のカメラで掴む判定を行い、
            // Transform もここで書く。m_mainView は、このフレームの CollectRender の前なので、前のフレームの値）。
            // ギズモの入力は、ImGui がマウスを使っているフレームも毎フレーム渡す（掴み始めは GizmoPointer::m_isOverImGui で断る）
            // Game の窓の最大表示の間は、ギズモも Scene の窓も出していないので、どちらの入力も読まない（見えないギズモを掴まない。Scene の窓の絵の上に
            // マウスがあるかの印は、Show を呼ばない間は古いままなので、下ろしておく）
            // インスペクターの資産と物の欄に、前のフレームに引っ張って置いた値を入れる（積んだ描画の要求が借りている資産を、フレームの途中で手放さない。エンジン化の E2 ②）
            m_sceneDebugPanel->ApplyPendingFieldDrop(m_world->GetSceneManager().FindCurrent());
            const bool hasDroppedFieldValue = m_sceneDebugPanel->ConsumeSceneEdited();
            // 最大表示と、再生か一時停止の間の閉じる前の確かめの間は、ギズモの入力を受けない（毎フレーム呼び、掴んだままなら終えて、動きを元に戻せる形で残す。
            // 掴んだ印を残すと、閉じる頼みの 2 段目が待ち続ける）。答えは false なので、マウスもゲームに渡す
            const bool isGizmoUsingMouse = m_sceneDebugPanel->HandleGizmoInput(m_world->GetSceneManager().FindCurrent(), m_renderFrame->m_mainView,
                isGameViewMaximized || m_sceneFileCommands->IsConfirmingQuitWhilePlaying());
            // 場面を変えた印は、場面が替わったら（切り替え、□ で作り直した場面）下ろす。最大表示の間も毎フレーム比べる（切り替えでは新しい場面を作ってから
            // 古い場面を消すので、毎フレーム比べれば、前の場面と同じアドレスの場面には当たらない。レーン J）
            if (Scene* const currentScene = m_world->GetSceneManager().FindCurrent(); currentScene != m_sceneOfEdits) {
                m_sceneEditTools.m_hasUnsavedSceneEdits = false;
                m_sceneOfEdits = currentScene;
                m_editorCommands.Clear(); // 元に戻すの列も、場面が替わったら空にする（エンジン化の E3 ①。問 4 の A）
            }
            // ▷ と □ でも、元に戻すの列を空にする（再生の間の操作は □ で戻るので、停止の間の列と混ぜない。問 3・問 4 の A）
            if (const bool isStopped = m_playMode.GetState() == PlayState::Stopped; isStopped != m_wasStoppedForCommands) {
                m_editorCommands.Clear();
                m_wasStoppedForCommands = isStopped;
            }
            // インスペクターの欄で直した値も、場面を変えた印にする（前のフレームに置いた値を入れた物。エンジン化の E2 ⑤）
            if (hasDroppedFieldValue) {
                m_sceneEditTools.m_hasUnsavedSceneEdits = true;
            }
            // ギズモで掴んでいる間は、場面を変えた印を立てる（プロジェクトの窓が、場面を切り替える前に確かめる。掴んで動かさずに離しても立つ（簡易）。レーン J）
            if (isGizmoUsingMouse) {
                m_sceneEditTools.m_hasUnsavedSceneEdits = true;
            }
            m_input->SetMouseCaptured(m_debugImGuiSystem->IsCapturingMouse() || isGizmoUsingMouse);
            // Scene の窓の編集用のカメラ（8c-2）。ImGui の io から読み、このフレームの絵から動く（倍率を掛けない時間。ギズモがマウスを使っている間は、ドラッグを始めず、ホイールも読まない）
            if (isGameViewMaximized) {
                m_debugImGuiSystem->SetSceneViewHovered(false);
            }
            else {
                m_sceneViewPanel->HandleInput(m_renderFrame->m_mainView, isGizmoUsingMouse);
            }
#endif
            // 回帰テストの間は、キーボードとマウスを Game に渡さない（固定の入力。窓の上をマウスが通っても絵と仕事を変えない）
            if (m_regression) {
                m_input->SetCaptured(true);
                m_input->SetMouseCaptured(true);
            }
            // 名前付きの操作の値を決める（取られている印を立てた後。このフレームの Game と Scene の更新がその値を読む）
            m_inputActions->Update();
            // 裏読みの結果を資源にする（フレームの外。Scene の切り替えの前なので、このフレームの OnLoad は済んだ資産をキャッシュから受け取れる。8e の ②）
            m_assetManager->Update();
#if ENGINE_DEBUG_TOOLS
            // 再生と停止（8c-2b）: このフレームにすることを、Scene の切り替えの前に決める
            const PlayFrame play = m_playMode.BeginFrame();
            // □ のフレームは、▷ の時に取っておいた Scene の作り直しを予約し（このフレームの切り替えで入る）、前の再生で鳴らした使い切りの声を止める
            // （使い切りの声は Scene の外にあるので、作り直しでは止まらず、止めないと次の ▷ で続きが鳴る）
            if (play.m_shouldRestartScene) {
                m_materialPlaySnapshot->RestoreBeforeReset(); // 写しの Scene を作り直せない時も、資産の値は戻す
                RequestSceneResetForStop();
                m_audioSystem->StopAllOneShots();
            }
            // ▷ のフレームは、切り替えの後の Scene を □ のために取っておく
            if (play.m_hasEnteredPlay) {
                m_shouldCaptureSceneForStop = true;
            }
            // Game の窓の形（最大表示）を決める。再生に入ったフレームは「再生のとき」の選びに従い（前に出す: Game の窓のタブを前に出す（このフレームの Show で）。
            // 最大表示: 次のフレームの配置から最大表示にする。そのまま: 何もしない）、停止のフレームは、再生に入ったときに最大表示にした分を戻す
            const GameViewFrame gameView = m_gameViewState.BeginFrame(play);
            // マウスの固定は、再生中に Game の窓を最大表示している間だけ効かせる（編集の間は道具を触れるように外す）。Alt を押している間も外す
            m_window->SetMouseLockSuspended(!play.m_shouldUpdateWorld || play.m_isStepFrame || !m_gameViewState.IsMaximized() || m_input->IsKeyDown(Key::Alt));
            if (gameView.m_shouldFocusGameView) {
                m_gameViewPanel->RequestFocus();
            }
            // 最大表示に入るフレームは、プロジェクトの窓の試しの音を止める（窓を出さない間は、止める印を押せない）
            if (gameView.m_hasEnteredMaximized) {
                m_projectPanel->StopPreviewSound();
                m_assetDebugPanel->StopPreviewSound();
            }
#endif
#if ENGINE_DEBUG_TOOLS
            // 閉じる前の確かめで止めている間は、頼んである Scene の切り替えも当てない（裏読みが済むと OnLoad が動くため。やめたら続きから当てる）
            if (!play.m_isHeld) {
                m_world->ApplyPendingSceneChange();
                RestoreUnsavedEditsAfterStop();
                if (play.m_shouldRestartScene) {
                    m_materialPlaySnapshot->FinishRestore(); // □ → ▷ が同じフレームなら、戻して比べた後に、次の ▷ の値を覚える
                }
                CaptureSceneForStopIfNeeded();
            }
#else
            m_world->ApplyPendingSceneChange();
#endif
            // 回帰テストの段を進める（Scene の切り替えを当てた後。撮るフレームなら、ここで頼む（このフレームの Draw の後に書く）
            RegressionFrameAction regressionAction;
            if (m_regression) {
                const SceneManager& sceneManager = m_world->GetSceneManager();
                const bool isSceneReady = sceneManager.FindCurrent() != nullptr && !sceneManager.HasPendingRequest();
                // 裏読みを待っている資産の数（数える口は ENGINE_DEBUG_TOOLS の構成だけにある。Release は数えない）
                std::optional<std::size_t> pendingLoads;
#if ENGINE_DEBUG_TOOLS
                pendingLoads = m_assetManager->GetPendingPreloadJobCount() + m_assetManager->GetArrivedPreloadResultCount();
#endif
                regressionAction = m_regression->BeginFrame(isSceneReady, pendingLoads);
                if (regressionAction.m_shotFrame.has_value()) {
                    RequestScreenshot(m_settings.m_regressionOutputDirectory / "shots" / std::format("frame_{:03}.png", *regressionAction.m_shotFrame));
                }
            }
            // フレームの番号は IGame::OnUpdate より前に進める（そこで始めたコルーチンも、このフレームの再開の段では動かさない）
            m_world->NewFrame();
            // 前のフレームの描画の要求を取り除いてから、このフレームの要求を積む（World::CollectRender が、Scene の MeshRenderer などから積む）
            m_renderFrame->m_queue.Clear();
#if ENGINE_DEBUG_TOOLS
            // 閉じる前の確かめで止めているフレームは、IGame::OnUpdate も呼ばない（World と同じ、BeginFrame の 1 つの答えで決める）
            if (!play.m_isHeld) {
                game.OnUpdate(deltaTime);
            }
#else
            game.OnUpdate(deltaTime);
#endif
#if ENGINE_DEBUG_TOOLS
            // World を進めるのは、再生と、一時停止の間の 1 フレーム進めるのフレームだけ。停止と一時停止の間は OnStart と生成と破棄の反映だけ（描く要求は集める）。
            // 音は、再生の間だけ鳴らす（1 フレーム進めるのフレームも止めたまま）。Game の OnUpdate（F9、F11、F5）は、
            // 閉じる前の確かめで止めている間のほかは、いつも呼ぶ
            if (play.m_shouldUpdateWorld) {
                m_world->Update(deltaTime, Time::GetUnscaledDeltaTime());
            }
            else if (!play.m_isHeld) {
                m_world->StartPending(); // OnStart が動くので、閉じる前の確かめで止めている間は呼ばない
            }
            m_audioSystem->SetPaused(m_playMode.GetState() != PlayState::Playing || play.m_isHeld);
#else
            m_world->Update(deltaTime, Time::GetUnscaledDeltaTime());
#endif
            // 3D の音は、LateUpdate で AudioListener と AudioSource が置いた位置で当てる
            m_audioSystem->Update();
#if ENGINE_DEBUG_TOOLS
            m_renderFrame->m_isLodViewFrozen = m_renderSystem->GetMeshletCullDebug().IsLodViewFrozen(); // DOD-2 の ⑫b
#endif
            m_world->CollectRender(*m_renderFrame);
#if ENGINE_DEBUG_TOOLS
            // 最後の的を、このフレームのメインのビューの消す色に合わせてから（色が変われば作り直す。フレームの外）、Game の窓に出す（8c-1。絵を出した後は、
            // このフレームの Draw まで的を作り直さない）
            m_renderSystem->SetFinalTargetClearColor(m_renderFrame->m_mainView.m_clearColor);
            // 保存していない変更（停止の間だけ数える）を、窓の題名の * に渡し、窓を閉じる頼みを見る。Scene のファイルの近道のキーと窓（エンジン化の E2 ⑤）
            {
                const bool isSceneDirty = m_sceneEditTools.m_hasUnsavedSceneEdits && m_playMode.GetState() == PlayState::Stopped;
                m_sceneViewPanel->SetSceneDirty(isSceneDirty);
                m_gameViewPanel->SetSceneDirty(isSceneDirty);
                m_sceneDebugPanel->SetSceneDirty(isSceneDirty);
                // 閉じる頼み（×、Alt+F4、メニューの「終わる」）の 1 段目は、Scene の切り替えと ▷ の写しの後の、この 1 か所で見る
                // （▷ を押した直後でも、再生の前の変更を見落とさないように）。窓の頼みは Window がいつも預かる。変更が無ければ終わる予定にし、2 段目（DecideEditorQuit）で決める
                // ここは IGame::OnUpdate と World の更新の後なので、ゲームが止まるのは次のフレームから
                const bool isCloseRequested = m_window->TryTakeCloseRequest();
                if (std::exchange(m_isEditorQuitAsked, false) || isCloseRequested) {
                    m_sceneFileCommands->RequestQuit();
                }
                if (!m_quitPlan.IsScheduled()) {
                    m_quitPlan.Reset(); // 続けて見送った数は、予定が途切れたら初めから数える
                }
                m_sceneFileCommands->HandleShortcuts();
                m_sceneFileCommands->Show();
                m_componentFileCommands->Show(m_debugImGuiSystem->GetLanguage());
            }
            // 画面の一番上の帯（再生と停止。8c-2b。頼みは次のフレームの頭の BeginFrame で効く）
            // 確かめの窓を出している間は受けない（停止の間の確かめが、出したまま再生に変わらないように）
            m_playModeToolbar->Show(m_playMode, m_debugImGuiSystem->IsMainToolbarVisible(),
                m_sceneFileCommands->IsConfirmingQuitWhilePlaying() || m_sceneFileCommands->IsConfirmingUnsavedEdits());
            m_gameViewPanel->Show(m_renderFrame->m_queue, isGameViewMaximized, areEditorBarsHidden);
            if (isGameViewMaximized) {
                // Game の窓の最大表示: ほかの窓（Scene、階層とインスペクター、資産、途中の的、ログ、プロジェクト、Game の OnDebugGui の窓）を出さない
                // （ドッキングした窓は、出さない間も元の節に残る。DebugImGuiSystem が dockspace を生かしておく）。編集用の視点も描かず、途中の的も写さない。
                // ログは、窓を出さずに溜めから写して数える（戻したときに行が欠けないように）
                m_renderFrame->m_editorView.reset();
                m_renderFrame->m_editorLines.clear();
                m_renderSystem->SetDebugTargetViewRequest(DebugTargetViewRequest{});
                m_logPanel->CollectWithoutWindow();
            }
            else {
                // Scene の窓（8c-2）。絵を出したフレームだけ、編集用の視点が入る（出さなかったフレームは空。RenderSystem::Draw は、入っているフレームだけ編集用の的に描く）
                m_renderFrame->m_editorView = m_sceneViewPanel->Show(m_renderFrame->m_mainView);
                // Scene の窓の格子（8c-2c。絵を出したフレームだけ入る。EditorLinePass が編集用の視点にだけ描く）
                m_sceneViewPanel->BuildEditorLines(m_renderFrame->m_editorLines);
            }
            // 見えている視点だけを描く（8c-2 の問 2。Game の窓の絵が見えないフレームは、メインの視点を描かない。F9 のフレームは RenderSystem が描く）と、
            // Game の窓の上の帯の「デバッグの線」
            m_renderFrame->m_isMainViewHidden = !m_gameViewPanel->IsImageVisible();
            m_renderFrame->m_isMainViewDebugLinesHidden = !m_gameViewPanel->AreDebugLinesVisible();
            // Scene の窓の下の帯の「デバッグの線」（8c-2c）
            m_renderFrame->m_isEditorViewDebugLinesHidden = !m_sceneEditTools.m_areDebugLinesVisible;
            // Game の窓の最大表示の間は、この下の窓を出さない（Game の OnDebugGui も呼ばない。IGame.h）
            if (!isGameViewMaximized) {
                // 階層とインスペクターを先に出す（Game の OnDebugGui は、窓で直した値を同じフレームで見る）
                // 再生の間（動いている間）の道具のキーは、Scene の窓が前のときだけ効く（8c-2c）
                // 階層とインスペクターの窓の CPU の時間も、描画の時間に足す（階層の窓は、開いている行を平らに並べてから、見えている行だけを作る。DOD-1 の ①⑥）
                const std::chrono::steady_clock::time_point sceneDebugPanelStart = std::chrono::steady_clock::now();
                RefreshInspectedMaterialState(false);
                m_sceneDebugPanel->Show(m_world->GetSceneManager().FindCurrent(), m_renderFrame->m_mainView, m_playMode.GetState() == PlayState::Playing,
                    m_sceneFileCommands->IsConfirmingQuitWhilePlaying());
                // 選んだ物の塊の球の線（プロファイラーの窓の印。DOD-2 の ⑫b）
                if (m_renderSystem->GetMeshletCullDebug().IsSelectedMeshletSpheresShown()) {
                    if (const Scene* const scene = m_world->GetSceneManager().FindCurrent(); scene != nullptr) {
                        if (const GameObject* const selected = scene->Resolve(m_sceneDebugPanel->GetSelected()); selected != nullptr) {
                            DrawSelectedMeshletSpheres(*selected, *m_debugDraw);
                        }
                    }
                }
                // インスペクターに出している Material の資産を直し終えた・「保存」を押した（M2）
                if (m_sceneDebugPanel->ConsumeMaterialSaveRequest()) {
                    static_cast<void>(m_sceneFileCommands->SaveMaterialAsset(m_sceneDebugPanel->GetInspectedMaterial()));
                    RefreshInspectedMaterialState(true);
                }
                if (m_sceneDebugPanel->ConsumeInspectedMaterialEdited()) {
                    RefreshInspectedMaterialState(true);
                    m_unsavedMaterialMarksTime = {};
                }
                // 「ファイルから読み直す」（M4）: 読み直した値の差を、元に戻す命令にする
                if (m_sceneDebugPanel->ConsumeMaterialReloadRequest()) {
                    if (const std::shared_ptr<Material>& material = m_sceneDebugPanel->GetInspectedMaterial(); material != nullptr) {
                        MaterialEditRecorder recorder;
                        recorder.Track(*m_assetManager, material);
                        if (m_sceneFileCommands->ReloadMaterialAsset(material) == SceneFileCommands::MaterialReloadResult::Reloaded) {
                            static_cast<void>(recorder.Commit(m_editorCommands, "Material を読み直す", "Reload material"));
                        }
                        RefreshInspectedMaterialState(true);
                        m_unsavedMaterialMarksTime = {};
                    }
                }
                // 戻せなかった Material の「Material の確かめを開く」（M3）
                if (m_sceneDebugPanel->ConsumeMaterialCheckRequest()) {
                    m_sceneFileCommands->OpenKeptEditsWindow();
                }
                // インスペクターの欄で直した値も、場面を変えた印にする（エンジン化の E2 ⑤）
                if (m_sceneDebugPanel->ConsumeSceneEdited()) {
                    m_sceneEditTools.m_hasUnsavedSceneEdits = true;
                }
                // 階層の「プレハブとして保存」と、階層と Scene の窓に引っ張って置いたプレハブ（エンジン化の E2 ⑥）。置いた物は階層で選ぶ
                // 階層の右クリック・名前の欄・キーからの、場面の物の操作（エンジン化の E3 ①）
                if (const std::optional<SceneEditRequest> editRequest = m_sceneDebugPanel->TakeEditRequest()) {
                    ApplySceneEdit(*editRequest);
                }
                if (const std::optional<GameObjectHandle> prefabSource = m_sceneDebugPanel->TakePrefabSaveRequest()) {
                    m_sceneFileCommands->RequestSaveAsPrefab(*prefabSource);
                }
                // 置いた物は、元に戻せる「作る」として積む（エンジン化の E3 ⑤）
                const auto pushPlaced = [this](const GameObject* placed) {
                    Scene* const current = m_world->GetSceneManager().FindCurrent();
                    if (GameObject* object = current != nullptr && placed != nullptr ? current->Resolve(placed->GetHandle()) : nullptr) {
                        PushCreatedObject(*current, m_editorCommands, *object, std::format("置く（{}）", object->GetName()), std::format("Place {}", object->GetName()));
                        m_sceneDebugPanel->Select(object->GetHandle());
                    }
                };
                if (const std::optional<std::string> dropped = m_sceneDebugPanel->TakeDroppedPrefab()) {
                    pushPlaced(m_sceneFileCommands->PlacePrefab(*dropped, nullptr));
                }
                if (const std::optional<SceneViewPanel::DroppedPrefab> dropped = m_sceneViewPanel->TakeDroppedPrefab()) {
                    pushPlaced(m_sceneFileCommands->PlacePrefab(dropped->m_path, &dropped->m_position));
                }
                const std::array<FrameTimingSample, 1> sceneDebugPanelSample = { {
                    { L"SceneDebugPanel", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - sceneDebugPanelStart).count() },
                } };
                m_renderSystem->AddCpuTimings(sceneDebugPanelSample);
                // 資産の窓（縮小の絵は、このフレームの Draw の ImGuiPass が枡の GPU のハンドルを記録する。窓は、Draw の後の ReleaseShownTextures まで持つ）
                m_assetDebugPanel->Show();
                // 途中の的の窓（このフレームの Draw で写す的の頼みを、RenderSystem に入れる。9e1 の a⑤）
                m_renderTargetDebugPanel->Show();
                // VRAM の窓（Backlog 13。0.5 秒ごとに値を読む）
                m_gpuMemoryDebugPanel->Show();
                // フレームの流れの窓（Backlog 14）
                m_frameLatencyDebugPanel->Show();
                // Render Graph の窓（Backlog 16。前のフレームのグラフの様子）
                m_renderGraphDebugPanel->Show();
                // ログの窓（新しい行を Logger の溜めから写す。窓が見えない間も写して数える。8c-1）
                m_logPanel->Show();
                // プロジェクトの窓（8c-3。縮小の絵は資産の窓と同じく、Draw の後の ReleaseShownTextures まで持つ）。ログの窓の後に出す（既定の配置を作った最初のフレームは、
                // 同じ下の場所で先に出した窓のタブが前になるので、ログのタブを前に残す）。窓の「シェーダーを読み直す（F5）」は、F5 と同じ頼みにする（描画の後に
                // ReloadPendingShaders が読み直す）
                // 窓の「場面に置く」「選んだ物に付ける」（9m7）のために、今の場面があるか、場面の切り替えの予約を待っているか（その間に置いた物は
                // 切り替えで消えるので押せなくする。単位 ① のレビューの C12）、階層で選んでいる骨のある物（と名前）を渡す
                {
                    SceneManager& sceneManager = m_world->GetSceneManager();
                    Scene* const currentScene = sceneManager.FindCurrent();
                    ProjectSceneContext sceneContext;
                    sceneContext.m_hasScene = currentScene != nullptr;
                    sceneContext.m_isSceneSwitchPending = sceneManager.HasPendingRequest();
                    // 場面を変えた印（場面が替わったら、上のギズモの所で下ろしてある）。確かめるのは停止の間だけ（再生と一時停止の間に変えた物は、□ でどのみち
                    // ▷ の時の場面に戻る。レーン J）
                    sceneContext.m_hasUnsavedSceneEdits = m_sceneEditTools.m_hasUnsavedSceneEdits && m_playMode.GetState() == PlayState::Stopped;
                    sceneContext.m_canSaveScene = m_sceneFileCommands->CanSaveCurrentScene();
                    if (const GameObject* selected = currentScene != nullptr ? currentScene->Resolve(m_sceneDebugPanel->GetSelected()) : nullptr) {
                        const Animator* animator = selected->FindComponent<Animator>();
                        if (animator != nullptr && animator->FindSkeleton() != nullptr) {
                            sceneContext.m_hasAttachTarget = true;
                            sceneContext.m_attachTargetName = selected->GetName();
                        }
                    }
                    m_projectPanel->SetSceneContext(std::move(sceneContext));
                }
                // 保存していない Material の資産の木の印（ファイルを読んで比べるので 1 秒ごと。閉じる時の確かめと同じ物。M3）
                if (constexpr std::chrono::seconds kMarksInterval(1); std::chrono::steady_clock::now() - m_unsavedMaterialMarksTime >= kMarksInterval) {
                    m_projectPanel->SetUnsavedMaterialAssets(m_sceneFileCommands->CollectQuitMaterials().m_unsavedPaths);
                    m_unsavedMaterialMarksTime = std::chrono::steady_clock::now();
                }
                m_projectPanel->Show();
                // プロジェクトの窓で選んだ Material の資産を読み、インスペクターに出す（後に選んだ方を出す。読めなければ、インスペクターに読めないと出す。
                // Material の資産をインスペクターで直す M1）
                if (const std::optional<std::filesystem::path> materialPath = m_projectPanel->ConsumeMaterialSelected()) {
                    m_sceneDebugPanel->InspectMaterialAsset(*materialPath, m_assetManager->LoadMaterial(*materialPath));
                    RefreshInspectedMaterialState(true);
                }
                if (m_projectPanel->ConsumeShaderReloadRequest()) {
                    RequestShaderReload();
                }
                // 窓の頼みを受けて、場面に置く・選んだ物に付ける（読むのは主のスレッド。置いた物は、次のフレームから更新と描画の対象になる）
                if (const std::optional<ProjectSceneAction> action = m_projectPanel->ConsumeSceneAction()) {
                    if (Scene* const currentScene = m_world->GetSceneManager().FindCurrent()) {
                        if (action->m_kind == ProjectSceneAction::Kind::PlaceModel) {
                            if (const GameObject* placed = PlaceModelInScene(*currentScene, *m_assetManager, *m_renderSystem, action->m_assetPath, action->m_shader)) {
                                m_sceneDebugPanel->Select(placed->GetHandle());
                                m_sceneEditTools.m_hasUnsavedSceneEdits = true; // 場面を変えた印（レーン J）
                                // 置いた形も、元に戻せる「作る」として積む（エンジン化の E3 ⑤）
                                if (GameObject* object = currentScene->Resolve(placed->GetHandle())) {
                                    PushCreatedObject(*currentScene, m_editorCommands, *object, std::format("置く（{}）", object->GetName()), std::format("Place {}", object->GetName()));
                                }
                            }
                        }
                        else if (GameObject* selected = currentScene->Resolve(m_sceneDebugPanel->GetSelected())) {
                            if (AttachMotionToObject(*selected, *m_assetManager, action->m_assetPath)) {
                                m_sceneEditTools.m_hasUnsavedSceneEdits = true; // 場面を変えた印（レーン J）
                            }
                        }
                    }
                }
                // 「この版について」の窓（開いている間だけ出る。エンジン化の E0b）
                m_aboutWindow->Show(m_debugImGuiSystem->GetLanguage());
                // 「デバッグ」の窓の▷から移した窓（配置の頼み 2026-11-25 の ②）
                m_projectSettingsWindow->Show();
                m_profilerWindow->Show();
                m_inputDebugWindow->Show();
                m_wetnessDebugWindow->Show(m_world->GetSceneManager().FindCurrent());
                m_lightingDebugWindow->Show();
                game.OnDebugGui();
            }
            // ゲームの終わる頼み（RequestQuit）: エディターは閉じず、再生を止めて編集に戻る（□ と同じ。Scene の作り直しは次のフレームの頭）。
            // このフレームの Scene の更新と帯の操作と OnDebugGui の後に見るので、Scene を途中で消さず、使わなかった頼みを次のフレームに残さない
            // 閉じる前の確かめをしている間の頼みは使わない（閉じる頼みを先に扱う）
            if (m_gameQuitRequest.TakeShouldStopPlaying(play) && !m_sceneFileCommands->IsConfirmingQuitWhilePlaying()) {
                ENGINE_LOG_INFO("The game requested to quit. Stopped playing and returned to editing.");
                m_playMode.RequestStop();
            }
            DecideEditorQuit();
#endif

            // World の段ごとの CPU の時間を、描画の時間に足す（Draw の終わりの EndFrame が、走らせた間の平均に入れる。DOD-1 の ①）
            m_renderSystem->AddCpuTimings(MakeWorldTimingSamples(m_world->GetTimings()));
            m_renderSystem->Draw(*m_renderFrame);
            // デバイスが落ちたら（GPU のリセットなど）か、フレームのコマンドリストを閉じられなかったら（記録の誤り）、それ以降は描けないので周回を抜ける
            // （Error は GraphicsDevice が出してある。どちらも GraphicsDevice::Finalize が片付け方を選ぶ）
            if (m_graphicsDevice->IsRenderingStopped()) {
                const char* const reason = m_graphicsDevice->IsDeviceLost() ? "the graphics device is lost" : "a frame could not be recorded";
                ENGINE_LOG_ERROR(m_graphicsDevice->IsDeviceLost() ? "The graphics device is lost. Quitting." : "A frame could not be recorded. Quitting.");
                // このフレームの撮る頼みと読み直しの頼みは、ここで捨てる（Finalize の「次の Draw の前に終えた」の Warn は、最後の Draw の後に頼まれた物だけに出す）
                if (m_pendingScreenshot) {
                    ENGINE_LOG_WARN(std::format("The screenshot is not taken because {}.", reason));
                    m_pendingScreenshot.reset();
                }
#if ENGINE_DEBUG_TOOLS
                if (m_isShaderReloadRequested) {
                    ENGINE_LOG_WARN(std::format("The shaders are not reloaded because {}.", reason));
                    m_isShaderReloadRequested = false;
                }
#endif
                exitCode = 1;
                if (m_regression) {
                    m_regression->Fail(std::string("the run stopped because ") + reason + ".");
                }
                break;
            }
#if ENGINE_DEBUG_TOOLS
            // 資産の窓が縮小のために持つテクスチャは、ImGuiPass が記録し終えたので手放す（GPU が読み終わるまでは、資源と枡の遅延解放が守る。
            // 次のフレームの Scene の切り替えより前に手放す）
            m_assetDebugPanel->ReleaseShownTextures();
            m_projectPanel->ReleaseShownTextures();
#endif
            // フレームの流れの測り（Present の番号と、画面に出た時刻か GPU が済んだ時刻。Backlog 14）
            UpdateFrameLatencyMeasurements();
            // VSync のときの同期の間隔（自動なら、このフレームの重さで 1 か 2 を決めて、次の Present に当てる）
            UpdatePresentInterval();
            // Scene の切り替えの前後の VRAM の 1 行（FW12_VRAM_LOG が 1 のときだけ。Backlog 13）
            if (m_gpuMemorySceneLog) {
                m_gpuMemorySceneLog->Update(*m_graphicsDevice, m_world->GetSceneManager());
            }
            // 撮る頼みがあれば、Draw が読んだ絵を書く（同じ周回の中なので、このフレームで終わりを頼んでも書かれる）
            WritePendingScreenshot();
            if (m_regression) {
                EndRegressionFrame(regressionLastFrameEnd, isFirstFrame, regressionAction.m_shouldQuit);
            }
            if (isFirstFrame) {
                // 最初のフレームを出した印（手元の道具は、この行から閉じるまでの秒を数える。GPU ベースの検証を入れた Debug では、PSO を初めて使う
                // ときにドライバーが検証入りのシェーダーを作り直すので、最初のフレームが 30 秒近くかかることがある）
                const std::optional<double> milliseconds = TryGetMillisecondsSinceProcessStart();
                ENGINE_LOG_INFO(milliseconds ? std::format("Presented the first frame {:.1f} ms after the process started.", *milliseconds)
                                             : std::string("Presented the first frame."));
            }
            isFirstFrame = false;
#if ENGINE_DEBUG_TOOLS
            // 読み直しの頼みがあれば、描画の外で Engine の標準のシェーダーと Game のシェーダー（8h）を入れ替える（次のフレームの Draw から効く。EndFrame で積んだ後なので、古い PSO は次に積む値で遅延解放される）
            ReloadPendingShaders();
            // 資産の窓で頼まれたテクスチャも、描画の外で読み直す（同じ Texture の中身を作り直す。新しい枡を借り、前の資源と枡は GPU が使い終わってから
            // 手放すので、まだ読まれている枡を書き換えない。次のフレームの Draw から新しい絵になる）
            m_assetManager->ReloadPendingTextures();
            // デバッグの線は積んだフレームだけ描く（Update と OnDebugDraw で積んだ線を描いた後に消す）
            m_debugDraw->Clear();
#endif
        }

        // Scene は Game 側のサービスを借りていることがあるので、OnFinalize より先に下ろす（□ のために取っておいた Scene も、Mesh などの持ち手を持つので、ここで手放す）
#if ENGINE_DEBUG_TOOLS
        m_sceneForStop.reset();
        m_materialPlaySnapshot->Clear();
#endif
        m_world->Finalize();
#if ENGINE_DEBUG_TOOLS
        m_runningGame = nullptr;
#endif
        game.OnFinalize();
        if (m_regression) {
            exitCode = FinishRegressionRun(exitCode);
        }
        return exitCode;
    }

#if ENGINE_DEBUG_TOOLS
    void Application::DecideEditorQuit() {
        if (!m_quitPlan.IsScheduled()) {
            return;
        }
        EditorQuitState now;
        now.m_playState = m_playMode.GetState();
        // Material だけの変更も見る（停止の間はファイルを読むが、終わる予定の間の数フレームだけ。R7）
        now.m_check = m_unsavedEditsAcrossPlay.GetQuitCheck(now.m_playState, m_sceneEditTools.m_hasUnsavedSceneEdits,
            m_sceneFileCommands->CollectQuitMaterials().HasAny());
        now.m_hasPlayTransition = m_playMode.HasPendingTransition();
        now.m_isRestoringScene = m_sceneRestoredForStop != nullptr;
        now.m_isCopyPending = m_shouldCaptureSceneForStop;
        now.m_hasScene = m_world->GetSceneManager().FindCurrent() != nullptr;
        now.m_hasUnsavedMark = m_sceneEditTools.m_hasUnsavedSceneEdits;
        now.m_hasPendingDrop = m_sceneDebugPanel->HasPendingFieldDrop();
        now.m_isDraggingGizmo = m_sceneDebugPanel->IsDraggingGizmo();
        const char* const blocker = EditorQuitPlan::FindBlocker(m_quitPlan.GetScheduledState(), now);
        switch (m_quitPlan.Decide(blocker)) {
        case EditorQuitStep::None:
            break;
        case EditorQuitStep::Quit:
            QuitMainLoop();
            break;
        case EditorQuitStep::Retry:
            m_isEditorQuitAsked = true; // 次のフレームの 1 段目で、もう一度見る
            break;
        case EditorQuitStep::Ask:
            // 変更の印は書き換えない（「やめる」の後に、印だけが残らないように）。窓は次のフレームに出る
            ENGINE_LOG_INFO(std::format("Could not decide whether unsaved changes remain ({}). Asking before closing.", blocker));
            m_sceneFileCommands->AskBeforeQuitUndecided(
                m_unsavedEditsAcrossPlay.GetUndecidedCheck(now.m_playState, now.m_isCopyPending || now.m_hasPlayTransition));
            break;
        }
    }
#endif

    void Application::RequestQuit() {
#if ENGINE_DEBUG_TOOLS
        m_gameQuitRequest.Request();
#else
        QuitMainLoop();
#endif
    }

#if ENGINE_DEBUG_TOOLS
    void Application::RequestShaderReload() {
        if (!m_isInitialized) {
            ENGINE_LOG_ERROR("failed: Application::RequestShaderReload is called before Initialize.");
            return;
        }
        if (m_settings.m_engineShaderSourceDirectory.empty()) {
            ENGINE_LOG_WARN("The shaders are not reloaded because ApplicationSettings::m_engineShaderSourceDirectory is empty.");
            return;
        }
        m_isShaderReloadRequested = true;
    }

    void Application::SetGameViewOverlayTextSource(std::function<std::string(DebugLanguage)> source) {
        ENGINE_ASSERT(m_gameViewPanel != nullptr, "Application is not initialized.");
        m_gameViewPanel->SetOverlayTextSource(std::move(source));
    }

    const ShaderReloadResult* Application::FindLastShaderReloadResult() const { return m_lastShaderReloadResult ? &*m_lastShaderReloadResult : nullptr; }

    void Application::ReloadPendingShaders() {
        if (!m_isShaderReloadRequested) {
            return;
        }
        m_isShaderReloadRequested = false;
        m_lastShaderReloadResult = m_renderSystem->ReloadShaders(m_settings.m_engineShaderSourceDirectory, *m_assetManager);
    }

    void Application::RestoreUnsavedEditsAfterStop() {
        const Scene* const restored = std::exchange(m_sceneRestoredForStop, nullptr);
        Scene* const current = m_world->GetSceneManager().FindCurrent();
        if (restored == nullptr) {
            if (current != m_sceneOfEdits) {
                m_unsavedEditsAcrossPlay.OnSceneReplaced();
            }
            return;
        }
        if (current != restored) {
            m_unsavedEditsAcrossPlay.Clear(); // 戻すはずの Scene と違う物には、印を置かない
            return;
        }
        // 戻した Scene を今の編集の相手にしてから印を置く（次のフレームの頭の比べで、印を下ろさないように）
        m_sceneOfEdits = current;
        m_editorCommands.Clear();
        m_sceneEditTools.m_hasUnsavedSceneEdits = m_unsavedEditsAcrossPlay.TakeForRestoredScene();
    }

    void Application::RequestSceneResetForStop() {
        if (m_sceneForStop == nullptr) {
            m_unsavedEditsAcrossPlay.Clear(); // 作り直さないので、今の印をそのまま使う
            if (!m_hasWarnedSceneNotResettable) {
                ENGINE_LOG_WARN("The scene is not reset on stop: the current scene cannot be recreated (Scene::CreateFreshCopy returns nothing). It is not recreated, and a scene change already requested during play still takes place.");
                m_hasWarnedSceneNotResettable = true;
            }
            return;
        }
        // 再生の間に入った切り替えの予約（裏読みの途中の物も）は捨てて、作り直しを予約する（Request は、前の予約があると Warn を出すため）
        SceneManager& sceneManager = m_world->GetSceneManager();
        sceneManager.CancelRequest();
        m_sceneRestoredForStop = m_sceneForStop.get();
        sceneManager.Request(std::move(m_sceneForStop));
    }

    void Application::RefreshInspectedMaterialState(bool isForced) {
        const std::shared_ptr<Material>& material = m_sceneDebugPanel->GetInspectedMaterial();
        if (material == nullptr) {
            m_isInspectedMaterialUnsaved = false;
            m_sceneDebugPanel->SetInspectedMaterialState({});
            return;
        }
        // ファイルを読んで比べるので、毎フレームはしない（外で書き替えた時と、置いた値が次のフレームに入った時も、0.5 秒のうちに追いつく）
        constexpr std::chrono::milliseconds kCheckInterval(500);
        const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
        if (isForced || now - m_inspectedMaterialCheckTime >= kCheckInterval) {
            m_isInspectedMaterialUnsaved = m_sceneFileCommands->IsMaterialAssetUnsaved(material);
            m_inspectedMaterialCheckTime = now;
        }
        m_sceneDebugPanel->SetInspectedMaterialState({ .m_isUnsaved = m_isInspectedMaterialUnsaved,
            .m_canSave = m_sceneFileCommands->CanSaveMaterialAsset(),
            .m_isPlaying = m_playMode.GetState() != PlayState::Stopped,
            .m_isBlocked = m_sceneFileCommands->IsMaterialAssetBlocked(material) });
    }

    void Application::ApplySceneEdit(const SceneEditRequest& request) {
        // 作った直後の物の覚えは、すぐ次の頼みにだけ効かせる（間に別の頼みがあれば、名前を変えても「作る」にまとめない。C1）
        const GameObjectHandle createdForRename = std::exchange(m_createdForRename, GameObjectHandle{});
        Scene* const scene = m_world->GetSceneManager().FindCurrent();
        if (scene == nullptr) {
            return;
        }
        GameObject* const target = scene->Resolve(request.m_target);
        if (request.m_target != GameObjectHandle{} && target == nullptr) {
            return; // 頼んだ後に消えた物
        }
        GameObjectHandle selected;
        bool isChanged = false;
        // 頼みの物が複数選びの中なら、選んだ全部（祖先が選ばれていない物だけ）に効かせる（エンジン化の E3 ⑤）
        std::vector<GameObject*> targets;
        if (target != nullptr) {
            const std::vector<GameObjectHandle>& selection = m_sceneDebugPanel->GetSelection();
            if (selection.size() > 1 && std::find(selection.begin(), selection.end(), target->GetHandle()) != selection.end()) {
                for (const GameObjectHandle handle : selection) {
                    if (GameObject* object = scene->Resolve(handle)) {
                        targets.push_back(object);
                    }
                }
                targets = FilterTopMostObjects(targets);
            }
            else {
                targets.push_back(target);
            }
        }
        // 複数の物にした命令は、1 つにまとめる
        const auto mergeCommands = [this, &targets](std::size_t before, std::string_view label, std::string_view labelEnglish) {
            const std::size_t pushed = m_editorCommands.GetUndoCount() - before;
            if (pushed > 1) {
                m_editorCommands.MergeLast(pushed, std::format("{}（{} 個）", label, pushed), std::format("{} {} objects", labelEnglish, pushed));
            }
            static_cast<void>(targets);
        };
        switch (request.m_kind) {
        case SceneEditRequest::Kind::Create:
            selected = CreateSceneObject(*scene, m_editorCommands, request.m_create, target, m_sceneViewPanel->GetPivotPoint());
            isChanged = selected != GameObjectHandle{};
            // 作った直後に、その行を名前の欄にする（作る 3 つの道だけ。C1）
            if (isChanged) {
                m_createdForRename = selected;
                m_undoCountAfterCreate = m_editorCommands.GetUndoCount();
                m_sceneDebugPanel->BeginRenameAfterCreate(selected);
            }
            break;
        case SceneEditRequest::Kind::Delete: {
            const std::size_t before = m_editorCommands.GetUndoCount();
            for (GameObject* object : targets) {
                isChanged = DeleteSceneObject(*scene, m_editorCommands, *object) || isChanged;
            }
            mergeCommands(before, "消す", "Delete");
            break;
        }
        case SceneEditRequest::Kind::Duplicate: {
            const std::size_t before = m_editorCommands.GetUndoCount();
            for (GameObject* object : targets) {
                const GameObjectHandle copy = DuplicateSceneObject(*scene, m_editorCommands, *object);
                selected = copy != GameObjectHandle{} ? copy : selected;
            }
            isChanged = selected != GameObjectHandle{};
            mergeCommands(before, "複製", "Duplicate");
            break;
        }
        case SceneEditRequest::Kind::Copy:
            m_objectClipboard.clear();
            for (GameObject* object : targets) {
                m_objectClipboard.push_back(WriteObjectTreeJson(*object));
            }
            break;
        case SceneEditRequest::Kind::Paste: {
            // 選んだ物の後（同じ親）に貼る。選んでいなければ根に
            GameObject* const parent = target != nullptr && target->GetTransform().FindParent() != nullptr ? &target->GetTransform().FindParent()->GetGameObject() : nullptr;
            std::optional<std::size_t> siblingIndex;
            if (parent != nullptr) {
                siblingIndex = target->GetTransform().GetSiblingIndex() + 1;
            }
            const std::size_t before = m_editorCommands.GetUndoCount();
            for (const JsonValue& tree : m_objectClipboard) {
                const GameObjectHandle pasted = PasteObjectTree(*scene, m_editorCommands, tree, parent, siblingIndex);
                selected = pasted != GameObjectHandle{} ? pasted : selected;
                if (siblingIndex) {
                    ++*siblingIndex;
                }
            }
            isChanged = selected != GameObjectHandle{};
            mergeCommands(before, "貼る", "Paste");
            break;
        }
        case SceneEditRequest::Kind::Rename:
            if (target != nullptr && target->GetName() != request.m_name) {
                if (request.m_target == createdForRename) {
                    RenameCreatedSceneObject(*scene, m_editorCommands, *target, request.m_name, m_undoCountAfterCreate);
                }
                else {
                    RenameSceneObject(*scene, m_editorCommands, *target, request.m_name);
                }
                isChanged = true;
            }
            break;
        case SceneEditRequest::Kind::Unpack:
            selected = target != nullptr ? UnpackPrefabInstance(*scene, m_editorCommands, *target) : GameObjectHandle{};
            isChanged = selected != GameObjectHandle{};
            break;
        case SceneEditRequest::Kind::AddComponent:
            isChanged = target != nullptr && AddSceneComponent(*scene, m_editorCommands, *target, request.m_name) != nullptr;
            selected = isChanged ? target->GetHandle() : GameObjectHandle{};
            break;
        case SceneEditRequest::Kind::RemoveComponent:
        case SceneEditRequest::Kind::MoveComponent: {
            const std::vector<Component*> components = target != nullptr ? target->GetComponents() : std::vector<Component*>{};
            if (request.m_componentIndex < components.size()) {
                Component& component = *components[request.m_componentIndex];
                isChanged = request.m_kind == SceneEditRequest::Kind::RemoveComponent ? RemoveSceneComponent(*scene, m_editorCommands, component)
                                                                                        : MoveSceneComponent(*scene, m_editorCommands, component, request.m_componentDestination);
            }
            break;
        }
        case SceneEditRequest::Kind::Reparent: {
            GameObject* const newParent = scene->Resolve(request.m_newParent);
            if (target != nullptr && (request.m_newParent == GameObjectHandle{} || newParent != nullptr)) {
                const std::size_t before = m_editorCommands.GetUndoCount();
                std::optional<std::size_t> siblingIndex = request.m_siblingIndex;
                for (GameObject* object : targets) {
                    if (ReparentSceneObject(*scene, m_editorCommands, *object, newParent, siblingIndex)) {
                        isChanged = true;
                        if (siblingIndex) {
                            siblingIndex = object->GetTransform().GetSiblingIndex() + 1; // 選んだ物の並びのまま、続けて並べる
                        }
                    }
                }
                selected = isChanged ? target->GetHandle() : GameObjectHandle{};
                mergeCommands(before, "親を替える", "Reparent");
            }
            break;
        }
        case SceneEditRequest::Kind::Undo:
            isChanged = m_editorCommands.CanUndo();
            selected = m_editorCommands.Undo(*scene);
            break;
        case SceneEditRequest::Kind::Redo:
            isChanged = m_editorCommands.CanRedo();
            selected = m_editorCommands.Redo(*scene);
            break;
        }
        if (selected != GameObjectHandle{}) {
            m_sceneDebugPanel->Select(selected);
        }
        if (isChanged) {
            m_sceneEditTools.m_hasUnsavedSceneEdits = true; // 場面を変えた印（元に戻した後も、ファイルとは違うかもしれないので立てる）
        }
    }

    void Application::RegisterEditorMenuItems(const std::filesystem::path& readmePath) {
        EditorMenu& menu = m_debugImGuiSystem->GetEditorMenu();
        // ファイル: 新しい Scene・開く・保存・名前を付けて保存・最近の Scene（エンジン化の E2 ⑤）と、終わる（Alt+F4 と同じ。保存していない変更があれば確かめる）
        m_sceneFileCommands->RegisterMenuItems(menu);
        // ファイル: 利用者のフォルダ（設定とセーブ）を開く、設定を保存（「デバッグ」の窓の保存の▷から移した。配置の頼み 2026-11-25 の ②）
        menu.AddItem({ .m_menu = EditorMenuKind::File, .m_label = "利用者のフォルダを開く", .m_labelEnglish = "Open user data folder", .m_order = 900, .m_hasSeparatorBefore = true,
            .m_onSelected = [this] { [[maybe_unused]] const bool isOpened = TryOpenFolderInShell(m_saveStore->GetDirectory()); } }); // 開けなければ Warn
        menu.AddItem({ .m_menu = EditorMenuKind::File, .m_label = "設定を保存", .m_labelEnglish = "Save settings", .m_order = 910,
            .m_onSelected = [this] {
                // Game が一時的に変えた設定（撮影用の Scene の MSAA の数など）を戻してから書く（settings.json に一時の値を残さない）
                if (m_runningGame != nullptr) {
                    m_runningGame->OnBeforeSaveSettings();
                }
                if (SaveSettings()) {
                    ENGINE_LOG_INFO(std::format("Saved the settings to {}.", PathToUtf8(m_saveStore->GetDirectory() / "settings.json")));
                }
            } });
        menu.AddItem({ .m_menu = EditorMenuKind::File, .m_label = "終わる", .m_labelEnglish = "Exit", .m_shortcut = "Alt+F4", .m_order = 1000, .m_hasSeparatorBefore = true,
            .m_onSelected = [this] { m_isEditorQuitAsked = true; } });
        // 窓: Engine の窓の出し入れ（「デバッグ」の窓のチェックから移した。E0b の問 M2 の A）。Game の窓は、Viewport と入力の座標の持ち主なので消さない
        const auto addPanel = [&menu](int order, const char* label, const char* labelEnglish, std::function<bool()> isEnabled, std::function<void(bool)> setEnabled) {
            menu.AddItem({ .m_menu = EditorMenuKind::Window, .m_label = label, .m_labelEnglish = labelEnglish, .m_order = order,
                .m_onSelected = [isEnabled, setEnabled] { setEnabled(!isEnabled()); }, .m_isChecked = isEnabled });
        };
        addPanel(10, "階層とインスペクター", "Hierarchy and inspector", [this] { return m_sceneDebugPanel->IsEnabled(); }, [this](bool isEnabled) { m_sceneDebugPanel->SetEnabled(isEnabled); });
        addPanel(20, "Scene の窓", "Scene view", [this] { return m_sceneViewPanel->IsEnabled(); }, [this](bool isEnabled) { m_sceneViewPanel->SetEnabled(isEnabled); });
        addPanel(30, "プロジェクトの窓", "Project", [this] { return m_projectPanel->IsEnabled(); }, [this](bool isEnabled) { m_projectPanel->SetEnabled(isEnabled); });
        addPanel(40, "ログの窓", "Log", [this] { return m_logPanel->IsEnabled(); }, [this](bool isEnabled) { m_logPanel->SetEnabled(isEnabled); });
        addPanel(50, "資産の窓", "Assets", [this] { return m_assetDebugPanel->IsEnabled(); }, [this](bool isEnabled) { m_assetDebugPanel->SetEnabled(isEnabled); });
        addPanel(60, "途中の的の窓", "Render targets", [this] { return m_renderTargetDebugPanel->IsEnabled(); }, [this](bool isEnabled) { m_renderTargetDebugPanel->SetEnabled(isEnabled); });
        // 編集 > 元に戻す・やり直す・複製・名前を変える・消す、GameObject > 作る物とプレハブを外す（エンジン化の E3 ①。階層の右クリックとキーと同じ頼み）
        const auto hasSelected = [this] {
            const Scene* scene = m_world->GetSceneManager().FindCurrent();
            return scene != nullptr && scene->Resolve(m_sceneDebugPanel->GetSelected()) != nullptr;
        };
        const auto applyToSelected = [this](SceneEditRequest::Kind kind) { ApplySceneEdit(SceneEditRequest{ kind, m_sceneDebugPanel->GetSelected(), CreateObjectKind::Empty, {} }); };
        menu.AddItem({ .m_menu = EditorMenuKind::Edit, .m_label = "元に戻す", .m_labelEnglish = "Undo", .m_shortcut = "Ctrl+Z", .m_order = 10,
            .m_onSelected = [this] { ApplySceneEdit(SceneEditRequest{ SceneEditRequest::Kind::Undo, {}, CreateObjectKind::Empty, {} }); },
            .m_isEnabled = [this] { return m_editorCommands.CanUndo(); } });
        menu.AddItem({ .m_menu = EditorMenuKind::Edit, .m_label = "やり直す", .m_labelEnglish = "Redo", .m_shortcut = "Ctrl+Y", .m_order = 20,
            .m_onSelected = [this] { ApplySceneEdit(SceneEditRequest{ SceneEditRequest::Kind::Redo, {}, CreateObjectKind::Empty, {} }); },
            .m_isEnabled = [this] { return m_editorCommands.CanRedo(); } });
        menu.AddItem({ .m_menu = EditorMenuKind::Edit, .m_label = "写す", .m_labelEnglish = "Copy", .m_shortcut = "Ctrl+C", .m_order = 25, .m_hasSeparatorBefore = true,
            .m_onSelected = [applyToSelected] { applyToSelected(SceneEditRequest::Kind::Copy); }, .m_isEnabled = hasSelected });
        menu.AddItem({ .m_menu = EditorMenuKind::Edit, .m_label = "貼る", .m_labelEnglish = "Paste", .m_shortcut = "Ctrl+V", .m_order = 26,
            .m_onSelected = [applyToSelected] { applyToSelected(SceneEditRequest::Kind::Paste); }, .m_isEnabled = [this] { return !m_objectClipboard.empty(); } });
        menu.AddItem({ .m_menu = EditorMenuKind::Edit, .m_label = "複製", .m_labelEnglish = "Duplicate", .m_shortcut = "Ctrl+D", .m_order = 30,
            .m_onSelected = [applyToSelected] { applyToSelected(SceneEditRequest::Kind::Duplicate); }, .m_isEnabled = hasSelected });
        menu.AddItem({ .m_menu = EditorMenuKind::Edit, .m_label = "名前を変える", .m_labelEnglish = "Rename", .m_shortcut = "F2", .m_order = 40,
            .m_onSelected = [this] { m_sceneDebugPanel->BeginRename(m_sceneDebugPanel->GetSelected()); }, .m_isEnabled = hasSelected });
        menu.AddItem({ .m_menu = EditorMenuKind::Edit, .m_label = "消す", .m_labelEnglish = "Delete", .m_shortcut = "Delete", .m_order = 50,
            .m_onSelected = [applyToSelected] { applyToSelected(SceneEditRequest::Kind::Delete); }, .m_isEnabled = hasSelected });
        menu.AddItem({ .m_menu = EditorMenuKind::GameObject, .m_labelEnglish = "Create", .m_order = 10,
            .m_showContents = [this](DebugLanguage language) {
                if (const std::optional<CreateObjectKind> kind = ShowCreateObjectMenuItems(language)) {
                    ApplySceneEdit(SceneEditRequest{ SceneEditRequest::Kind::Create, {}, *kind, {} });
                }
            } });
        // Component > 分類 ▸ 型（選んだ物に足す。インスペクターの「Component を足す」と同じ頼み。エンジン化の E3 ③。プレハブを置いた物は灰色）
        menu.AddItem({ .m_menu = EditorMenuKind::Component, .m_labelEnglish = "Add component", .m_order = 10,
            .m_showContents = [this](DebugLanguage language) {
                const Scene* scene = m_world->GetSceneManager().FindCurrent();
                const GameObject* selected = scene != nullptr ? scene->Resolve(m_sceneDebugPanel->GetSelected()) : nullptr;
                if (selected == nullptr || !CanEditComponents(*selected)) {
                    ImGui::TextDisabled("%s", SelectDebugText(language, "物を選ぶと足せる（プレハブを置いた物は、外した後）", "Select an object (unpack placed prefabs first)"));
                    return;
                }
                std::vector<const ComponentTypeRegistration*> registrations = TypeRegistry::GetComponents();
                std::erase_if(registrations, [](const ComponentTypeRegistration* registration) { return std::string_view(registration->m_typeId.GetName()) == "Engine::PrefabInstance"; });
                std::ranges::stable_sort(registrations, [](const ComponentTypeRegistration* lhs, const ComponentTypeRegistration* rhs) {
                    return std::string_view(lhs->m_category) < std::string_view(rhs->m_category);
                });
                std::string_view current;
                bool isOpen = false;
                for (std::size_t i = 0; i < registrations.size(); ++i) {
                    const std::string_view category = registrations[i]->m_category[0] != '\0' ? std::string_view(registrations[i]->m_category) : std::string_view("Other");
                    if (i == 0 || category != current) {
                        if (isOpen) {
                            ImGui::EndMenu();
                        }
                        current = category;
                        isOpen = ImGui::BeginMenu(std::string(category).c_str());
                    }
                    const std::string name = registrations[i]->m_typeId.GetName();
                    if (isOpen && ImGui::MenuItem((name.starts_with("Engine::") ? name.substr(8) : name).c_str())) {
                        ApplySceneEdit(SceneEditRequest{ SceneEditRequest::Kind::AddComponent, selected->GetHandle(), CreateObjectKind::Empty, name, 0, 0 });
                    }
                }
                if (isOpen) {
                    ImGui::EndMenu();
                }
            } });
        menu.AddItem({ .m_menu = EditorMenuKind::GameObject, .m_label = "親を外す", .m_labelEnglish = "Clear parent", .m_order = 90, .m_hasSeparatorBefore = true,
            .m_onSelected = [this] { ApplySceneEdit(SceneEditRequest{ SceneEditRequest::Kind::Reparent, m_sceneDebugPanel->GetSelected(), CreateObjectKind::Empty, {}, 0, 0, {}, std::nullopt }); },
            .m_isEnabled = [this] {
                const Scene* scene = m_world->GetSceneManager().FindCurrent();
                const GameObject* selected = scene != nullptr ? scene->Resolve(m_sceneDebugPanel->GetSelected()) : nullptr;
                return selected != nullptr && selected->GetTransform().FindParent() != nullptr && !IsInsidePrefabInstance(*selected);
            } });
        menu.AddItem({ .m_menu = EditorMenuKind::GameObject, .m_label = "プレハブを外す", .m_labelEnglish = "Unpack prefab", .m_order = 100, .m_hasSeparatorBefore = true,
            .m_onSelected = [applyToSelected] { applyToSelected(SceneEditRequest::Kind::Unpack); },
            .m_isEnabled = [this] {
                const Scene* scene = m_world->GetSceneManager().FindCurrent();
                const GameObject* selected = scene != nullptr ? scene->Resolve(m_sceneDebugPanel->GetSelected()) : nullptr;
                return selected != nullptr && IsPrefabInstanceRoot(*selected);
            } });
        // 編集 > プロジェクトの設定（Unity の Project Settings）、資産 > シェーダーを読み直す（F5 と同じ頼み。結果はログの窓）、窓 > 分析、窓 > 描画
        // （「デバッグ」の窓の▷から移した。配置の頼み 2026-11-25 の ②）
        menu.AddItem({ .m_menu = EditorMenuKind::Edit, .m_label = "プロジェクトの設定", .m_labelEnglish = "Project Settings", .m_order = 100, .m_hasSeparatorBefore = true,
            .m_onSelected = [this] { m_projectSettingsWindow->SetEnabled(!m_projectSettingsWindow->IsEnabled()); },
            .m_isChecked = [this] { return m_projectSettingsWindow->IsEnabled(); } });
        menu.AddItem({ .m_menu = EditorMenuKind::Assets, .m_label = "シェーダーを読み直す", .m_labelEnglish = "Reload shaders", .m_shortcut = "F5", .m_order = 100,
            .m_onSelected = [this] { RequestShaderReload(); } });
        menu.AddItem({ .m_menu = EditorMenuKind::Window, .m_subMenu = "分析", .m_subMenuEnglish = "Analysis", .m_label = "プロファイラー", .m_labelEnglish = "Profiler", .m_order = 70,
            .m_hasSeparatorBefore = true, .m_onSelected = [this] { m_profilerWindow->SetEnabled(!m_profilerWindow->IsEnabled()); },
            .m_isChecked = [this] { return m_profilerWindow->IsEnabled(); } });
        menu.AddItem({ .m_menu = EditorMenuKind::Window, .m_subMenu = "分析", .m_subMenuEnglish = "Analysis", .m_label = "入力の様子", .m_labelEnglish = "Input Debugger", .m_order = 71,
            .m_onSelected = [this] { m_inputDebugWindow->SetEnabled(!m_inputDebugWindow->IsEnabled()); }, .m_isChecked = [this] { return m_inputDebugWindow->IsEnabled(); } });
        // 濡れの窓（濡れの仕組みの wt5。窓 > 分析 の 74）
        menu.AddItem({ .m_menu = EditorMenuKind::Window, .m_subMenu = "分析", .m_subMenuEnglish = "Analysis", .m_label = "濡れ", .m_labelEnglish = "Wetness", .m_order = 74,
            .m_onSelected = [this] { m_wetnessDebugWindow->SetEnabled(!m_wetnessDebugWindow->IsEnabled()); }, .m_isChecked = [this] { return m_wetnessDebugWindow->IsEnabled(); } });
        // VRAM の窓とフレームの流れの窓（Backlog 13・14。窓 > 分析 の 72・73）
        menu.AddItem({ .m_menu = EditorMenuKind::Window, .m_subMenu = "分析", .m_subMenuEnglish = "Analysis", .m_label = "VRAM", .m_labelEnglish = "VRAM", .m_order = 72,
            .m_onSelected = [this] { m_gpuMemoryDebugPanel->SetEnabled(!m_gpuMemoryDebugPanel->IsEnabled()); }, .m_isChecked = [this] { return m_gpuMemoryDebugPanel->IsEnabled(); } });
        menu.AddItem({ .m_menu = EditorMenuKind::Window, .m_subMenu = "分析", .m_subMenuEnglish = "Analysis", .m_label = "フレームの流れ", .m_labelEnglish = "Frame latency", .m_order = 73,
            .m_onSelected = [this] { m_frameLatencyDebugPanel->SetEnabled(!m_frameLatencyDebugPanel->IsEnabled()); }, .m_isChecked = [this] { return m_frameLatencyDebugPanel->IsEnabled(); } });
        // Render Graph の窓（Backlog 16。窓 > 分析 の 74）
        menu.AddItem({ .m_menu = EditorMenuKind::Window, .m_subMenu = "分析", .m_subMenuEnglish = "Analysis", .m_label = "Render Graph", .m_labelEnglish = "Render graph", .m_order = 74,
            .m_onSelected = [this] { m_renderGraphDebugPanel->SetEnabled(!m_renderGraphDebugPanel->IsEnabled()); }, .m_isChecked = [this] { return m_renderGraphDebugPanel->IsEnabled(); } });
        menu.AddItem({ .m_menu = EditorMenuKind::Window, .m_subMenu = "描画", .m_subMenuEnglish = "Rendering", .m_label = "光", .m_labelEnglish = "Lighting", .m_order = 80,
            .m_onSelected = [this] { m_lightingDebugWindow->SetEnabled(!m_lightingDebugWindow->IsEnabled()); }, .m_isChecked = [this] { return m_lightingDebugWindow->IsEnabled(); } });
        // 窓 > 配置（右の端の一覧と同じ。E0b の問 M4 の A）と 窓 > 言語
        menu.AddItem({ .m_menu = EditorMenuKind::Window, .m_subMenu = "配置", .m_subMenuEnglish = "Layout", .m_order = 100, .m_hasSeparatorBefore = true,
            .m_showContents = [this](DebugLanguage language) { m_playModeToolbar->ShowLayoutMenuItems(language); } });
        menu.AddItem({ .m_menu = EditorMenuKind::Window, .m_subMenu = "言語", .m_subMenuEnglish = "Language", .m_order = 110,
            .m_showContents = [this](DebugLanguage) { m_debugImGuiSystem->ShowLanguageMenuItems(); } });
        // ヘルプ: この版について、README を開く（OS の既定のアプリ）
        menu.AddItem({ .m_menu = EditorMenuKind::Help, .m_label = "この版について", .m_labelEnglish = "About", .m_order = 10,
            .m_onSelected = [this] { m_aboutWindow->Open(); } });
        menu.AddItem({ .m_menu = EditorMenuKind::Help, .m_label = "README を開く", .m_labelEnglish = "Open README", .m_order = 20,
            .m_onSelected = [readmePath] { static_cast<void>(TryOpenWithShell(readmePath)); },
            .m_isEnabled = [readmePath] {
                std::error_code error;
                return !readmePath.empty() && std::filesystem::is_regular_file(readmePath, error);
            } });
    }

    void Application::CaptureSceneForStopIfNeeded() {
        if (!m_shouldCaptureSceneForStop) {
            return;
        }
        const Scene* const scene = m_world->GetSceneManager().FindCurrent();
        if (scene == nullptr) {
            return; // まだ Scene が無い（起動の最初の切り替えの前）。次のフレームで取る
        }
        m_sceneForStop = scene->CreateFreshCopy();
        m_shouldCaptureSceneForStop = false;
        // 保存していない変更の印は、写した Scene の物だけを覚える（▷ と同じフレームに別の Scene へ替わっていれば、前の Scene の印は付けない）
        const PlaySceneCopy copy = m_sceneForStop == nullptr                                       ? PlaySceneCopy::None
                                   : dynamic_cast<const DataScene*>(m_sceneForStop.get()) != nullptr ? PlaySceneCopy::KeepsEdits
                                                                                                     : PlaySceneCopy::LosesEdits;
        m_unsavedEditsAcrossPlay.Capture(scene == m_sceneOfEdits && m_sceneEditTools.m_hasUnsavedSceneEdits, copy);
        // Material の資産の値も、同じ Scene の更新の前に覚える（写しを作れない Scene でも）
        m_materialPlaySnapshot->Capture(m_playMode.IsStopped());
    }
#endif

    void Application::SetFullscreen(bool isFullscreen) {
        if (m_window == nullptr) {
            ENGINE_LOG_ERROR("failed: Application::SetFullscreen is called before Initialize or after Finalize.");
            return;
        }
        if (isFullscreen == m_window->IsFullscreen()) {
            return;
        }
        m_window->SetFullscreen(isFullscreen);
        // SetWindowPos の WM_SIZE は、その中で届いている（クライアントの大きさは新しい物）
        ENGINE_LOG_INFO(std::format("Fullscreen: {} (client {} x {}).", m_window->IsFullscreen() ? "on" : "off", m_window->GetClientWidth(), m_window->GetClientHeight()));
    }

    bool Application::IsFullscreen() const { return m_window != nullptr && m_window->IsFullscreen(); }

    bool Application::SetWindowClientSize(int width, int height) {
        if (m_window == nullptr) {
            ENGINE_LOG_ERROR("failed: Application::SetWindowClientSize is called before Initialize or after Finalize.");
            return false;
        }
        if (!m_window->SetClientSize(width, height)) {
            return false;
        }
        ENGINE_LOG_INFO(std::format("Window client size: {} x {}.", m_window->GetClientWidth(), m_window->GetClientHeight()));
        return true;
    }

    namespace {
        /// @brief フレーム待機の念のための上限（ms。合図が来なくても固まらない）。
        constexpr double kFrameLatencyWaitLimitMilliseconds = 100.0;

        [[nodiscard]] std::int64_t QueryQpc() {
            LARGE_INTEGER value{};
            (void)::QueryPerformanceCounter(&value);
            return value.QuadPart;
        }

        [[nodiscard]] std::int64_t QueryQpcFrequency() {
            LARGE_INTEGER value{};
            (void)::QueryPerformanceFrequency(&value);
            return value.QuadPart;
        }

        [[nodiscard]] double QpcToMilliseconds(std::int64_t ticks) {
            static const std::int64_t frequency = QueryQpcFrequency();
            return frequency > 0 ? static_cast<double>(ticks) * 1000.0 / static_cast<double>(frequency) : 0.0;
        }
    } // namespace

    bool Application::WaitForFrameLatencyAndProcessMessages() {
        const HANDLE handle = m_graphicsDevice->GetFrameLatencyWaitableObject();
        if (handle != nullptr && !m_graphicsDevice->IsRenderingStopped()) {
            // 合図は Present ごとに 1 つ増えるので、取る数を Present の数にそろえる。前の周から増えた Present の数と、前の周の待ちで取った数の差を貸し借りに入れる
            // （正 = 合図が余っている: 最小化の間や上限で抜けた周。負 = 取りすぎ: 待った後に Present しなかった周（Resize の失敗など））。
            // 余っていれば待たずに取って返し、取りすぎなら、この周は待たない（そろえないと、余れば待ちが効かず先行フレームが増え、取りすぎなら毎周上限まで待つ）
            std::uint32_t lastPresentCount = 0;
            std::uint32_t displayedPresentCount = 0;
            std::int64_t syncQpc = 0;
            if (m_graphicsDevice->TryGetPresentStatistics(lastPresentCount, displayedPresentCount, syncQpc)) {
                const std::int64_t presented = static_cast<std::int64_t>(static_cast<std::uint32_t>(lastPresentCount - m_frameLatencyLastPresentCount));
                m_frameLatencyLastPresentCount = lastPresentCount;
                constexpr std::int64_t kLimit = GraphicsDevice::kFrameCount; // 合図はこれより多くは余らない
                m_frameLatencyWaitBalance = std::clamp(m_frameLatencyWaitBalance + presented - (m_hasTakenFrameLatencySignal ? 1 : 0), -kLimit, kLimit);
            }
            m_hasTakenFrameLatencySignal = false;
            while (m_frameLatencyWaitBalance > 0 && ::WaitForSingleObject(handle, 0) == WAIT_OBJECT_0) {
                --m_frameLatencyWaitBalance;
            }
            // 最小化の間は待たない（Present しても合図が来ないことがある）。取りすぎの周も待たない
            if (!m_window->IsMinimized() && m_frameLatencyWaitBalance >= 0) {
                const std::int64_t start = QueryQpc();
                bool isTimedOut = false;
                for (;;) {
                    const double elapsed = QpcToMilliseconds(QueryQpc() - start);
                    if (elapsed >= kFrameLatencyWaitLimitMilliseconds) {
                        isTimedOut = true;
                        break;
                    }
                    const Window::WaitResult result = m_window->WaitForObjectOrMessages(handle, static_cast<std::uint32_t>(kFrameLatencyWaitLimitMilliseconds - elapsed) + 1u);
                    if (result == Window::WaitResult::Signaled) {
                        m_hasTakenFrameLatencySignal = true;
                        break;
                    }
                    if (result == Window::WaitResult::Failed) {
                        break;
                    }
                    if (result == Window::WaitResult::Timeout) {
                        isTimedOut = true;
                        break;
                    }
                    // メッセージが来た: 処理して待ち続ける（終わる頼みなら抜ける。最小化したら待たない）
                    if (!m_window->ProcessMessages()) {
                        return false;
                    }
                    if (m_window->IsMinimized()) {
                        break;
                    }
                }
                m_frameLatencyMeter.RecordWait(QpcToMilliseconds(QueryQpc() - start), isTimedOut);
            }
        }
        if (!m_window->ProcessMessages()) {
            return false;
        }
        // 入力を読み終えた時刻（ここから画面に出るまでを遅れとして測る）と、フレームの間
        const std::int64_t now = QueryQpc();
        if (m_frameInputQpc != 0) {
            m_frameLatencyMeter.RecordFrameInterval(QpcToMilliseconds(now - m_frameInputQpc));
        }
        m_frameInputQpc = now;
        return true;
    }

    void Application::UpdateFrameLatencyMeasurements() {
        m_frameLatencyMeter.SetQpcFrequency(QueryQpcFrequency());
        m_frameLatencyMeter.RecordFenceWait(m_graphicsDevice->GetLastFenceWaitMilliseconds());
        std::uint32_t lastPresentCount = 0;
        std::uint32_t displayedPresentCount = 0;
        std::int64_t syncQpc = 0;
        if (m_graphicsDevice->TryGetPresentStatistics(lastPresentCount, displayedPresentCount, syncQpc)) {
            m_frameLatencyMeter.RecordPresent(lastPresentCount, m_frameInputQpc, m_graphicsDevice->GetLastFrameFenceValue());
            if (displayedPresentCount != 0) {
                (void)m_frameLatencyMeter.ResolveDisplayed(displayedPresentCount, syncQpc);
            }
        }
        const std::int64_t now = QueryQpc();
        m_frameLatencyMeter.ResolveCompleted(m_graphicsDevice->GetCompletedFenceValue(), now);
        if (m_shouldLogFrameLatency && QpcToMilliseconds(now - m_frameLatencyLogQpc) >= 1000.0) {
            m_frameLatencyLogQpc = now;
            ENGINE_LOG_INFO_TO_FILE(m_frameLatencyMeter.FormatLogLine());
        }
    }

    void Application::SetVSyncEnabled(bool isEnabled) {
        if (m_graphicsDevice == nullptr) {
            ENGINE_LOG_ERROR("failed: Application::SetVSyncEnabled is called before Initialize or after Finalize.");
            return;
        }
        if (isEnabled == m_graphicsDevice->IsVSyncEnabled()) {
            return;
        }
        m_graphicsDevice->SetVSyncEnabled(isEnabled);
        ENGINE_LOG_INFO(std::format("VSync: {}{}.", isEnabled ? "on" : "off", !isEnabled && m_graphicsDevice->IsTearingSupported() ? " (tearing allowed)" : ""));
    }

    bool Application::IsVSyncEnabled() const { return m_graphicsDevice != nullptr ? m_graphicsDevice->IsVSyncEnabled() : m_engineSettings.m_isVSyncEnabled; }

    void Application::SetPresentIntervalMode(int mode) {
        const int before = m_presentIntervalController.GetMode();
        m_presentIntervalController.SetMode(mode);
        if (m_graphicsDevice != nullptr) {
            m_graphicsDevice->SetPresentInterval(m_presentIntervalController.GetInterval());
        }
        if (m_presentIntervalController.GetMode() != before) {
            constexpr std::array<const char*, 3> kNames = { "auto", "every refresh", "every second refresh" };
            ENGINE_LOG_INFO(std::format("Present interval mode: {}.", kNames[static_cast<std::size_t>(m_presentIntervalController.GetMode())]));
        }
    }

    void Application::UpdatePresentInterval() {
        if (m_graphicsDevice == nullptr || m_window == nullptr) {
            return;
        }
        m_displayRefreshRate = m_window->GetRefreshRate();
        if (!m_graphicsDevice->IsVSyncEnabled() || m_graphicsDevice->IsRenderingStopped() || m_window->IsMinimized()) {
            return; // VSync を切っている間と、描いていない間は判断を止める（間隔はそのまま）
        }
        // GPU のフレーム全体の時間（kFrameCount フレーム前の物。取れなければ 0）
        double gpuMilliseconds = 0.0;
        for (const GpuTimingResult& result : m_graphicsDevice->GetCompletedGpuTimings()) {
            if (result.m_name == GraphicsDevice::kFrameTimingName) {
                gpuMilliseconds = result.m_milliseconds;
                break;
            }
        }
        // CPU の仕事の時間: 入力を読み終えてから今までから、フェンスの待ちと Present の呼び出し（列が詰まったときの待ち）を除く
        double cpuMilliseconds = 0.0;
        if (m_frameInputQpc != 0) {
            cpuMilliseconds = QpcToMilliseconds(QueryQpc() - m_frameInputQpc) - m_graphicsDevice->GetLastFenceWaitMilliseconds() -
                              m_graphicsDevice->GetLastPresentCallMilliseconds();
        }
        const double cost = std::max(gpuMilliseconds, cpuMilliseconds);
        const double nowSeconds = QpcToMilliseconds(QueryQpc()) / 1000.0;
        const std::uint32_t interval = m_presentIntervalController.Update(cost, m_displayRefreshRate, nowSeconds);
        m_graphicsDevice->SetPresentInterval(interval);
        if (m_presentIntervalController.HasChangedThisUpdate()) {
            ENGINE_LOG_INFO(std::format("Present interval: {} (auto, frame {:.2f} ms against {:.2f} ms at {} Hz).", interval,
                m_presentIntervalController.GetLastDecisionCostMilliseconds(), m_presentIntervalController.GetRefreshPeriodMilliseconds(),
                m_displayRefreshRate != 0 ? m_displayRefreshRate : PresentIntervalController::kFallbackRefreshRate));
        }
    }

    bool Application::IsTearingSupported() const { return m_graphicsDevice != nullptr && m_graphicsDevice->IsTearingSupported(); }

    void Application::SetLodBias(float bias) {
        if (!m_isInitialized) {
            ENGINE_LOG_ERROR("failed: Application::SetLodBias is called before Initialize or after Finalize.");
            return;
        }
        ENGINE_ASSERT(std::isfinite(bias), "LOD bias must be finite.");
        if (std::isfinite(bias)) {
            m_qualitySettings.m_lodBias = std::clamp(bias, QualitySettings::kMinLodBias, QualitySettings::kMaxLodBias);
        }
    }

    bool Application::SaveSettings() {
        if (!m_isInitialized) {
            ENGINE_LOG_ERROR("failed: Application::SaveSettings is called before Initialize or after Finalize.");
            return false;
        }
        m_engineSettings = CollectEngineSettings();
        return m_saveStore->TrySave(EngineSettings::kName, EngineSettings::kFormat, EngineSettings::kVersion, m_engineSettings.ToJson());
    }

    void Application::LoadEngineSettings(const ApplicationSettings& settings) {
        const EngineSettings defaults = MakeDefaultEngineSettings(settings);
        m_engineSettings = defaults;
        if (!m_saveStore->HasFile(EngineSettings::kName)) {
            // 無ければ既定の値で 1 回書く（起動するとファイルができ、開いて直せる。書けなくても起動は続ける。Error は SaveStore が出す）
            [[maybe_unused]] const bool isSaved = m_saveStore->TrySave(EngineSettings::kName, EngineSettings::kFormat, EngineSettings::kVersion, m_engineSettings.ToJson());
            return;
        }
        const std::optional<SaveDocument> document = m_saveStore->TryLoad(EngineSettings::kName, EngineSettings::kFormat);
        if (!document) {
            // 壊れていて .bak も読めないか、形式が違う（Error は SaveStore が出してある）。既定の値で起動し、上書きしない（読めなかった本体は、次の SaveSettings で settings.json.broken に退く。消さない）
            return;
        }
        if (document->m_version != EngineSettings::kVersion) {
            ENGINE_LOG_WARN(std::format("settings.json has the version {} but {} is expected. The defaults are used.", document->m_version, EngineSettings::kVersion));
            m_saveStore->MarkUnreadable(EngineSettings::kName); // 次の SaveSettings で、この版の本体を settings.json.broken に退かす（消さない）
            return;
        }
        m_engineSettings = EngineSettings::FromJson(document->m_data, defaults);
        ENGINE_LOG_INFO_TO_FILE(std::format("Loaded the engine settings (window {} x {}, maximized {}, fullscreen {}, vsync {}, msaa {}, lod bias {:.2f}, volumes {:.2f} / {:.2f} / {:.2f}, language {}).",
            m_engineSettings.m_windowWidth, m_engineSettings.m_windowHeight, m_engineSettings.m_isMaximized, m_engineSettings.m_isFullscreen, m_engineSettings.m_isVSyncEnabled,
            m_engineSettings.m_msaaSampleCount, m_engineSettings.m_lodBias, m_engineSettings.m_masterVolume, m_engineSettings.m_musicVolume, m_engineSettings.m_effectsVolume, m_engineSettings.m_debugLanguage));
    }

    EngineSettings Application::CollectEngineSettings() const {
        EngineSettings current = m_engineSettings;
        // 窓の大きさは、ふつうの大きさ（最大化・全画面・最小化でないとき）の最後のクライアント領域（Window が覚える。次に 0 × 0 の窓や、画面より大きい窓で
        // 起動しないように。8d）。小さすぎる窓は下限に収める
        current.m_windowWidth = std::clamp(m_window->GetNormalClientWidth(), EngineSettings::kMinWindowSize, EngineSettings::kMaxWindowSize);
        current.m_windowHeight = std::clamp(m_window->GetNormalClientHeight(), EngineSettings::kMinWindowSize, EngineSettings::kMaxWindowSize);
        // 最大化していたか（全画面の間は、入る前の形）と、全画面と VSync は、今の値（8d）。MSAA は、今使っている数（RenderSystem::SetMsaaSampleCount で変えた数か、
        // この GPU が扱えずに下げた数。9aa）
        current.m_isMaximized = m_window->IsMaximizedOutsideFullscreen();
        current.m_isFullscreen = m_window->IsFullscreen();
        current.m_isVSyncEnabled = m_graphicsDevice->IsVSyncEnabled();
        // 最大の先行フレーム数は、待てるときだけ今の値（フレームの流れの窓で変えた値）。待機の有無は settings.json の値のまま（次の起動から効く。Backlog 14）
        if (m_graphicsDevice->IsFrameLatencyWaitable()) {
            current.m_maxFrameLatency = static_cast<int>(m_graphicsDevice->GetMaxFrameLatency());
        }
        current.m_presentInterval = m_presentIntervalController.GetMode(); // 同期の間隔の選び（自動のときの今の間隔でなく、選びを残す）
        current.m_msaaSampleCount = static_cast<int>(m_renderSystem->GetMsaaSampleCount());
        current.m_lodBias = m_qualitySettings.m_lodBias; // LOD の品質の偏り（Debug の窓のつまみで変えた値。DOD-2a の ③）
        current.m_meshShaderPath = m_renderSystem->GetMeshShaderPathMode(); // メッシュシェーダーの道の選び（DOD-2 の ⑩）
        current.m_masterVolume = m_audioSystem->GetMasterVolume();
        current.m_musicVolume = m_audioSystem->GetBusVolume(AudioBus::Music);
        current.m_effectsVolume = m_audioSystem->GetBusVolume(AudioBus::Effects);
#if ENGINE_DEBUG_TOOLS
        current.m_debugLanguage = std::string(ToSettingsLanguage(m_debugImGuiSystem->GetLanguage()));
        // 既定のエディター（プロジェクトの窓の右クリックで替えた物。レーン J）
        if (m_projectPanel != nullptr) {
            current.m_debugCodeEditor = m_projectPanel->GetCodeEditorSetting();
        }
        // 最近の Scene（エンジン化の E2 ⑤）
        if (m_sceneFileCommands != nullptr) {
            current.m_debugRecentScenes = m_sceneFileCommands->GetRecentScenes();
        }
#endif
        return current;
    }

    void Application::UpdateViewport() {
#if ENGINE_DEBUG_TOOLS
        // Debug の画面は出力（Game の窓の的）。マウスの位置は、前のフレームに Game の窓に出した絵の左上から読む（的が無ければ、メインの視点は描かない（撮る頼み（F9）のフレームだけ裏のバッファに描く）ので、下で窓と同じにする。8c-2）
        if (m_renderSystem->FindFinalTarget() != nullptr) {
            m_viewport = ViewportInfo{ m_renderSystem->GetOutputWidth(), m_renderSystem->GetOutputHeight() };
            m_input->SetPointerOffset(m_gameViewPanel != nullptr ? m_gameViewPanel->GetImageOrigin() : Vector2::Zero());
            // 撮る大きさを決めて絵を縮めて見せている間は、マウスの位置を出力の画素に直す倍率を入れる（そうでなければ 1）
            m_input->SetPointerScale(m_gameViewPanel != nullptr ? m_gameViewPanel->GetPointerScale() : Vector2(1.0f, 1.0f));
            return;
        }
        m_input->SetPointerOffset(Vector2::Zero());
        m_input->SetPointerScale(Vector2(1.0f, 1.0f));
#endif
        m_viewport = ViewportInfo{ m_window->GetClientWidth(), m_window->GetClientHeight() };
    }

    void Application::RequestScreenshot() {
        if (m_settings.m_screenshotDirectory.empty()) {
            ENGINE_LOG_WARN("The screenshot is not taken because ApplicationSettings::m_screenshotDirectory is empty.");
            return;
        }
        QueueScreenshot(m_settings.m_screenshotDirectory, true);
    }

    void Application::RequestScreenshot(const std::filesystem::path& path) { QueueScreenshot(path, false); }

    void Application::QueueScreenshot(const std::filesystem::path& path, bool isAutoNamed) {
        if (!m_isInitialized) {
            ENGINE_LOG_ERROR("failed: Application::RequestScreenshot is called before Initialize.");
            return;
        }
        if (m_pendingScreenshot) {
            ENGINE_LOG_WARN("The screenshot is not taken because another screenshot is already requested in this frame.");
            return;
        }
        m_pendingScreenshot = PendingScreenshot{ path, isAutoNamed };
        m_renderSystem->RequestCapture();
    }

    const std::string* Application::FindRegressionSceneName() const { return m_regression ? &m_regression->GetCase().m_scene : nullptr; }

    bool Application::LoadRegressionCase() {
        if (m_settings.m_regressionCasePath.empty() && m_settings.m_regressionOutputDirectory.empty()) {
            return true;
        }
        if (m_settings.m_regressionCasePath.empty() || m_settings.m_regressionOutputDirectory.empty()) {
            ENGINE_LOG_ERROR("failed: the regression test needs both FW12_REGRESSION_CASE and FW12_REGRESSION_OUT.");
            return false;
        }
        const std::optional<std::string> text = TryReadFile(m_settings.m_regressionCasePath);
        if (!text.has_value()) {
            ENGINE_LOG_ERROR(std::format("failed: the regression case file {} could not be read.", WideToUtf8(m_settings.m_regressionCasePath.native())));
            return false;
        }
        std::string error;
        std::optional<RegressionCase> regressionCase = TryParseRegressionCase(*text, &error);
        if (!regressionCase.has_value()) {
            ENGINE_LOG_ERROR(std::format("failed: the regression case file {}: {}", WideToUtf8(m_settings.m_regressionCasePath.native()), error));
            return false;
        }
        // 前の回の出力を残さない（frames.csv と run.json と shots/ の中の PNG。ほかのファイルとフォルダには触らない）
        std::error_code removeError;
        std::filesystem::remove(m_settings.m_regressionOutputDirectory / "frames.csv", removeError);
        std::filesystem::remove(m_settings.m_regressionOutputDirectory / "run.json", removeError);
        removeError.clear();
        for (std::filesystem::directory_iterator it(m_settings.m_regressionOutputDirectory / "shots", removeError), end; !removeError && it != end; it.increment(removeError)) {
            if (it->path().extension() == L".png") {
                std::error_code fileError;
                std::filesystem::remove(it->path(), fileError);
            }
        }
        m_regression = std::make_unique<RegressionRun>(std::move(*regressionCase));
        const RegressionCase& loaded = m_regression->GetCase();
        ENGINE_LOG_INFO(std::format("Regression test: scene {}, {} x {}, MSAA {}, VSync {}, fixed step {:.4f} s, warm-up {} frames, measure {} frames, {} shots.", loaded.m_scene,
            loaded.m_width, loaded.m_height, loaded.m_msaaSampleCount, loaded.m_isVSyncEnabled ? "on" : "off", loaded.m_fixedStepSeconds, loaded.m_warmUpFrames,
            loaded.m_measureFrames, loaded.m_shots.size()));
        return true;
    }

    void Application::ApplyRegressionCase() {
        if (!m_regression) {
            return;
        }
        const RegressionCase& regressionCase = m_regression->GetCase();
        static_cast<void>(SetWindowClientSize(regressionCase.m_width, regressionCase.m_height));
        SetVSyncEnabled(regressionCase.m_isVSyncEnabled);
        // 回帰テストの測りを、画面の Hz と自動の判断で変えないように、毎回の書き換えに固定する
        SetPresentIntervalMode(PresentIntervalController::kModeEvery);
        m_renderSystem->SetMsaaSampleCount(regressionCase.m_msaaSampleCount);
    }

    void Application::EndRegressionFrame(std::chrono::steady_clock::time_point& inOutLastFrameEnd, bool isFirstFrame, bool shouldQuit) {
        const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
        const double frameMilliseconds = std::chrono::duration<double, std::milli>(now - inOutLastFrameEnd).count();
        inOutLastFrameEnd = now;
        if (isFirstFrame) {
            // プロセスが始まってから、最初のフレームを描き終えるまで（12 の PSO の事前生成とキャッシュの比べに使う）
            if (const std::optional<double> milliseconds = TryGetMillisecondsSinceProcessStart()) {
                m_regressionProcessToFirstFrameMilliseconds = *milliseconds;
            }
        }
        m_regression->RecordStartupFrame(frameMilliseconds);
        if (m_regression->GetPhase() == RegressionPhase::Measure) {
            std::vector<RegressionSectionSample> samples;
            const std::span<const FrameTimingSection> sections = m_renderSystem->GetFrameTimings().GetSections();
            samples.reserve(sections.size());
            for (const FrameTimingSection& section : sections) {
                samples.push_back(RegressionSectionSample{ section.m_name, section.m_cpu.HasValue() ? section.m_cpu.GetLast() : -1.0,
                    section.m_gpu.HasValue() ? section.m_gpu.GetLast() : -1.0 });
            }
            m_regression->RecordFrame(frameMilliseconds, samples);
        }
        if (shouldQuit) {
            QuitMainLoop();
        }
    }

    int Application::FinishRegressionRun(int exitCode) {
        // 終わりの印が無いまま周回を抜けた（窓を閉じたなど）のは失敗
        if (!m_regression->IsCompleted() && !m_regression->IsFailed()) {
            m_regression->Fail(std::format("the run ended in the {} phase before it completed.", GetRegressionPhaseName(m_regression->GetPhase())));
        }
        RegressionEnvironment environment;
        environment.m_adapterName = m_graphicsDevice->GetAdapterName();
        environment.m_vendorId = m_graphicsDevice->GetAdapterVendorId();
        environment.m_deviceId = m_graphicsDevice->GetAdapterDeviceId();
        environment.m_driverVersion = m_graphicsDevice->GetAdapterDriverVersion();
#if defined(_DEBUG)
        environment.m_buildConfiguration = "Debug";
#elif ENGINE_DEBUG_TOOLS
        environment.m_buildConfiguration = "Development";
#else
        environment.m_buildConfiguration = "Release";
#endif
#if ENGINE_DEBUG_TOOLS
        environment.m_buildCommit = std::string(GetBuildCommit());
#endif
        environment.m_outputWidth = m_renderSystem->GetOutputWidth();
        environment.m_outputHeight = m_renderSystem->GetOutputHeight();
        environment.m_msaaSampleCount = m_renderSystem->GetMsaaSampleCount();
        environment.m_isVSyncEnabled = IsVSyncEnabled();
        environment.m_initializeMilliseconds = m_initializeMilliseconds;
        environment.m_processToFirstFrameMilliseconds = m_regressionProcessToFirstFrameMilliseconds;
        const PipelineDiskCacheStats pipelineStats = m_renderSystem->GetPipelineDiskCacheStats();
        environment.m_isPipelineCacheEnabled = pipelineStats.m_isEnabled;
        environment.m_pipelinesLoaded = pipelineStats.m_loadedCount;
        environment.m_pipelinesCompiled = pipelineStats.m_compiledCount;
        environment.m_pipelineCreateMilliseconds = pipelineStats.m_createMilliseconds;
        const TextureCacheStats textureStats = m_assetManager->GetTextureCacheStats();
        environment.m_isTextureCacheEnabled = textureStats.m_isEnabled;
        environment.m_texturesLoaded = textureStats.m_loadedCount;
        environment.m_texturesConverted = textureStats.m_convertedCount;
        environment.m_textureLoadMilliseconds = textureStats.m_loadMilliseconds;
        environment.m_textureConvertMilliseconds = textureStats.m_convertMilliseconds;
        const std::filesystem::path& directory = m_settings.m_regressionOutputDirectory;
        std::error_code directoryError;
        std::filesystem::create_directories(directory, directoryError);
        FileWriteError writeError;
        bool isWritten = TryWriteFileAtomically(directory / "frames.csv", m_regression->BuildFramesCsv(WideToUtf8(GraphicsDevice::kFrameTimingName)), {}, &writeError);
        if (isWritten) {
            isWritten = TryWriteFileAtomically(directory / "run.json", m_regression->BuildRunJson(environment), {}, &writeError);
        }
        if (!isWritten) {
            ENGINE_LOG_ERROR(std::format("failed: the regression test output could not be written to {} ({}).", WideToUtf8(directory.native()), DescribeFileWriteError(writeError)));
            return exitCode != 0 ? exitCode : 3;
        }
        if (m_regression->IsFailed()) {
            ENGINE_LOG_ERROR(std::format("failed: regression test: {}", m_regression->GetFailureReason()));
            return exitCode != 0 ? exitCode : 3;
        }
        ENGINE_LOG_INFO(std::format("Regression test completed: {} measured frames written to {}.", m_regression->GetRecordedFrameCount(), WideToUtf8(directory.native())));
        return exitCode;
    }

    void Application::WritePendingScreenshot() {
        if (!m_pendingScreenshot) {
            return;
        }
        const PendingScreenshot pending = std::move(*m_pendingScreenshot);
        m_pendingScreenshot.reset();
        const std::optional<ImageData> image = m_renderSystem->TryTakeCapturedImage();
        if (!image) {
            return; // 描けなかったか、読めなかった（RenderSystem か GraphicsDevice が Warn か Error を出してある）
        }
        std::filesystem::path path = pending.m_isAutoNamed ? pending.m_path / MakeScreenshotFileNameNow() : pending.m_path;
        const std::filesystem::path directory = path.parent_path();
        if (!directory.empty()) {
            std::error_code error;
            std::filesystem::create_directories(directory, error);
            if (error) {
                // error_code の message は、MSVC ではシステムのコードページ（cp932）の文で返るので、値だけを出す
                ENGINE_LOG_ERROR(std::format("failed: std::filesystem::create_directories for the screenshot (error={}, {}).", error.value(), PathToUtf8(directory)));
                return;
            }
        }
        if (pending.m_isAutoNamed) {
            const std::optional<std::filesystem::path> unused = TryMakeUnusedPath(path);
            if (!unused) {
                ENGINE_LOG_ERROR(std::format("The screenshot is not written because the file and the names with _2 to _99 already exist ({}).", PathToUtf8(path)));
                return;
            }
            path = *unused;
        }
        if (!m_imageWriter->WritePng(path, *image)) {
            return; // WritePng が Error を出してある
        }
        ENGINE_LOG_INFO(std::format("Saved a screenshot: {}", PathToUtf8(path)));
#if ENGINE_DEBUG_TOOLS
        // Game の窓がパストレースのときは、蓄積の平均（線形の float）も、同じ名前の .pfm に書く（確かめの口。計画の問 T6。PT0）
        if (const std::optional<HdrImageData> hdr = m_renderSystem->TryTakeCapturedPathTraceImage()) {
            std::filesystem::path pfmPath = path;
            pfmPath.replace_extension(".pfm");
            if (WritePfm(pfmPath, *hdr)) {
                ENGINE_LOG_INFO(std::format("Saved the path tracing average ({} samples): {}",
                    m_renderSystem->GetPathTracePass() != nullptr ? m_renderSystem->GetPathTracePass()->GetSampleCount() : 0u, PathToUtf8(pfmPath)));
            }
        }
#endif
    }
} // namespace Engine
