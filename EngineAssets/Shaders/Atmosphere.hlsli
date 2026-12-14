// 前もって作る大気の表（9e2w の a③）の、形と引き方。表を作る計算シェーダー（AtmosphereBuild.hlsli）と、表を読む空の式（Sky.hlsli）が共有する。
// 考え方は Hillaire 2020「A Scalable and Production Ready Sky and Atmosphere Rendering Technique」（透過・多重散乱・空の見え方の表）で、式は論文の説明から
// 自作した（コードは写していない。FW12-LIB-002）。長さの単位は km。惑星の中心を原点に、上を +Y にして、視点は真上の決まった高さに置く。
// サンプラーを使わず Load で線形に補間する（環境の光の計算のルートシグネチャにはサンプラーが無く、描画と同じ関数を計算シェーダーからも呼ぶため）。
// 霞の 3D の表の形と引き方（9e2w の a⑤）は先頭の節に置く。半径の定数を読まないので、霞だけを引くシェーダー（霞のパスと透明の物。AtmosphereHaze.hlsli）は
// ATMOSPHERE_HAZE_ONLY を定義して含め、後ろの節（半径の定数が要る空の表の式）を読まない。

#ifndef ENGINE_ATMOSPHERE_HAZE_PART
#define ENGINE_ATMOSPHERE_HAZE_PART

// 霞の表の奥行きの範囲（km）。k 番の層には、カメラから奥の距離 ((k + 1) / 層の数)² × この値 までに積もった散った光と透過を持つ（近くに層を集める。a③ で決めた形。追加の問 7）
static const float ATMOSPHERE_HAZE_MAX_DISTANCE = 32.0f;

// 霞の表を引いた値（散った光（露出の前）と、透過（RGB））
struct AtmosphereHaze
{
    float3 scattering;
    float3 transmittance;
};

// 霞の表を引く。uv はメインの視点の画面の UV（左上 (0, 0)。表は視点の錐台で作る）、distanceKm はカメラからの距離（km。霞の距離の倍率を掛けた後）。
// 霞は描画（ピクセルシェーダー）だけが引くので、サンプラーで 3 方向に線形に補間する。一番手前の層より近い所は、距離 0（散った光 0、透過 1）から一番手前の層へ補間する
AtmosphereHaze SampleAtmosphereHaze(Texture3D<float4> scatterTable, Texture3D<float4> transmittanceTable, SamplerState linearClamp, float2 uv, float distanceKm)
{
    uint width;
    uint height;
    uint depth;
    scatterTable.GetDimensions(width, height, depth);
    const float layerCount = (float)depth;
    // 層の連続の番号（k 番の層の奥の距離で k）。−1〜0 は一番手前の層より近い所
    const float layer = sqrt(saturate(distanceKm / ATMOSPHERE_HAZE_MAX_DISTANCE)) * layerCount - 1.0f;
    const float3 coordinate = float3(uv, (max(layer, 0.0f) + 0.5f) / layerCount);
    const float nearWeight = saturate(layer + 1.0f);
    AtmosphereHaze haze;
    haze.scattering = scatterTable.SampleLevel(linearClamp, coordinate, 0.0f).rgb * nearWeight;
    haze.transmittance = lerp(float3(1.0f, 1.0f, 1.0f), transmittanceTable.SampleLevel(linearClamp, coordinate, 0.0f).rgb, nearWeight);
    return haze;
}

// 霧の項を足す置き場（9e2w の問 9。R の高さの霧が、同じ大気の値を読んでここで霞に足す。今は何も足さない）。
// cameraOffset はカメラから画素の位置へのワールドの差、distanceKm は霞の表を引いた距離
void AddAtmosphereFogTerm(inout AtmosphereHaze haze, float3 cameraOffset, float distanceKm)
{
}

// 色に霞を掛ける（色 × 透過（RGB）+ 散った光 × 露出）
float3 ApplyAtmosphereHaze(float3 color, AtmosphereHaze haze, float exposure)
{
    return color * haze.transmittance + haze.scattering * exposure;
}

#endif // ENGINE_ATMOSPHERE_HAZE_PART

#ifndef ATMOSPHERE_HAZE_ONLY
#ifndef ENGINE_ATMOSPHERE_HLSLI
#define ENGINE_ATMOSPHERE_HLSLI

static const float ATMOSPHERE_PI = 3.14159265f;
// 地面の半径と視点の半径（km）は、含める側が自分の定数の欄を指すマクロにする（Sky.hlsli は b7、AtmosphereBuild.hlsli は b13。a④ の後の直し）。
// 大気の厚さは定数で、上端の半径は地面の半径 + 厚さ
#if !defined(ATMOSPHERE_GROUND_RADIUS) || !defined(ATMOSPHERE_VIEW_RADIUS)
#error "Atmosphere.hlsli を含める前に ATMOSPHERE_GROUND_RADIUS と ATMOSPHERE_VIEW_RADIUS を定義する"
#endif
static const float ATMOSPHERE_THICKNESS = 100.0f;
#define ATMOSPHERE_TOP_RADIUS (ATMOSPHERE_GROUND_RADIUS + ATMOSPHERE_THICKNESS)
// 太陽の見かけの半径の sin（地平線で太陽の光をなめらかに切る幅）
static const float ATMOSPHERE_SUN_ANGULAR_RADIUS = 0.005f;

// 長さ 1 の向きが、半径 r の点から大気の上端に出るまでの距離（mu は向きと真上のなす角の cos）
float GetAtmosphereDistanceToTop(float r, float mu)
{
    return max(-r * mu + sqrt(max(r * r * (mu * mu - 1.0f) + ATMOSPHERE_TOP_RADIUS * ATMOSPHERE_TOP_RADIUS, 0.0f)), 0.0f);
}

// 同じ向きが地面に当たるか
bool IsAtmosphereRayHittingGround(float r, float mu)
{
    return mu < 0.0f && r * r * (mu * mu - 1.0f) + ATMOSPHERE_GROUND_RADIUS * ATMOSPHERE_GROUND_RADIUS >= 0.0f;
}

// 同じ向きが地面に当たるまでの距離（当たる向きだけで呼ぶ）
float GetAtmosphereDistanceToGround(float r, float mu)
{
    return max(-r * mu - sqrt(max(r * r * (mu * mu - 1.0f) + ATMOSPHERE_GROUND_RADIUS * ATMOSPHERE_GROUND_RADIUS, 0.0f)), 0.0f);
}

// 透過の表の位置（x は上端までの距離を、その高さで取り得る範囲で 0〜1 にした値、y は高さの値）。地面に当たらない向きだけを表に持つ
float2 GetAtmosphereTransmittanceUv(float r, float mu)
{
    const float horizon = sqrt(ATMOSPHERE_TOP_RADIUS * ATMOSPHERE_TOP_RADIUS - ATMOSPHERE_GROUND_RADIUS * ATMOSPHERE_GROUND_RADIUS);
    const float rho = sqrt(max(r * r - ATMOSPHERE_GROUND_RADIUS * ATMOSPHERE_GROUND_RADIUS, 0.0f));
    const float distance = GetAtmosphereDistanceToTop(r, mu);
    const float minDistance = ATMOSPHERE_TOP_RADIUS - r;
    const float maxDistance = rho + horizon;
    return float2((distance - minDistance) / max(maxDistance - minDistance, 1e-4f), rho / horizon);
}

// 2D の表を、サンプラーを使わずに線形に補間して読む（端は端の値）
float4 SampleAtmosphereTable(Texture2D<float4> table, float2 uv)
{
    uint width;
    uint height;
    table.GetDimensions(width, height);
    const float2 size = float2((float)width, (float)height);
    const float2 position = saturate(uv) * size - 0.5f;
    const float2 base = floor(position);
    const float2 weight = position - base;
    const int2 maxIndex = int2((int)width - 1, (int)height - 1);
    const int2 low = clamp((int2)base, int2(0, 0), maxIndex);
    const int2 high = clamp((int2)base + int2(1, 1), int2(0, 0), maxIndex);
    const float4 bottom = lerp(table.Load(int3(low.x, low.y, 0)), table.Load(int3(high.x, low.y, 0)), weight.x);
    const float4 top = lerp(table.Load(int3(low.x, high.y, 0)), table.Load(int3(high.x, high.y, 0)), weight.x);
    return lerp(bottom, top, weight.y);
}

// 半径 r の点から太陽へ向かう光の透過率。太陽が地平線に沈む所は、太陽の見かけの大きさの幅でなめらかに 0 にする
float3 ReadAtmosphereSunTransmittance(Texture2D<float4> table, float r, float muSun)
{
    const float sinHorizon = saturate(ATMOSPHERE_GROUND_RADIUS / r);
    const float cosHorizon = -sqrt(saturate(1.0f - sinHorizon * sinHorizon));
    const float visible = smoothstep(-ATMOSPHERE_SUN_ANGULAR_RADIUS, ATMOSPHERE_SUN_ANGULAR_RADIUS, muSun - cosHorizon);
    if (visible <= 0.0f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float mu = max(muSun, cosHorizon + 1e-4f);
    return SampleAtmosphereTable(table, GetAtmosphereTransmittanceUv(r, mu)).rgb * visible;
}

// 空の見え方の表の縦の位置（地平線を 0.5 に置き、地平線の近くに行を集める）。latitude は視線の高さの角（ラジアン）
float GetAtmosphereSkyViewV(float latitude, float r)
{
    const float horizon = -acos(saturate(ATMOSPHERE_GROUND_RADIUS / r));
    if (latitude >= horizon)
    {
        return 0.5f + 0.5f * sqrt(saturate((latitude - horizon) / (ATMOSPHERE_PI * 0.5f - horizon)));
    }
    return 0.5f - 0.5f * sqrt(saturate((horizon - latitude) / (horizon + ATMOSPHERE_PI * 0.5f)));
}

// 空の見え方の表の位置。横は、太陽との方位の差（0〜π。左右は対称なので半分だけ持つ）の平方根（太陽の近くに列を集める）
float2 GetAtmosphereSkyViewUv(float3 ray, float3 sunDirection)
{
    const float viewRadius = ATMOSPHERE_VIEW_RADIUS;
    const float latitude = asin(clamp(ray.y, -1.0f, 1.0f));
    const float rayLength = length(ray.xz);
    const float sunLength = length(sunDirection.xz);
    // 真上・真下の視線と、真上の太陽は、方位が決まらない（どの方位でも同じ値なので 0 にする）
    const float cosAzimuth = rayLength > 1e-5f && sunLength > 1e-5f ? clamp(dot(ray.xz, sunDirection.xz) / (rayLength * sunLength), -1.0f, 1.0f) : 1.0f;
    return float2(sqrt(acos(cosAzimuth) / ATMOSPHERE_PI), GetAtmosphereSkyViewV(latitude, viewRadius));
}

#endif // ENGINE_ATMOSPHERE_HLSLI
#endif // ATMOSPHERE_HAZE_ONLY
