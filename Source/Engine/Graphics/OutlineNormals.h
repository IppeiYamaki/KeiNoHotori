#pragma once

#include <span>
#include <vector>

#include "Engine/Graphics/VertexTypes.h"

namespace Engine {
    /// @brief 輪郭線の平均した法線で、同じ位置とみなす距離（モデルの空間の長さ。3 つの成分の差がどれもこれ以下なら同じ束）。
    /// @note  FW はメートルなので 0.01 mm。手元の MMD のモデル（約 10 万頂点）で、1e-6〜1e-4 の間では束の数がほぼ変わらず、1e-3 では束ねすぎた
    ///        （離れた頂点が鎖のようにつながり、法線が打ち消し合った）。
    inline constexpr float kOutlineNormalWeldDistance = 1e-5f;

    /// @brief 束の頂点の、平均した向きとの内積の最小がこれより小さければ、束の全部を元の法線のままにする（打ち消し合う束。裏表の板や、ほぼ反対の向きを
    ///        含む束で、平均の向きが決まらないか、殻が面の内側へ押し込まれるため）。2 つの向きの束では、2 つの法線の間の角が約 151 度を超えると戻す。
    inline constexpr float kOutlineNormalMinDot = 0.25f;

    /// @brief 輪郭線の殻を押し出す向きと太さの倍率を、頂点ごとに作る（頂点と同じ数と順。Mesh::Create が呼ぶ）。
    /// @param vertices 頂点（モデルの空間の位置と法線を使う）
    /// @return 頂点ごとの向きと倍率。位置が kOutlineNormalWeldDistance 以内の頂点を束ね、向きの違う法線（内積 0.9999 未満）を 1 つずつ足して
    ///         長さ 1 にした向きを、束の全部の頂点に入れる。倍率は 1 / max(dot(平均, 元の法線を長さ 1 にした物), 0.5)（1〜2。殻の、自分の面の
    ///         平面からの距離を太さのままにする）。次の頂点は、元の法線（ビットまで同じ）と倍率 1 にする: 向きが 1 つだけの束（なめらかな所）、
    ///         内積の最小が kOutlineNormalMinDot より小さい束、位置か法線が有限でない頂点、法線の長さが 0 の頂点、どの頂点とも束ならない頂点
    /// @note  頂点の数にほぼ比例する時間で作る（格子の表と和集合）。頂点モーフとスキンは見ない（休みの姿勢の値）。
    [[nodiscard]] std::vector<VertexOutlineNormal> BuildOutlineNormals(std::span<const VertexPositionNormalTexture> vertices);
} // namespace Engine
