#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "Engine/Graphics/Texture.h"
#include "Engine/Render/IRenderPass.h"
#include "Engine/Render/ParticleItem.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class PipelineStateCache;
    class Shader;

    /// @brief 粒の列の要求（RenderQueue::GetParticleItems）を、カメラを向く板にして描くパス。TransparentPass の後、AmbientOcclusionPass（7c-2）と PostEffectPass の前に描く
    ///        （粒は透明の物の上に混ざる。ガラスの奥の粒も、ガラスの手前に描かれる。PostEffectPass の前なので、粒もブルームで光る。遮蔽（AO）が on なら、粒の上にも掛かる）。
    /// @note  粒の要求が無いフレームは、命令を 1 つも積まずに戻る（粒の無い絵は、このパスの無い絵とビットまで同じ）。
    ///        描き方は PSO に焼いてある（深度は ReadOnly（LESS_EQUAL で比べて書かない。不透明の物の奥の粒は隠れ、粒どうしは消し合わない）、両面（板は裏からも
    ///        見える）、三角形の種類（TRIANGLE）。ブレンドは要求の混ぜ方（ParticleItem::m_blendMode）で Additive か AlphaBlend）。三角形の帯（TRIANGLESTRIP）は
    ///        PSO に入らないコマンドリストの状態なので、頂点のバッファのビューと一緒に IASetPrimitiveTopology で置く。サンプラーはルートシグネチャの静的な
    ///        サンプラー s1（LinearClamp。板の縁で反対の縁の色が混ざらないように）。要求ごとに、混ぜ方が前と違えば PSO を、テクスチャが前と違えばテクスチャの番号 0
    ///        （無い要求は丸い粒）を置き直す。最初の要求では、どちらも必ず置く（番号 0 は前のパスの値が残るので、置かないと前の物のテクスチャで描かれる）。
    ///        状態を戻す物は無い（D3D11 の「既定へ戻す」は無い）。
    ///        粒ごとの頂点は、毎フレーム UploadRing の今の区画から 1 回で切り出して書く（D3D11 の WRITE_DISCARD / WRITE_NO_OVERWRITE で回す頂点のバッファの代わり。
    ///        SpritePass と同じ道）。区画の残りは、終わりの 1 枠（256 バイト）を除いて数える（後の PostEffectPass は、区画の残りを数えずに PostEffectCB を
    ///        切り出し、切り出せないと場面が消えるので、粒で区画を使い切らない）。1 フレームに描く粒は kMaxInstanceCount まで（前のパスが区画をあまり使わない
    ///        フレームで、後の SpritePass と DebugLinePass の分を残す）。上限を超えた分と、区画の残りに入らない分は、後ろの要求（カメラに近い出す物）から描かず、
    ///        最初の 1 回だけ、どちらで切ったかを Warn で出す（FW11 は回して使うので上限が無かった）。
    ///        アルファの要求の粒は、カメラから遠い順に並べた順で写す（加算の要求は、積んだ順のまま）。
    ///        PSO は作っておかず、最初に描くときに作る（鍵の形式とサンプルの数は描く先の物。描く先は、カメラのポストエフェクトと MSAA の数で、出力か場面の的になる）。
    class ParticlePass final : public IRenderPass {
    public:
        /// @brief 1 フレームに描く粒の上限（32 バイト × 16,384 = 512 KiB。FW11 の粒の頂点のバッファと同じ数）。
        static constexpr std::size_t kMaxInstanceCount = 16384;
        /// @brief 丸い粒のテクスチャの 1 辺の画素の数。
        static constexpr std::uint32_t kDefaultTextureSize = 64;

        ParticlePass() = default;
        ~ParticlePass() override; ///< Finalize を呼ぶ（CPP-OWN-004）
        ParticlePass(const ParticlePass&) = delete;
        ParticlePass& operator=(const ParticlePass&) = delete;

        /// @brief 標準の Particle シェーダーと PSO の表を RenderSystem から借り、丸い粒のテクスチャを作る。初期化済みなら何もせず true。
        /// @return 失敗したら Error を出し、作った物を片付けて false（CPP-ERR-003）
        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        void Draw(RenderContext& context) override;
        void OnResize([[maybe_unused]] RenderViewId view, [[maybe_unused]] int width, [[maybe_unused]] int height) override {}
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"ParticlePass"; }
        /// @brief 編集用の視点（Debug の Scene の窓）にも描く（8c-2）。
        [[nodiscard]] bool IsDrawnInEditorView() const override { return true; }
        [[nodiscard]] bool IsReplacedByPathTrace() const override { return true; } ///< パストレースの視点では描かない（PT0）

    private:
        /// @brief アルファの要求の粒の番号を、カメラから遠い順に m_sortOrder へ並べる（同じ距離は積んだ順のまま）。
        void SortBackToFront(std::span<const ParticleInstance> particles, const Vector3& cameraPosition);

        std::shared_ptr<Shader> m_shader;               ///< 標準の Particle シェーダー（RenderSystem と共有する。PSO の鍵が指す）
        PipelineStateCache* m_pipelineStates = nullptr; ///< 借用（RenderSystem が持つ。パスを終えた後に手放す）
        Texture m_defaultTexture;                       ///< テクスチャの無い要求に置く丸い粒（白。A は中心から縁へ滑らかに 0。ミップあり）
        std::vector<std::uint32_t> m_sortOrder;         ///< アルファの要求の粒の、遠い順の番号（毎フレーム使い回す）
        std::vector<float> m_sortDistances;             ///< m_sortOrder を作るときの、粒ごとのカメラからの距離の 2 乗
        bool m_hasWarnedOverflow = false;               ///< 描かなかった粒を Warn したか（1 回だけ）
    };
} // namespace Engine
