// LOD の段の替わり目（DOD-2a の ④）: 2 つの段の Mesh を、画素ごとの閾で分けて描く。片方の段は閾が値より小さい画素、もう片方は残りの画素を描くので、
// 穴も重なりも出ない。閾は画素の位置だけで決まり（時間を使わない）、同じ視点なら同じ絵になる。N の草木の LOD の境と遠くの板の切り替えも、この関数を使う
// （先に main に入れた物が作り、後の物が使う。LT12 の merge_later09 の [d 2026-11-18]）。clip を使うので、ピクセルシェーダーだけが include する。
#ifndef ENGINE_LOD_DITHER_HLSLI
#define ENGINE_LOD_DITHER_HLSLI

#include "Common.hlsli"

// 画素 pixel（SV_Position の xy）の閾（0 以上 1 未満）。Interleaved Gradient Noise（隣り合う画素で値が大きく違い、並びの模様が目立たない）
float GetLodDitherThreshold(float2 pixel)
{
    return frac(52.9829189f * frac(dot(floor(pixel), float2(0.06711056f, 0.00583715f))));
}

// 描く物の替わり目の値（物の表の LoadObjectLodFade）で、この段が描かない画素を捨てる。値が正なら粗い側の段（閾が値より小さい画素だけを描く）、
// 負なら細かい側の段（閾が値の絶対値以上の画素だけを描く）、0 なら帯の外（全部描く）。同じ画素の閾は 2 つの段で同じなので、どちらか一方だけが残る。
// 呼ぶのは標準の Lit・Toon・Pbr・MToon の入口だけ（描き手の RenderItemDrawer が、帯の中の割合の小さい方の段を描くのは、この 4 つのシェーダーのときだけ。Game のシェーダーの
// main から呼ぶと、割合の小さい方の段が描かれないので、帯の中に穴が開く。Game のシェーダーは割合の大きい方の段だけを描き、替わり目でポップする）
void ApplyLodDitherPS(float2 pixel)
{
    const float fade = LoadObjectLodFade();
    if (fade != 0.0f)
    {
        const float threshold = GetLodDitherThreshold(pixel);
        const bool isKept = fade > 0.0f ? threshold < fade : threshold >= -fade;
        clip(isKept ? 1.0f : -1.0f);
    }
}

#endif // ENGINE_LOD_DITHER_HLSLI
