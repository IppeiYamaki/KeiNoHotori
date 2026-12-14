#pragma once

#include <array>
#include <memory>

#include "Engine/Render/IRenderPass.h"
#include "Engine/Render/SpriteItem.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    class PipelineStateCache;
    class Shader;
    class Texture;

    /// @brief 画面の 2D の四角 1 つの、GPU に写す値（SpriteVS.hlsl の VS_IN と同じ形）。SpritePass が SpriteItem から作り、四角ごとの頂点として写す。
    struct SpriteInstance {
        std::array<Vector2, 4> m_corners; ///< 絵の左上・右上・左下・右下の角（クリップ空間の xy）
        Vector4 m_uvRect;                 ///< 絵の左上の角の UV（x, y）と右下の角の UV（z, w）
        Vector4 m_color;                  ///< テクスチャに掛ける RGBA（乗算済みでないアルファ。字では字の色）
        Vector4 m_outlineColor;           ///< 縁取りの色（字だけが使う。テクスチャの四角では 0）
        Vector4 m_textParams;             ///< x が縁取りの外の縁の SDF の値、y が上に重ねる字の色の A（字だけが使う）。z、w は 0
    };
    static_assert(sizeof(SpriteInstance) == 96, "SpriteInstance must match the sprite input layout (8 x 4 + 16 x 4 bytes).");

    /// @brief 画面の 2D の四角の列（RenderQueue::GetSpriteItems）を、並べた順に、出力へ混ぜて描くパス（UI）。PostEffectPass の後、DebugLinePass の前に
    ///        置く（UI にブルーム、出口の色、ディザ、FXAA を掛けない。デバッグの線と ImGui の窓は UI の上に出る。並びの正本は StandardRenderPasses.h）。
    /// @note  四角の列が空のフレームは、命令を 1 つも積まずに戻る（UI の無い絵は、このパスの無い絵とビットまで同じ）。
    ///        描き方は PSO に焼いてある（深度は ReadOnly。z = 0 に描くので、深度がどの値でも通り、書かない。ブレンドは AlphaBlend（乗算済みでないアルファ）、
    ///        ラスタライザーは両面（裏返した四角も描く）、三角形の帯）。サンプラーはルートシグネチャの静的なサンプラー s1（LinearClamp）。
    ///        テクスチャと描き方（SpriteShading）が同じ続きごとに、テクスチャの番号 0 にテクスチャ（無い四角は RenderSystem の 1×1 の白）の枡の番号を置いて描く。PSO は、描き方が
    ///        前の続きと違うときだけ置き直す（Texture は標準の Sprite、DistanceFieldText は標準の SpriteText）。状態を戻す物は無い（D3D11 の「既定へ戻す」は無い）。
    ///        描く先と Viewport は、前のパスが置いた物（出力）をそのまま使う。四角の角は、画面の画素から、出力の大きさ（RenderContext::m_outputWidth。8c-1）でクリップ空間にして写す
    ///        （cbuffer を使わない）。
    ///        四角ごとの頂点は、毎フレーム UploadRing の今の区画から切り出して書く（D3D11 の WRITE_DISCARD / WRITE_NO_OVERWRITE で回す頂点のバッファの代わり。
    ///        DebugLinePass と同じ道）。区画の残り（RenderContext::GetUsableRingBytes。後の物のために残す枠を除いた残り）に入らない分の四角は描かず、Warn を 1 回出す（1 フレームの数は区画の残りで
    ///        決まる。FW11 は回して使うので上限が無かった）。
    class SpritePass final : public IRenderPass {
    public:
        SpritePass() = default;
        ~SpritePass() override; ///< Finalize を呼ぶ（CPP-OWN-004）
        SpritePass(const SpritePass&) = delete;
        SpritePass& operator=(const SpritePass&) = delete;

        /// @brief 標準の Sprite と SpriteText のシェーダー、PSO の表、1×1 の白を RenderSystem から借り、2 つの描き方の PSO を作っておく。初期化済みなら何もせず true。
        /// @return 失敗したら Error を出し、借りた物を外して false（CPP-ERR-003）
        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        void Draw(RenderContext& context) override;
        void OnResize([[maybe_unused]] RenderViewId view, [[maybe_unused]] int width, [[maybe_unused]] int height) override {}
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"SpritePass"; }

    private:
        /// @brief 描き方の標準のシェーダー（DistanceFieldText は SpriteText、ほかは Sprite）。
        [[nodiscard]] const Shader& GetShader(SpriteShading shading) const;

        std::shared_ptr<Shader> m_shader;               ///< 標準の Sprite シェーダー（RenderSystem と共有する。PSO の鍵が指す）
        std::shared_ptr<Shader> m_textShader;           ///< 標準の SpriteText シェーダー（字。RenderSystem と共有する。PSO の鍵が指す）
        PipelineStateCache* m_pipelineStates = nullptr; ///< 借用（RenderSystem が持つ。パスを終えた後に手放す）
        const Texture* m_whiteTexture = nullptr;        ///< 借用（RenderSystem の 1×1 の白。テクスチャの無い四角に置く）
        bool m_hasWarnedOverflow = false;               ///< 区画の残りに入らない四角を描かなかったことを Warn したか（1 回だけ）
    };
} // namespace Engine
