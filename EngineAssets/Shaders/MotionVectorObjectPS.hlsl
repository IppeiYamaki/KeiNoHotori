// モーションベクトル（TAA の t1。MotionVectorPass）の 2 段目のピクセルシェーダー: 動いた剛体の速度を、1 段目（カメラの動きだけ）の上に書く。
// 場面の的は多重サンプルのことがあり、速度の的（1 サンプル）と深度の形が合わないので、深度のテストは使わない（深度の形式なしの PSO）。代わりに、
// 場面の 1 サンプルの深度（番号 5）と比べ、物の面が場面の深度より奥の画素（ほかの物に隠れた所）を捨てる。比べのずらしは、面の傾きの分（fwidth）と
// MOTION_VECTOR_DEPTH_BIAS。

#include "MotionVector.hlsli"

struct PS_IN
{
    float4 Position : SV_POSITION;
    float4 CurrentClip : TEXCOORD0;
    float4 PreviousClip : TEXCOORD1;
};

float2 main(PS_IN In) : SV_TARGET
{
    const float sceneDepth = GetMotionVectorSceneDepth().Load(int3(int2(In.Position.xy), 0));
    const float depth = In.Position.z;
    if (depth - fwidth(depth) * 2.0f - MOTION_VECTOR_DEPTH_BIAS > sceneDepth)
    {
        discard;
    }
    return ComputeMotionVector(In.CurrentClip, In.PreviousClip);
}
