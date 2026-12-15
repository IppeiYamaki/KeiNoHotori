#pragma once

#include <cstdint>
#include <span>

#include "Engine/Render/MaterialDebugView.h"
#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Vector4.h"
#if ENGINE_DEBUG_TOOLS
#include "Engine/Render/EditorPickOwner.h"
#endif

namespace Engine {
    class Material;
    class Mesh;
    class MorphOffsetStream;
    class SkinnedRaytracingResources;

    /// @brief 描画の層。不透明と透明のそれぞれの列の中で、小さい層から描く（透明の列は、どの層も不透明の列の後に描く）。
    enum class RenderLayer : std::uint8_t {
        Background = 0,
        Default = 100,
        Foreground = 200,
    };

    /// @brief 1 つの描画の要求。1 フレームだけ生きる値型。
    /// @note  ポインタの先（Mesh と Material）は、積んだ Component が shared_ptr で持っている前提（借用）。スキンの行と頂点モーフの差分も
    ///        借用（MeshRenderer は、同じ GameObject の Animator が持つものを貸す）。
    struct RenderItem {
        const Mesh* m_mesh = nullptr;
        std::uint32_t m_subMeshIndex = 0; ///< 描く範囲（Mesh::GetSubMeshes の番号）
        const Material* m_material = nullptr;
        Matrix m_world;
        /// 前のフレームのワールド行列（モーションベクトル。TAA の t1。MeshRenderer::Submit が入れる。前が無ければ m_world と同じ）。m_hasPreviousWorld が false なら読まない
        Matrix m_previousWorld;
        bool m_hasPreviousWorld = false; ///< m_previousWorld を入れたか（false の要求は、前のフレームも m_world として、カメラの動きだけの速度にする）
        /// スキンの行（骨 1 本に float4 の 3 行。借用。空ならスキンしない。数は Mesh の骨の数 × 3（RenderQueue::Submit がアサートで確かめる））。
        /// 積んだ Component が、そのフレームの Draw まで持っている前提（Mesh と Material と同じ）
        std::span<const Vector4> m_skinRows;
        /// 頂点モーフの差分（借用。nullptr なら差分なし。スキンの要求（m_skinRows が空でない）にだけ付け、頂点の数は Mesh の頂点の数
        /// （RenderQueue::Submit がアサートで確かめる））。スキンの要求を描くパスの SkinnedDrawBindings::BindItem が、スロット 3 に置く（無ければ 0 を置く）。
        /// 積んだ Component が、そのフレームの Draw まで持っている前提（スキンの行と同じ）
        const MorphOffsetStream* m_morphOffsets = nullptr;
        /// レイの影の BLAS の覚え（借用。nullptr ならレイの影の TLAS に入れない。スキンの要求にだけ付ける。Animator が持ち、RaytracingScene が書き換える。7c）
        SkinnedRaytracingResources* m_skinnedRaytracing = nullptr;
        RenderLayer m_layer = RenderLayer::Default;
        std::uint16_t m_orderInLayer = 0;
        /// 影を落とすか（ShadowPass が不透明の列の要求だけを見る。透明の列の要求は、この印によらず落とさない）
        bool m_shouldCastShadows = true;
        /// 影を受けるか（RenderSystem::Draw が物の表（ObjectData の m_receiveShadows）に書く）
        bool m_shouldReceiveShadows = true;
        /// LOD の段の替わり目の帯の中の、割合の小さい方の段の要求か（影・輪郭線・レイの場面に入れない。ディザで分けて描けないシェーダー（標準の Lit・Toon・Pbr・MToon の
        /// ほか）では、RenderItemDrawer が描かない。MeshRenderer::Submit が入れる。DOD-2a の ④）
        bool m_isLodFadeUnpaired = false;  ///< 替わり目の帯の中で、相手の段が無い（本体がディザで欠ける。輪郭線を描かない。DOD-2a の ④）
        bool m_isLodFadeSecondary = false;
        /// LOD の段の替わり目の値（RenderSystem::Draw が物の表の ObjectData::m_lodFade に書く。0 は帯の外。正は粗い側の段で、画素ごとの閾が値より小さい画素を描き、
        /// 負は細かい側の段で、閾が値の絶対値以上の画素を描く（LodDither.hlsli。標準の Lit・Toon・Pbr・MToon のピクセルシェーダーが読む）。MeshRenderer::Submit が入れる。DOD-2a の ④）
        float m_lodFade = 0.0f;
        /// 濡れ（0〜1。RenderSystem::Draw が物の表の ObjectData::m_wetness に書く。標準のシェーダーが SurfaceWetness.hlsli の式で、材質の濡れの欄に合わせて
        /// 暗さ・つや・くぼみの水を足す。MeshRenderer::Submit が Wetness::FindWetnessFor で入れる。濡れの仕組みの wt0）
        float m_wetness = 0.0f;
        /// 頂点の水のバッファの SRV の枡の番号（0 なら頂点の水なし。RenderSystem::Draw が物の表の ObjectData::m_vertexWaterSrvIndex に書く。MeshRenderer::Submit が、
        /// 同じ GameObject の流れが on の Wetness から、描く段の Mesh が流れの Mesh と同じときだけ入れる。濡れの仕組みの wt2）
        std::uint32_t m_vertexWaterSrvIndex = 0;
        /// 流れの下の向きのバッファの SRV の枡の番号（0 なら無し。RenderSystem::Draw が物の表の ObjectData::m_flowDownSrvIndex に書く。頂点の水と同じ条件で
        /// MeshRenderer::Submit が入れる。筋と水滴の模様の向き。濡れの仕組みの wt3）
        std::uint32_t m_flowDownSrvIndex = 0;
        /// 並べ替えのキー。不透明の列は RenderQueue::Submit、透明の列は RenderQueue::Sort が作る
        std::uint64_t m_sortKey = 0;
        /// 色分けの番号（8 ビットずつ 4 つ。枠 n はビット 8n〜8n + 7。0xFF は塗り分けない）。Game と Scene の窓の「表示」の「色分け」が、選んだ枠の番号ごとに
        /// 色を変えて描く（RenderSystem::Draw が物の表の ObjectData::m_debugColorKeys に書く）。枠は RenderSystem::RegisterDebugColorKey で決まる。SetDebugColorKey で入れる
        std::uint32_t m_debugColorKeys = 0xFFFFFFFFu;

        /// @brief 色分けの枠 slot（0〜kDebugColorKeyCount − 1）に番号 key を入れる（0〜254。0xFF は塗り分けない。範囲の外の枠は何もしない）。
        void SetDebugColorKey(std::uint32_t slot, std::uint8_t key) {
            if (slot < kDebugColorKeyCount) {
                const std::uint32_t shift = slot * 8u;
                m_debugColorKeys = (m_debugColorKeys & ~(0xFFu << shift)) | (static_cast<std::uint32_t>(key) << shift);
            }
        }
        /// このフレームの物の表（ObjectData）の番号（RenderSystem::Draw が並べ替えの後に RenderQueue::AssignObjectIndices で置き、描く部品が b1 に置く。
        /// 列の中の位置ではなく要求が持つので、Debug の編集用の視点が透明の列を並べ直しても、同じ表を読める。DOD-1 の ③）
        std::uint32_t m_objectIndex = 0;
        /// 描く物の変わらない鍵（GameObjectHandle::ToRenderKey。MeshRenderer::Submit が入れる。0 は鍵なし）。遮蔽のカリング（DOD-2 の ⑧'）が、サブメッシュの番号と
        /// 合わせて、視点ごとの「前のフレームに見えた」の履歴を引く。鍵なしの要求は遮蔽で試さず、いつも描く
        std::uint64_t m_occlusionKey = 0;
#if ENGINE_DEBUG_TOOLS
        /// 持ち主の GameObject（Debug の Scene の窓のクリックで選ぶ口と、選んだ物の縁。EditorPickPass と EditorSelectionOutlinePass が読む。レーン E）。
        /// MeshRenderer::Submit が入れる。既定（持ち主なし）の要求は、番号の的に描かず、選べない。Release には無い（FW12-DBG-001）
        EditorPickOwner m_pickOwner;
#endif
    };
} // namespace Engine
