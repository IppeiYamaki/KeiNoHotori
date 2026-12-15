// モーションベクトル（TAA の t1。MotionVectorPass）の段が共有する値と式。速度は画面の UV の差（今 − 前。左上 (0, 0)、右下 (1, 1)）。
// 前のフレームの値は FrameCB（b0）から読む（g_previousViewProjection、g_motionVectorReprojection、前の world の列の場所）。パス自身の定数は持たない。
// 場面の 1 サンプルの深度は番号 5（MotionVectorPass が、多重サンプルなら SceneTargetPass::ResolveDepth で解決した物を置く）。
#ifndef ENGINE_MOTION_VECTOR_HLSLI
#define ENGINE_MOTION_VECTOR_HLSLI

#include "Common.hlsli"

// 前の world の列の 1 つ分のバイト数（C++ の PreviousWorldEntry。ShaderConstants.h の static_assert と同じ）
static const uint PREVIOUS_WORLD_ENTRY_STRIDE = 48u;

// 物の段が、場面の深度と比べる時のずらし（NDC の z。面の傾きの分は PS が fwidth で足す）
static const float MOTION_VECTOR_DEPTH_BIAS = 1.0e-5f;

// 場面の 1 サンプルの深度（近いほど小さい。消す値は 1）
Texture2D<float> GetMotionVectorSceneDepth() { return ResourceDescriptorHeap[g_postEffectSourceTextureIndex]; }

// 描く物の前のフレームのワールド行列（物の表と同じ番号で、前の world の列から読む。列ごとの 3 つの float4 から行優先の行列に戻す）
float4x4 LoadPreviousObjectWorld()
{
    ByteAddressBuffer table = ResourceDescriptorHeap[g_previousWorldTableIndex];
    const uint address = g_previousWorldTableOffset + (g_objectIndex + g_objectInstance) * PREVIOUS_WORLD_ENTRY_STRIDE;
    const float4 c0 = table.Load<float4>(address);
    const float4 c1 = table.Load<float4>(address + 16);
    const float4 c2 = table.Load<float4>(address + 32);
    return float4x4(c0.x, c1.x, c2.x, 0.0f, c0.y, c1.y, c2.y, 0.0f, c0.z, c1.z, c2.z, 0.0f, c0.w, c1.w, c2.w, 1.0f);
}

// クリップ空間の位置を画面の UV にする（y は下が +）
float2 MotionVectorClipToUv(float4 clip)
{
    const float2 ndc = clip.xy / clip.w;
    return float2(ndc.x * 0.5f + 0.5f, -ndc.y * 0.5f + 0.5f);
}

// 今と前のクリップ空間の位置から速度（今 − 前の UV）を出す。どちらかがカメラの後ろ（w ≤ 0）なら 0（C++ の ComputeMotionVectorUv と同じ）
float2 ComputeMotionVector(float4 currentClip, float4 previousClip)
{
    if (currentClip.w <= 0.0f || previousClip.w <= 0.0f)
    {
        return float2(0.0f, 0.0f);
    }
    return MotionVectorClipToUv(currentClip) - MotionVectorClipToUv(previousClip);
}

#endif
