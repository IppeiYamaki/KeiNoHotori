#pragma once

#include <cstdint>
#include <memory>

#include "Engine/Graphics/GpuReadback.h"
#include "Engine/Render/GpuParticleHits.h"
#include "Engine/Render/IRenderPass.h"

namespace Engine {
    class ComputeShader;
    class GpuBuffer;
    class GraphicsDevice;
    class PipelineStateCache;
    class RenderTarget;
    class SceneTargetPass;
    class Shader;

    /// @brief GPU の粒の土台（濡れの仕組みの wt4 で作り、R の雨と雪が後で種類を足して乗る。計画の問 H7・W4-1 の A）。粒の列（kGpuParticleCapacity 枠）を持ち、
    ///        メインの視点で 1 フレームに 1 回進め（GpuParticleUpdateCS。場面の深度で滴を面に当てる）、どの視点にも板で描く（GpuParticleVS / PS。アルファで混ぜる）。
    /// @note  粒を生むのは、ほかのパスの計算シェーダー（GpuParticles.hlsli の EmitGpuParticle。濡れの仕組みの流れの計算など）。生むパスは、このパスより前の束か
    ///        前の順で、Get* のバッファを UAV へ移して生み、COMMON へ戻し、MarkEmitted を呼ぶ（このパスは、最後に生まれてから kIdleFrames の間だけ進めて描く）。
    ///        当たり（面に当たった点）と生めなかった数は、kHitReadbackInterval フレームごとに読み戻し（数フレーム遅れる）、SetHitTarget で渡された入れ物に足す
    ///        （火の熱と同じ形。入れ物の持ち主が消えていれば捨てる）。列は Initialize で作る（全部で 0.6 MB ほど。枠 16,384。天気の見た目の w2）。後の束（Main）の ParticlePass の後に置く。
    class GpuParticlePass final : public IRenderPass {
    public:
        /// @param sceneTargetPass 場面の的のパス（借用。深度を読むため。このパスより長く生きること）
        explicit GpuParticlePass(SceneTargetPass& sceneTargetPass);
        ~GpuParticlePass() override;
        GpuParticlePass(const GpuParticlePass&) = delete;
        GpuParticlePass& operator=(const GpuParticlePass&) = delete;

        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        void PrepareFrame(const RenderFrame& frame) override;
        void Draw(RenderContext& context) override;
        [[nodiscard]] bool IsDrawnInEditorView() const override { return true; }
        [[nodiscard]] bool IsReplacedByPathTrace() const override { return true; } ///< パストレースの視点では描かない（PT0）
        void OnResize([[maybe_unused]] RenderViewId view, [[maybe_unused]] int width, [[maybe_unused]] int height) override {}
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"GpuParticlePass"; }

        /// @brief 列ができているか（Initialize が済み、バッファを作れた）。false の間は、生む側も生まない。
        [[nodiscard]] bool IsReady() const { return m_particles != nullptr; }

        /// @brief 粒の列・空きの列・当たりの列（頭に空きの数を持つ。生む側が UAV へ移して、EmitGpuParticle に渡す。IsReady のときだけ呼ぶ）。
        [[nodiscard]] GpuBuffer& GetParticles() const { return *m_particles; }
        [[nodiscard]] GpuBuffer& GetFreeList() const { return *m_freeList; }
        [[nodiscard]] GpuBuffer& GetHits() const { return *m_hits; }

        /// @brief このフレームに粒を生む命令を記録した（進めて描くのを、最後に生まれてから kIdleFrames の間続ける）。
        void MarkEmitted() { m_lastEmitFrame = m_frameSerial; }

        /// @brief このフレームに柔らかい縁の種類（霧・密なしぶき・泡の輪。IsGpuParticleSoftKind）を生む命令を記録した（2 回目の描画を、最後に生まれてから
        ///        kSoftIdleFrames の間続ける）。MarkEmitted も呼ぶ。
        void MarkSoftEmitted() {
            MarkEmitted();
            m_lastSoftEmitFrame = m_frameSerial;
        }

        /// @brief 最後に柔らかい縁の種類が生まれてから、2 回目の描画を続けるフレームの数（霧の一番長い命より長く）。
        static constexpr std::uint64_t kSoftIdleFrames = 600;

        /// @brief 柔らかい縁（2 回目の描画）を使うか。内蔵の GPU は使わず、柔らかい縁の種類も 1 回目に深度で比べて描く（Iris Xe で、W の滝 2 本の場面の GpuParticlePass が
        ///        柔らかい縁で 0.3 → 1.55 ms になり、滝の粒の決まり 1.0 ms を超えたため。R の水しぶき）。
        [[nodiscard]] static bool IsSoftParticleEnabled(const GraphicsDevice& device);

        /// @brief 当たりと生めなかった数を書く入れ物を決める（借用しない。持ち主が消えれば捨てる）。生む側が毎フレーム渡す。
        void SetHitTarget(const std::shared_ptr<GpuParticleHitFeedback>& target) { m_hitTarget = target; }

        /// @brief 最後に生まれてから、進めて描くのを続けるフレームの数（粒の一番長い命より長く）。
        static constexpr std::uint64_t kIdleFrames = 600;

        /// @brief 当たりを読み戻す間隔（フレーム）。
        static constexpr std::uint64_t kHitReadbackInterval = 4;

    private:
        /// @brief 粒を進める（メインの視点で 1 フレーム 1 回。深度が読めれば当てる）。当たりの読み戻しも、ここで記録する。
        void Update(RenderContext& context);

        /// @brief 読み戻しが済んでいれば、入れ物へ足す。
        void PollHits();

        /// @brief 粒を描く（その視点の的へ）。1 回目は柔らかい縁でない種類を深度で比べて、2 回目は柔らかい縁の種類を色だけを置いて場面の深度を読んで描く（R の水しぶき）。
        void DrawParticles(RenderContext& context);

        /// @brief 1 回分を描く（isSoftPass なら、depthSource の深度を読む。描く先と深度の状態は呼ぶ側が置く）。
        void DrawParticlePass(RenderContext& context, bool isSoftPass, const RenderTarget* depthSource);

        GraphicsDevice* m_device = nullptr;              ///< 借用
        PipelineStateCache* m_pipelineStates = nullptr;  ///< 借用
        SceneTargetPass* m_sceneTargetPass = nullptr;    ///< 借用
        std::shared_ptr<ComputeShader> m_updateShader;   ///< GpuParticleUpdateCS
        std::shared_ptr<Shader> m_drawShader;            ///< GpuParticleVS / PS
        std::unique_ptr<GpuBuffer> m_particles;          ///< 粒の列（kGpuParticleStride × kGpuParticleCapacity）
        std::unique_ptr<GpuBuffer> m_freeList;           ///< 空きの列（uint × kGpuParticleCapacity）
        std::unique_ptr<GpuBuffer> m_hits;               ///< 当たりの列（頭 16 バイト（当たりの数、生めなかった数、空きの数）+ float4 × kGpuParticleMaxHits）
        GpuReadback m_hitReadback;                       ///< 当たりの読み戻し
        GpuReadbackTicket m_hitTicket;                   ///< 読み戻しを待っている札
        std::weak_ptr<GpuParticleHitFeedback> m_hitTarget;        ///< 次に記録する読み戻しの書く先
        std::weak_ptr<GpuParticleHitFeedback> m_pendingHitTarget; ///< 待っている札の結果の書く先
        std::uint64_t m_frameSerial = 0;                 ///< PrepareFrame ごとに増える番号
        std::uint64_t m_lastSoftEmitFrame = 0;           ///< 最後に柔らかい縁の種類を生んだフレーム（0 は一度も無い）
        std::uint64_t m_lastEmitFrame = 0;               ///< 最後に粒を生んだフレーム（0 は一度も無い）
        std::uint64_t m_lastUpdateFrame = 0;             ///< 最後に進めたフレーム（1 フレーム 1 回だけ進める）
        std::uint64_t m_updateCount = 0;                 ///< 進めた回数（読み戻しの間隔に使う）
        bool m_hasWarnedFull = false;                    ///< 空きが無くて生めなかった Warn を出したか
    };
} // namespace Engine
