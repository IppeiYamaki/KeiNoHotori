#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "Engine/Render/IRenderPass.h"

namespace Engine {
    class PipelineStateCache;
    class SceneTargetPass;
    class Shader;
    class Texture;

    /// @brief 3D 空間の字の塊（RenderQueue::GetWorldTextItems。WorldText が積む）を、メインの視点の画面へ写し、カメラに正面を向けた（画面に平行な）四角にして、
    ///        出力へ混ぜて描くパス。PostEffectPass の後、SpritePass の前に置く（字にブルーム、出口の色、ディザ、FXAA を掛けない。夜でも昼でも同じ色で出る。
    ///        画面の UI は字の上に出る。並びの正本は StandardRenderPasses.h）。
    /// @note  塊が無いフレームと、写せる塊が無いフレームは、命令を 1 つも積まずに戻る（字の無い絵は、このパスの無い絵とビットまで同じ）。
    ///        編集用の視点（Debug の Scene の窓）には描かない（SpritePass と同じ）。
    ///        塊ごとに TryProjectWorldText で点を写し（カメラの後ろと、遠さで消えた塊は描かない）、四角の 4 隅（字の単位）を倍率で画面の画素にする。
    ///        塊はカメラから遠い順に描き（半透明の重なり）、塊の中は積んだ順（板 → 縁取り → 字の中）。
    ///        物の陰: 出力の深度は場面の深度でない（SceneTargetPass の注釈）ので、PSO で深度を比べず、場面の 1 サンプルの深度（多重サンプルなら
    ///        SceneTargetPass::ResolveDepth）を番号 5 に置き、WorldTextPS が字の深度より手前に物がある画素を捨てる。深度を読めないフレームは、隠れる塊も隠さずに描く。
    ///        描き方は PSO に焼いてある（SpritePass と同じ: 深度は ReadOnly で z = 0、AlphaBlend、両面、三角形の帯、頂点は SpriteInstance）。
    ///        四角ごとの頂点は、毎フレーム UploadRing の今の区画から切り出して書く（区画の残りに入らない分は描かず、Warn を 1 回出す）。
    class WorldTextPass final : public IRenderPass {
    public:
        /// @param sceneTargetPass 場面の深度を借りる SceneTargetPass（借用。RenderSystem が、このパスより後に終える）
        explicit WorldTextPass(SceneTargetPass& sceneTargetPass) : m_sceneTargetPass(&sceneTargetPass) {}
        ~WorldTextPass() override; ///< Finalize を呼ぶ（CPP-OWN-004）
        WorldTextPass(const WorldTextPass&) = delete;
        WorldTextPass& operator=(const WorldTextPass&) = delete;

        /// @brief 標準の WorldText シェーダー、PSO の表、1×1 の白を RenderSystem から借り、PSO を作っておく。初期化済みなら何もせず true。
        /// @return 失敗したら Error を出し、借りた物を外して false（CPP-ERR-003）
        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        /// @brief 字の塊があり、隠れる塊があるフレームは、多重サンプルの場面の深度の解決の的を頼む（SceneTargetPass::RequireDepthResolveTarget。FireVolumePass と同じ）。
        void PrepareFrame(const RenderFrame& frame) override;
        void Draw(RenderContext& context) override;
        void OnResize([[maybe_unused]] RenderViewId view, [[maybe_unused]] int width, [[maybe_unused]] int height) override {}
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"WorldTextPass"; }

    private:
        /// @brief 写せた塊 1 つ（Draw の中だけ使う）。
        struct ProjectedItem {
            std::uint32_t m_itemIndex = 0; ///< RenderQueue::GetWorldTextItems の中の位置
            float m_viewDepth = 0.0f;      ///< 遠い順に並べる値
        };

        SceneTargetPass* m_sceneTargetPass = nullptr;   ///< 借用
        std::shared_ptr<Shader> m_shader;               ///< 標準の WorldText シェーダー（RenderSystem と共有する。PSO の鍵が指す）
        PipelineStateCache* m_pipelineStates = nullptr; ///< 借用（RenderSystem が持つ。パスを終えた後に手放す）
        const Texture* m_whiteTexture = nullptr;        ///< 借用（RenderSystem の 1×1 の白。地の板の続きに置く）
        std::vector<ProjectedItem> m_projected;         ///< 写せた塊（フレームごとに使い直す）
        bool m_hasWarnedOverflow = false;               ///< 区画の残りに入らない四角を描かなかったことを Warn したか（1 回だけ）
    };
} // namespace Engine
