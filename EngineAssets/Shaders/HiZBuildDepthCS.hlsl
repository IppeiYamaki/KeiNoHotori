// 深度の山（Hi-Z）の段 0 を、1 サンプルの場面の深度から作る（DOD-2 の ⑦。段 0 の画素は、画面の 2 × 2 の画素の最大。画面の外は遠い値）。
// 多重サンプルの版は HiZBuildDepthMsaaCS.hlsl（同じ形で、全部のサンプルの最大）。
#include "HiZBuild.hlsli"

[numthreads(HIZ_BUILD_GROUP_SIZE, HIZ_BUILD_GROUP_SIZE, 1)]
void main(uint3 DispatchThreadId : SV_DispatchThreadID)
{
    if (DispatchThreadId.x >= g_hiZTargetSize.x || DispatchThreadId.y >= g_hiZTargetSize.y)
    {
        return;
    }
    Texture2D<float> depth = ResourceDescriptorHeap[GetComputeIndex(HIZ_BUILD_SOURCE_SLOT)];
    float farthest = 0.0f;
    for (uint dy = 0; dy < 2; ++dy)
    {
        for (uint dx = 0; dx < 2; ++dx)
        {
            const uint2 pixel = DispatchThreadId.xy * 2 + uint2(dx, dy);
            farthest = max(farthest, all(pixel < g_hiZSourceSize) ? depth.Load(int3(pixel, 0)) : HIZ_BUILD_FAR_DEPTH);
        }
    }
    RWTexture2D<float> target = ResourceDescriptorHeap[GetComputeIndex(HIZ_BUILD_TARGET_SLOT)];
    target[DispatchThreadId.xy] = farthest;
}
