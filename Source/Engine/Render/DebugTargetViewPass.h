#pragma once

#if ENGINE_DEBUG_TOOLS
#include <array>
#include <memory>

#include "Engine/Graphics/ConstantBuffer.h"
#include "Engine/Graphics/RenderTarget.h"
#include "Engine/Render/DebugTargetView.h"
#include "Engine/Render/IRenderPass.h"
#include "Engine/Render/ShaderConstants.h"

namespace Engine {
    class PipelineStateCache;
    class Shader;

    /// @brief 途中の的の窓（RenderTargetDebugPanel）と Game の窓の「表示」（GameViewPanel）が選んだ的を、それぞれの 8 ビットの表示用の的（Rgba8Unorm。A を 1 に固定した表示用の SRV 付き。大きさは読む的のミップ 0 から
    ///        ComputeDebugTargetDisplaySize で決める: 長い辺は 1024 まで縮め、長い辺 128 以下は 256 を超えない整数倍に広げる）へ写すパス（Debug の確かめの道具。
    ///        9e1 の a⑤。ENGINE_DEBUG_TOOLS のときだけある。FW12-DBG-001）。
    /// @note  AddStandardDebugRenderPasses が、DebugLinePass の後、ImGuiPass の前に足す（後の束。場面の束と影の束の記録が済んだ後に、主が記録する）。
    ///        RenderSystem::GetDebugTargetViewRequest の番号が一覧（RenderSystem::GetDebugTargets）の中で、その行の読み先（DebugTargetEntry::m_find）が読める
    ///        フレームだけ描く（読み先が多重サンプルの資源なら写さず、Warn を 1 回出す。b2 の 1 枠を切り出す前にリングの残りを数え、足りなければ写さずに Warn を 1 回出す）。読む的を PIXEL_SHADER_RESOURCE へ遷移させ（FW12-GPU-005）、表示用の的に全画面の三角形を 1 つ描き（GPU のマーカーと描画の時間の区切りは
    ///        パスの名前の「DebugTargetViewPass」）、表示用の的を読む状態にして、描く先を出力へ戻す。写した後に RenderSystem::SetDebugTargetViewImage で知らせる。
    ///        窓を閉じている間（番号が -1）は、何もしない。メインの視点だけに描く（Game の窓が見えずメインの視点を描かないフレームは、写さない。8c-2）。
    ///        行の形（DebugTargetEntry::m_shape）とミップの数（m_mipCount）で、窓の頼みの面とミップを収めて g_custom[2] に書き、番号 5 に行の SRV（キューブは
    ///        6 面を並べた TEXTURE2DARRAY）を置く。線形の色の表示の露出には、行の m_exposureScale を掛ける（9e1c の c②）。
    ///        写す先は DebugTargetViewChannel の 2 つ（途中の的の窓と、Game の窓いっぱい。表示の形）。1 フレームに、頼みのある分を順に写す（b2 の枠もそれぞれ）。
    ///        Game の窓の分の大きさは、頼みの枠（m_fitWidth × m_fitHeight）に比を保って収めた大きさ（ComputeDebugTargetFitSize）。
    class DebugTargetViewPass final : public IRenderPass {
    public:
        DebugTargetViewPass() = default;
        ~DebugTargetViewPass() override;
        DebugTargetViewPass(const DebugTargetViewPass&) = delete;
        DebugTargetViewPass& operator=(const DebugTargetViewPass&) = delete;

        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        void Draw(RenderContext& context) override;
        void OnResize([[maybe_unused]] RenderViewId view, [[maybe_unused]] int width, [[maybe_unused]] int height) override {}
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"DebugTargetViewPass"; }

    private:
        /// @brief 表示用の的を、読む的のミップ 0 の大きさから ComputeDebugTargetDisplaySize で決めた大きさにする（同じ大きさなら何もしない。キューブの面やミップを
        ///        替えても作り直さない）。作れたら true。
        [[nodiscard]] bool PrepareImage(RenderTarget& image, const DebugTargetDisplaySize& size);

        /// @brief 1 つの写す先の頼みを写す（頼みが無いか、読めなければ何もしない）。
        void DrawChannel(RenderContext& context, DebugTargetViewChannel channel);

        GraphicsDevice* m_device = nullptr;             ///< 借用（表示用の的を作る）
        RenderSystem* m_renderSystem = nullptr;         ///< 借用（頼みと一覧を読み、写したことを知らせる）
        PipelineStateCache* m_pipelineStates = nullptr; ///< 借用
        std::shared_ptr<Shader> m_shader;               ///< 標準の DebugTargetView
        std::array<RenderTarget, static_cast<std::size_t>(DebugTargetViewChannel::Count)> m_images; ///< 写す先ごとの表示用の的（最初に写すフレームで作る）
        bool m_hasWarnedRingFull = false;               ///< リングの残りが足りずに写さなかったことを Warn で知らせたか（1 回だけ）
        bool m_hasWarnedMultisampleSource = false;      ///< 多重サンプルの読み先を Warn で知らせたか（1 回だけ）
        ConstantBuffer<MaterialCB> m_constants;         ///< b2（g_custom に表示の値を入れる。Draw のたびにリングに書く）
    };
} // namespace Engine
#endif
