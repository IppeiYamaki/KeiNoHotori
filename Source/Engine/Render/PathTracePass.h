#pragma once

#if ENGINE_DEBUG_TOOLS

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

#include <d3d12.h>
#include <wrl/client.h>

#include "Engine/Graphics/GpuBuffer.h"
#include "Engine/Graphics/RenderTarget.h"
#include "Engine/Graphics/Resources/ImageData.h"
#include "Engine/Render/IRenderPass.h"
#include "Engine/Render/PathTraceConstants.h"
#include "Engine/Render/PathTraceEnergyTable.h"
#include "Engine/Render/PathTraceLightSampling.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class ComputeShader;
    class PipelineStateCache;
    class Shader;

    /// @brief パストレース（Debug の Game と Scene の窓の「表示」の描き方「パストレース（参照）」。計画 plan_future/final_pathtrace.md の PT0〜）。
    /// @note  パストレースの視点（RenderSystem::SetPathTracedView。1 度に 1 つ）だけ、後の束で PathTraceCS を 1 フレームに 1 サンプル流して蓄積（GpuBuffer の float4。RGB の和と、
    ///        w にサンプルの数）に足し、平均を 1 サンプルの Rgba16Float の的に全画面の三角形（PathTraceResolvePS）で書いて、RenderContext::m_sceneColorOverride に入れる
    ///        （PostEffectPass が場面の色の代わりに読む。ブルーム・露出・出口の曲線は、いつものまま掛かる）。場面の物を描くパスは、RenderSystem が飛ばす
    ///        （IRenderPass::IsReplacedByPathTrace）。PT1 は、場面の TLAS（RaytracingScene）にカメラのレイを 1 本飛ばし、当たった点の材質（材質の表。幾何の表の m_pad）
    ///        から、帯の「出す物」（SetOutput。絵か、ラスターの材質の表示と同じ式の値）を出す。PT2 の絵は、太陽と、フレームの全部の点とスポット（視点で
    ///        絞らない。薄めない）の直接光（光ごとに影のレイ 1 本）+ 発光。光の表（PunctualLightRecord の並び。色は × π）は PrepareFrame が CPU の列に作り、
    ///        Draw がリングに書く。PT3 の絵は経路（反射の上限 SetMaxBounceCount、ロシアンルーレット、エネルギーの表（起動のときに CPU で作り、パストレースの
    ///        フレームだけリングに書く）、照り返しが外れたら環境、カメラのレイが外れたら空）。空の式のために、SkyPass と同じ口で自分の SkyCB（b7）を作って置く。
    ///        PT4: 点とスポットの別名の表（PathTraceLightAlias。BuildLights が光の表と一緒に作り、Draw がリングに書く）と、環境の累積和（環境のキューブが
    ///        作り直されたフレームに、PathTraceEnvironmentTableCS を標準の計算のルートシグネチャで 2 回流して自分の GpuBuffer に書く）。帯の「環境の引き方」
    ///        （SetEnvironmentSampling）で、環境の次イベント推定と BSDF のレイの混ぜ方を選ぶ。
    ///        やり直し（サンプルの数を 0 に戻す）: カメラの行列（ビューと投影）か出力の大きさか場面の指紋（PathTraceSceneTables）か光（太陽と光の表）か空と環境
    ///        （SkyCB、環境の光の強さと作った回数、環境光の色。PT3）が変わったとき、描き方か出す物か反射の上限を選び直したとき、RequestReset。
    ///        目標のサンプルの数に届いたら流すのを止め、平均を書くだけにする。蓄積と的は、パストレースの視点の物だけを PrepareFrame で作り、ほかの視点の物は手放す。
    ///        RayQuery（DXR 1.1）の無い GPU では何も作らず、IsAvailable が false（「表示」に項目を出さない。FW12-GPU-008）。
    ///        撮る頼み（F9）のフレームで、メインの視点がパストレースなら、蓄積を自分の読み戻しのバッファへ写す（RenderSystem が GPU を待った後に TryTakeReadback で読み、
    ///        Application が PNG と同じ名前の .pfm に書く。計画の問 T6）。
    ///        Debug と Development だけ（ENGINE_DEBUG_TOOLS。FW12-DBG-001）。
    class PathTracePass final : public IRenderPass {
    public:
        static constexpr std::uint32_t kDefaultTargetSampleCount = 1024; ///< 目標のサンプルの数の既定（推測。収束の速さを見て決め直す）
        static constexpr std::uint32_t kMaxTargetSampleCount = 1u << 20; ///< 目標のサンプルの数の上限（float の w で数えられる範囲より十分小さい）
        static constexpr std::uint32_t kDefaultMaxBounceCount = 8;       ///< 反射の上限の既定（計画の本文。PT3）
        static constexpr std::uint32_t kMaxMaxBounceCount = 64;          ///< 反射の上限の上限（帯のつまみ。試験では 64。計画の問 T26）
        /// 環境の累積和の float の数（行の条件付きの累積和 6 × 64 × 64、周辺の累積和 6 × 64、全体の和 1。PathTraceEnvironment.hlsli の並び。PT4）
        static constexpr std::uint32_t kEnvironmentTableCount = 6u * 64u * 64u + 6u * 64u + 1u;

        PathTracePass() = default;
        ~PathTracePass() override;
        PathTracePass(const PathTracePass&) = delete;
        PathTracePass& operator=(const PathTracePass&) = delete;

        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        void PrepareFrame(const RenderFrame& frame) override;
        void Draw(RenderContext& context) override;
        void OnResize(RenderViewId view, int width, int height) override;
        [[nodiscard]] bool IsDrawnInEditorView() const override { return true; }
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"PathTracePass"; }

        /// @brief パストレースを使えるか（RayQuery のある GPU で、資源を作れた）。
        [[nodiscard]] bool IsAvailable() const { return m_pipelineState != nullptr; }

        /// @brief 今の蓄積のサンプルの数（やり直すと 0。目標に届いたら止まる）。
        [[nodiscard]] std::uint32_t GetSampleCount() const { return m_sampleCount; }

        /// @brief 目標のサンプルの数（1〜kMaxTargetSampleCount。範囲の外は収める）。今の数より小さくすると、その場で止まる（やり直さない）。
        void SetTargetSampleCount(std::uint32_t count);
        [[nodiscard]] std::uint32_t GetTargetSampleCount() const { return m_targetSampleCount; }

        /// @brief やり直してから、最後にサンプルを足したときまでの秒（目標に届いた後は止まる）。
        [[nodiscard]] double GetElapsedSeconds() const { return m_elapsedSeconds; }

        /// @brief 次のフレームで蓄積をやり直す（窓の帯の「やり直す」）。
        void RequestReset() { m_isResetRequested = true; }

        /// @brief 反射の上限（絵の経路が BSDF で向きを引く回数。1〜kMaxMaxBounceCount。範囲の外は収める。変えたらやり直す。窓の帯の「反射の上限」。PT3）。
        void SetMaxBounceCount(std::uint32_t count);
        [[nodiscard]] std::uint32_t GetMaxBounceCount() const { return m_maxBounceCount; }

        /// @brief 環境の引き方（窓の帯の「環境の引き方」。変えたらやり直す。PT4。計画の問 T32）。
        void SetEnvironmentSampling(PathTraceEnvironmentSampling sampling);
        [[nodiscard]] PathTraceEnvironmentSampling GetEnvironmentSampling() const { return m_environmentSampling; }

        /// @brief 出す物（窓の帯の「出す物」。変えたらやり直す。計画の問 T10）。
        void SetOutput(PathTraceOutput output);
        [[nodiscard]] PathTraceOutput GetOutput() const { return m_output; }

        /// @brief 撮る頼みのフレームに写した蓄積を読み、平均（線形の RGB の float。上の行から）にする（GPU がそのフレームを終えた後に呼ぶ。RenderSystem::Draw の終わり）。
        /// @return 写していなければ std::nullopt。読めなければ Error を出して std::nullopt
        [[nodiscard]] std::optional<HdrImageData> TryTakeReadback();

    private:
        /// @brief 視点ごとの蓄積と平均の的（パストレースの視点の物だけ持つ）。
        struct ViewResources final {
            std::unique_ptr<GpuBuffer> m_accumulation; ///< RGB の和と、w にサンプルの数（画素の数の float4）
            RenderTarget m_average;                    ///< 平均（Rgba16Float、深度なし、1 サンプル）
            int m_width = 0;                           ///< その視点の出力の大きさ（OnResize で覚える。作る大きさ）
            int m_height = 0;
        };

        /// @brief カメラと大きさと場面と外れたレイの色と光の指紋（変わったらやり直す）。
        struct Fingerprint final {
            Matrix m_view;
            Matrix m_projection;
            std::uint32_t m_width = 0;
            std::uint32_t m_height = 0;
            std::uint64_t m_scene = 0; ///< 場面の指紋（PathTraceSceneTables::m_fingerprint。PT1）
            std::array<float, 4> m_background{}; ///< 外れたレイの色（RenderView::m_clearColor。平均に入るので、変わったらやり直す。PT1）
            std::uint64_t m_lights = 0;          ///< 光の指紋（太陽と光の表のバイト列のハッシュ。PT2）
            std::uint64_t m_environment = 0;     ///< 空と環境の指紋（SkyCB のバイト列、環境の光の強さと作った回数、環境光の色。PT3）
        };

        [[nodiscard]] bool CreateRootSignature();
        [[nodiscard]] bool CreatePipelineState(const std::filesystem::path& shaderDirectory);
        /// @brief view の蓄積と的を、覚えた大きさで作る（作ってあって大きさが同じなら何もしない）。作り直したら true を返す outRecreated を立てる。
        [[nodiscard]] bool EnsureViewResources(RenderViewId view, bool& outRecreated);
        void ReleaseViewResources(RenderViewId view);
        /// @brief 蓄積を読み戻しのバッファへ写す命令を記録する（バッファは大きさが変わったときに作り直す）。
        void RecordReadback(RenderContext& context, ViewResources& resources);
        void Reset();
        /// @brief フレームの光から、パストレースの光（太陽と光の表と別名の表と、その指紋）を作る（PrepareFrame。PT2・PT4）。
        void BuildLights(const RenderFrame& frame);
        /// @brief 環境の累積和を、今の環境のキューブから作る命令を記録する（環境の作った回数が前に作ったときと違うときだけ。PT4）。
        /// @return 今のキューブの累積和があるか（作れなかったら false）
        [[nodiscard]] bool UpdateEnvironmentTable(RenderContext& context, std::uint64_t environmentBuildCount);

        GraphicsDevice* m_device = nullptr;
        RenderSystem* m_renderSystem = nullptr;
        PipelineStateCache* m_pipelineStates = nullptr;
        std::shared_ptr<Shader> m_resolveShader;
        Microsoft::WRL::ComPtr<ID3D12RootSignature> m_rootSignature;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_pipelineState;
        std::array<ViewResources, static_cast<std::size_t>(RenderViewId::Count)> m_views;
        std::optional<RenderViewId> m_activeView; ///< 前のフレームに蓄積していた視点（替わったらやり直す）
        std::optional<Fingerprint> m_fingerprint;  ///< 前にサンプルを足したときの指紋
        std::uint32_t m_sampleCount = 0;
        std::uint32_t m_targetSampleCount = kDefaultTargetSampleCount;
        PathTraceOutput m_output = PathTraceOutput::Image;
        std::uint32_t m_maxBounceCount = kDefaultMaxBounceCount;
        PathTraceEnvironmentSampling m_environmentSampling = PathTraceEnvironmentSampling::Mis;
        std::shared_ptr<ComputeShader> m_environmentTableShader;     ///< 環境の累積和を作る計算シェーダー（作れなければ、環境は BSDF のレイだけ。PT4）
        std::unique_ptr<GpuBuffer> m_environmentTable;               ///< 環境の累積和（float × kEnvironmentTableCount。区切りの外では COMMON）
        std::optional<std::uint64_t> m_environmentTableBuildCount;   ///< 累積和を作ったときの環境の作った回数（無ければ、まだ作っていない）
        PathTraceEnergyTable m_energyTable; ///< エネルギーの表（Initialize で 1 回作る。PT3）
        bool m_isResetRequested = true;
        std::chrono::steady_clock::time_point m_resetTime;
        double m_elapsedSeconds = 0.0;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_readbackBuffer; ///< 撮る頼みのフレームの写し先（読み戻しのヒープ。大きさが変わったら作り直す）
        std::uint64_t m_readbackBytes = 0;
        std::uint32_t m_readbackWidth = 0;
        std::uint32_t m_readbackHeight = 0;
        bool m_isReadbackRecorded = false; ///< 写す命令を記録して、まだ読んでいないか
        bool m_hasWarnedResourceFailure = false;
        std::vector<PunctualLightRecord> m_lightRecords; ///< 光の表（フレームの使える点とスポットの全部。登録の順。色は × π。毎フレーム使い回す。PT2）
        Vector3 m_sunToLight;                            ///< 太陽への向き（長さ 1）
        Vector3 m_sunIrradiance;                         ///< 太陽の色 × 強さ × π
        std::uint64_t m_lightFingerprint = 0;            ///< 太陽と光の表のハッシュ
        std::vector<float> m_lightWeights;               ///< 光の表と同じ並びの、別名の表の重み（毎フレーム使い回す。PT4）
        std::vector<PathTraceLightAlias> m_lightAliases; ///< 光の表と同じ並びの別名の表（PT4。計画の問 T31）
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
