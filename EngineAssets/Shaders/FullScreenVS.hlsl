// ポストエフェクトの全画面の三角形の頂点シェーダー（PostEffectPass の 5 つの PS と組む）。入力は SV_VertexID（0〜2）だけで、
// 入力レイアウトを持たない（PostEffectPass が三角形の列で 3 頂点を描く）。画面を覆う大きな三角形 1 つを、画面の上で時計回りに作る
// （既定のラスタライザーの、裏を消す設定で消えない）。

#include "FullScreen.hlsli"

struct VS_IN
{
    uint VertexId : SV_VertexID;
};

VS_FULL_SCREEN_OUT main(VS_IN In)
{
    // 番号 0、1、2 の UV は (0, 0)、(2, 0)、(0, 2)。UV (0, 0) が左上（クリップの (-1, 1)）で、v は下へ増える
    const float2 texCoord = float2((In.VertexId << 1) & 2, In.VertexId & 2);
    VS_FULL_SCREEN_OUT Out;
    // z = 0（PostEffectPass は深度を ReadOnly で比べる。深度は 0〜1 なので必ず通る）
    Out.Position = float4(texCoord * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f), 0.0f, 1.0f);
    Out.TexCoord = texCoord;
    return Out;
}
