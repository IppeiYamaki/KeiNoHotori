// 濡れの仕組みの頂点の水（wt2）: 頂点ごとの今のワールドの位置と法線を作る（毎フレームの 1 つ目）。スキンの物は、リングに置いたスキンの行で、
// LitSkinnedVS と同じ式（Skinning.hlsli の SkinPositionNormal）でスキンする（頂点モーフの差分は足さない。水の流れの向きには小さいため）。
// あわせて、筋と水滴の模様（wt3）の向きを書く: ワールドの下（−y）を、物の行列の回転の逆（転置。大きさは一様の前提）とスキンの行の回転の逆（転置）で、
// 休みの姿勢のモデルの空間へ戻し、休みの姿勢の面に写す（腕を上げれば、腕の筋の向きも変わる。問 W3-1 の A）。面が真上か真下を向く所は、写した長さが 0 に近い（w）。
#include "WetnessFlowCommon.hlsli"

[numthreads(WETNESS_GROUP_SIZE, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    const uint vertex = id.x;
    if (vertex >= g_wetVertexCount)
    {
        return;
    }
    ByteAddressBuffer vertices = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_SOURCE_VERTICES)];
    RWByteAddressBuffer positions = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_POSITIONS)];
    float3 position = asfloat(vertices.Load3(vertex * 32u));
    float3 normal = asfloat(vertices.Load3(vertex * 32u + 12u));
    const float3 restNormal = normal;
    // ワールドの下を、物の行列の回転の逆でモデルの空間へ（行ベクトルの形の v × W の逆は、回転だけなら W × v）
    float3 down = mul((float3x3)g_wetWorld, float3(0.0f, -1.0f, 0.0f));
    if (g_wetHasSkin != 0u)
    {
        ByteAddressBuffer weights = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_SKIN_WEIGHTS)];
        ByteAddressBuffer rows = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_SKIN_ROWS)];
        const uint2 packedIndices = weights.Load2(vertex * 24u);
        const uint4 boneIndices = uint4(packedIndices.x & 0xFFFFu, packedIndices.x >> 16, packedIndices.y & 0xFFFFu, packedIndices.y >> 16);
        const float4 boneWeights = asfloat(weights.Load4(vertex * 24u + 8u));
        float4 row0 = 0.0f;
        float4 row1 = 0.0f;
        float4 row2 = 0.0f;
        [unroll]
        for (uint i = 0; i < 4; ++i)
        {
            const uint first = g_wetSkinRowsOffset + boneIndices[i] * 48u;
            row0 += asfloat(rows.Load4(first)) * boneWeights[i];
            row1 += asfloat(rows.Load4(first + 16u)) * boneWeights[i];
            row2 += asfloat(rows.Load4(first + 32u)) * boneWeights[i];
        }
        const float4 position1 = float4(position, 1.0f);
        position = float3(dot(row0, position1), dot(row1, position1), dot(row2, position1));
        normal = float3(dot(row0.xyz, normal), dot(row1.xyz, normal), dot(row2.xyz, normal));
        // スキンの回転の逆（列ベクトルの形の S × v の逆は、回転だけなら S の転置）で、休みの姿勢へ戻す
        down = row0.xyz * down.x + row1.xyz * down.y + row2.xyz * down.z;
    }
    const float3 worldPosition = mul(float4(position, 1.0f), g_wetWorld).xyz;
    // 今の速さ（前のフレームの位置との差。初めのフレームと時間 0 のフレームは 0。滴が受け継ぐ。wt4）
    RWByteAddressBuffer velocities = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_VELOCITIES)];
    float3 velocity = float3(0.0f, 0.0f, 0.0f);
    if (g_wetHasPrevious != 0u && g_wetDeltaTime > 0.0f)
    {
        velocity = (worldPosition - asfloat(positions.Load3(vertex * 32u))) / g_wetDeltaTime;
        const float speed = length(velocity);
        velocity = speed > WETNESS_MAX_SPEED ? velocity * (WETNESS_MAX_SPEED / speed) : velocity;
    }
    if (g_wetDeltaTime > 0.0f || g_wetHasPrevious == 0u)
    {
        velocities.Store3(vertex * 16u, asuint(velocity)); // w は滴の溜まり（足す段が書く）
    }
    const float3 worldNormal = mul(normal, (float3x3)g_wetWorld);
    const float normalLength = length(worldNormal);
    positions.Store4(vertex * 32u, asuint(float4(worldPosition, 1.0f)));
    positions.Store4(vertex * 32u + 16u, asuint(float4(normalLength > 0.0f ? worldNormal / normalLength : float3(0.0f, 1.0f, 0.0f), 0.0f)));
    // 休みの姿勢の面に写した下の向き（長さ 1 に直し、w に面に沿う割合 0〜1 を入れる）
    RWByteAddressBuffer flowDown = ResourceDescriptorHeap[GetComputeIndex(WETNESS_SLOT_FLOW_DOWN)];
    const float downLength = length(down);
    const float restNormalLength = length(restNormal);
    const float3 unitDown = downLength > 0.0f ? down / downLength : float3(0.0f, -1.0f, 0.0f);
    const float3 unitNormal = restNormalLength > 0.0f ? restNormal / restNormalLength : float3(0.0f, 1.0f, 0.0f);
    const float3 tangentDown = unitDown - unitNormal * dot(unitDown, unitNormal);
    const float tangentLength = length(tangentDown);
    flowDown.Store4(vertex * 16u, asuint(tangentLength > 1.0e-4f ? float4(tangentDown / tangentLength, tangentLength) : float4(0.0f, 0.0f, 0.0f, 0.0f)));
}
