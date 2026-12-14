// 体積の火: 場面の深度（全解像度）を、カメラからの距離（m）に写す。空（深度 1）は FIRE_FAR_DISTANCE。
// レイマーチ（半分の解像度）が 2 × 2 の近い方を読み、戻す PS が画素の距離と比べる（深度の的を描く先に置いたまま読まないため、別の 1 枚にする）。
#include "FireVolumeRender.hlsli"

[numthreads(FIRE_RENDER_GROUP_SIZE, FIRE_RENDER_GROUP_SIZE, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= g_fireFullSize))
    {
        return;
    }
    Texture2D<float> sceneDepth = ResourceDescriptorHeap[GetComputeIndex(FIRE_RENDER_SLOT_SCENE_DEPTH)];
    RWTexture2D<float> distanceOut = ResourceDescriptorHeap[GetComputeIndex(FIRE_RENDER_SLOT_DISTANCE)];
    const float depth = sceneDepth.Load(int3(id.xy, 0));
    if (depth >= 1.0f)
    {
        distanceOut[id.xy] = FIRE_FAR_DISTANCE;
        return;
    }
    const float2 uv = (float2(id.xy) + 0.5f) / float2(g_fireFullSize);
    const float4 clip = float4(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f, depth, 1.0f);
    const float4 world = mul(clip, g_fireInverseViewProjection);
    distanceOut[id.xy] = length(world.xyz / world.w - g_fireCameraPosition);
}
