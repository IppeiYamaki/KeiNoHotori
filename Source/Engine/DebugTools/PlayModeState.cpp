#include "Engine/DebugTools/PlayModeState.h"

#if ENGINE_DEBUG_TOOLS

#include <utility>

namespace Engine {
    PlayModeState::PlayModeState(PlayState initialState) : m_state(initialState == PlayState::Stopped ? PlayState::Stopped : PlayState::Playing) {}

    void PlayModeState::RequestPlay() {
        if (m_state == PlayState::Stopped) {
            // 同じフレームの中で □ の後に ▷ を押したとき（作り直しの頼みが残っている）は、作り直してから再生に入る
            m_state = PlayState::Playing;
            m_isEnterPending = true;
            return;
        }
        if (m_state == PlayState::Paused) {
            m_state = PlayState::Playing;
            m_isStepPending = false;
        }
    }

    void PlayModeState::RequestStop() {
        if (m_state == PlayState::Stopped) {
            return;
        }
        m_state = PlayState::Stopped;
        m_isStepPending = false;
        if (m_isEnterPending) {
            // 同じフレームの中で ▷ の後に □ を押した: まだ 1 フレームも進めていないので、作り直さず、再生に入らなかった形にする
            m_isEnterPending = false;
            return;
        }
        m_isRestartPending = true;
    }

    void PlayModeState::RequestTogglePlay() {
        if (m_state == PlayState::Stopped) {
            RequestPlay();
        }
        else {
            RequestStop();
        }
    }

    void PlayModeState::RequestTogglePause() {
        if (m_state == PlayState::Playing) {
            m_state = PlayState::Paused;
        }
        else if (m_state == PlayState::Paused) {
            m_state = PlayState::Playing;
            m_isStepPending = false;
        }
    }

    void PlayModeState::RequestStep() {
        if (m_state == PlayState::Paused) {
            m_isStepPending = true;
        }
    }

    void PlayModeState::SetHeld(bool isHeld) {
        m_isHeld = isHeld;
        if (isHeld) {
            m_isStepPending = false;
        }
    }

    PlayFrame PlayModeState::BeginFrame() {
        if (m_isHeld) {
            return PlayFrame{ .m_isHeld = true };
        }
        PlayFrame frame;
        frame.m_hasEnteredPlay = m_isEnterPending;
        frame.m_shouldRestartScene = m_isRestartPending;
        frame.m_isStepFrame = m_state == PlayState::Paused && m_isStepPending;
        frame.m_shouldUpdateWorld = m_state == PlayState::Playing || frame.m_isStepFrame;
        m_isEnterPending = false;
        m_isRestartPending = false;
        m_isStepPending = false;
        return frame;
    }

    void UnsavedEditsAcrossPlay::Capture(bool hasUnsavedEdits, PlaySceneCopy copy) {
        m_hasUnsavedEdits = hasUnsavedEdits;
        m_copy = copy;
    }

    bool UnsavedEditsAcrossPlay::TakeForRestoredScene() {
        const bool hasUnsavedEdits = m_hasUnsavedEdits && m_copy == PlaySceneCopy::KeepsEdits;
        Clear();
        return hasUnsavedEdits;
    }

    void UnsavedEditsAcrossPlay::OnSceneReplaced() {
        if (m_copy != PlaySceneCopy::KeepsEdits) {
            Clear();
        }
    }

    void UnsavedEditsAcrossPlay::Clear() { Capture(false, PlaySceneCopy::None); }

    EditorQuitCheck AddMaterialEditsToQuitCheck(EditorQuitCheck sceneCheck, bool isStopped, bool hasUnsavedMaterials) {
        if (!hasUnsavedMaterials || sceneCheck != EditorQuitCheck::Quit) {
            return sceneCheck;
        }
        return isStopped ? EditorQuitCheck::Editing : EditorQuitCheck::WhilePlaying;
    }

    EditorQuitCheck UnsavedEditsAcrossPlay::GetQuitCheck(PlayState state, bool hasUnsavedEdits, bool hasUnsavedMaterials) const {
        EditorQuitCheck sceneCheck = EditorQuitCheck::Quit;
        if (state == PlayState::Stopped) {
            sceneCheck = hasUnsavedEdits ? EditorQuitCheck::Editing : EditorQuitCheck::Quit;
        }
        else if (m_hasUnsavedEdits) {
            sceneCheck = m_copy == PlaySceneCopy::KeepsEdits ? EditorQuitCheck::WhilePlaying : EditorQuitCheck::WhilePlayingWithoutBackup;
        }
        return AddMaterialEditsToQuitCheck(sceneCheck, state == PlayState::Stopped, hasUnsavedMaterials);
    }

    EditorQuitCheck UnsavedEditsAcrossPlay::GetUndecidedCheck(PlayState state, bool isCopyPending) const {
        if (state == PlayState::Stopped) {
            return EditorQuitCheck::Editing;
        }
        return !isCopyPending && m_copy == PlaySceneCopy::KeepsEdits ? EditorQuitCheck::WhilePlaying : EditorQuitCheck::WhilePlayingWithoutBackup;
    }

    const char* EditorQuitPlan::FindBlocker(PlayState scheduledState, const EditorQuitState& now) {
        if (now.m_playState != scheduledState) {
            return "the play state changed";
        }
        if (now.m_hasPlayTransition) {
            return "entering or leaving play is not finished";
        }
        if (now.m_isRestoringScene) {
            return "the scene before playing is not restored yet";
        }
        if (now.m_isCopyPending && (now.m_hasScene || now.m_hasUnsavedMark)) {
            return "the copy of the scene before playing is not taken yet";
        }
        if (now.m_check != EditorQuitCheck::Quit) {
            return "unsaved changes were found";
        }
        if (now.m_playState == PlayState::Stopped && now.m_hasPendingDrop) {
            return "a dropped value is not applied yet";
        }
        if (now.m_playState == PlayState::Stopped && now.m_isDraggingGizmo) {
            return "the gizmo is being dragged";
        }
        return nullptr;
    }

    void EditorQuitPlan::Schedule(PlayState state) {
        m_isScheduled = true;
        m_scheduledState = state;
    }

    EditorQuitStep EditorQuitPlan::Decide(const char* blocker) {
        if (!std::exchange(m_isScheduled, false)) {
            return EditorQuitStep::None;
        }
        if (blocker != nullptr && m_retryCount < kMaxRetries) {
            ++m_retryCount;
            return EditorQuitStep::Retry;
        }
        Reset();
        return blocker == nullptr ? EditorQuitStep::Quit : EditorQuitStep::Ask;
    }

    void EditorQuitPlan::Reset() {
        m_isScheduled = false;
        m_retryCount = 0;
    }

    bool GameQuitRequest::TakeShouldStopPlaying(const PlayFrame& frame) { return std::exchange(m_isRequested, false) && frame.m_shouldUpdateWorld; }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
