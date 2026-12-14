#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

#include "Engine/Render/IRenderPass.h"
#include "Engine/Render/WetnessFlowItem.h"

namespace Engine {
    class ComputeShader;
    class GpuParticlePass;
    class GraphicsDevice;
    class PipelineStateCache;

    /// @brief 頂点ごとの水と流れ（濡れの仕組みの wt2）を GPU で進めるパス。場面の束の、不透明の物より前に置く（同じ束の頂点のシェーダーが、描く水を読む）。
    /// @note  要求（WetnessFlowItem。流れを on にした Wetness が積む）ごとに、初めのフレームの前（PrepareFrame）にバッファを作り、初めの 1 回に同じ位置の頂点を
    ///        まとめ（WetnessFlowClearCS → WeldCS → RepresentCS → ValenceCS）、毎フレーム（メインの視点だけ。1 フレームに 1 回）位置 → 渡す → 足す → 写すの
    ///        4 つの計算を流す（WetnessFlowCommon.hlsli の頭の注釈。位置の段は、筋の模様の流れの下の向きも書く。wt3）。足す段は、下の縁で溢れた水を
    ///        溜め、GpuParticlePass の粒の列に滴を生む（wt4）。スキンの行は、そのフレームのアップロードのリングに写して読む。描く水のバッファは、計算の後に
    ///        COMMON へ戻し、頂点のシェーダーが物の表の番号で読む（GpuBuffer の決まり）。
    class WetnessFlowPass final : public IRenderPass {
    public:
        /// @param gpuParticles GPU の粒の土台（借用。滴を生む。このパスより長く生きること。wt4）
        explicit WetnessFlowPass(GpuParticlePass& gpuParticles);
        ~WetnessFlowPass() override;
        WetnessFlowPass(const WetnessFlowPass&) = delete;
        WetnessFlowPass& operator=(const WetnessFlowPass&) = delete;

        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        void PrepareFrame(const RenderFrame& frame) override;
        void Draw(RenderContext& context) override;
        [[nodiscard]] RecordingBatch GetRecordingBatch() const override { return RecordingBatch::Scene; }
        void OnResize([[maybe_unused]] RenderViewId view, [[maybe_unused]] int width, [[maybe_unused]] int height) override {}
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"WetnessFlowPass"; }

    private:
        /// @brief 計算シェーダーの番号。
        enum Stage : std::size_t {
            kStageClear,
            kStageWeld,
            kStageRepresent,
            kStageValence,
            kStagePositions,
            kStageTransfer,
            kStageApply,
            kStageResolve,
            kStageCount,
        };

        /// @brief 1 つの要求の計算を流す（初めの 1 回が済んでいなければ、先に流す）。
        void RecordItem(RenderContext& context, const WetnessFlowItem& item);

        /// @brief 1 つの段を流す（群の数は count を kWetnessFlowGroupSize で割って切り上げる）。
        /// @return 流せたら true
        [[nodiscard]] bool Dispatch(RenderContext& context, Stage stage, std::span<const std::byte> constants, std::span<const std::uint32_t> indices, std::uint32_t count);

        GraphicsDevice* m_device = nullptr;                                  ///< 借用
        GpuParticlePass* m_gpuParticles = nullptr;                           ///< 借用（滴の粒の列。wt4）
        PipelineStateCache* m_pipelineStates = nullptr;                      ///< 借用
        std::array<std::shared_ptr<ComputeShader>, kStageCount> m_shaders{}; ///< 段ごとの計算シェーダー
        std::uint64_t m_frameSerial = 0;                                     ///< PrepareFrame ごとに増える番号（1 フレームに 1 回だけ流すため）
    };
} // namespace Engine
