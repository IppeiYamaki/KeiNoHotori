// 自動の露出（9e5c）の 2 回目: 全部の枠の平均から目標の倍率を出し、今の倍率を目標へ近づけて、視点ごとの値に書く。1 つの群（256 スレッド）だけを流す。
// 各スレッドが枠を 256 個おきに足し（2,304 個なら 9 個ずつ）、共有のメモリの木の形で 1 つにする（足す順は決まっているので、結果はいつも同じ）。
// 今の倍率が使えない値（初めの中身、0 以下、NaN）か、リセットの印が立っていれば、目標へすぐ合わせる。
#include "AutoExposure.hlsli"

groupshared float g_autoExposureSums[AUTO_EXPOSURE_ADAPT_GROUP_SIZE];

[numthreads(AUTO_EXPOSURE_ADAPT_GROUP_SIZE, 1, 1)]
void main(uint GroupIndex : SV_GroupIndex)
{
    const RWStructuredBuffer<float> cells = ResourceDescriptorHeap[GetComputeIndex(AUTO_EXPOSURE_CELLS_SLOT)];
    float sum = 0.0f;
    for (uint cell = GroupIndex; cell < AUTO_EXPOSURE_CELL_COUNT; cell += AUTO_EXPOSURE_ADAPT_GROUP_SIZE)
    {
        sum += cells[cell];
    }
    g_autoExposureSums[GroupIndex] = sum;
    GroupMemoryBarrierWithGroupSync();
    [unroll] for (uint stride = AUTO_EXPOSURE_ADAPT_GROUP_SIZE / 2; stride > 0; stride /= 2)
    {
        if (GroupIndex < stride)
        {
            g_autoExposureSums[GroupIndex] += g_autoExposureSums[GroupIndex + stride];
        }
        GroupMemoryBarrierWithGroupSync();
    }
    if (GroupIndex == 0)
    {
        RWStructuredBuffer<float> values = ResourceDescriptorHeap[GetComputeIndex(AUTO_EXPOSURE_VALUES_SLOT)];
        const float averageLog2Luminance = g_autoExposureSums[0] / AUTO_EXPOSURE_CELL_COUNT;
        const float target = ComputeAutoExposureTargetCS(averageLog2Luminance);
        const float current = values[AUTO_EXPOSURE_SCALE_ELEMENT];
        const bool isCurrentUsable = !isnan(current) && current > 0.0f && !isinf(current);
        values[AUTO_EXPOSURE_SCALE_ELEMENT] = g_autoExposureReset != 0u || !isCurrentUsable ? target : StepAutoExposureCS(current, target, g_autoExposureDeltaTime);
        values[AUTO_EXPOSURE_AVERAGE_LUMINANCE_ELEMENT] = exp2(averageLog2Luminance);
    }
}
