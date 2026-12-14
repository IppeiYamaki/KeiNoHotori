#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <unordered_map>
#include <vector>

#include "Engine/Graphics/ConstantBuffer.h"
#include "Engine/Graphics/RenderTarget.h"
#include "Engine/Render/IRenderPass.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    class AtmosphereTables;
    class GpuBuffer;
    class PipelineStateCache;
    class SceneTargetPass;
    class Shader;
    struct WaterItem;
    struct WaterfallItem;

    /// @brief 水面（WaterSurface の WaterItem）を描くパス（9 の段の 9e2w の c①・c③）。AtmospherePass の後、TransparentPass の前に置く（問 11 の A。
    ///        水は場面の色の写しを読むので、透明の物より先に 1 回で描く。透明の物は水の上に混ざる）。AddStandardRenderPasses が、SceneTargetPass を借りて足す。
    /// @note  水の要求が無いフレームは、D3D12 を 1 回も呼ばず、資源も PSO も作らない（絵は前とビットまで同じ）。
    ///        描き方: 1. CPU の点の要求は、Component ごとの StructuredBuffer へ、点が変わったフレームだけ写す（作るのは PrepareFrame。フレームの外）。
    ///                2. 場面の色の写しを作る（1 サンプルなら CopyResource、多重サンプルなら ResolveSubresource で、自分の写しへ）。
    ///                3. 水面ごとに、頂点のバッファを置かずに 枡の数 × 6 頂点を描く（WaterVS が高さ場から置く）。深度は置かず、WaterPS が場面の深度と比べて
    ///                   物の後ろを捨てる。色は混ぜずに書く（屈折と水際は写しの色から作る）。
    ///        値は MaterialCB（b2）の欄に詰めて渡し（WaterSurface.hlsli の先頭の並び）、空の反射のために SkyCB（b7）も置く。水は深度を書かないので、
    ///        水の中の透明の物は水の上に描かれる（問 11 の A で許した見え方）。
    ///        滝（WaterfallItem。9e2w の c⑤。問 c5-2 の A）: 水面の後に、滝ごとに 横 × 縦 の枡の帯を 2 層（頂点のバッファを置かずに WaterfallVS が放物線の道に
    ///        置く）、アルファで混ぜて描く（場面の色の写しと深度を水面と分け合う）。滝つぼの当たる線（kMaxWaterfallImpacts 本まで）は、視点ごとの小さな
    ///        StructuredBuffer に写して水面のシェーダーへ渡し、水面がその周りに泡と波立ちを足す（線が無いフレームは数 0 で、水面の絵は前とビットまで同じ）。
    class WaterPass final : public IRenderPass {
    public:
        /// @param sceneTargetPass 場面の的を持つパス（借用。同じ RenderSystem に、このパスより前に足す）
        explicit WaterPass(SceneTargetPass& sceneTargetPass);
        ~WaterPass() override; ///< Finalize を呼ぶ（CPP-OWN-004）
        WaterPass(const WaterPass&) = delete;
        WaterPass& operator=(const WaterPass&) = delete;

        /// @brief 標準の Water のシェーダーと PSO の表と大気の表を借りる（PSO と資源は、水の要求が初めて積まれたフレームに作る）。
        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        /// @brief 水の要求を見て、点のバッファと場面の色の写しを作る（フレームの外）。このフレームに積まれなかった Component の点のバッファは手放す。
        void PrepareFrame(const RenderFrame& frame) override;
        void Draw(RenderContext& context) override;
        /// @brief 視点の出力の大きさを覚える（色の写しは、水があるフレームの前の PrepareFrame で作り直す）。
        void OnResize(RenderViewId view, int width, int height) override;
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"WaterPass"; }
        /// @brief 編集用の視点（Debug の Scene の窓）にも描く。
        [[nodiscard]] bool IsDrawnInEditorView() const override { return true; }
        [[nodiscard]] RecordingBatch GetRecordingBatch() const override { return RecordingBatch::Scene; } ///< 場面の束（霞と透明の物の間）

        /// @brief 水面に渡す滝つぼの当たる線の数の上限（WaterPS が 1 画素ごとに全部を見る）。
        static constexpr std::uint32_t kMaxWaterfallImpacts = 8;
        /// @brief 滝 1 本の幕の頂点の数（横 24 × 縦 40 の枡 × 6 頂点。Waterfall.hlsli の WATERFALL_COLUMNS と WATERFALL_ROWS と合わせる）と層の数
        ///        （内蔵の GPU は、前の砕けた層を描かず 1 層。大きな滝は画面を広く覆い、画素の仕事が重い）。
        static constexpr std::uint32_t kWaterfallVertexCount = 24 * 40 * 6;
        static constexpr std::uint32_t kWaterfallLayerCount = 2;
        static constexpr std::uint32_t kIntegratedWaterfallLayerCount = 1;

        /// @brief 滝つぼの当たる線を、水面のシェーダーが読む並び（線 1 本は Vector4 × 2。WaterSurface.hlsli の説明）に詰める（kMaxWaterfallImpacts 本まで。テスト用に公開する）。
        [[nodiscard]] static std::vector<Vector4> MakeWaterfallImpacts(std::span<const WaterfallItem> waterfalls);

    private:
        /// @brief Component ごとの、CPU の点の GPU の写し。
        struct SampleBuffer {
            std::unique_ptr<GpuBuffer> m_buffer;
            std::uint64_t m_uploadedRevision = 0; ///< 写した点の番号（0 はまだ写していない）
            std::uint32_t m_count = 0;
            bool m_isUsed = false; ///< このフレームに積まれたか
        };
        /// @brief 視点ごとの場面の色の写し。
        struct ViewCopy {
            RenderTarget m_color;
            int m_requestedWidth = 0;
            int m_requestedHeight = 0;
            bool m_hasFailed = false;
            std::unique_ptr<GpuBuffer> m_impacts;      ///< 滝つぼの当たる線（視点ごと。2 つの視点の束が同じバッファを同時に書かないように）
            std::vector<Vector4> m_uploadedImpacts;    ///< 最後に写した中身（同じなら写さない）
        };

        SceneTargetPass* m_sceneTargetPass = nullptr;
        GraphicsDevice* m_device = nullptr;
        std::shared_ptr<Shader> m_shader;            ///< 標準の Water（1 サンプルの場面）
        std::shared_ptr<Shader> m_multisampleShader; ///< 標準の WaterMs（多重サンプルの場面。深度のサンプル 0 を直に読む）
        std::shared_ptr<Shader> m_waterfallShader;            ///< 標準の Waterfall（滝の幕。9e2w の c⑤）
        std::shared_ptr<Shader> m_waterfallMultisampleShader; ///< 標準の WaterfallMs
        std::vector<Vector4> m_impacts;                       ///< このフレームの滝つぼの当たる線（PrepareFrame が作る）
        PipelineStateCache* m_pipelineStates = nullptr;
        const AtmosphereTables* m_atmosphereTables = nullptr;
        std::unordered_map<std::uint64_t, SampleBuffer> m_sampleBuffers;
        std::array<ViewCopy, 2> m_viewCopies; ///< 視点ごとの色の写し（RenderViewId の順。メインと編集用）
        ConstantBuffer<MaterialCB> m_materialConstants;
        ConstantBuffer<SkyCB> m_skyConstants;
    };
} // namespace Engine
