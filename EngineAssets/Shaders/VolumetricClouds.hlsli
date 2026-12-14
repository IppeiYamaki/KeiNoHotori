// 体積の雲（9e2w の d。見本で、既定は off）。空の体積の雲の版（SkyVolumetricPS）だけが読む。影・水の反射・環境の光は 2D の層（Sky.hlsli・CloudShadow.hlsli）のままで、形も場所も合わない。
// 長さの単位は km、消散係数は 1/km。歩数の上限は、視線が CLOUD_VIEW_MAX_STEPS、光が 1 点ごとに CLOUD_LIGHT_STEPS（重い。内蔵の GPU では SkyPass が使わせない）。
#ifndef ENGINE_VOLUMETRIC_CLOUDS_HLSLI
#define ENGINE_VOLUMETRIC_CLOUDS_HLSLI

// 視線の歩の長さの目安（km）と、歩数の下限と上限。光の歩数と、その逆数
static const float CLOUD_VIEW_STEP_LENGTH = 0.055f;
static const float CLOUD_VIEW_MIN_STEPS = 20.0f;
static const float CLOUD_VIEW_MAX_STEPS = 320.0f;
static const uint CLOUD_LIGHT_STEPS = 8;
static const float CLOUD_LIGHT_INV_STEPS = 0.125f;

struct VolumetricCloud
{
    float3 scatteredLight;
    float transmittance;
};

float HashCloudCell(int3 cell)
{
    // 水平の格子の周期は 256。すべての周波数を 8 の倍数にし、
    // C++ が模様の幅の 32 倍で座標を戻しても連続させる。
    const uint3 coordinates = asuint(cell) & 255u;
    uint hash = coordinates.x * 1597334677u ^ coordinates.y * 3812015801u ^ coordinates.z * 2798796415u;
    hash = (hash ^ (hash >> 16)) * 2246822519u;
    return float((hash ^ (hash >> 13)) & 0x00ffffffu) / 16777216.0f;
}

float CloudValueNoise(float3 p)
{
    const int3 cell = int3(floor(p));
    const float3 f = frac(p);
    const float3 u = f * f * (3.0f - 2.0f * f);
    const float z0 = lerp(
        lerp(HashCloudCell(cell), HashCloudCell(cell + int3(1, 0, 0)), u.x),
        lerp(HashCloudCell(cell + int3(0, 1, 0)), HashCloudCell(cell + int3(1, 1, 0)), u.x), u.y);
    const float z1 = lerp(
        lerp(HashCloudCell(cell + int3(0, 0, 1)), HashCloudCell(cell + int3(1, 0, 1)), u.x),
        lerp(HashCloudCell(cell + int3(0, 1, 1)), HashCloudCell(cell + int3(1, 1, 1)), u.x), u.y);
    return lerp(z0, z1, u.z);
}

float2 IntersectCloudSphere(float3 origin, float3 ray, float radius)
{
    const float b = dot(origin, ray);
    const float originRadius = length(origin);
    const float c = (originRadius - radius) * (originRadius + radius);
    const float discriminant = b * b - c;
    if (discriminant < 0.0f)
        return float2(1.0f, -1.0f);

    const float root = sqrt(discriminant);
    const float farFromZero = -b + (b < 0.0f ? root : -root);
    const float other = farFromZero != 0.0f ? c / farFromZero : 0.0f;
    return float2(min(farFromZero, other), max(farFromZero, other));
}

static const float2 CLOUD_STORM_CENTER = float2(1.3f, -15.0f);

float2 GetStormPosition(float2 horizontal)
{
    const float period = 32.0f / g_skyCloudInvScale;
    const float2 position = horizontal + g_skyVolumetricCloudOffset - CLOUD_STORM_CENTER;
    return position - period * round(position / period);
}

float StormLobe(float3 p, float3 center, float3 radius)
{
    return 1.0f - length((p - center) / radius);
}

float StormVolumeDensity(float2 position, float height, float detailWeight)
{
    const float width = lerp(0.70f, 1.35f, g_skyCloudCoverage) * rcp(8.0f * g_skyCloudInvScale);
    const float3 p = float3(position.x / width, height, position.y / width);
    if (dot(p.xz, p.xz) > 144.0f)
        return 0.0f;

    // 横長の雲底に、距離と高さの違う対流塔を食い込ませる。
    const float base = StormLobe(p, float3(-1.2f, 0.17f, 0.4f), float3(7.2f, 0.27f, 3.6f));
    const float leftBank = StormLobe(p, float3(-4.8f, 0.30f, -0.6f), float3(2.9f, 0.23f, 2.0f));
    const float rightBank = StormLobe(p, float3(3.2f, 0.27f, -0.8f), float3(3.1f, 0.27f, 2.25f));
    const float front = StormLobe(p, float3(-1.8f, 0.27f, -2.1f), float3(2.4f, 0.21f, 1.6f));
    const float shoulder = StormLobe(p, float3(-2.9f, 0.49f, 0.3f), float3(2.7f, 0.25f, 2.1f));
    const float core = StormLobe(p, float3(0.1f, 0.47f, 0.5f), float3(3.2f, 0.33f, 2.5f));
    const float summit = StormLobe(p, float3(0.55f, 0.72f, 0.8f), float3(2.1f, 0.245f, 1.9f));
    const float flank = StormLobe(p, float3(2.15f, 0.54f, -0.5f), float3(1.7f, 0.22f, 1.5f));
    const float lower = max(max(base, front), max(leftBank, rightBank));
    const float upper = max(max(core, shoulder), max(summit, flank));
    const float body = max(lower, upper);
    if (body < -0.24f)
        return 0.0f;

    const float3 q = float3(p.x, height * 6.0f, p.z);
    // 異なる向き・波長のゆらぎを重ね、密度の境界を連続した面として変形する。
    const float3 r = float3(dot(q, float3(0.8f, 0.0f, 0.6f)),
                            dot(q, float3(0.36f, 0.8f, -0.48f)),
                            dot(q, float3(-0.48f, 0.6f, 0.64f)));
    const float broad = CloudValueNoise(r * 0.88f + 3.2f) - 0.5f;
    const float folds = CloudValueNoise(r.zxy * 1.76f + q * 0.32f + broad * 1.4f) - 0.5f;
    const float detail = CloudValueNoise(q * 4.2f + r.yzx * 1.1f + folds) - 0.5f;
    return smoothstep(-0.018f, 0.095f, body + 0.34f * broad + 0.17f * folds + 0.046f * detail * detailWeight)
        * smoothstep(0.0f, 0.055f, height);
}

float CloudVolumeDensity(float3 p, float baseRadius, float inverseHeight, float detailWeight)
{
    float height = (length(p) - baseRadius) * inverseHeight;
    if (height <= 0.0f || height >= 1.0f)
        return 0.0f;

    float towerDensity = 0.0f;
    float coverage = g_skyCloudCoverage;
    if (g_skyVolumetricCloudsEnabled == 2)
    {
        towerDensity = StormVolumeDensity(GetStormPosition(p.xz), height, detailWeight);
        height = (length(p) - baseRadius) / min(0.75f, g_skyCloudLayerDepth);
        if (height >= 1.0f || towerDensity >= 0.99f)
            return towerDensity;
        coverage *= 0.53f;
    }

    const float2 horizontal = (p.xz + g_skyVolumetricCloudOffset) * g_skyCloudInvScale;
    const float3 weatherPosition = float3(horizontal.x, 4.25f, horizontal.y) * 8.0f;
    const float weather = CloudValueNoise(weatherPosition);
    const float warp = CloudValueNoise(weatherPosition + float3(19.7f, 11.9f, 7.1f)) - 0.5f;
    const float threshold = lerp(0.86f, 0.36f, coverage) + 0.45f * (0.5f - weather);
    const float3 q = float3(horizontal.x + 0.085f * warp, height * 0.17f, horizontal.y - 0.12f * warp);
    const float column = CloudValueNoise(float3(q.x, 0.375f, q.z) * 16.0f);
    const float body = lerp(CloudValueNoise(q * 16.0f), column, 0.30f);
    const float detail = CloudValueNoise(q * 40.0f) - 0.5f;
    const float top = lerp(0.55f, 1.0f, smoothstep(0.18f, 0.8f, weather));
    const float envelope = smoothstep(0.0f, 0.18f, height) * (1.0f - smoothstep(top - 0.34f, top, height));
    const float fine = CloudValueNoise(q * 80.0f) - 0.5f;
    const float edgeWidth = lerp(0.18f, 0.04f, saturate(g_skyCloudThickness * envelope * smoothstep(0.28f, 0.66f, weather)));
    const float shape = body + detailWeight * (0.31f * detail + 0.035f * fine);
    float scattered = smoothstep(threshold, threshold + edgeWidth, shape) * envelope;
    if (g_skyVolumetricCloudsEnabled == 2)
        scattered *= 0.11f * smoothstep(5.0f, 12.0f, length(GetStormPosition(p.xz)));
    return max(towerDensity, scattered);
}

float TraceCloudLight(float3 p, float3 direction, float baseRadius, float topRadius, float inverseHeight, float extinction)
{
    // 地平線に近いときも、短いレイで近傍の雲による遮蔽を評価する。
    const float distance = min(3.0f, IntersectCloudSphere(p, direction, topRadius).y);
    const float2 baseHit = IntersectCloudSphere(p, direction, baseRadius);
    const float end = baseHit.x > 0.0f && baseHit.x < baseHit.y ? min(distance, baseHit.x) : distance;
    const float stepLength = max(0.0f, end) * CLOUD_LIGHT_INV_STEPS;
    float opticalDepth = 0.0f;
    [loop]
    for (uint step = 0; step < CLOUD_LIGHT_STEPS; ++step)
    {
        const float3 hit = p + direction * ((float(step) + 0.5f) * stepLength);
        opticalDepth += CloudVolumeDensity(hit, baseRadius, inverseHeight, 0.45f);
    }
    return exp(-opticalDepth * stepLength * extinction);
}

VolumetricCloud MarchVolumetricCloud(float3 ray, float2 pixel)
{
    VolumetricCloud cloud = { float3(0.0f, 0.0f, 0.0f), 1.0f };
    if (g_skyCloudCoverage <= 0.0f || g_skyCloudThickness <= 0.0f)
        return cloud;

    const float3 origin = float3(0.0f, ATMOSPHERE_VIEW_RADIUS, 0.0f);
    const float baseRadius = ATMOSPHERE_GROUND_RADIUS + g_skyCloudHeight;
    const float layerHeight = g_skyCloudLayerDepth;
    const float topRadius = baseRadius + layerHeight;
    const float2 topHit = IntersectCloudSphere(origin, ray, topRadius);
    const float2 baseHit = IntersectCloudSphere(origin, ray, baseRadius);
    float start = max(0.0f, topHit.x);
    float end = min(SKY_CLOUD_FADE_END, topHit.y);
    if (baseHit.x < baseHit.y)
    {
        if (ATMOSPHERE_VIEW_RADIUS < baseRadius)
            start = max(start, baseHit.y);
        else if (baseHit.x >= start)
            end = min(end, baseHit.x);
    }
    const float2 groundHit = IntersectCloudSphere(origin, ray, ATMOSPHERE_GROUND_RADIUS);
    if (groundHit.x >= 0.0f && groundHit.x < groundHit.y)
        end = min(end, groundHit.x);
    if (end <= start)
        return cloud;

    Texture2D<float4> transmittance = ResourceDescriptorHeap[g_skyAtmosphereTransmittanceIndex];
    Texture2D<float4> skyView = ResourceDescriptorHeap[g_skyAtmosphereViewIndex];
    const float3 ambient = SampleAtmosphereTable(skyView, GetAtmosphereSkyViewUv(float3(0.0f, 1.0f, 0.0f), g_skySunDirection)).rgb;
    const bool useMoon = g_skySunDirection.y < 0.0f && g_skyMoonScatter > 0.0f;
    const float3 lightDirection = useMoon ? g_skyMoonDirection : g_skySunDirection;
    const float illuminance = SKY_CLOUD_SUN_ILLUMINANCE * (useMoon ? g_skyMoonScatter : 1.0f);
    const float phase = 0.65f * GetSkyCloudPhase(dot(ray, lightDirection), 0.45f)
        + 0.35f * GetSkyCloudPhase(dot(ray, lightDirection), -0.18f);
    const float extinction = 5.0f * g_skyCloudThickness;
    const float inverseHeight = rcp(layerHeight);
    const uint steps = uint(clamp(ceil((end - start) / CLOUD_VIEW_STEP_LENGTH), CLOUD_VIEW_MIN_STEPS, CLOUD_VIEW_MAX_STEPS));
    const float stepLength = (end - start) / float(steps);
    // 近傍の画素の積分点を少しずらし、雲面に等間隔の断面が並ぶのを抑える。
    const float phaseOffset = 0.5f + 0.36f * (frac(52.9829189f * frac(dot(floor(pixel), float2(0.06711056f, 0.00583715f)))) - 0.5f);
    // 隣の画素でサンプル位置を無作為にずらさず、長い区間では細部を帯域制限する。
    const float detailWeight = 1.0f - smoothstep(0.09f, 0.29f, stepLength * (8.0f * g_skyCloudInvScale));

    [loop]
    for (uint step = 0; step < steps; ++step)
    {
        const float distance = start + (float(step) + phaseOffset) * stepLength;
        const float3 p = origin + distance * ray;
        const float density = CloudVolumeDensity(p, baseRadius, inverseHeight, detailWeight);
        if (density <= 0.0f)
            continue;

        const float fade = 1.0f - smoothstep(SKY_CLOUD_FADE_START, SKY_CLOUD_FADE_END, distance);
        const float stepT = exp(-density * extinction * stepLength * fade);
        const float radius = length(p);
        const float lightUp = dot(p / radius, lightDirection);
        const float3 direct = illuminance * ReadAtmosphereSunTransmittance(transmittance, radius, lightUp);
        float lightT = 0.0f;
        [branch]
        if (any(direct > 0.0f))
            lightT = TraceCloudLight(p, lightDirection, baseRadius, topRadius, inverseHeight, extinction);
        const float height = saturate((radius - baseRadius) * inverseHeight);
        const float3 rawLight = ambient * lerp(0.40f, 0.92f, height) + direct * (0.022f + 0.12f * phase * lightT + 0.035f * sqrt(lightT));

        // 逆光の山で白が飽和すると細かい陰影が消えるため、明るい部分の増加をなだらかにする。
        const float peak = max(rawLight.r, max(rawLight.g, rawLight.b)) * g_skyExposure;
        const float3 source = rawLight / (1.0f + 0.42f * peak);
        cloud.scatteredLight += cloud.transmittance * (1.0f - stepT) * source;
        cloud.transmittance *= stepT;
        if (cloud.transmittance < 0.0001f)
            break;
    }

    cloud.scatteredLight *= g_skyExposure;
    return cloud;
}

#endif
