#include "Engine/DebugTools/DebugImGuiSystem.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string_view>
#include <system_error>

#include <Windows.h>
#include <ShlObj.h>
#include <d3d12.h>

#include "Engine/Graphics/GpuDescriptorHeap.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Platform/Window.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"
#include "ThirdParty/imgui/imgui.h"
#include "ThirdParty/imgui/imgui_impl_dx12.h"
#include "ThirdParty/imgui/imgui_impl_win32.h"
#include "ThirdParty/imgui/imgui_internal.h" // ImGuiContext::WithinFrameScope（前のフレームが閉じているかの確かめ）と BeginViewportSideBar（一番上の帯。8c-2b）

static_assert(sizeof(ImGuiID) == sizeof(std::uint32_t), "GetDockSpaceId returns ImGuiID as std::uint32_t.");

// imgui_impl_win32.h では、<Windows.h> に頼らないように #if 0 の中にある宣言（配布元の案内どおり、使う側で宣言する）
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace Engine {
    namespace {
        constexpr const char* kJapaneseFontFileName = "meiryo.ttc";     ///< Windows のフォントのフォルダにあるメイリオ（リポジトリには入れない）
        constexpr ImU32 kJapaneseFontIndex = 0;                         ///< meiryo.ttc の中の書体の番号（0 がメイリオ、2 が Meiryo UI）
        constexpr float kFontSizePixels = 18.0f;                        ///< 行の高さ（メイリオは文字の 1.5 倍なので、文字は 12px（9pt）になる）
        constexpr const char* kMainToolbarWindowName = "##MainToolbar"; ///< 画面の一番上の帯の窓の名前（見える題は無い。imgui.ini に残さない。8c-2b）
        constexpr float kMainToolbarPaddingY = 4.0f;                    ///< 帯の上下の余白（画素）
        constexpr std::uintmax_t kMinFontFileSize = 100;                ///< これ以下の大きさのファイルは、ImGui が assert で止まるので読まない
        constexpr float kLeftWidthRatio = 0.2f;                         ///< 既定の配置の左（階層）の幅（dockspace の幅に対する割合。8c-1）
        constexpr float kRightWidthRatio = 0.25f;                       ///< 既定の配置の右（インスペクターと「デバッグ」）の幅（dockspace の幅に対する割合）
        constexpr float kBottomHeightRatio = 0.25f;                     ///< 既定の配置の真ん中の下（資産とログ）の高さ（dockspace の高さに対する割合）
        constexpr float kRightBottomHeightRatio = 0.5f;                 ///< 既定の配置の右の下（「デバッグ」）の高さ（右の高さに対する割合）
        constexpr float kFourColumnsMaxViewWidthRatio = 0.6f;           ///< 4 列の配置の左の列（Game と Scene）の幅の上限（dockspace の幅に対する割合。9l）
        constexpr float kViewAspect = 16.0f / 9.0f;                     ///< 4 列の配置で、Game と Scene の絵の場所を合わせる縦横比（9l）
        constexpr int kViewChromeWaitFrames = 30;                       ///< 4 列を見積もった飾りの大きさで作った後、両方の窓の飾りの知らせを待つフレームの数（9l）
        constexpr float kFourColumnsHierarchyWeight = 12.0f;            ///< 4 列の配置の、左の列の残りを分ける重み: 階層（ユーザーの手で並べた配置の比。9l）
        constexpr float kFourColumnsToolWeight = 28.0f;                 ///< 同じ重み: プロジェクト
        constexpr float kFourColumnsInspectorWeight = 16.0f;            ///< 同じ重み: インスペクター
        constexpr float kTallViewWidthRatio = 0.55f;                    ///< 縦長の配置の、左の絵の場所の幅（dockspace の幅に対する割合）
        constexpr float kTallInspectorWidthRatio = 0.22f;               ///< 縦長の配置の、右のインスペクターの幅
        constexpr float kTallHierarchyHeightRatio = 0.45f;              ///< 縦長の配置の、真ん中の上（階層）の高さ（列の高さに対する割合）
        constexpr float kWideHierarchyWidthRatio = 0.18f;               ///< 横長の配置の、左の階層の幅
        constexpr float kWideInspectorWidthRatio = 0.22f;               ///< 横長の配置の、右のインスペクターの幅
        constexpr float kWideBottomHeightRatio = 0.3f;                  ///< 横長の配置の、下の端から端までの段の高さ

        /// @brief 同じ節の中のタブの並び（小さい順。窓の ID で決める。Frame latency と VRAM と Render graph はレーン V の窓。知らない窓は真ん中、ログは最後）。
        [[nodiscard]] int GetDockRank(std::string_view windowId) {
            constexpr std::array<std::pair<std::string_view, int>, 13> kRanks{ {
                { "Scene", 0 }, { "Game", 1 }, { "Render targets", 2 }, { "Project", 0 }, { "Assets", 1 }, { "Debug", 2 }, { "Frame latency", 3 }, { "VRAM", 4 },
                { "Render graph", 5 }, { "Profiler", 5 }, { "Input Debugger", 6 }, { "Log", 99 }, { "Hierarchy", 0 },
            } };
            for (const auto& [id, rank] : kRanks) {
                if (id == windowId) {
                    return rank;
                }
            }
            return 50;
        }
        constexpr const char* kLayoutEditorEntry = "Layout";            ///< 選んだ配置を残す、Debug の道具の値の組（[FW12Editor][Layout]。9l）
        constexpr const char* kLayoutEditorKey = "Name";                ///< 同じ組の、配置の名前の値（GetDebugLayoutKey）
        constexpr const char* kDisplaySettingsTypeName = "FW12Display"; ///< imgui.ini の自前の節の種類（[FW12Display][Main]。Debug の画面の倍率を残す。8d）
        constexpr std::string_view kDpiScaleKey = "DpiScale=";          ///< 自前の節の、倍率の行の頭
        constexpr const char* kEditorSettingsTypeName = "FW12Editor";   ///< imgui.ini の自前の節の種類（[FW12Editor][<組>]。Debug の道具の値を残す）
        constexpr float kMinDpiScale = 0.5f;                            ///< Debug の画面の倍率の下限（8d）
        constexpr float kMaxDpiScale = 4.0f;                            ///< Debug の画面の倍率の上限（8d）
        constexpr float kDpiScaleTolerance = 0.01f;                     ///< imgui.ini に残した倍率と今の倍率を、同じとみなす差（8d）

        /// @brief マウスのボタンをどれか押しているか（ImGui の io の 5 つ。8c-1）。
        [[nodiscard]] bool IsAnyMouseDown(const ImGuiIO& io) {
            for (int button = 0; button < ImGuiMouseButton_COUNT; ++button) {
                if (io.MouseDown[button]) {
                    return true;
                }
            }
            return false;
        }

        /// @brief マウスのボタンをどれか、このフレームに離したか（ImGui の io の 5 つ。8c-1）。
        [[nodiscard]] bool IsAnyMouseReleased(const ImGuiIO& io) {
            for (int button = 0; button < ImGuiMouseButton_COUNT; ++button) {
                if (io.MouseReleased[button]) {
                    return true;
                }
            }
            return false;
        }

        /// @brief Windows のフォントのフォルダから、日本語のフォント（メイリオ）を読んで ImGui の既定のフォントにする（英字もこのフォントで出す）。
        /// @return 読めたら true。フォルダやファイルが無いとき、ファイルが 100 バイト以下のとき、書体の番号が無いときやヘッダが不正なとき
        ///         （ImGui が IM_ASSERT_USER_ERROR で知らせる誤り）は、Warn のログを出して false（ImGui は既定のフォントを使う。assert で止めない）
        /// @note  100 バイトを超えて途中で切れたファイルは除けない（stb_truetype は範囲を確かめずに読むので、止まることがある）。
        ///        Windows が守るシステムのフォントなので、そこまでは確かめない。
        ///        最初の NewFrame より前に呼ぶ（最初に足したフォントが既定のフォントになる）。字形は使ったときに作られるので、字の範囲は指定しない。
        bool TryLoadJapaneseFont(ImGuiIO& io) {
            PWSTR fontsFolder = nullptr;
            const HRESULT result = ::SHGetKnownFolderPath(FOLDERID_Fonts, 0, nullptr, &fontsFolder);
            std::filesystem::path fontPath;
            if (SUCCEEDED(result)) {
                fontPath = std::filesystem::path(fontsFolder) / kJapaneseFontFileName;
            }
            // 失敗したときも解放する（SHGetKnownFolderPath の決まり）
            ::CoTaskMemFree(fontsFolder);
            if (FAILED(result)) {
                ENGINE_LOG_WARN(std::format("Fonts folder could not be found (SHGetKnownFolderPath, hr=0x{:08X}). Using the ImGui default font and English.", static_cast<unsigned int>(result)));
                return false;
            }

            // 100 バイト以下のファイルは、ImGui の assert（font_data_size > 100。フラグで止められない）に当たるので、読む前に除く
            std::error_code error;
            const bool isRegularFile = std::filesystem::is_regular_file(fontPath, error) && !error;
            const std::uintmax_t fileSize = isRegularFile ? std::filesystem::file_size(fontPath, error) : 0;
            const ImFont* font = nullptr;
            if (isRegularFile && !error && fileSize > kMinFontFileSize) {
                ImFontConfig config;
                config.FontNo = kJapaneseFontIndex;
                config.Flags |= ImFontFlags_NoLoadError; // 開けないときに assert で止めない
                // ヘッダが不正なときや書体の番号が無いときの ImGui のエラー（IM_ASSERT_USER_ERROR）でも止めない
                // （ImGui は作りかけのフォントを片付けて nullptr を返す）。読む前の設定を保存しておき、読んだ後に戻す
                const bool isErrorAssertEnabled = io.ConfigErrorRecoveryEnableAssert;
                io.ConfigErrorRecoveryEnableAssert = false;
                font = io.Fonts->AddFontFromFileTTF(PathToUtf8(fontPath).c_str(), kFontSizePixels, &config);
                io.ConfigErrorRecoveryEnableAssert = isErrorAssertEnabled;
            }
            if (font == nullptr) {
                ENGINE_LOG_WARN(std::format("Debug UI font could not be loaded ({}). Using the ImGui default font and English.", PathToUtf8(fontPath)));
                return false;
            }
            return true;
        }
    } // namespace

    DebugImGuiSystem::DebugImGuiSystem() = default;

    DebugImGuiSystem::~DebugImGuiSystem() { Finalize(); }

    bool DebugImGuiSystem::Initialize(Window& window, GraphicsDevice& device, const std::filesystem::path& iniFilePath, DebugLanguage language) {
        if (m_isContextCreated) {
            return true;
        }

        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        m_isContextCreated = true;
        m_device = &device;

        ImGuiIO& io = ImGui::GetIO();
        m_iniFilePath = PathToUtf8(iniFilePath);
        io.IniFilename = m_iniFilePath.empty() ? nullptr : m_iniFilePath.c_str();
        io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        // 窓は題名の帯でだけ動かす（Game の窓の絵の上の左ドラッグを、窓の移動にしない。8c-1）
        io.ConfigWindowsMoveFromTitleBarOnly = true;
        ImGui::StyleColorsDark();

        // Debug の画面の倍率（8d）は、この style から掛け直す（SetDpiScale）。倍率を imgui.ini に残す自前の節を、最初の NewFrame（imgui.ini を読む）の前に
        // 登録する（読むときは ReadLineFn、保存のときは WriteAllFn。どちらも、このオブジェクトが生きている間だけ呼ばれる）
        m_baseStyle = std::make_unique<ImGuiStyle>(ImGui::GetStyle());
        m_dpiScale = 1.0f;
        m_layoutDpiScale = 1.0f;
        ImGuiSettingsHandler displayHandler;
        displayHandler.TypeName = kDisplaySettingsTypeName;
        displayHandler.TypeHash = ImHashStr(kDisplaySettingsTypeName);
        displayHandler.ReadOpenFn = []([[maybe_unused]] ImGuiContext* context, ImGuiSettingsHandler* handler, const char* name) -> void* {
            return std::string_view(name) == "Main" ? static_cast<void*>(handler) : nullptr;
        };
        displayHandler.ReadLineFn = []([[maybe_unused]] ImGuiContext* context, ImGuiSettingsHandler* handler, [[maybe_unused]] void* entry, const char* line) {
            const std::string_view text(line);
            if (!text.starts_with(kDpiScaleKey)) {
                return;
            }
            const std::string_view number = text.substr(kDpiScaleKey.size());
            float value = 0.0f;
            const std::from_chars_result result = std::from_chars(number.data(), number.data() + number.size(), value);
            if (result.ec == std::errc() && std::isfinite(value) && value > 0.0f) {
                static_cast<DebugImGuiSystem*>(handler->UserData)->m_layoutDpiScale = value;
            }
        };
        displayHandler.WriteAllFn = []([[maybe_unused]] ImGuiContext* context, ImGuiSettingsHandler* handler, ImGuiTextBuffer* buffer) {
            buffer->appendf("[%s][Main]\n%.*s%.2f\n\n", handler->TypeName, static_cast<int>(kDpiScaleKey.size()), kDpiScaleKey.data(),
                static_cast<double>(static_cast<const DebugImGuiSystem*>(handler->UserData)->m_layoutDpiScale));
        };
        displayHandler.UserData = this;
        ImGui::AddSettingsHandler(&displayHandler);

        // Debug の道具の値（[FW12Editor][<組>] の <名前>=<値>）を imgui.ini に残す自前の節（Game の窓の「再生のとき」の選びなど）。読むのは最初の NewFrame
        m_editorValues.clear();
        m_readingEditorEntry.clear();
        ImGuiSettingsHandler editorHandler;
        editorHandler.TypeName = kEditorSettingsTypeName;
        editorHandler.TypeHash = ImHashStr(kEditorSettingsTypeName);
        editorHandler.ReadOpenFn = []([[maybe_unused]] ImGuiContext* context, ImGuiSettingsHandler* handler, const char* name) -> void* {
            // 節の頭（[FW12Editor][<組>]）: 組の名前を覚える（この後の行が、この組の値）
            DebugImGuiSystem* const self = static_cast<DebugImGuiSystem*>(handler->UserData);
            self->m_readingEditorEntry = name;
            return self;
        };
        editorHandler.ReadLineFn = []([[maybe_unused]] ImGuiContext* context, ImGuiSettingsHandler* handler, [[maybe_unused]] void* entry, const char* line) {
            // <名前>=<値> の行（= の無い行と、名前の無い行は飛ばす）
            const std::string_view text(line);
            const std::size_t separator = text.find('=');
            if (separator == std::string_view::npos || separator == 0) {
                return;
            }
            DebugImGuiSystem* const self = static_cast<DebugImGuiSystem*>(handler->UserData);
            const std::string entryName = self->m_readingEditorEntry; // StoreEditorValue に渡す間、同じ文字列を指さないように写す
            static_cast<void>(self->StoreEditorValue(entryName, text.substr(0, separator), text.substr(separator + 1)));
        };
        editorHandler.WriteAllFn = []([[maybe_unused]] ImGuiContext* context, ImGuiSettingsHandler* handler, ImGuiTextBuffer* buffer) {
            // 組ごとにまとめて書く（組は、最初に出た順。値は置いた順）
            const DebugImGuiSystem* const self = static_cast<const DebugImGuiSystem*>(handler->UserData);
            const std::vector<EditorValue>& values = self->m_editorValues;
            for (std::size_t first = 0; first < values.size(); ++first) {
                const auto isSameEntry = [&values, first](const EditorValue& value) { return value.m_entry == values[first].m_entry; };
                if (std::any_of(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(first), isSameEntry)) {
                    continue; // この組は、もう書いた
                }
                buffer->appendf("[%s][%s]\n", handler->TypeName, values[first].m_entry.c_str());
                for (std::size_t index = first; index < values.size(); ++index) {
                    if (isSameEntry(values[index])) {
                        buffer->appendf("%s=%s\n", values[index].m_key.c_str(), values[index].m_value.c_str());
                    }
                }
                buffer->append("\n");
            }
        };
        editorHandler.UserData = this;
        ImGui::AddSettingsHandler(&editorHandler);

        if (!ImGui_ImplWin32_Init(window.GetNativeHandle())) {
            ENGINE_LOG_ERROR("failed: ImGui_ImplWin32_Init.");
            Finalize();
            return false;
        }
        m_isPlatformInitialized = true;

        // DX12 のバックエンドの初期化。裏のバッファと深度バッファの形式はバックエンドの PSO に焼かれる。DSVFormat は、ImGuiPass が置いたままに
        // する深度バッファの DSV と同じ kDepthFormat を渡す（FW12 の PSO の鍵と同じく、置いた的と形式をそろえる。バックエンドの PSO は DepthEnable = false で深度を
        // 読まないので、UNKNOWN にしてもデバッグレイヤーと GPU ベースの検証は何も言わない。T-1 の壊して確かめる 6）。テクスチャを写すキューは直接のキュー
        // （バックエンドは、字のアトラスを作るときと、新しい字形をアトラスに足したフレームの描画の中で、自分のコマンドリストで写してフェンスで待つ）。
        // 枡はシェーダーから見えるヒープから借りる（捕まえない lambda。UserData からこのオブジェクトを取る）
        ImGui_ImplDX12_InitInfo info;
        info.Device = device.GetDevice();
        info.CommandQueue = device.GetCommandQueue();
        info.NumFramesInFlight = static_cast<int>(GraphicsDevice::kFrameCount);
        info.RTVFormat = GraphicsDevice::kBackBufferFormat;
        info.DSVFormat = GraphicsDevice::kDepthFormat;
        info.UserData = this;
        info.SrvDescriptorHeap = device.GetGpuDescriptorHeap().GetHeap();
        info.SrvDescriptorAllocFn = [](ImGui_ImplDX12_InitInfo* initInfo, D3D12_CPU_DESCRIPTOR_HANDLE* outCpuHandle, D3D12_GPU_DESCRIPTOR_HANDLE* outGpuHandle) {
            std::uint64_t cpuPointer = 0;
            std::uint64_t gpuPointer = 0;
            // 貸せなければ Error を出してある。AllocFn は失敗を返せないので、バックエンドは確かめずに 0 の CPU ハンドルへ SRV を作ろうとして、そのフレームで止まる
            // （デバッグレイヤーがあれば ERROR #646 の後に止まる。無ければドライバーにより落ちるか、ImGui の assert で止まる）。続けられないので、使い切らないように
            // GraphicsDevice.cpp の kGpuDescriptorHeapCapacity を増やす（GpuDescriptorHeap の、空きが 2 割を切ったときの Warn で先に分かる）
            (void)static_cast<DebugImGuiSystem*>(initInfo->UserData)->TryLendDescriptor(cpuPointer, gpuPointer);
            outCpuHandle->ptr = static_cast<SIZE_T>(cpuPointer);
            outGpuHandle->ptr = gpuPointer;
        };
        info.SrvDescriptorFreeFn = [](ImGui_ImplDX12_InitInfo* initInfo, D3D12_CPU_DESCRIPTOR_HANDLE cpuHandle, [[maybe_unused]] D3D12_GPU_DESCRIPTOR_HANDLE gpuHandle) {
            static_cast<DebugImGuiSystem*>(initInfo->UserData)->ReturnDescriptorLater(cpuHandle.ptr);
        };
        if (!ImGui_ImplDX12_Init(&info)) {
            ENGINE_LOG_ERROR("failed: ImGui_ImplDX12_Init.");
            Finalize();
            return false;
        }
        m_isRendererInitialized = true;

        // ゲームのウィンドウの外に窓を出す機能（multi-viewport）は使わない。バックエンドが対応を示すフラグを外すと、
        // ImGui が毎フレーム ImGuiConfigFlags_ViewportsEnable を外す（デモの窓のチェックボックスで入れても、assert で止まらない）
        io.BackendFlags &= ~(ImGuiBackendFlags_PlatformHasViewports | ImGuiBackendFlags_RendererHasViewports);

        // DX12 のバックエンドは、ルートシグネチャと PSO（自分のシェーダーを D3DCompile で作る）を最初の NewFrame の中で作り、失敗すると assert で止まる。
        // 起動のときに作って、失敗を返す
        if (!ImGui_ImplDX12_CreateDeviceObjects()) {
            ENGINE_LOG_ERROR("failed: ImGui_ImplDX12_CreateDeviceObjects.");
            Finalize();
            return false;
        }

        // 日本語のフォントを読めなくても、起動は失敗にしない（ImGui の既定のフォントは英字だけなので、英語で出す）
        m_hasJapaneseFont = TryLoadJapaneseFont(io);
        m_language = m_hasJapaneseFont ? language : DebugLanguage::English;

        m_window = &window;
        window.SetOnMessage([this](unsigned int message, std::uintptr_t wParam, std::intptr_t lParam) { return HandleMessage(message, wParam, lParam); });
        // 日本語入力（9e4b）: ゲームの窓は IME を外してある（Window::Initialize）。ImGui が字の入力を欲しがる間だけ結び付ける（関数は字の入力の状態が変わった
        // フレームだけ呼ばれる）。変換の窓の位置は、覚えておいた ImGui の既定の関数が置く。関数は捕まえない lambda で、このオブジェクトは Platform_ImeUserData から取る
        ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
        m_defaultSetImeDataFn = platformIo.Platform_SetImeDataFn;
        platformIo.Platform_ImeUserData = this;
        platformIo.Platform_SetImeDataFn = [](ImGuiContext* context, ImGuiViewport* viewport, ImGuiPlatformImeData* data) {
            static_cast<DebugImGuiSystem*>(ImGui::GetPlatformIO().Platform_ImeUserData)->SetImeData(context, viewport, data);
        };
        return true;
    }

    void DebugImGuiSystem::SetImeData(ImGuiContext* context, ImGuiViewport* viewport, ImGuiPlatformImeData* data) {
        // 字の入力の欄を使っている間（WantTextInput）と、変換の窓を出したい間（WantVisible）だけ結び付ける。欄から離れると外す（変換の途中の字は消える）
        if (m_window != nullptr && data != nullptr) {
            m_window->SetImeEnabled(data->WantTextInput || data->WantVisible);
        }
        if (m_defaultSetImeDataFn != nullptr) {
            m_defaultSetImeDataFn(context, viewport, data);
        }
    }

    void DebugImGuiSystem::SetDpiScale(float scale) {
        if (!m_isContextCreated || m_baseStyle == nullptr) {
            return;
        }
        m_dpiScale = std::isfinite(scale) ? std::clamp(scale, kMinDpiScale, kMaxDpiScale) : 1.0f;
        // 元の形から掛け直す（ScaleAllSizes は今の値に掛けるので、重ねると広がり続ける）。字は FontScaleDpi（ImGui 1.92 は、字形を使う大きさで作り直す）
        ImGuiStyle& style = ImGui::GetStyle();
        style = *m_baseStyle;
        style.ScaleAllSizes(m_dpiScale);
        style.FontScaleDpi = m_dpiScale;
    }

    void DebugImGuiSystem::Finalize() {
        // Window より先に終わるので、ウィンドウを壊すときのメッセージが、壊した後のこのオブジェクトに来ないように外す。IME も外した状態に戻す（9e4b）
        if (m_window != nullptr) {
            m_window->SetOnMessage(nullptr);
            m_window->SetImeEnabled(false);
            m_window = nullptr;
        }
        if (m_isContextCreated) {
            ImGuiPlatformIO& platformIo = ImGui::GetPlatformIO();
            platformIo.Platform_SetImeDataFn = m_defaultSetImeDataFn;
            platformIo.Platform_ImeUserData = nullptr;
        }
        m_defaultSetImeDataFn = nullptr;
        if (m_isRendererInitialized) {
            // バックエンドの Shutdown は、字のテクスチャとフレームごとの頂点のバッファを即座に手放す。最後のフレームの命令がまだ使っているかもしれないので、
            // 先に GPU を全部待つ（枡は FreeFn → FreeDescriptorLater で預かり、GraphicsDevice::Finalize が戻す）
            m_device->WaitForGpu();
            if (m_device->IsDeviceLost()) {
                // 落ちたデバイスの物は Release しない（実行されない命令が参照する物を Release すると、ランタイムの中で落ちることがある。GraphicsDevice::AbandonResources と
                // RenderSystem::Finalize と同じ方針）。バックエンドの Shutdown は D3D12 の物を Release するので呼ばずに、コンテキストごと捨てる
                AbandonContext();
            }
            else {
                ImGui_ImplDX12_Shutdown();
                m_isRendererInitialized = false;
            }
        }
        if (!m_lentDescriptors.empty()) {
            // バックエンドが返さなかった枡（無い見込み）は、ここで返す
            ENGINE_LOG_WARN(std::format("{} descriptors lent to the ImGui backend were not returned by it. They are freed here.", m_lentDescriptors.size()));
            if (m_device != nullptr) {
                for (const LentDescriptor& lent : m_lentDescriptors) {
                    GpuDescriptor descriptor;
                    descriptor.m_cpu.ptr = static_cast<SIZE_T>(lent.m_cpuPointer);
                    descriptor.m_gpu.ptr = lent.m_gpuPointer;
                    descriptor.m_index = lent.m_index;
                    m_device->FreeDescriptorLater(descriptor);
                }
            }
            m_lentDescriptors.clear();
        }
        if (m_isPlatformInitialized) {
            ImGui_ImplWin32_Shutdown();
            m_isPlatformInitialized = false;
        }
        if (m_isContextCreated) {
            // ここで窓の配置を imgui.ini に保存する（m_iniFilePath は、この後で消す）
            ImGui::DestroyContext();
            m_isContextCreated = false;
        }
        m_device = nullptr;
        m_iniFilePath.clear();
        m_dockSpaceId = 0;
        m_defaultDocks.clear();
        m_hasCheckedIniLayout = false;
        m_isLayoutRequested = false;
        m_layout = kDefaultDebugLayout;
        m_gameViewChrome.reset();
        m_sceneViewChrome.reset();
        m_viewChromeWaitFrames = 0;
        m_isGameViewHovered = false;
        m_isGameViewHoldingMouse = false;
        m_isSceneViewHovered = false;
        m_isSceneViewHoldingMouse = false;
        m_hasJapaneseFont = false;
        m_hasWarnedUnclosedFrame = false;
        m_language = DebugLanguage::English;
        // 倍率は、コンテキストを壊した後に戻す（壊すときの imgui.ini の保存が、今の倍率を書く）
        m_baseStyle.reset();
        m_dpiScale = 1.0f;
        m_layoutDpiScale = 1.0f;
    }

    void DebugImGuiSystem::AbandonContext() {
        // DX12 のバックエンドを Shutdown しないまま DestroyContext を呼ぶと、ImGui が「バックエンドを終えていない」の assert で止まる。Win32 のバックエンドの
        // Shutdown も、主の viewport に DX12 のバックエンドの物が残っているので assert で止まる。どちらも呼ばずに、コンテキストを今の物から外して捨てる
        // （プロセスはこの後に終わるので、漏れてよい。窓の配置だけは保存する）
        ImGuiIO& io = ImGui::GetIO();
        if (io.IniFilename != nullptr) {
            ImGui::SaveIniSettingsToDisk(io.IniFilename);
        }
        io.IniFilename = nullptr; // m_iniFilePath を消すので、捨てるコンテキストに古いポインタを残さない
        ImGui::SetCurrentContext(nullptr);
        m_lentDescriptors.clear(); // 落ちたデバイスの枡は戻さない（ヒープごと捨てる）
        m_isRendererInitialized = false;
        m_isPlatformInitialized = false;
        m_isContextCreated = false;
    }

    void DebugImGuiSystem::NewFrame() {
        ENGINE_ASSERT(m_isContextCreated, "DebugImGuiSystem is not initialized.");
        if (!m_isContextCreated) {
            return;
        }
        // 前のフレームを ImGuiPass が閉じなかったとき（RenderSystem::Draw が BeginFrame を開けなかった、FrameCB のリングが溢れてパスを描かずに戻った）は、
        // ここで閉じる（閉じないまま NewFrame を呼ぶと、ImGui が assert で止まる）
        if (ImGui::GetCurrentContext()->WithinFrameScope) {
            ImGui::EndFrame();
            if (!m_hasWarnedUnclosedFrame) {
                m_hasWarnedUnclosedFrame = true;
                ENGINE_LOG_WARN("The previous ImGui frame was not drawn (RenderSystem::Draw did not reach ImGuiPass). It is ended without drawing.");
            }
        }
        ImGui_ImplDX12_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        // Game の窓の絵の上で押したボタンは、全部離したフレームまでゲームの物（8c-1 の問 2。窓の外へ出ても、右ドラッグの見回しと UI のボタンの押し始めが切れない）。
        // 持ち主は押したフレームに、前のフレームの「絵の上か」で決める（ほかのボタンを ImGui の上で押したままなら、ImGui の物のまま）
        ImGuiIO& io = ImGui::GetIO();
        bool isAnyMouseClicked = false;
        bool isAnyMouseHeldBefore = false;
        for (int button = 0; button < ImGuiMouseButton_COUNT; ++button) {
            isAnyMouseClicked = isAnyMouseClicked || io.MouseClicked[button];
            isAnyMouseHeldBefore = isAnyMouseHeldBefore || (io.MouseDown[button] && !io.MouseClicked[button]);
        }
        // 全部を離したフレームまでは持っている（離したフレームも、キーとマウスの離しをゲームに渡す。8c-1 のレビュー）
        if (!IsAnyMouseDown(io) && !IsAnyMouseReleased(io)) {
            m_isGameViewHoldingMouse = false;
            m_isSceneViewHoldingMouse = false;
        }
        else if (!m_isGameViewHoldingMouse && !m_isSceneViewHoldingMouse && isAnyMouseClicked && !isAnyMouseHeldBefore) {
            // Scene の窓の絵の上で押したボタンも、同じ決め方で、全部離したフレームまで Scene の窓（編集用のカメラ）の物にする（8c-2。2 つの絵は重ならないので、どちらか 1 つ）
            m_isGameViewHoldingMouse = m_isGameViewHovered;
            m_isSceneViewHoldingMouse = m_isSceneViewHovered;
        }
        // 持っている間は、ImGui にもこの押しを ImGui の窓の外の押しとして扱わせる（io.MouseDownOwned を下ろす。8c-1 のレビュー）。ImGui は Game の窓も自分の窓なので、
        // 絵の上の押しを自分の物にし、押している間と離したフレームに、ほかの窓のホバー（右クリックのメニュー、ドックのタブの切り替え）とホイールのスクロールを
        // 効かせてしまう。下ろすと、次の ImGui::NewFrame から、ImGui の窓の外で押したときと同じくホバーを外す（ImGui の版は固定している。FW12-LIB-001）
        // Scene の窓の絵の上で押したボタンも同じ（8c-2。右ドラッグで見回している間に、ほかの窓の項目が光ったり、右ボタン + ホイールでほかの窓がスクロールしたりしない）
        if (m_isGameViewHoldingMouse || m_isSceneViewHoldingMouse) {
            for (int button = 0; button < ImGuiMouseButton_COUNT; ++button) {
                if (io.MouseDown[button]) {
                    io.MouseDownOwned[button] = false;
                    io.MouseDownOwnedUnlessPopupClose[button] = false;
                }
            }
        }
        // imgui.ini は最初の ImGui::NewFrame の中で読まれる（ドックの節も、そこで作られる）。設定の無い窓が一部だけなら（後の版で窓を足したとき）、今の配置を残して、
        // その窓だけを入れる（8c-2。手で直した配置を、窓を足す版のたびに戻さない）。登録した窓の設定が 1 つも無いか（初めての起動）、足した窓の場所が前の配置の
        // どこかを決められなければ（8c-1 の前の imgui.ini）、選んでいる配置を一度作る。配置を作ると、まだ出していない窓（資産の窓）にも設定ができて imgui.ini に残り、
        // 節へ入れた窓にも設定ができるので、次の起動では何もしない（ImHashStr は ### の前を飛ばすので、登録した ID で「ゲーム###Game」の窓の設定を探せる）
        if (!m_hasCheckedIniLayout) {
            m_hasCheckedIniLayout = true;
            // 選んでいた配置（9l）。足した窓を入れる節と、作り直すときの配置を決めるので、先に読む（知らない名前は既定）
            if (const std::optional<std::string> savedLayout = FindEditorValue(kLayoutEditorEntry, kLayoutEditorKey)) {
                m_layout = FindDebugLayoutByKey(*savedLayout).value_or(kDefaultDebugLayout);
            }
            if (!TryAddNewWindowsToLayout()) {
                m_isLayoutRequested = true;
            }
            else if (std::abs(m_layoutDpiScale - m_dpiScale) > kDpiScaleTolerance) {
                // imgui.ini の配置は、作ったときの倍率の画素で残っている（字と余白が広がると、窓の幅が足りない）。選んでいる配置を 1 回作り直す（手で直した配置も、
                // この時だけ戻る。8d）
                ENGINE_LOG_INFO(std::format("The debug UI scale {:.2f} differs from {:.2f} that the layout was built for. The layout \"{}\" is rebuilt once.", m_dpiScale,
                    m_layoutDpiScale, GetDebugLayoutKey(m_layout)));
                m_isLayoutRequested = true;
            }
        }
        // 4 列の配置を見積もった飾りの大きさで作った後（既定の配置で Scene のタブが Game の裏にあったときなど）、作ってから数フレームのうちに両方の窓が
        // 飾りの大きさを知らせたら、1 回だけ作り直して 16:9 に合わせ直す（9l）。知らせが来ないまま待ちが切れたら（Scene の窓を閉じているときなど）、
        // 作り直さない（後で窓を開いたときに、手で直した配置を消さない）
        if (m_viewChromeWaitFrames > 0) {
            if (m_layout == DebugLayout::FourColumns && m_gameViewChrome && m_sceneViewChrome) {
                m_viewChromeWaitFrames = 0;
                m_isLayoutRequested = true;
            }
            else {
                --m_viewChromeWaitFrames;
            }
        }
        // 配置は、dockspace を置く前に作る（ID は前のフレームの dockspace の物。最初のフレームはまだ無いので、次のフレームで作る）
        // Game の窓の最大表示の間は作らず、頼みを待たせる（dockspace を出していないフレーム。戻したフレームに作る）
        if (m_isLayoutRequested && !m_isGameViewMaximized && m_dockSpaceId != 0 && TryBuildLayout()) {
            m_isLayoutRequested = false;
        }
        // メインの画面に dockspace を置く（窓を画面の端に並べられる。真ん中は Game の窓の場所なので、8c-1 から素通しにしない）
        // 画面の一番上の帯（再生と停止。8c-2b）の場所を、dockspace の前に取る（取った高さだけ、次のフレームから dockspace が下がる）。中身は
        // PlayModeToolbar::Show が、このフレームの後で同じ窓に足す
        // Game の窓の最大表示で帯も隠すフレームは、帯の場所を取らない（次のフレームから、絵が画面の一番上まで広がる）
        if (IsMainToolbarVisible()) {
            // メニューの帯（エンジン化の E0b）は、一番上の帯より先に作る（ImGui は先に作った帯を上に積む）。押した項目の関数は、ここで呼ぶ
            m_editorMenu.Show(m_language);
            static_cast<void>(BeginMainToolbar());
            ImGui::End();
        }
        // Game の窓の最大表示のフレームは、dockspace を出さずに生かしておく（KeepAliveOnly。ドッキングした窓は、出さない間も元の節に残り、戻したフレームに
        // 元の配置で出る。出さずに DockSpace も呼ばないと、戻したときに窓が節から外れて浮く）
        m_dockSpaceId = ImGui::DockSpaceOverViewport(0, nullptr, m_isGameViewMaximized ? ImGuiDockNodeFlags_KeepAliveOnly : ImGuiDockNodeFlags_None);
    }

    bool DebugImGuiSystem::BeginMainToolbar() {
        // 高さは、部品 1 行（GetFrameHeight）と上下の余白。題と保存とスクロールは要らない（BeginViewportSideBar が、題・大きさの変更・動かす・ドッキングを外す）
        // 上下の余白は、Debug の画面の倍率（style.FontScaleDpi。8d）で広げる
        const float paddingY = kMainToolbarPaddingY * ImGui::GetStyle().FontScaleDpi;
        const float height = ImGui::GetFrameHeight() + 2.0f * paddingY;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ImGui::GetStyle().WindowPadding.x, paddingY));
        const bool isOpen = ImGui::BeginViewportSideBar(kMainToolbarWindowName, ImGui::GetMainViewport(), ImGuiDir_Up, height,
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings);
        ImGui::PopStyleVar();
        return isOpen;
    }

    bool DebugImGuiSystem::IsCapturingKeyboard() const {
        if (!m_isContextCreated) {
            return false;
        }
        // Scene の窓の絵の上で押したボタンを持っている間は、キーを全部、編集用のカメラに使う（右ボタン + W / A / S / D をゲームに渡さない。右ボタンは ImGui の ActiveId を
        // 立てないので、WantCaptureKeyboard だけでは取れない。8c-2）
        if (m_isSceneViewHoldingMouse) {
            return true;
        }
        const ImGuiIO& io = ImGui::GetIO();
        // Game の窓の絵の上で押したボタンを持っている間は、ImGui が窓を動かす ID（ActiveId）を立てて WantCaptureKeyboard が true になるので、キーもゲームへ
        // （入力欄を使っている間は除く。8c-1）
        if (m_isGameViewHoldingMouse && !io.WantTextInput) {
            return false;
        }
        return io.WantCaptureKeyboard;
    }

    bool DebugImGuiSystem::IsCapturingMouse() const {
        if (!m_isContextCreated) {
            return false;
        }
        // Game の窓の絵の上で押したボタンを持っている間と、ボタンを押していない間の絵の上は、ゲームの物（8c-1。ImGui は窓の上なので WantCaptureMouse を立てる）
        if (m_isGameViewHoldingMouse) {
            return false;
        }
        // Scene の窓の絵の上で押したボタンを持っている間は、ImGui（編集用のカメラ）の物（押しの持ち主を ImGui の窓の外にしたので、io.WantCaptureMouse は false になる。8c-2）
        if (m_isSceneViewHoldingMouse) {
            return true;
        }
        const ImGuiIO& io = ImGui::GetIO();
        if (m_isGameViewHovered && !IsAnyMouseDown(io)) {
            return false;
        }
        return io.WantCaptureMouse;
    }

    bool DebugImGuiSystem::IsMouseOverImGuiOutsideSceneView() const {
        if (!m_isContextCreated) {
            return false;
        }
        // Scene の窓の絵の上で押したボタンを持っている間（押したフレームも）は、絵の上の操作（ギズモの掴みとドラッグ、編集用のカメラ）の物
        if (m_isSceneViewHoldingMouse) {
            return false;
        }
        // ボタンを押していない間の絵の上も、ImGui の外として扱う（Game の窓の絵と同じ。前のフレームの「絵の上か」で決める）
        const ImGuiIO& io = ImGui::GetIO();
        if (m_isSceneViewHovered && !IsAnyMouseDown(io)) {
            return false;
        }
        return io.WantCaptureMouse;
    }

    std::uint32_t DebugImGuiSystem::GetDockSpaceId() const {
        ENGINE_ASSERT(m_dockSpaceId != 0, "DebugImGuiSystem::NewFrame has not been called.");
        return m_dockSpaceId;
    }

    std::optional<std::string> DebugImGuiSystem::FindEditorValue(std::string_view entry, std::string_view key) const {
        for (const EditorValue& value : m_editorValues) {
            if (value.m_entry == entry && value.m_key == key) {
                return value.m_value;
            }
        }
        return std::nullopt;
    }

    void DebugImGuiSystem::SetEditorValue(std::string_view entry, std::string_view key, std::string_view value) {
        // imgui.ini の行を壊す字（節の頭の [ ]、名前と値の境の =、改行）は置かない
        constexpr std::string_view kForbiddenInName = "[]=\r\n";
        constexpr std::string_view kForbiddenInValue = "\r\n";
        const bool isValid = !entry.empty() && !key.empty() && entry.find_first_of(kForbiddenInName) == std::string_view::npos &&
                             key.find_first_of(kForbiddenInName) == std::string_view::npos && value.find_first_of(kForbiddenInValue) == std::string_view::npos;
        ENGINE_ASSERT(isValid, "DebugImGuiSystem::SetEditorValue: the entry, key or value has a character that breaks imgui.ini.");
        if (!isValid) {
            return;
        }
        if (StoreEditorValue(entry, key, value) && m_isContextCreated) {
            ImGui::MarkIniSettingsDirty();
        }
    }

    bool DebugImGuiSystem::StoreEditorValue(std::string_view entry, std::string_view key, std::string_view value) {
        for (EditorValue& stored : m_editorValues) {
            if (stored.m_entry == entry && stored.m_key == key) {
                if (stored.m_value == value) {
                    return false;
                }
                stored.m_value = value;
                return true;
            }
        }
        m_editorValues.push_back(EditorValue{ std::string(entry), std::string(key), std::string(value) });
        return true;
    }

    void DebugImGuiSystem::RegisterDefaultDock(std::string_view windowId, DebugDockArea area) {
        const auto found = std::find_if(m_defaultDocks.begin(), m_defaultDocks.end(), [windowId](const DefaultDock& dock) { return dock.m_windowId == windowId; });
        if (found != m_defaultDocks.end()) {
            found->m_area = area;
            return;
        }
        m_defaultDocks.push_back(DefaultDock{ std::string(windowId), area });
    }

    void DebugImGuiSystem::RequestLayout(DebugLayout layout) {
        // imgui.ini の名前は、作れたときに書く（最大表示の間に選んで、作らずに終えたときに、名前と残る配置が食い違わないように）
        m_layout = layout;
        m_isLayoutRequested = true;
    }

    void DebugImGuiSystem::SetViewChrome(DebugDockArea area, DebugViewChrome chrome) {
        if (!std::isfinite(chrome.m_width) || !std::isfinite(chrome.m_height) || chrome.m_width < 0.0f || chrome.m_height < 0.0f) {
            return;
        }
        if (area == DebugDockArea::Center) {
            m_gameViewChrome = chrome;
        }
        else if (area == DebugDockArea::SceneView) {
            m_sceneViewChrome = chrome;
        }
    }

    bool DebugImGuiSystem::TryBuildLayout() {
        const ImVec2 size = ImGui::GetMainViewport()->WorkSize;
        const ImVec2 minSize = ImGui::GetStyle().WindowMinSize;
        // 節ごとの ID（DebugLayoutSlot の番号で引く。その配置で使わない節は 0）
        std::array<ImGuiID, kDebugLayoutSlotCount> slotNodeIds{};
        const auto slotNode = [&slotNodeIds](DebugLayoutSlot slot) -> ImGuiID& { return slotNodeIds[static_cast<std::size_t>(slot)]; };
        const float fourColumnsWeightSum = kFourColumnsHierarchyWeight + kFourColumnsToolWeight + kFourColumnsInspectorWeight;
        // 最小化して起動したときは画面が 0 × 0 なので、分けると細い窓が imgui.ini に残る。分けた後のどの節も窓の最小の大きさに届くまで待つ
        // 4 列の左の列の幅と上と下の分け目（Game と Scene の絵の場所が 16:9 になる値。9l）。ImGui は、分ける節の大きさから分け目の線（DockingSeparatorSize）を
        // 引いた長さに比を掛けて切り捨てるので、比はその長さで割り、0.5 画素を足して、求めた画素の数に丸めた値が残るようにする
        bool isViewChromeEstimated = false;
        bool isViewAspectKept = true;
        float viewWidthRatio = 0.0f;
        float viewTopHeightRatio = 0.5f;
        if (m_layout == DebugLayout::FourColumns) {
            const ImGuiStyle& style = ImGui::GetStyle();
            // 飾りの大きさを、まだ窓を出していなくて知らなければ、style から見積もる（Game: 上にタブの行と道具の帯。Scene: 上にタブの行と道具の帯、下に帯、
            // 左に道具の列）。上は Scene、下は Game（配置の頼み 2026-11-25）
            const float rowHeight = ImGui::GetFrameHeight() + style.ItemSpacing.y;
            const DebugViewChrome gameChrome = m_gameViewChrome.value_or(DebugViewChrome{ 0.0f, ImGui::GetFrameHeight() + rowHeight });
            const DebugViewChrome sceneChrome =
                m_sceneViewChrome.value_or(DebugViewChrome{ ImGui::GetFrameHeight() + style.ItemSpacing.x, ImGui::GetFrameHeight() + 2.0f * rowHeight });
            isViewChromeEstimated = !m_gameViewChrome || !m_sceneViewChrome;
            const float columnHeight = size.y - style.DockingSeparatorSize;
            const float splitWidth = size.x - style.DockingSeparatorSize;
            const DebugViewColumnSize column = SolveDebugViewColumn(columnHeight, sceneChrome, gameChrome, kViewAspect, minSize.x,
                size.x * kFourColumnsMaxViewWidthRatio, minSize.y);
            isViewAspectKept = column.m_isAspectKept;
            viewWidthRatio = splitWidth > 0.0f ? std::min(1.0f, (std::round(column.m_width) + 0.5f) / splitWidth) : 0.0f;
            viewTopHeightRatio = columnHeight > 0.0f ? std::min(1.0f, (std::round(column.m_topHeight) + 0.5f) / columnHeight) : 0.5f;
            const float restWidth = size.x - column.m_width;
            const float narrowestWeight = std::min({ kFourColumnsHierarchyWeight, kFourColumnsToolWeight, kFourColumnsInspectorWeight });
            if (column.m_width < minSize.x || restWidth * narrowestWeight / fourColumnsWeightSum < minSize.x || column.m_topHeight < minSize.y ||
                columnHeight - column.m_topHeight < minSize.y) {
                return false;
            }
        }
        else if (m_layout == DebugLayout::Tall) {
            const float middleWidthRatio = 1.0f - kTallViewWidthRatio - kTallInspectorWidthRatio;
            if (size.x * std::min({ kTallViewWidthRatio, kTallInspectorWidthRatio, middleWidthRatio }) < minSize.x ||
                size.y * std::min(kTallHierarchyHeightRatio, 1.0f - kTallHierarchyHeightRatio) < minSize.y) {
                return false;
            }
        }
        else if (m_layout == DebugLayout::Wide) {
            const float centerWidthRatio = 1.0f - kWideHierarchyWidthRatio - kWideInspectorWidthRatio;
            if (size.x * std::min({ kWideHierarchyWidthRatio, kWideInspectorWidthRatio, centerWidthRatio }) < minSize.x ||
                size.y * std::min(kWideBottomHeightRatio, 1.0f - kWideBottomHeightRatio) < minSize.y) {
                return false;
            }
        }
        else if (size.x * kLeftWidthRatio < minSize.x || size.x * kRightWidthRatio < minSize.x || size.y * kBottomHeightRatio < minSize.y ||
                 size.y * kRightBottomHeightRatio < minSize.y) {
            return false;
        }
        // 今の分け方を消して作り直す（ドッキングしていた窓は外れ、登録した窓は下で節へ入れ直す。登録していない窓は浮く）。節の大きさは分ける前に置く
        ImGui::DockBuilderRemoveNode(m_dockSpaceId);
        ImGui::DockBuilderAddNode(m_dockSpaceId, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(m_dockSpaceId, size);
        // 割合は、分ける節に対する値（2 回目からは、前に切り取った残りに対する値にする）。dockspace の真ん中の節（CentralNode。dockspace の大きさが変わったときに
        // 伸び縮みを受ける節）は、分けるたびに残りの側へ移る
        if (m_layout == DebugLayout::FourColumns) {
            // 左の列（Scene と Game）、右の列（インスペクター）、残りを上（階層｜プロジェクト）と下（見る物の広い節）に分ける。上下の境は、左の列の Scene と Game の
            // 境と同じ高さ（配置の頼み 2026-11-25）。真ん中の節はプロジェクトの節になる（アプリの窓の大きさが変わると、プロジェクトの節が伸び縮みする）
            ImGuiID viewId = 0;
            ImGuiID restId = 0;
            ImGui::DockBuilderSplitNode(m_dockSpaceId, ImGuiDir_Left, viewWidthRatio, &viewId, &restId);
            ImGuiID middleId = 0;
            ImGui::DockBuilderSplitNode(restId, ImGuiDir_Right, kFourColumnsInspectorWeight / fourColumnsWeightSum, &slotNode(DebugLayoutSlot::Inspector), &middleId);
            ImGuiID middleTopId = 0;
            ImGui::DockBuilderSplitNode(middleId, ImGuiDir_Down, 1.0f - viewTopHeightRatio, &slotNode(DebugLayoutSlot::ToolBottom), &middleTopId);
            ImGui::DockBuilderSplitNode(middleTopId, ImGuiDir_Left, kFourColumnsHierarchyWeight / (kFourColumnsHierarchyWeight + kFourColumnsToolWeight),
                &slotNode(DebugLayoutSlot::Hierarchy), &slotNode(DebugLayoutSlot::ToolTop));
            ImGui::DockBuilderSplitNode(viewId, ImGuiDir_Up, viewTopHeightRatio, &slotNode(DebugLayoutSlot::ViewTop), &slotNode(DebugLayoutSlot::ViewBottom));
        }
        else if (m_layout == DebugLayout::Tall) {
            // 左（絵のタブ）、右（インスペクター）、残りを上（階層）と下（プロジェクトと見る物）に分ける
            ImGuiID restId = 0;
            ImGui::DockBuilderSplitNode(m_dockSpaceId, ImGuiDir_Left, kTallViewWidthRatio, &slotNode(DebugLayoutSlot::ViewTop), &restId);
            ImGuiID middleId = 0;
            ImGui::DockBuilderSplitNode(restId, ImGuiDir_Right, kTallInspectorWidthRatio / (1.0f - kTallViewWidthRatio), &slotNode(DebugLayoutSlot::Inspector), &middleId);
            ImGui::DockBuilderSplitNode(middleId, ImGuiDir_Up, kTallHierarchyHeightRatio, &slotNode(DebugLayoutSlot::Hierarchy), &slotNode(DebugLayoutSlot::ToolBottom));
        }
        else if (m_layout == DebugLayout::Wide) {
            // 下の端から端まで（プロジェクトと見る物）、残りを左（階層）、右（インスペクター）、真ん中（絵のタブ）に分ける
            ImGuiID topId = 0;
            ImGui::DockBuilderSplitNode(m_dockSpaceId, ImGuiDir_Down, kWideBottomHeightRatio, &slotNode(DebugLayoutSlot::ToolBottom), &topId);
            ImGuiID restId = 0;
            ImGui::DockBuilderSplitNode(topId, ImGuiDir_Left, kWideHierarchyWidthRatio, &slotNode(DebugLayoutSlot::Hierarchy), &restId);
            ImGui::DockBuilderSplitNode(restId, ImGuiDir_Right, kWideInspectorWidthRatio / (1.0f - kWideHierarchyWidthRatio), &slotNode(DebugLayoutSlot::Inspector),
                &slotNode(DebugLayoutSlot::ViewTop));
        }
        else {
            // 左、右、残りに分け、残りを真ん中と下に、右を上と下に分ける
            ImGuiID restId = 0;
            ImGui::DockBuilderSplitNode(m_dockSpaceId, ImGuiDir_Left, kLeftWidthRatio, &slotNode(DebugLayoutSlot::Left), &restId);
            ImGuiID rightId = 0;
            ImGuiID middleId = 0;
            ImGui::DockBuilderSplitNode(restId, ImGuiDir_Right, kRightWidthRatio / (1.0f - kLeftWidthRatio), &rightId, &middleId);
            ImGui::DockBuilderSplitNode(middleId, ImGuiDir_Down, kBottomHeightRatio, &slotNode(DebugLayoutSlot::Bottom), &slotNode(DebugLayoutSlot::Center));
            ImGui::DockBuilderSplitNode(rightId, ImGuiDir_Down, kRightBottomHeightRatio, &slotNode(DebugLayoutSlot::RightBottom), &slotNode(DebugLayoutSlot::RightTop));
        }
        // 窓の名前は ### の後ろの ID で渡す（まだ作っていない窓は、窓の設定に置き場所が残り、最初に出したときにそこへ入る）。同じ節の窓は、入れた順にタブで並ぶ。
        // タブの並びは、同じフレームに節へ入る窓を ImGui が DockOrder で並べるので、節ごとに入れた順の番号を付ける（DockBuilderDockWindow は -1 に戻すため、
        // 作ってある窓は並びが決まらない）
        std::array<short, kDebugLayoutSlotCount> nextDockOrders{};
        const auto dockWindow = [this, &slotNodeIds, &nextDockOrders](const DefaultDock& dock) {
            const std::size_t slot = static_cast<std::size_t>(GetDebugLayoutSlot(m_layout, dock.m_area));
            ImGui::DockBuilderDockWindow(dock.m_windowId.c_str(), slotNodeIds[slot]);
            const short dockOrder = nextDockOrders[slot]++;
            const ImGuiID windowId = ImHashStr(dock.m_windowId.c_str());
            if (ImGuiWindow* const window = ImGui::FindWindowByID(windowId)) {
                window->DockOrder = dockOrder;
            }
            else if (ImGuiWindowSettings* const settings = ImGui::FindWindowSettingsByID(windowId)) {
                settings->DockOrder = dockOrder;
            }
        };
        // 従来の配置は登録の順、ほかの配置は節の中のタブを GetDockRank の順に並べる（4 列の下の段は 資産・デバッグ・ほかの見る物・ログ。配置の頼み 2026-11-25）
        std::vector<const DefaultDock*> docks;
        for (const DefaultDock& dock : m_defaultDocks) {
            docks.push_back(&dock);
        }
        if (m_layout != DebugLayout::Classic) {
            std::stable_sort(docks.begin(), docks.end(), [](const DefaultDock* lhs, const DefaultDock* rhs) { return GetDockRank(lhs->m_windowId) < GetDockRank(rhs->m_windowId); });
        }
        for (const DefaultDock* dock : docks) {
            dockWindow(*dock);
        }
        // 前に出すタブ（窓のタブの ID は、窓の ID を種にした "#TAB"。ImGuiWindow::TabId と同じ作り）。4 列は Scene と「デバッグ」、縦長と横長は Game とプロジェクト
        const auto selectTab = [&](DebugLayoutSlot slot, const char* windowId) {
            const bool isRegistered = std::any_of(m_defaultDocks.begin(), m_defaultDocks.end(), [windowId](const DefaultDock& dock) { return dock.m_windowId == windowId; });
            if (ImGuiDockNode* const node = ImGui::DockBuilderGetNode(slotNode(slot)); node != nullptr && isRegistered) {
                node->SelectedTabId = ImHashStr("#TAB", 0, ImHashStr(windowId));
            }
        };
        if (m_layout == DebugLayout::FourColumns) {
            selectTab(DebugLayoutSlot::ViewTop, "Scene");
            selectTab(DebugLayoutSlot::ToolBottom, "Debug");
        }
        else if (m_layout == DebugLayout::Tall || m_layout == DebugLayout::Wide) {
            selectTab(DebugLayoutSlot::ViewTop, "Game");
            selectTab(DebugLayoutSlot::ToolBottom, "Project");
        }
        ImGui::DockBuilderFinish(m_dockSpaceId);
        // この配置は今の倍率の画素で作った（imgui.ini に残す倍率。8d）。作った配置の名前を imgui.ini に残す（9l）
        m_layoutDpiScale = m_dpiScale;
        SetEditorValue(kLayoutEditorEntry, kLayoutEditorKey, GetDebugLayoutKey(m_layout));
        // 4 列を見積もった飾りの大きさで作ったら、両方の窓の知らせを数フレーム待つ（NewFrame）。作るときだけ 16:9 にできないことを知らせる
        // （作れずに待つ間は、毎フレームは出さない）
        m_viewChromeWaitFrames = isViewChromeEstimated ? kViewChromeWaitFrames : 0;
        if (!isViewAspectKept) {
            ENGINE_LOG_INFO(std::format("The Game and Scene windows of the \"{}\" layout cannot keep 16:9 in a {:.0f} x {:.0f} area; the nearest size is used.",
                GetDebugLayoutKey(m_layout), size.x, size.y));
        }
        return true;
    }

    bool DebugImGuiSystem::TryAddNewWindowsToLayout() {
        const auto findSettings = [](const DefaultDock& dock) { return ImGui::FindWindowSettingsByID(ImHashStr(dock.m_windowId.c_str())); };
        // 登録した窓の設定が 1 つも無い（初めての起動）なら、入れる先の配置が無い
        if (std::none_of(m_defaultDocks.begin(), m_defaultDocks.end(), [&findSettings](const DefaultDock& dock) { return findSettings(dock) != nullptr; })) {
            return false;
        }
        /// @brief 設定の無い窓 1 つの、入れる先。
        struct NewWindow {
            const DefaultDock* m_dock = nullptr;     ///< 設定の無い窓
            ImGuiID m_nodeId = 0;                    ///< 入れる節（0 なら浮かせる）
            const DefaultDock* m_neighbor = nullptr; ///< その節を覚えていた、同じ場所の窓（節が無ければ nullptr）
        };
        // 設定の無い窓ごとに、入れる節を決める（全部決めてから入れる。1 つでも場所を決められなければ、何も入れずに全部作り直す）
        std::vector<NewWindow> newWindows;
        for (const DefaultDock& dock : m_defaultDocks) {
            if (findSettings(dock) != nullptr) {
                continue;
            }
            NewWindow newWindow;
            newWindow.m_dock = &dock;
            bool hasNeighborSettings = false;
            for (const DefaultDock& neighbor : m_defaultDocks) {
                // 同じ場所 = 選んでいる配置で同じ節に入る窓（9l。既定では Game と Scene、ログとプロジェクトが同じ節）
                const bool isSameSlot = GetDebugLayoutSlot(m_layout, neighbor.m_area) == GetDebugLayoutSlot(m_layout, dock.m_area);
                const ImGuiWindowSettings* const settings = isSameSlot ? findSettings(neighbor) : nullptr;
                if (settings == nullptr) {
                    continue;
                }
                hasNeighborSettings = true;
                // 窓の設定は、ドックの中にいた節の ID を覚えている（閉じた窓も覚えたまま）。その節が今もあって、分かれていなければ、そこへ入れる
                // （浮いている窓の ID は 0。同じ場所の窓が 2 つ以上あれば、先に登録した窓から見る）
                const ImGuiDockNode* const node = settings->DockId != 0 ? ImGui::DockBuilderGetNode(settings->DockId) : nullptr;
                if (node != nullptr && !node->IsSplitNode()) {
                    newWindow.m_nodeId = settings->DockId;
                    newWindow.m_neighbor = &neighbor;
                    break;
                }
            }
            if (!hasNeighborSettings) {
                ENGINE_LOG_INFO(std::format("Debug window \"{}\" has no saved layout in imgui.ini, and no window registered at the same place has one; the default layout is rebuilt.", dock.m_windowId));
                return false;
            }
            newWindows.push_back(newWindow);
        }
        for (const NewWindow& newWindow : newWindows) {
            if (newWindow.m_nodeId == 0) {
                // 同じ場所の窓が浮いている: 何もしない（足した窓は、最初に出したときに浮いて出る。出したときに設定ができる）
                ENGINE_LOG_INFO(std::format("Debug window \"{}\" has no saved layout in imgui.ini; it will float because no window registered at the same place is docked.", newWindow.m_dock->m_windowId));
                continue;
            }
            // 窓はまだ作っていない（最初の NewFrame）ので、窓の設定に置き場所が残り、最初に出したときに、その節へタブとして入る（節のタブの最後。前に出るタブは変わらない）
            ImGui::DockBuilderDockWindow(newWindow.m_dock->m_windowId.c_str(), newWindow.m_nodeId);
            ENGINE_LOG_INFO(std::format("Debug window \"{}\" has no saved layout in imgui.ini; it is added as a tab next to \"{}\" (the saved layout is kept).", newWindow.m_dock->m_windowId,
                newWindow.m_neighbor->m_windowId));
        }
        return true;
    }

    void DebugImGuiSystem::SetLanguage(DebugLanguage language) {
        // 日本語のフォントが無いときは、日本語の文字を ImGui に渡さない（「?」になる）ので English のまま
        m_language = language == DebugLanguage::Japanese && !m_hasJapaneseFont ? DebugLanguage::English : language;
    }

    void DebugImGuiSystem::ShowLanguageMenuItems() {
        // 項目の名前は、それぞれの言語の名前で書く（切り替えても文字と ID が変わらない）
        if (ImGui::MenuItem(m_hasJapaneseFont ? "日本語###Japanese" : "Japanese", nullptr, m_language == DebugLanguage::Japanese, m_hasJapaneseFont)) {
            SetLanguage(DebugLanguage::Japanese);
        }
        if (ImGui::MenuItem("English", nullptr, m_language == DebugLanguage::English)) {
            SetLanguage(DebugLanguage::English);
        }
    }

    bool DebugImGuiSystem::TryLendDescriptor(std::uint64_t& outCpuPointer, std::uint64_t& outGpuPointer) {
        outCpuPointer = 0;
        outGpuPointer = 0;
        ENGINE_ASSERT(m_device != nullptr, "DebugImGuiSystem is not initialized.");
        const std::optional<GpuDescriptor> descriptor = m_device->GetGpuDescriptorHeap().TryAllocate();
        if (!descriptor) {
            // 使い切りの Error は TryAllocate が出してある。ここでは、ImGui のテクスチャが作れないことを足す
            ENGINE_LOG_ERROR("failed: no shader-visible descriptor is free for an ImGui texture. The ImGui backend will use a null descriptor and stop; increase kGpuDescriptorHeapCapacity in GraphicsDevice.cpp.");
            return false;
        }
        m_lentDescriptors.push_back(LentDescriptor{ descriptor->m_cpu.ptr, descriptor->m_gpu.ptr, descriptor->m_index });
        outCpuPointer = descriptor->m_cpu.ptr;
        outGpuPointer = descriptor->m_gpu.ptr;
        return true;
    }

    void DebugImGuiSystem::ReturnDescriptorLater(std::uint64_t cpuPointer) {
        const auto found = std::find_if(m_lentDescriptors.begin(), m_lentDescriptors.end(), [cpuPointer](const LentDescriptor& lent) { return lent.m_cpuPointer == cpuPointer; });
        if (found == m_lentDescriptors.end()) {
            ENGINE_LOG_WARN("The ImGui backend returned a descriptor that was not lent by DebugImGuiSystem. It is ignored.");
            return;
        }
        GpuDescriptor descriptor;
        descriptor.m_cpu.ptr = static_cast<SIZE_T>(found->m_cpuPointer);
        descriptor.m_gpu.ptr = found->m_gpuPointer;
        descriptor.m_index = found->m_index;
        m_lentDescriptors.erase(found);
        // GPU がまだこの枡を読んでいるかもしれないので、即座には戻さない（GraphicsDevice::BeginFrame がフェンスを待った後に戻す）
        m_device->FreeDescriptorLater(descriptor);
    }

    std::optional<std::intptr_t> DebugImGuiSystem::HandleMessage(unsigned int message, std::uintptr_t wParam, std::intptr_t lParam) {
        // 0 以外を返すのは、ImGui が処理したメッセージだけ（WM_SETCURSOR でカーソルの形を変えたときなど）。キーのメッセージは 0 なので、Input にも届く
        const LRESULT result = ImGui_ImplWin32_WndProcHandler(m_window->GetNativeHandle(), message, wParam, lParam);
        if (result != 0) {
            return result;
        }
        return std::nullopt;
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
