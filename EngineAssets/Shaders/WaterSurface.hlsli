// 水面（9 の段の 9e2w の c③。WaterPass が描く）の頂点とピクセルのシェーダーが共有する物。式は自作（FW12-LIB-002）。
// 水の高さ場の点（C++ の WaterSample。20 バイト）を StructuredBuffer で読む。値は MaterialBuffer（b2）の欄に詰めて渡す（C++ の WaterPass の MakeWaterConstants と同じ並び）:
//   g_baseColor.rgb   浅い所の水の色（線形）。g_baseColor.a 透けて見える深さ（m）
//   g_emissiveColor   深い所の水の色（線形）。g_metallic 反射の強さ。g_roughness 空の反射を使うか（1 なら空、0 なら環境光の色）
//   g_normalScale     水際の溶け込みの深さ（m。0 より大きい。WaterLook::m_edgeBlendDepth。9e2w の w1）
//   g_custom[0]       格子の点 (0, 0) の x と z、点の間隔、流れの模様の時間（秒）
//   g_custom[1]       asuint で、格子の幅、高さ、点の SRV の枡の番号、場面の深度の SRV の枡の番号
//   g_custom[2]       さざ波の強さ、さざ波の大きさ（m）、泡の強さ、場面の色の写しの SRV の枡の番号（asuint）
//   g_custom[3]       asuint で、画面の反射の辿る歩数、細かく詰める歩数（内蔵の GPU は少ない。9e2w の c④ の問 c4-1）、滝つぼの当たる線の SRV の枡の番号、
//                     当たる線の数（9e2w の c⑤。数が 0 なら番号を読まない。当たる線 1 本は float4 × 2: (中心の x、滝つぼの水面の y、中心の z、片側の幅)、
//                     (線の向きの x と z、泡の広がる距離（m）、泡の強さ)）
#ifndef ENGINE_WATER_SURFACE_HLSLI
#define ENGINE_WATER_SURFACE_HLSLI

#include "Common.hlsli"

struct WaterSample
{
    float surfaceHeight; // 水面の高さ（ワールドの y）
    float depth;         // 水の深さ（0 以下は水が無い）
    float2 flow;         // 流れ（ワールドの x と z。m/s）
    float foam;          // 泡の多さ（0〜1）
};

float2 GetWaterGridOrigin() { return g_custom[0].xy; }
float GetWaterCellSize() { return g_custom[0].z; }
float GetWaterTime() { return g_custom[0].w; }
float GetWaterEdgeBlendDepth() { return max(g_normalScale, 0.01f); }
uint GetWaterGridWidth() { return asuint(g_custom[1].x); }
uint GetWaterGridHeight() { return asuint(g_custom[1].y); }
uint GetWaterSamplesIndex() { return asuint(g_custom[1].z); }
uint GetWaterSceneDepthIndex() { return asuint(g_custom[1].w); }
float GetWaterWaveStrength() { return g_custom[2].x; }
float GetWaterWaveScale() { return g_custom[2].y; }
float GetWaterFoamStrength() { return g_custom[2].z; }
uint GetWaterSceneColorIndex() { return asuint(g_custom[2].w); }
uint GetWaterReflectionSteps() { return asuint(g_custom[3].x); }
uint GetWaterReflectionRefineSteps() { return asuint(g_custom[3].y); }
uint GetWaterImpactsIndex() { return asuint(g_custom[3].z); }
uint GetWaterImpactCount() { return asuint(g_custom[3].w); }

WaterSample LoadWaterSample(uint column, uint row)
{
    StructuredBuffer<WaterSample> samples = ResourceDescriptorHeap[GetWaterSamplesIndex()];
    return samples[row * GetWaterGridWidth() + column];
}

// 頂点のシェーダーから渡す値
struct WaterVertexOut
{
    float4 Position : SV_POSITION;
    float3 WorldPosition : TEXCOORD0;
    float3 Normal : TEXCOORD1;  // 高さ場の傾きの法線（ワールド）
    float2 Flow : TEXCOORD2;    // 流れ（m/s）
    float Depth : TEXCOORD3;    // 水の深さ（m）
    float Foam : TEXCOORD4;     // 泡の多さ
};

#endif // ENGINE_WATER_SURFACE_HLSLI
