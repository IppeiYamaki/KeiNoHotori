// 自動の露出（9e5c）の 1 回目: 枠ごとの明るさ。1 つの群が 1 つの枠（画面を 64 × 36 に分けた 1 つ）を受け持ち、枠の中の 4 × 4 の点の明るさの log2 を平均して、
// 枠の列に書く（全部の枠を足すのは AutoExposureAdaptCS。9e1c の球面調和と同じ「少しずつ足した物を最後に 1 回足す」形）。
#include "AutoExposure.hlsli"

groupshared float g_autoExposureCellSamples[AUTO_EXPOSURE_SAMPLES_PER_CELL_SIDE * AUTO_EXPOSURE_SAMPLES_PER_CELL_SIDE];

[numthreads(AUTO_EXPOSURE_SAMPLES_PER_CELL_SIDE, AUTO_EXPOSURE_SAMPLES_PER_CELL_SIDE, 1)]
void main(uint3 GroupId : SV_GroupID, uint3 GroupThreadId : SV_GroupThreadID, uint GroupIndex : SV_GroupIndex)
{
    // 点の位置: 枠の中を 4 × 4 に分けた小さな四角の真ん中（的の大きさによらず、同じ割合の位置を読む）
    const Texture2D<float4> source = ResourceDescriptorHeap[GetComputeIndex(AUTO_EXPOSURE_SOURCE_SLOT)];
    const float2 cellCount = float2(AUTO_EXPOSURE_CELL_COUNT_X, AUTO_EXPOSURE_CELL_COUNT_Y);
    const float2 sampleUv = (float2(GroupId.xy) + (float2(GroupThreadId.xy) + 0.5f) / AUTO_EXPOSURE_SAMPLES_PER_CELL_SIDE) / cellCount;
    const uint2 sourceSize = uint2(g_autoExposureSourceWidth, g_autoExposureSourceHeight);
    const uint2 pixel = min(uint2(sampleUv * float2(sourceSize)), sourceSize - 1u);
    g_autoExposureCellSamples[GroupIndex] = ComputeAutoExposureLog2LuminanceCS(source.Load(int3(pixel, 0)).rgb);
    GroupMemoryBarrierWithGroupSync();
    // 16 個を 1 つのスレッドが足す（数が少ないので、木の形に足さない。足す順は決まっているので、結果はいつも同じ）
    if (GroupIndex == 0)
    {
        float sum = 0.0f;
        [unroll] for (uint i = 0; i < AUTO_EXPOSURE_SAMPLES_PER_CELL_SIDE * AUTO_EXPOSURE_SAMPLES_PER_CELL_SIDE; ++i)
        {
            sum += g_autoExposureCellSamples[i];
        }
        RWStructuredBuffer<float> cells = ResourceDescriptorHeap[GetComputeIndex(AUTO_EXPOSURE_CELLS_SLOT)];
        cells[GroupId.y * AUTO_EXPOSURE_CELL_COUNT_X + GroupId.x] = sum / (AUTO_EXPOSURE_SAMPLES_PER_CELL_SIDE * AUTO_EXPOSURE_SAMPLES_PER_CELL_SIDE);
    }
}
