#include "Engine/Platform/Time.h"

#include <algorithm>
#include <chrono>

namespace Engine {
    namespace {
        using Clock = std::chrono::steady_clock;

        Clock::time_point s_lastTime = Clock::now();
        float s_unscaledDeltaTime = 0.0f;
        float s_timeScale = 1.0f;
        double s_totalTime = 0.0;
        std::uint64_t s_frameCount = 0;
        std::uint64_t s_stepFrame = 0; ///< RequestStep で進めるフレームの番号（s_frameCount と比べる。0 は無し。8c-1）
        float s_stepDeltaTime = 0.0f;  ///< そのフレームの GetDeltaTime（秒）
    } // namespace

    void Time::Reset() {
        s_lastTime = Clock::now();
        s_unscaledDeltaTime = 0.0f;
        s_totalTime = 0.0;
        s_frameCount = 0;
        s_stepFrame = 0;
        s_stepDeltaTime = 0.0f;
    }

    void Time::Tick() {
        const Clock::time_point now = Clock::now();
        const float elapsed = std::chrono::duration<float>(now - s_lastTime).count();
        s_lastTime = now;
        s_unscaledDeltaTime = std::clamp(elapsed, 0.0f, kMaxDeltaTime);
        s_totalTime += s_unscaledDeltaTime;
        ++s_frameCount;
    }

    void Time::TickFixed(float stepSeconds) {
        s_lastTime = Clock::now();
        s_unscaledDeltaTime = s_frameCount == 0 ? 0.0f : std::max(stepSeconds, 0.0f);
        s_totalTime += s_unscaledDeltaTime;
        ++s_frameCount;
    }

    float Time::GetDeltaTime() {
        // 1 フレーム進めるフレームは、倍率に関わらず頼まれた秒（8c-1。Tick は変えない。LT12 の絵の比べの差分が Tick の中を固定の時刻に書き換えるため）
        if (s_stepFrame != 0 && s_frameCount == s_stepFrame) {
            return s_stepDeltaTime;
        }
        return s_unscaledDeltaTime * s_timeScale;
    }

    float Time::GetUnscaledDeltaTime() { return s_unscaledDeltaTime; }

    double Time::GetTotalTime() { return s_totalTime; }

    std::uint64_t Time::GetFrameCount() { return s_frameCount; }

    float Time::GetTimeScale() { return s_timeScale; }

    void Time::SetTimeScale(float timeScale) { s_timeScale = std::max(timeScale, 0.0f); }

    void Time::RequestStep(float stepSeconds) {
        s_stepFrame = s_frameCount + 1;
        s_stepDeltaTime = std::max(stepSeconds, 0.0f);
    }
} // namespace Engine
