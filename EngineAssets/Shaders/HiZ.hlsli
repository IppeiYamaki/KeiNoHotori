// 深度の山（Hi-Z）で、囲む球が遮る物の後ろに隠れているかを試す式（DOD-2 の ⑦）。草木のカリング（VegetationCullCS.hlsl）と、後の MS の道の AS（⑪）が使う。
// 決まりは C++ の Source/Engine/Graphics/HiZOcclusion.h の頭と同じ（CPU の写しは ComputeHiZSphereFootprint と IsSphereOccludedByHiZ）。式を変えたら、
// 同じコミットでそちらも直す。
#ifndef ENGINE_HIZ_HLSLI
#define ENGINE_HIZ_HLSLI

// 行列は行優先で扱い、mul(ベクトル, 行列) の順で掛ける（Common.hlsli と同じ）
#pragma pack_matrix(row_major)

// 一番近い深度から引く余白（C++ の kHiZDepthBias。D24 の 1 段の 2 つ分）
static const float HIZ_DEPTH_BIAS = 2.0f / 16777215.0f;
// 画面の外の値（C++ の kHiZFarDepth）
static const float HIZ_FAR_DEPTH = 1.0f;

// 試しの値（C++ の HiZTestParams と同じ中身。cbuffer には呼ぶ側が並べて置く）
struct HiZTestParams
{
    float4x4 View;     // ワールド → ビュー（左手系。前が +z）
    float4 Projection; // 射影の (0,0)、(1,1)、(2,2)、(3,2)
    float2 ScreenSize; // 山を作った画面の大きさ（画素）
    float NearZ;       // 近い面のビューの z
    uint MipCount;     // 山の段の数（0 なら試さない）
};

// 球が山で隠れているか（山は R32_FLOAT のミップの絵。段 k の画素の座標は UV × 画面 ÷ 2^(k+1)。範囲の外は遠い値）
bool IsSphereOccludedByHiZ(HiZTestParams params, Texture2D<float> pyramid, float3 center, float radius)
{
    if (params.MipCount == 0)
    {
        return false;
    }
    const float3 c = mul(float4(center, 1.0f), params.View).xyz;
    // 1. 近い面にかかる球は試さない（NaN も、比べが偽になって試さない）
    if (!(c.z - radius >= params.NearZ))
    {
        return false;
    }
    // 2. 球を投影した円に外接する四角（原点から球に引いた接線の傾き）
    const float czr2 = c.z * c.z - radius * radius;
    const float vx = sqrt(c.x * c.x + czr2);
    const float minX = (vx * c.x - c.z * radius) / (vx * c.z + c.x * radius);
    const float maxX = (vx * c.x + c.z * radius) / (vx * c.z - c.x * radius);
    const float vy = sqrt(c.y * c.y + czr2);
    const float minY = (vy * c.y - c.z * radius) / (vy * c.z + c.y * radius);
    const float maxY = (vy * c.y + c.z * radius) / (vy * c.z - c.y * radius);
    const float minU = 0.5f + 0.5f * minX * params.Projection.x;
    const float maxU = 0.5f + 0.5f * maxX * params.Projection.x;
    const float minV = 0.5f - 0.5f * maxY * params.Projection.y;
    const float maxV = 0.5f - 0.5f * minY * params.Projection.y;
    if (!(minU >= 0.0f) || !(minV >= 0.0f) || !(maxU <= 1.0f) || !(maxV <= 1.0f) || !(minU <= maxU) || !(minV <= maxV))
    {
        return false;
    }
    // 3. 四角が段 0 の画素で 1 以下に収まる段
    const float2 half = params.ScreenSize * 0.5f;
    const float size = max((maxU - minU) * half.x, (maxV - minV) * half.y);
    const uint mip = size <= 1.0f ? 0u : (uint)ceil(log2(size));
    if (mip >= params.MipCount)
    {
        return false;
    }
    const float scale = ldexp(1.0f, -(int)mip);
    const uint x0 = (uint)(minU * half.x * scale);
    const uint x1 = (uint)(maxU * half.x * scale);
    const uint y0 = (uint)(minV * half.y * scale);
    const uint y1 = (uint)(maxV * half.y * scale);
    if (x1 > x0 + 1 || y1 > y0 + 1)
    {
        return false;
    }
    // 4. 触れる 2 × 2 の最大（範囲の外は Load が 0 を返すので、遠い値に替える）
    uint width;
    uint height;
    uint levels;
    pyramid.GetDimensions(mip, width, height, levels);
    const float a = (x0 < width && y0 < height) ? pyramid.Load(int3(x0, y0, mip)) : HIZ_FAR_DEPTH;
    const float b = (x1 < width && y0 < height) ? pyramid.Load(int3(x1, y0, mip)) : HIZ_FAR_DEPTH;
    const float d0 = (x0 < width && y1 < height) ? pyramid.Load(int3(x0, y1, mip)) : HIZ_FAR_DEPTH;
    const float d1 = (x1 < width && y1 < height) ? pyramid.Load(int3(x1, y1, mip)) : HIZ_FAR_DEPTH;
    const float farthest = max(max(a, b), max(d0, d1));
    const float nearestDepth = params.Projection.z + params.Projection.w / (c.z - radius);
    return nearestDepth - HIZ_DEPTH_BIAS > farthest;
}

#endif // ENGINE_HIZ_HLSLI
