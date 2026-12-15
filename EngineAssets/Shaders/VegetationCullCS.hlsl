// 草木のカリングの計算シェーダー（9 の段の 9e2n の b②。VegetationPass が、型ごと・視点ごとに 1 回流す）。インスタンスを 1 本ずつ見て、見えない 1 本を外し、
// 残りを群（変種 × LOD）の見える列に書いて、その群の引数の「描く数」を足す。標準の計算のルートシグネチャ（ComputeCommon.hlsli）に従う。
// 決まり（C++ の Source/Engine/Graphics/Vegetation/VegetationCulling.h の頭と同じ。CPU の写しは CullVegetationInstance。式を変えたら、同じコミットでそちらも直す）:
// 1. 大きさが 0 以下の 1 本は描かない。
// 2. 囲む球（中心は根元をワールドへ写した点、半径は g_cullBoundingRadius × 1 本の大きさ）が、視錐台の 6 面のどれかの外に丸ごと出ていれば描かない。
// 3. カメラから球の中心までの距離 − 半径 が、描く距離を超えていれば描かない。
// 3b. 深度の山（DOD-2 の ⑦。g_cullHiZMipCount が 0 でないときだけ）で、囲む球が隠れていれば描かない（式は HiZ.hlsli）。
// 3c. 間引き（g_cullThinKeep が 1 より小さいときだけ）: 残る割合から作るしきいより、1 本の決まった乱れが大きければ描かない。しきいの近くの 1 本は縮める
//     （縮める量を見える列の値の上の 8 ビットに書く。頂点シェーダーが大きさに掛ける）。
// 4. LOD の段は、カメラから球の中心までの距離が「段を下げる距離」の i 番以上なら i + 1。
// 5. 群は 変種 × LOD の数 + LOD（変種は、型の変種の数 − 1 に収める）。
// 見える列に書く順は、フレームごとに変わる（スレッドが並んで足すため）。深度を比べて書く不透明の描画なので、絵は順に依らない。
#include "ComputeCommon.hlsli"
#include "Vegetation.hlsli"
#include "HiZ.hlsli"

// 1 つの群のスレッドの数（C++ の VegetationPass.cpp の kCullThreadGroupSize と同じ）
static const uint VEGETATION_CULL_GROUP_SIZE = 64;
// 視錐台の面の数（C++ の kVegetationFrustumPlaneCount）
static const uint VEGETATION_CULL_PLANE_COUNT = 6;
// 資源の番号（b12）の並び（C++ の VegetationPass.cpp の kCull*Slot と同じ）
static const uint VEGETATION_CULL_INSTANCES_SLOT = 0; // インスタンスのバッファ（SRV）
static const uint VEGETATION_CULL_VISIBLE_SLOT = 1;   // 見える列（UAV）
static const uint VEGETATION_CULL_ARGUMENTS_SLOT = 2; // 引数（UAV。生のバッファ）
static const uint VEGETATION_CULL_HIZ_SLOT = 3;       // 深度の山（SRV。g_cullHiZMipCount が 0 なら読まない。DOD-2 の ⑦）

// C++ の VegetationCullCB と同じ並びと名前
cbuffer VegetationCullBuffer : register(ENGINE_COMPUTE_CONSTANTS_REGISTER)
{
    float4x4 g_cullWorld;                                    // 草木を持つ GameObject のワールド行列
    float4 g_cullFrustumPlanes[VEGETATION_CULL_PLANE_COUNT]; // 視錐台の面（ワールド。xyz は内側を向く長さ 1 の法線、w は距離）
    float3 g_cullCameraPosition;                             // カメラの位置（ワールド）
    float g_cullBoundingRadius;                              // 大きさ 1 の 1 本を、根元を中心に包む球の半径（ワールド行列の拡大を掛けてある）
    float3 g_cullLodDistances;                               // 段を下げる距離（x が段 0 → 1）
    float g_cullMaxDistance;                                 // 描く距離
    uint g_cullInstanceCount;                                // インスタンスの数
    uint g_cullInstanceCapacity;                             // 見える列の、群ごとの区画の大きさ
    uint g_cullVariantCount;                                 // 変種の数（1 以上）
    uint g_cullLodCount;                                     // LOD の段の数（1〜4）
    float4x4 g_cullHiZView;                                  // 深度の山の試しのビュー（DOD-2 の ⑦）
    float4 g_cullHiZProjection;                              // 射影の (0,0)、(1,1)、(2,2)、(3,2)
    float g_cullHiZScreenWidth;                              // 山を作った画面の幅（画素）
    float g_cullHiZScreenHeight;                             // 山を作った画面の高さ（画素）
    float g_cullHiZNearZ;                                    // 近い面のビューの z
    uint g_cullHiZMipCount;                                  // 山の段の数（0 なら遮蔽で試さない）
    float g_cullThinStart;                                   // 間引き始める距離（決まり 3c）
    float g_cullThinEnd;                                     // 残る割合が g_cullThinKeep になる距離
    float g_cullThinKeep;                                    // 終わりの距離より先に残る割合（1 なら間引かない）
    float g_cullThinPadding;                                 // 詰め物
};

// 間引きで縮めながら消す幅（C++ の kVegetationThinningFade と同じ）
static const float VEGETATION_THINNING_FADE = 0.1f;

// 32 ビットのハッシュ（C++ の HashVegetationPcg と同じ）
uint HashVegetationPcg(uint value)
{
    const uint state = value * 747796405u + 2891336453u;
    const uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

// 1 本の決まった乱れ（位置のビットから作る 0〜1 未満。C++ の HashVegetationInstancePosition と同じ）
float HashVegetationInstancePosition(float3 position)
{
    uint hash = HashVegetationPcg(asuint(position.x));
    hash = HashVegetationPcg(hash ^ asuint(position.z));
    hash = HashVegetationPcg(hash ^ asuint(position.y));
    return (float)(hash >> 8u) * (1.0f / 16777216.0f);
}

// 距離 distance で残る割合（C++ の ComputeVegetationThinningKeep と同じ）
float ComputeVegetationThinningKeep(float distance)
{
    const float endKeep = saturate(g_cullThinKeep);
    if (endKeep >= 1.0f || distance <= g_cullThinStart)
    {
        return 1.0f;
    }
    if (g_cullThinEnd <= g_cullThinStart)
    {
        return endKeep;
    }
    const float t = saturate((distance - g_cullThinStart) / (g_cullThinEnd - g_cullThinStart));
    return 1.0f + (endKeep - 1.0f) * t;
}

[numthreads(VEGETATION_CULL_GROUP_SIZE, 1, 1)]
void main(uint3 DispatchThreadId : SV_DispatchThreadID)
{
    const uint index = DispatchThreadId.x;
    if (index >= g_cullInstanceCount)
    {
        return;
    }
    StructuredBuffer<VegetationInstance> instances = ResourceDescriptorHeap[GetComputeIndex(VEGETATION_CULL_INSTANCES_SLOT)];
    const VegetationInstance instance = instances[index];
    // 大きさ 0（と NaN）は描かない
    if (!(instance.Scale > 0.0f))
    {
        return;
    }
    const float3 center = mul(float4(instance.Position, 1.0f), g_cullWorld).xyz;
    const float radius = g_cullBoundingRadius * instance.Scale;
    for (uint plane = 0; plane < VEGETATION_CULL_PLANE_COUNT; ++plane)
    {
        if (dot(g_cullFrustumPlanes[plane].xyz, center) + g_cullFrustumPlanes[plane].w < -radius)
        {
            return;
        }
    }
    const float cameraDistance = distance(center, g_cullCameraPosition);
    if (cameraDistance - radius > g_cullMaxDistance)
    {
        return;
    }
    if (g_cullHiZMipCount != 0)
    {
        HiZTestParams hiZ;
        hiZ.View = g_cullHiZView;
        hiZ.Projection = g_cullHiZProjection;
        hiZ.ScreenSize = float2(g_cullHiZScreenWidth, g_cullHiZScreenHeight);
        hiZ.NearZ = g_cullHiZNearZ;
        hiZ.MipCount = g_cullHiZMipCount;
        Texture2D<float> pyramid = ResourceDescriptorHeap[GetComputeIndex(VEGETATION_CULL_HIZ_SLOT)];
        if (IsSphereOccludedByHiZ(hiZ, pyramid, center, radius))
        {
            return;
        }
    }
    uint shrink = 0;
    if (g_cullThinKeep < 1.0f)
    {
        const float keep = ComputeVegetationThinningKeep(cameraDistance);
        if (keep < 1.0f)
        {
            const float threshold = keep * (1.0f + VEGETATION_THINNING_FADE);
            const float size = saturate((threshold - HashVegetationInstancePosition(instance.Position)) / VEGETATION_THINNING_FADE);
            shrink = (uint)((1.0f - size) * 255.0f + 0.5f);
            if (shrink >= 255u)
            {
                return;
            }
        }
    }
    uint lod = 0;
    for (uint i = 0; i + 1 < g_cullLodCount; ++i)
    {
        if (cameraDistance >= g_cullLodDistances[i])
        {
            lod = i + 1;
        }
    }
    const uint variant = min(GetVegetationVariant(instance), g_cullVariantCount - 1);
    const uint group = variant * g_cullLodCount + lod;
    // 群の「描く数」を 1 足し、足す前の数を、見える列の区画の中の番号にする（1 本は 1 つの群に 1 回だけ足すので、番号は区画の大きさを超えない。比べは守り）
    RWByteAddressBuffer arguments = ResourceDescriptorHeap[GetComputeIndex(VEGETATION_CULL_ARGUMENTS_SLOT)];
    uint slot;
    arguments.InterlockedAdd(group * VEGETATION_DRAW_ARGUMENTS_BYTES + VEGETATION_DRAW_INSTANCE_COUNT_OFFSET, 1, slot);
    if (slot < g_cullInstanceCapacity)
    {
        RWStructuredBuffer<uint> visibleInstances = ResourceDescriptorHeap[GetComputeIndex(VEGETATION_CULL_VISIBLE_SLOT)];
        visibleInstances[group * g_cullInstanceCapacity + slot] = index | (shrink << 24);
    }
}
