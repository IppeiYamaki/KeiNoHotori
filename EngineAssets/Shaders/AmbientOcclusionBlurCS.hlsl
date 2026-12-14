// 遮蔽（AO。7c-2）の生の AO（AmbientOcclusionRayGen が書いた、届いた割合）を、4 × 4 の箱（-2〜+1。光線の向きの 4 × 4 の模様の 1 周期）で平均し、
// 強さを掛けて（lerp(1, 平均, 強さ)）ぼかした AO に書く計算シェーダー（cs_6_6。AmbientOcclusionPass が DispatchRays の後に流す）。
// 物の縁をまたいでぼかさないように、ビューの深さが中心と近い画素だけを平均する（深度を読むので、PS でなく計算シェーダーにする。場面の的の深度は DSV に
// 置いたままで、PS からは読めない）。ルートシグネチャと定数（b11）は DispatchRays と同じ（AmbientOcclusionPass の計算のルートシグネチャ）。

#include "AmbientOcclusion.hlsli"

static const int AO_BLUR_OFFSET_LOW = -2;            // 箱の始まり（模様の 1 周期の 4 画素に合わせる）
static const int AO_BLUR_OFFSET_HIGH = 1;            // 箱の終わり
static const float AO_BLUR_DEPTH_TOLERANCE = 0.25f; // 半径に掛けて、ビューの深さの差がこれより小さい画素だけを平均する

[numthreads(AO_BLUR_GROUP_SIZE, AO_BLUR_GROUP_SIZE, 1)]
void main(uint3 DispatchThreadId : SV_DispatchThreadID)
{
    const uint2 pixel = DispatchThreadId.xy;
    if (pixel.x >= g_aoWidth || pixel.y >= g_aoHeight)
    {
        return; // 的の外（グループの端の余り）
    }
    const Texture2D<float> depthTexture = ResourceDescriptorHeap[g_aoDepthTextureIndex];
    const Texture2D<float> source = ResourceDescriptorHeap[g_aoSourceTextureIndex];
    RWTexture2D<float> output = ResourceDescriptorHeap[g_aoBlurOutputTextureIndex];
    const float depth = depthTexture.Load(int3(pixel, 0));
    if (depth >= 1.0f)
    {
        output[pixel] = 1.0f; // 空と、何も描かれていない所は遮られない
        return;
    }
    const float viewDepth = GetViewDepthAO(ReconstructWorldPositionAO(int2(pixel), depth));
    const float tolerance = g_aoRadius * AO_BLUR_DEPTH_TOLERANCE;
    float sum = 0.0f;
    float count = 0.0f;
    for (int y = AO_BLUR_OFFSET_LOW; y <= AO_BLUR_OFFSET_HIGH; ++y)
    {
        for (int x = AO_BLUR_OFFSET_LOW; x <= AO_BLUR_OFFSET_HIGH; ++x)
        {
            const int2 neighbor = clamp(int2(pixel) + int2(x, y), int2(0, 0), int2(g_aoWidth, g_aoHeight) - 1);
            const float neighborDepth = depthTexture.Load(int3(neighbor, 0));
            if (neighborDepth < 1.0f)
            {
                const float neighborViewDepth = GetViewDepthAO(ReconstructWorldPositionAO(neighbor, neighborDepth));
                if (abs(neighborViewDepth - viewDepth) < tolerance)
                {
                    sum += source.Load(int3(neighbor, 0));
                    count += 1.0f;
                }
            }
        }
    }
    // 中心の画素は必ず入る（差が 0）ので count は 1 以上
    const float mean = sum / max(count, 1.0f);
    output[pixel] = lerp(1.0f, mean, g_aoStrength);
}
