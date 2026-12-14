#pragma once

#if ENGINE_DEBUG_TOOLS

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Engine/DebugTools/DebugLayouts.h"
#include "Engine/DebugTools/EditorMenu.h"
#include "Engine/Utility/DebugLanguage.h"

struct ImGuiStyle; // ImGui の型はヘッダに出さない（前方宣言だけ。元の style を .cpp で持つ。8d）
struct ImGuiContext;
struct ImGuiViewport;
struct ImGuiPlatformImeData;

namespace Engine {
    class GraphicsDevice;
    class Window;

    /// @brief ImGui（Dear ImGui 1.92.9b-docking）の土台。コンテキスト、Win32 と DX12 のバックエンド、フレームの始まり、ドッキングを受け持つ。
    ///        デバッグ表示の言語とフォント（メイリオ）、言語の切り替えの部品も受け持つ。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。ImGui と D3D12 の型はヘッダに出さない。
    ///        ImGui のフレームは NewFrame で始め、ImGuiPass（AddStandardDebugRenderPasses が最後に足す）が閉じて描く。NewFrame を呼んだフレームは、
    ///        RenderSystem::Draw まで進める（描けずに閉じなかったフレームは、次の NewFrame が閉じて Warn を出す。閉じないまま次の NewFrame を呼ぶと、
    ///        ImGui が assert で止まるため）。
    ///        DX12 のバックエンドは、字のアトラスなどのテクスチャの SRV の枡を、GraphicsDevice のシェーダーから見えるヒープ（GpuDescriptorHeap）から
    ///        借りる（ImGui_ImplDX12_InitInfo の SrvDescriptorAllocFn / FreeFn）。返す枡は GraphicsDevice::FreeDescriptorLater で、GPU が使い終わってから
    ///        戻す。バックエンドの Shutdown は資源を即座に手放すので、Finalize は GPU を全部待ってから呼ぶ（RenderSystem と GraphicsDevice より先に終える。
    ///        デバイスが落ちた後は呼ばずに捨てる）。
    ///        ドッキングを使う（メインの画面に dockspace を置く。8c-1 から真ん中は素通しにせず、Game の窓（最後の的）を置く）。窓を持つ物が場所の種類を
    ///        RegisterDefaultDock で登録し、登録した窓の設定が imgui.ini に 1 つも無い起動（初めての起動）で一度だけと、RequestLayout と
    ///        RequestLayoutRebuild の次のフレームに、選んでいる配置（DebugLayout。既定と 4 列。9l）を作り直す。選んだ配置の名前は
    ///        [FW12Editor][Layout] の Name= に残し、起動では imgui.ini の配置をそのまま使う（手で直した配置が残る）。設定の無い窓が一部だけの起動（後の版で窓を足したとき）は、今の配置を
    ///        残して、足した窓だけを入れる（同じ場所に登録してある窓が覚えているドックの節へ、タブとして。その節が無ければ浮かせる。同じ場所の窓の設定が 1 つも
    ///        無ければ（8c-1 の前の imgui.ini）、場所を決められないので全部作り直す。8c-2）。窓は題名の帯でだけ動かす（io.ConfigWindowsMoveFromTitleBarOnly。
    ///        Game の窓の絵の上の左ドラッグを、窓の移動にしない）。ゲームのウィンドウの外に窓を出す機能（multi-viewport）は止める。
    ///        キーボードとパッドで窓を移る機能は使わない（窓にフォーカスがあるだけで、Esc などのキーを取られないように）。
    ///        フォントは Windows のメイリオ。読めなければ ImGui の既定のフォントにし、窓の文字を英語にする。
    ///        DPI（8d）: Application が SetDpiScale で渡す倍率（窓のある画面の拡大率）で、字（style.FontScaleDpi）と余白と太さ（Initialize の時の style からの
    ///        ScaleAllSizes）を広げる。配置を作ったときの倍率を imgui.ini の自前の節（[FW12Display][Main] の DpiScale）に残し、その倍率と違う起動では、
    ///        選んでいる配置を 1 回作り直す（imgui.ini の配置は、作ったときの倍率の画素で残っているため。節が無い imgui.ini は 1 とみなす）。実行中に倍率が
    ///        変わったときは、字と余白だけを替える（配置の倍率は変わらないので、別の拡大率の画面へ動かして終えても、元の画面の起動では作り直さない）。
    ///        Game の窓の最大表示（SetGameViewMaximized）: 最大表示のフレームは、dockspace を出さずに生かしておく（ImGuiDockNodeFlags_KeepAliveOnly）。
    ///        ドッキングした窓は、出さない間も元の節に残るので、戻したときに分け方・タブの順・選んだタブが元のままになる（Application は、最大表示の間、
    ///        ドッキングする窓の Show を呼ばない。Game の絵は、GameViewPanel が保存しない別の窓に出す）。帯も隠すときは、一番上の帯の場所も取らない。
    ///        配置を作り直す頼みは、最大表示の間は待たせ、戻したフレームに作る。
    ///        Debug の道具の値（FindEditorValue / SetEditorValue）: imgui.ini の自前の節 [FW12Editor][<組>] に、<名前>=<値> の行で残す
    ///        （例: [FW12Editor][GameView] の PlayView=Maximized。Debug の道具の選びのうち、起動をまたいで残したい物だけ。窓の配置と同じファイル）。
    class DebugImGuiSystem final {
    public:
        DebugImGuiSystem(); // 元の style（ImGuiStyle。ヘッダでは前方宣言だけ）を unique_ptr で持つので、.cpp で定義する（8d）
        ~DebugImGuiSystem();
        DebugImGuiSystem(const DebugImGuiSystem&) = delete;
        DebugImGuiSystem& operator=(const DebugImGuiSystem&) = delete;

        /// @brief ImGui のコンテキストとバックエンドを作り、フォントを読み、ウィンドウのメッセージを受け取り始める。
        /// @param window      メッセージを受け取るウィンドウ（借用。Finalize まで生きている）
        /// @param device      描画のデバイス（借用。Finalize まで生きている。DX12 のバックエンドがデバイスとキューの参照を持ち、テクスチャの枡をこのデバイスの
        ///                    シェーダーから見えるヒープから借りる）
        /// @param iniFilePath ImGui の窓の配置を保存するファイル（空なら保存しない）
        /// @param language    起動時の言語（日本語のフォントを読めなければ、English にする）
        /// @return 成功したら true（フォントを読めなくても、既定のフォントと英語で続けて true）。初期化済みなら何もせず true。
        ///         失敗したら、作ったものを片付けて false
        [[nodiscard]] bool Initialize(Window& window, GraphicsDevice& device, const std::filesystem::path& iniFilePath, DebugLanguage language);

        /// @brief メッセージの受け取りを止め、GPU の仕事を全部待ってから、バックエンドとコンテキストを壊す（ここで窓の配置を保存する）。何度呼んでもよい。
        /// @note  デバイスが落ちた後は、バックエンドの D3D12 の物を Release しないように、バックエンドの Shutdown もコンテキストを壊すこともせずに捨てる
        ///        （窓の配置は保存する。プロセスはこの後に終わるので、漏れてよい。GraphicsDevice::AbandonResources と同じ方針）。
        void Finalize();

        /// @brief ImGui のフレームを始め、dockspace を置く（毎フレーム、Time::Tick の後に 1 回。フレームを閉じるのは ImGuiPass）。配置を作るときは、
        ///        dockspace を置く前に作る（dockspace の ID は前のフレームの値。最初のフレームは ID がまだ無いので、次のフレームで作る）。
        /// @note  前のフレームが閉じていなければ（RenderSystem::Draw がパスを描かずに戻ったとき）、ここで閉じて Warn を 1 回出す。
        void NewFrame();

        /// @brief ImGui がキーボードを使っているか（入力欄を使っているときなど）。NewFrame の後に聞く。
        /// @return 使っているなら true（前のフレームの窓の状態と、このフレームのメッセージから決まる）。初期化の前は false。
        ///         Game の窓の絵の上で押したボタンを持っている間（離したフレームも含む）は、入力欄を使っていなければ false（押すと ImGui が窓を動かす ID を立てて、キーボードも取るため。8c-1）。
        ///         Scene の窓の絵の上で押したボタンを持っている間（離したフレームも含む）は true（キーは、編集用のカメラだけが ImGui の io から読む。右ボタン + W / A / S / D を
        ///         ゲームに渡さない。8c-2）
        [[nodiscard]] bool IsCapturingKeyboard() const;

        /// @brief ImGui がマウスを使っているか（ImGui の窓の上にマウスがあるときや、窓の上で押したボタンを押している間など）。NewFrame の後に聞く。
        /// @return 使っているなら true。初期化の前は false。押したボタンの持ち主は押した場所で決まる（ImGui の窓の上で押したら、押している間は ImGui
        ///         （離したフレームは、離した場所で決まる）。シーンで押したら、ImGui の窓の上へ動かして離してもゲーム）。
        ///         ただし、ポップアップ（メニューなど）が開いている間に押したボタンは、どこで押しても ImGui。
        ///         Game の窓の絵の上は、ボタンを押していない間はゲーム。絵の上で押したボタンは、全部離したフレームまでゲーム（窓の外へ出ても続く。その間は ImGui も、
        ///         ほかの窓のホバーとホイールのスクロールを外す。8c-1 の問 2）。Scene の窓の絵の上で押したボタンは、全部離したフレームまで ImGui の物（編集用のカメラ。
        ///         窓の外へ出ても続き、ほかの窓のホバーとホイールのスクロールは、Game の窓と同じく外す。8c-2）
        [[nodiscard]] bool IsCapturingMouse() const;

        /// @brief マウスが、Scene の窓の絵の外の ImGui の上にあるか（Scene の窓に出すギズモの「ImGui の上か」。8c-2）。NewFrame の後に聞く。
        /// @return Scene の窓の絵の上で押したボタンを持っている間と、ボタンを押していない間の絵の上は false（Scene の窓は ImGui の窓なので、IsCapturingMouse は true）。
        ///         ほかは io.WantCaptureMouse。初期化の前は false
        [[nodiscard]] bool IsMouseOverImGuiOutsideSceneView() const;

        /// @brief Game の窓の絵の上にマウスがあるかを受ける（GameViewPanel::Show が毎フレーム知らせる。次のフレームの NewFrame と IsCapturingMouse が使う。8c-1）。
        void SetGameViewHovered(bool isHovered) { m_isGameViewHovered = isHovered; }

        /// @brief Scene の窓の絵の上にマウスがあるかを受ける（SceneViewPanel::Show が毎フレーム知らせる。次のフレームの NewFrame が、押したボタンの持ち主を決めるのに使う。8c-2）。
        void SetSceneViewHovered(bool isHovered) { m_isSceneViewHovered = isHovered; }

        /// @brief Scene の窓の絵の上で押したボタンを持っているか（押したフレームに、前のフレームの「絵の上か」で決め、全部離したフレームまで true。NewFrame が決める。8c-2）。
        /// @note  編集用のカメラ（SceneViewPanel::HandleInput）は、これが true の間だけ、押したボタンでドラッグを始める。
        [[nodiscard]] bool IsSceneViewHoldingMouse() const { return m_isSceneViewHoldingMouse; }

        /// @brief NewFrame で置いた dockspace の ID（ImGuiID と同じ値）。窓の最初の置き場所は RegisterDefaultDock で登録する（この ID で DockBuilder を使って入れた、
        ///        登録していない窓は、配置を作り直すときに外れて浮く）。
        /// @return dockspace の ID。NewFrame の前に呼ぶとアサートで止まる
        [[nodiscard]] std::uint32_t GetDockSpaceId() const;

        /// @brief 窓を置く場所の種類を登録する（配置を作るときに、選んでいる配置でその種類を入れる節へドッキングする。8c-1。節は GetDebugLayoutSlot。9l）。
        /// @param windowId 窓の ID（題名の ### の後ろ。題名に ### が無い窓は題名そのもの。ImGui は ### の前を飛ばして ID を作るので、言語によらず同じ窓になる）
        /// @param area     場所の種類（同じ節に入る窓はタブで並ぶ。8c-2）
        /// @note  窓を持つ物が、作るときに 1 回呼ぶ（同じ ID の 2 回目は場所を上書きする）。登録していない窓（ImGui のデモの窓など）は、作り直すと浮く。
        void RegisterDefaultDock(std::string_view windowId, DebugDockArea area);

        /// @brief 配置を選び、次の NewFrame でその配置を作る（画面の一番上の帯の右の端の一覧。9l）。作った配置の名前は imgui.ini の [FW12Editor][Layout] に残す
        ///        （最大表示の間に選んで、作らずに終えたときは、前の名前のまま）。
        /// @note  今の分け方は消える（同じ配置を選んでも作り直す）。Game の窓の最大表示の間は待ち、戻したフレームに作る。
        void RequestLayout(DebugLayout layout);

        /// @brief 次の NewFrame で、選んでいる配置を作り直す（手で動かした窓を戻す。8c-1 の「既定の配置に戻す」。9l から、選んでいる配置に戻す）。
        void RequestLayoutRebuild() { m_isLayoutRequested = true; }

        /// @brief 選んでいる配置（初めは imgui.ini の [FW12Editor][Layout] の Name=。無いか知らない名前なら Default。9l）。
        [[nodiscard]] DebugLayout GetLayout() const { return m_layout; }

        /// @brief 絵を出す窓の飾りの大きさ（窓の大きさ − 絵の場所の大きさ）を受ける。GameViewPanel（Center）と SceneViewPanel（SceneView）の Show が、
        ///        窓が見えているフレームに知らせる（最大表示の間は知らせない）。4 列の配置を作るときに、Game と Scene の絵の場所を 16:9 にする幅を求めるのに使う（9l）。
        /// @param area   Center（Game の窓）か SceneView（Scene の窓）。ほかは何もしない
        /// @param chrome 飾りの大きさ（画素。有限で 0 以上でなければ何もしない）
        void SetViewChrome(DebugDockArea area, DebugViewChrome chrome);

        /// @brief Debug の画面の倍率（窓のある画面の拡大率。8d）を当てる。字は style.FontScaleDpi、余白と太さは Initialize の時の style から掛け直す
        ///        （ScaleAllSizes を重ねない）。Application が Initialize の後と、窓が別の拡大率の画面へ動いたフレームの頭（NewFrame の前）に呼ぶ。
        /// @param scale 倍率（1 が 100 %。0.5〜4 に収める。有限でなければ 1）
        void SetDpiScale(float scale);

        /// @brief 今の Debug の画面の倍率（SetDpiScale。初めは 1）。
        [[nodiscard]] float GetDpiScale() const { return m_dpiScale; }

        /// @brief このフレームの Debug の画面の形（Game の窓の最大表示）を置く。NewFrame の前に、Application が毎フレーム呼ぶ。
        /// @param isGameViewMaximized 最大表示か（NewFrame が、dockspace を出さずに生かしておく）
        /// @param areBarsHidden       一番上の帯も出さないか（最大表示のときだけ効く）
        void SetGameViewMaximized(bool isGameViewMaximized, bool areBarsHidden) {
            m_isGameViewMaximized = isGameViewMaximized;
            m_areBarsHidden = isGameViewMaximized && areBarsHidden;
        }

        /// @brief このフレーム、Game の窓の最大表示か（SetGameViewMaximized）。
        [[nodiscard]] bool IsGameViewMaximized() const { return m_isGameViewMaximized; }

        /// @brief このフレーム、一番上の帯を出すか（最大表示で帯も隠すときだけ false。false のフレームは BeginMainToolbar を呼ばない）。
        [[nodiscard]] bool IsMainToolbarVisible() const { return !m_areBarsHidden; }

        /// @brief imgui.ini を読んだか（最初の NewFrame の後は true。FindEditorValue は、その後に呼ぶ）。
        [[nodiscard]] bool HasLoadedIniSettings() const { return m_hasCheckedIniLayout; }

        /// @brief Debug の道具の値（imgui.ini の自前の節 [FW12Editor][<entry>] の <key>=<value> の行）を引く。
        /// @param entry 組の名前（例 "GameView"）
        /// @param key   値の名前（例 "PlayView"）
        /// @return 値（imgui.ini に無く、SetEditorValue でも置いていなければ std::nullopt）
        [[nodiscard]] std::optional<std::string> FindEditorValue(std::string_view entry, std::string_view key) const;

        /// @brief Debug の道具の値を置く（変わったら、imgui.ini を保存する印を立てる。ImGui が数秒後と Finalize で書く）。
        /// @param entry 組の名前（英字と数字。[ ] = と改行はアサートで断り、置かない）
        /// @param key   値の名前（同じ）
        /// @param value 値（改行はアサートで断り、置かない）
        void SetEditorValue(std::string_view entry, std::string_view key, std::string_view value);

        /// @brief 画面の一番上の帯の窓を始める（8c-2b）。NewFrame が dockspace の前に場所を取るときと、中身を足す PlayModeToolbar::Show が呼ぶ（同じフレームの
        ///        2 回目は、場所を取り直さずに、同じ窓に足すだけ。imgui_internal の BeginViewportSideBar）。呼んだ側が、返り値によらず ImGui::End を呼ぶ。
        /// @return 窓の中身を足してよいか（ImGui::Begin と同じ）
        [[nodiscard]] static bool BeginMainToolbar();

        /// @brief 表示に使う言語（自分で書く窓の文字を SelectDebugText で選ぶときに渡す）。
        /// @return 今の言語。日本語のフォントが無いときと、初期化の前と Finalize の後は English
        [[nodiscard]] DebugLanguage GetLanguage() const { return m_language; }

        /// @brief 表示に使う言語を切り替える（メニューの帯の「窓 > 言語」。エンジン化の E0b）。
        /// @note  切り替えた言語は保存しない（起動時は Initialize で渡した言語になる）。日本語のフォントが無いときは English のまま。
        void SetLanguage(DebugLanguage language);

        /// @brief メニューの帯の「窓 > 言語」の中身（日本語と English。項目の名前はそれぞれの言語の名前で書く。日本語のフォントが無いときは、日本語を選べない）。
        ///        EditorMenu の項目の m_showContents から、ImGui のメニューの中で呼ぶ。
        void ShowLanguageMenuItems();

        /// @brief 日本語のフォント（メイリオ）を読めたか（無ければ日本語を選べない）。
        [[nodiscard]] bool HasJapaneseFont() const { return m_hasJapaneseFont; }

        /// @brief エディターのメニューの帯（項目を足す口。Engine の窓は Application が、Game の窓と道具は IGame::OnInitialize で足す。エンジン化の E0b）。
        [[nodiscard]] EditorMenu& GetEditorMenu() { return m_editorMenu; }

    private:
        /// @brief 窓を置く場所の種類（RegisterDefaultDock）。
        struct DefaultDock {
            std::string m_windowId;                       ///< 窓の ID（題名の ### の後ろ）
            DebugDockArea m_area = DebugDockArea::Center; ///< 場所の種類
        };

        /// @brief 選んでいる配置（m_layout）を作る（dockspace の今の分け方を消して作り直し、登録した窓を、その配置で場所の種類を入れる節へドッキングする。9l）。
        ///        dockspace を置く前に呼ぶ。
        /// @return 作ったら true。画面が狭い（最小化して起動した 0 × 0 など。分けた節が窓の最小の大きさに届かない）ときは作らずに false（次のフレームで試す）
        [[nodiscard]] bool TryBuildLayout();

        /// @brief imgui.ini に設定の無い窓（後の版で足した窓）を、今の配置に入れる（8c-2）。最初の NewFrame が、imgui.ini を読んだ後、窓を出す前に 1 回呼ぶ。
        ///        同じ場所に登録してある窓の設定が覚えているドックの節（今もあって、分かれていない節。閉じた窓も覚えている）へ、タブとして入れる。
        ///        その節が無ければ（同じ場所の窓が浮いている）、何もしない（足した窓は浮いて出る）。入れた窓と浮かせる窓は、Info で 1 行ずつ知らせる。
        /// @return 入れたか、入れる窓が無ければ true。選んでいる配置を全部作る方がよければ false（何も入れない）: 登録した窓の設定が 1 つも無い（初めての起動）か、
        ///         設定の無い窓の場所に、設定のある窓が 1 つも登録されていない（8c-1 の前の imgui.ini。その場所が前の配置のどこかを決められない。Info で知らせる）
        [[nodiscard]] bool TryAddNewWindowsToLayout();

        /// @brief バックエンドに貸している枡（CPU と GPU のハンドルの値と、ヒープの中の番号。D3D12 の型をヘッダに出さないので、値で持つ）。
        struct LentDescriptor {
            std::uint64_t m_cpuPointer = 0;
            std::uint64_t m_gpuPointer = 0;
            std::uint32_t m_index = 0;
        };

        /// @brief バックエンドの SrvDescriptorAllocFn から呼ばれる。シェーダーから見えるヒープの空いている枡を借りて貸す。
        /// @return 貸せたら true。空きが無ければ Error を出して false（ハンドルは 0。バックエンドは失敗を知らずに 0 のハンドルに SRV を作ろうとして止まる。
        ///         直すには GraphicsDevice.cpp の kGpuDescriptorHeapCapacity を増やす）
        bool TryLendDescriptor(std::uint64_t& outCpuPointer, std::uint64_t& outGpuPointer);

        /// @brief バックエンドの SrvDescriptorFreeFn から呼ばれる。貸した枡を、GPU が使い終わってから返す（FreeDescriptorLater）。
        /// @param cpuPointer 返す枡の CPU のハンドルの値（貸した物でなければ、Warn を出して無視する）
        void ReturnDescriptorLater(std::uint64_t cpuPointer);

        /// @brief 落ちたデバイスの片付け（Finalize が呼ぶ）。バックエンドの Shutdown も DestroyContext も呼ばずに、窓の配置を保存してコンテキストを捨てる。
        void AbandonContext();

        /// @brief ImGui の Platform_SetImeDataFn（字の入力の状態が変わったフレームの EndFrame で呼ばれる）。字の入力の欄を使っている間だけ、ゲームの窓に IME を
        ///        結び付け（Window::SetImeEnabled。9e4b）、変換の窓の位置は ImGui の既定の関数が置く（覚えておいた元の関数を呼ぶ。ImGui のコードは変えない）。
        void SetImeData(ImGuiContext* context, ImGuiViewport* viewport, ImGuiPlatformImeData* data);

        /// @brief ウィンドウのメッセージを、ImGui の Win32 のバックエンドに渡す。
        /// @return ImGui が処理したら、その戻り値（カーソルの形を変えたときなど）。処理しなければ std::nullopt
        std::optional<std::intptr_t> HandleMessage(unsigned int message, std::uintptr_t wParam, std::intptr_t lParam);

        Window* m_window = nullptr;                        ///< 借用。メッセージの関数を外すためと、IME の結び付けのため（受け取っている間だけ設定する）
        void (*m_defaultSetImeDataFn)(ImGuiContext*, ImGuiViewport*, ImGuiPlatformImeData*) = nullptr; ///< ImGui の既定の Platform_SetImeDataFn（変換の窓の位置を置く。9e4b）
        GraphicsDevice* m_device = nullptr;                ///< 借用。枡の貸し借りと、Finalize で GPU を待つため（Initialize から Finalize までの間だけ設定する）
        std::vector<LentDescriptor> m_lentDescriptors;     ///< バックエンドに貸している枡（字のアトラスで 1〜2 つ。資産の窓の縮小は Texture の枡を使うので増えない）
        std::string m_iniFilePath;                         ///< UTF-8。ImGui は文字列のポインタだけを持つので、コンテキストを壊すまで残す
        std::uint32_t m_dockSpaceId = 0;                   ///< NewFrame で置いた dockspace の ID（0 はまだ置いていない）
        std::vector<DefaultDock> m_defaultDocks;           ///< 窓の既定の場所（RegisterDefaultDock の順）
        bool m_hasCheckedIniLayout = false;                ///< 最初の NewFrame で、登録した窓の設定が imgui.ini にあるかを確かめたか（TryAddNewWindowsToLayout を呼んだか）
        bool m_isLayoutRequested = false;                  ///< 次の NewFrame で配置を作るか（登録した窓の設定が imgui.ini に 1 つも無い起動か、足した窓の場所を決められない起動か、
                                                           ///< 倍率が違う起動か、RequestLayout / RequestLayoutRebuild）
        DebugLayout m_layout = kDefaultDebugLayout;       ///< 選んでいる配置（RequestLayout。最初の NewFrame で imgui.ini から読む。9l）
        std::optional<DebugViewChrome> m_gameViewChrome;   ///< Game の窓の飾りの大きさ（SetViewChrome。まだ知らなければ、作るときに style から見積もる。9l）
        std::optional<DebugViewChrome> m_sceneViewChrome;  ///< Scene の窓の飾りの大きさ（同じ）
        int m_viewChromeWaitFrames = 0;                    ///< 4 列の配置を見積もった飾りの大きさで作った後、両方の窓の知らせを待つ残りのフレーム（0 は待たない。
                                                           ///< 待つ間に両方がそろったら 1 回だけ作り直す。9l）
        bool m_isGameViewHovered = false;                  ///< 前のフレームに、Game の窓の絵の上にマウスがあったか（SetGameViewHovered）
        bool m_isGameViewHoldingMouse = false;             ///< Game の窓の絵の上で押したボタンを持っているか（押したフレームに決め、全部離したフレームまで true。NewFrame が決める）
        bool m_isSceneViewHovered = false;                 ///< 前のフレームに、Scene の窓の絵の上にマウスがあったか（SetSceneViewHovered。8c-2）
        bool m_isSceneViewHoldingMouse = false;            ///< Scene の窓の絵の上で押したボタンを持っているか（押したフレームに決め、全部離したフレームまで true。NewFrame が決める。8c-2）
        bool m_isContextCreated = false;                   ///< ImGui のコンテキストを作ったか（1 つだけ作る。ポインタは持たない。CPP-OWN-003）
        bool m_isPlatformInitialized = false;              ///< Win32 のバックエンドを初期化したか
        bool m_isRendererInitialized = false;              ///< DX12 のバックエンドを初期化したか
        bool m_hasJapaneseFont = false;                    ///< 日本語のフォント（メイリオ）を読めたか
        bool m_hasWarnedUnclosedFrame = false;             ///< 閉じていないフレームを NewFrame が閉じた Warn を出したか（1 回だけ）
        DebugLanguage m_language = DebugLanguage::English; ///< 表示に使う言語（日本語のフォントが無いときは、いつも English）
        EditorMenu m_editorMenu;                           ///< メニューの帯（NewFrame が、一番上の帯の前に出す。エンジン化の E0b）
        std::unique_ptr<ImGuiStyle> m_baseStyle;           ///< Initialize の時の style（倍率を掛ける前。SetDpiScale がここから掛け直す。8d）
        float m_dpiScale = 1.0f;                           ///< 今の Debug の画面の倍率（SetDpiScale。8d）
        float m_layoutDpiScale = 1.0f;                     ///< 今の配置を作ったときの倍率（imgui.ini の自前の節から読み、配置を作ると今の倍率になる。保存で書く。8d）

        /// @brief Debug の道具の値 1 つ（imgui.ini の [FW12Editor][m_entry] の m_key=m_value）。
        struct EditorValue {
            std::string m_entry;
            std::string m_key;
            std::string m_value;
        };

        /// @brief 値を置く（あれば書き換え、無ければ足す）。
        /// @return 足したか、値が変わったら true
        bool StoreEditorValue(std::string_view entry, std::string_view key, std::string_view value);

        std::vector<EditorValue> m_editorValues; ///< Debug の道具の値（imgui.ini から読んだ物と、SetEditorValue で置いた物。数個）
        std::string m_readingEditorEntry;        ///< imgui.ini を読んでいる途中の、今の [FW12Editor][<組>] の組の名前
        bool m_isGameViewMaximized = false;      ///< このフレーム、Game の窓の最大表示か（SetGameViewMaximized）
        bool m_areBarsHidden = false;            ///< このフレーム、一番上の帯も出さないか（最大表示で帯も隠す）
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
