#pragma once

#include <cstdint>

namespace Engine {
    struct LightData;
    struct RenderView;
    struct ShadowCascades;

    /// @brief 平行光源の影の段（カスケード）を、視点のカメラに合わせて作る（RenderSystem::Draw が、描く視点ごとに毎フレーム呼ぶ。8c-2）。
    /// @param view     視点のカメラ（射影の逆行列でビューの空間の視錐台の角を求め、ビューの逆行列でワールドへ移す。透視投影でも平行投影でもよい）
    /// @param light    平行光源（向き、影を落とすか、影の距離、段の数、深度のずらし）
    /// @param tileSize 1 段の枠の 1 辺の画素の数（テクセルの大きさと、範囲を動かす格子に使う）
    /// @return 段の値。影を落とさない光、向きが 0 か有限でない光、逆行列の無いカメラ、影の距離が近い面より手前のときは、段 0 個
    /// @note  段の境目は、近い面から影の距離（カメラの遠い面の方が近ければ、そこ）までを、等分と対数を半分ずつ混ぜて決める。
    ///        段ごとに、その部分の視錐台の 8 つの角を囲む球を、光の向きから正射影で見る。段 1 から先は、前の段の終わりの近くで受ける側が
    ///        次の段と混ぜる帯（kShadowCascadeBlendRatio）の始まりから囲む。球はビューの空間で求めるので、半径はカメラの姿勢によらない。
    ///        半径には、中心を格子に合わせて動かす分と受ける側の余白の分（6 テクセル）を足し、1/16 m の単位に切り上げる。
    ///        球の中心は、光の向きの空間で 1 テクセルの格子に合わせて動かす（カメラを動かしたときに、影の縁の画素が揺れないように）。
    ///        光の手前の物も影を落とすように、見る位置を球の手前へ影の距離だけ離す（深度の範囲は 球の直径 + 影の距離）。
    [[nodiscard]] ShadowCascades FitShadowCascades(const RenderView& view, const LightData& light, std::uint32_t tileSize);

    /// @brief レイの影のフレームで、草木の影の絵の段を作る影の距離（LightData::m_vegetationShadowDistance が 0 より大きい有限の値なら、それを影の距離で切った値。
    ///        ほかは影の距離。RenderSystem::Draw が、この距離にした光の写しで FitShadowCascades を呼ぶ。T1 の形 M）。
    [[nodiscard]] float ResolveVegetationShadowDistance(const LightData& light);
} // namespace Engine
