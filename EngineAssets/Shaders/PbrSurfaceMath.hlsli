// Pbr の表面の式のうち、テクスチャも cbuffer も画面の導関数も読まない部分（PbrPixel.hlsli と、パストレース（PathTraceCS.hlsl。Debug の「表示」の描き方。PT1）が共有する。
// 式を 1 か所にして、片方だけ直す食い違いを起こさないため。9e2n の続きの岩 R2 の式を、パストレースの PT1 でここへ移した。式と値は移す前と同じ）。
// 入っている物: 接空間の法線を、位置と UV の導関数（画素シェーダーは画面の ddx・ddy、パストレースは三角形の辺）から作った接ベクトルでワールドに戻す式、
// 三平面の重みと UV、苔の覆い（値のノイズ）、下を濡らす量。PT2 で、光の式の GGX の分布・Smith の見え方・Schlick のフレネルと、その定数も移した（式と値は移す前と同じ）。
#ifndef ENGINE_PBR_SURFACE_MATH_HLSLI
#define ENGINE_PBR_SURFACE_MATH_HLSLI

// UV の画面での導関数の 2 つの向きのなす角の sin が、これより 0 に近ければ（UV の三角形がほぼ潰れた所）、法線マップを使わない（真横に近い面は、
// 面からの角が 0.003 度ほどの内でなければ、ここに当たらない。1 つの三角形の上では位置が UV の 1 次式なので、斜めの面でも連立は解ける）
static const float PBR_MIN_UV_DERIVATIVE_SINE = 1e-4f;

// 接空間の法線（tangentNormal）を、位置と UV の 2 つの向きの差（positionDx と texCoordDx、positionDy と texCoordDy。画素シェーダーは画面の導関数、パストレースは
// 三角形の 2 本の辺）から作った接ベクトルでワールドに戻す（ApplyTangentNormalPS の本体。PbrPixel.hlsli の注を見る）。normal は長さ 1 の法線（表の面の向き）
float3 ApplyTangentFrame(float3 normal, float3 positionDx, float3 positionDy, float2 texCoordDx, float2 texCoordDy, float3 tangentNormal)
{
    const float determinant = texCoordDx.x * texCoordDy.y - texCoordDx.y * texCoordDy.x;
    float3 result = normal;
    // 行列式 = 2 つの導関数の長さの積 × なす角の sin（長さによらずに、潰れているかを見る。2 つとも 0 なら、0 > 0 で使わない）
    if (abs(determinant) > PBR_MIN_UV_DERIVATIVE_SINE * sqrt(dot(texCoordDx, texCoordDx) * dot(texCoordDy, texCoordDy)))
    {
        // ∂P/∂u と ∂P/∂v の向き（行列式で割る代わりに、行列式の符号を掛ける。長さは後で 1 にするので要らない）
        const float determinantSign = determinant < 0.0f ? -1.0f : 1.0f;
        const float3 positionDu = (positionDx * texCoordDy.y - positionDy * texCoordDx.y) * determinantSign;
        const float3 positionDv = (positionDy * texCoordDx.x - positionDx * texCoordDy.x) * determinantSign;
        const float3 tangentRaw = positionDu - normal * dot(normal, positionDu);
        const float tangentLengthSq = dot(tangentRaw, tangentRaw);
        if (tangentLengthSq > 0.0f)
        {
            const float3 tangent = tangentRaw * rsqrt(tangentLengthSq);
            const float3 normalCrossTangent = cross(normal, tangent);
            const float3 bitangent = dot(normalCrossTangent, positionDv) > 0.0f ? -normalCrossTangent : normalCrossTangent;
            result = normalize(tangent * tangentNormal.x + bitangent * tangentNormal.y + normal * tangentNormal.z);
        }
    }
    return result;
}

// 三平面の重みの指数（自分で決めた値。地形の TERRAIN_TRIPLANAR_SHARPNESS と同じ。大きいほど、面の向きに近い 1 つの貼り方だけが効く）
static const float PBR_TRIPLANAR_SHARPNESS = 4.0f;
// 苔の絵を、三平面でない Material に貼るときの絵 1 枚ぶんの大きさ（m）
static const float PBR_MOSS_DEFAULT_TILE_SIZE = 1.0f;
// 苔の所で、法線を幾何の法線へ寄せる割合（苔が下の凹凸を埋める。自分で決めた値）
static const float PBR_MOSS_SMOOTHING = 0.5f;

// 三平面の重み（x = zy に貼る分、y = xz に貼る分、z = xy に貼る分。和は 1）。normal は長さ 1 の幾何の法線
float3 ComputeTriplanarWeightsPS(float3 normal)
{
    float3 weights = pow(abs(normal), PBR_TRIPLANAR_SHARPNESS);
    return weights / (weights.x + weights.y + weights.z);
}

// 三平面の 3 つの貼り方の UV（地形の三平面と同じ向き: x の面は (z, −y)、y の面は (x, z)、z の面は (x, −y)）
void MakeTriplanarUvsPS(float3 position, float scale, out float2 uvX, out float2 uvY, out float2 uvZ)
{
    uvX = float2(position.z, -position.y) * scale;
    uvY = position.xz * scale;
    uvZ = float2(position.x, -position.y) * scale;
}

// 苔のむらの格子の点の値（−1〜1。C++ の ProceduralRandom と同じ PCG の混ぜ。決まった並びで、どの GPU でも同じ値）
uint HashPcgPS(uint value)
{
    const uint state = value * 747796405u + 2891336453u;
    const uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float LatticeNoiseValuePS(int3 cell)
{
    const uint hash = HashPcgPS(asuint(cell.z) + HashPcgPS(asuint(cell.y) + HashPcgPS(asuint(cell.x))));
    return (float)(hash >> 8u) * (2.0f / 16777216.0f) - 1.0f;
}

// 値のノイズ（−1〜1。格子の間隔 1。5 次の滑らかな補間）
float SampleValueNoisePS(float3 position)
{
    const float3 cellFloor = floor(position);
    const int3 cell = (int3)cellFloor;
    const float3 t = position - cellFloor;
    const float3 fade = t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
    const float x00 = lerp(LatticeNoiseValuePS(cell), LatticeNoiseValuePS(cell + int3(1, 0, 0)), fade.x);
    const float x10 = lerp(LatticeNoiseValuePS(cell + int3(0, 1, 0)), LatticeNoiseValuePS(cell + int3(1, 1, 0)), fade.x);
    const float x01 = lerp(LatticeNoiseValuePS(cell + int3(0, 0, 1)), LatticeNoiseValuePS(cell + int3(1, 0, 1)), fade.x);
    const float x11 = lerp(LatticeNoiseValuePS(cell + int3(0, 1, 1)), LatticeNoiseValuePS(cell + int3(1, 1, 1)), fade.x);
    return lerp(lerp(x00, x10, fade.y), lerp(x01, x11, fade.y), fade.z);
}

// 苔の覆い（0〜1。上向きの度合い up（−1〜1）を始めと全部の境で 0〜1 にし、大小 2 回重ねた値のノイズ（−1〜1）を 0〜1 の島にして、強さの割合だけ掛け、量を掛ける）
float ComputeMossCoverage(float up, float3 worldPosition, float upStart, float upFull, float noiseScale, float noiseStrength, float amount)
{
    float coverage = smoothstep(upStart, upFull, up);
    const float3 noisePosition = worldPosition / noiseScale;
    const float noise = (SampleValueNoisePS(noisePosition) * 2.0f + SampleValueNoisePS(noisePosition * 2.0f + 17.0f)) / 3.0f;
    coverage *= lerp(1.0f, saturate(0.5f + noise * 1.5f), noiseStrength);
    coverage *= amount;
    return coverage;
}

// 下を濡らす量（0〜1。濡れる高さ wetBelowY より下は 1、上へ帯の幅 wetFade で 0）
float ComputeWetBelowAmount(float worldY, float wetBelowY, float wetFade)
{
    return saturate((wetBelowY + wetFade - worldY) / wetFade);
}

static const float PBR_PI = 3.14159265f;
// 粗さの下限（自分で決めた値。鏡面の山が細くなりすぎて、点の光の映り込みが消えたりちらついたりしないように）
static const float PBR_MIN_ROUGHNESS = 0.05f;
// 金属でない物の正面の反射率（glTF の仕様の値）
static const float PBR_DIELECTRIC_F0 = 0.04f;
// 法線と視線の内積の下限（視線にほぼ平行な面で、Smith の項と環境の鏡面が 0 や負の値にならないように）
static const float PBR_MIN_NORMAL_DOT_VIEW = 1e-4f;
// Smith の見え方の項の分母の下限（滑らかな面を斜めから見たときに、値を抑える上限として効く。0 で割らないのも兼ねる）
static const float PBR_MIN_VISIBILITY_DENOMINATOR = 1e-5f;

// GGX の法線の分布（alpha は粗さの 2 乗）
float ComputeGgxDistributionPS(float normalDotHalf, float alpha)
{
    const float alphaSq = alpha * alpha;
    const float denominator = normalDotHalf * normalDotHalf * (alphaSq - 1.0f) + 1.0f;
    return alphaSq / (PBR_PI * denominator * denominator);
}

// Smith の見え方の項（高さの相関のある形。鏡面の式の 1 / (4 N·L N·V) を含む）
float ComputeSmithVisibilityPS(float normalDotLight, float normalDotView, float alpha)
{
    const float alphaSq = alpha * alpha;
    const float lightTerm = normalDotView * sqrt(normalDotLight * normalDotLight * (1.0f - alphaSq) + alphaSq);
    const float viewTerm = normalDotLight * sqrt(normalDotView * normalDotView * (1.0f - alphaSq) + alphaSq);
    return 0.5f / max(lightTerm + viewTerm, PBR_MIN_VISIBILITY_DENOMINATOR);
}

// Schlick のフレネル
float3 ComputeFresnelPS(float3 f0, float viewDotHalf)
{
    const float oneMinus = 1.0f - viewDotHalf;
    const float oneMinusSq = oneMinus * oneMinus;
    return f0 + (1.0f - f0) * (oneMinusSq * oneMinusSq * oneMinus);
}

// 光 1 つの鏡面に掛ける Schlick のフレネル（斜めの上限を、粗い面ほど下げる。上限 = max(1 − 粗さ, f0)。環境の鏡面の ComputeEnvironmentReflectancePS と同じ抑え）。
// 粗い面（草地など）が、光に向かって浅い角度で見たときに、鏡のように白く光らないようにする（2026-12-11）。粗さ 0 なら ComputeFresnelPS と同じ
float3 ComputeRoughFresnelPS(float3 f0, float viewDotHalf, float roughness)
{
    const float oneMinus = 1.0f - viewDotHalf;
    const float oneMinusSq = oneMinus * oneMinus;
    const float3 grazing = max((1.0f - roughness).xxx, f0);
    return f0 + (grazing - f0) * (oneMinusSq * oneMinusSq * oneMinus);
}

#endif // ENGINE_PBR_SURFACE_MATH_HLSLI
