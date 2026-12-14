// Lit・Toon・Pbr・MToon のピクセルシェーダーが共有する、点光源とスポットの読み方（LightBuffer の番号と位置で、光の記録を読む。9e5a）。光の記録の形と減衰の関数
// （範囲の窓 × 逆二乗 × スポットの角度）は PunctualLightMath.hlsli にある（パストレースと共有する。PT2）。
// 光ごとの拡散（Lit はランバート、Toon はトゥーンのランプ）と段の付いた反射は、LitPS と ToonPS が、画素の箱の列の光（GetPunctualLightListPS）を回して足す（Pbr は、光ごとに
// 拡散と GGX の鏡面を足す。PbrPixel.hlsli の ShadePbrLightPS）
// 平行光源の影は掛けない。影を落とす印のある光（RenderSystem が影の絵の枠を配った光）だけ、点の光の影を掛ける（ApplyPunctualShadowPS。PunctualShadow.hlsli。9e5b）。
// 光が 0 個なら、どの PS も 0 を足すだけ（足す前の色とビットまで同じ）。
// 関数は途中で return しない（FXC の頃からの書き方。fxc の Debug（/Od）が X4000 を出したため。Shadow.hlsli と同じ）。

#ifndef ENGINE_PUNCTUAL_LIGHTS_HLSLI
#define ENGINE_PUNCTUAL_LIGHTS_HLSLI

#include "Common.hlsli"
#include "LightClusters.hlsli"
#include "PunctualLightMath.hlsli"
#include "PunctualShadow.hlsli"

// index 番目（0〜g_punctualLightCount − 1。この視点で見えている光の中の番号）の光の記録を読む。光が 0 個の視点は、LightBuffer の番号と位置が
// 0 のままなので呼ばない（呼ぶ側のループが 0 回になる）。光のループからは、LoadPunctualLightInListPS を通して呼ぶ
PunctualLight LoadPunctualLightPS(uint index)
{
    ByteAddressBuffer records = ResourceDescriptorHeap[g_punctualLightBufferIndex];
    const uint offset = g_punctualLightByteOffset + index * PUNCTUAL_LIGHT_STRIDE;
    PunctualLight light;
    light.positionAndInvRangeSq = asfloat(records.Load4(offset));
    light.colorAndSpotCosOuter = asfloat(records.Load4(offset + 16));
    light.directionAndSpotCosInner = asfloat(records.Load4(offset + 32));
    light.indices = records.Load4(offset + 48);
    return light;
}

// 画素が回す光の列（光のループの回数と、i 番目の光の引き方。GetPunctualLightListPS が作る）
struct PunctualLightList
{
    uint first;         // 光の番号の列の中の、この画素の箱の列の頭の位置（usesIndexList が true のときだけ使う）
    uint count;         // 回す光の数
    bool usesIndexList; // true なら、i 番目の光の番号を、光の番号の列から引く。false なら、i がそのまま光の番号（見えている光を全部回す）
};

// ワールドの位置 worldPosition の画素が回す光の列を作る（光のループの前に 1 回呼ぶ）。
// ふつうは、位置の入る箱（LightClusters.hlsli）の列（その箱に届く光だけ。並びは登録の順）。見えている光が 0 個の視点は、箱の表を読まない。
// 箱を使わない視点（LIGHT_CLUSTER_FLAG_ALL_LIGHTS。見えている光が少ない視点、透視投影でない視点、確かめ用の切り替え）は、見えている光を全部、
// 番号の順に回す（箱に入らない光は、その箱の画素への減衰がちょうど 0 なので、どちらの形でも、足した結果はビットまで同じ）
PunctualLightList GetPunctualLightListPS(float3 worldPosition)
{
    PunctualLightList list;
    list.first = 0u;
    list.count = g_punctualLightCount;
    list.usesIndexList = false;
    if (g_punctualLightCount > 0u && (g_lightClusterFlags & LIGHT_CLUSTER_FLAG_ALL_LIGHTS) == 0u)
    {
        ByteAddressBuffer clusters = ResourceDescriptorHeap[g_punctualLightBufferIndex];
        const uint entry = clusters.Load(g_lightClusterTableByteOffset + ComputeLightClusterIndexPS(worldPosition) * 4u);
        list.first = entry & LIGHT_CLUSTER_OFFSET_MASK;
        list.count = entry >> LIGHT_CLUSTER_COUNT_SHIFT;
        list.usesIndexList = true;
    }
    return list;
}

// 光の列 list の i 番目（0〜list.count − 1）の光の記録を読む（光のループの中で呼ぶ）
PunctualLight LoadPunctualLightInListPS(PunctualLightList list, uint i)
{
    uint index = i;
    if (list.usesIndexList)
    {
        ByteAddressBuffer clusters = ResourceDescriptorHeap[g_punctualLightBufferIndex];
        index = clusters.Load(g_lightClusterIndexByteOffset + (list.first + i) * 4u);
    }
    return LoadPunctualLightPS(index);
}

// 光が、この画素に届くか（ComputePunctualAttenuationPS の減衰が 0 より大きいか）。届かない光（範囲の外か、スポットの円錐の外）は、光のループの中で、
// 先の式（拡散、反射、隣の画素の値の計算し直し）を飛ばす。箱の列には、箱には届くが、この画素には届かない光が多い（箱は光より大きく、控えめに
// 広めに入れてあるので）。飛ばしても結果は変わらない（届かない光が足す値は、どの式でも、減衰を掛けたちょうど 0）。光のループの中では画面の微分を
// 使わない決まりなので、画素ごとに分かれる道の中でも、値は決まる
bool IsPunctualLightReachingPS(float attenuation)
{
    return attenuation > 0.0f;
}

// 位置 worldPosition から光への向き（長さ 1。ComputePunctualAttenuationPS の toLight と同じ式）。隣の画素の位置で、光ごとの値を計算し直すときに使う
float3 ComputeDirectionToPunctualLightPS(PunctualLight light, float3 worldPosition)
{
    const float3 offset = light.positionAndInvRangeSq.xyz - worldPosition;
    return offset * rsqrt(max(dot(offset, offset), PUNCTUAL_MIN_DISTANCE_SQ));
}

// 光のループの中で「画面の上で 1 画素動いたときの値の変化」（fwidth に当たる値）を出すための、隣の画素の法線と位置（9e5a）。
// 光のループの中では、画面の微分（ddx・ddy・fwidth と、勾配を自動で取る Sample）を使わない。微分は 2 × 2 の画素の組の差なので、組の中の画素が
// 同じ光を同じ順に回していないと、値が決まらない（光を箱ごとの列で回すと、箱の境をまたぐ組で食い違う）。代わりに、ループの外で、同じ組の
// 横の相手と縦の相手の画素の法線とワールドの位置を 1 回作り（MakePixelNeighborsPS）、ループの中では、光ごとの値を相手の法線と位置で計算し直して、
// 自分の値との差を取る（ComputeNeighborWidthPS）
struct PixelNeighbors
{
    float3 normalX;        // 横の相手の画素の法線（この画素の normal と同じ作り方の値）
    float3 worldPositionX; // 横の相手の画素のワールドの位置
    float3 normalY;        // 縦の相手の画素の法線
    float3 worldPositionY; // 縦の相手の画素のワールドの位置
};

// 同じ 2 × 2 の組の、横の相手と縦の相手の画素の法線と位置を作る。normal と worldPosition は、この画素の値（どの画素でも通る所で求めた物。画素ごとに
// 分かれる if やループの中で求めた値は渡さない）。pixelPosition は SV_Position の xy。光のループの外で 1 回だけ呼ぶ。
// 組は偶数の画素から始まり、ddx_fine は自分の行の 2 画素の差（右 − 左）、ddy_fine は自分の列の 2 画素の差（下 − 上）なので、偶数の画素は足し、
// 奇数の画素は引くと、相手の画素の値になる
PixelNeighbors MakePixelNeighborsPS(float3 normal, float3 worldPosition, float2 pixelPosition)
{
    const float signX = (uint(pixelPosition.x) & 1u) != 0u ? -1.0f : 1.0f;
    const float signY = (uint(pixelPosition.y) & 1u) != 0u ? -1.0f : 1.0f;
    PixelNeighbors neighbors;
    neighbors.normalX = normal + ddx_fine(normal) * signX;
    neighbors.worldPositionX = worldPosition + ddx_fine(worldPosition) * signX;
    neighbors.normalY = normal + ddy_fine(normal) * signY;
    neighbors.worldPositionY = worldPosition + ddy_fine(worldPosition) * signY;
    return neighbors;
}

// この画素の値 value と、横の相手と縦の相手の画素で計算し直した値（valueX、valueY）から、画面の上で 1 画素動いたときの変化の幅を出す
// （|横の差| + |縦の差|。fwidth(value) に当たる値）
float ComputeNeighborWidthPS(float value, float valueX, float valueY)
{
    return abs(valueX - value) + abs(valueY - value);
}

#endif // ENGINE_PUNCTUAL_LIGHTS_HLSLI
