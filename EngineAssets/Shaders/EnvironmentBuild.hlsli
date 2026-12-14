// 空から作る環境の光（9e1c）の、作る側の計算シェーダー（EnvironmentPrefilterCS と EnvironmentHarmonicsCS）が共有する物。空の式（Sky.hlsli の
// EvaluateSkyRadiance。太陽の円は入れない）、キューブマップの面と向きの対応、GGX の分布に沿った半ベクトルの角、軸のまわりに点を並べる 2 本の向き、
// 球の上の一様な点、自分の定数（b12）。
// 値の単位は空の色のまま（線形。露出を掛けた空と地面の明るさ）。拡散の球面調和は、評価すると「環境光の色」と同じ単位になるように書く（Environment.hlsli）。
#ifndef ENGINE_ENVIRONMENT_BUILD_HLSLI
#define ENGINE_ENVIRONMENT_BUILD_HLSLI

#include "Environment.hlsli"
#include "Sky.hlsli"

// 作る側の定数（b12。EnvironmentLighting.h の EnvironmentBuildCB と同じ並び。描画の b0〜b10 と、AO の b11 と重ならない番号）
cbuffer EnvironmentBuildBuffer : register(b12)
{
    uint g_environmentOutputIndex; // 書く先の UAV の枡の番号（キューブのミップの RWTexture2DArray か、球面調和の RWTexture2D）
    uint g_environmentOutputSize;  // キューブのミップの一辺の画素の数（球面調和では使わない）
    float g_environmentRoughness;  // キューブのミップの粗さ（ミップ / 一番下のミップの番号。0 なら向きそのものの 1 点）
    uint g_environmentSampleCount; // キューブのミップの GGX の点の数（粗さ 0 のミップは 1。球面調和では使わない）
};

static const float ENVIRONMENT_PI = 3.14159265f;

// キューブマップの面（D3D の並び: +X、−X、+Y、−Y、+Z、−Z）と、面の中の位置（0〜1。左上が 0、v は下へ増える）から、ワールドの向き（長さ 1）を作る。
// D3D の面の選び方（向きの成分の絶対値が一番大きい軸で面を選び、残りの 2 成分を面の中の位置にする）の逆
float3 GetCubeMapDirection(uint face, float2 position)
{
    const float2 st = position * 2.0f - 1.0f; // −1〜1（s は右へ、t は下へ増える）
    float3 direction;
    switch (face)
    {
    case 0: direction = float3(1.0f, -st.y, -st.x); break;
    case 1: direction = float3(-1.0f, -st.y, st.x); break;
    case 2: direction = float3(st.x, 1.0f, st.y); break;
    case 3: direction = float3(st.x, -1.0f, -st.y); break;
    case 4: direction = float3(st.x, -st.y, 1.0f); break;
    default: direction = float3(-st.x, -st.y, -1.0f); break;
    }
    return normalize(direction);
}

// Hammersley の点（index 番目 / count 個。x は等間隔の数、y は index の 32 ビットを逆に並べて 2 の 32 乗で割った数。どちらも 0 以上 1 未満）
float2 GetHammersleyPoint(uint index, uint count)
{
    return float2((float)index / (float)count, (float)reversebits(index) / 4294967296.0f);
}

// 粗さの 2 乗（alpha）の GGX の法線の分布に沿って半ベクトルを取るときの、法線と半ベクトルのなす角の余弦（u は 0 以上 1 未満の一様な数）。
// 分布 D(h) × (n·h) を立体角について積み上げた割合が u になる角（u = 0 なら法線そのもの。alpha が小さいほど法線の近くに集まる）
float GetGgxHalfVectorCosine(float u, float alpha)
{
    return sqrt((1.0f - u) / (1.0f + (alpha * alpha - 1.0f) * u));
}

// 軸のまわりに点を並べるときの基準の向きの、真上（+Y）からの傾き（ComputeAxisFrame）
static const float ENVIRONMENT_FRAME_REFERENCE_TILT = 0.01f;

// 軸（長さ 1。キューブの画素の向き）に直交する 2 本の向き（長さ 1。forward、side、axis は互いに直交する）を作る。軸のまわりに点を並べるときの、
// 角 0 の向き（forward）と 90° の向き（side）。forward は、空の上（+Y）を少し傾けた基準の向きを、軸に直交させた向き。
// 基準を真上から傾けてあるので、キューブのどのミップのどの画素の向きとも平行にならず（真上と真下の画素は +Y と −Y ちょうど）、長さ 0 の向きを
// 正規化しない。点の並びの向きが急に変わるのは真上と真下の近くだけで、そこは空も地面もなだらかなので、畳んだ値に段が出ない（水平に近い向きでは、
// forward はどの画素でもほぼ真上で、地平線に沿ってそろう）
void ComputeAxisFrame(float3 axis, out float3 forward, out float3 side)
{
    const float3 reference = float3(ENVIRONMENT_FRAME_REFERENCE_TILT, 1.0f, 0.0f);
    forward = normalize(reference - axis * dot(reference, axis));
    side = cross(axis, forward);
}

// 球の上にほぼ一様に並ぶ点（Fibonacci の螺旋。i 番目 / n 個。y が上）
float3 GetSphereSampleDirection(uint index, uint count)
{
    const float goldenAngle = 2.39996323f; // π × (3 − √5)
    const float y = 1.0f - (2.0f * (float)index + 1.0f) / (float)count;
    const float radius = sqrt(saturate(1.0f - y * y));
    const float phi = goldenAngle * (float)index;
    return float3(radius * cos(phi), y, radius * sin(phi));
}

#endif // ENGINE_ENVIRONMENT_BUILD_HLSLI
