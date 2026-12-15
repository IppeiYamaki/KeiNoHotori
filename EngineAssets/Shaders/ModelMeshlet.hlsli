// モデルのメッシュシェーダーの道（DOD-2 の ⑩）の、増幅シェーダー（ModelAS）とメッシュシェーダー（ModelMS）が共有する物。
// RenderItemDrawer が DispatchMesh(ceil(塊の数 / MODEL_AS_GROUP_SIZE), インスタンスの数, 1) で描き、AS のグループ 1 つが、インスタンス 1 つの塊 MODEL_AS_GROUP_SIZE 個を
// 受け持つ。AS は残った塊の番号を payload に詰めて、その数だけ MS のグループを起こす。
#ifndef ENGINE_MODEL_MESHLET_HLSLI
#define ENGINE_MODEL_MESHLET_HLSLI

#include "Meshlet.hlsli"
#include "HiZ.hlsli"

// AS のグループ 1 つが受け持つ塊の数（C++ の kModelMeshletsPerAmplificationGroup と同じ値。DispatchMesh の x はこれで割る）
static const uint MODEL_AS_GROUP_SIZE = 32;

// AS から MS へ渡す物（payload。MS のグループ k は MeshletIndices[k] の塊を出す）
struct ModelMeshletPayload
{
    uint ObjectInstance;                       // 物の番号に足すインスタンスの番号（Common.hlsli の g_objectInstance）
    uint MeshletIndices[MODEL_AS_GROUP_SIZE];  // 描く塊の番号（メッシュレットの表の番号。g_meshletFirst を足した物）
};

// 世界の空間の球が、視錐台の面 plane（ax + by + cz + d >= 0 が内側。長さは 1 にしていない）の外に全部あるか
bool IsSphereOutsidePlane(float4 plane, float3 center, float radius)
{
    const float planeLength = length(plane.xyz);
    // 遠い面の無い射影（無限遠）などで、面が 0 に潰れた物は試さない
    if (planeLength < 1.0e-6f)
    {
        return false;
    }
    return dot(plane.xyz, center) + plane.w < -radius * planeLength;
}

// 世界の空間の球が、viewProjection（ワールド → クリップ）の視錐台の 6 面の外か（row_major の mul(v, M) なので、クリップの x・y・z・w は M の列 0〜3）。
// ModelAS はカメラの g_viewProjection、ShadowAS は影の枠の g_shadowCasterViewProjection を渡す（平行投影の段も同じ形）
bool IsSphereOutsideFrustum(float4x4 viewProjection, float3 center, float radius)
{
    const float4 column0 = float4(viewProjection[0][0], viewProjection[1][0], viewProjection[2][0], viewProjection[3][0]);
    const float4 column1 = float4(viewProjection[0][1], viewProjection[1][1], viewProjection[2][1], viewProjection[3][1]);
    const float4 column2 = float4(viewProjection[0][2], viewProjection[1][2], viewProjection[2][2], viewProjection[3][2]);
    const float4 column3 = float4(viewProjection[0][3], viewProjection[1][3], viewProjection[2][3], viewProjection[3][3]);
    // -w <= x <= w、-w <= y <= w、0 <= z <= w（D3D の深度。深度の向きによらず両方の面がこの形）
    return IsSphereOutsidePlane(column3 + column0, center, radius) || IsSphereOutsidePlane(column3 - column0, center, radius) ||
           IsSphereOutsidePlane(column3 + column1, center, radius) || IsSphereOutsidePlane(column3 - column1, center, radius) ||
           IsSphereOutsidePlane(column2, center, radius) || IsSphereOutsidePlane(column3 - column2, center, radius);
}

// 遮蔽の段（C++ の kMeshletOcclusionPhaseEarly・kMeshletOcclusionPhaseLate。DOD-2 の ⑪）
static const uint MESHLET_OCCLUSION_PHASE_EARLY = 1;
static const uint MESHLET_OCCLUSION_PHASE_LATE = 2;

// 遮蔽の試しの値（C++ の MeshletOcclusionGpu と同じ並び。リング（物の表と同じバッファ）の g_meshletOcclusionIndex の位置にある）
struct MeshletOcclusion
{
    uint Phase;
    uint PreviousPyramid; // 前のフレームの山の SRV
    uint CurrentPyramid;  // 今のフレームの山の SRV（2 段目だけ）
    HiZTestParams Previous;
    HiZTestParams Current;
};

// C++ の HiZTestParamsGpu（96 バイト）を読む
HiZTestParams LoadHiZTestParams(ByteAddressBuffer ring, uint address)
{
    HiZTestParams params;
    params.View = float4x4(asfloat(ring.Load4(address)), asfloat(ring.Load4(address + 16)), asfloat(ring.Load4(address + 32)), asfloat(ring.Load4(address + 48)));
    params.Projection = asfloat(ring.Load4(address + 64));
    const uint4 tail = ring.Load4(address + 80);
    params.ScreenSize = asfloat(tail.xy);
    params.NearZ = asfloat(tail.z);
    params.MipCount = tail.w;
    return params;
}

MeshletOcclusion LoadMeshletOcclusion(uint address)
{
    ByteAddressBuffer ring = ResourceDescriptorHeap[g_objectTableIndex];
    const uint4 head = ring.Load4(address);
    MeshletOcclusion occlusion;
    occlusion.Phase = head.x;
    occlusion.PreviousPyramid = head.y;
    occlusion.CurrentPyramid = head.z;
    occlusion.Previous = LoadHiZTestParams(ring, address + 16);
    occlusion.Current = LoadHiZTestParams(ring, address + 112);
    return occlusion;
}

// 視錐台と錐で残った塊（世界の空間の球）を、遮蔽の段で描くか（C++ の Render/OcclusionCulling.h の決まり 4）。
// 1 段目: 前のフレームの山で隠れていなければ描く。2 段目: 1 段目と同じ試しをやり直し、前のフレームの山で隠れていた塊だけを、今のフレームの山で試す
// （今の山の段の数が 0 なら試さず描く）。視錐台と錐の試しは 2 つの段で同じなので、2 段目は 1 段目で描かなかった塊だけを選ぶ。
// 返すのは塊の行き先（MESHLET_OUTCOME_*。描くのは MESHLET_OUTCOME_DRAWN だけ。⑫b の数え札が、捨てた訳ごとに数える）。
static const uint MESHLET_OUTCOME_DRAWN = 0;    // 描く
static const uint MESHLET_OUTCOME_FRUSTUM = 1;  // 視錐台で捨てた
static const uint MESHLET_OUTCOME_CONE = 2;     // 法線の錐で捨てた
static const uint MESHLET_OUTCOME_OCCLUDED = 3; // 遮蔽で捨てた（その段の山で隠れていた）
static const uint MESHLET_OUTCOME_EARLIER = 4;  // 2 段目で、1 段目に描いた塊（描かない）

uint TestMeshletOcclusion(uint address, float3 center, float radius)
{
    const MeshletOcclusion occlusion = LoadMeshletOcclusion(address);
    Texture2D<float> previous = ResourceDescriptorHeap[occlusion.PreviousPyramid];
    const bool wasOccluded = IsSphereOccludedByHiZ(occlusion.Previous, previous, center, radius);
    if (occlusion.Phase != MESHLET_OCCLUSION_PHASE_LATE)
    {
        return wasOccluded ? MESHLET_OUTCOME_OCCLUDED : MESHLET_OUTCOME_DRAWN;
    }
    if (!wasOccluded)
    {
        return MESHLET_OUTCOME_EARLIER; // 1 段目で描いた
    }
    if (occlusion.Current.MipCount == 0)
    {
        return MESHLET_OUTCOME_DRAWN;
    }
    Texture2D<float> current = ResourceDescriptorHeap[occlusion.CurrentPyramid];
    return IsSphereOccludedByHiZ(occlusion.Current, current, center, radius) ? MESHLET_OUTCOME_OCCLUDED : MESHLET_OUTCOME_DRAWN;
}

// Debug の塊（C++ の Render/MeshletCullDebug.h の MeshletDebugGpu。96 バイト。DOD-2 の ⑫b）。MeshletCB の g_meshletDebugOffset が、リング（物の表と同じバッファ）の
// 頭からの位置を持つ（Debug の構成のメインの視点だけ。Release と、ほかの視点は MESHLET_NO_BUFFER で、AS は数えず、止めた視点も使わない）
static const uint MESHLET_DEBUG_FLAG_FROZEN = 1; // 視錐台と錐を、止めた視点（FrozenViewProjection・FrozenCameraPosition）で試す
static const uint MESHLET_CULL_STATS_TESTED = 0;  // 数え札の 1 つの区画（32 バイト）の中の番号: 試した塊（サブメッシュの塊の数の内）
static const uint MESHLET_CULL_STATS_OUTCOME = 1; // 1 + MESHLET_OUTCOME_*（描いた・視錐台・錐・遮蔽・1 段目で描いた）

struct MeshletDebug
{
    uint StatsBuffer;      // 数え札（RWByteAddressBuffer）の生の UAV の枡の番号
    uint StatsByteOffset;  // このパスと段の区画の頭（バイト）
    uint Flags;            // MESHLET_DEBUG_FLAG_*
    float4x4 FrozenViewProjection;
    float3 FrozenCameraPosition;
};

MeshletDebug LoadMeshletDebug(uint address)
{
    ByteAddressBuffer ring = ResourceDescriptorHeap[g_objectTableIndex];
    const uint4 head = ring.Load4(address);
    MeshletDebug debug;
    debug.StatsBuffer = head.x;
    debug.StatsByteOffset = head.y;
    debug.Flags = head.z;
    debug.FrozenViewProjection = float4x4(asfloat(ring.Load4(address + 16)), asfloat(ring.Load4(address + 32)), asfloat(ring.Load4(address + 48)), asfloat(ring.Load4(address + 64)));
    debug.FrozenCameraPosition = asfloat(ring.Load3(address + 80));
    return debug;
}

// 波の中の塊を、行き先ごとに数えて数え札に足す（波の頭のレーンが、0 でない数だけ足す。isTested は、サブメッシュの塊の数の内か）
void CountMeshletOutcome(MeshletDebug debug, bool isTested, uint outcome)
{
    const uint testedCount = WaveActiveCountBits(isTested);
    uint counts[5];
    [unroll]
    for (uint kind = 0; kind < 5; ++kind)
    {
        counts[kind] = WaveActiveCountBits(isTested && outcome == kind);
    }
    if (WaveIsFirstLane())
    {
        RWByteAddressBuffer stats = ResourceDescriptorHeap[debug.StatsBuffer];
        if (testedCount != 0)
        {
            stats.InterlockedAdd(debug.StatsByteOffset + MESHLET_CULL_STATS_TESTED * 4, testedCount);
        }
        [unroll]
        for (uint kind2 = 0; kind2 < 5; ++kind2)
        {
            if (counts[kind2] != 0)
            {
                stats.InterlockedAdd(debug.StatsByteOffset + (MESHLET_CULL_STATS_OUTCOME + kind2) * 4, counts[kind2]);
            }
        }
    }
}

#endif // ENGINE_MODEL_MESHLET_HLSLI
