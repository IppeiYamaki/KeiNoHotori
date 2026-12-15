// パストレース（Debug の「表示」の描き方。PT0〜）の計算シェーダー（PathTraceCS.hlsl）と、平均を書く全画面の三角形（PathTraceResolvePS.hlsl）が共有する定義。
// PathTraceBuffer は b13（PathTracePass の計算のルートシグネチャのルート CBV）。C++ 側の構造体は Source/Engine/Render/PathTraceConstants.h の PathTraceCB。
// どちらかを変えたら、同じコミットでもう一方も直す（DX11-CB-001）。平均を書く定数（b6）は PathTraceResolvePS.hlsl にある（PathTraceCS は空の式のために
// Common.hlsli を読み、b6 は Common.hlsli の PostEffectBuffer なので。PT3）。蓄積は、枡の番号で ResourceDescriptorHeap から引く（Bindless。FW12-GPU-001）。
// Debug と Development だけでビルドする（Release の出力に .cso を出さない。Directory.Build.targets。計画の問 T8）。
#ifndef ENGINE_PATH_TRACE_HLSLI
#define ENGINE_PATH_TRACE_HLSLI

#pragma pack_matrix(row_major)

// 計算シェーダーの 1 つのグループの画素の数（1 辺。C++ の PathTracePass.cpp の kGroupSize と同じ）
static const uint PATH_TRACE_GROUP_SIZE = 8;

cbuffer PathTraceBuffer : register(b13)
{
    float4x4 g_ptInverseView;       // ビュー → ワールド
    float4x4 g_ptInverseProjection; // クリップ空間 → ビュー
    uint g_ptWidth;                 // 蓄積の大きさ（画素）
    uint g_ptHeight;
    uint g_ptSampleIndex;           // このフレームに足すサンプルの番号（0 なら前の中身を読まずに上書きする）
    uint g_ptAccumulationUavIndex;  // 蓄積（RWStructuredBuffer<float4>。RGB の和と、w にサンプルの数）の UAV の枡の番号
    uint g_ptSceneIndex;            // 場面の TLAS の SRV の枡の番号（PT1）
    uint g_ptGeometryTableIndex;    // 幾何の表（RaytracingGeometryEntry の 32 バイトの並び）の SRV の枡の番号
    uint g_ptUploadRingIndex;       // アップロードのリング全体の生の SRV の枡の番号（材質の表と光の表とエネルギーの表を読む）
    uint g_ptMaterialTableOffset;   // 材質の表（PathTraceMaterial の並び）の、リングの頭からのバイトの位置
    uint g_ptOutput;                // 出す物（PATH_TRACE_OUTPUT_*）
    uint g_ptMaterialCount;         // 材質の表の行の数
    uint g_ptLightCount;            // 光の表（PunctualLightRecord の 64 バイトの並び。色は × π。PT2）の行の数
    uint g_ptLightTableOffset;      // 光の表の、リングの頭からのバイトの位置
    float3 g_ptBackground;          // 外れたレイの色（空の無い視点のカメラのレイ。線形。その視点の消す色）
    uint g_ptSkyEnabled;            // 1 ならカメラのレイが外れたら空の式（b7）を読む（PT3）
    float3 g_ptSunToLight;          // 太陽への向き（長さ 1。PT2）
    uint g_ptMaxBounceCount;        // 反射の上限（PT3）
    float3 g_ptSunIrradiance;       // 太陽の色 × 強さ × π（光に正対した面の照度）
    uint g_ptEnergyTableOffset;     // エネルギーの表の、リングの頭からのバイトの位置（PT3）
    float3 g_ptAmbientColor;        // 環境光の色（環境の光が off のフレームの一様な空。PT3）
    float g_ptEnvironmentIntensity; // 空から作る環境の光の強さ（0 なら off）
    uint g_ptEnvironmentMapIndex;   // 環境のキューブマップの SRV の枡の番号
    uint g_ptWetnessTableOffset;    // 幾何ごとの濡れの表（float4 × 幾何の数）の、リングの頭からのバイトの位置（濡れの仕組みの wt5）
    uint g_ptWetnessCount;          // 幾何ごとの濡れの表の行の数（0 なら読まない）
    uint g_ptEnvironmentTableIndex; // 環境の累積和（StructuredBuffer<float>。PathTraceEnvironmentTableCS が書く）の SRV の枡の番号（PT4）
    uint g_ptEnvironmentSampling;   // 環境の引き方（PATH_TRACE_ENVIRONMENT_*。PT4）
    uint g_ptLightAliasOffset;      // 点とスポットの別名の表（16 バイト × 光の数）の、リングの頭からのバイトの位置（PT4）
    uint g_ptEnvironmentTableEnabled; // 1 なら環境の累積和がある（環境の光が on で、表を作れた。PT4）
    uint g_ptPad3;
};

// 出す物（C++ の PathTraceOutput と同じ値。計画の問 T10）
static const uint PATH_TRACE_OUTPUT_IMAGE = 0;         // 絵（経路。直接光と影、照り返し、空と環境の光、発光。PT3）
static const uint PATH_TRACE_OUTPUT_BASE_COLOR = 1;    // 基本色
static const uint PATH_TRACE_OUTPUT_NORMAL = 2;        // 法線（法線マップの後）
static const uint PATH_TRACE_OUTPUT_VERTEX_NORMAL = 3; // 頂点の法線
static const uint PATH_TRACE_OUTPUT_EMISSIVE = 4;      // 発光
static const uint PATH_TRACE_OUTPUT_METALLIC = 5;      // 金属
static const uint PATH_TRACE_OUTPUT_ROUGHNESS = 6;     // 粗さ
static const uint PATH_TRACE_OUTPUT_LIGHTING_ONLY_NO_SHADOW = 7; // 光だけ（影なし。基本色 0.5 の灰、発光なし、影のレイなし。PT2）

// 環境の引き方（C++ の PathTraceEnvironmentSampling と同じ値。PT4。計画の問 T32）
static const uint PATH_TRACE_ENVIRONMENT_MIS = 0;             // 次イベント推定と BSDF のレイを 2 乗の重みで混ぜる（既定）
static const uint PATH_TRACE_ENVIRONMENT_NEXT_EVENT_ONLY = 1; // 次イベント推定だけ
static const uint PATH_TRACE_ENVIRONMENT_BSDF_ONLY = 2;       // BSDF のレイが外れたときだけ

// 32 ビットの整数を混ぜるハッシュ（PCG の出力の形。画素とサンプルの番号から、毎回同じ乱数を作る）
uint PathTraceHash(uint value)
{
    const uint state = value * 747796405u + 2891336453u;
    const uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

// 画素とサンプルの番号と次元から、0 以上 1 未満の乱数を作る（上位 24 ビットを使う）
float PathTraceRandom(uint2 pixel, uint sampleIndex, uint dimension)
{
    const uint seed = PathTraceHash(pixel.x ^ PathTraceHash(pixel.y ^ PathTraceHash(sampleIndex ^ PathTraceHash(dimension))));
    return float(seed >> 8u) * (1.0f / 16777216.0f);
}

#endif // ENGINE_PATH_TRACE_HLSLI
