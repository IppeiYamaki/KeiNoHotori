// 体積の火: 圧力を赤黒ガウス・ザイデルで 1 色ぶん解く（1 枚をその場で書く）。床は通さず、横と上は開いている（外の圧力 0）。
#include "FireVolumeCommon.hlsli"

// (x, y, z) の隣のマスの圧力（横と上の外は 0、床の下は同じマスの値）
float ReadNeighbor(RWTexture3D<float> pressure, int3 cell, float center)
{
    if (cell.y < 0)
    {
        return center;
    }
    if (any(cell < int3(0, 0, 0)) || any(cell >= int3(g_fireGridSize)))
    {
        return 0.0f;
    }
    return pressure[cell];
}

[numthreads(FIRE_GROUP_SIZE, FIRE_GROUP_SIZE, FIRE_GROUP_SIZE)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (any(id >= g_fireGridSize) || ((id.x + id.y + id.z) & 1u) != GetComputeIndex(FIRE_SLOT_COLOR))
    {
        return;
    }
    RWTexture3D<float> pressure = ResourceDescriptorHeap[GetComputeIndex(FIRE_SLOT_PRESSURE)];
    Texture3D<float> divergence = ResourceDescriptorHeap[GetComputeIndex(FIRE_SLOT_DIVERGENCE)];
    const int3 cell = int3(id);
    const float center = pressure[cell];
    const float sum = ReadNeighbor(pressure, cell + int3(1, 0, 0), center) + ReadNeighbor(pressure, cell - int3(1, 0, 0), center) +
                      ReadNeighbor(pressure, cell + int3(0, 1, 0), center) + ReadNeighbor(pressure, cell - int3(0, 1, 0), center) +
                      ReadNeighbor(pressure, cell + int3(0, 0, 1), center) + ReadNeighbor(pressure, cell - int3(0, 0, 1), center);
    const float solved = (sum - g_fireCellSize * g_fireCellSize * divergence[id]) / 6.0f;
    pressure[cell] = (solved == solved && abs(solved) < 1.0e4f) ? solved : 0.0f;
}
