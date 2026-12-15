#pragma once

#include <array>
#include <cstdint>
#include <memory>

#include "Engine/Graphics/GpuDescriptorHeap.h"
#include "Engine/Graphics/HiZOcclusion.h"
#include "Engine/Graphics/ResourceStateTracker.h"
#include "Engine/Render/IRenderPass.h"
#include "Engine/Render/RenderFrame.h"

namespace Engine {
    class ComputeShader;
    class GraphicsDevice;
    class PipelineStateCache;
    class RenderSystem;
    class SceneTargetPass;
    class OcclusionCulling;

    /// @brief このフレームのメインの視点の深度の山（HiZPass::FindFrame の結果。草木のカリングが読む）。
    struct HiZFrame final {
        HiZTestParams m_params;                  ///< 試しの値（その山を作ったフレームのビューと射影）
        std::uint32_t m_srvIndex = 0;            ///< 山の SRV（全部の段。Texture2D<float>）の枡の番号
        TrackedResource* m_pyramid = nullptr;    ///< 山の資源（借用。読む側が NON_PIXEL_SHADER_RESOURCE へ移すのに使う。途中の的の窓が状態を変えることがある）
    };

    /// @brief メインの視点の場面の深度から、深度の山（Hi-Z。R32_FLOAT のミップの絵）を計算シェーダーで作るパス（DOD-2 の ⑦）。
    /// @note  位置は不透明のパスの後・草木のパスの前（場面の束）。不透明の 2 段目のパス（⑪）は、後で山の後ろに足す。
    ///        段 0 は画面の半分（切り上げ）を 2 の冪に広げた大きさで、場面の深度の 2 × 2 の画素の全部のサンプルの最大（多重サンプルは HiZBuildDepthMsaaCS、
    ///        1 サンプルは HiZBuildDepthCS）。段 1 からは前の段の 2 × 2 の最大（HiZDownsampleCS）。決まりは Graphics/HiZOcclusion.h。
    ///        作らないフレーム（遮蔽の試しが切ってある、試す物（草木）が無い、射影が透視でない、編集用の視点）は、FindFrame が nullptr を返し、読む側は試さない。
    ///        山は視点ごとに 2 枚で、最後に作った方でない 1 枚に作る（DOD-2 の ⑪。全部の段を一斉に遷移する）。作る間は UNORDERED_ACCESS、作った後は
    ///        NON_PIXEL_SHADER_RESOURCE。場面の深度は、作る間だけ
    ///        NON_PIXEL_SHADER_RESOURCE にして、DEPTH_WRITE に戻す。
    class HiZPass final : public IRenderPass {
    public:
        /// @param occlusion 遮蔽のカリング（借用。nullptr なら草木だけのために、メインの視点の山を作る）
        explicit HiZPass(SceneTargetPass& sceneTargetPass, const OcclusionCulling* occlusion = nullptr) : m_sceneTargetPass(&sceneTargetPass), m_occlusion(occlusion) {}
        ~HiZPass() override; ///< Finalize を呼ぶ（CPP-OWN-004）

        HiZPass(const HiZPass&) = delete;
        HiZPass& operator=(const HiZPass&) = delete;

        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        void Draw(RenderContext& context) override;
        void OnResize([[maybe_unused]] RenderViewId view, [[maybe_unused]] int width, [[maybe_unused]] int height) override {} ///< 山は Draw が出力の大きさで作り直す
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"HiZPass"; }
        [[nodiscard]] RecordingBatch GetRecordingBatch() const override { return RecordingBatch::Scene; } ///< 不透明と草木と同じ場面の束

        /// @brief context の視点の、このフレームの山（メインの視点で、このフレームに作ったときだけ。ほかは nullptr。草木が読む）。
        /// @note  Draw の後の、同じ束のパス（草木）が呼ぶ。山は NON_PIXEL_SHADER_RESOURCE にしてある。
        [[nodiscard]] const HiZFrame* FindFrame(const RenderContext& context) const;

        /// @brief context の視点の、このフレームの山（どの視点でも。このフレームに作ったときだけ。遮蔽のカリングの 2 段目が読む。DOD-2 の ⑧'）。
        [[nodiscard]] const HiZFrame* FindViewFrame(const RenderContext& context) const;

        /// @brief context の視点で、最後に作った山（Draw の前に呼べば前のフレームまでの山。作ったことが無ければ nullptr。MS の道の遮蔽の 1 段目が読む。DOD-2 の ⑪）。
        /// @note  山は視点ごとに 2 枚あり、Draw は最後に作った方でない 1 枚に作る。なので、ここで返した山は、このフレームの Draw の後も 2 段目まで中身が変わらない。
        [[nodiscard]] const HiZFrame* FindLatestFrame(const RenderContext& context) const;

        /// @brief メインの視点の、最後に作った山の資源（Tests12 と Debug の確かめ用の借用。作る前は中身が無い）。
        [[nodiscard]] const TrackedResource& GetPyramid() const;

    private:
        /// @brief Debug の途中の的の窓に出す段（段ごとの SRV を持つ）。
        static constexpr std::array<std::uint32_t, 3> kDebugMips = { 0, 3, 6 };

        SceneTargetPass* m_sceneTargetPass = nullptr;          ///< 場面の的のパス（借用。深度を読む）
        GraphicsDevice* m_device = nullptr;                    ///< 借用
        RenderSystem* m_renderSystem = nullptr;                ///< 借用（遮蔽の試しの印を読む）
        PipelineStateCache* m_pipelineStates = nullptr;        ///< 借用
        std::shared_ptr<ComputeShader> m_buildDepthShader;     ///< 段 0（1 サンプル）
        std::shared_ptr<ComputeShader> m_buildDepthMsaaShader; ///< 段 0（多重サンプル）
        std::shared_ptr<ComputeShader> m_downsampleShader;     ///< 段 1 から

        /// @brief 山 1 枚。
        struct Pyramid final {
            TrackedResource m_pyramid;                                  ///< 山（R32_FLOAT、全部の段）
            GpuDescriptor m_pyramidSrv;                                 ///< 全部の段の SRV
            std::array<GpuDescriptor, kHiZMaxMipCount> m_mipUavs{};     ///< 段ごとの UAV
            std::array<GpuDescriptor, kDebugMips.size()> m_debugSrvs{}; ///< Debug の段ごとの SRV（段が無ければ作らない）
            std::uint32_t m_baseWidth = 0;                              ///< 段 0 の幅
            std::uint32_t m_baseHeight = 0;                             ///< 段 0 の高さ
            std::uint32_t m_mipCount = 0;                               ///< 段の数
            HiZFrame m_frame;                                           ///< 作った時の試しの値（作ったことが無ければ意味が無い）
        };

        /// @brief 視点ごとの山（DOD-2 の ⑧' の P6。Scene の窓も自分の山で遮蔽する）。2 枚を入れ替える（DOD-2 の ⑪。前のフレームの山を 2 段目まで残す）。
        struct ViewPyramid final {
            std::array<Pyramid, 2> m_pyramids;
            int m_latest = -1;           ///< 最後に作った山の番号（-1 なら作ったことが無い）
            bool m_isFrameValid = false; ///< このフレームに作ったか（Draw の頭で false にする）
        };

        /// @brief 段 0 の大きさ width × height と段の数 mipCount の山を作る（前の物は遅延解放する）。
        [[nodiscard]] bool CreatePyramid(Pyramid& pyramid, std::uint32_t width, std::uint32_t height, std::uint32_t mipCount);
        /// @brief 山と枡を遅延解放する。
        void ReleasePyramid(Pyramid& pyramid);

        const OcclusionCulling* m_occlusion = nullptr;                                  ///< 遮蔽のカリング（借用。候補のある視点で山を作る。DOD-2 の ⑧'）
        std::array<ViewPyramid, static_cast<std::size_t>(RenderViewId::Count)> m_views; ///< 視点ごとの山
    };
} // namespace Engine
