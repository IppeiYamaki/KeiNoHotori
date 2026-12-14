// 滝の幕の頂点シェーダー（WaterPass。9e2w の c⑤）。頂点のバッファを持たず、SV_VertexID から 横 WATERFALL_COLUMNS × 縦 WATERFALL_ROWS の枡と隅を作り、
// 放物線の道（EvaluateWaterfallPoint）に置く。SV_InstanceID が層（0 が本体、1 は法線の向きへ少し前に出した、砕けた薄い層）。
// 縦の枡は、落ちる時間の割合を 0.75 乗で割る（上の曲がる所を細かく、下のまっすぐな所を粗く）。
// 周りの光（空）と太陽の光（雲の影）は、画素ごとに引くと重いので、頂点で計算して渡す（幕の上で大きく変わらない）。

#include "Waterfall.hlsli"
#include "CloudShadow.hlsli"
#include "Sky.hlsli"

static const uint2 WATERFALL_QUAD_CORNERS[6] = { uint2(0, 0), uint2(0, 1), uint2(1, 1), uint2(0, 0), uint2(1, 1), uint2(1, 0) };
static const float WATERFALL_ROW_POWER = 0.75f;
static const float WATERFALL_LAYER_OFFSET = 0.12f;           // 前の層を出す長さ（m。落ち口）
static const float WATERFALL_LAYER_OFFSET_PER_METER = 0.04f; // 落ちた 1 m あたりに足す長さ（m）

WaterfallVertexOut main(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
{
    const uint quad = vertexId / 6;
    const uint2 corner = WATERFALL_QUAD_CORNERS[vertexId % 6];
    const uint column = quad % WATERFALL_COLUMNS + corner.x;
    const uint row = quad / WATERFALL_COLUMNS + corner.y;
    const float across = (float)column / (float)WATERFALL_COLUMNS * 2.0f - 1.0f;
    const float fraction = pow((float)row / (float)WATERFALL_ROWS, WATERFALL_ROW_POWER);
    const float t = fraction * GetWaterfallFallTime();
    float3 world = EvaluateWaterfallPoint(across, fraction);
    // 法線: 道の向き（前へ飛び出す速さと、落ちる速さ）と線の向きに直交する、前と上の側
    const float3 tangent = normalize(GetWaterfallForward() * max(GetWaterfallLaunchSpeed(), 0.05f) - float3(0.0f, WATERFALL_GRAVITY * t, 0.0f));
    const float3 normal = normalize(cross(tangent, GetWaterfallAcross()));
    if (instanceId > 0)
    {
        const float fallen = GetWaterfallLipCenter().y - world.y;
        world += normal * ((WATERFALL_LAYER_OFFSET + fallen * WATERFALL_LAYER_OFFSET_PER_METER) * (0.5f + 0.5f * GetWaterfallAmount()));
    }
    WaterfallVertexOut Out;
    Out.Position = mul(float4(world, 1.0f), g_viewProjection);
    Out.WorldPosition = world;
    Out.Normal = normal;
    Out.AcrossMeters = across * (GetWaterfallHalfWidth() + GetWaterfallBottomSpread() * fraction * fraction);
    Out.AcrossRatio = across;
    Out.FallSeconds = t;
    Out.Fraction = fraction;
    Out.Layer = instanceId;
    const float3 toLight = -normalize(g_lightDirection);
    Out.Ambient = g_roughness > 0.5f ? EvaluateSkyRadiance(float3(0.0f, 1.0f, 0.0f)) : g_ambientColor.rgb;
    Out.SunLight = g_lightColor.rgb * (saturate(toLight.y * 2.0f + 0.1f) * ComputeCloudShadowPS(world));
    return Out;
}
