// モーションベクトル（TAA の t1。MotionVectorPass）の 1 段目: 全画面の三角形（頂点のシェーダーは FullScreenVS）で、カメラの動きだけの速度を書く。
// 場面の 1 サンプルの深度（番号 5）と画素の位置から今のクリップ空間の位置を作り、g_motionVectorReprojection（逆の今の view-projection × 前の view-projection）で
// 前のフレームのクリップ空間へ写す。空の画素（深度 1）も、遠くの面としてカメラの回りの動きを書く。動いた物は 2 段目（MotionVectorObjectVS / PS）が上に描き直す。
#include "FullScreen.hlsli"
#include "MotionVector.hlsli"

float2 main(VS_FULL_SCREEN_OUT In) : SV_TARGET
{
    const float depth = GetMotionVectorSceneDepth().Load(int3(int2(In.Position.xy), 0));
    const float4 currentClip = float4(In.TexCoord.x * 2.0f - 1.0f, 1.0f - In.TexCoord.y * 2.0f, depth, 1.0f);
    const float4 previousClip = mul(currentClip, g_motionVectorReprojection);
    return ComputeMotionVector(currentClip, previousClip);
}
