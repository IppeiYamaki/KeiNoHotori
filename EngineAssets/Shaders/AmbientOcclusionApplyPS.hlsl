// 遮蔽（AO。7c-2）のぼかした AO を、場面の的に掛ける全画面の三角形のピクセルシェーダー（AmbientOcclusionPass。頂点のシェーダーは FullScreenVS）。
// 番号 5（ポストエフェクトの入力。Common.hlsli の g_postEffectSourceTextureIndex）にぼかした AO（R8_UNORM）を置き、画素どおりに Load して (ao, ao, ao, 1) を出す。
// 掛けるのは C++ 側のブレンド（BlendStateType::Multiply: 描く先 × 出した色。A は変えない）。「AO だけを見る」（Debug の確かめ用）のときは Opaque で、そのまま出す。
// 定数は読まない（強さはぼかしの計算シェーダーが掛けてある）。

#include "FullScreen.hlsli"

float4 main(VS_FULL_SCREEN_OUT In) : SV_TARGET
{
    // AO の的は場面の的と同じ大きさなので、画素の中心ちょうどを Load で読む（位置がずれない）
    const float occlusion = GetPostEffectSourceTexture().Load(int3(In.Position.xy, 0)).r;
    return float4(occlusion, occlusion, occlusion, 1.0f);
}
