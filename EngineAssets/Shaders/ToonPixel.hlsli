// 標準の Toon シェーダーのピクセルシェーダー（頂点シェーダーは LitVS を使う）。MMD の標準の材質の式で色を作る:
// 基本色 × 光の色（1 で切る）× テクスチャ → スフィア（掛けるか足す）→ トゥーン（掛ける）→ 段の付いた反射と N·V のリムを足す（Highlight.hlsli。
// 既定は印が off で何も足さない）→ 材質の発光を足す（Emission.hlsli。既定は強さ 0 で何も足さない）→ 点光源とスポットの光を足す
// （PunctualLights.hlsli。光ごとに、光の当たる側だけ saturate(基本色 × 光の色 × 減衰) × テクスチャ × トゥーンと、段の付いた反射。影とスフィアは掛けない）。
// N·L の陰は付けない（陰はトゥーンだけで付ける）。トゥーンのランプは、画面の上の v の変化の幅の中の 4 か所で読んで平均する（SampleToonRampPS。9aa。
// ランプの明暗の境が、ぎざぎざにならない）。
// アルファが切り抜きの境目（g_alphaCutoff）より小さい画素は捨てる（Lit と同じ。多重サンプルの的では、アルファ・トゥ・カバレッジ用の A を出す。AlphaCutout.hlsli）。
// 影を受けた所は、トゥーンのランプを暗い端（v = 1）へ寄せる（MMD のセルフ影の見え方。トゥーンの無い材質は白のランプなので、ランプでは影が見えない。平行光源の反射は影の中で消える）。
// 本体は ToonPS.hlsl（シャドウマップの影）と ToonRtShadowPS.hlsl（レイの影。7c）が共有する（入口の main もここにある。
// 2 つの .hlsl は、ENGINE_RAY_TRACED_SHADOW の値だけが違う。Shadow.hlsli がその値で影の関数を選ぶ）。
// 色の空間（9e1）: 見た目の色で計算する島。MMD の式はガンマの値が前提なので、式は前のまま、見た目の色で計算する。入口で、cbuffer の線形の色（基本色、光の色、
// 反射とリムの色、点光源とスポットの色）を LinearToSrgb で見た目の色に戻し、テクスチャは見た目の値のまま読む SRV（描く部品が、Shader の「見た目の色で計算する」の
// 印を見て置く）で読む。出口で SrgbToLinear を掛けて、線形の値で場面の的に書く（出口が切るだけのカメラで、光の強さが 1 か、前の強さを sRGB の式で光の量に
// 直した値（GammaToLinear(前の強さ)）なら、白い光の不透明の面は前と同じ見た目の色になる。強さはそのまま掛けると、線形の光の量の倍率なので見え方が変わる（0.5 は約 0.735）。
// 1 を超える足し分（スフィアの加算、反射、リム、発光）は出口で 2.4 乗に伸びるので、同じ材質の Lit より強く光る。A が 1 未満の材質は、線形の値で後ろと混ざる）。
#ifndef ENGINE_TOON_PIXEL_HLSLI
#define ENGINE_TOON_PIXEL_HLSLI

#include "AlphaCutout.hlsli"
#include "AtmosphereHaze.hlsli"
#include "ColorSpace.hlsli"
#include "Emission.hlsli"
#include "Highlight.hlsli"
#include "LodDither.hlsli"
#include "MaterialDebugView.hlsli"
#include "PunctualLights.hlsli"
#include "Shadow.hlsli"
#include "SurfaceWetness.hlsli"

static const uint SPHERE_MODE_MULTIPLY = 1u; // Engine::SphereMode::Multiply と同じ値（RenderItemDrawer.cpp の static_assert で確かめる）
static const uint SPHERE_MODE_ADD = 2u;      // Engine::SphereMode::Add と同じ値
// トゥーンのランプを読む幅（画面の上の v の変化（平行光源は fwidth(v)、点光源とスポットは隣の画素の値との差）に掛ける倍率。1 で、1 画素の中の v の幅。
// 大きいほど明暗の境がやわらかい）
static const float TOON_RAMP_PIXEL_WIDTH = 1.0f;

struct PS_IN
{
    float4 Position : SV_POSITION;
    float3 WorldNormal : NORMAL0;
    float2 TexCoord : TEXCOORD0;
    float3 WorldPosition : TEXCOORD1;
    nointerpolation uint ObjectInstance : OBJECT_INSTANCE; // 物の番号に足すインスタンスの番号（入口が、物の表を読む前に g_objectInstance に入れる。DOD-2a の ②）
    nointerpolation uint DebugLodKey : DEBUG_LOD_KEY;      // 上の 24 ビットだけ読む（「塊」の番号 + 1。ModelMS だけが入れる。⑫a）。下の 8 ビットは読まない
    float VertexWater : WETNESS0;                          // 頂点の水（0〜1。頂点のシェーダーが、物の表の頂点の水のバッファから読む。無い物は 0。濡れの仕組みの wt2）
    float3 FlowDown : WETNESS1;                            // 流れの下の向き（休みの姿勢のモデルの空間。長さは面に沿う割合。筋と水滴の模様。wt3）
    float3 RestPosition : WETNESS2;                        // 休みの姿勢のモデルの空間の位置 × 物の大きさ（m。筋と水滴の模様。wt3）
    float3 RestNormal : WETNESS3;                          // 休みの姿勢のモデルの空間の法線（筋と水滴の模様の横の向き。wt3）
};

// トゥーンのランプ（縦のランプの u = 0 の列。ミップの 0 段だけ）を、v を中心にした幅 vWidth の中の 4 か所（幅を 4 等分した区間の中心）で読んで平均する。
// vWidth は、画面の上の v の変化 × TOON_RAMP_PIXEL_WIDTH（平行光源は fwidth(v)。画素ごとに分かれる if の外で求める。点光源とスポットは、光のループの中で、
// 隣の画素の値との差から出す。PunctualLights.hlsli の ComputeNeighborWidthPS）。ランプの明暗の境が画素より細かく変わる所
// （球の縁の近く、影の境）でも、境の前後の色が、画素の中の割合で混ざる。v が変わらない所では 4 か所が同じ位置になり、1 回読んだ色と同じ値になる
// （2 つずつ足してから足すので、同じ値 4 つの平均は元の値とビットまで同じ）
float3 SampleToonRampPS(float v, float vWidth)
{
    const float3 a = GetToonTexture().SampleLevel(g_LinearClampSampler, float2(0.0f, v - 0.375f * vWidth), 0.0f).rgb;
    const float3 b = GetToonTexture().SampleLevel(g_LinearClampSampler, float2(0.0f, v - 0.125f * vWidth), 0.0f).rgb;
    const float3 c = GetToonTexture().SampleLevel(g_LinearClampSampler, float2(0.0f, v + 0.125f * vWidth), 0.0f).rgb;
    const float3 d = GetToonTexture().SampleLevel(g_LinearClampSampler, float2(0.0f, v + 0.375f * vWidth), 0.0f).rgb;
    return ((a + b) + (c + d)) * 0.25f;
}

float4 main(PS_IN In) : SV_TARGET
{
    // まとめた描画のインスタンスの番号（影を受ける印と色分けの番号を、自分の物の表から読む。DOD-2a の ②）
    g_objectInstance = In.ObjectInstance;
    g_debugMeshletKey = In.DebugLodKey >> MATERIAL_DEBUG_MESHLET_KEY_SHIFT; // 「塊」の色分けの番号（上の 24 ビット。DOD-2 の ⑫a）
    // LOD の段の替わり目は、2 つの段を画素ごとに分けて描く（物の表の値。帯の外は何もしない。DOD-2a の ④）
    ApplyLodDitherPS(In.Position.xy);
    // テクスチャの無い Material には、RenderItemDrawer が RenderSystem の 1×1 の白を置く（番号 0〜2 のどれも）
    const float4 texColor = GetBaseColorTexture().Sample(g_LinearWrapSampler, In.TexCoord);
    // 切り抜き: アルファが境目より小さい画素を捨てる（境目ちょうどは残す。Cutout でない Material は境目が 0 なので、何も捨てない）。
    // 多重サンプルの的の切り抜きの Material は、捨てずに、アルファ・トゥ・カバレッジ用の A にする（AlphaCutout.hlsli）
    const float alpha = ApplyAlphaCutoutPS(texColor.a * g_baseColor.a);
    // 光だけの表示（Game と Scene の窓の「表示」）は、テクスチャの色を白、基本色を灰色にして、発光を足さずに光を当てる
    const bool isLightingOnlyView = IsLightingOnlyViewActive();
    const float3 surfaceColor = isLightingOnlyView ? float3(1.0f, 1.0f, 1.0f) : texColor.rgb;
    // 入口: cbuffer の線形の色を、見た目の色に戻す（9e1。テクスチャは見た目の値の SRV なので、そのまま）
    const float3 baseColor = isLightingOnlyView ? LIGHTING_ONLY_BASE_COLOR.xxx : LinearToSrgb(g_baseColor.rgb);
    const float3 lightColor = LinearToSrgb(g_lightColor.rgb);
    // 光の色は場面の値（LightComponent の色）を使い、場面の環境光は使わない
    float3 color = saturate(baseColor * lightColor) * surfaceColor;
    // 両面の Material の裏の面も、頂点の法線のまま使う（Lit と同じ）
    const float3 normal = normalize(In.WorldNormal);
    // スフィア: ビュー空間の法線で、画面の右と上を向く法線ほど右と上の色を読む（スフィアのテクスチャの無い Material は、
    // RenderItemDrawer が g_sphereMode を 0 にするので、置かれた白を読んでも使わない）
    const float3 viewNormal = normalize(mul(normal, (float3x3)g_view));
    const float3 sphere = GetSphereTexture().Sample(g_LinearClampSampler, float2(viewNormal.x * 0.5f + 0.5f, viewNormal.y * -0.5f + 0.5f)).rgb;
    // 光だけの表示は、スフィア（材質の色の絵）を掛けない
    if (g_sphereMode == SPHERE_MODE_MULTIPLY && !isLightingOnlyView)
    {
        color *= sphere;
    }
    else if (g_sphereMode == SPHERE_MODE_ADD && !isLightingOnlyView)
    {
        color += sphere;
    }
    // トゥーン: 縦のランプの u = 0 の列を、v = 0.5 - 0.5 N·L（光の側が上）で、ミップの 0 段だけを読む（無い Material は白で、陰が付かない。画面の上の v の変化の
    // 幅の中の 4 か所を平均する。SampleToonRampPS）
    // 影の所は v を暗い端（1）へ寄せる（影の濃さ × 強さの分だけ。影の無い画素の shadow はちょうど 1 で、v は影を入れる前と同じ値）
    const float toonV = 0.5f - 0.5f * dot(normal, -g_lightDirection);
    const float shadow = ComputeShadowPS(In.WorldPosition, normal);
    const float shadowedToonV = lerp(toonV, 1.0f, 1.0f - shadow);
    color *= SampleToonRampPS(shadowedToonV, fwidth(shadowedToonV) * TOON_RAMP_PIXEL_WIDTH);
    // 物の濡れ（Wetness の Component の値。物の表から読む。濡れの仕組みの wt0）: 暗さは Pbr の半分（絵柄を壊さない。計画の問 H6）。0 の物は色を変えない。
    // 濡れたつやは鋭い帯にし、段の付いた反射と同じく影の中では消す（帯の幅に画面の微分を使うので、分かれ道の外で求め、濡れ 0 の物は 0 を足す）
    // 筋と水滴の模様（濡れを足し、濡れたつやの法線を曲げる。wt3）
    const SurfaceStreakPattern streaks = ComputeObjectStreakPatternPS(In.RestPosition, In.RestNormal, In.FlowDown, In.VertexWater, normal);
    const float objectWetness = max(max(LoadObjectWetness(), In.VertexWater), streaks.water); // 物の濡れと頂点の水と模様の水の一番大きい物（wt2・wt3）
    g_materialDebugWetness = objectWetness;                                // 表示の「濡れ」の値（wt2）
    const SurfaceWaterResponse waterResponse = LoadMaterialSurfaceWaterResponse();
    if (objectWetness > 0.0f && !isLightingOnlyView)
    {
        color = ApplySurfaceWaterColorPS(color, objectWetness, waterResponse, SURFACE_WET_DARKENING * SURFACE_TOON_WATER_DARKENING);
    }
    const float3 toEye = normalize(g_cameraPosition - In.WorldPosition);
    color += lightColor * (shadow * ComputeToonWaterHighlightPS(streaks.normal, toEye, -g_lightDirection, objectWetness, waterResponse));
    // 段の付いた反射（影の中では消える）と N·V のリムを、トゥーンと影の後の色に足す（印が off の Material では 0 を足すだけで、前と同じ色）
    const float3 specularColor = LinearToSrgb(g_specularColor);
    color += ComputeSpecularFromLightColorPS(normal, In.WorldPosition, -g_lightDirection, lightColor, specularColor, shadow) +
        ComputeRimColorPS(normal, In.WorldPosition, LinearToSrgb(g_rimColor), lightColor);
    // 材質の発光を、トゥーンと影の後の色に足す（影の側でも同じだけ光る。強さ 0 の Material では 0 を足すだけで、前と同じ色）
    if (!isLightingOnlyView)
    {
        color += ComputeEmissionColorPS(texColor, baseColor);
    }
    // 点光源とスポット: 光ごとに、光の当たる側だけトゥーンのランプ（v = 0.5 - 0.5 N·L）で陰を付けた色と、段の付いた反射を集め、最後に別の文で足す
    // （影とスフィアは掛けない。光が 0 個なら 0 を足すだけで、前と同じ色）。
    // ループの中では画面の微分を使わない（PunctualLights.hlsli）。ランプと段の付いた反射の境の幅は、ループの外で作った隣の画素の法線と位置から出す
    const PixelNeighbors neighbors = MakePixelNeighborsPS(normal, In.WorldPosition, In.Position.xy);
    float3 punctualColor = 0.0f;
    const PunctualLightList lightList = GetPunctualLightListPS(In.WorldPosition);
    [loop] for (uint i = 0; i < lightList.count; ++i)
    {
        const PunctualLight light = LoadPunctualLightInListPS(lightList, i);
        float3 toLight;
        const float attenuation = ApplyPunctualShadowPS(ComputePunctualAttenuationPS(light, In.WorldPosition, toLight), light, In.WorldPosition, normal);
        // この画素に届かない光（範囲の外か、スポットの円錐の外。減衰がちょうど 0）は、先の式を飛ばす（IsPunctualLightReachingPS。PunctualLights.hlsli）
        [branch]
        if (IsPunctualLightReachingPS(attenuation))
        {
            const float3 punctualLightColor = LinearToSrgb(light.colorAndSpotCosOuter.rgb * ComputePunctualCookiePS(light, In.WorldPosition)); // 模様（9e5b の b④）
            const float normalDotLight = dot(normal, toLight);
            // ランプを読む v と、その画面の上の変化の幅（隣の画素の法線と位置で v を計算し直して、差を取る。fwidth(v) に当たる値）
            const float punctualToonV = 0.5f - 0.5f * normalDotLight;
            const float punctualToonVX = 0.5f - 0.5f * dot(neighbors.normalX, ComputeDirectionToPunctualLightPS(light, neighbors.worldPositionX));
            const float punctualToonVY = 0.5f - 0.5f * dot(neighbors.normalY, ComputeDirectionToPunctualLightPS(light, neighbors.worldPositionY));
            const float punctualToonWidth = ComputeNeighborWidthPS(punctualToonV, punctualToonVX, punctualToonVY) * TOON_RAMP_PIXEL_WIDTH;
            // 光の当たらない側には足さない（ランプの暗い端の色で、裏が明るくならないように）
            if (normalDotLight > 0.0f)
            {
                const float3 ramp = SampleToonRampPS(punctualToonV, punctualToonWidth);
                punctualColor += saturate(baseColor * punctualLightColor * attenuation) * surfaceColor * ramp;
            }
            punctualColor += ComputeSpecularFromPunctualLightColorPS(normal, In.WorldPosition, toLight, neighbors, light, punctualLightColor, specularColor, attenuation);
        }
    }
    color += punctualColor;
    // 出口: 見た目の色を線形の値にして、場面の的に書く（9e1）。値を出す表示（9e1b の ③）の間は、光の代わりに法線・基本色・影・位置を出し、出口の直しは
    // 掛けない（基本色は、見た目の値で読んだテクスチャを線形に直して、線形の基本色を掛けた値。Lit の albedo と同じ。MaterialDebugView.hlsli）
    float3 result = 0.0f;
    if (IsMaterialDebugViewActive())
    {
        result = ShadeMaterialDebugViewPS(MakeMaterialDebugValuesPS(normal, SrgbToLinear(texColor.rgb) * g_baseColor.rgb, In.WorldPosition, shadow));
    }
    else
    {
        result = ApplyDebugColorKeyTintPS(ApplyShadowCascadeTintPS(SrgbToLinear(color), In.WorldPosition));
    }
    // 光の数を色で見る表示（「表示」の「光の数」。9e5a）の間は、この画素が回した光の数を色で出す（MaterialDebugView.hlsli）
    if (IsPunctualLightCountViewActive())
    {
        result = ShadePunctualLightCountViewPS(lightList.count);
    }
    // 透明の物は、線形の値にした後で自分で霞を掛ける（不透明の物は霞のパスが掛ける。9e2w の a⑤）
    return ApplyTransparentAtmosphereHazePS(float4(result, alpha), In.WorldPosition);
}

#endif // ENGINE_TOON_PIXEL_HLSLI
