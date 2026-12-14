// Debug の Scene の窓で選んだ物の縁（Unity のオレンジの縁）を、編集用の視点の出力に重ねる全画面の三角形のピクセルシェーダー（EditorSelectionOutlinePass。
// 頂点のシェーダーは FullScreenVS。レーン E）。番号 5（ポストエフェクトの入力の番号）に、選んだ物（と子孫）の形を描いた印の的（R32_UINT。0 は何も無い）の
// SRV を置き、縁の色は MaterialBuffer（b2）の g_custom[0] で受ける（標準のシェーダーは g_custom を読まないので、このパスが自分の値に使う。DebugTargetViewPS と同じ）。
// 印の外の画素のうち、半径 SELECTION_OUTLINE_RADIUS 画素の円の中に印のある画素がある所だけを、縁の色で塗る（ほかの画素は捨てる。印の中も塗らない）。
// 印は深度を見ずに描くので、ほかの物に隠れた所の縁も出る。

#include "FullScreen.hlsli"

// 縁の太さ（画素）
static const int SELECTION_OUTLINE_RADIUS = 2;

// 番号 5 を、印の的（R32_UINT）として引く（共有の Common.hlsli には置かない）
Texture2D<uint> GetSelectionMask() { return ResourceDescriptorHeap[g_postEffectSourceTextureIndex]; }

float4 main(VS_FULL_SCREEN_OUT In) : SV_TARGET
{
    Texture2D<uint> mask = GetSelectionMask();
    uint width;
    uint height;
    mask.GetDimensions(width, height);
    const int2 pixel = int2(In.Position.xy);
    const int2 maxPixel = int2(width, height) - 1;
    // 印の中は塗らない（形の上の色はそのまま）
    if (mask.Load(int3(pixel, 0)) != 0u)
    {
        discard;
    }
    bool isEdge = false;
    [unroll]
    for (int y = -SELECTION_OUTLINE_RADIUS; y <= SELECTION_OUTLINE_RADIUS; ++y)
    {
        [unroll]
        for (int x = -SELECTION_OUTLINE_RADIUS; x <= SELECTION_OUTLINE_RADIUS; ++x)
        {
            if (x * x + y * y <= SELECTION_OUTLINE_RADIUS * SELECTION_OUTLINE_RADIUS)
            {
                const int2 neighbor = clamp(pixel + int2(x, y), int2(0, 0), maxPixel);
                isEdge = isEdge || mask.Load(int3(neighbor, 0)) != 0u;
            }
        }
    }
    if (!isEdge)
    {
        discard;
    }
    return g_custom[0];
}
