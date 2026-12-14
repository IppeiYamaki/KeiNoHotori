// パストレースの蓄積の平均（和 ÷ サンプルの数）を、1 サンプルの Rgba16Float の的に書く全画面の三角形のピクセルシェーダー（PathTracePass。頂点のシェーダーは FullScreenVS。PT0）。
// PostEffectPass は、この的を場面の色の代わりに読む（RenderContext::m_sceneColorOverride）。値は 16 ビットの小数の有限の範囲に収める（NaN と Inf は 0 にする）。
#include "PathTrace.hlsli"

// 平均を書く定数（b6。描画のルートシグネチャのポストエフェクトの定数の欄を借りる。C++ の PathTraceResolveCB と同じ並び。どちらかを変えたら、同じコミットでもう一方も直す）
cbuffer PathTraceResolveBuffer : register(b6)
{
    uint g_ptResolveAccumulationIndex; // 蓄積（StructuredBuffer<float4>）の SRV の枡の番号
    uint g_ptResolveWidth;             // 蓄積の幅（画素）
    uint g_ptResolvePad0;
    uint g_ptResolvePad1;
};

// R16G16B16A16_FLOAT の有限の最大
static const float PATH_TRACE_MAX_VALUE = 65504.0f;

struct PS_IN
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEXCOORD0; // FullScreenVS の出力と同じ並び（読まない）
};

float4 main(PS_IN In) : SV_TARGET
{
    const uint2 pixel = uint2(In.Position.xy);
    StructuredBuffer<float4> accumulation = ResourceDescriptorHeap[g_ptResolveAccumulationIndex];
    const float4 sum = accumulation[pixel.y * g_ptResolveWidth + pixel.x];
    const float3 average = sum.w > 0.0f ? sum.rgb / sum.w : float3(0.0f, 0.0f, 0.0f);
    const float3 finite = all(isfinite(average)) ? average : float3(0.0f, 0.0f, 0.0f);
    return float4(clamp(finite, -PATH_TRACE_MAX_VALUE, PATH_TRACE_MAX_VALUE), 1.0f);
}
