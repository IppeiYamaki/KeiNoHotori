#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>

// <Windows.h> をヘッダに広げないため、ハンドルの型だけを前方宣言する（<Windows.h> の定義と同じ形）
struct HWND__;
struct HINSTANCE__;
using HWND = HWND__*;
using HINSTANCE = HINSTANCE__*;

namespace Engine {
    class Input;

    /// @brief プロセスを Per-Monitor V2 の DPI に対応させる（窓を作る前に 1 回。8d）。窓の大きさとスワップチェーンは物理の画素になり、100 % より大きい画面でも
    ///        Windows が絵を引き伸ばさない（ぼけない）。窓が別の拡大率の画面へ動くと、WM_DPICHANGED が来る（Window が受ける）。
    /// @return 対応したら true（もう Per-Monitor V2 になっているときも true）。古い Windows や、別の形がもう決まっているときは false（DPI を知らないプロセスのまま）
    [[nodiscard]] bool TryEnablePerMonitorDpiAwareness();

    /// @brief 窓を閉じる頼み（×、Alt+F4 の WM_CLOSE）を、すぐ終わりにするか、預かるか。
    ///        エディターのある構成（ENGINE_DEBUG_TOOLS）は、作った時からいつも預かる。終わってよいかは、Application が 1 か所で確かめる
    ///        （前のフレームの答えで決めると、確かめた後の変更を見落として閉じる）。Release は預からず、すぐ終わる。
    class CloseRequest final {
    public:
        /// @brief 閉じる頼みを預かる（何回来ても 1 つ）。
        /// @return 預かったら true。false なら、呼んだ側がすぐ終わりにする（Release）
        [[nodiscard]] bool TryHold() {
#if ENGINE_DEBUG_TOOLS
            m_isRequested = true;
            return true;
#else
            return false;
#endif
        }

        /// @brief 預かった頼みを受け取る（前の受け取りから頼みがあれば true）。
        [[nodiscard]] bool TryTake() { return std::exchange(m_isRequested, false); }

    private:
        bool m_isRequested = false;
    };

    /// @brief ウィンドウを作るときの設定。
    struct WindowDesc {
        std::wstring m_title = L"DirectX12_Framework";
        int m_clientWidth = 1280;
        int m_clientHeight = 720;
        bool m_isResizable = true;
        bool m_isAltEnterFullscreenEnabled = true; ///< Alt+Enter で全画面を切り替えるか（8d。Window がメッセージの一番先で受け、ImGui と Input に渡さない。
                                                   ///< false なら、今までどおり Alt+Enter を Input に渡す）
        bool m_isMaximized = false;                ///< 最大化で出すか（8d。Initialize の cmdShow が既定の形（SW_SHOWNORMAL か SW_SHOWDEFAULT）のときだけ。Application が settings.json の値で上書きし、ApplicationSettings の値は初回の既定）
        bool m_isFullscreen = false;               ///< 全画面（枠なしの最大化）で出すか（8d。Application が settings.json の値で上書きし、ApplicationSettings の値は初回の既定）
    };

    /// @brief Win32 のウィンドウ。生成、メッセージの処理、リサイズとクローズの通知を行う。
    /// @note  D3D を知らない。描画しない。デバッグ用の画面（ImGui）も知らない（メッセージは SetOnMessage の口で渡す）。
    ///        マウスのボタンを押したら（誰もキャプチャしていなければ）SetCapture し、ボタンが全部離れたら（自分がキャプチャしていれば）ReleaseCapture する
    ///        （窓の外で離したことも Input に届くように。ImGui のバックエンドと同じ決まりなので、Debug でぶつからない）。
    ///        WM_SYSCOMMAND の SC_KEYMENU（Alt を単独で押して離したとき、Alt + 文字、F10）は止める（DefWindowProc に渡すと、
    ///        メニューの操作の状態に入り、ループが止まるため）。Alt + Space のシステムメニューと Alt + F4 は残す。
    ///        DPI（8d）: プロセスが Per-Monitor V2 のとき、作った窓の DPI で外枠を求め直し、クライアント領域をちょうど WindowDesc の画素にする
    ///        （窓の大きさは物理の画素）。窓が別の拡大率の画面へ動いたら（WM_DPICHANGED）、Windows が勧める矩形へ動かし（見た目の大きさを保つ。
    ///        クライアントの画素は変わり、WM_SIZE の保留の大きさになる）、拡大率の変化を TryTakeDpiChange で渡す。
    ///        全画面（8d）: 枠なしの最大化（窓の形から枠の印を外し、窓のある画面の矩形いっぱいにする。DXGI の排他の全画面は使わない）。戻すときは、入る前の窓の形と
    ///        位置（最大化していたかも）に戻す。重なりの順は変えず、前面にも出さない（全画面にする操作は前面の窓で起きるので、そのまま前にある）。
    ///        Alt+Enter（8d）: WindowDesc::m_isAltEnterFullscreenEnabled のとき、WM_SYSKEYDOWN の Enter（Alt の印あり）を、メッセージの一番先で
    ///        全画面の切り替えの頼みにし（TryTakeFullscreenToggle）、ImGui と Input には渡さない（ゲームの Enter にならない。続く WM_SYSCHAR の '\r' と、
    ///        離したときの WM_SYSKEYUP も止める）。
    class Window final {
    public:
        /// @brief メッセージを、Input とこのウィンドウより先に受け取る関数。
        ///        値を返したら、そのメッセージは処理済みとし、その値をウィンドウプロシージャの戻り値にする。std::nullopt ならいつもどおり処理する。
        using MessageCallback = std::function<std::optional<std::intptr_t>(unsigned int message, std::uintptr_t wParam, std::intptr_t lParam)>;

        Window() = default;
        ~Window();
        Window(const Window&) = delete;
        Window& operator=(const Window&) = delete;

        /// @brief ウィンドウを作って表示する。
        /// @return 成功したら true
        [[nodiscard]] bool Initialize(HINSTANCE instance, const WindowDesc& desc, int cmdShow);

        /// @brief ウィンドウを破棄する。何度呼んでもよい。
        void Finalize();

        /// @brief キーボードとマウスのメッセージを渡す先を設定する（借用。Application が所有する）。
        /// @param input 渡す先（nullptr で外す）。ウィンドウがあれば、今フォーカスを持っているかを WM_SETFOCUS か WM_KILLFOCUS で伝える
        ///              （つなぐ前に来たフォーカスのメッセージは届いていないため。Input は、フォーカスの無い窓ではパッドを読まない）
        void SetInput(Input* input);

        /// @brief メッセージを、Input とこのウィンドウより先に渡す関数を設定する（1 つだけ。デバッグ用の画面が使う）。
        /// @param callback 渡す関数（nullptr で外す）。呼ぶ先の寿命が先に終わるときは、終わる前に外す
        ///                 （ウィンドウを壊すとき（Finalize の DestroyWindow）にもメッセージが来るため）
        void SetOnMessage(MessageCallback callback) { m_onMessage = std::move(callback); }

        /// @brief たまっているメッセージをすべて処理する。
        /// @return 終了が要求されたら false
        bool ProcessMessages();

        /// @brief WaitForObjectOrMessages の結果。
        enum class WaitResult : std::uint8_t {
            Signaled, ///< 合図が来た
            Message,  ///< 窓のメッセージが来た（合図はまだ）
            Timeout,  ///< 上限の時間が過ぎた
            Failed,   ///< 待てなかった（HANDLE が誤りなど）
        };

        /// @brief 合図（handle）か、この窓のスレッドのメッセージのどちらかが来るまで待つ（MsgWaitForMultipleObjectsEx。入力から表示までの遅れを抑える
        ///        DXGI のフレーム待機で、待っている間も窓を固めないため。Backlog 14）。メッセージは取り出さない（呼ぶ側が ProcessMessages で処理する）。
        [[nodiscard]] WaitResult WaitForObjectOrMessages(void* handle, std::uint32_t timeoutMilliseconds) const; ///< handle は HANDLE（このヘッダーは Windows.h を読まないので void*）

        /// @brief 最小化しているか（IsIconic）。
        [[nodiscard]] bool IsMinimized() const;

        /// @brief 前回から大きさが変わっていれば、新しいクライアント領域の大きさを受け取る。
        /// @return 変わっていたら true
        bool TryTakePendingResize(int& outWidth, int& outHeight);

        [[nodiscard]] HWND GetNativeHandle() const { return m_handle; }
        [[nodiscard]] int GetClientWidth() const { return m_clientWidth; }
        [[nodiscard]] int GetClientHeight() const { return m_clientHeight; }

        /// @brief 最大化しているか（設定ファイルに書く窓の大きさを、最大化の大きさにしないため。8b）。
        [[nodiscard]] bool IsMaximized() const;

        /// @brief 拡大率 100 % の DPI。
        static constexpr unsigned int kDefaultDpi = 96;

        /// @brief 窓のある画面の DPI（8d。DPI を知らないプロセスでは、いつも 96）。
        [[nodiscard]] unsigned int GetDpi() const { return m_dpi; }

        /// @brief 窓のある画面の拡大率（DPI / 96。100 % なら 1。8d）。
        [[nodiscard]] float GetDpiScale() const { return static_cast<float>(m_dpi) / static_cast<float>(kDefaultDpi); }

        /// @brief 窓のある画面の書き換えの速さ（Hz。EnumDisplaySettingsW の今の値）。窓が動いたとき（WM_MOVE）と画面の設定が変わったとき（WM_DISPLAYCHANGE）だけ
        ///        読み直し、ほかは前の値を返す。取れなければ 0（使う側が 60 Hz とみなす）。
        [[nodiscard]] unsigned int GetRefreshRate();

        /// @brief 窓が別の拡大率の画面へ動いていれば（WM_DPICHANGED）、新しい拡大率を受け取る（8d）。
        /// @return 変わっていたら true（変わるたびに 1 回だけ）
        bool TryTakeDpiChange(float& outScale);

        /// @brief 全画面（枠なしの最大化）にするか戻す（8d）。全画面にするときは、窓の形と位置（最大化していたかも）を覚え、枠の印を外して、窓のある画面の
        ///        矩形いっぱいにする。戻すときは、覚えた形と位置に戻す。大きさが変わると、WM_SIZE の保留の大きさになる。同じ状態なら何もしない。
        void SetFullscreen(bool isFullscreen);

        /// @brief 全画面か（8d）。
        [[nodiscard]] bool IsFullscreen() const { return m_isFullscreen; }

        /// @brief Alt+Enter が押されていれば（前の取り出しから）、全画面の切り替えの頼みを受け取る（8d）。
        /// @return 押されていたら true（何回押されても 1 回）
        bool TryTakeFullscreenToggle();

        /// @brief 預かった閉じる頼みを受け取る（前の取り出しから閉じる頼みがあれば true。何回来ても 1 回）。
        ///        エディターのある構成は、最初のフレームからいつも預かる（CloseRequest）。Application が毎フレーム 1 か所で受け取り、
        ///        保存していない変更が無く、フレームの終わりまで変わらなければ、そのフレームで終わる。あれば確かめの窓を出す。Release ではいつも false（頼みが来たら、すぐ終わる）。
        bool TryTakeCloseRequest() { return m_closeRequest.TryTake(); }

        /// @brief クライアント領域を width × height の画素にする（窓のある画面の DPI の外枠で求める。8d）。全画面と最大化と最小化の間は何もしない。
        /// @return 変えたら true（位置は変えない）
        bool SetClientSize(int width, int height);

        /// @brief ふつうの大きさ（最大化・全画面・最小化でないとき）の、最後のクライアント領域の画素（設定ファイルに書く大きさ。8d）。
        [[nodiscard]] int GetNormalClientWidth() const { return m_normalClientWidth; }
        [[nodiscard]] int GetNormalClientHeight() const { return m_normalClientHeight; }

        /// @brief 全画面でないときの形が最大化か（全画面の間は、入る前に最大化していたか。設定ファイルに書く値。8d）。
        [[nodiscard]] bool IsMaximizedOutsideFullscreen() const;

        /// @brief 窓のある画面の大きさ（画素。8d。Debug の「画面」の見出しが出す）。
        /// @return 取れたら true
        bool TryGetMonitorSize(int& outWidth, int& outHeight) const;

        /// @brief この窓に IME（日本語入力など）を結び付けるか外すか（9e4b）。外すと、日本語入力が on のままでも、キーはそのまま WM_KEYDOWN で届き
        ///        （IME に取られて VK_PROCESSKEY にならない）、変換の窓も出ない。Initialize で外す（ゲームの操作のキーを IME に取られないため）。
        ///        字を入れる間（Debug の ImGui の字の入力の欄など）だけ結び付ける。同じ状態なら何もしない。窓が無ければ何もしない。
        /// @note  外すときに変換の途中の字は消える。結び付け直すと、日本語入力の on と off は、外す前の状態に戻る。
        void SetImeEnabled(bool isEnabled);

        /// @brief IME を結び付けているか（9e4b。Debug の「入力」の見出しが出す）。
        [[nodiscard]] bool IsImeEnabled() const { return m_isImeEnabled; }

        /// @brief 一人称の視点のために、マウスを固定するかを頼む（カーソルを隠して窓の真ん中に留め、Input::GetMouseDelta を生の動きにする）。
        /// @param isLocked 固定するなら true
        /// @note  フォーカスを失う、最小化する、SetMouseLockSuspended の間は外れ、戻ると自動でかけ直す。頼みは、下ろすまで残る
        ///        （Scene を離れるときに false にする）。リモート デスクトップなど絶対座標だけを送る機器では、固定の間の動きは 0 になる。
        void SetMouseLocked(bool isLocked);

        /// @brief マウスの固定を一時的に外すか（Debug の道具を触る間。Application が毎フレーム決める）。
        /// @param isSuspended 外すなら true
        void SetMouseLockSuspended(bool isSuspended);

        /// @brief 今マウスを固定しているか（頼んでいても、外れている間は false）。
        [[nodiscard]] bool IsMouseLocked() const { return m_isMouseLocked; }

    private:
        /// @brief Win32 のウィンドウプロシージャ。インスタンスの HandleMessage へ渡す。
        static std::intptr_t __stdcall WindowProc(HWND handle, unsigned int message, std::uintptr_t wParam, std::intptr_t lParam);

        /// @brief このウィンドウに来たメッセージを処理する。
        std::intptr_t HandleMessage(unsigned int message, std::uintptr_t wParam, std::intptr_t lParam);

        /// @brief マウスのボタンを押したら SetCapture し、全部離れたら ReleaseCapture する（ボタンのメッセージでなければ何もしない）。
        /// @param message Windows のメッセージ（UINT）
        /// @param wParam  メッセージの引数（WPARAM。離したときは、離した後に押されているボタンの印）
        void UpdateMouseCapture(unsigned int message, std::uintptr_t wParam);

        /// @brief 頼みと窓の状態からマウスの固定をかける・外す。固定の間は、留める場所を窓の今の真ん中にする。
        void UpdateMouseLock();

        /// @brief WM_INPUT の生のマウスの動きを Input に渡す（固定の間だけ）。
        /// @param lParam WM_INPUT の引数（HRAWINPUT）
        void HandleRawMouseInput(std::intptr_t lParam);

        /// @brief 全画面の間に、窓の矩形が窓のある画面の矩形と違っていれば、その画面いっぱいに埋め直す（拡大率の同じ別の画面へ移したとき、画面の解像度が
        ///        変わったとき。8d のレビュー）。全画面でなければ何もしない。
        void FitFullscreenToMonitor();

        /// @brief 外枠が、窓のある画面の作業領域（タスクバーを除いた所）に収まらなければ、クライアント領域を縮め（Info を 1 行）、はみ出していれば中へ動かす
        ///        （Initialize の、出す前。settings.json の大きさが、前に使った大きい画面の物のとき。8 の段の書き残し）。縮めた大きさは WM_SIZE でふつうの大きさになる。
        void FitToWorkArea();

        HINSTANCE m_instance = nullptr;
        HWND m_handle = nullptr;
        Input* m_input = nullptr;    ///< 借用。Application が所有する
        MessageCallback m_onMessage; ///< Input より先にメッセージを渡す関数（無ければ空）
        int m_clientWidth = 0;
        int m_clientHeight = 0;
        bool m_isQuitRequested = false;
        CloseRequest m_closeRequest; ///< 窓を閉じる頼み（×、Alt+F4）。預かった物は TryTakeCloseRequest で取る
        bool m_isResizePending = false;
        unsigned int m_dpi = kDefaultDpi;                  ///< 窓のある画面の DPI（作ったときと WM_DPICHANGED で決める。8d）
        unsigned int m_refreshRate = 0;                    ///< 窓のある画面の書き換えの速さ（Hz。GetRefreshRate が読む。0 は取れない）
        bool m_isRefreshRateDirty = true;                  ///< 書き換えの速さを読み直すか（WM_MOVE と WM_DISPLAYCHANGE で立てる）
        bool m_isDpiChangePending = false;                 ///< WM_DPICHANGED の後、TryTakeDpiChange でまだ受け取っていない（8d）
        bool m_isAltEnterFullscreenEnabled = true;         ///< Alt+Enter を全画面の切り替えの頼みにするか（WindowDesc。8d）
        bool m_isFullscreenTogglePending = false;          ///< Alt+Enter の後、TryTakeFullscreenToggle でまだ受け取っていない（8d）
        bool m_isAltEnterKeyHeld = false;                  ///< 止めた Alt+Enter の Enter を押している（その離しも止める。8d のレビュー）
        bool m_isRestoringFromFullscreen = false;          ///< 全画面から戻している（その間の WM_DPICHANGED の勧める矩形は当てない。8d のレビュー）
        bool m_isFullscreen = false;                       ///< 全画面か（8d）
        bool m_wasMaximizedBeforeFullscreen = false;       ///< 全画面に入る前に最大化していたか（8d）
        std::intptr_t m_styleBeforeFullscreen = 0;         ///< 全画面に入る前の窓の形（GWL_STYLE。8d）
        std::array<int, 4> m_normalRectBeforeFullscreen{}; ///< 全画面に入る前のふつうの位置（WINDOWPLACEMENT の rcNormalPosition の左、上、右、下。8d）
        int m_normalClientWidth = 0;                       ///< ふつうの大きさの、最後のクライアント領域の幅（8d）
        int m_normalClientHeight = 0;                      ///< ふつうの大きさの、最後のクライアント領域の高さ（8d）
        bool m_hasReportedImeFailure = false;              ///< ImmAssociateContextEx の失敗の Warn を出したか（1 回だけ出す）
        bool m_isMouseLockRequested = false;               ///< ゲームが固定を頼んでいるか（SetMouseLocked）
        bool m_isMouseLockSuspended = false;               ///< Engine が一時的に外しているか（SetMouseLockSuspended）
        bool m_isMouseLocked = false;                      ///< 今固定しているか（カーソルを隠し、生の入力を受けている）
        bool m_hasReportedMouseLockFailure = false;        ///< 生の入力の登録の失敗の Warn を出したか（1 回だけ出す）
        bool m_isImeEnabled = true;                        ///< IME を結び付けているか（作った窓は既定の文脈に結び付いている。Initialize で外す。9e4b）
    };
} // namespace Engine
