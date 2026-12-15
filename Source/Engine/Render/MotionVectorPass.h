#pragma once

#include <cstdint>
#include <memory>

#include "Engine/Graphics/RenderTarget.h"
#include "Engine/Render/IRenderPass.h"

namespace Engine {
    class GraphicsDevice;
    class PipelineStateCache;
    class SceneTargetPass;
    class Shader;

    /// @brief モーションベクトル（画面の速度。TAA の t1）を、メインの視点の速度の的（R16G16_FLOAT。値は UV の差（今 − 前））に描く。
    /// @note  速度の的が要るフレームだけ描く（t1 では、Debug の途中の的の窓か Game の窓の「途中の的」が "MotionVectors" の行を選んでいる時。t2 から TAA も立てる）。
    ///        要らないフレームは何もしない（的も深度の解決も作らないので、絵と時間は今のまま）。場面の束で、草木（VegetationPass）の後・空（SkyPass）の前に置く。
    ///        1 段目: 場面の 1 サンプルの深度（SceneTargetPass::ResolveDepth）から位置を戻し、前のフレームの view-projection（FrameCB の g_previousViewProjection）で
    ///        写して、カメラの動きだけの速度を全画面に書く（MotionVectorCameraPS）。
    ///        2 段目: 前の world（RenderItem::m_previousWorld。MeshRenderer が覚える）が今の world と違う剛体だけ、前と今の world で写し直した速度を上に書く
    ///        （MotionVectorObjectVS / PS。前の world は、RenderSystem が物の表と同じ番号で書く列から読む）。場面の的は多重サンプルのことがあり速度の的と深度の形が合わないので、
    ///        深度のテストは使わず、PS が場面の深度と比べて隠れた画素を捨てる。スキン・頂点モーフ・草木の速度とジッターは t2。
    ///        描き終えたら場面の的を描く先に置き直す（後の SkyPass はそのまま描く）。
    class MotionVectorPass final : public IRenderPass {
    public:
        explicit MotionVectorPass(SceneTargetPass& sceneTargetPass) : m_sceneTargetPass(&sceneTargetPass) {}
        ~MotionVectorPass() override; ///< Finalize を呼ぶ（CPP-OWN-004）
        MotionVectorPass(const MotionVectorPass&) = delete;
        MotionVectorPass& operator=(const MotionVectorPass&) = delete;

        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        void PrepareFrame(const RenderFrame& frame) override;
        void Draw(RenderContext& context) override;
        void OnResize(RenderViewId view, int width, int height) override;
        [[nodiscard]] RecordingBatch GetRecordingBatch() const override { return RecordingBatch::Scene; } ///< 場面の束（深度を読み、場面の的に戻す）
        [[nodiscard]] bool IsReplacedByPathTrace() const override { return true; }                        ///< パストレースの視点では描かない（問 5 A）
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"MotionVectorPass"; }

        /// @brief メインの視点の速度の的（このフレームに描いていなければ、前に描いた中身か未作成。作っていなければ nullptr）。
        [[nodiscard]] RenderTarget* FindVelocityTarget() { return m_velocityTarget.IsCreated() ? &m_velocityTarget : nullptr; }

    private:
        /// @brief このフレームに速度の的が要るか（主のスレッドで PrepareFrame が決める）。
        [[nodiscard]] bool IsVelocityRequested() const;

        /// @brief 2 段目: 動いた剛体の速度を描く（1 段目の後、速度の的を描く先に置いたまま呼ぶ）。
        void DrawMovingObjects(RenderContext& context);

        SceneTargetPass* m_sceneTargetPass = nullptr;   ///< 借用
        GraphicsDevice* m_device = nullptr;             ///< 借用（的を作る）
        RenderSystem* m_renderSystem = nullptr;         ///< 借用（途中の的の頼みを読む）
        PipelineStateCache* m_pipelineStates = nullptr; ///< 借用（RenderSystem が持つ）
        std::shared_ptr<Shader> m_cameraShader;         ///< 標準の MotionVectorCamera
        std::shared_ptr<Shader> m_objectShader;         ///< 標準の MotionVectorObject
        RenderTarget m_velocityTarget;                  ///< メインの視点の速度の的（R16G16_FLOAT。深度なし。要るフレームが来てから作る）
        int m_debugTargetIndex = -1;                    ///< 途中の的の一覧の "MotionVectors" の行の番号（Debug だけ。引けるまで -1）
        bool m_isRequested = false;                     ///< このフレームに描くか（PrepareFrame が決める）
    };
} // namespace Engine
