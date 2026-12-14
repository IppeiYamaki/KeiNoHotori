// 多重サンプル（MSAA）の場面の的の深度のサンプル 0 を、1 サンプルの深度の的へ写す全画面の三角形のピクセルシェーダー（SceneTargetPass::ResolveDepth。
// 頂点のシェーダーは FullScreenVS。9aa）。遮蔽（AO。AmbientOcclusionPass）が、場面の深度を 1 サンプルの Texture2D で読むため（縁の画素は、サンプル 0 の物の深度になる）。
// 番号 5（Common.hlsli の g_postEffectSourceTextureIndex）に、多重サンプルの深度（R24_UNORM_X8_TYPELESS の Texture2DMS）を置く。
// 描く先は色を持たない深度だけの的で、SceneTargetPass が深度 1 で消してから、LESS_EQUAL で比べて書く PSO で描く（深度は 0〜1 なので、どの画素も通る）。
// 色は出さない（PSO の色の的は 0 枚）。

#include "FullScreen.hlsli"

float main(VS_FULL_SCREEN_OUT In) : SV_Depth
{
    return GetPostEffectSourceMultisampleDepth().Load(int2(In.Position.xy), 0);
}
