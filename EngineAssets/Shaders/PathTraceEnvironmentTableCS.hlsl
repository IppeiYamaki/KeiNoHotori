// パストレースの環境の累積和を作る計算シェーダー（PT4。計画の問 T29）。環境のキューブが作り直されたフレームに、PathTracePass が 2 回流す
// （標準の計算のルートシグネチャ。FW12-GPU-001）。表の並びは PathTraceEnvironment.hlsli。
// - 段 0（行の数の線。64 本ずつのグループ）: 線ごとに 1 行の画素の「輝度 × 立体角」を足し、行の条件付きの累積和（終わりを 1）と、行の和を書く。
// - 段 1（1 本だけ）: 行の和を足して、周辺の累積和（終わりを 1）と全体の和を書く。
// 資源の番号（b12）: 0 は環境のキューブの TEXTURE2DARRAY の SRV（ミップ 0 を画素ごとに読む）、1 は表の UAV。
// Debug と Development だけでビルドする（Directory.Build.targets の PathTrace*.hlsl）。
#include "ComputeCommon.hlsli"
#include "PathTraceEnvironment.hlsli"

cbuffer PathTraceEnvironmentTableBuffer : register(ENGINE_COMPUTE_CONSTANTS_REGISTER)
{
    uint g_pteStage; // 0 は行、1 は周辺（C++ の PathTraceEnvironmentTableCB）
    uint3 g_ptePad;
};

static const uint PATH_TRACE_ENVIRONMENT_TABLE_GROUP_SIZE = 64; // C++ の kEnvironmentTableGroupSize と同じ
static const uint PATH_TRACE_ENVIRONMENT_INDEX_CUBE = 0;
static const uint PATH_TRACE_ENVIRONMENT_INDEX_TABLE = 1;

[numthreads(PATH_TRACE_ENVIRONMENT_TABLE_GROUP_SIZE, 1, 1)]
void main(uint3 dispatchId : SV_DispatchThreadID)
{
    RWStructuredBuffer<float> table = ResourceDescriptorHeap[GetComputeIndex(PATH_TRACE_ENVIRONMENT_INDEX_TABLE)];
    if (g_pteStage == 0u)
    {
        const uint row = dispatchId.x;
        if (row >= PATH_TRACE_ENVIRONMENT_ROW_COUNT)
        {
            return;
        }
        const Texture2DArray<float4> cube = ResourceDescriptorHeap[GetComputeIndex(PATH_TRACE_ENVIRONMENT_INDEX_CUBE)];
        const uint face = row / PATH_TRACE_ENVIRONMENT_SIZE;
        const uint y = row % PATH_TRACE_ENVIRONMENT_SIZE;
        const uint begin = row * PATH_TRACE_ENVIRONMENT_SIZE;
        float sum = 0.0f;
        [loop] for (uint x = 0u; x < PATH_TRACE_ENVIRONMENT_SIZE; ++x)
        {
            const float3 color = cube.Load(int4(x, y, face, 0)).rgb;
            float luminance = dot(color, float3(0.2126f, 0.7152f, 0.0722f));
            luminance = luminance > 0.0f ? min(luminance, 65504.0f) : 0.0f; // 負と NaN は 0、無限は半精度の上限（重みを有限に保つ）
            sum += (luminance + PATH_TRACE_ENVIRONMENT_LUMINANCE_FLOOR) * PathTraceEnvironmentTexelSolidAngle(uint2(x, y));
            table[begin + x] = sum;
        }
        const float inverse = 1.0f / sum; // 下限があるので sum は 0 より大きい
        [loop] for (uint i = 0u; i < PATH_TRACE_ENVIRONMENT_SIZE - 1u; ++i)
        {
            table[begin + i] *= inverse;
        }
        table[begin + PATH_TRACE_ENVIRONMENT_SIZE - 1u] = 1.0f;
        table[PATH_TRACE_ENVIRONMENT_MARGINAL_OFFSET + row] = sum;
    }
    else if (dispatchId.x == 0u)
    {
        float sum = 0.0f;
        [loop] for (uint row = 0u; row < PATH_TRACE_ENVIRONMENT_ROW_COUNT; ++row)
        {
            sum += table[PATH_TRACE_ENVIRONMENT_MARGINAL_OFFSET + row];
            table[PATH_TRACE_ENVIRONMENT_MARGINAL_OFFSET + row] = sum;
        }
        const float inverse = 1.0f / sum;
        [loop] for (uint i = 0u; i < PATH_TRACE_ENVIRONMENT_ROW_COUNT - 1u; ++i)
        {
            table[PATH_TRACE_ENVIRONMENT_MARGINAL_OFFSET + i] *= inverse;
        }
        table[PATH_TRACE_ENVIRONMENT_MARGINAL_OFFSET + PATH_TRACE_ENVIRONMENT_ROW_COUNT - 1u] = 1.0f;
        table[PATH_TRACE_ENVIRONMENT_TOTAL_OFFSET] = sum;
    }
}
