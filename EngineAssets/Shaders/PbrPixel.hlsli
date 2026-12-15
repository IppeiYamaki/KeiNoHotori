// 標準の Pbr シェーダーのピクセルシェーダー（金属と粗さの PBR。9e1b）。基本色のテクスチャ（番号 0）に基本色を掛け、法線マップ（番号 3）、金属と粗さ（番号 9。
// G が粗さ、B が金属。glTF の形）、遮蔽（番号 10。R）、発光（番号 11）のテクスチャと、Material の金属・粗さ・法線の強さ・遮蔽の強さ・発光の色を読んで、
// 平行光源（影を受ける）と点光源とスポット（影は掛けない）と環境光で陰影を付ける。
// 式: 拡散は Lambert（基本色 ×（1 − 金属））、鏡面は GGX の分布 × Smith の見え方の項（高さの相関のある形）× Schlick のフレネル。金属でない物の正面の反射率は
// 0.04（glTF の仕様の値）、金属は基本色。光の単位は Lit と同じ（強さ 1 の光に正対した白い拡散の面が 1.0。Lambert の 1/π を光の側に入れた形なので、鏡面に π を掛ける）。
// 環境光は、拡散と、粗さで斜めの上限を下げたフレネルの鏡面に足し、遮蔽のテクスチャはここにだけ掛ける。空から作る環境の光（9e1c。SkyComponent の
// SetEnvironmentLightingEnabled）が on のフレームは、拡散を法線の向きの球面調和、鏡面を反射の向きと粗さで前もって畳んだキューブマップにし（Environment.hlsli）、
// off なら LightComponent の環境光の色を一様な空として使う。
// 環境光の拡散は、金属でない側の鏡面に回った分を引く（1 − 金属でない側の環境の反射率 を掛ける。白い金属でない物が、どの粗さ・どの向きでも環境光の色ちょうどになり、
// Lit の環境光とそろう）。直接光（平行光源、点光源、スポット）は、拡散に 1 − F を掛けずに鏡面を足すだけ（UE4・Filament・Unity の既定と同じ。半ベクトルの F を
// 掛けても、斜めの光で 1 を超える分はほとんど減らない）なので、滑らかな面に斜めの光が当たると、反射の合計が 1 を超える所がある（9e1b のレビューで決めた）。
// 法線マップは、接ベクトルを頂点に持たず、ワールドの位置と UV の画面での導関数から作る（ApplyNormalMapPS。glTF の決まりで、緑が上）。
// 裏の面（両面の Material）は、表の面の向きで法線を作ってから、最後に向きを裏返す。
// 光を当てない印（MATERIAL_FLAG_UNLIT。glTF の KHR_materials_unlit）の Material は、基本色 × テクスチャをそのまま出す。アルファの切り抜きは Lit と同じ（AlphaCutout.hlsli）。
// トゥーン、スフィア、段の付いた反射、リム、Lit の発光（基本色 × 発光の強さ）の欄は読まない。発光は、発光の色 × 発光のテクスチャ × 発光の強さ（基本色は掛けない）。
// 本体は PbrPS.hlsl（シャドウマップの影）と PbrRtShadowPS.hlsl（レイの影）が共有する（入口の main もここにある。LitPixel.hlsli と同じ形）。
// 光の式は、表面の値（PbrSurface。基本色、法線、幾何の法線、金属、粗さ、遮蔽、発光）を受ける ShadePbrSurfacePS と、Material の PBR の欄とテクスチャから表面の値を
// 作ってそれを呼ぶ ShadePbrPixelPS に分けてある（9e2n）。Game のシェーダー（Assets/Shaders。8h）も、このファイルを include して、自分の main から ApplyAlphaCutoutPS
// （切り抜き）と ShadePbrPixelPS を呼べば Pbr と同じ陰影になる。そのときは include の前に ENGINE_PBR_PIXEL_DEFINE_MAIN を 0 にして、このファイルの main を外し、
// ShaderDesc の m_isPbrShading を立てる（インスペクターの PBR の欄と、glTF の材質の写し方が、PBR の欄を読むシェーダーとして扱う）。表面の値を自分で作るシェーダー
// （層を混ぜる地形など。Material の PBR の欄を読まない）は、PbrSurface を埋めて ShadePbrSurfacePS を呼ぶ（光、影、環境の光、材質の値を色で見る表示が付いてくる）。
#ifndef ENGINE_PBR_PIXEL_HLSLI
#define ENGINE_PBR_PIXEL_HLSLI

#ifndef ENGINE_PBR_PIXEL_DEFINE_MAIN
#define ENGINE_PBR_PIXEL_DEFINE_MAIN 1
#endif

#include "AlphaCutout.hlsli"
#include "AtmosphereHaze.hlsli"
#include "Environment.hlsli"
#include "LodDither.hlsli"
#include "MaterialDebugView.hlsli"
#include "PunctualLights.hlsli"
#include "PbrSurfaceMath.hlsli"
#include "Shadow.hlsli"
#include "SurfaceWetness.hlsli"

struct PS_IN
{
    float4 Position : SV_POSITION;
    float3 WorldNormal : NORMAL0;
    float2 TexCoord : TEXCOORD0;
    float3 WorldPosition : TEXCOORD1;
    nointerpolation uint ObjectInstance : OBJECT_INSTANCE; // 物の番号に足すインスタンスの番号（入口が、物の表を読む前に g_objectInstance に入れる。DOD-2a の ②）
    nointerpolation uint DebugLodKey : DEBUG_LOD_KEY; // 下の 8 ビットは「色分け: LOD の段」の番号（0xFF は物の表の番号。草木だけが入れる。9e2n）、上の 24 ビットは「塊」の番号 + 1（ModelMS だけ。⑫a）
    float VertexWater : WETNESS0;                          // 頂点の水（0〜1。頂点のシェーダーが、物の表の頂点の水のバッファから読む。無い物は 0。濡れの仕組みの wt2）
    float3 FlowDown : WETNESS1;                            // 流れの下の向き（休みの姿勢のモデルの空間。長さは面に沿う割合。筋と水滴の模様。wt3）
    float3 RestPosition : WETNESS2;                        // 休みの姿勢のモデルの空間の位置 × 物の大きさ（m。筋と水滴の模様。wt3）
    float3 RestNormal : WETNESS3;                          // 休みの姿勢のモデルの空間の法線（筋と水滴の模様の横の向き。wt3）
    bool IsFrontFace : SV_IsFrontFace; // ラスタライザーが作る値（頂点のシェーダー（LitVS）は出さない）
};

// 接空間の法線（tangentNormal。法線マップの値を −1〜1 に直して、強さを掛けた物。緑が上。glTF の決まり）を当てたワールドの法線（表の面の向きで作る。裏の面は、
// 呼ぶ側が結果の向きを裏返す）。normal は長さ 1 の頂点の法線（表の面の向き）、texCoord は、その法線マップを貼る UV。法線マップを自分で読むシェーダー（層ごとに
// 法線マップの違う地形など。9e2n）も呼べるように、Material の法線マップを読む所（ApplyNormalMapPS）と分けてある。
// 接ベクトル T（u の増える向き）は、ワールドの位置と UV の画面での導関数から 2 × 2 の連立を解いた ∂P/∂u を、法線に直交させて作る（頂点に接ベクトルを持たない）。
// 従法線 B は N × T に、v の減る向き（法線マップの緑の上。glTF の決まり）の側を向く符号を掛ける（鏡に映した UV では逆になる。glTF が接ベクトルの決まりとする
// MikkTSpace と同じく、T と直交させる）。UV の三角形がほぼ潰れた所では、頂点の法線のまま
float3 ApplyTangentNormalPS(float3 normal, float3 worldPosition, float2 texCoord, float3 tangentNormal)
{
    return ApplyTangentFrame(normal, ddx(worldPosition), ddy(worldPosition), ddx(texCoord), ddy(texCoord), tangentNormal);
}

// Material の法線マップ（番号 3）を当てたワールドの法線（表の面の向きで作る。裏の面は、呼ぶ側が結果の向きを裏返す）。normal は長さ 1 の頂点の法線（表の面の向き）
float3 ApplyNormalMapPS(float3 normal, float3 worldPosition, float2 texCoord)
{
    // 法線マップは、画素ごとに変わる分かれ道の外で読む（ミップを画面の導関数で選ぶので、2 × 2 の画素の組がそろって読む）。データの絵なので、線形の値のまま
    float3 tangentNormal = GetNormalTexture().Sample(g_LinearWrapSampler, texCoord).xyz * 2.0f - 1.0f;
    tangentNormal.xy *= g_normalScale;
    return ApplyTangentNormalPS(normal, worldPosition, texCoord, tangentNormal);
}

// 1 つの光の拡散と鏡面（光の強さ 1 で、光に正対した白い拡散の面が 1 になる単位。Lambert の 1/π を光の側に入れてあるので、鏡面に π を掛ける）。
// 拡散に 1 − F は掛けない（ファイルの頭の注釈）。lightColor は、光の色 × 強さ（点光源とスポットは減衰も掛けた物）
float3 ShadePbrLightPS(float3 diffuseColor, float3 f0, float alpha, float3 normal, float3 toEye, float3 toLight, float3 lightColor)
{
    float3 result = 0.0f;
    const float normalDotLight = saturate(dot(normal, toLight));
    if (normalDotLight > 0.0f)
    {
        const float3 halfVector = normalize(toLight + toEye);
        const float normalDotView = max(dot(normal, toEye), PBR_MIN_NORMAL_DOT_VIEW);
        const float normalDotHalf = saturate(dot(normal, halfVector));
        const float viewDotHalf = saturate(dot(toEye, halfVector));
        const float3 fresnel = ComputeRoughFresnelPS(f0, viewDotHalf, sqrt(alpha)); // 斜めの上限を粗さで下げる（環境の鏡面と同じ抑え）
        const float3 specular = fresnel * (ComputeGgxDistributionPS(normalDotHalf, alpha) * ComputeSmithVisibilityPS(normalDotLight, normalDotView, alpha) * PBR_PI);
        result = (diffuseColor + specular) * lightColor * normalDotLight;
    }
    return result;
}

// 環境の鏡面に掛ける反射率（前もって積分した表のテクスチャを持たない形）。Schlick のフレネルの、斜めから見たときの上限を、粗い面ほど下げる
// （上限 = max(1 − 粗さ, f0)。粗さ 0 なら普通のフレネル、粗さ 1 なら f0 のまま）
float3 ComputeEnvironmentReflectancePS(float3 f0, float roughness, float normalDotView)
{
    const float oneMinus = 1.0f - normalDotView;
    const float oneMinusSq = oneMinus * oneMinus;
    const float3 grazing = max((1.0f - roughness).xxx, f0);
    return f0 + (grazing - f0) * (oneMinusSq * oneMinusSq * oneMinus);
}

// Pbr の光の式に渡す、1 画素の表面の値（光を当てる前の値。Material によらない形）
struct PbrSurface
{
    float4 baseColor;       // 基本色（線形の色。テクスチャの色 × 基本色。切り抜きの後）。A は、そのまま画素の A になる
    float3 normal;          // 光を当てる法線（長さ 1。法線マップの後。裏の面は、向きを裏返した後）
    float3 geometricNormal; // 幾何の法線（長さ 1。法線マップの前。裏の面は、向きを裏返した後）。平行光源の影をずらす向きに使う
    float metallic;         // 金属（0〜1）
    float roughness;        // 粗さ（下限 PBR_MIN_ROUGHNESS と上限 1 に収める前の値。収めるのは ShadePbrSurfacePS）
    float occlusion;        // 遮蔽（環境光にだけ掛ける。1 なら遮蔽なし）
    float3 emissive;        // 発光（線形の色。そのまま足す）
};

// Pbr の光の式。表面の値（surface）とワールドの位置から、画素の色（A は surface.baseColor の A）を作る。Material の PBR の欄とテクスチャは読まない（読むのは、
// フレームの値（視点、光、影、環境の光）と、表示の番号）。値を出す表示（材質の値、影、位置。9e1b の ③ と「表示」）の間は、光の代わりに値を出す。
// 光だけの表示と、色分けの表示と、光の数を色で見る表示（9e5a）も、ここで掛ける（表面の値を自分で作って呼ぶシェーダー（地形など）にも、同じに付く）
float4 ShadePbrSurfacePS(PbrSurface surface, float3 worldPosition)
{
    // 光だけの表示（Game と Scene の窓の「表示」）は、基本色を灰色にして、発光を足さずに光を当てる
    const bool isLightingOnlyView = IsLightingOnlyViewActive();
    const float3 baseColor = isLightingOnlyView ? LIGHTING_ONLY_BASE_COLOR.xxx : surface.baseColor.rgb;
    const float roughness = clamp(surface.roughness, PBR_MIN_ROUGHNESS, 1.0f);
    const float alpha = roughness * roughness;
    const float3 diffuseColor = baseColor * (1.0f - surface.metallic);
    const float3 f0 = lerp(PBR_DIELECTRIC_F0.xxx, baseColor, surface.metallic);
    const float3 toEye = normalize(g_cameraPosition - worldPosition);
    // 平行光源（影は、幾何の法線（法線マップの前）でずらす。影の中では鏡面も消える）
    const float shadow = ComputeShadowPS(worldPosition, surface.geometricNormal);
    float3 color = ShadePbrLightPS(diffuseColor, f0, alpha, surface.normal, toEye, -g_lightDirection, g_lightColor.rgb) * shadow;
    // 点光源とスポット（影は掛けない。光が 0 個なら何も足さない）。回すのは、位置の入る箱に届く光の列（PunctualLights.hlsli。9e5a）
    const PunctualLightList lightList = GetPunctualLightListPS(worldPosition);
    [loop] for (uint i = 0; i < lightList.count; ++i)
    {
        const PunctualLight light = LoadPunctualLightInListPS(lightList, i);
        float3 toLight;
        const float attenuation = ApplyPunctualShadowPS(ComputePunctualAttenuationPS(light, worldPosition, toLight), light, worldPosition, surface.geometricNormal);
        // この画素に届かない光（範囲の外か、スポットの円錐の外。減衰がちょうど 0）は、先の式を飛ばす（IsPunctualLightReachingPS。PunctualLights.hlsli）
        [branch]
        if (IsPunctualLightReachingPS(attenuation))
        {
            color += ShadePbrLightPS(diffuseColor, f0, alpha, surface.normal, toEye, toLight, light.colorAndSpotCosOuter.rgb * ComputePunctualCookiePS(light, worldPosition) * attenuation); // 模様（9e5b の b④）
        }
    }
    // 環境光（環境の光が off なら、環境光の色を一様な空として、拡散と鏡面に使う。一様な空の鏡面は粗さによらず同じ色。遮蔽はここにだけ掛ける）。拡散は、金属でない側の
    // 鏡面に回った分（f0 = 0.04 の環境の反射率。金属の値によらない 1 つの数で、金属の分は拡散の色の（1 − 金属）が弱める）を引く。白い金属でない物は、どの粗さ・
    // どの向きでも、拡散と鏡面の和が環境光の色ちょうどになる
    const float normalDotView = max(dot(surface.normal, toEye), PBR_MIN_NORMAL_DOT_VIEW);
    const float dielectricEnvironmentReflectance = ComputeEnvironmentReflectancePS(PBR_DIELECTRIC_F0.xxx, roughness, normalDotView).x;
    const float3 environmentReflectance = ComputeEnvironmentReflectancePS(f0, roughness, normalDotView);
    // 空から作る環境の光が on のフレームは、拡散を法線の向きの球面調和、鏡面を反射の向きと粗さのキューブマップにする（9e1c。強さを掛ける）。
    // off のフレームは、前のまま環境光の色を一様な空として使う（式を変えないので、絵も変わらない）
    [branch]
    if (g_environmentIntensity > 0.0f)
    {
        const float3 environmentDiffuse = EvaluateEnvironmentDiffusePS(surface.normal) * g_environmentIntensity + g_environmentAmbientBoost; // 雷の明るさは環境光の色の代わりにここで足す
        const float3 environmentSpecular = SampleEnvironmentSpecularPS(reflect(-toEye, surface.normal), roughness) * g_environmentIntensity;
        color += (diffuseColor * (1.0f - dielectricEnvironmentReflectance) * environmentDiffuse + environmentReflectance * environmentSpecular) * surface.occlusion;
    }
    else
    {
        color += (diffuseColor * (1.0f - dielectricEnvironmentReflectance) + environmentReflectance) * g_ambientColor.rgb * surface.occlusion;
    }
    // 発光（基本色は掛けない。発光の無い表面は 0 を足すだけ。光だけの表示では足さない）
    if (!isLightingOnlyView)
    {
        color += surface.emissive;
    }
    // 出口の色に、影の段の色分けと、色分けの表示の色を掛ける（どちらも、その表示のときだけ変わる）
    float4 result = float4(ApplyDebugColorKeyTintPS(ApplyShadowCascadeTintPS(color, worldPosition)), surface.baseColor.a);
    if (IsMaterialDebugViewActive())
    {
        // 値を出す表示: 光の代わりに、法線（法線マップの後）、頂点の法線、基本色、粗さ（下限で収める前）、金属、遮蔽、発光、影、位置を出す
        MaterialDebugValues values;
        values.normal = surface.normal;
        values.vertexNormal = surface.geometricNormal;
        values.baseColor = baseColor;
        values.roughness = saturate(surface.roughness);
        values.metallic = surface.metallic;
        values.occlusion = surface.occlusion;
        values.emissive = surface.emissive;
        values.shadow = shadow;
        values.worldPosition = worldPosition;
        result = float4(ShadeMaterialDebugViewPS(values), surface.baseColor.a);
    }
    // 光の数を色で見る表示（「表示」の「光の数」。9e5a）の間は、この画素が回した光の数を色で出す（MaterialDebugView.hlsli）
    if (IsPunctualLightCountViewActive())
    {
        result = float4(ShadePunctualLightCountViewPS(lightList.count), surface.baseColor.a);
    }
    return result;
}

// ---- 岩 R2（9e2n の続き）: 三平面・苔・濡れ（MATERIAL_FLAG_TRIPLANAR・MOSS・WET が立つ Material だけ。印は描く物ごとに同じ値なので、分かれ道の中で
// テクスチャを読んでよい。印の無い Material は今までと同じ式）
// 絵を三平面で読む（3 つの貼り方を読んで重みで混ぜる）
float4 SampleTriplanarPS(Texture2D source, float3 position, float3 weights, float scale)
{
    float2 uvX;
    float2 uvY;
    float2 uvZ;
    MakeTriplanarUvsPS(position, scale, uvX, uvY, uvZ);
    return source.Sample(g_LinearWrapSampler, uvX) * weights.x + source.Sample(g_LinearWrapSampler, uvY) * weights.y + source.Sample(g_LinearWrapSampler, uvZ) * weights.z;
}

// Material の法線マップ（番号 3）を三平面で当てたワールドの法線（貼り方ごとに、その UV の接ベクトルでワールドに戻して重みで足す。地形と同じ形）
float3 ApplyTriplanarNormalMapPS(float3 normal, float3 position, float3 weights, float scale)
{
    float2 uvX;
    float2 uvY;
    float2 uvZ;
    MakeTriplanarUvsPS(position, scale, uvX, uvY, uvZ);
    const Texture2D normalTexture = GetNormalTexture();
    float3 tangentX = normalTexture.Sample(g_LinearWrapSampler, uvX).xyz * 2.0f - 1.0f;
    float3 tangentY = normalTexture.Sample(g_LinearWrapSampler, uvY).xyz * 2.0f - 1.0f;
    float3 tangentZ = normalTexture.Sample(g_LinearWrapSampler, uvZ).xyz * 2.0f - 1.0f;
    tangentX.xy *= g_normalScale;
    tangentY.xy *= g_normalScale;
    tangentZ.xy *= g_normalScale;
    return normalize(ApplyTangentNormalPS(normal, position, uvX, tangentX) * weights.x + ApplyTangentNormalPS(normal, position, uvY, tangentY) * weights.y +
                     ApplyTangentNormalPS(normal, position, uvZ, tangentZ) * weights.z);
}

// 表面の値に、苔と濡れを掛ける（印の立つ Material だけ）。worldPosition はワールドの位置、triplanarWeights は幾何の法線の三平面の重み
void ApplyMossAndWetnessPS(inout PbrSurface surface, float3 worldPosition, float3 triplanarWeights)
{
    if ((g_materialFlags & MATERIAL_FLAG_MOSS) != 0u)
    {
        // 上向きの度合い（幾何の法線と、凹凸を当てた法線の半分ずつ。凹凸の上向きの所に苔が乗る）
        const float up = (surface.geometricNormal.y + surface.normal.y) * 0.5f;
        const float coverage = ComputeMossCoverage(up, worldPosition, g_mossUpStart, g_mossUpFull, g_mossNoiseScale, g_mossNoiseStrength, g_mossAmount);
        const float tileSize = (g_materialFlags & MATERIAL_FLAG_TRIPLANAR) != 0u ? g_triplanarTileSize : PBR_MOSS_DEFAULT_TILE_SIZE;
        const float3 mossColor = g_mossColor * SampleTriplanarPS(GetMossTexture(), worldPosition, triplanarWeights, 1.0f / tileSize).rgb;
        surface.baseColor.rgb = lerp(surface.baseColor.rgb, mossColor, coverage);
        surface.roughness = lerp(surface.roughness, g_mossRoughness, coverage);
        surface.metallic = lerp(surface.metallic, 0.0f, coverage);
        surface.normal = normalize(lerp(surface.normal, surface.geometricNormal, coverage * PBR_MOSS_SMOOTHING));
    }
    if ((g_materialFlags & MATERIAL_FLAG_WET) != 0u)
    {
        // 濡れる高さより下は 1、上へ帯の幅で 0（地形の濡れと同じ暗さと粗さ。SurfaceWetness.hlsli）
        const float wetness = ComputeWetBelowAmount(worldPosition.y, g_wetBelowY, g_wetFade);
        float3 baseColor = surface.baseColor.rgb;
        float roughness = surface.roughness;
        ApplySurfaceWetnessPS(baseColor, roughness, wetness);
        surface.baseColor.rgb = baseColor;
        surface.roughness = roughness;
    }
}

// Material の基本色（テクスチャの色 × 基本色。三平面の印の Material は、ワールドの位置で三平面に貼る）
float4 SampleMaterialBaseColorPS(float2 texCoord, float3 worldPosition, float3 worldNormal)
{
    if ((g_materialFlags & MATERIAL_FLAG_TRIPLANAR) != 0u)
    {
        return SampleTriplanarPS(GetBaseColorTexture(), worldPosition, ComputeTriplanarWeightsPS(normalize(worldNormal)), 1.0f / g_triplanarTileSize) * g_baseColor;
    }
    return GetBaseColorTexture().Sample(g_LinearWrapSampler, texCoord) * g_baseColor;
}

// Material の PBR の欄とテクスチャ（法線マップ、金属と粗さ、遮蔽、発光。In.TexCoord で読む。三平面の印の Material は、発光のほかをワールドの位置で読む）から、
// 表面の値を作る（苔と濡れの印の Material は、その後に苔と濡れを掛ける）。albedo は、基本色を掛けた色（テクスチャの色 ×
// 基本色。切り抜きの後）。中でテクスチャを読むので、呼ぶのは、描く物ごとに同じ値の分かれ道の中まで（画素ごとに変わる分かれ道の中では呼ばない）
PbrSurface MakeMaterialPbrSurfacePS(PS_IN In, float4 albedo)
{
    PbrSurface surface;
    surface.baseColor = albedo;
    // 表の面の向きで法線（法線マップを当てた物）を作り、裏の面（両面の Material の葉、羽、ひれ）は最後に向きを裏返す（薄い面の裏の法線は、表の法線の逆。
    // 法線だけを先に裏返すと、接ベクトルと従法線が表のままなので、凹凸の左右と上下が逆になる）
    const float faceSign = In.IsFrontFace ? 1.0f : -1.0f;
    const float3 frontNormal = normalize(In.WorldNormal);
    const bool isTriplanar = (g_materialFlags & MATERIAL_FLAG_TRIPLANAR) != 0u;
    const float3 triplanarWeights = ComputeTriplanarWeightsPS(frontNormal);
    const float triplanarScale = isTriplanar ? 1.0f / g_triplanarTileSize : 1.0f;
    float3 normal = frontNormal;
    if ((g_materialFlags & MATERIAL_FLAG_NORMAL_MAP) != 0u)
    {
        normal = isTriplanar ? ApplyTriplanarNormalMapPS(frontNormal, In.WorldPosition, triplanarWeights, triplanarScale) : ApplyNormalMapPS(frontNormal, In.WorldPosition, In.TexCoord);
    }
    surface.normal = normal * faceSign;
    surface.geometricNormal = frontNormal * faceSign;
    // 金属と粗さ（テクスチャの G が粗さ、B が金属。テクスチャの無い Material は 1×1 の白なので、Material の値のまま）と、遮蔽（R。glTF の式 1 + 強さ ×（R − 1））
    const float4 metallicRoughness = isTriplanar ? SampleTriplanarPS(GetMetallicRoughnessTexture(), In.WorldPosition, triplanarWeights, triplanarScale)
                                                 : GetMetallicRoughnessTexture().Sample(g_LinearWrapSampler, In.TexCoord);
    const float occlusionSample = isTriplanar ? SampleTriplanarPS(GetOcclusionTexture(), In.WorldPosition, triplanarWeights, triplanarScale).r
                                              : GetOcclusionTexture().Sample(g_LinearWrapSampler, In.TexCoord).r;
    surface.metallic = saturate(g_metallic * metallicRoughness.b);
    surface.roughness = g_roughness * metallicRoughness.g;
    surface.occlusion = 1.0f + g_occlusionStrength * (occlusionSample - 1.0f);
    // 発光（発光の色 × 発光のテクスチャ × 発光の強さ。発光のテクスチャは色の絵なので、読むと線形の値。強さ 0（既定）なら 0）
    surface.emissive = g_emissiveColor * GetEmissiveTexture().Sample(g_LinearWrapSampler, In.TexCoord).rgb * g_emissionStrength;
    // 苔と濡れ（印の立つ Material だけ。岩 R2）
    if ((g_materialFlags & (MATERIAL_FLAG_MOSS | MATERIAL_FLAG_WET)) != 0u)
    {
        ApplyMossAndWetnessPS(surface, In.WorldPosition, triplanarWeights);
    }
    // 物の濡れ（Wetness の Component の値。物の表から読む。0 の物は値を変えない。材質の濡れの見え方で、暗さ・つや・くぼみの水を掛ける。濡れの仕組みの wt0）
    // 筋と水滴の模様（頂点の水のある所の筋と水滴。濡れを足し、法線を曲げる。wt3）
    const SurfaceStreakPattern streaks = ComputeObjectStreakPatternPS(In.RestPosition, In.RestNormal, In.FlowDown, In.VertexWater, surface.normal);
    surface.normal = streaks.normal;
    const float objectWetness = max(max(LoadObjectWetness(), In.VertexWater), streaks.water); // 物の濡れと頂点の水と模様の水の一番大きい物（wt2・wt3）
    g_materialDebugWetness = objectWetness;                                                    // 表示の「濡れ」の値（wt2）
    [branch]
    if (objectWetness > 0.0f)
    {
        float3 baseColor = surface.baseColor.rgb;
        float roughness = surface.roughness;
        float3 normal = surface.normal;
        ApplySurfaceWaterPS(baseColor, roughness, normal, surface.geometricNormal, surface.metallic, surface.occlusion, objectWetness, LoadMaterialSurfaceWaterResponse());
        surface.baseColor.rgb = baseColor;
        surface.roughness = roughness;
        surface.normal = normal;
    }
    return surface;
}

// Material の Pbr の光の式。基本色を掛けた色（albedo。テクスチャの色 × 基本色。切り抜きの後）から、画素の色（A は albedo の A）を作る
float4 ShadePbrPixelPS(PS_IN In, float4 albedo)
{
    // 光を当てない印の Material は、基本色 × テクスチャをそのまま出す。値を出す表示（材質の値、影、位置。9e1b の ③ と、Game と Scene の窓の「表示」）と、光の数を
    // 色で見る表示（9e5a）の間は、印によらず値を出す（ShadePbrSurfacePS が、光の式を通した後に差し替える。印と表示は描く物ごとに同じ値なので、分かれ道の中で
    // テクスチャを読んでよい）
    if ((g_materialFlags & MATERIAL_FLAG_UNLIT) == 0u || IsMaterialDebugViewActive() || IsPunctualLightCountViewActive())
    {
        return ShadePbrSurfacePS(MakeMaterialPbrSurfacePS(In, albedo), In.WorldPosition);
    }
    // 光を当てない印の物: 光だけの表示は、基本色を灰色にする。色分けの表示は、色を掛ける（ほかの表示では、そのまま）
    if (IsLightingOnlyViewActive())
    {
        albedo.rgb = LIGHTING_ONLY_BASE_COLOR.xxx;
    }
    return float4(ApplyDebugColorKeyTintPS(albedo.rgb), albedo.a);
}

#if ENGINE_PBR_PIXEL_DEFINE_MAIN
float4 main(PS_IN In) : SV_TARGET
{
    // まとめた描画のインスタンスの番号（影を受ける印と色分けの番号を、自分の物の表から読む。DOD-2a の ②）
    g_objectInstance = In.ObjectInstance;
    g_debugMeshletKey = In.DebugLodKey >> MATERIAL_DEBUG_MESHLET_KEY_SHIFT; // 「塊」の色分けの番号（上の 24 ビット。DOD-2 の ⑫a）
    g_debugLodKey = In.DebugLodKey & 0xFFu; // 草木の 1 本ごとの LOD の段（下の 8 ビット。「色分け: LOD の段」。9e2n）
    // LOD の段の替わり目は、2 つの段を画素ごとに分けて描く（物の表の値。帯の外は何もしない。DOD-2a の ④）
    ApplyLodDitherPS(In.Position.xy);
    // テクスチャの色（色の絵なので、読むと線形の値）に基本色を掛ける（テクスチャの無い Material には、RenderItemDrawer が RenderSystem の 1×1 の白を置く）
    float4 albedo = SampleMaterialBaseColorPS(In.TexCoord, In.WorldPosition, In.WorldNormal); // 三平面の印の Material は、ワールドの位置で読む（岩 R2）
    // 切り抜き: アルファが境目より小さい画素を捨てる（多重サンプルの的の切り抜きの Material は、アルファ・トゥ・カバレッジ用の A にする。Lit と同じ。AlphaCutout.hlsli）
    albedo.a = ApplyAlphaCutoutPS(albedo.a);
    // 透明の物は、自分で霞を掛ける（不透明の物は霞のパスが掛ける。9e2w の a⑤）
    return ApplyTransparentAtmosphereHazePS(ShadePbrPixelPS(In, albedo), In.WorldPosition);
}
#endif

#endif // ENGINE_PBR_PIXEL_HLSLI
