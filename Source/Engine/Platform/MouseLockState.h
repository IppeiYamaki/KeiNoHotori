#pragma once

namespace Engine {
    /// @brief マウスの固定を今かけてよいかを決める材料（Window::UpdateMouseLock が集める。Win32 に触れない値）。
    struct MouseLockConditions final {
        bool m_isRequested = false; ///< ゲームが固定を頼んでいるか（EngineServices::SetMouseLocked）
        bool m_isSuspended = false; ///< Engine が一時的に外しているか（Debug の道具を触る間。Window::SetMouseLockSuspended）
        bool m_hasFocus = false;    ///< 窓がフォーカスを持っているか
        bool m_isMinimized = false; ///< 窓が最小化されているか
    };

    /// @brief マウスを固定するか（頼まれていて、外す理由が 1 つも無いときだけ true）。
    /// @param conditions 材料
    /// @return 固定するなら true
    [[nodiscard]] constexpr bool ShouldLockMouse(const MouseLockConditions& conditions) {
        return conditions.m_isRequested && !conditions.m_isSuspended && conditions.m_hasFocus && !conditions.m_isMinimized;
    }
} // namespace Engine
