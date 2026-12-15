// 標準の Lit シェーダーのピクセルシェーダー。テクスチャの色に基本色を掛け、平行光源（ランバート。影を受ける）と環境光（空から作る環境の光が on のフレームは、
// 法線の向きの球面調和の拡散。9e1c。鏡面は読まない）で陰影を付け、
// 段の付いた反射と N·V のリム（Highlight.hlsli。既定は印が off で何も足さない）と、材質の発光（Emission.hlsli。既定は強さ 0 で何も足さない）を足し、
// 最後に点光源とスポットの光（PunctualLights.hlsli。光ごとのランバート × 減衰と、段の付いた反射。影は掛けない。光が 0 個なら何も足さない）を足す。
// アルファが切り抜きの境目（g_alphaCutoff）より小さい画素は捨てる（多重サンプルの的では、アルファ・トゥ・カバレッジ用の A を出す。AlphaCutout.hlsli）。
// Material の光を当てない印（MATERIAL_FLAG_UNLIT。glTF の KHR_materials_unlit。9e1b）が立っていれば、光も影も当てず、基本色 × テクスチャをそのまま出す。
// 本体は LitPS.hlsl（シャドウマップの影）と LitRtShadowPS.hlsl（レイの影。7c）が共有する（入口の main もここにある。
// 2 つの .hlsl は、ENGINE_RAY_TRACED_SHADOW の値だけが違う。Shadow.hlsli がその値で影の関数を選ぶ）。
// 光の式は ShadeLitPixelPS に切り出してある。Game のシェーダー（Assets/Shaders。AssetManager::LoadShader。8h）も、このファイルを include して、
// 自分の main から ApplyAlphaCutoutPS（切り抜き）と ShadeLitPixelPS を呼べば Lit と同じ陰影になる（見本は Assets/Shaders/Dissolve.hlsli）。そのときは include の前に
// ENGINE_LIT_PIXEL_DEFINE_MAIN を 0 にして、このファイルの main を外す（入口の名前 main が 2 つにならないように）。
#ifndef ENGINE_LIT_PIXEL_HLSLI
#define ENGINE_LIT_PIXEL_HLSLI

#ifndef ENGINE_LIT_PIXEL_DEFINE_MAIN
#define ENGINE_LIT_PIXEL_DEFINE_MAIN 1
#endif

#include "AlphaCutout.hlsli"
#include "AtmosphereHaze.hlsli"
#include "Emission.hlsli"
#include "Environment.hlsli"
#include "Highlight.hlsli"
#include "LodDither.hlsli"
#include "MaterialDebugView.hlsli"
#include "PunctualLights.hlsli"
#include "Shadow.hlsli"
#include "SurfaceWetness.hlsli"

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

// Lit の光の式。テクスチャの色（texColor。発光のマスクに使う）と、基本色を掛けた色（albedo。切り抜きの後）から、画素の色（RGB は段の色の印を掛けた物、A は albedo の A）を作る。
// 平行光源（ランバート。影を受ける）と環境光、段の付いた反射と N·V のリム、材質の発光、点光源とスポットの光を順に足す
float4 ShadeLitPixelPS(PS_IN In, float4 texColor, float4 albedo)
{
    // 光だけの表示（Game と Scene の窓の「表示」）は、基本色を灰色にして、発光を足さずに光を当てる
    const bool isLightingOnlyView = IsLightingOnlyViewActive();
    if (isLightingOnlyView)
    {
        albedo.rgb = LIGHTING_ONLY_BASE_COLOR.xxx;
    }
    // 物の濡れ（Wetness の Component の値。物の表から読む。0 の物は色を変えない。濡れの仕組みの wt0）: 色を暗く、彩度を少し上げる（光だけの表示と、光を当てない印の
    // Material では掛けない。Pbr の光を当てない道と同じ）
    // 筋と水滴の模様（濡れを足し、濡れたつやの法線を曲げる。wt3）
    const SurfaceStreakPattern streaks = ComputeObjectStreakPatternPS(In.RestPosition, In.RestNormal, In.FlowDown, In.VertexWater, normalize(In.WorldNormal));
    const float objectWetness = max(max(LoadObjectWetness(), In.VertexWater), streaks.water); // 物の濡れと頂点の水と模様の水の一番大きい物（wt2・wt3）
    g_materialDebugWetness = objectWetness;                                // 表示の「濡れ」の値（wt2）
    const SurfaceWaterResponse waterResponse = LoadMaterialSurfaceWaterResponse();
    if (objectWetness > 0.0f && !isLightingOnlyView && (g_materialFlags & MATERIAL_FLAG_UNLIT) == 0u)
    {
        albedo.rgb = ApplySurfaceWaterColorPS(albedo.rgb, objectWetness, waterResponse, SURFACE_WET_DARKENING);
    }
    // 両面の Material の裏の面も、頂点の法線のまま陰を付ける
    const float3 normal = normalize(In.WorldNormal);
    const float diffuse = saturate(dot(normal, -g_lightDirection));
    // 影は平行光源の項にだけ掛ける（環境光は残る）。影の無い画素の shadow はちょうど 1 で、影の仕組みを入れる前と同じ値になる
    const float shadow = ComputeShadowPS(In.WorldPosition, normal);
    // 環境光は、空から作る環境の光が on のフレームは法線の向きの球面調和（9e1c。強さを掛ける。鏡面は読まない）、off なら環境光の色（前の式のまま）
    float3 color;
    [branch]
    if (g_environmentIntensity > 0.0f)
    {
        color = albedo.rgb * (EvaluateEnvironmentDiffusePS(normal) * g_environmentIntensity + g_environmentAmbientBoost + g_lightColor.rgb * (diffuse * shadow));
    }
    else
    {
        color = albedo.rgb * (g_ambientColor.rgb + g_lightColor.rgb * (diffuse * shadow));
    }
    // 段の付いた反射（影の中では消える）と N·V のリムを、光と影の後の色に足す（印が off の Material では 0 を足すだけで、前と同じ色）
    color += ComputeSpecularPS(normal, In.WorldPosition, shadow) + ComputeRimPS(normal, In.WorldPosition);
    // 濡れたつや（平行光源の水の膜の反射。影の中では消える。濡れ 0 の物は 0 を足すだけで、前と同じ色。濡れの仕組みの wt0）
    [branch]
    if (objectWetness > 0.0f)
    {
        const float3 toEye = normalize(g_cameraPosition - In.WorldPosition);
        color += g_lightColor.rgb * (shadow * ComputeLitWaterHighlightPS(streaks.normal, toEye, -g_lightDirection, objectWetness, waterResponse));
    }
    // 材質の発光を、光と影の後の色に足す（強さ 0 の Material では 0 を足すだけで、前と同じ色）
    if (!isLightingOnlyView)
    {
        color += ComputeEmissionPS(texColor);
    }
    // 点光源とスポット: 光ごとにランバート × 減衰の拡散と段の付いた反射を集め、最後に別の文で足す（影は掛けない。光が 0 個なら 0 を足すだけで、前と同じ色）。
    // ループの中では画面の微分を使わない（PunctualLights.hlsli）。段の付いた反射の境の幅は、ループの外で作った隣の画素の法線と位置から出す
    const PixelNeighbors neighbors = MakePixelNeighborsPS(normal, In.WorldPosition, In.Position.xy);
    float3 punctualDiffuse = 0.0f;
    float3 punctualSpecular = 0.0f;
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
            const float3 lightColor = light.colorAndSpotCosOuter.rgb * ComputePunctualCookiePS(light, In.WorldPosition); // 模様（9e5b の b④）
            punctualDiffuse += lightColor * (saturate(dot(normal, toLight)) * attenuation);
            punctualSpecular += ComputeSpecularFromPunctualLightPS(normal, In.WorldPosition, toLight, neighbors, light, lightColor, attenuation);
        }
    }
    color += albedo.rgb * punctualDiffuse + punctualSpecular;
    const float4 lit = float4(ApplyDebugColorKeyTintPS(ApplyShadowCascadeTintPS(color, In.WorldPosition)), albedo.a);
    // 光を当てない印（9e1b）の Material は、基本色 × テクスチャをそのまま出す（印は描く物ごとに同じ値。光の式は通してから、最後に選ぶ）
    // 光を当てない印の物にも、色分けの表示の色を掛ける（ほかの表示では、そのまま）
    float4 result = (g_materialFlags & MATERIAL_FLAG_UNLIT) != 0u ? float4(ApplyDebugColorKeyTintPS(albedo.rgb), albedo.a) : lit;
    // 値を出す表示（9e1b の ③。Game と Scene の窓の「表示」）の間は、印によらず、光の代わりに法線・基本色・影・位置を出す（光の式を通した後に差し替える。MaterialDebugView.hlsli）
    if (IsMaterialDebugViewActive())
    {
        result = float4(ShadeMaterialDebugViewPS(MakeMaterialDebugValuesPS(normal, albedo.rgb, In.WorldPosition, shadow)), albedo.a);
    }
    // 光の数を色で見る表示（「表示」の「光の数」。9e5a）の間は、印によらず、この画素が回した光の数を色で出す（MaterialDebugView.hlsli）
    if (IsPunctualLightCountViewActive())
    {
        result = float4(ShadePunctualLightCountViewPS(lightList.count), albedo.a);
    }
    return result;
}

#if ENGINE_LIT_PIXEL_DEFINE_MAIN
float4 main(PS_IN In) : SV_TARGET
{
    // まとめた描画のインスタンスの番号（影を受ける印と色分けの番号を、自分の物の表から読む。DOD-2a の ②）
    g_objectInstance = In.ObjectInstance;
    g_debugMeshletKey = In.DebugLodKey >> MATERIAL_DEBUG_MESHLET_KEY_SHIFT; // 「塊」の色分けの番号（上の 24 ビット。DOD-2 の ⑫a）
    // LOD の段の替わり目は、2 つの段を画素ごとに分けて描く（物の表の値。帯の外は何もしない。DOD-2a の ④）
    ApplyLodDitherPS(In.Position.xy);
    // テクスチャの色に基本色を掛ける（テクスチャの無い Material には、RenderItemDrawer が RenderSystem の 1×1 の白を置く）。テクスチャの色は発光にも使う
    const float4 texColor = GetBaseColorTexture().Sample(g_LinearWrapSampler, In.TexCoord);
    float4 albedo = texColor * g_baseColor;
    // 切り抜き: アルファが境目より小さい画素を捨てる（境目ちょうどは残す。Cutout でない Material は境目が 0 なので、何も捨てない）。
    // 多重サンプルの的の切り抜きの Material は、捨てずに、アルファ・トゥ・カバレッジ用の A にする（AlphaCutout.hlsli）
    albedo.a = ApplyAlphaCutoutPS(albedo.a);
    // 透明の物は、自分で霞を掛ける（不透明の物は霞のパスが掛ける。9e2w の a⑤）
    return ApplyTransparentAtmosphereHazePS(ShadeLitPixelPS(In, texColor, albedo), In.WorldPosition);
}
#endif

#endif // ENGINE_LIT_PIXEL_HLSLI
