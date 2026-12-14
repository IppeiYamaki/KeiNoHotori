// Debug の Scene の窓の「物の番号の的」（R32_UINT）のピクセルシェーダー（EditorPickPass。レーン E）。要求の番号（MaterialCB の g_custom[0].x に asfloat で
// 入れた物。標準の Material の値は読まない）をそのまま書く。基本色のテクスチャのアルファ × 基本色の A が、切り抜きの境目より小さい画素は捨てる
// （切り抜きの葉の透けた所では、後ろの物が当たる。LitPS と同じ比べ方。切り抜きでない Material は境目が 0 で、何も捨てない）。

#include "AlphaCutout.hlsli"

// EditorPick.hlsli の VS_EDITOR_PICK_OUT と対応する
struct PS_IN
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEXCOORD0;
};

uint main(PS_IN In) : SV_TARGET0
{
    const float alpha = GetBaseColorTexture().Sample(g_LinearWrapSampler, In.TexCoord).a * g_baseColor.a;
    // 1 サンプルの的なので、g_alphaToCoverage は 0（境目より小さい画素を clip で捨てる）
    ApplyAlphaCutoutPS(alpha);
    return asuint(g_custom[0].x);
}
