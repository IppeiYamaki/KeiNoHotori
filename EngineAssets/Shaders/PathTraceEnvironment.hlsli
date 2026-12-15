// パストレースの環境の累積和（PT4。計画の問 T29）。作る側（PathTraceEnvironmentTableCS.hlsl。標準の計算のルートシグネチャ）と、引く側（PathTraceCS.hlsl）が共有する。
// 表は StructuredBuffer<float> の 1 本（C++ の PathTracePass::kEnvironmentTableCount 個）:
// - [0, 行の数 × 一辺): 行ごとの条件付きの累積和（行 = 面 × 一辺 + 面の中の y。行の中の x の順に足し、行の終わりを 1 にした値）
// - [行の数 × 一辺, + 行の数): 行の周辺の累積和（行の和を行の順に足し、終わりを 1 にした値）
// - その次の 1 つ: 全体の和（輝度 × 立体角。確かめ用）
// 画素の重みは、環境のキューブのミップ 0 の画素の「輝度 × 画素の立体角」（引くキューブと同じ画素。小さい下限を足して、どの向きも pdf を 0 にしない）。
// 引くときは、面と行と列を累積和の二分探索で選び、画素の中は面の上で一様（pdf は面の上の一様を立体角へ直す (1 + s² + t²)^(3/2) を掛ける）。
#ifndef ENGINE_PATH_TRACE_ENVIRONMENT_HLSLI
#define ENGINE_PATH_TRACE_ENVIRONMENT_HLSLI

#include "CubeMapFace.hlsli"

// キューブのミップ 0 の一辺の画素の数（C++ の EnvironmentMap::kCubeSize と同じ）と、面の数
static const uint PATH_TRACE_ENVIRONMENT_SIZE = 64;
static const uint PATH_TRACE_ENVIRONMENT_FACE_COUNT = 6;
static const uint PATH_TRACE_ENVIRONMENT_ROW_COUNT = PATH_TRACE_ENVIRONMENT_FACE_COUNT * PATH_TRACE_ENVIRONMENT_SIZE;
// 表の中の位置（float の番号）
static const uint PATH_TRACE_ENVIRONMENT_MARGINAL_OFFSET = PATH_TRACE_ENVIRONMENT_ROW_COUNT * PATH_TRACE_ENVIRONMENT_SIZE;
static const uint PATH_TRACE_ENVIRONMENT_TOTAL_OFFSET = PATH_TRACE_ENVIRONMENT_MARGINAL_OFFSET + PATH_TRACE_ENVIRONMENT_ROW_COUNT;
// 画素の輝度に足す下限（どの向きも pdf を 0 にしない。空の明るさ（0.01〜数十）より十分小さい、自分で決めた値）
static const float PATH_TRACE_ENVIRONMENT_LUMINANCE_FLOOR = 1e-6f;

// 面の上の点 (x, y)（−1〜1）までの、面の角からの立体角の積分の形（画素の立体角は、4 つの角の値の足し引き）
float PathTraceEnvironmentAreaElement(float x, float y)
{
    return atan2(x * y, sqrt(x * x + y * y + 1.0f));
}

// 面の中の画素 (x, y) の立体角
float PathTraceEnvironmentTexelSolidAngle(uint2 texel)
{
    const float scale = 2.0f / (float)PATH_TRACE_ENVIRONMENT_SIZE;
    const float2 low = float2(texel) * scale - 1.0f;
    const float2 high = low + scale;
    return PathTraceEnvironmentAreaElement(low.x, low.y) - PathTraceEnvironmentAreaElement(low.x, high.y) - PathTraceEnvironmentAreaElement(high.x, low.y) +
        PathTraceEnvironmentAreaElement(high.x, high.y);
}

// 累積和 table の [begin, begin + count) から、値が u より大きい最初の番号（u は 0 以上 1 未満。終わりは 1 なので、必ず見つかる）
uint SearchPathTraceEnvironmentCdf(StructuredBuffer<float> table, uint begin, uint count, float u)
{
    uint low = 0u;
    uint high = count - 1u;
    [loop] while (low < high)
    {
        const uint middle = (low + high) / 2u;
        if (table[begin + middle] > u)
        {
            high = middle;
        }
        else
        {
            low = middle + 1u;
        }
    }
    return low;
}

// 累積和の番号 index の確率（前との差）
float GetPathTraceEnvironmentCdfProbability(StructuredBuffer<float> table, uint begin, uint index)
{
    return table[begin + index] - (index > 0u ? table[begin + index - 1u] : 0.0f);
}

// 行 row の画素 column を引く確率と、面の上の点 st（−1〜1）から、向きの pdf（立体角あたり）
float GetPathTraceEnvironmentTexelPdf(StructuredBuffer<float> table, uint row, uint column, float2 st)
{
    const float texelProbability = GetPathTraceEnvironmentCdfProbability(table, PATH_TRACE_ENVIRONMENT_MARGINAL_OFFSET, row) *
        GetPathTraceEnvironmentCdfProbability(table, row * PATH_TRACE_ENVIRONMENT_SIZE, column);
    const float texelArea = 4.0f / (float)(PATH_TRACE_ENVIRONMENT_SIZE * PATH_TRACE_ENVIRONMENT_SIZE);
    const float jacobian = 1.0f + dot(st, st);
    return texelProbability * jacobian * sqrt(jacobian) / texelArea;
}

// 累積和で向きを引く（random は 4 つの 0〜1 の乱数）。pdf は立体角あたり（0 なら引けなかった）
float3 SamplePathTraceEnvironmentDirection(StructuredBuffer<float> table, float4 random, out float pdf)
{
    const uint row = SearchPathTraceEnvironmentCdf(table, PATH_TRACE_ENVIRONMENT_MARGINAL_OFFSET, PATH_TRACE_ENVIRONMENT_ROW_COUNT, random.x);
    const uint column = SearchPathTraceEnvironmentCdf(table, row * PATH_TRACE_ENVIRONMENT_SIZE, PATH_TRACE_ENVIRONMENT_SIZE, random.y);
    const uint face = row / PATH_TRACE_ENVIRONMENT_SIZE;
    const float2 position = (float2(column, row % PATH_TRACE_ENVIRONMENT_SIZE) + random.zw) / (float)PATH_TRACE_ENVIRONMENT_SIZE;
    pdf = GetPathTraceEnvironmentTexelPdf(table, row, column, position * 2.0f - 1.0f);
    return GetCubeMapDirection(face, position);
}

// 向き direction（長さ 1）を累積和で引いたときの pdf（立体角あたり。BSDF のレイが外れたときの MIS の重みに使う）
float GetPathTraceEnvironmentPdf(StructuredBuffer<float> table, float3 direction)
{
    float2 position;
    const uint face = GetCubeMapFace(direction, position);
    const uint2 texel = min(uint2(position * (float)PATH_TRACE_ENVIRONMENT_SIZE), PATH_TRACE_ENVIRONMENT_SIZE - 1u);
    return GetPathTraceEnvironmentTexelPdf(table, face * PATH_TRACE_ENVIRONMENT_SIZE + texel.y, texel.x, position * 2.0f - 1.0f);
}

#endif // ENGINE_PATH_TRACE_ENVIRONMENT_HLSLI
