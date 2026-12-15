// 滝の幕（9 の段の 9e2w の c⑤。WaterPass が水面の後に描く）の頂点とピクセルのシェーダーが共有する物。式は自作（FW12-LIB-002）。
// 値は MaterialBuffer（b2）の欄に詰めて渡す（C++ の WaterPass の MakeWaterfallConstants と同じ並び）:
//   g_baseColor.rgb   白い水の色（線形）。g_baseColor.a 量（0〜1）
//   g_emissiveColor   落ち口の線の真ん中（ワールド。y は落ち口の水面）。g_metallic 落ち口の半分の幅（m）。g_roughness 空の光を使うか（1 なら空、0 なら環境光の色）
//   g_custom[0]       線の向きの x と z、落ちる向きの x と z（どちらも水平で長さ 1）
//   g_custom[1]       飛び出す速さ（m/秒）、滝つぼに着くまでの秒、滝つぼで広がった片側の幅（m）、落差（m）
//   g_custom[2]       筋の模様の時間（秒）、筋の大きさの倍率、場面の色の写しの SRV の枡の番号（asuint）、場面の深度の SRV の枡の番号（asuint）
//   g_custom[3]       x 覆いの濃さ（0〜1。1 で今の見た目）。yzw は使わない（0）
// 道の式は C++ の EvaluateWaterfallPoint（Graphics/Water/WaterfallShape.h）と同じ。両方を同じコミットで直す。
#ifndef ENGINE_WATERFALL_HLSLI
#define ENGINE_WATERFALL_HLSLI

#include "Common.hlsli"

static const float WATERFALL_GRAVITY = 9.8f; // 重力（m/秒²。C++ の kWaterfallGravity と同じ）
static const uint WATERFALL_COLUMNS = 24;    // 幕の横の枡の数
static const uint WATERFALL_ROWS = 40;       // 幕の縦の枡の数（C++ の WaterPass の kWaterfallVertexCount と合わせる）
static const uint WATERFALL_LAYERS = 2;      // 幕の層の数（インスタンス。0 が本体、1 が少し前の砕けた薄い層。内蔵の GPU は 1 層だけ描く）

float3 GetWaterfallColor() { return g_baseColor.rgb; }
float GetWaterfallAmount() { return g_baseColor.a; }
float3 GetWaterfallLipCenter() { return g_emissiveColor; }
float GetWaterfallHalfWidth() { return g_metallic; }
float3 GetWaterfallAcross() { return float3(g_custom[0].x, 0.0f, g_custom[0].y); }
float3 GetWaterfallForward() { return float3(g_custom[0].z, 0.0f, g_custom[0].w); }
float GetWaterfallLaunchSpeed() { return g_custom[1].x; }
float GetWaterfallFallTime() { return g_custom[1].y; }
float GetWaterfallBottomSpread() { return g_custom[1].z; }
float GetWaterfallDrop() { return g_custom[1].w; }
float GetWaterfallTime() { return g_custom[2].x; }
float GetWaterfallStreakScale() { return g_custom[2].y; }
uint GetWaterfallSceneColorIndex() { return asuint(g_custom[2].z); }
uint GetWaterfallSceneDepthIndex() { return asuint(g_custom[2].w); }
float GetWaterfallDensity() { return g_custom[3].x; }

// 幕の上の点（across は −1〜1、fraction は落ちる時間の割合 0〜1）。C++ の EvaluateWaterfallPoint と同じ式
float3 EvaluateWaterfallPoint(float across, float fraction)
{
    const float t = saturate(fraction) * GetWaterfallFallTime();
    const float ratio = saturate(fraction);
    const float halfWidth = GetWaterfallHalfWidth() + GetWaterfallBottomSpread() * ratio * ratio;
    return GetWaterfallLipCenter() + GetWaterfallAcross() * (halfWidth * clamp(across, -1.0f, 1.0f)) + GetWaterfallForward() * (GetWaterfallLaunchSpeed() * t) -
           float3(0.0f, 0.5f * WATERFALL_GRAVITY * t * t, 0.0f);
}

struct WaterfallVertexOut
{
    float4 Position : SV_POSITION;
    float3 WorldPosition : TEXCOORD0;
    float3 Normal : TEXCOORD1;          // 幕の面の法線（前と上の側。ワールド）
    float AcrossMeters : TEXCOORD2;     // 線の真ん中からの横の距離（m）
    float AcrossRatio : TEXCOORD3;      // 横の位置（−1〜1）
    float FallSeconds : TEXCOORD4;      // 落ち口を出てからの秒
    float Fraction : TEXCOORD5;         // 落ちる時間の割合（0〜1）
    nointerpolation uint Layer : TEXCOORD6;
    float3 Ambient : TEXCOORD7;         // 周りの光（真上の空か環境光の色。頂点で計算する）
    float3 SunLight : TEXCOORD8;        // 太陽の光（雲の影と高さの掛け値込み。頂点で計算する）
};

#endif // ENGINE_WATERFALL_HLSLI
