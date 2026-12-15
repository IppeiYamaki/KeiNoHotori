// モデルのメッシュシェーダーの道の増幅シェーダー（DOD-2 の ⑩。as_6_6）。標準の Lit・Toon・Unlit・Pbr・MToon の、不透明でスキンの無い物を、塊（メッシュレット）ごとに
// 視錐台と法線の錐と、遮蔽（2 段の Hi-Z。DOD-2 の ⑪）で選んでから ModelMS で描く。
// グループ 1 つ = インスタンス 1 つ（SV_GroupID.y。まとめた描画の中の番号）の塊 MODEL_AS_GROUP_SIZE 個（SV_GroupID.x）。スレッド 1 つが塊 1 つを試し、
// 残った塊の番号を payload に詰めて、その数だけ MS のグループを起こす。試しの種類は RenderItemDrawer が g_meshletCullFlags に置く。
// 遮蔽は g_meshletOcclusionIndex が MESHLET_NO_BUFFER でないときだけ（その位置の試しの値の段で、1 段目か 2 段目かが決まる。ModelMeshlet.hlsli）。
// Debug の塊（g_meshletDebugOffset。⑫b）があれば、行き先ごとの数を数え札に足し、止めた視点で視錐台と錐を試す。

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
    uint outcome = MESHLET_OUTCOME_DRAWN; // 捨てた訳（数え札だけが読む。DOD-2 の ⑫b）
    // 視錐台と錐に使う視点（Debug の「カリングの視点を止める」の間は、止めた時の視点。⑫b。Release はいつも今の視点）
    float4x4 cullViewProjection = g_viewProjection;
    float3 cullCameraPosition = g_cameraPosition;
    MeshletDebug debug = (MeshletDebug)0;
    if (g_meshletDebugOffset != MESHLET_NO_BUFFER)
    {
        debug = LoadMeshletDebug(g_meshletDebugOffset);
        if ((debug.Flags & MESHLET_DEBUG_FLAG_FROZEN) != 0)
        {
            cullViewProjection = debug.FrozenViewProjection;
            cullCameraPosition = debug.FrozenCameraPosition;
        }
    }
    if (isVisible && (g_meshletCullFlags != 0 || g_meshletOcclusionIndex != MESHLET_NO_BUFFER))
    {
        const float4x4 world = LoadObjectWorld();
        const MeshletBounds bounds = LoadMeshletBounds(meshletIndex);
        const float3 worldCenter = mul(float4(bounds.Center, 1.0f), world).xyz;
        // 大きさは一様の前提だが、外さないように 3 つの軸の長さの大きい方を掛ける
        const float scale = sqrt(max(dot(world[0].xyz, world[0].xyz), max(dot(world[1].xyz, world[1].xyz), dot(world[2].xyz, world[2].xyz))));
        if ((g_meshletCullFlags & MESHLET_CULL_FRUSTUM) != 0 && IsSphereOutsideFrustum(cullViewProjection, worldCenter, bounds.Radius * scale))
        {
            isVisible = false;
            outcome = MESHLET_OUTCOME_FRUSTUM;
        }
        // 錐: 鏡に映した物（行列の向きが裏返る）は、三角形の表と裏が入れ替わるので試さない。錐の無い塊（切りが 1 以上）も試さない
        const float3x3 rotation = (float3x3)world;
        const bool isMirrored = determinant(rotation) < 0.0f;
        if (isVisible && (g_meshletCullFlags & MESHLET_CULL_CONE) != 0 && !isMirrored && bounds.ConeCutoff < 1.0f)
        {
            const float3 worldApex = mul(float4(bounds.ConeApex, 1.0f), world).xyz;
            const float3 worldAxis = normalize(mul(bounds.ConeAxis, rotation));
            if (dot(normalize(worldApex - cullCameraPosition), worldAxis) >= bounds.ConeCutoff)
            {
                isVisible = false;
                outcome = MESHLET_OUTCOME_CONE;
            }
        }
        // 遮蔽: 2 段目は 1 段目と同じ視錐台と錐の試しの後に、1 段目で隠れていた塊だけを選ぶ
        if (isVisible && g_meshletOcclusionIndex != MESHLET_NO_BUFFER)
        {
            outcome = TestMeshletOcclusion(g_meshletOcclusionIndex, worldCenter, bounds.Radius * scale);
            isVisible = outcome == MESHLET_OUTCOME_DRAWN;
        }
    }
    if (g_meshletDebugOffset != MESHLET_NO_BUFFER)
    {
        CountMeshletOutcome(debug, isTested, outcome);
    }
    // 残った塊を前から詰める（同じ波の中で数える。グループは波 1 つ（32 スレッド）とは限らないので、groupshared の数で足す）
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
