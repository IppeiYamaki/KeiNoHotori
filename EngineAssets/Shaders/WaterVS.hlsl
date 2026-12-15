// 水面の頂点シェーダー（WaterPass。9e2w の c③）。頂点のバッファを持たず、SV_VertexID から格子の枡と隅を作り、水の高さ場の点を読んで置く。
// 枡ごとに 2 つの三角形（6 頂点）。4 隅のどれにも水が無い枡は、6 頂点とも同じ点に置いて面積 0 にする（ラスタライザーが捨てる）。

#include "WaterSurface.hlsli"

static const uint2 WATER_QUAD_CORNERS[6] = { uint2(0, 0), uint2(0, 1), uint2(1, 1), uint2(0, 0), uint2(1, 1), uint2(1, 0) };

WaterVertexOut main(uint vertexId : SV_VertexID)
{
    const uint width = GetWaterGridWidth();
    const uint height = GetWaterGridHeight();
    const uint quad = vertexId / 6;
    const uint quadX = quad % (width - 1);
    const uint quadZ = quad / (width - 1);
    WaterVertexOut Out = (WaterVertexOut)0;
    // 枡の 4 隅のどれかに水があれば張る。乾いた隅は、水のある隅の平均の高さ・流れ・泡にする（面が岸の地面にもぐり、地面との交わりで水際がなめらかになる）。
    // ただし位置の高さは、その平均と乾いた点の川床の高さ（乾いた点の surfaceHeight）の低い方にする。斜面の下側の乾いた隅を平均の高さに置くと、面が地面から
    // 浮いて角ばった板に見えるため（9e2w の w1。川床より下へは沈めない。傾きの法線は今までどおり平均の高さで作り、端の反射の向きを変えない）
    const WaterSample corners[4] = { LoadWaterSample(quadX, quadZ), LoadWaterSample(quadX + 1, quadZ), LoadWaterSample(quadX, quadZ + 1), LoadWaterSample(quadX + 1, quadZ + 1) };
    float wetCount = 0.0f;
    float wetHeight = 0.0f;
    float2 wetFlow = float2(0.0f, 0.0f);
    float wetFoam = 0.0f;
    [unroll]
    for (uint i = 0; i < 4; ++i)
    {
        if (corners[i].depth > 0.0f)
        {
            wetCount += 1.0f;
            wetHeight += corners[i].surfaceHeight;
            wetFlow += corners[i].flow;
            wetFoam += corners[i].foam;
        }
    }
    if (wetCount == 0.0f)
    {
        Out.Position = float4(0.0f, 0.0f, -1.0f, 1.0f); // 6 頂点とも同じ点（面積 0。近い面の手前で、画素も出ない）
        return Out;
    }
    const uint2 corner = WATER_QUAD_CORNERS[vertexId % 6];
    const uint column = quadX + corner.x;
    const uint row = quadZ + corner.y;
    WaterSample sample = corners[corner.y * 2 + corner.x];
    float positionHeight = sample.surfaceHeight;
    if (sample.depth <= 0.0f)
    {
        positionHeight = min(wetHeight / wetCount, sample.surfaceHeight);
        sample.surfaceHeight = wetHeight / wetCount;
        sample.flow = wetFlow / wetCount;
        sample.foam = wetFoam / wetCount;
    }
    const float cellSize = GetWaterCellSize();
    const float3 world = float3(GetWaterGridOrigin().x + (float)column * cellSize, positionHeight, GetWaterGridOrigin().y + (float)row * cellSize);
    // 傾きの法線（隣の点の高さの差。端と水の無い隣は自分の高さ）
    const uint left = column > 0 ? column - 1 : column;
    const uint right = column + 1 < width ? column + 1 : column;
    const uint down = row > 0 ? row - 1 : row;
    const uint up = row + 1 < height ? row + 1 : row;
    const WaterSample sampleLeft = LoadWaterSample(left, row);
    const WaterSample sampleRight = LoadWaterSample(right, row);
    const WaterSample sampleDown = LoadWaterSample(column, down);
    const WaterSample sampleUp = LoadWaterSample(column, up);
    const float heightLeft = sampleLeft.depth > 0.0f ? sampleLeft.surfaceHeight : sample.surfaceHeight;
    const float heightRight = sampleRight.depth > 0.0f ? sampleRight.surfaceHeight : sample.surfaceHeight;
    const float heightDown = sampleDown.depth > 0.0f ? sampleDown.surfaceHeight : sample.surfaceHeight;
    const float heightUp = sampleUp.depth > 0.0f ? sampleUp.surfaceHeight : sample.surfaceHeight;
    const float spanX = max((float)(right - left), 1.0f) * cellSize;
    const float spanZ = max((float)(up - down), 1.0f) * cellSize;
    Out.Normal = normalize(float3(-(heightRight - heightLeft) / spanX, 1.0f, -(heightUp - heightDown) / spanZ));
    Out.WorldPosition = world;
    Out.Position = mul(float4(world, 1.0f), g_viewProjection);
    Out.Flow = sample.flow;
    Out.Depth = sample.depth;
    Out.Foam = sample.foam;
    return Out;
}
