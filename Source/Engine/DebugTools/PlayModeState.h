#pragma once

#if ENGINE_DEBUG_TOOLS

#include <cstdint>

namespace Engine {
    /// @brief Debug の再生の状態（8c-2b）。Release にはこの状態が無く、いつも再生。
    enum class PlayState : std::uint8_t {
        Stopped, ///< 停止（編集）。Scene と Component の更新を呼ばず、OnStart だけを呼ぶ。音は止める
        Playing, ///< 再生
        Paused,  ///< 一時停止（再生の途中で止めている。1 フレーム進めるで、1 フレームずつ進む）
    };

    /// @brief そのフレームにすること（PlayModeState::BeginFrame が返す）。
    struct PlayFrame final {
        bool m_shouldUpdateWorld = false;  ///< World を進めるか（再生と、1 フレーム進めるのフレーム。ほかのフレームは OnStart だけ）
        bool m_isStepFrame = false;        ///< 一時停止の間の、1 フレーム進めるのフレームか
        bool m_hasEnteredPlay = false;     ///< 停止から再生に入ったフレームか（▷ の時の Scene を、□ のために取っておく）
        bool m_shouldRestartScene = false; ///< 再生か一時停止から停止に戻ったフレームか（取っておいた Scene を作り直す）
        bool m_isHeld = false;             ///< 閉じる前の確かめで止めているフレームか（IGame::OnUpdate、World の更新と OnStart、Scene の切り替えを行わない）
    };

    /// @brief Debug の再生と停止の状態（8c-2b）。頼み（一番上の帯のボタンとショートカット）を受け、フレームの頭の BeginFrame が、そのフレームにすることを返す。
    /// @note  D3D12 も ImGui も Scene も知らない値の部品（Tests12 の組 play-mode が確かめる）。頼みはすぐに状態を変え、BeginFrame が、前の BeginFrame からの
    ///        移り変わりを PlayFrame にまとめる（同じフレームに ▷ と □ を続けて押したときは、何も起きなかった形になる。□ と ▷ なら、作り直してから再生に入る）。
    class PlayModeState final {
    public:
        /// @param initialState 起動のときの状態（Stopped か Playing。Paused は Playing として扱う。起動のときの再生は「再生に入った」に数えない）
        explicit PlayModeState(PlayState initialState = PlayState::Stopped);

        /// @brief 再生（▷）。停止なら再生に入り、一時停止なら続きから再生する。再生の間は何もしない。
        void RequestPlay();

        /// @brief 停止（□）。再生か一時停止なら停止に戻る（▷ の時の Scene を作り直す）。停止の間は何もしない。
        void RequestStop();

        /// @brief 再生と停止の行き来（Ctrl + P）。停止なら RequestPlay、ほかは RequestStop。
        void RequestTogglePlay();

        /// @brief 一時停止の行き来（‖ と Ctrl + Shift + P）。再生なら一時停止、一時停止なら続きから再生。停止の間は何もしない。
        void RequestTogglePause();

        /// @brief 1 フレーム進める（▷| と Ctrl + Alt + P）。一時停止の間だけ、次の BeginFrame のフレームを 1 回進める。ほかは何もしない。
        void RequestStep();

        /// @brief フレームの頭に 1 回呼び、そのフレームにすることを返す（頼みの印を消す）。
        [[nodiscard]] PlayFrame BeginFrame();

        /// @brief ゲームを一時的に止めるか（再生か一時停止の間の、閉じる前の確かめの間）。状態（再生か一時停止か）は変えず、やめると続きから進む。
        /// @note  次の BeginFrame から効く。止めているフレームは、その 1 回の答え（PlayFrame::m_isHeld）で、IGame::OnUpdate も World も止める
        ///        （片方だけが動くフレームを作らない）。再生に入る・作り直す印は残し、まだ進めていない「1 フレーム進める」は捨てる。
        void SetHeld(bool isHeld);

        [[nodiscard]] PlayState GetState() const { return m_state; }
        /// @brief 再生に入る・作り直す印が残っているか（次の BeginFrame で使う）。
        [[nodiscard]] bool HasPendingTransition() const { return m_isEnterPending || m_isRestartPending; }
        [[nodiscard]] bool IsStopped() const { return m_state == PlayState::Stopped; }
        [[nodiscard]] bool IsPaused() const { return m_state == PlayState::Paused; }

    private:
        PlayState m_state = PlayState::Stopped;
        bool m_isEnterPending = false;   ///< 前の BeginFrame の後に、停止から再生に入ったか
        bool m_isRestartPending = false; ///< 前の BeginFrame の後に、再生か一時停止から停止に戻ったか
        bool m_isStepPending = false;    ///< 前の BeginFrame の後に、一時停止の間に 1 フレーム進めるを頼んだか
        bool m_isHeld = false;           ///< 再生を一時的に止めているか（SetHeld）
    };

    /// @brief ▷ の時に取っておいた Scene の写しの種類。
    enum class PlaySceneCopy : std::uint8_t {
        None,       ///< 写しを作れなかった（□ でも作り直さない）
        KeepsEdits, ///< 編集した値も残る写し（データの Scene とプレハブ）
        LosesEdits, ///< コードから作り直す写し（編集した値は、□ で初めの形に戻る）
    };

    /// @brief エディターを閉じる前に、何を確かめるか。
    enum class EditorQuitCheck : std::uint8_t {
        Quit,                      ///< 確かめずに閉じる
        Editing,                   ///< 停止の間の、保存していない変更
        WhilePlaying,              ///< 再生の前の、保存していない変更（編集が残る写しがある）
        WhilePlayingWithoutBackup, ///< 再生の前の、保存していない変更（編集が残る写しが無い。C++ の場面など）
    };

    /// @brief Scene だけで決めた閉じる確かめに、Material の変更を足す（R7）。Material だけの変更は、停止の間は Editing、再生の間は WhilePlaying
    ///        （Material は場面の写しが無くても □ で戻すので、「戻せない」の文にしない）。
    [[nodiscard]] EditorQuitCheck AddMaterialEditsToQuitCheck(EditorQuitCheck sceneCheck, bool isStopped, bool hasUnsavedMaterials);

    /// @brief 保存していない変更の印を、▷ から □ まで覚える値の部品（Tests12 の組 play-mode が確かめる）。
    /// @note  覚えるのは、▷ の時の Scene の変更だけ。再生の間に変わった値は、□ で戻るので数えない。
    ///        Material の資産の変更は、ここでは覚えない。閉じる時は、GetQuitCheck の引数か AddMaterialEditsToQuitCheck で足す（R7）。
    class UnsavedEditsAcrossPlay final {
    public:
        /// @brief ▷ の時に、その Scene の印と写しの種類を覚える（前の物は捨てる）。
        void Capture(bool hasUnsavedEdits, PlaySceneCopy copy);

        /// @brief □ で写しの Scene に戻したときに置く印を返し、覚えた物を捨てる。
        [[nodiscard]] bool TakeForRestoredScene();

        /// @brief 再生の間に別の Scene へ替わった（編集が残る写しが無ければ、前の Scene の変更はもう残っていないので、覚えた物を捨てる）。
        void OnSceneReplaced();

        /// @brief 覚えた物を捨てる。
        void Clear();

        /// @brief 閉じる頼みが来たときに、Scene と Material の変更について何を確かめるか。
        /// @param state               今の再生の状態
        /// @param hasUnsavedEdits     今の Scene に、保存していない変更があるか（停止の間だけ見る）
        /// @param hasUnsavedMaterials 保存していない Material があるか（停止の間はファイルと違う物、再生の間は ▷ の時に違った物。残した編集と戻せない物も。R7）
        [[nodiscard]] EditorQuitCheck GetQuitCheck(PlayState state, bool hasUnsavedEdits, bool hasUnsavedMaterials = false) const;

        /// @brief 変更が残っているかを決められなかったときに、どの確かめを出すか（Quit は返さない）。
        /// @param isCopyPending ▷ の写しを、まだ取っていないか（まだなら、編集が残る写しは無いとして扱う）
        [[nodiscard]] EditorQuitCheck GetUndecidedCheck(PlayState state, bool isCopyPending) const;

    private:
        bool m_hasUnsavedEdits = false;
        PlaySceneCopy m_copy = PlaySceneCopy::None;
    };

    /// @brief 閉じる頼みの 2 段目で見る物。
    struct EditorQuitState final {
        PlayState m_playState = PlayState::Stopped;
        EditorQuitCheck m_check = EditorQuitCheck::Quit; ///< 1 段目と同じ判断
        bool m_hasPlayTransition = false;                ///< PlayModeState::HasPendingTransition
        bool m_isRestoringScene = false;                 ///< □ の戻しの途中か
        bool m_isCopyPending = false;                    ///< ▷ の写しを、まだ取っていないか
        bool m_hasScene = false;                         ///< 今の Scene があるか（切り替えの予約や裏読みは見ない）
        bool m_hasUnsavedMark = false;                   ///< 場面を変えた印
        bool m_hasPendingDrop = false;                   ///< インスペクターに置いた値が、次のフレームに入るか
        bool m_isDraggingGizmo = false;                  ///< ギズモを掴んでいるか
    };

    /// @brief 閉じる頼みの 2 段目の答え。
    enum class EditorQuitStep : std::uint8_t {
        None,  ///< 予定が無い
        Quit,  ///< 終わる
        Retry, ///< 見送り、次のフレームの 1 段目でもう一度見る
        Ask,   ///< 見送りが続いたので、確かめの窓を出す
    };

    /// @brief 閉じる頼みの二段の確かめ（値の部品）。
    /// @note  1 段目（World の更新の後）で「変更なし」でも、その後の帯・窓・OnDebugGui で変わることがある。1 段目は終わる予定だけを覚え、
    ///        2 段目（フレームの終わり、Draw の前）で、何も変わっていなければ終わる。変わっていれば、次のフレームの 1 段目へ戻す。
    ///        続けて見送るのは kMaxRetries 回まで。それでも決まらなければ、黙って終わらず、確かめの窓を出す。
    class EditorQuitPlan final {
    public:
        static constexpr int kMaxRetries = 3; ///< 続けて見送る上限（フレーム）

        /// @brief まだ終われない条件の名前（ログ用の英語）。無ければ nullptr。
        /// @param scheduledState 予定を覚えたときの再生の状態
        /// @note  置いた値とギズモは、停止の間だけ数える（再生と一時停止の間の変更は、閉じる前の確かめに数えない）。
        ///        Scene が無ければ失う編集も無いので、▷ の写しを待たない（場面を変えた印が残っていれば待つ）。
        [[nodiscard]] static const char* FindBlocker(PlayState scheduledState, const EditorQuitState& now);

        /// @brief 1 段目: 変更なしだったので、終わる予定にする（見送りの数は残す）。
        void Schedule(PlayState state);

        /// @brief 2 段目: 予定を消し、どうするかを返す（Retry のほかは、見送りの数も消す）。
        /// @param blocker まだ終われない条件の名前（無ければ nullptr）
        [[nodiscard]] EditorQuitStep Decide(const char* blocker);

        /// @brief 予定と見送りの数を消す（1 段目が確かめを出した・もう確かめている・終わる頼みが無いとき）。
        void Reset();

        [[nodiscard]] bool IsScheduled() const { return m_isScheduled; }
        [[nodiscard]] PlayState GetScheduledState() const { return m_scheduledState; }

    private:
        bool m_isScheduled = false;
        PlayState m_scheduledState = PlayState::Stopped;
        int m_retryCount = 0; ///< 続けて見送った数
    };

    /// @brief ゲームの終わる頼み（Application::RequestQuit）を、エディターで受ける印。エディターは閉じず、再生を止めて編集に戻る。
    /// @note  PlayModeState と同じく値の部品（Tests12 の組 play-mode が確かめる）。頼みはフレームの終わりに 1 回だけ見て、そのフレームで使わなければ捨てる
    ///        （停止と一時停止の間も IGame::OnUpdate は呼ばれるので、その間の頼みが次の再生を止めないように）。
    class GameQuitRequest final {
    public:
        /// @brief ゲームが終わりを頼んだ（同じフレームに何度頼んでも 1 回）。
        void Request() { m_isRequested = true; }

        /// @brief 頼みを捨てる（Application が初期化のときに呼ぶ）。
        void Reset() { m_isRequested = false; }

        /// @brief フレームの終わりに 1 回呼び、再生を止めるかを返す（頼みの印は、どの答えでも消す）。
        /// @param frame そのフレームの PlayModeState::BeginFrame が返した物
        /// @return 頼みがあり、World を進めたフレーム（再生か、1 フレーム進めるのフレーム）なら true
        [[nodiscard]] bool TakeShouldStopPlaying(const PlayFrame& frame);

    private:
        bool m_isRequested = false;
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
