// 水面のピクセルシェーダー（WaterPass。9e2w の c③）。式は自作（FW12-LIB-002。Shadertoy の海は写さない）。
// 深度は置かず、場面の深度（番号は g_custom。多重サンプルなら WATER_MULTISAMPLE を立てて Texture2DMS のサンプル 0）と比べて、物の後ろの画素を捨てる。
// 色は、場面の色の写し（水を描く前の色）を屈折でずらして読み、水の深さで水の色に沈め、画面の反射（外れは空（雲入り）の反射）とフレネル、太陽のきらめき、泡を足して、
// 混ぜずにそのまま書く（水際は、写しの色へなめらかに戻す）。最後に霞を掛ける。
// 点光源とスポット（懐中電灯など）は、照り返しと、水の中と泡の拡散だけを足す（影は掛けない。模様は掛ける。F の川の頼みの R3。2026-12-10）。

#include "WaterSurface.hlsli"
#include "AtmosphereHaze.hlsli"
#include "CloudShadow.hlsli"
#include "Sky.hlsli"
#include "PunctualLights.hlsli"

// 屈折のずれ（画面の幅に対する割合の最大）、水の色に沈む速さ（透けて見える深さで、底が約 1 割になる）。
// 水際をやわらげる深さは、水の面ごとの設定（GetWaterEdgeBlendDepth。WaterLook::m_edgeBlendDepth。既定 0.05 m。9e2w の w1）
static const float WATER_REFRACTION_STRENGTH = 0.03f;
static const float WATER_ABSORPTION = 2.3f;
// 岸の浅い所の泡（この深さ（m）より浅いほど泡）、太陽のきらめきの鋭さと明るさ、水の反射率（フレネルの 0 度の値）
static const float WATER_SHORE_FOAM_DEPTH = 0.3f;
// 岸の浅い所の泡の最大の量（R4 の選び A。浅い所が一枚の膜に見えないように 0.6 から下げ、浅さの 2 乗で岸のごく近くに寄せる）
static const float WATER_SHORE_FOAM_AMOUNT = 0.3f;
static const float WATER_SUN_SHININESS = 400.0f;
static const float WATER_SUN_INTENSITY = 6.0f;
static const float WATER_FRESNEL_F0 = 0.02f;
// 流れの模様の周期（秒。2 つの位相を半周期ずらして混ぜる）
static const float WATER_FLOW_PERIOD = 2.0f;
// 画面の反射（9e2w の c④）: 辿る最長の距離（m）、当たりとみなす厚み（m。距離に比例して広げる）、画面の端で薄める幅（画面の割合）。
// 反射の向きに辿る歩数（遠いほど歩幅を広げる）と細かく詰める歩数は、WaterPass が GPU に合わせて渡す（GetWaterReflectionSteps。問 c4-1）
static const float WATER_SSR_MAX_DISTANCE = 60.0f;
static const float WATER_SSR_THICKNESS = 0.3f;
static const float WATER_SSR_THICKNESS_PER_METER = 0.05f;
static const float WATER_SSR_EDGE_FADE = 0.08f;
// 滝つぼ（9e2w の c⑤）: 当たる線の効く高さの差（m。滝つぼの水面からこれより離れた水には足さない）、波立ちの強さ（泡の値 1 あたり）
static const float WATER_IMPACT_HEIGHT_RANGE = 1.5f;
static const float WATER_IMPACT_ROUGHNESS = 1.2f;
// 泡（F の川の頼みの R4。2026-12-10）: 泡の多い所の波立ちの強さ（泡の量 1 あたり）、細かい粒の模様の大きさ（さざ波の模様の位置 p の何倍細かいか）と、
// 粒が流れに乗る速さ（水の流れの何倍か）、泡の明るさ（日と周りの光に掛ける。前は 0.85 で、灰色やクリーム色に見えた）
static const float WATER_FOAM_ROUGHNESS = 0.5f;
static const float WATER_FOAM_GRAIN_SCALE = 22.0f;
static const float WATER_FOAM_GRAIN_SPEED = 1.0f;
static const float WATER_FOAM_BRIGHTNESS = 1.0f;
// 泡の縁の揺らし（R4 の直し）: 泡の量は格子の頂点の値を三角形ごとに直線で補うので、そのまま閾で切ると縁が格子の角になる。格子の何倍の大きさの
// ノイズで量を揺らすか（1 マスより大きく、2 マスより小さい）と、揺らす幅（泡の量の単位）
static const float WATER_FOAM_WARP_CELLS = 1.7f;
static const float WATER_FOAM_WARP_AMOUNT = 0.45f;
// 泡の多い所の隙間（R4 の案 1）: 泡の模様がこの間より低い所を、量の多い所ほど水に戻す。模様の値の下の約 18 % は全く抜け、約 40 % までは薄くなる
// （量が 1 でも平均 3 割ほどの隙間が残り、滝の区間や滝つぼの近くが一枚の膜に見えない）。量 0.5 以下は今まで通り
static const float WATER_FOAM_GAP_LOW = 0.34f;
static const float WATER_FOAM_GAP_HIGH = 0.46f;
// 点光源とスポットの照り返しの鋭さと明るさ（太陽より広く柔らかい。懐中電灯の光が水面の帯に見えるように。R3）
static const float WATER_PUNCTUAL_SHININESS = 120.0f;
static const float WATER_PUNCTUAL_SPECULAR = 3.0f;

float LoadWaterSceneDepth(int2 pixel)
{
#if defined(WATER_MULTISAMPLE)
    Texture2DMS<float> depthTexture = ResourceDescriptorHeap[GetWaterSceneDepthIndex()];
    return depthTexture.Load(pixel, 0);
#else
    Texture2D<float> depthTexture = ResourceDescriptorHeap[GetWaterSceneDepthIndex()];
    return depthTexture.Load(int3(pixel, 0));
#endif
}

// 深度から、カメラからの位置の差（ワールド）を戻す（空の逆行列。霞と同じ）
float3 GetWaterCameraOffset(float2 uv, float depth)
{
    const float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    const float4 position = mul(float4(ndc, depth, 1.0f), g_skyInverseViewProjection);
    return position.xyz / position.w;
}

// さざ波の傾き（向きと波長の違う 4 つの波の和の、高さの xz の微分）。p はワールドの xz を模様の大きさで割った位置
float2 GetWaterWaveSlope(float2 p, float time)
{
    static const float2 directions[4] = { float2(0.80f, 0.60f), float2(-0.45f, 0.89f), float2(0.97f, -0.24f), float2(-0.70f, -0.71f) };
    static const float frequencies[4] = { 6.28f, 9.7f, 14.3f, 21.1f };
    static const float amplitudes[4] = { 0.040f, 0.024f, 0.014f, 0.008f };
    static const float speeds[4] = { 1.1f, 1.4f, 1.9f, 2.4f };
    float2 slope = float2(0.0f, 0.0f);
    [unroll]
    for (uint i = 0; i < 4; ++i)
    {
        const float phase = dot(directions[i], p) * frequencies[i] + time * speeds[i];
        slope += directions[i] * (amplitudes[i] * frequencies[i] * cos(phase));
    }
    return slope;
}

// 泡の模様の値のノイズ（格子の点のハッシュを、なめらかに混ぜる）
float GetWaterValueNoise(float2 p)
{
    const float2 base = floor(p);
    const float2 f = p - base;
    const float2 w = f * f * (3.0f - 2.0f * f);
    const float a = frac(sin(dot(base, float2(127.1f, 311.7f))) * 43758.5453f);
    const float b = frac(sin(dot(base + float2(1.0f, 0.0f), float2(127.1f, 311.7f))) * 43758.5453f);
    const float c = frac(sin(dot(base + float2(0.0f, 1.0f), float2(127.1f, 311.7f))) * 43758.5453f);
    const float d = frac(sin(dot(base + float2(1.0f, 1.0f), float2(127.1f, 311.7f))) * 43758.5453f);
    return lerp(lerp(a, b, w.x), lerp(c, d, w.x), w.y);
}

// 泡の模様（0〜1。向きを回した 2 段の値のノイズで、格子の向きがそろわないまだらにする）
float GetWaterFoamPattern(float2 p, float time)
{
    const float2 rotated = float2(p.x * 0.8f - p.y * 0.6f, p.x * 0.6f + p.y * 0.8f);
    return saturate(0.65f * GetWaterValueNoise(rotated + time * 0.15f) + 0.35f * GetWaterValueNoise(p * 2.3f - time * 0.1f));
}

// 泡の細かい粒の値（0〜1）。向きを回した 2 段の値のノイズを、1 段と同じくらいの濃淡に広げる（軸にそろった 1 段のノイズを閾で切ると、
// マスの四角が縁に段々に出る。R4 の角ばりの直し）
float GetWaterFoamGrain(float2 q)
{
    const float2 r0 = float2(q.x * 0.8f - q.y * 0.6f, q.x * 0.6f + q.y * 0.8f);
    const float2 r1 = float2(q.x * 0.28f + q.y * 0.96f, q.y * 0.28f - q.x * 0.96f) * 1.9f + 0.41f;
    const float n = 0.6f * GetWaterValueNoise(r0) + 0.4f * GetWaterValueNoise(r1);
    return saturate((n - 0.5f) * 1.4f + 0.5f);
}

// 滝つぼの当たる線の泡の値（9e2w の c⑤。線までの距離で薄れる。線が無ければ 0）
float ComputeWaterImpactFoam(float3 world)
{
    const uint count = GetWaterImpactCount();
    float amount = 0.0f;
    if (count == 0u)
    {
        return amount;
    }
    StructuredBuffer<float4> impacts = ResourceDescriptorHeap[GetWaterImpactsIndex()];
    [loop]
    for (uint i = 0; i < count; ++i)
    {
        const float4 center = impacts[i * 2u];
        const float4 values = impacts[i * 2u + 1u];
        if (abs(world.y - center.y) > WATER_IMPACT_HEIGHT_RANGE)
        {
            continue;
        }
        const float2 offset = world.xz - center.xz;
        const float along = abs(dot(offset, values.xy)) - center.w;
        const float side = dot(offset, float2(-values.y, values.x));
        const float distanceToLine = length(float2(max(along, 0.0f), side));
        amount += values.w * exp(-distanceToLine / max(values.z, 0.01f));
    }
    return amount;
}

// ワールドの点の、画面の位置（uv）と、カメラからの距離。画面の外か、カメラの後ろなら false
bool ProjectWaterPoint(float3 world, out float2 uv, out float4 clip)
{
    clip = mul(float4(world, 1.0f), g_viewProjection);
    uv = float2(0.0f, 0.0f);
    if (clip.w <= 0.0f)
    {
        return false;
    }
    const float2 ndc = clip.xy / clip.w;
    uv = float2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f);
    return all(uv >= 0.0f) && all(uv <= 1.0f);
}

// 画面の反射（9e2w の c④）。水面の点から反射の向きへ、ワールドで歩幅を広げながら辿り、場面の深度の後ろへ入った所を細かく詰めて、写した色を読む。
// 戻り値の a は当たりの確かさ（0 なら外れ。空の反射に落とす）。水の画素だけで走る
float4 TraceWaterReflection(float3 start, float3 ray, float2 size, Texture2D<float4> sceneColor)
{
    const uint steps = max(GetWaterReflectionSteps(), 1u);
    const uint refineSteps = GetWaterReflectionRefineSteps();
    float previous = 0.0f;
    [loop]
    for (uint step = 1; step <= steps; ++step)
    {
        const float fraction = (float)step / (float)steps;
        const float travel = WATER_SSR_MAX_DISTANCE * fraction * fraction;
        float2 uv;
        float4 clip;
        if (!ProjectWaterPoint(start + ray * travel, uv, clip))
        {
            return float4(0.0f, 0.0f, 0.0f, 0.0f); // 画面の外へ出た
        }
        const int2 pixel = min(int2(uv * size), int2(size) - 1);
        const float sceneDepth = LoadWaterSceneDepth(pixel);
        const float rayDepth = clip.z / clip.w;
        if (sceneDepth < 1.0f && rayDepth > sceneDepth)
        {
            // 前の歩と今の歩の間を、半分ずつ詰める
            float low = previous;
            float high = travel;
            [loop]
            for (uint refine = 0; refine < refineSteps; ++refine)
            {
                const float middle = 0.5f * (low + high);
                float2 middleUv;
                float4 middleClip;
                ProjectWaterPoint(start + ray * middle, middleUv, middleClip);
                const float middleSceneDepth = LoadWaterSceneDepth(min(int2(middleUv * size), int2(size) - 1));
                if (middleClip.z / middleClip.w > middleSceneDepth)
                {
                    high = middle;
                }
                else
                {
                    low = middle;
                }
            }
            float2 hitUv;
            float4 hitClip;
            ProjectWaterPoint(start + ray * high, hitUv, hitClip);
            const int2 hitPixel = min(int2(hitUv * size), int2(size) - 1);
            // 当たった物の手前の面の位置と、辿った点の位置の差が厚みより大きければ、物の後ろを通り抜けたので外れ
            const float3 surface = g_cameraPosition + GetWaterCameraOffset(hitUv, LoadWaterSceneDepth(hitPixel));
            const float3 marched = start + ray * high;
            if (distance(surface, marched) > WATER_SSR_THICKNESS + high * WATER_SSR_THICKNESS_PER_METER)
            {
                return float4(0.0f, 0.0f, 0.0f, 0.0f);
            }
            // 画面の端と、辿る距離の終わりの近くで薄める
            const float2 edge = saturate(min(hitUv, 1.0f - hitUv) / WATER_SSR_EDGE_FADE);
            const float confidence = edge.x * edge.y * (1.0f - saturate((high / WATER_SSR_MAX_DISTANCE - 0.8f) / 0.2f));
            return float4(sceneColor.Load(int3(hitPixel, 0)).rgb, confidence);
        }
        previous = travel;
    }
    return float4(0.0f, 0.0f, 0.0f, 0.0f);
}

float4 main(WaterVertexOut In) : SV_TARGET
{
    const int2 pixel = int2(In.Position.xy);
    Texture2D<float4> sceneColor = ResourceDescriptorHeap[GetWaterSceneColorIndex()];
    uint width;
    uint height;
    sceneColor.GetDimensions(width, height);
    const float2 size = float2((float)width, (float)height);
    const float2 uv = In.Position.xy / size;
    // 物の後ろの水は描かない（深度は置いていないので、ここで比べる）
    const float sceneDepth = LoadWaterSceneDepth(pixel);
    if (sceneDepth < In.Position.z)
    {
        discard;
    }
    const float3 toCamera = g_cameraPosition - In.WorldPosition;
    const float3 view = normalize(toCamera);
    // 底までの道の長さと、底との高さの差（視線が当たった底と水面の高さの差で、真下の厚みではない。空の画素は遠い底として扱う）
    const float3 scenePosition = g_cameraPosition + GetWaterCameraOffset(uv, sceneDepth);
    const float pathLength = sceneDepth >= 1.0f ? 1000.0f : distance(scenePosition, In.WorldPosition);
    const float verticalDepth = sceneDepth >= 1.0f ? In.Depth : max(In.WorldPosition.y - scenePosition.y, 0.0f);

    // 法線: 高さ場の傾きに、流れで流すさざ波を足す（2 つの位相を半周期ずらして混ぜ、模様が伸び切らないようにする）。
    // 層の重みは、その層の位相が巻き戻る瞬間（位相 0 と 1）に 0、真ん中（0.5）で 1。blend は位相 0 の層が巻き戻る所で 1 なので、位相 1 の層の重みに使う
    // （2026-11-28 の直し。前は重みが逆で、巻き戻る層を重み 1 で使い、2 秒ごとに模様が跳んでいた）
    const float time = GetWaterTime();
    const float2 p = In.WorldPosition.xz / GetWaterWaveScale();
    const float phase0 = frac(time / WATER_FLOW_PERIOD);
    const float phase1 = frac(time / WATER_FLOW_PERIOD + 0.5f);
    const float2 flowOffset = In.Flow * (WATER_FLOW_PERIOD / GetWaterWaveScale());
    const float blend = abs(1.0f - 2.0f * phase0);
    float2 slope = lerp(GetWaterWaveSlope(p - flowOffset * phase0, time), GetWaterWaveSlope(p - flowOffset * phase1 + 0.37f, time), blend);
    // 滝つぼ（9e2w の c⑤）: 当たる線の近くは、細かく速い波を足して波立たせる（線が無ければ足さない）
    const float impactFoam = ComputeWaterImpactFoam(In.WorldPosition);
    if (impactFoam > 0.0f)
    {
        slope += GetWaterWaveSlope(p * 2.7f + 0.61f, time * 2.5f) * (saturate(impactFoam) * WATER_IMPACT_ROUGHNESS);
    }
    // 泡の量: 高さ場の泡と、岸の浅い所。泡の多い所は、細かく速い波を足して面を荒らす（面は上下させない。R4）
    const float shoreFoam = 1.0f - saturate(verticalDepth / WATER_SHORE_FOAM_DEPTH);
    const float foamAmount = saturate(In.Foam + shoreFoam * shoreFoam * WATER_SHORE_FOAM_AMOUNT) * GetWaterFoamStrength();
    slope += GetWaterWaveSlope(p * 3.1f + 0.19f, time * 3.0f) * (foamAmount * WATER_FOAM_ROUGHNESS);
    const float3 normal = normalize(In.Normal + float3(-slope.x, 0.0f, -slope.y) * GetWaterWaveStrength());

    // 屈折: 写した色を法線でずらして読む（ずらした先が水より手前の物なら、ずらさない）
    float2 refractedUv = uv + normal.xz * (WATER_REFRACTION_STRENGTH * saturate(pathLength * 0.5f));
    int2 refractedPixel = clamp(int2(refractedUv * size), int2(0, 0), int2(width, height) - 1);
    if (LoadWaterSceneDepth(refractedPixel) < In.Position.z)
    {
        refractedPixel = pixel;
    }
    const float3 bottom = sceneColor.Load(int3(refractedPixel, 0)).rgb;

    // 光: 太陽（平行光源。雲の影を掛ける）と、周りの光（真上の空。空が無ければ環境光の色）
    const float3 toLight = -normalize(g_lightDirection);
    const float cloudShadow = ComputeCloudShadowPS(In.WorldPosition);
    const bool hasSky = g_roughness > 0.5f;
    const float3 ambient = hasSky ? EvaluateSkyRadiance(float3(0.0f, 1.0f, 0.0f)) : g_ambientColor.rgb;
    const float3 sunLight = g_lightColor.rgb * (saturate(toLight.y) * cloudShadow);
    // 点光源とスポット（R3）: 平らな面への拡散（水の中と泡に使う）と、さざ波の法線での照り返し。影は掛けない。光が 0 個なら 0 を足すだけ
    float3 punctualDiffuse = float3(0.0f, 0.0f, 0.0f);
    float3 punctualSpecular = float3(0.0f, 0.0f, 0.0f);
    const PunctualLightList lightList = GetPunctualLightListPS(In.WorldPosition);
    [loop]
    for (uint lightIndex = 0; lightIndex < lightList.count; ++lightIndex)
    {
        const PunctualLight light = LoadPunctualLightInListPS(lightList, lightIndex);
        float3 toPunctual;
        const float attenuation = ComputePunctualAttenuationPS(light, In.WorldPosition, toPunctual);
        if (IsPunctualLightReachingPS(attenuation))
        {
            const float3 radiance = light.colorAndSpotCosOuter.rgb * ComputePunctualCookiePS(light, In.WorldPosition) * attenuation;
            punctualDiffuse += radiance * saturate(toPunctual.y);
            const float3 punctualHalf = normalize(toPunctual + view);
            punctualSpecular += radiance * (pow(saturate(dot(normal, punctualHalf)), WATER_PUNCTUAL_SHININESS) * WATER_PUNCTUAL_SPECULAR * saturate(dot(normal, toPunctual) * 4.0f));
        }
    }

    // 水の中: 底の色に浅い所の色を掛け、道の長さで深い所の色に沈める
    const float transmittance = exp(-pathLength / max(g_baseColor.a, 0.01f) * WATER_ABSORPTION);
    const float3 deepColor = g_emissiveColor * (ambient + (sunLight + punctualDiffuse) * 0.3f);
    float3 color = lerp(deepColor, bottom * g_baseColor.rgb, transmittance);

    // 反射: 空（雲入り。地平線より下へ向く反射は、地平線の少し上で読む）とフレネル
    float3 reflectedRay = reflect(-view, normal);
    reflectedRay.y = max(reflectedRay.y, 0.02f);
    reflectedRay = normalize(reflectedRay);
    float3 reflection = hasSky ? EvaluateSkyRadiance(reflectedRay) : g_ambientColor.rgb;
    // 画面の反射（岸、物、木）。外れは空の反射のまま
    const float4 screenReflection = TraceWaterReflection(In.WorldPosition, reflectedRay, size, sceneColor);
    reflection = lerp(reflection, screenReflection.rgb, screenReflection.a);
    const float fresnel = (WATER_FRESNEL_F0 + (1.0f - WATER_FRESNEL_F0) * pow(1.0f - saturate(dot(normal, view)), 5.0f)) * g_metallic;
    color = lerp(color, reflection, fresnel);

    // 太陽のきらめき
    const float3 halfVector = normalize(toLight + view);
    color += g_lightColor.rgb * (pow(saturate(dot(normal, halfVector)), WATER_SUN_SHININESS) * WATER_SUN_INTENSITY * cloudShadow * saturate(toLight.y * 4.0f));
    color += punctualSpecular;

    // 泡: 量（foamAmount。上で求めた）を格子より大きいノイズで揺らして縁の角を崩し（R4 の直し）、流れに乗せたまだらの模様で削り、細かい粒の模様を重ねる
    const float2 warpPosition = In.WorldPosition.xz / (max(GetWaterCellSize(), 0.01f) * WATER_FOAM_WARP_CELLS);
    const float warp = GetWaterValueNoise(warpPosition + time * 0.07f) * 0.6f + GetWaterValueNoise(warpPosition * 2.1f - time * 0.05f + 0.31f) * 0.4f;
    const float shapedAmount = foamAmount > 0.0f ? saturate(foamAmount + (warp - 0.5f) * WATER_FOAM_WARP_AMOUNT) : 0.0f;
    // 泡の模様も、さざ波と同じ 2 つの位相を混ぜて流す（1 層だと、位相が巻き戻る 2 秒ごとに跳ぶ）
    const float foamPattern = lerp(GetWaterFoamPattern(p * 5.0f - flowOffset * phase0 * 2.5f, time),
                                   GetWaterFoamPattern(p * 5.0f - flowOffset * phase1 * 2.5f + 0.37f, time), blend);
    // 細かい粒（R4）: 水と同じ速さで流れる細かいノイズ（向きを回した 2 段）を、同じ 2 つの位相で混ぜる。まだらの縁と、量の少ない所を粒に崩す
    const float grainSpeed = WATER_FOAM_GRAIN_SCALE * WATER_FOAM_GRAIN_SPEED;
    const float grain = lerp(GetWaterFoamGrain(p * WATER_FOAM_GRAIN_SCALE - flowOffset * (phase0 * grainSpeed)),
                             GetWaterFoamGrain(p * WATER_FOAM_GRAIN_SCALE - flowOffset * (phase1 * grainSpeed) + 0.53f), blend);
    // 縁はなめらかに落とし（直線の閾だと三角形の辺が見える）、中も粒で薄い所を残して、一枚の膜に見えないようにする
    const float patch = smoothstep(0.0f, 0.7f, shapedAmount - (1.0f - foamPattern));
    // 粒の閾の幅は、画素の大きさ（fwidth）より狭くしない（遠くで粒の縁が画素の段になってちらつかないように）
    const float grainEdge = shapedAmount * 1.2f - (1.0f - grain);
    const float grains = smoothstep(0.0f, max(0.35f, fwidth(grainEdge) * 1.5f), grainEdge);
    float foam = saturate(max(patch * lerp(0.5f, 1.0f, grain), grains * 0.75f)) * 0.92f;
    // 泡の多い所にも、まだらの模様の低い所に隙間を残す（量が多いほど強く。滝つぼの湧く泡は下で別に足すので抜けない）
    foam *= lerp(1.0f, smoothstep(WATER_FOAM_GAP_LOW, WATER_FOAM_GAP_HIGH, foamPattern), saturate((shapedAmount - 0.5f) * 2.0f));
    if (impactFoam > 0.0f)
    {
        // 滝つぼの泡: 速く湧くまだら（流れの模様と別の位相）
        const float boilPattern = GetWaterFoamPattern(p * 3.5f + 0.23f, time * 4.0f);
        foam = max(foam, saturate((impactFoam - (1.0f - boilPattern)) * 1.5f) * 0.9f);
    }
    color = lerp(color, (sunLight + ambient + punctualDiffuse) * WATER_FOAM_BRIGHTNESS, foam);

    // 水際: とても浅い所は、写した色（屈折なし）へなめらかに戻す
    color = lerp(sceneColor.Load(int3(pixel, 0)).rgb, color, saturate(verticalDepth / GetWaterEdgeBlendDepth()));

    // 霞（メインの視点で、霞が on のときだけ）
    if (IsSceneAtmosphereHazeActive())
    {
        const AtmosphereHaze haze = EvaluateSceneAtmosphereHaze(uv, In.WorldPosition - g_cameraPosition);
        color = ApplyAtmosphereHaze(color, haze, g_hazeExposure);
    }
    return float4(max(color, 0.0f), 1.0f);
}
