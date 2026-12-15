// 標準の MToon シェーダーのピクセルシェーダー（VRM の MToon の値で描くトゥーン。9 の段の 9m4。頂点シェーダーは LitVS を使う）。線形の色で計算する。
// 光の当たる所の色（基本色のテクスチャ（番号 0）× 基本色）と、陰の色（陰の色の絵（トゥーンの枡。番号 1）× g_shadeColor）を、半ランバートに影を掛けた値の
// しきい値で混ぜ、平行光源の色を掛ける。式は t = saturate((x − ずれ) / (lerp(1, ずれ, 硬さ) − ずれ))（x は −1〜1 に戻した値。硬さ 1 で段になる）。
// VRM 1.0 の印（MATERIAL_FLAG_MTOON_VRM1。9m8c）の Material は、t = saturate((x + ずれ − (−1 + 硬さ)) / ((1 − 硬さ) − (−1 + 硬さ)))（影は、0.x と同じく
// 段にする前の x に掛ける。推測）。
// 点光源とスポットは、同じ混ぜ方の色に光の色と減衰を掛けて足す（裏の側は N·L で弱める。影は掛けない。推測）。環境の光は、法線の向きと、上と下の平均を
// g_indirectLightIntensity で混ぜた物を、光の当たる所の色に掛けて足す（環境の光が off なら環境光の色）。ここまでの色は、光の当たる所の色で頭を打つ
// （強い光でも絵の色より明るくしない）。その後に、加算のマットキャップ（スフィアの枡。番号 2）と発光（番号 11）を足す。
// 法線マップは Pbr と同じ形（接ベクトルは画面の導関数から作る）。裏の面は、表の面の向きで法線を作ってから裏返す。切り抜きは Lit と同じ（AlphaCutout.hlsli）。
// 光を当てない印（MATERIAL_FLAG_UNLIT）の Material は、光の当たる所の色をそのまま出す。
// 読まない物（VRoid の見本が使わない値）: 陰の濃さ（_ShadingGradeRate と絵）、影を受ける割合（_ReceiveShadowRate と絵）、光の色を弱める値（_LightColorAttenuation）、
// パラメトリックのリム、UV の動き。
// 本体は MToonPS.hlsl（シャドウマップの影）と MToonRtShadowPS.hlsl（レイの影）が共有する（入口の main もここにある）。
#ifndef ENGINE_MTOON_PIXEL_HLSLI
#define ENGINE_MTOON_PIXEL_HLSLI

// Pbr の入口の main は使わない（PS_IN、法線マップ、切り抜き、環境の光、点光源、影、値を出す表示を共有する）
#define ENGINE_PBR_PIXEL_DEFINE_MAIN 0
#include "PbrPixel.hlsli"

static const uint MTOON_SPHERE_MODE_ADD = 2u; // Engine::SphereMode::Add と同じ値（ToonPixel.hlsli の SPHERE_MODE_ADD と同じ）
// しきい値の幅の下限（硬さ 1 で幅が 0 になる所を、0 で割らないように）
static const float MTOON_MIN_THRESHOLD_RANGE = 1e-4f;
// 光だけの表示の、陰の色の割合（光の当たる所の灰色に掛ける）
static const float MTOON_LIGHTING_ONLY_SHADE = 0.5f;

// 陰と光の混ぜ具合（0 が陰の色、1 が光の当たる所の色）。normalDotLight は N·L、shadow は影（1 が影なし）
float ComputeMToonShadingPS(float normalDotLight, float shadow)
{
    const float x = saturate(normalDotLight * 0.5f + 0.5f) * shadow * 2.0f - 1.0f;
    if ((g_materialFlags & MATERIAL_FLAG_MTOON_VRM1) != 0u)
    {
        // VRM 1.0: linearstep(−1 + 硬さ, 1 − 硬さ, x + ずれ)
        const float edge = -1.0f + g_shadeToony;
        return saturate((x + g_shadeShift - edge) / max(-2.0f * edge, MTOON_MIN_THRESHOLD_RANGE));
    }
    const float low = g_shadeShift;
    const float high = lerp(1.0f, g_shadeShift, g_shadeToony);
    return saturate((x - low) / max(high - low, MTOON_MIN_THRESHOLD_RANGE));
}

// 環境の光（空から作る環境の光が on なら、法線の向きと上下の平均を混ぜる。off なら環境光の色）
float3 ComputeMToonIndirectPS(float3 normal)
{
    if (g_environmentIntensity > 0.0f)
    {
        const float3 flatLight = 0.5f * (EvaluateEnvironmentDiffusePS(float3(0.0f, 1.0f, 0.0f)) + EvaluateEnvironmentDiffusePS(float3(0.0f, -1.0f, 0.0f)));
        return lerp(flatLight, EvaluateEnvironmentDiffusePS(normal), g_indirectLightIntensity) * g_environmentIntensity + g_environmentAmbientBoost;
    }
    return g_ambientColor.rgb;
}

float4 main(PS_IN In) : SV_TARGET
{
    // まとめた描画のインスタンスの番号（影を受ける印と色分けの番号を、自分の物の表から読む。DOD-2a の ②）
    g_objectInstance = In.ObjectInstance;
    g_debugMeshletKey = In.DebugLodKey >> MATERIAL_DEBUG_MESHLET_KEY_SHIFT; // 「塊」の色分けの番号（上の 24 ビット。DOD-2 の ⑫a）
    // LOD の段の替わり目は、2 つの段を画素ごとに分けて描く（物の表の値。帯の外は何もしない。DOD-2a の ④）
    ApplyLodDitherPS(In.Position.xy);
    const float4 mainTexture = GetBaseColorTexture().Sample(g_LinearWrapSampler, In.TexCoord);
    // 切り抜き: アルファが境目より小さい画素を捨てる（多重サンプルの的では、アルファ・トゥ・カバレッジ用の A にする。AlphaCutout.hlsli）
    const float alpha = ApplyAlphaCutoutPS(mainTexture.a * g_baseColor.a);
    // 光の当たる所の色と陰の色（どちらも色の絵なので、読むと線形の値。絵の無い Material には白が置かれる）
    const float3 shadeTexture = GetToonTexture().Sample(g_LinearWrapSampler, In.TexCoord).rgb;
    const bool isLightingOnlyView = IsLightingOnlyViewActive();
    const float3 litColor = isLightingOnlyView ? LIGHTING_ONLY_BASE_COLOR.xxx : mainTexture.rgb * g_baseColor.rgb;
    const float3 shadeColor = isLightingOnlyView ? (LIGHTING_ONLY_BASE_COLOR * MTOON_LIGHTING_ONLY_SHADE).xxx : shadeTexture * g_shadeColor;
    // 光を当てない印の Material（VRM の Unlit の材質など）は、光の当たる所の色をそのまま出す（値を出す表示の間は、印によらず値を出す）
    if ((g_materialFlags & MATERIAL_FLAG_UNLIT) != 0u && !IsMaterialDebugViewActive() && !IsPunctualLightCountViewActive())
    {
        return float4(ApplyDebugColorKeyTintPS(litColor), alpha);
    }
    // 表の面の向きで法線（法線マップを当てた物）を作り、裏の面は最後に裏返す（Pbr と同じ）
    const float faceSign = In.IsFrontFace ? 1.0f : -1.0f;
    const float3 frontNormal = normalize(In.WorldNormal);
    float3 normal = frontNormal;
    if ((g_materialFlags & MATERIAL_FLAG_NORMAL_MAP) != 0u)
    {
        normal = ApplyNormalMapPS(frontNormal, In.WorldPosition, In.TexCoord);
    }
    normal *= faceSign;
    const float3 geometricNormal = frontNormal * faceSign;
    // 平行光源（影は、幾何の法線でずらす）
    const float shadow = ComputeShadowPS(In.WorldPosition, geometricNormal);
    float3 color = lerp(shadeColor, litColor, ComputeMToonShadingPS(dot(normal, -g_lightDirection), shadow)) * g_lightColor.rgb;
    // 点光源とスポット（影は掛けない。裏の側は N·L で弱める。光が 0 個なら何も足さない）。画素の箱の列の光を回し、この画素に届かない光は
    // 先の式を飛ばす（PunctualLights.hlsli。ループの中では画面の微分を使わない）
    const PunctualLightList lightList = GetPunctualLightListPS(In.WorldPosition);
    [loop] for (uint i = 0; i < lightList.count; ++i)
    {
        const PunctualLight light = LoadPunctualLightInListPS(lightList, i);
        float3 toLight;
        const float attenuation = ApplyPunctualShadowPS(ComputePunctualAttenuationPS(light, In.WorldPosition, toLight), light, In.WorldPosition, geometricNormal);
        [branch]
        if (IsPunctualLightReachingPS(attenuation))
        {
            const float normalDotLight = dot(normal, toLight);
            color += lerp(shadeColor, litColor, ComputeMToonShadingPS(normalDotLight, 1.0f)) * (light.colorAndSpotCosOuter.rgb * ComputePunctualCookiePS(light, In.WorldPosition)) * attenuation * saturate(normalDotLight + 1.0f); // 模様（9e5b の b④）
        }
    }
    // 環境の光を足して、光の当たる所の色で頭を打つ
    color = min(color + ComputeMToonIndirectPS(normal) * litColor, litColor);
    // 物の濡れ（Wetness の Component の値。物の表から読む。濡れの仕組みの wt0）: Toon と同じく、暗さは Pbr の半分（計画の問 H6）、濡れたつやは鋭い帯（影の中では
    // 消える）。帯の幅に画面の微分を使うので分かれ道の外で求め、濡れ 0 の物は 0 を足す（色は変わらない）
    // 筋と水滴の模様（濡れを足し、濡れたつやの法線を曲げる。wt3）
    const SurfaceStreakPattern streaks = ComputeObjectStreakPatternPS(In.RestPosition, In.RestNormal, In.FlowDown, In.VertexWater, normal);
    const float objectWetness = max(max(LoadObjectWetness(), In.VertexWater), streaks.water); // 物の濡れと頂点の水と模様の水の一番大きい物（wt2・wt3）
    g_materialDebugWetness = objectWetness;                                // 表示の「濡れ」の値（wt2）
    const SurfaceWaterResponse waterResponse = LoadMaterialSurfaceWaterResponse();
    if (objectWetness > 0.0f && !isLightingOnlyView)
    {
        color = ApplySurfaceWaterColorPS(color, objectWetness, waterResponse, SURFACE_WET_DARKENING * SURFACE_TOON_WATER_DARKENING);
    }
    color += g_lightColor.rgb * (shadow * ComputeToonWaterHighlightPS(streaks.normal, normalize(g_cameraPosition - In.WorldPosition), -g_lightDirection, objectWetness, waterResponse));
    // 加算のマットキャップ（ビュー空間の法線で読む。絵の無い Material は g_sphereMode が 0）と発光（光だけの表示では足さない）
    const float3 viewNormal = normalize(mul(normal, (float3x3)g_view));
    const float3 matcap = GetSphereTexture().Sample(g_LinearClampSampler, float2(viewNormal.x * 0.5f + 0.5f, viewNormal.y * -0.5f + 0.5f)).rgb;
    const float3 emissive = g_emissiveColor * GetEmissiveTexture().Sample(g_LinearWrapSampler, In.TexCoord).rgb * g_emissionStrength;
    if (!isLightingOnlyView)
    {
        color += (g_sphereMode == MTOON_SPHERE_MODE_ADD ? matcap : 0.0f.xxx) + emissive;
    }
    if (IsMaterialDebugViewActive())
    {
        // 値を出す表示: 光の代わりに、法線、頂点の法線、基本色、発光、影、位置を出す（MToon は金属と粗さと遮蔽を持たないので、金属 0、粗さ 1、遮蔽 1）
        MaterialDebugValues values;
        values.normal = normal;
        values.vertexNormal = geometricNormal;
        values.baseColor = litColor;
        values.roughness = 1.0f;
        values.metallic = 0.0f;
        values.occlusion = 1.0f;
        values.emissive = emissive;
        values.shadow = shadow;
        values.worldPosition = In.WorldPosition;
        color = ShadeMaterialDebugViewPS(values);
    }
    else
    {
        color = ApplyDebugColorKeyTintPS(ApplyShadowCascadeTintPS(color, In.WorldPosition));
    }
    // 光の数を色で見る表示（「表示」の「光の数」。9e5a）の間は、この画素が回した光の数を色で出す（MaterialDebugView.hlsli）
    if (IsPunctualLightCountViewActive())
    {
        color = ShadePunctualLightCountViewPS(lightList.count);
    }
    // 透明の物は、自分で霞を掛ける（不透明の物は霞のパスが掛ける。印の無い Material はそのまま返る。9e2w の a⑤）
    return ApplyTransparentAtmosphereHazePS(float4(color, alpha), In.WorldPosition);
}

#endif // ENGINE_MTOON_PIXEL_HLSLI
