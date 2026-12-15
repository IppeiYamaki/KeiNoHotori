// モーションベクトル（TAA の t1。MotionVectorPass）の 2 段目の頂点シェーダー: 動いた剛体を、今の world と前の world（前の world の列。物の表と同じ番号）で
// それぞれ写し、両方のクリップ空間の位置を PS へ渡す。今の world は物の表（b1 の番号）から読む。スキンと頂点モーフの版は無い（t2）。

#include "MotionVector.hlsli"

struct VS_IN
{
    float3 Position : POSITION0;
    float3 Normal : NORMAL0;
    float2 TexCoord : TEXCOORD0;
};

struct VS_OUT
{
    float4 Position : SV_POSITION;
    float4 CurrentClip : TEXCOORD0;  // 今のクリップ空間の位置（SV_POSITION と同じ値。PS が w で割る）
    float4 PreviousClip : TEXCOORD1; // 前のフレームのクリップ空間の位置
};

VS_OUT main(VS_IN In, uint instanceId : SV_InstanceID)
{
    g_objectInstance = instanceId;
    const float4 position = float4(In.Position, 1.0f);
    VS_OUT Out;
    Out.CurrentClip = mul(mul(position, LoadObjectWorld()), g_viewProjection);
    Out.PreviousClip = mul(mul(position, LoadPreviousObjectWorld()), g_previousViewProjection);
    Out.Position = Out.CurrentClip;
    return Out;
}
