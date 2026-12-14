// 深度の山（Hi-Z）の段 1 から後を、前の段の 2 × 2 の最大で作る（DOD-2 の ⑦。前の段の外は遠い値。前の段も UAV で読む（全部の段を UNORDERED_ACCESS のまま
// 作り、段の間は C++ が UAV のバリアを張る））。
#include "HiZBuild.hlsli"

[numthreads(HIZ_BUILD_GROUP_SIZE, HIZ_BUILD_GROUP_SIZE, 1)]
void main(uint3 DispatchThreadId : SV_DispatchThreadID)
{
    if (DispatchThreadId.x >= g_hiZTargetSize.x || DispatchThreadId.y >= g_hiZTargetSize.y)
    {
        return;
    }
    RWTexture2D<float> source = ResourceDescriptorHeap[GetComputeIndex(HIZ_BUILD_SOURCE_SLOT)];
    float farthest = 0.0f;
    for (uint dy = 0; dy < 2; ++dy)
    {
        for (uint dx = 0; dx < 2; ++dx)
        {
            const uint2 texel = DispatchThreadId.xy * 2 + uint2(dx, dy);
            farthest = max(farthest, all(texel < g_hiZSourceSize) ? source[texel] : HIZ_BUILD_FAR_DEPTH);
        }
    }
    RWTexture2D<float> target = ResourceDescriptorHeap[GetComputeIndex(HIZ_BUILD_TARGET_SLOT)];
    target[DispatchThreadId.xy] = farthest;
}
