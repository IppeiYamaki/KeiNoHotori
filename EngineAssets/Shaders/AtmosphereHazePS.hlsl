// 霞を不透明の物に掛ける全画面の三角形のピクセルシェーダー（AtmospherePass。頂点のシェーダーは FullScreenVS。9e2w の a⑤）。
// 番号 5（Common.hlsli の g_postEffectSourceTextureIndex）に場面の的の深度を置く（深度の解決は使わない。多重サンプルの場面は AtmosphereHazeMsPS.hlsl が
// ATMOSPHERE_HAZE_MULTISAMPLE を立ててこのファイルを含め、Texture2DMS のサンプル 0 を直に読む。画素ごとに掛ける。追加の問 9・15）。
// 深度とビューの回転と投影の逆（b7 の g_skyInverseViewProjection）から、カメラから位置への差を作り、霞の表を引いて、散った光 × 露出（SV_Target0）と透過（RGB。SV_Target1）を出す。
// 混ぜるのは C++ 側のブレンド（BlendStateType::DualSourceTransmittance: 出力 0 + 描く先 × 出力 1。A は変えない。追加の問 8）。
// 空の画素（深度が一番奥の 1）は、空の式に大気が入っているので霞は掛けない（霧が無ければ捨てる）。
// 霧（天気の見た目の w3。Fog.hlsli）も同じ三角形で、霞の後に掛ける（透過 = 霞の透過 × 霧の透過、足す光 = 霞の光 × 露出 × 霧の透過 + 霧の光）。
// 空の画素の霧は、空の画素の距離（g_fogMaxDistance）までの霧。霞が off のフレーム（空が off など）でも、霧が on ならこのパスが描く。

#include "FullScreen.hlsli"
#include "AtmosphereHaze.hlsli"
#include "Fog.hlsli"

struct PS_HAZE_OUT
{
    float4 Scattering : SV_Target0;    // 足す散った光（露出を掛けた後）
    float4 Transmittance : SV_Target1; // 描く先に掛ける透過（RGB）
};

PS_HAZE_OUT main(VS_FULL_SCREEN_OUT In)
{
#if defined(ATMOSPHERE_HAZE_MULTISAMPLE)
    Texture2DMS<float> depthTexture = ResourceDescriptorHeap[g_postEffectSourceTextureIndex];
    const float depth = depthTexture.Load(int2(In.Position.xy), 0);
#else
    Texture2D<float> depthTexture = ResourceDescriptorHeap[g_postEffectSourceTextureIndex];
    const float depth = depthTexture.Load(int3(In.Position.xy, 0));
#endif
    const bool isSky = depth >= 1.0f;
    const bool isFogActive = IsSceneFogActive();
    if (isSky && !isFogActive)
    {
        discard;
    }
    const float2 ndc = float2(In.TexCoord.x * 2.0f - 1.0f, 1.0f - In.TexCoord.y * 2.0f);
    const float4 position = mul(float4(ndc, depth, 1.0f), g_skyInverseViewProjection);
    float3 cameraOffset = position.xyz / position.w;
    float3 scattering = float3(0.0f, 0.0f, 0.0f);
    float3 transmittance = float3(1.0f, 1.0f, 1.0f);
    if (isSky)
    {
        // 空の画素は、向きだけを使い、空の画素の距離までの霧
        cameraOffset = normalize(cameraOffset) * g_fogMaxDistance;
    }
    else if (IsSceneAtmosphereHazeActive())
    {
        const AtmosphereHaze haze = EvaluateSceneAtmosphereHaze(In.TexCoord, cameraOffset);
        scattering = haze.scattering * g_hazeExposure;
        transmittance = haze.transmittance;
    }
    if (isFogActive)
    {
        const SceneFog fog = EvaluateSceneFog(cameraOffset);
        scattering = scattering * fog.transmittance + fog.inscatter;
        transmittance *= fog.transmittance;
    }
    PS_HAZE_OUT Out;
    Out.Scattering = float4(scattering, 0.0f);
    Out.Transmittance = float4(transmittance, 1.0f);
    return Out;
}
