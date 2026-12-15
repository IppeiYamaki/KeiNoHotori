// 影の絵のメッシュシェーダーの道の増幅シェーダー（DOD-2 の ⑩b。as_6_6）。標準の Shadow の、スキンの無い物を、塊（メッシュレット）ごとに今描いている影の枠の箱
// （b5 の g_shadowCasterViewProjection の 6 面。平行光源の段も、点の光とスポットの枠も同じ形）で選んでから ShadowMS で描く。法線の錐は試さない（影の絵は裏も描く）。
// グループ 1 つ = インスタンス 1 つ（SV_GroupID.y）の塊 MODEL_AS_GROUP_SIZE 個（SV_GroupID.x）。ShadowItemDrawer が枠ごとに DispatchMesh する。

#include "ModelMeshlet.hlsli"

groupshared ModelMeshletPayload s_payload;
groupshared uint s_visibleCount; // 残った塊の数（payload に詰めた数）

[numthreads(MODEL_AS_GROUP_SIZE, 1, 1)]
void main(uint groupThreadId : SV_GroupThreadID, uint3 groupId : SV_GroupID)
{
    g_objectInstance = groupId.y;
    if (groupThreadId == 0)
    {
        s_visibleCount = 0;
        s_payload.ObjectInstance = groupId.y;
    }
    GroupMemoryBarrierWithGroupSync();
    const uint localIndex = groupId.x * MODEL_AS_GROUP_SIZE + groupThreadId;
    const uint meshletIndex = g_meshletFirst + localIndex;
    const bool isTested = localIndex < g_meshletCount;
    bool isVisible = isTested;
    if (isVisible && (g_meshletCullFlags & MESHLET_CULL_FRUSTUM) != 0)
    {
        const float4x4 world = LoadObjectWorld();
        const MeshletBounds bounds = LoadMeshletBounds(meshletIndex);
        const float3 worldCenter = mul(float4(bounds.Center, 1.0f), world).xyz;
        // 大きさは一様の前提だが、外さないように 3 つの軸の長さの大きい方を掛ける（ModelAS と同じ）
        const float scale = sqrt(max(dot(world[0].xyz, world[0].xyz), max(dot(world[1].xyz, world[1].xyz), dot(world[2].xyz, world[2].xyz))));
        if (IsSphereOutsideFrustum(g_shadowCasterViewProjection, worldCenter, bounds.Radius * scale))
        {
            isVisible = false;
        }
    }
    // Debug の数え札（DOD-2 の ⑫b。影は視錐台だけなので、行き先は描いたか視錐台。止めた視点は使わない）
    if (g_meshletDebugOffset != MESHLET_NO_BUFFER)
    {
        CountMeshletOutcome(LoadMeshletDebug(g_meshletDebugOffset), isTested, isVisible ? MESHLET_OUTCOME_DRAWN : MESHLET_OUTCOME_FRUSTUM);
    }
    // 残った塊を前から詰める（ModelAS と同じ）
    const uint visibleCount = WaveActiveCountBits(isVisible);
    const uint slotInWave = WavePrefixCountBits(isVisible);
    uint waveBase = 0;
    if (WaveIsFirstLane())
    {
        InterlockedAdd(s_visibleCount, visibleCount, waveBase);
    }
    waveBase = WaveReadLaneFirst(waveBase);
    if (isVisible)
    {
        s_payload.MeshletIndices[waveBase + slotInWave] = meshletIndex;
    }
    GroupMemoryBarrierWithGroupSync();
    DispatchMesh(s_visibleCount, 1, 1, s_payload);
}
