// 遮蔽（AO。7c-2）のレイ生成（AmbientOcclusionLib.hlsl）とぼかしの計算シェーダー（AmbientOcclusionBlurCS.hlsl）が共有する定義。
// cbuffer は b11（AmbientOcclusionPass の計算のルートシグネチャのルート CBV。描画の表（Common.hlsli の b0〜b9）とスキンの計算（SkinPositionsCS の b10）とは別の
// ルートシグネチャなので、番号は AmbientOcclusionPass.cpp の定数にだけ書く）。C++ 側の構造体は Source/Engine/Render/AmbientOcclusionPass.h の AmbientOcclusionCB。
// どちらかを変えたら、同じコミットでもう一方も直す（DX11-CB-001）。深度、TLAS、AO の的は、枡の番号で ResourceDescriptorHeap から引く（Bindless。FW12-GPU-001）。
// Common.hlsli（インスタンスのマスクと行列の向き）を include する。b0〜b9 の cbuffer は、このルートシグネチャには無いが、使わない資源は DXC が DXIL の資源の表から
// 落とすので（ライブラリでも同じ。7c-2 の計画の調べ）、状態オブジェクトと計算の PSO の作成で引っかからない。
#ifndef ENGINE_AMBIENT_OCCLUSION_HLSLI
#define ENGINE_AMBIENT_OCCLUSION_HLSLI

#include "Common.hlsli"

// ぼかしの計算シェーダーの 1 つのグループの画素の数（1 辺。C++ の AmbientOcclusionPass.cpp の kBlurGroupSize と同じ）
static const uint AO_BLUR_GROUP_SIZE = 8;
// 画素ごとの光線の数の上限（C++ の kMaxAmbientOcclusionRayCount と同じ）
static const uint AO_MAX_RAY_COUNT = 16;

cbuffer AmbientOcclusionBuffer : register(b11)
{
    float4x4 g_aoInverseViewProjection; // クリップ空間 → ワールド（画素の深度から位置を作る）
    float4x4 g_aoView;                  // ワールド → ビュー（ぼかしが、画素のビューの深さを比べるのに使う）
    float3 g_aoCameraPosition;          // カメラのワールドの位置（復元した法線をカメラの側に向けるのに使う）
    float g_aoRadius;                   // 光線の長さ（m。CameraComponent::SetAmbientOcclusionRadius）
    float g_aoStrength;                 // 暗くする割合（0〜1。ぼかしが lerp(1, 平均, 強さ) で掛ける）
    uint g_aoRayCount;                  // 画素ごとの光線の数（1〜AO_MAX_RAY_COUNT）
    uint g_aoWidth;                     // AO の的の大きさ（画素。場面の的と同じ）
    uint g_aoHeight;
    float g_aoPixelSizePerDepth;        // 深さ 1 の所の 1 画素のワールドの大きさ（原点のずらしに掛ける。FrameCB の g_pixelSizePerDepth と同じ値）
    uint g_aoDepthTextureIndex;         // 場面の深度の SRV の枡の番号（場面の的の深度か、多重サンプルなら解決した深度の的。R24_UNORM_X8_TYPELESS。NON_PIXEL_SHADER_RESOURCE へ遷移させてから読む）
    uint g_aoAccelerationStructureIndex; // 場面の TLAS の SRV の枡の番号（RaytracingScene が作った物。テクスチャの番号 7 と同じ値）
    uint g_aoOutputTextureIndex;        // レイ生成が書く生の AO（R8_UNORM の RWTexture2D<float>）の UAV の枡の番号
    uint g_aoSourceTextureIndex;        // ぼかしが読む生の AO の SRV の枡の番号
    uint g_aoBlurOutputTextureIndex;    // ぼかしが書くぼかした AO の UAV の枡の番号
    float g_aoPad20;                    // パディングの名前は、全部の cbuffer で重ねない（Common.hlsli の詰め物の名前は ShaderConstants.h の注を見る）
    float g_aoPad21;
};

// 画素の中心の深度（0〜1。場面の的の深度）から、ワールドの位置を作る（画素は的の中に収める）
float3 ReconstructWorldPositionAO(int2 pixel, float depth)
{
    const int2 clamped = clamp(pixel, int2(0, 0), int2(g_aoWidth, g_aoHeight) - 1);
    const float2 uv = (float2(clamped) + 0.5f) / float2(g_aoWidth, g_aoHeight);
    // UV (0, 0) が左上（クリップの (-1, 1)）で、v は下へ増える（FullScreenVS と同じ向き）
    const float4 clip = float4(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f, depth, 1.0f);
    const float4 world = mul(clip, g_aoInverseViewProjection);
    return world.xyz / world.w;
}

// ワールドの位置の、ビューの深さ（カメラの前が +）
float GetViewDepthAO(float3 worldPosition)
{
    return mul(float4(worldPosition, 1.0f), g_aoView).z;
}

// 深度を、的の中に収めた画素で読む
float LoadDepthAO(Texture2D<float> depthTexture, int2 pixel)
{
    const int2 clamped = clamp(pixel, int2(0, 0), int2(g_aoWidth, g_aoHeight) - 1);
    return depthTexture.Load(int3(clamped, 0));
}

#endif // ENGINE_AMBIENT_OCCLUSION_HLSLI
