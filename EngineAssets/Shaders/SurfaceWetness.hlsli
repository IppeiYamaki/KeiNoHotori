// 表面の濡れ（地形の濡れ（TerrainPixel.hlsli）と、Pbr の材質の「下を濡らす」（PbrPixel.hlsli。9e2n の続きの岩 R2）が同じ値で使う）。
// 濡れ 1 の面は、基本色に（1 − 暗さ）を掛け、粗さを上限まで下げる（水の膜で暗く、つやが出る）。どの値も自分で決めた値（9e2n の地形の濡れの値をここへ移した）。
// 濡れの仕組み（wt0）: 物の濡れ（物の表の LoadObjectWetness。Wetness の Component）を、材質の濡れの見え方（MaterialCB の g_wetPorosity〜g_wetStreak）に合わせて
// 掛ける式（ApplySurfaceWaterPS は Pbr、ApplySurfaceWaterColorPS と Compute*WaterHighlightPS は Lit・Toon・MToon）も、ここに置く。吸い込み 1・金属 0・くぼみの水 0 の
// ApplySurfaceWaterPS は、暗さと粗さが ApplySurfaceWetnessPS と同じ値で、彩度だけを少し上げる。
// 筋と水滴の模様（wt3。ComputeObjectStreakPatternPS）も、ここに置く: 頂点の水のある所に、流れの下へ伸びる細い筋と、下へ動く丸い水滴を重ね、頂点の水に足して法線を曲げる。
#ifndef ENGINE_SURFACE_WETNESS_HLSLI
#define ENGINE_SURFACE_WETNESS_HLSLI

#include "Common.hlsli"

static const float SURFACE_WET_DARKENING = 0.35f;
static const float SURFACE_WET_ROUGHNESS = 0.3f;

// 濡れ（0〜1）を、表面の基本色と粗さに掛ける
void ApplySurfaceWetnessPS(inout float3 baseColor, inout float roughness, float wetness)
{
    baseColor *= 1.0f - SURFACE_WET_DARKENING * wetness;
    roughness = lerp(roughness, min(roughness, SURFACE_WET_ROUGHNESS), wetness);
}

// ---- 濡れの仕組み（wt0）: 物の濡れ × 材質の濡れの見え方 ----

static const float SURFACE_WATER_SATURATION = 0.3f;     // 吸い込んだ分だけ上げる彩度の割合（濡れた布や土は色が濃く見える）
static const float SURFACE_PUDDLE_START = 0.5f;         // くぼみに水が溜まり始める濡れ（これより下は膜だけ）
static const float SURFACE_PUDDLE_CAVITY_GAIN = 2.5f;   // くぼみ（1 − 遮蔽）に掛ける倍率（遮蔽 0.6 で溜まりきる）
static const float SURFACE_PUDDLE_ROUGHNESS = 0.03f;    // 溜まった水の面の粗さ（ほぼ鏡）
static const float SURFACE_PUDDLE_DARKENING = 0.15f;    // 溜まった水の下の色を、さらに暗くする割合
static const float SURFACE_WATER_F0 = 0.02f;            // 水の膜の正面の反射率（Lit の濡れたつや）
static const float SURFACE_WATER_PI = 3.14159265f;      // 円周率（Lit の濡れたつやの正規化）
static const float SURFACE_WATER_MIN_ALPHA = 0.05f;     // Lit・Toon・MToon の濡れたつやの α の下限（指数はおよそ 800 まで）
static const float SURFACE_TOON_WATER_DARKENING = 0.5f; // Toon の暗さに掛ける割合（絵柄を壊さないよう、Pbr の半分。計画の問 H6）
static const float SURFACE_TOON_WATER_HIGHLIGHT = 0.8f; // Toon の濡れたつやの帯の明るさ（光の色に掛ける）
static const float SURFACE_TOON_WATER_BAND = 0.35f;     // Toon の濡れたつやの帯の境（正規化しない鏡面の値。これより明るい所が帯になる）

// 材質の濡れの見え方（MaterialCB の値。Material::GetWetnessResponse）
struct SurfaceWaterResponse
{
    float porosity;     // 吸い込み（0〜1）
    float wetRoughness; // 濡れ 1 のときの粗さの上限（0〜1）
    float puddle;       // くぼみの水の強さ（0〜1）
    float streak;       // 筋と水滴の強さ（0〜1。ComputeObjectStreakPatternPS が読む）
};

SurfaceWaterResponse LoadMaterialSurfaceWaterResponse()
{
    SurfaceWaterResponse response;
    response.porosity = g_wetPorosity;
    response.wetRoughness = g_wetRoughness;
    response.puddle = g_wetPuddle;
    response.streak = g_wetStreak;
    return response;
}

// 吸い込んだ分（soak）だけ、色を暗くして彩度を上げる（Pbr・Lit は線形の色、Toon は見た目の色に掛ける）
float3 ApplySurfaceWaterSoakPS(float3 color, float soak, float darkening)
{
    color *= 1.0f - darkening * soak;
    const float luminance = dot(color, float3(0.2126f, 0.7152f, 0.0722f));
    return max(lerp(luminance.xxx, color, 1.0f + SURFACE_WATER_SATURATION * soak), 0.0f);
}

// Pbr の表面の値に濡れ（0〜1）を掛ける: 暗さと彩度（濡れ × 吸い込み × (1 − 金属)）、つや（粗さを上限まで下げる）、くぼみの水（濡れが START を超えた分だけ、遮蔽の
// 暗い所の上を向く面に溜め、法線を幾何の法線へ寄せて、粗さをほぼ 0 にする）。濡れ 0 なら、値は変わらない
void ApplySurfaceWaterPS(inout float3 baseColor, inout float roughness, inout float3 normal, float3 geometricNormal, float metallic, float occlusion, float wetness,
                         SurfaceWaterResponse response)
{
    const float soak = wetness * response.porosity * (1.0f - metallic);
    baseColor = ApplySurfaceWaterSoakPS(baseColor, soak, SURFACE_WET_DARKENING);
    roughness = lerp(roughness, min(roughness, response.wetRoughness), wetness);
    const float cavity = saturate((1.0f - occlusion) * SURFACE_PUDDLE_CAVITY_GAIN);
    const float up = saturate(geometricNormal.y);
    const float puddle = response.puddle * saturate((wetness - SURFACE_PUDDLE_START) / (1.0f - SURFACE_PUDDLE_START)) * cavity * up;
    if (puddle > 0.0f)
    {
        baseColor *= 1.0f - SURFACE_PUDDLE_DARKENING * puddle;
        roughness = lerp(roughness, SURFACE_PUDDLE_ROUGHNESS, puddle);
        normal = normalize(lerp(normal, geometricNormal, puddle));
    }
}

// Lit・Toon・MToon の色に濡れ（0〜1）の暗さと彩度を掛ける（darkening は Lit なら SURFACE_WET_DARKENING、Toon と MToon なら × SURFACE_TOON_WATER_DARKENING）
float3 ApplySurfaceWaterColorPS(float3 color, float wetness, SurfaceWaterResponse response, float darkening)
{
    return ApplySurfaceWaterSoakPS(color, wetness * response.porosity, darkening);
}

// 濡れの粗さの上限から、鏡面の指数を作る（Blinn-Phong。GGX の α = 粗さ² に近い値。α の下限で、濡れの粗さ 0 の物の光る点が 1 画素より小さくならないようにする）
float ComputeSurfaceWaterSpecularPowerPS(float wetRoughness)
{
    const float alpha = max(wetRoughness * wetRoughness, SURFACE_WATER_MIN_ALPHA);
    return 2.0f / (alpha * alpha) - 2.0f;
}

// Lit の濡れたつや: 水の膜の反射（正規化した Blinn-Phong × 水の反射率 × N·L）。光の色と影は呼ぶ側が掛ける。濡れ 0 なら 0
float ComputeLitWaterHighlightPS(float3 normal, float3 toEye, float3 toLight, float wetness, SurfaceWaterResponse response)
{
    const float power = ComputeSurfaceWaterSpecularPowerPS(response.wetRoughness);
    const float normalDotHalf = saturate(dot(normal, normalize(toEye + toLight)));
    const float normalDotLight = saturate(dot(normal, toLight));
    return wetness * SURFACE_WATER_F0 * (power + 8.0f) / (8.0f * SURFACE_WATER_PI) * pow(normalDotHalf, power) * normalDotLight;
}

// Toon と MToon の濡れたつや: 鋭い帯（鏡面の値が境を超えた所を、画面の上の 1 画素の幅でなめらかに切る）。光の色と影は呼ぶ側が掛ける。濡れ 0 なら 0
float ComputeToonWaterHighlightPS(float3 normal, float3 toEye, float3 toLight, float wetness, SurfaceWaterResponse response)
{
    const float power = ComputeSurfaceWaterSpecularPowerPS(response.wetRoughness);
    const float specular = pow(saturate(dot(normal, normalize(toEye + toLight))), power);
    const float width = max(fwidth(specular), 1.0e-4f);
    const float band = smoothstep(SURFACE_TOON_WATER_BAND - width, SURFACE_TOON_WATER_BAND + width, specular);
    return wetness * SURFACE_TOON_WATER_HIGHLIGHT * band * step(0.0f, dot(normal, toLight));
}

// ---- 筋と水滴の模様（濡れの仕組みの wt3） ----
// 模様は休みの姿勢のモデルの空間の位置（物の大きさを掛けた m。頂点のシェーダーの RestPosition）で作るので、体が動いても肌から滑らない。下の向き（FlowDown）は、
// 流れの計算が頂点ごとに書く「今の姿勢の下を休みの姿勢の空間へ戻し、面に写した向き」（長さは面に沿う割合）。法線は、休みの姿勢の面の 2 つの向き（下と横）へ
// 少しずらした所の模様の高さの差で曲げる（ワールドの面の下と横の向きは、同じ回転で休みの姿勢の下と横に重なる。画面の微分を使わないので、2×2 の画素の塊にならない）。
// どの値も自分で決めた値。

static const float SURFACE_STREAK_ACROSS_FREQUENCY = 40.0f; // 筋の横の細かさ（1 m あたりの格子の数）
static const float SURFACE_STREAK_ALONG_FREQUENCY = 4.0f;   // 筋の縦の細かさ（小さいほど長い筋）
static const float SURFACE_STREAK_SHARPNESS = 6.0f;         // 筋の細さ（峰に掛ける指数）
static const float SURFACE_STREAK_WATER = 0.6f;             // 筋の峰が頂点の水に足す水
static const float SURFACE_STREAK_WATER_START = 0.05f;      // 筋が出始める頂点の水
static const float SURFACE_STREAK_WATER_FULL = 0.5f;        // 筋が出きる頂点の水
static const float SURFACE_BEAD_FREQUENCY = 25.0f;          // 水滴の格子の数（1 m あたり。格子 1 つに水滴は 1 つまで）
static const float SURFACE_BEAD_DENSITY = 0.35f;            // 格子に水滴がある割合
static const float SURFACE_BEAD_MIN_RADIUS = 0.1f;          // 水滴の半径の下限（格子の大きさを 1 とした値）
static const float SURFACE_BEAD_MAX_RADIUS = 0.22f;         // 水滴の半径の上限（中心のずれ 0.2 と足して、格子の半分 0.5 に収まる）
static const float SURFACE_BEAD_SPEED = 0.03f;              // 水滴が下へ動く速さ（m/秒）
static const float SURFACE_BEAD_TIME_PERIOD = 600.0f;       // 時間を回す周期（秒。大きな時間で位置の精度が落ちないように。回る瞬間に水滴が飛ぶ）
static const float SURFACE_BEAD_WATER_START = 0.1f;         // 水滴が出始める頂点の水
static const float SURFACE_BEAD_WATER_FULL = 0.45f;         // 水滴が出きる頂点の水
static const float SURFACE_STREAK_HEIGHT = 0.3f;            // 筋の高さ（水滴の高さ 1 に対して）
static const float SURFACE_STREAK_BUMP = 0.003f;            // 模様の高さ 1 のワールドの高さ（m。法線を曲げる強さ）
static const float SURFACE_STREAK_BUMP_STEP = 0.001f;       // 法線を求めるときに、高さを比べるずらしの長さ（m）
static const float SURFACE_STREAK_FADE_PIXELS = 2.0f;       // 格子の 1 つが、これより少ない画素になる遠さで模様を消す（細かすぎてちらつくため）

// 筋と水滴の模様の値
struct SurfaceStreakPattern
{
    float water;   // 模様を足した水（0〜1。頂点の水に、筋と水滴の水を足した物。物の濡れと、大きい方で合わせる）
    float3 normal; // 模様で曲げた法線（模様が無い所は、渡した法線のまま）
};

// 格子の番号の 0〜1 の乱数（WetnessFlowCommon.hlsli の鍵と同じ混ぜ方）
float HashSurfaceStreakCell(int3 cell, uint seed)
{
    uint hash = (uint)cell.x * 73856093u ^ (uint)cell.y * 19349663u ^ (uint)cell.z * 83492791u ^ seed * 2654435761u;
    hash ^= hash >> 13;
    hash *= 0x5bd1e995u;
    hash ^= hash >> 15;
    return (float)(hash & 0x00FFFFFFu) / 16777215.0f;
}

// 3 次元の値のノイズ（0〜1。格子の角の乱数を、なめらかな重みで混ぜる）
float SampleSurfaceStreakNoise(float3 position, uint seed)
{
    const int3 cell = (int3)floor(position);
    float3 t = frac(position);
    t = t * t * (3.0f - 2.0f * t);
    const float x00 = lerp(HashSurfaceStreakCell(cell, seed), HashSurfaceStreakCell(cell + int3(1, 0, 0), seed), t.x);
    const float x10 = lerp(HashSurfaceStreakCell(cell + int3(0, 1, 0), seed), HashSurfaceStreakCell(cell + int3(1, 1, 0), seed), t.x);
    const float x01 = lerp(HashSurfaceStreakCell(cell + int3(0, 0, 1), seed), HashSurfaceStreakCell(cell + int3(1, 0, 1), seed), t.x);
    const float x11 = lerp(HashSurfaceStreakCell(cell + int3(0, 1, 1), seed), HashSurfaceStreakCell(cell + int3(1, 1, 1), seed), t.x);
    return lerp(lerp(x00, x10, t.y), lerp(x01, x11, t.y), t.z);
}

// 1 点の筋と水滴（x は筋の水、y は水滴の水、z は高さ）。down は休みの姿勢の下の向き（長さ 1）、travel は水滴が下へ動いた長さ（m）。
// streakScale と beadScale は、頂点の水と遠さで決めた筋と水滴の出る割合
float3 SampleSurfaceStreaksAt(float3 restPosition, float3 down, float travel, float streakScale, float beadScale)
{
    // 筋: 下の向きに引き伸ばしたノイズの峰（細い線）を、もう 1 つの粗いノイズで途切れさせる
    const float along = dot(restPosition, down);
    const float3 across = restPosition - down * along;
    const float streakNoise = SampleSurfaceStreakNoise(across * SURFACE_STREAK_ACROSS_FREQUENCY + down * (along * SURFACE_STREAK_ALONG_FREQUENCY), 1u);
    const float ridge = pow(saturate(1.0f - abs(2.0f * streakNoise - 1.0f)), SURFACE_STREAK_SHARPNESS);
    const float breakup =
        smoothstep(0.35f, 0.65f, SampleSurfaceStreakNoise(across * (SURFACE_STREAK_ACROSS_FREQUENCY * 0.25f) + down * (along * SURFACE_STREAK_ALONG_FREQUENCY * 2.0f), 2u));
    const float streak = ridge * breakup * streakScale;
    // 水滴: 下へ動かした格子に、1 つまでの丸い粒（格子の中で中心と半径を乱数で決める。休みの姿勢の空間の球と面が交わる円）
    const float3 beadPosition = (restPosition - down * travel) * SURFACE_BEAD_FREQUENCY;
    const int3 beadCell = (int3)floor(beadPosition);
    const float3 beadCenter = (float3(HashSurfaceStreakCell(beadCell, 4u), HashSurfaceStreakCell(beadCell, 5u), HashSurfaceStreakCell(beadCell, 6u)) - 0.5f) * 0.4f;
    const float beadRadius = lerp(SURFACE_BEAD_MIN_RADIUS, SURFACE_BEAD_MAX_RADIUS, HashSurfaceStreakCell(beadCell, 7u));
    const float beadDistance = length(frac(beadPosition) - 0.5f - beadCenter) / beadRadius;
    const float beadExists = HashSurfaceStreakCell(beadCell, 3u) < SURFACE_BEAD_DENSITY ? 1.0f : 0.0f;
    const float beadDome = saturate(1.0f - beadDistance * beadDistance) * beadExists * beadScale;
    return float3(streak, smoothstep(0.0f, 0.3f, beadDome), streak * SURFACE_STREAK_HEIGHT + sqrt(beadDome));
}

// 筋と水滴の模様を作る（restPosition・restNormal・flowDown は頂点のシェーダーの RestPosition・RestNormal・FlowDown、vertexWater は頂点の水、strength は材質の筋の
// 強さ、normal は今のワールドの法線）。遠さに画面の微分を使うので、呼ぶのは描く物ごとに同じ値の分かれ道の中まで
SurfaceStreakPattern ComputeSurfaceStreakPatternPS(float3 restPosition, float3 restNormal, float3 flowDown, float vertexWater, float strength, float3 normal)
{
    // 遠くで細かすぎる模様を消す（1 画素の休みの姿勢の長さ × 格子の細かさ。休みの姿勢の位置は三角形の上で 1 次式なので、微分は三角形ごとになめらか。
    // 画素ごとに分かれる道より前に求める）
    const float footprint = length(fwidth(restPosition));
    SurfaceStreakPattern pattern;
    pattern.water = vertexWater;
    pattern.normal = normal;
    // 下の向き（長さは面に沿う割合。真上と真下を向く所は 0 に近く、筋が出ない）
    const float alignment = length(flowDown);
    const float restNormalLength = length(restNormal);
    if (alignment < 1.0e-4f || restNormalLength < 1.0e-6f)
    {
        return pattern;
    }
    const float3 down = flowDown / alignment;
    const float streakScale = saturate(1.0f - footprint * SURFACE_STREAK_ACROSS_FREQUENCY * SURFACE_STREAK_FADE_PIXELS) * saturate(alignment * 2.0f) *
                              smoothstep(SURFACE_STREAK_WATER_START, SURFACE_STREAK_WATER_FULL, vertexWater);
    const float beadScale = saturate(1.0f - footprint * SURFACE_BEAD_FREQUENCY * SURFACE_STREAK_FADE_PIXELS) *
                            smoothstep(SURFACE_BEAD_WATER_START, SURFACE_BEAD_WATER_FULL, vertexWater);
    if (streakScale <= 0.0f && beadScale <= 0.0f)
    {
        return pattern;
    }
    const float travel = fmod(g_time, SURFACE_BEAD_TIME_PERIOD) * SURFACE_BEAD_SPEED;
    // 休みの姿勢の面の下と横の向き、それに重なるワールドの面の下と横の向き（ワールドの下を面に写した向き。法線の回りの向きは、回転で変わらない）
    const float3 side = normalize(cross(restNormal / restNormalLength, down));
    const float3 worldDown = float3(0.0f, -1.0f, 0.0f) - normal * -normal.y;
    const float worldDownLength = length(worldDown);
    if (worldDownLength < 1.0e-4f)
    {
        return pattern;
    }
    const float3 worldAlong = worldDown / worldDownLength;
    const float3 worldSide = cross(normal, worldAlong);
    // 3 か所の模様（その点、下へずらした点、横へずらした点）の高さの差で、法線を曲げる
    const float3 center = SampleSurfaceStreaksAt(restPosition, down, travel, streakScale, beadScale);
    const float alongHeight = SampleSurfaceStreaksAt(restPosition + down * SURFACE_STREAK_BUMP_STEP, down, travel, streakScale, beadScale).z;
    const float sideHeight = SampleSurfaceStreaksAt(restPosition + side * SURFACE_STREAK_BUMP_STEP, down, travel, streakScale, beadScale).z;
    const float bumpScale = strength * SURFACE_STREAK_BUMP / SURFACE_STREAK_BUMP_STEP;
    const float3 gradient = worldAlong * ((alongHeight - center.z) * bumpScale) + worldSide * ((sideHeight - center.z) * bumpScale);
    pattern.normal = normalize(normal - gradient);
    pattern.water = saturate(vertexWater + strength * max(center.x * SURFACE_STREAK_WATER, center.y));
    return pattern;
}

// 描く物の筋と水滴の模様（物の表に流れの下の向きのバッファがあり、材質の筋の強さが 0 より大きい物だけ。ほかは頂点の水のままで、法線はそのまま）。
// 分かれ道の条件は描く物ごとに同じ値なので、中で画面の微分（遠さの fwidth）を使える
SurfaceStreakPattern ComputeObjectStreakPatternPS(float3 restPosition, float3 restNormal, float3 flowDown, float vertexWater, float3 normal)
{
    SurfaceStreakPattern pattern;
    pattern.water = vertexWater;
    pattern.normal = normal;
    [branch]
    if (LoadObjectFlowDownIndex() != 0u && g_wetStreak > 0.0f)
    {
        pattern = ComputeSurfaceStreakPatternPS(restPosition, restNormal, flowDown, vertexWater, g_wetStreak, normal);
    }
    return pattern;
}

#endif // ENGINE_SURFACE_WETNESS_HLSLI
