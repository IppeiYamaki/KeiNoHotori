#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "Engine/Render/ShaderConstants.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    struct PunctualLightData;
    struct RenderView;

    /// @brief 視点ごとに点光源とスポットを絞るときの値（CullPunctualLights。9e5a）。既定は、RenderSystem が使う値。
    struct PunctualLightCullingSettings {
        std::uint32_t m_maxVisibleCount = kMaxVisiblePunctualLights; ///< 1 つの視点で使う光の数の上限（超えたら、カメラに近い光を残す）
        float m_fadeStartRangeScale = 100.0f;                        ///< カメラから光までの距離が「光の範囲 × この値」を超えたら、光を薄め始める（0 以上）
        float m_fadeEndRangeScale = 120.0f;                          ///< 距離が「光の範囲 × この値」以上の光は外す（m_fadeStartRangeScale より大きい）
    };

    /// @brief 点光源かスポット 1 つの、光の届く所を包む球（ワールドの空間）。
    struct PunctualLightBounds {
        Vector3 m_center;      ///< 中心
        float m_radius = 0.0f; ///< 半径（0 以上。範囲が無限の光は +inf）
    };

    /// @brief 絞る途中の光 1 つ（VisiblePunctualLights の作業用。外からは使わない）。
    struct PunctualLightCandidate {
        std::uint32_t m_sourceIndex = 0; ///< 渡した光の列の中の番号（登録の順）
        float m_fade = 1.0f;             ///< 遠くの光を薄める倍率（0 より大きく 1 以下）
        float m_surfaceDistance = 0.0f;  ///< カメラから、包む球の表面までの距離（球の中は 0。上限を超えたときに、近い順に残すのに使う）
        PunctualLightBounds m_bounds;    ///< 包む球（浮動小数の誤差の分だけ広げた物）
        bool m_isKept = true;            ///< 上限を超えたときに残すか
    };

    /// @brief 視点 1 つ分の、見えている点光源とスポット（CullPunctualLights が作る。9e5a）。
    /// @note  列は、フレームをまたいで使い回す（CullPunctualLights は clear するだけで、確保した分を残す。毎フレームの確保をしない）。
    struct VisiblePunctualLights {
        std::vector<PunctualLightRecord> m_records;       ///< シェーダーが読む光の記録（渡した光の列の順 = 登録の順のまま。カメラが動いても、足す順が変わらない）
        std::vector<PunctualLightBounds> m_bounds;        ///< m_records と同じ並びの、包む球（浮動小数の誤差の分だけ広げた物。光を箱に振り分けるのに使う）
        std::vector<std::uint32_t> m_sourceIndices;       ///< m_records と同じ並びの、渡した光の列の中の番号（影の枠を光に配るのに使う。9e5b）
        std::uint32_t m_sceneCount = 0;                   ///< 渡した光の数（絞る前）
        std::uint32_t m_unusableCount = 0;                ///< 値が使えないので外した数（範囲が 0 以下か NaN、位置が有限でない）
        std::uint32_t m_fadedOutCount = 0;                ///< 遠くて外した数（薄める倍率が 0）
        std::uint32_t m_outsideCount = 0;                 ///< 視錐台の外なので外した数
        std::uint32_t m_overLimitCount = 0;               ///< 上限を超えたので外した数（0 でなければ、RenderSystem が Warn を 1 回出す）
        std::vector<PunctualLightCandidate> m_candidates; ///< 作業用（絞る途中の光）
        std::vector<std::uint32_t> m_order;               ///< 作業用（上限を超えたときに、近い順に選ぶための番号の列）
    };

    /// @brief 点光源かスポット 1 つの、光の届く所（減衰が 0 でない所）を包む球を作る。
    /// @param light 光（範囲は 0 より大きい。向きは正規化しなくてよい）
    /// @return 点光源（cos(外側の半角) が 0 以下。点光源は −2）と、外側の半角が 90 度以上のスポットは、位置を中心にした半径 = 範囲の球。
    ///         スポットは、円錐（頂点が位置、軸が向き、長さが範囲）と範囲の球の重なりを包む球: 半角が 45 度以下なら、頂点と縁の円を通る球
    ///         （中心は軸の上の 範囲 ÷ (2 cos) の所。半径も同じ。細いスポットでは、届く球の半分の半径になる）、45 度より大きければ、縁の円を
    ///         大円にする球（中心は軸の上の 範囲 × cos の所。半径は 範囲 × sin）
    /// @note  浮動小数の誤差の分は広げない（広げるのは CullPunctualLights）。
    [[nodiscard]] PunctualLightBounds ComputePunctualLightBounds(const PunctualLightData& light);

    /// @brief 光 1 つを、シェーダーが読む光の記録にする（CullPunctualLights と、パストレースの光の表（PathTracePass。PT2）が使う）。
    /// @param light 光（IsPunctualLightUsable が true の物。範囲 +inf は 1 / 範囲² が 0 で、範囲の窓が無くなる（無限の範囲として光る））
    /// @param fade  遠くの光を薄める倍率（1 より小さいときだけ色に掛ける。1 なら色は掛けない値のまま）
    /// @return 光の記録（向きは長さ 1 にする。長さが 0 か有限でなければ +Z）
    [[nodiscard]] PunctualLightRecord MakePunctualLightRecord(const PunctualLightData& light, float fade);

    /// @brief 光の値が使えるか（範囲が 0 より大きく、位置が有限）。使えない光は、何も照らさないか、画素を NaN にするだけなので、絞るときに外す。
    [[nodiscard]] bool IsPunctualLightUsable(const PunctualLightData& light);

    /// @brief 遠くの光を薄める倍率。
    /// @param distance カメラから光の位置までの距離（m）
    /// @param range    光の届く範囲（m。0 より大きい）
    /// @param settings 薄め始める距離と外す距離（光の範囲に掛ける倍率）
    /// @return 距離が「範囲 × m_fadeStartRangeScale」以下ならちょうど 1、「範囲 × m_fadeEndRangeScale」以上なら 0、その間は距離に比例して 1 から 0 へ下がる
    [[nodiscard]] float ComputePunctualLightDistanceFade(float distance, float range, const PunctualLightCullingSettings& settings);

    /// @brief 視点 1 つ分の、見えている点光源とスポットの列を作る（CPU だけ。GPU を使わない。9e5a）。
    /// @param lights   場面の点光源とスポット（Scene::CollectRender が登録の順に集めた物。RenderFrame::m_punctualLights）
    /// @param view     視点（ビューと投影の行列と、カメラの位置を使う）
    /// @param settings 上限と、遠くの光を薄める距離
    /// @param outVisible 結果（前の中身は消す）
    /// @note  外す光: 値が使えない光（範囲が 0 以下か NaN、位置が有限でない）、遠くの光（PunctualLightData::m_isDistanceFadeEnabled が true で、
    ///        薄める倍率が 0）、包む球が視錐台のどれかの面の外に丸ごと出ている光。残った光が上限を超えたら、カメラから包む球の表面までの近い順
    ///        （同じなら登録の順）に上限の数だけ残す。残した光は、登録の順のまま並べる。
    ///        薄める倍率が 1 より小さい光は、色に倍率を掛けてから記録に書く（倍率 1 の光の記録は、掛けない値のまま）。
    ///        視錐台の外の光は、見えている画素（視錐台の中）には届かないので、外しても絵は変わらない。面には、GPU の切り方の誤差の分の余裕を足して比べる
    ///        （GPU は、頂点のクリップ空間の位置を float で計算するので、遠い面のすぐ先の位置が描かれることがある。遠い面の前後では、そのぶれが m の単位に
    ///        なる。遠い面 ÷ 近い面がとても大きくて、遠い面の式が作れない投影では、遠い面では外さない）。MSAA の縁の画素の、三角形の外へ延ばした位置
    ///        （視錐台の外へ出ることがある）には、外した光が届くことがある（箱の列で回す形と、全部回す形の、どちらからも同じ光が外れるので、2 つの形の絵は同じ）。
    void CullPunctualLights(std::span<const PunctualLightData> lights, const RenderView& view, const PunctualLightCullingSettings& settings, VisiblePunctualLights& outVisible);
} // namespace Engine
