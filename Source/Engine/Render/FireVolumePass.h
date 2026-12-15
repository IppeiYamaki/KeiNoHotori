#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

#include "Engine/Graphics/ComputeTexture.h"
#include "Engine/Graphics/GpuReadback.h"
#include "Engine/Graphics/GpuReadbackTicket.h"
#include "Engine/Render/FireVolumeItem.h"
#include "Engine/Render/IRenderPass.h"

namespace Engine {
    class ComputeShader;
    class GpuBuffer;
    class GraphicsDevice;
    class PipelineStateCache;
    class SceneTargetPass;
    class Shader;

    /// @brief 体積の火の流体を GPU で計算し、体積を描くパス（LT12 の plan09/final_photo_fire.md の F1・F2）。Debug では断面も描く。
    /// @note  格子の 3D テクスチャは、火の要求が初めて積まれたフレームの前（PrepareFrame）に作る。火の無いアプリは GPU のメモリーを使わない。
    ///        Draw は視点ごとに呼ばれるが、計算は要求の番号（m_stepSerial）ごとに 1 回だけ流す。火の箱が見えない視点では流さない。
    ///        計算の刻みは Component の値（既定 30 回/秒）。描くときは、1 つ前の刻みの場（m_scalars[1]。温度・燃料・煙を運ぶ段だけが書く）と今の場を、
    ///        刻みの間の進み（FireVolumeItem::m_stepBlend）で混ぜる（2026-12-10）。
    ///        1 フレームに描く火は 1 つ（2 つ目の要求は Warn を 1 回出して無視する）。
    ///        描き方（F2）: 場面の深度をカメラからの距離に写し（全解像度）、半分の解像度で火の箱の中を歩いて温度から光る色を足し（黒体の色の表。発光だけ）、
    ///        深度を見た 4 点の混ぜで全解像度へ戻して、場面の的へ加算で足す（ブルームは PostEffectPass がそのまま掛ける）。場面の的に描かないフレーム
    ///        （SceneTargetPass が的を返さない）と、多重サンプルで深度の解決の的が無い視点では描かない。視点ごとの 2 枚の的も PrepareFrame で作る。
    class FireVolumePass final : public IRenderPass {
    public:
        /// @param sceneTargetPass 場面の的のパス（借用。深度を読むため。このパスより長く生きること）
        explicit FireVolumePass(SceneTargetPass& sceneTargetPass);
        ~FireVolumePass() override;
        FireVolumePass(const FireVolumePass&) = delete;
        FireVolumePass& operator=(const FireVolumePass&) = delete;

        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        void PrepareFrame(const RenderFrame& frame) override;
        void Draw(RenderContext& context) override;
        [[nodiscard]] bool IsDrawnInEditorView() const override { return true; }
        [[nodiscard]] bool IsReplacedByPathTrace() const override { return true; } ///< パストレースの視点では描かない（PT0）
        /// @brief 視点の出力の大きさを覚える（描く的は、火があるフレームの前の PrepareFrame で作り直す）。
        void OnResize(RenderViewId view, int width, int height) override;
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"FireVolumePass"; }

    private:
        /// @brief 計算シェーダーの番号。
        enum ComputeStage : std::size_t {
            kStageClear,
            kStageAdvectScalars,
            kStageAdvectVelocity,
            kStageCurl,
            kStageForces,
            kStageDivergence,
            kStagePressure,
            kStageProject,
            kStageCount,
        };

        /// @brief 格子の 3D テクスチャを作る（作れなければ全部を手放す）。
        [[nodiscard]] bool CreateGrid();
        /// @brief 格子を 0 にする。
        void RecordClear(RenderContext& context);
        /// @brief 刻みを 1 つ進める（圧力は pressureIterations 回解く）。
        void RecordStep(RenderContext& context, const FireVolumeStepCB& constants, std::uint32_t pressureIterations);
        /// @brief 断面を描く（Debug の欄で選んだときだけ）。
        void DrawSlice(RenderContext& context, const FireVolumeItem& item);

        /// @brief 前の熱の読み戻しが済んでいれば Component の入れ物へ書き（どの視点でも）、shouldRecord なら新しい頼みを出す（刻みを進めた視点だけ。H4）。
        void UpdateHeat(RenderContext& context, const FireVolumeItem& item, bool shouldRecord);

        /// @brief 火の粉を進める（フレームごとに 1 回。経った時間は FireVolumeItem::m_frameSeconds。H5）。
        void UpdateSparks(RenderContext& context, const FireVolumeItem& item);

        /// @brief 火の粉を描く（どの視点でも。H5）。
        void DrawSparks(RenderContext& context, const FireVolumeItem& item);

        /// @brief 体積を描く（深度の写し → 半分の解像度のレイマーチ → 全解像度へ戻して加算）。
        void DrawVolume(RenderContext& context, const FireVolumeItem& item);

        /// @brief 視点 1 つ分の描く的（全解像度の距離と、半分の解像度の火の色と距離）。
        struct ViewTextures final {
            std::unique_ptr<ComputeTexture> m_distance; ///< カメラからの距離（R32Float。全解像度）
            std::unique_ptr<ComputeTexture> m_color;    ///< 火の光と透過（R16G16B16A16Float。半分の解像度）
            std::unique_ptr<ComputeTexture> m_halfDistance; ///< 半分の解像度の距離（R32Float）
            int m_width = 0;                            ///< 作った全解像度の幅（0 はまだ作っていない）
            int m_height = 0;
            int m_requestedWidth = 0;                   ///< OnResize で知らされた大きさ（0 はまだ知らない）
            int m_requestedHeight = 0;
            bool m_hasWarnedCreateFailure = false;      ///< 作れなかったことを Warn で知らせたか
        };

        /// @brief 知らされた大きさで、視点の描く的を作る（大きさが同じなら何もしない。フレームの外で呼ぶ）。
        void PrepareViewTextures(ViewTextures& textures, RenderViewId view);

        SceneTargetPass* m_sceneTargetPass = nullptr; ///< 借用
        GraphicsDevice* m_device = nullptr;           ///< 借用
        PipelineStateCache* m_pipelineStates = nullptr; ///< 借用（RenderSystem の物）
        std::shared_ptr<const Shader> m_sliceShader;
        std::shared_ptr<const Shader> m_compositeShader;   ///< 全解像度へ戻して足す（FullScreenVS + FireVolumeCompositePS）
        std::shared_ptr<ComputeShader> m_depthShader;      ///< 深度を距離に写す
        std::shared_ptr<ComputeShader> m_raymarchShader;   ///< 半分の解像度のレイマーチ
        std::shared_ptr<ComputeShader> m_heatShader;       ///< 熱を群ごとに足す（H4）
        std::shared_ptr<ComputeShader> m_sparkShader;      ///< 火の粉を進める（H5）
        std::shared_ptr<const Shader> m_sparkDrawShader;   ///< 火の粉を描く（H5）
        std::unique_ptr<GpuBuffer> m_sparkBuffer;          ///< 火の粉（32 バイト × kFireVolumeSparkCount。PrepareFrame で 0 の中身で作る）
        std::unique_ptr<GpuBuffer> m_heatBuffer;           ///< 群ごとの熱の和（float4 × kFireVolumeHeatGroupCount。PrepareFrame で作る）
        std::unique_ptr<GpuBuffer> m_blueNoiseBuffer;      ///< 歩きの始めをずらす青いノイズの表（float × kFireVolumeBlueNoiseSize の 2 乗。PrepareFrame で 1 回作る。読むだけ）
        bool m_hasBlueNoiseCreationFailed = false;          ///< 青いノイズの表を作れなかったか（作れなければ画素の位置の式でずらす）
        std::uint64_t m_lastSparkFrameSerial = 0;           ///< 最後に火の粉を進めた番号（FireVolumeItem::m_frameSerial）
        GpuReadback m_heatReadback;                         ///< 熱の読み戻し
        GpuReadbackTicket m_heatTicket;                     ///< 読み戻しを待っている札（無ければ札なし）
        std::weak_ptr<FireVolumeHeatFeedback> m_heatTarget; ///< 札の結果を書く先（Component が消えていれば書かない）
        std::uint32_t m_heatFrame = 0;                      ///< 熱を集める間隔を数える
        bool m_hasHeatCreationFailed = false;               ///< 熱のバッファを作れなかったか（毎フレーム作り直さない）
        bool m_hasSparkCreationFailed = false;              ///< 火の粉のバッファを作れなかったか（同じ）
        bool m_needsSparkReset = false;                     ///< 火の粉を全部消す必要があるか（持ち主が替わって格子を 0 に戻したとき）
        std::array<std::array<float, 4>, kFireVolumeBlackbodyTableSize> m_blackbody{}; ///< 色の表（Initialize で 1 回作る）
        std::array<ViewTextures, 2> m_viewTextures;        ///< 視点ごとの描く的（RenderViewId の順）
        std::array<std::shared_ptr<ComputeShader>, kStageCount> m_computeShaders;
        std::array<std::unique_ptr<ComputeTexture>, 2> m_velocity; ///< 速度（2 枚を交互に使う。[0] が今の値）
        std::array<std::unique_ptr<ComputeTexture>, 2> m_scalars;  ///< R 温度、G 燃料、B 煙（2 枚を交互に使う。[0] が今の値。[1] は 1 つ前の刻みの値で、描く側が刻みの間を混ぜるのに読む）
        std::unique_ptr<ComputeTexture> m_curl;                    ///< 渦
        std::unique_ptr<ComputeTexture> m_pressure;                ///< 圧力（前の刻みの値から解き始める）
        std::unique_ptr<ComputeTexture> m_divergence;              ///< 発散
        std::uint64_t m_activeVolumeId = 0;   ///< 今の格子の中身の持ち主（Component の番号）
        std::uint64_t m_lastStepSerial = 0;   ///< 最後に計算した番号
        bool m_needsClear = false;            ///< 格子を 0 に戻す必要があるか
        bool m_hasCreationFailed = false;     ///< 格子を作れなかったか（毎フレーム作り直さない）
        bool m_hasWarnedMultiple = false;     ///< 2 つ目の火の Warn を出したか
    };
} // namespace Engine
