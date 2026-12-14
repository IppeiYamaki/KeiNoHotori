// 光の箱（クラスター。9e5a）: 視錐台を、画面の横と縦と、奥（ビューの深さ）に切った箱の並び。CPU（RenderSystem。LightClusterGrid.h の
// BuildLightClusterLists）が、視点ごとに、箱ごとの「届く光の番号の列」を作ってリングに書く。ピクセルシェーダーは、画素のワールドの位置から箱の番号を
// 出し（ComputeLightClusterIndexPS）、その箱の列の光だけを回す（PunctualLights.hlsli の GetPunctualLightListPS）。
// 箱の番号の式は、C++ の ComputeLightClusterIndex（LightClusterGrid.cpp）と同じ。式を変えたら、同じコミットで両方を直す（格子の値は、LightBuffer で渡す）。
// 箱は、画素のワールドの位置から引く（SV_Position を使わない）。Lit・Toon・Pbr と、それを include する Game のシェーダーが、同じ関数で引ける。

#ifndef ENGINE_LIGHT_CLUSTERS_HLSLI
#define ENGINE_LIGHT_CLUSTERS_HLSLI

#include "Common.hlsli"

// 箱の表の 1 つ分（uint 1 つ）の中身: 下の LIGHT_CLUSTER_COUNT_SHIFT ビットが、光の番号の列の中の頭の位置、その上が数
// （C++ の kLightClusterCountShift と kLightClusterOffsetMask と同じ。ShaderConstants.h。変えたら、同じコミットで両方を直す。C++ の側の static_assert が、今の値を留めている）
static const uint LIGHT_CLUSTER_COUNT_SHIFT = 19u;
static const uint LIGHT_CLUSTER_OFFSET_MASK = (1u << LIGHT_CLUSTER_COUNT_SHIFT) - 1u;
// g_lightClusterFlags の印: 箱を使わずに、見えている光を全部回す（見えている光が少ない視点、透視投影でない視点、Debug の窓の確かめ用の切り替え。
// C++ の kLightClusterFlagAllLights）
static const uint LIGHT_CLUSTER_FLAG_ALL_LIGHTS = 1u << 0;
// 深さの下限（log2 と割り算に、0 以下の値を渡さない。C++ の kMinClusterDepth（LightClusterGrid.cpp）と同じ値。変えたら、同じコミットで両方を直す）
static const float LIGHT_CLUSTER_MIN_DEPTH = 1e-6f;

// ワールドの位置が入る箱の番号（横 + 横の数 × (縦 + 縦の数 × 奥)）。
// 横と縦は、クリップ空間の x ÷ w と y ÷ w（−1〜1）を 0〜1 に直して（画面の左上が 0）、箱の数を掛ける。奥は、ビューの深さ（透視投影では
// クリップ空間の w）の対数に、格子の 2 つの値を掛けて足す。どれも、端の箱に収める（画面の外と、近すぎる所と、遠すぎる所の位置は、端の箱）
uint ComputeLightClusterIndexPS(float3 worldPosition)
{
    const float4 clipPosition = mul(float4(worldPosition, 1.0f), g_viewProjection);
    const float depth = max(clipPosition.w, LIGHT_CLUSTER_MIN_DEPTH);
    const float u = (clipPosition.x / depth) * 0.5f + 0.5f;
    const float v = 0.5f - (clipPosition.y / depth) * 0.5f;
    const float3 gridCount = float3(g_lightClusterCountX, g_lightClusterCountY, g_lightClusterCountZ);
    const float3 coordinate = float3(u * gridCount.x, v * gridCount.y, log2(depth) * g_lightClusterDepthScale + g_lightClusterDepthBias);
    // 端に収めてから整数にする（小数は切り捨て。NaN は、max が数の方を返すので 0）
    const uint3 cell = (uint3)min(max(coordinate, 0.0f), gridCount - 1.0f);
    return cell.x + g_lightClusterCountX * (cell.y + g_lightClusterCountY * cell.z);
}

#endif // ENGINE_LIGHT_CLUSTERS_HLSLI
