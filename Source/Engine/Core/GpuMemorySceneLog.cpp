#include "Engine/Core/GpuMemorySceneLog.h"

#include <string_view>

#include "Engine/Graphics/GpuMemoryCounters.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/SceneManager.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        void WriteLine(GraphicsDevice& device, std::string_view when) {
            ENGINE_LOG_INFO_TO_FILE(FormatGpuMemoryLogLine(when, GetGpuMemoryCounters()->TakeSnapshot(), device.GetDeferredReleaseStats(), device.QueryVideoMemory()));
        }
    } // namespace

    void GpuMemorySceneLog::Update(GraphicsDevice& device, const SceneManager& sceneManager) {
        const Scene* const scene = sceneManager.FindCurrent();
        const bool isRequestPending = sceneManager.HasPendingRequest();
        if (!m_hasStarted) {
            m_hasStarted = true;
            m_lastScene = scene;
            m_wasRequestPending = isRequestPending;
            WriteLine(device, "start");
            return;
        }
        if (isRequestPending && !m_wasRequestPending) {
            WriteLine(device, "before-switch");
        }
        if (scene != m_lastScene) {
            WriteLine(device, "after-switch");
            m_framesUntilFence = GraphicsDevice::kFrameCount + 1;
        } else if (m_framesUntilFence > 0 && --m_framesUntilFence == 0) {
            WriteLine(device, "after-fence");
        }
        m_lastScene = scene;
        m_wasRequestPending = isRequestPending;
    }
} // namespace Engine
