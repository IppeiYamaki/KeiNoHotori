// 深度の山（Hi-Z）の段 0 を、多重サンプルの場面の深度から作る（DOD-2 の ⑦。段 0 の画素は、画面の 2 × 2 の画素の全部のサンプルの最大。画面の外は遠い値）。
// サンプル 0 だけを読む AO の深度の写し（MsaaDepthResolvePS）は使わない（縁で遮る物が実より大きくなり、見える物を消しうるため）。
#include "HiZBuild.hlsli"

[numthreads(HIZ_BUILD_GROUP_SIZE, HIZ_BUILD_GROUP_SIZE, 1)]
void main(uint3 DispatchThreadId : SV_DispatchThreadID)
{
    if (DispatchThreadId.x >= g_hiZTargetSize.x || DispatchThreadId.y >= g_hiZTargetSize.y)
    {
        return;
    }
    Texture2DMS<float> depth = ResourceDescriptorHeap[GetComputeIndex(HIZ_BUILD_SOURCE_SLOT)];
    float farthest = 0.0f;
    for (uint dy = 0; dy < 2; ++dy)
    {
        for (uint dx = 0; dx < 2; ++dx)
        {
            const uint2 pixel = DispatchThreadId.xy * 2 + uint2(dx, dy);
            if (!all(pixel < g_hiZSourceSize))
            {
                farthest = max(farthest, HIZ_BUILD_FAR_DEPTH);
                continue;
            }
            for (uint sample = 0; sample < g_hiZSampleCount; ++sample)
            {
                farthest = max(farthest, depth.Load(int2(pixel), sample));
            }
        }
    }
    RWTexture2D<float> target = ResourceDescriptorHeap[GetComputeIndex(HIZ_BUILD_TARGET_SLOT)];
    target[DispatchThreadId.xy] = farthest;
}
