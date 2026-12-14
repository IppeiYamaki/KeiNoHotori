#include "Engine/Platform/Window.h"

#include <algorithm>
#include <format>

#include <Windows.h>
#include <imm.h>

#include "Engine/Platform/Input.h"
#include "Engine/Platform/MouseLockState.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/Math/Vector2.h"

// IME の結び付け（ImmAssociateContextEx。9e4b）。このファイルだけが使う
#pragma comment(lib, "imm32.lib")

namespace Engine {
    namespace {
        constexpr wchar_t kWindowClassName[] = L"DirectX12_Framework.Window";
        constexpr USHORT kHidUsagePageGeneric = 0x01; ///< HID の用途のページ: 一般のデスクトップ
        constexpr USHORT kHidUsageMouse = 0x02;       ///< HID の用途: マウス
    } // namespace

    bool TryEnablePerMonitorDpiAwareness() {
        if (::SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) != FALSE) {
            return true;
        }
        // もう決まっている（前の呼び出しか、マニフェスト）。今の形が Per-Monitor V2 なら、そのまま使える
        return ::AreDpiAwarenessContextsEqual(::GetThreadDpiAwarenessContext(), DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) != FALSE;
    }

    Window::~Window() { Finalize(); }

    bool Window::Initialize(HINSTANCE instance, const WindowDesc& desc, int cmdShow) {
        if (m_handle != nullptr) {
            return true;
        }
        m_instance = instance;

        WNDCLASSEXW windowClass{};
        windowClass.cbSize = sizeof(windowClass);
        windowClass.style = CS_HREDRAW | CS_VREDRAW;
        windowClass.lpfnWndProc = &Window::WindowProc;
        windowClass.hInstance = instance;
        windowClass.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
        windowClass.lpszClassName = kWindowClassName;
        if (::RegisterClassExW(&windowClass) == 0) {
            ENGINE_LOG_ERROR("failed: RegisterClassExW.");
            return false;
        }

        const DWORD style = desc.m_isResizable ? WS_OVERLAPPEDWINDOW : (WS_OVERLAPPEDWINDOW & ~(WS_THICKFRAME | WS_MAXIMIZEBOX));
        // 外枠は、主の画面の DPI で求める（DPI を知らないプロセスでは 96 で、AdjustWindowRectEx と同じ）。作った後に、窓のある画面の DPI で求め直す（8d）
        RECT rect{ 0, 0, desc.m_clientWidth, desc.m_clientHeight };
        ::AdjustWindowRectExForDpi(&rect, style, FALSE, 0, ::GetDpiForSystem());

        m_clientWidth = desc.m_clientWidth;
        m_clientHeight = desc.m_clientHeight;
        const HWND handle = ::CreateWindowExW(
            0, kWindowClassName, desc.m_title.c_str(), style,
            CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left, rect.bottom - rect.top,
            nullptr, nullptr, instance, this
        );
        if (handle == nullptr) {
            m_handle = nullptr;
            ENGINE_LOG_ERROR("failed: CreateWindowExW.");
            ::UnregisterClassW(kWindowClassName, instance);
            return false;
        }

        m_handle = handle;
        m_isQuitRequested = false;
        m_isResizePending = false;
        m_isDpiChangePending = false;
        m_isAltEnterFullscreenEnabled = desc.m_isAltEnterFullscreenEnabled;
        m_isFullscreenTogglePending = false;
        m_isFullscreen = false;
        m_normalClientWidth = desc.m_clientWidth;
        m_normalClientHeight = desc.m_clientHeight;
        // IME を外す（9e4b。日本語入力が on のままでも、ゲームの操作のキーをそのまま受け取る。字を入れる間だけ、使う所が SetImeEnabled(true) にする）
        m_isImeEnabled = true;
        SetImeEnabled(false);
        // 窓のある画面の DPI。主の画面と違えば、外枠を求め直して、クライアント領域をちょうど WindowDesc の画素にする（窓の大きさは物理の画素。8d）
        const UINT dpi = ::GetDpiForWindow(m_handle);
        m_dpi = dpi != 0 ? dpi : kDefaultDpi;
        RECT fitted{ 0, 0, desc.m_clientWidth, desc.m_clientHeight };
        ::AdjustWindowRectExForDpi(&fitted, style, FALSE, 0, m_dpi);
        if (fitted.right - fitted.left != rect.right - rect.left || fitted.bottom - fitted.top != rect.bottom - rect.top) {
            ::SetWindowPos(m_handle, nullptr, 0, 0, fitted.right - fitted.left, fitted.bottom - fitted.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        // 作業領域に収まらない大きさ（前に使った大きい画面の設定）なら縮め、はみ出す位置なら中へ動かす（8 の段の書き残し。最大化と全画面から戻す大きさも、これになる）
        FitToWorkArea();
        // 最大化で終えた窓は、最大化で出す（8d。起動の形が既定のときだけ。確かめの台本の「前面に出さない」などの形は変えない）
        const bool isDefaultShow = cmdShow == SW_SHOWNORMAL || cmdShow == SW_SHOWDEFAULT;
        ::ShowWindow(m_handle, desc.m_isMaximized && isDefaultShow ? SW_SHOWMAXIMIZED : cmdShow);
        // 全画面で終えた窓は、出した後に全画面にする（8d。スワップチェーンは、Application がこの後に、全画面の大きさで作る）
        if (desc.m_isFullscreen) {
            SetFullscreen(true);
        }
        return true;
    }

    void Window::Finalize() {
        if (m_handle != nullptr) {
            // カーソルを隠したまま・留めたまま窓を消さない
            m_isMouseLockRequested = false;
            UpdateMouseLock();
            ::DestroyWindow(m_handle);
            m_handle = nullptr;
        }
        if (m_instance != nullptr) {
            ::UnregisterClassW(kWindowClassName, m_instance);
            m_instance = nullptr;
        }
    }

    bool Window::ProcessMessages() {
        MSG message{};
        while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) {
                m_isQuitRequested = true;
            }
            ::TranslateMessage(&message);
            ::DispatchMessageW(&message);
        }
        return !m_isQuitRequested;
    }

    Window::WaitResult Window::WaitForObjectOrMessages(void* handle, std::uint32_t timeoutMilliseconds) const {
        if (handle == nullptr) {
            return WaitResult::Failed;
        }
        // MWMO_INPUTAVAILABLE: 前に Peek して残っているメッセージでも、すぐ戻る（来ていたのに待ち続けて窓が固まらないように）
        const DWORD result = ::MsgWaitForMultipleObjectsEx(1, &handle, timeoutMilliseconds, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (result == WAIT_OBJECT_0) {
            return WaitResult::Signaled;
        }
        if (result == WAIT_OBJECT_0 + 1) {
            return WaitResult::Message;
        }
        if (result == WAIT_TIMEOUT) {
            return WaitResult::Timeout;
        }
        return WaitResult::Failed;
    }

    bool Window::IsMinimized() const { return m_handle != nullptr && ::IsIconic(m_handle) != FALSE; }

    void Window::SetMouseLocked(bool isLocked) {
        m_isMouseLockRequested = isLocked;
        UpdateMouseLock();
    }

    void Window::SetMouseLockSuspended(bool isSuspended) {
        if (m_isMouseLockSuspended == isSuspended) {
            return;
        }
        m_isMouseLockSuspended = isSuspended;
        UpdateMouseLock();
    }

    void Window::UpdateMouseLock() {
        if (m_handle == nullptr) {
            return;
        }
        const bool shouldLock = ShouldLockMouse({ .m_isRequested = m_isMouseLockRequested,
            .m_isSuspended = m_isMouseLockSuspended,
            .m_hasFocus = ::GetFocus() == m_handle,
            .m_isMinimized = ::IsIconic(m_handle) != FALSE });
        if (shouldLock != m_isMouseLocked) {
            RAWINPUTDEVICE device{};
            device.usUsagePage = kHidUsagePageGeneric;
            device.usUsage = kHidUsageMouse;
            device.dwFlags = shouldLock ? 0 : RIDEV_REMOVE;
            device.hwndTarget = shouldLock ? m_handle : nullptr; // 外すときは nullptr にする決まり
            const bool isRegistered = ::RegisterRawInputDevices(&device, 1, sizeof(device)) != FALSE;
            if (shouldLock && !isRegistered) {
                if (!m_hasReportedMouseLockFailure) {
                    m_hasReportedMouseLockFailure = true;
                    ENGINE_LOG_WARN(std::format("RegisterRawInputDevices failed (error {}), so the mouse is not locked (this is reported once).", ::GetLastError()));
                }
                return;
            }
            if (shouldLock) {
                ::ShowCursor(FALSE);
            }
            else {
                ::ClipCursor(nullptr);
                ::ShowCursor(TRUE);
            }
            m_isMouseLocked = shouldLock;
            if (m_input != nullptr) {
                m_input->SetMouseRelative(shouldLock);
            }
        }
        if (m_isMouseLocked) {
            // 留める場所は、クライアント領域の真ん中の 1 画素（窓が動くと変わるので毎回求める）
            RECT client{};
            if (::GetClientRect(m_handle, &client) != FALSE) {
                POINT center{ (client.left + client.right) / 2, (client.top + client.bottom) / 2 };
                if (::ClientToScreen(m_handle, &center) != FALSE) {
                    const RECT clip{ center.x, center.y, center.x + 1, center.y + 1 };
                    ::ClipCursor(&clip);
                }
            }
        }
    }

    void Window::HandleRawMouseInput(std::intptr_t lParam) {
        if (!m_isMouseLocked || m_input == nullptr) {
            return;
        }
        RAWINPUT raw{};
        UINT size = sizeof(raw);
        if (::GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, &raw, &size, sizeof(RAWINPUTHEADER)) == static_cast<UINT>(-1)) {
            return;
        }
        if (raw.header.dwType == RIM_TYPEMOUSE && (raw.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE) == 0) {
            m_input->AddRelativeMouseDelta(Vector2(static_cast<float>(raw.data.mouse.lLastX), static_cast<float>(raw.data.mouse.lLastY)));
        }
    }

    bool Window::TryTakeDpiChange(float& outScale) {
        if (!m_isDpiChangePending) {
            return false;
        }
        m_isDpiChangePending = false;
        outScale = GetDpiScale();
        return true;
    }

    unsigned int Window::GetRefreshRate() {
        if (!m_isRefreshRateDirty || m_handle == nullptr) {
            return m_refreshRate;
        }
        m_isRefreshRateDirty = false;
        m_refreshRate = 0;
        MONITORINFOEXW monitorInfo{};
        monitorInfo.cbSize = sizeof(monitorInfo);
        if (::GetMonitorInfoW(::MonitorFromWindow(m_handle, MONITOR_DEFAULTTONEAREST), &monitorInfo) == FALSE) {
            return m_refreshRate;
        }
        DEVMODEW mode{};
        mode.dmSize = sizeof(mode);
        // 0 と 1 は「機器の既定」の印で、値ではない（SystemInfo と同じ）
        if (::EnumDisplaySettingsW(monitorInfo.szDevice, ENUM_CURRENT_SETTINGS, &mode) != FALSE && mode.dmDisplayFrequency > 1) {
            m_refreshRate = mode.dmDisplayFrequency;
        }
        return m_refreshRate;
    }

    bool Window::TryTakePendingResize(int& outWidth, int& outHeight) {
        if (!m_isResizePending) {
            return false;
        }
        m_isResizePending = false;
        outWidth = m_clientWidth;
        outHeight = m_clientHeight;
        return true;
    }

    std::intptr_t __stdcall Window::WindowProc(HWND handle, unsigned int message, std::uintptr_t wParam, std::intptr_t lParam) {
        if (message == WM_NCCREATE) {
            // CreateWindowExW が返る前にもメッセージが来るので、ここでハンドルを覚えておく
            const auto* createStruct = reinterpret_cast<const CREATESTRUCTW*>(lParam);
            auto* creatingWindow = static_cast<Window*>(createStruct->lpCreateParams);
            creatingWindow->m_handle = handle;
            ::SetWindowLongPtrW(handle, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(creatingWindow));
        }
        auto* window = reinterpret_cast<Window*>(::GetWindowLongPtrW(handle, GWLP_USERDATA));
        if (window == nullptr) {
            return ::DefWindowProcW(handle, message, wParam, lParam);
        }
        return window->HandleMessage(message, wParam, lParam);
    }

    void Window::SetInput(Input* input) {
        m_input = input;
        if (m_input != nullptr && m_handle != nullptr) {
            // 窓を出したとき（Initialize の ShowWindow）のフォーカスのメッセージは、つなぐ前に来ているので、今の状態を伝え直す
            m_input->HandleMessage(::GetFocus() == m_handle ? WM_SETFOCUS : WM_KILLFOCUS, 0, 0);
            m_input->SetMouseRelative(m_isMouseLocked);
        }
    }

    std::intptr_t Window::HandleMessage(unsigned int message, std::uintptr_t wParam, std::intptr_t lParam) {
        // Alt+Enter は、全画面の切り替えの頼みにして、ImGui にも Input にも渡さない（ゲームの Enter にならない。8d）。押し続けの繰り返しは頼みにしない。
        // 続く WM_SYSCHAR の '\r'（DefWindowProc に渡すと、鳴る音を出す）と、止めた押しの離し（WM_SYSKEYUP か、Alt を先に離したときの WM_KEYUP）も止める
        // （lParam の bit 29 は Alt を押している印）。Enter を先に押してから Alt を押したときは、押しが Input に届いているので、その繰り返しと離しは止めない
        // （Enter が押されたままにならないように。8d のレビュー）
        constexpr std::intptr_t kAltDownBit = std::intptr_t{ 1 } << 29;
        constexpr std::intptr_t kRepeatBit = std::intptr_t{ 1 } << 30;
        if (m_isAltEnterFullscreenEnabled) {
            if (message == WM_SYSKEYDOWN && wParam == VK_RETURN && (lParam & kAltDownBit) != 0 && ((lParam & kRepeatBit) == 0 || m_isAltEnterKeyHeld)) {
                if ((lParam & kRepeatBit) == 0) {
                    m_isFullscreenTogglePending = true;
                    m_isAltEnterKeyHeld = true;
                }
                return 0;
            }
            if (message == WM_SYSCHAR && wParam == '\r' && (lParam & kAltDownBit) != 0) {
                return 0;
            }
            if ((message == WM_SYSKEYUP || message == WM_KEYUP) && wParam == VK_RETURN && m_isAltEnterKeyHeld) {
                m_isAltEnterKeyHeld = false;
                return 0;
            }
        }
        if (message == WM_KILLFOCUS) {
            m_isAltEnterKeyHeld = false; // フォーカスを失うと離しが来ない（Input も押しを消す）
        }
        // 先に渡す関数が処理済みとしたら、Input にもこのウィンドウの処理にも渡さない
        if (m_onMessage) {
            if (const std::optional<std::intptr_t> result = m_onMessage(message, wParam, lParam)) {
                return *result;
            }
        }
        if (m_input != nullptr) {
            m_input->HandleMessage(message, wParam, lParam);
        }
        UpdateMouseCapture(message, wParam);
        // マウスの固定: 生の動きを渡し、フォーカスと窓の形が変わったら、かけ直すか外す（DefWindowProc にも渡す）
        if (message == WM_INPUT) {
            HandleRawMouseInput(lParam);
        }
        else if (message == WM_SETFOCUS || message == WM_KILLFOCUS || message == WM_SIZE || message == WM_MOVE) {
            UpdateMouseLock();
        }

        switch (message) {
        case WM_SIZE:
            if (wParam != SIZE_MINIMIZED) {
                const int width = LOWORD(lParam);
                const int height = HIWORD(lParam);
                if (width > 0 && height > 0 && (width != m_clientWidth || height != m_clientHeight)) {
                    m_clientWidth = width;
                    m_clientHeight = height;
                    m_isResizePending = true;
                }
                // ふつうの大きさ（最大化でも全画面でもない）なら、設定ファイルに書く大きさとして覚える（8d）
                if (wParam == SIZE_RESTORED && !m_isFullscreen && width > 0 && height > 0) {
                    m_normalClientWidth = width;
                    m_normalClientHeight = height;
                }
            }
            return 0;
        case WM_DPICHANGED: {
            // 窓が別の拡大率の画面へ動いた（Per-Monitor V2 のときだけ来る。8d）。Windows が勧める矩形へ動かす（見た目の大きさを保つ。クライアントの画素は
            // 変わり、WM_SIZE で保留の大きさになる）。拡大率の変化は、Application がフレームの頭で受ける（Debug の ImGui の倍率）
            const UINT dpi = HIWORD(wParam);
            m_dpi = dpi != 0 ? dpi : kDefaultDpi;
            m_isDpiChangePending = true;
            const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
            if (m_isRestoringFromFullscreen) {
                // 全画面から戻している途中に、拡大率の違う画面へ移った。勧める矩形（全画面の大きさを拡大率の比で変えた物）は当てず、SetFullscreen が覚えた位置と
                // 大きさを当て直す（8d のレビュー）
                return 0;
            }
            if (m_isFullscreen) {
                // 全画面の間は、動いた先の画面の矩形いっぱいにする
                MONITORINFO monitor{};
                monitor.cbSize = sizeof(monitor);
                if (::GetMonitorInfoW(::MonitorFromRect(suggested, MONITOR_DEFAULTTONEAREST), &monitor) != FALSE) {
                    const RECT& area = monitor.rcMonitor;
                    ::SetWindowPos(m_handle, nullptr, area.left, area.top, area.right - area.left, area.bottom - area.top, SWP_NOZORDER | SWP_NOACTIVATE);
                    return 0;
                }
            }
            ::SetWindowPos(m_handle, nullptr, suggested->left, suggested->top, suggested->right - suggested->left, suggested->bottom - suggested->top,
                SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_MOVE:
        case WM_DISPLAYCHANGE:
            // 全画面の間に、拡大率の同じ別の画面へ移した（Win + Shift + 矢印）か、画面の解像度が変わったら、窓のある画面いっぱいに埋め直す（8d のレビュー）
            FitFullscreenToMonitor();
            m_isRefreshRateDirty = true; // 別の画面へ動いたか、画面の書き換えの速さが変わったかもしれない
            return ::DefWindowProcW(m_handle, message, wParam, lParam);
        case WM_CLOSE:
            // エディターのある構成では、いつも預かる（終わってよいかは、Application が確かめる）。Release では、すぐ終わる
            if (!m_closeRequest.TryHold()) {
                m_isQuitRequested = true;
            }
            return 0;
        case WM_DESTROY:
            return 0;
        case WM_SYSCOMMAND:
            // SC_KEYMENU（Alt を単独で押して離したとき、Alt + 文字、F10）を DefWindowProc に渡すと、メニューの操作の状態に入り、ループが止まる。
            // Alt + Space（lParam が ' '）のシステムメニューだけ通す（Alt + F4 は SC_CLOSE なので、ここでは止まらない）
            if ((wParam & 0xFFF0) == SC_KEYMENU && lParam != ' ') {
                return 0;
            }
            return ::DefWindowProcW(m_handle, message, wParam, lParam);
        default:
            return ::DefWindowProcW(m_handle, message, wParam, lParam);
        }
    }

    void Window::UpdateMouseCapture(unsigned int message, std::uintptr_t wParam) {
        switch (message) {
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN:
        case WM_XBUTTONDOWN:
            // 窓の外で離したことも届くように、押したらキャプチャする（誰かがキャプチャしていれば何もしない。Debug では ImGui のバックエンドが先に取る）
            if (::GetCapture() == nullptr) {
                ::SetCapture(m_handle);
            }
            break;
        case WM_LBUTTONUP:
        case WM_RBUTTONUP:
        case WM_MBUTTONUP:
        case WM_XBUTTONUP:
            // L、R、M、X のボタンが全部離れたら（wParam は離した後に押されているボタンの印）、自分のキャプチャを返す
            if ((wParam & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON | MK_XBUTTON1 | MK_XBUTTON2)) == 0 && ::GetCapture() == m_handle) {
                ::ReleaseCapture();
            }
            break;
        default:
            break;
        }
    }
    bool Window::IsMaximized() const { return m_handle != nullptr && ::IsZoomed(m_handle) != FALSE; }

    bool Window::IsMaximizedOutsideFullscreen() const {
        if (m_isFullscreen) {
            return m_wasMaximizedBeforeFullscreen;
        }
        if (m_handle == nullptr) {
            return false;
        }
        // 最小化の間は、戻すと最大化になるか（最大化から最小化した窓は、IsZoomed が false になる。最小化のまま閉じても、最大化を書き残す。レビュー）
        if (::IsIconic(m_handle) != FALSE) {
            WINDOWPLACEMENT placement{};
            placement.length = sizeof(placement);
            return ::GetWindowPlacement(m_handle, &placement) != FALSE && (placement.flags & WPF_RESTORETOMAXIMIZED) != 0;
        }
        return IsMaximized();
    }

    void Window::SetImeEnabled(bool isEnabled) {
        if (m_handle == nullptr || m_isImeEnabled == isEnabled) {
            return;
        }
        // 外すときは、この窓に結び付いた入力の文脈を外す（文脈 nullptr と旗 0）。戻すときは、既定の文脈に結び付け直す（IACE_DEFAULT）
        if (::ImmAssociateContextEx(m_handle, nullptr, isEnabled ? IACE_DEFAULT : 0) == FALSE) {
            // 字の入力の欄では、カーソルが動くたびに呼ばれるので、Warn は 1 回だけにする
            if (!m_hasReportedImeFailure) {
                m_hasReportedImeFailure = true;
                ENGINE_LOG_WARN(std::format("ImmAssociateContextEx failed, so the IME stays {} for the window (this is reported only once).",
                    m_isImeEnabled ? "enabled" : "disabled"));
            }
            return;
        }
        m_isImeEnabled = isEnabled;
    }

    bool Window::TryGetMonitorSize(int& outWidth, int& outHeight) const {
        if (m_handle == nullptr) {
            return false;
        }
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        if (::GetMonitorInfoW(::MonitorFromWindow(m_handle, MONITOR_DEFAULTTONEAREST), &monitor) == FALSE) {
            return false;
        }
        outWidth = monitor.rcMonitor.right - monitor.rcMonitor.left;
        outHeight = monitor.rcMonitor.bottom - monitor.rcMonitor.top;
        return true;
    }

    bool Window::TryTakeFullscreenToggle() {
        if (!m_isFullscreenTogglePending) {
            return false;
        }
        m_isFullscreenTogglePending = false;
        return true;
    }

    void Window::SetFullscreen(bool isFullscreen) {
        if (m_handle == nullptr || isFullscreen == m_isFullscreen) {
            return;
        }
        if (isFullscreen) {
            // 入る前の形と位置（最大化していたかも）を覚えて、枠の印を外し、窓のある画面の矩形いっぱいにする（枠なしの最大化。DXGI の排他の全画面は使わない。
            // FLIP_DISCARD の枠なしの窓は、Windows の全画面の最適化が効く）。重なりの順は変えず、前面にも出さない
            WINDOWPLACEMENT placement{};
            placement.length = sizeof(placement);
            MONITORINFO monitor{};
            monitor.cbSize = sizeof(monitor);
            if (::GetWindowPlacement(m_handle, &placement) == FALSE || ::GetMonitorInfoW(::MonitorFromWindow(m_handle, MONITOR_DEFAULTTONEAREST), &monitor) == FALSE) {
                ENGINE_LOG_WARN("failed: GetWindowPlacement or GetMonitorInfoW. The window stays as it is.");
                return;
            }
            m_styleBeforeFullscreen = ::GetWindowLongPtrW(m_handle, GWL_STYLE);
            // 最大化していたか（最大化から最小化した窓は、戻すと最大化になる印で見る。レビュー）
            m_wasMaximizedBeforeFullscreen =
                placement.showCmd == SW_SHOWMAXIMIZED || (placement.showCmd == SW_SHOWMINIMIZED && (placement.flags & WPF_RESTORETOMAXIMIZED) != 0);
            m_normalRectBeforeFullscreen[0] = placement.rcNormalPosition.left;
            m_normalRectBeforeFullscreen[1] = placement.rcNormalPosition.top;
            m_normalRectBeforeFullscreen[2] = placement.rcNormalPosition.right;
            m_normalRectBeforeFullscreen[3] = placement.rcNormalPosition.bottom;
            // 印を先に立てる（下の SetWindowPos の WM_SIZE で、全画面の大きさを、ふつうの大きさとして覚えないように）
            m_isFullscreen = true;
            // 最大化の印（WS_MAXIMIZE）も外す（残すと、全画面の間も最大化のままとみなされ、戻すときの SW_SHOWMAXIMIZED が何もせず、画面の矩形のまま
            // 枠が付く。レビュー）
            ::SetWindowLongPtrW(m_handle, GWL_STYLE, m_styleBeforeFullscreen & ~static_cast<LONG_PTR>(WS_OVERLAPPEDWINDOW | WS_MAXIMIZE));
            const RECT& area = monitor.rcMonitor;
            ::SetWindowPos(m_handle, nullptr, area.left, area.top, area.right - area.left, area.bottom - area.top,
                SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
            return;
        }
        // 覚えた形と位置に戻す（最大化していたら最大化。ふつうなら前面に出さずに戻す）。最大化の印は外した形で戻し、SetWindowPlacement に本当に最大化させる
        // （作業領域の矩形と、最大化の印は Windows が決める。レビュー）
        m_isFullscreen = false;
        ::SetWindowLongPtrW(m_handle, GWL_STYLE, static_cast<LONG_PTR>(m_styleBeforeFullscreen) & ~static_cast<LONG_PTR>(WS_MAXIMIZE));
        WINDOWPLACEMENT placement{};
        placement.length = sizeof(placement);
        placement.showCmd = m_wasMaximizedBeforeFullscreen ? SW_SHOWMAXIMIZED : SW_SHOWNOACTIVATE;
        placement.ptMinPosition = POINT{ -1, -1 };
        placement.ptMaxPosition = POINT{ -1, -1 };
        placement.rcNormalPosition = RECT{ m_normalRectBeforeFullscreen[0], m_normalRectBeforeFullscreen[1], m_normalRectBeforeFullscreen[2], m_normalRectBeforeFullscreen[3] };
        // 戻す途中に拡大率の違う画面へ移ると、Windows は先の DPI で矩形を求めることがあるので、DPI が変わったら同じ位置と大きさをもう 1 回当てる（8d のレビュー）
        const unsigned int dpiBeforeRestore = m_dpi;
        m_isRestoringFromFullscreen = true;
        ::SetWindowPlacement(m_handle, &placement);
        if (m_dpi != dpiBeforeRestore) {
            ::SetWindowPlacement(m_handle, &placement);
        }
        m_isRestoringFromFullscreen = false;
        ::SetWindowPos(m_handle, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    }

    void Window::FitFullscreenToMonitor() {
        if (!m_isFullscreen || m_handle == nullptr) {
            return;
        }
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        RECT current{};
        if (::GetMonitorInfoW(::MonitorFromWindow(m_handle, MONITOR_DEFAULTTONEAREST), &monitor) == FALSE || ::GetWindowRect(m_handle, &current) == FALSE) {
            return;
        }
        // 同じなら何もしない（埋め直した後の WM_MOVE で回り続けない）
        const RECT& area = monitor.rcMonitor;
        if (::EqualRect(&current, &area) != FALSE) {
            return;
        }
        ::SetWindowPos(m_handle, nullptr, area.left, area.top, area.right - area.left, area.bottom - area.top, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    }

    void Window::FitToWorkArea() {
        if (m_handle == nullptr) {
            return;
        }
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        RECT current{};
        if (::GetMonitorInfoW(::MonitorFromWindow(m_handle, MONITOR_DEFAULTTONEAREST), &monitor) == FALSE || ::GetWindowRect(m_handle, &current) == FALSE) {
            return;
        }
        const RECT& area = monitor.rcWork;
        const int areaWidth = area.right - area.left;
        const int areaHeight = area.bottom - area.top;
        int width = current.right - current.left;
        int height = current.bottom - current.top;
        if (width > areaWidth || height > areaHeight) {
            // 外枠の厚み（クライアントが 0 × 0 のときの外枠）を窓の DPI で求め、作業領域から引いた大きさを、クライアントの上限にする
            const DWORD style = static_cast<DWORD>(::GetWindowLongPtrW(m_handle, GWL_STYLE));
            const DWORD exStyle = static_cast<DWORD>(::GetWindowLongPtrW(m_handle, GWL_EXSTYLE));
            RECT frame{ 0, 0, 0, 0 };
            ::AdjustWindowRectExForDpi(&frame, style, FALSE, exStyle, m_dpi);
            const int frameWidth = frame.right - frame.left;
            const int frameHeight = frame.bottom - frame.top;
            const int clientWidth = std::max(1, std::min(m_clientWidth, areaWidth - frameWidth));
            const int clientHeight = std::max(1, std::min(m_clientHeight, areaHeight - frameHeight));
            ENGINE_LOG_INFO(std::format("The window client size {} x {} does not fit the work area of the display ({} x {}). It is reduced to {} x {}.", m_clientWidth, m_clientHeight,
                areaWidth, areaHeight, clientWidth, clientHeight));
            width = clientWidth + frameWidth;
            height = clientHeight + frameHeight;
        }
        // 外枠が作業領域に収まる所へ寄せる（作業領域より大きいままなら、作業領域の左上）
        const int left = std::clamp(static_cast<int>(current.left), static_cast<int>(area.left), std::max(static_cast<int>(area.left), static_cast<int>(area.right) - width));
        const int top = std::clamp(static_cast<int>(current.top), static_cast<int>(area.top), std::max(static_cast<int>(area.top), static_cast<int>(area.bottom) - height));
        if (left != current.left || top != current.top || width != current.right - current.left || height != current.bottom - current.top) {
            ::SetWindowPos(m_handle, nullptr, left, top, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }

    bool Window::SetClientSize(int width, int height) {
        if (m_handle == nullptr || width <= 0 || height <= 0 || m_isFullscreen || ::IsZoomed(m_handle) != FALSE || ::IsIconic(m_handle) != FALSE) {
            return false;
        }
        // 外枠は、窓のある画面の DPI で求める（クライアント領域がちょうどその画素になる）
        const DWORD style = static_cast<DWORD>(::GetWindowLongPtrW(m_handle, GWL_STYLE));
        const DWORD exStyle = static_cast<DWORD>(::GetWindowLongPtrW(m_handle, GWL_EXSTYLE));
        RECT rect{ 0, 0, width, height };
        ::AdjustWindowRectExForDpi(&rect, style, FALSE, exStyle, m_dpi);
        return ::SetWindowPos(m_handle, nullptr, 0, 0, rect.right - rect.left, rect.bottom - rect.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != FALSE;
    }
} // namespace Engine
