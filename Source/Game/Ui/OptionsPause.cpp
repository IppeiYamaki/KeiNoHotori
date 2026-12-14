#include "Game/Ui/OptionsPause.h"

bool OptionsPause::TryOpen(std::uint64_t frame, float timeScale, bool isMouseCaptured, bool canOpen) {
    if (m_isOpen || m_isBlocked || !canOpen) {
        return false;
    }
    m_isOpen = true;
    m_openedFrame = frame;
    m_savedTimeScale = timeScale;
    m_wasMouseCaptured = isMouseCaptured;
    return true;
}

bool OptionsPause::TryClose(std::uint64_t frame) {
    if (!m_isOpen || frame == m_openedFrame || m_isReturning) {
        return false;
    }
    m_isOpen = false;
    m_hasClosed = true;
    m_closedFrame = frame;
    return true;
}

bool OptionsPause::ForceClose() {
    const bool wasOpen = m_isOpen;
    m_isOpen = false;
    m_isReturning = false;
    m_isBackToTitleRequested = false; // 下りる場面の頼みを、次の場面へ持ち越さない（終わる頼みは残す）
    return wasOpen;
}

bool OptionsPause::TryFinishReturning(std::uint64_t frame) {
    if (!m_isReturning) {
        return false;
    }
    m_isReturning = false;
    if (!m_isOpen) {
        return false;
    }
    // 戻る手順は 1 秒近くかかるので、開いたフレームと同じにはならない。同じでも閉じる（止めを残さない）
    m_isOpen = false;
    m_hasClosed = true;
    m_closedFrame = frame;
    return true;
}

bool OptionsPause::BeginReturning() {
    if (!m_isOpen || m_isReturning) {
        return false;
    }
    m_isReturning = true;
    m_isBackToTitleRequested = false;
    return true;
}

bool OptionsPause::ConsumeQuitRequest() {
    const bool wasRequested = m_isQuitRequested;
    m_isQuitRequested = false;
    return wasRequested;
}

bool OptionsPause::ConsumeBackToTitleRequest() {
    const bool wasRequested = m_isBackToTitleRequested;
    m_isBackToTitleRequested = false;
    return wasRequested;
}
