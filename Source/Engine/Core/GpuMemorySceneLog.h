#pragma once

#include <cstdint>

namespace Engine {
    class GraphicsDevice;
    class Scene;
    class SceneManager;

    /// @brief Scene の切り替えの前後で、VRAM の 1 行（FormatGpuMemoryLogLine）をファイルのログに書く（Backlog 13。環境変数 FW12_VRAM_LOG が 1 のときだけ Application が持つ）。
    /// @note  切り替えの頼みが入った時（before-switch）、今の Scene が替わった時（after-switch）、替わってから GraphicsDevice::kFrameCount + 1 フレーム後
    ///        （その間に積んだフェンスが済み、遅延解放が手放された後。after-fence）に書く。LT の check_v13.sh が、遅延解放の待ちが after-fence で減ること、
    ///        見積もりの合計が同じ Scene に戻ったときに同じ値に戻ること（漏れが無い）を読む。主のスレッドで、毎フレーム EndFrame の後に Update を呼ぶ。
    class GpuMemorySceneLog final {
    public:
        /// @brief 1 フレーム分を見る（書く時なら書く）。
        void Update(GraphicsDevice& device, const SceneManager& sceneManager);

    private:
        const Scene* m_lastScene = nullptr;   ///< 前のフレームの今の Scene（替わったかを見る。指す先は読まない）
        bool m_wasRequestPending = false;     ///< 前のフレームに切り替えの頼みがあったか
        std::uint32_t m_framesUntilFence = 0; ///< after-fence を書くまでのフレーム（0 は書く予定が無い）
        bool m_hasStarted = false;            ///< 最初のフレームを見たか（最初は start を書く）
    };
} // namespace Engine
