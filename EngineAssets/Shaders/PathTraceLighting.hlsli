// パストレース（Debug の「表示」の描き方。PT2〜）の直接光: 太陽（平行光源）と、光の表の全部の点とスポット（視点で絞らない。PathTracePass が作る）を回し、
// 光ごとに BSDF を評価して、影のレイ 1 本で遮りを見る（次イベント推定の、全部の光を回す簡単な形。「光だけ（影なし）」の出す物が使う）。PathTraceCS.hlsl だけが include する。
// - 絵の経路の点とスポット（PT4。計画の問 T31）: 全部を回さず、別名の表（PathTracePass が作る。光の力の見積もりの比）から候補を
//   PATH_TRACE_LIGHT_CANDIDATE_COUNT 個引き、この点での寄与の見積もり（影なしの BSDF × 光の輝度）の比で 1 つに絞って、影のレイを 1 本飛ばす
//   （候補から選び直す重点（RIS）。重みは 寄与 ÷ 選ばれる確率 の平均を掛けるので、偏りは無い）。太陽は今のまま毎回 1 本（角度 0 のデルタなので MIS は無い）。
// - 光の単位（計画の問 T17）: BSDF は物理の形（拡散 ρ/π、鏡面 D·Vis·F。Vis は 1 / (4 N·L N·V) を含む Smith）。光の値は照度（光の表と太陽の色は、
//   ラスターの値 × π。PathTracePass が掛ける）。ラスターの ShadePbrLightPS（1/π を光の側に入れ、鏡面に π を掛ける形）と、同じ値になる。
// - BSDF の形（計画の問 T18）: ラスターと同じ式（GGX・高さの相関のある Smith・Schlick。PbrSurfaceMath.hlsli）。拡散に 1 − F を掛けない。粗さは PBR_MIN_ROUGHNESS
//   で収める。Lit・Toon・Game・地形（Diffuse の形）は拡散だけ（ラスターと同じ形では法線を裏返さない
//   （ラスターの Lit と同じ）。エネルギーの表の形では、裏の面に当たったら裏返す）。PT3 の絵の経路は、エネルギーの表の形
//   （MakePathTraceEnergyBsdf）と、向きの選び（SamplePathTraceBsdf）を使う。
// - 影（計画の問 T20）: 光ごとに 1 本。当たるのは影を落とす物だけ（ラスターのレイの影（Shadow.hlsli）と同じマスク。影を落とさない印の物（中に光を置いた
//   灯りの笠など）は遮らない）。候補の loop はカメラのレイと同じ（切り抜きと片面の裏は通す）。透明の物は TLAS の不透明の列に無いので、PT7 まで影を落とさない。
//   太陽は角度 0（硬い影）。
// - 光の記録は ShaderConstants.h の PunctualLightRecord（PunctualLightMath.hlsli の PUNCTUAL_LIGHT_STRIDE と PunctualLight と同じ並び）。
#ifndef ENGINE_PATH_TRACE_LIGHTING_HLSLI
#define ENGINE_PATH_TRACE_LIGHTING_HLSLI

#include "PathTraceScene.hlsli"
#include "PunctualLightMath.hlsli"

// 影のレイが当たるインスタンスのマスク（影を落とす物。Common.hlsli の RAYTRACING_INSTANCE_MASK_SHADOW と同じ値）
static const uint PATH_TRACE_SHADOW_INSTANCE_MASK = 0x01;
// 影のレイの始点を面から離す量（位置の成分の大きさに掛ける割合と、足す長さ（m）。自分で決めた値。float の位置の誤差より十分大きく、接する物の影を消さない程度に小さい）
static const float PATH_TRACE_SHADOW_RELATIVE_OFFSET = 1e-5f;
static const float PATH_TRACE_SHADOW_ABSOLUTE_OFFSET = 1e-4f;

// エネルギーの表（C++ の PathTraceEnergyTable。リングの g_ptEnergyTableOffset から、float2 (A, B) の [粗さ][N·V] の 32 × 32 の格子と、粗さごとの平均の 32。PT3）
static const uint PATH_TRACE_ENERGY_SIZE = 32;
static const uint PATH_TRACE_ENERGY_AVERAGE_OFFSET = PATH_TRACE_ENERGY_SIZE * PATH_TRACE_ENERGY_SIZE * 8;

// 格子の 1 点の (A, B)
float2 LoadPathTraceEnergy(uint byteOffset)
{
    const ByteAddressBuffer ring = ResourceDescriptorHeap[g_ptUploadRingIndex];
    return asfloat(ring.Load2(g_ptEnergyTableOffset + byteOffset));
}

// N·V の格子の座標（画素の真ん中が (i + 0.5) / 32。端の外は端の値）
float PathTraceEnergyCoordinate(float value)
{
    return clamp(value * PATH_TRACE_ENERGY_SIZE - 0.5f, 0.0f, PATH_TRACE_ENERGY_SIZE - 1.0f);
}

// 粗さの格子の座標（下限 0.05 と 1 の両端を含む等間隔。0.05 + j × 0.95 / 31）
float PathTraceEnergyRoughnessCoordinate(float roughness)
{
    return saturate((roughness - PBR_MIN_ROUGHNESS) / (1.0f - PBR_MIN_ROUGHNESS)) * (PATH_TRACE_ENERGY_SIZE - 1.0f);
}

// 方向アルベドの (A, B)（E = F0 × A + B。normalDotView と roughness（下限で収めた後）で 4 点を補間する）
float2 SamplePathTraceEnergy(float normalDotView, float roughness)
{
    const float x = PathTraceEnergyCoordinate(normalDotView);
    const float y = PathTraceEnergyRoughnessCoordinate(roughness);
    const uint x0 = (uint)x;
    const uint y0 = (uint)y;
    const uint x1 = min(x0 + 1u, PATH_TRACE_ENERGY_SIZE - 1u);
    const uint y1 = min(y0 + 1u, PATH_TRACE_ENERGY_SIZE - 1u);
    const float fx = x - x0;
    const float fy = y - y0;
    const float2 row0 = lerp(LoadPathTraceEnergy((y0 * PATH_TRACE_ENERGY_SIZE + x0) * 8u), LoadPathTraceEnergy((y0 * PATH_TRACE_ENERGY_SIZE + x1) * 8u), fx);
    const float2 row1 = lerp(LoadPathTraceEnergy((y1 * PATH_TRACE_ENERGY_SIZE + x0) * 8u), LoadPathTraceEnergy((y1 * PATH_TRACE_ENERGY_SIZE + x1) * 8u), fx);
    return lerp(row0, row1, fy);
}

// 粗さごとの平均の (A, B)
float2 SamplePathTraceEnergyAverage(float roughness)
{
    const float y = PathTraceEnergyRoughnessCoordinate(roughness);
    const uint y0 = (uint)y;
    const uint y1 = min(y0 + 1u, PATH_TRACE_ENERGY_SIZE - 1u);
    return lerp(LoadPathTraceEnergy(PATH_TRACE_ENERGY_AVERAGE_OFFSET + y0 * 8u), LoadPathTraceEnergy(PATH_TRACE_ENERGY_AVERAGE_OFFSET + y1 * 8u), y - y0);
}

// 1 つの当たりの点の BSDF の値（光を当てる前に 1 回作る）。2 つの形がある:
// - ラスターと同じ形（MakePathTraceBsdf。PT2 の「光だけ（影なし）」。単位の確かめ用）: 拡散 ρ/π、鏡面 D·Vis·F、拡散に 1 − F を掛けない。
// - エネルギーの表の形（MakePathTraceEnergyBsdf。PT3 の絵の経路。計画の問 5 の A と T25）: 金属の側は鏡面に 1 + F0(1 − E)/E を金属の割合だけ掛け（多重散乱）、
//   金属でない側の拡散は ρ(1 − E(V, 0.04))(1 − E(L, 0.04)) / (π(1 − E_avg(0.04)))。白い炉の試験で、全部の光が返る。
// Lit・Toon・Game・地形（Diffuse の形）は、どちらも拡散 ρ/π だけ。
struct PathTraceBsdf
{
    float3 normal;            // 光を当てる法線（長さ 1）
    float3 diffuseColor;      // 拡散の色（Pbr は 基本色 × (1 − 金属)。Diffuse の形は基本色）
    float3 f0;                // 正面の反射率（Pbr だけ）
    float alpha;              // 粗さの 2 乗（下限で収めた後）
    float roughness;          // 粗さ（下限で収めた後。表を引く）
    bool hasSpecular;         // 鏡面があるか（Pbr だけ）
    bool usesEnergyTable;     // エネルギーの表の形か
    float3 specularScale;     // 鏡面に掛ける多重散乱の倍率（表の形だけ。ほかは 1）
    float diffuseViewScale;   // 拡散に掛ける (1 − E(V, 0.04)) / (1 − E_avg(0.04))（表の形の Pbr だけ。ほかは 1）
};

// 表面の値から、ラスターと同じ形の BSDF を作る（baseColor は光を当てる色。光だけの出す物は灰色 0.5 を渡す。ラスターの ShadePbrSurfacePS と同じ式）
PathTraceBsdf MakePathTraceBsdf(PathTraceSurface surface, float3 baseColor)
{
    PathTraceBsdf bsdf;
    bsdf.normal = surface.normal;
    bsdf.hasSpecular = surface.isPbr;
    bsdf.usesEnergyTable = false;
    bsdf.roughness = clamp(surface.roughness, PBR_MIN_ROUGHNESS, 1.0f);
    bsdf.alpha = bsdf.roughness * bsdf.roughness;
    bsdf.diffuseColor = surface.isPbr ? baseColor * (1.0f - surface.metallic) : baseColor;
    bsdf.f0 = lerp(PBR_DIELECTRIC_F0.xxx, baseColor, surface.metallic);
    bsdf.specularScale = 1.0f;
    bsdf.diffuseViewScale = 1.0f;
    return bsdf;
}

// 表面の値から、エネルギーの表の形の BSDF を作る（絵の経路。toEye は目への向き）。Diffuse の形の物は、裏の面に当たったら（両面の物を裏から見たとき。積分球の
// 内側など）法線を裏返す（Pbr は MakePathTraceSurface が裏返してある。補間した法線と視線の内積では決めない（輪郭の近くの表の面で裏返ってしまうため））
PathTraceBsdf MakePathTraceEnergyBsdf(PathTraceSurface surface, float3 toEye)
{
    PathTraceBsdf bsdf = MakePathTraceBsdf(surface, surface.baseColor);
    bsdf.usesEnergyTable = true;
    if (!surface.isPbr && !surface.isFrontFace)
    {
        bsdf.normal = -bsdf.normal;
    }
    if (surface.isPbr)
    {
        const float normalDotView = max(dot(bsdf.normal, toEye), PBR_MIN_NORMAL_DOT_VIEW);
        const float2 energy = SamplePathTraceEnergy(normalDotView, bsdf.roughness);
        // 金属の側の多重散乱（E は F0 = 1 の方向アルベド A + B）。鏡面は混ぜた F0（lerp(0.04, 基本色, 金属)）の 1 つの山なので、金属の側の分
        // 金属 × E(基本色) × 基本色 (1 − E)/E を、山全体のアルベド E(混ぜた F0) で割って足す（金属が 0 と 1 の間の物も、白い炉で全部の光が返る）
        const float singleScatter = max(energy.x + energy.y, 1e-4f);
        const float3 metalAlbedo = surface.baseColor * energy.x + energy.y;
        const float3 mixedAlbedo = max(bsdf.f0 * energy.x + energy.y, 1e-4f);
        bsdf.specularScale = 1.0f + surface.metallic * surface.baseColor * ((1.0f - singleScatter) / singleScatter) * metalAlbedo / mixedAlbedo;
        // 金属でない側の拡散の、目の向きの分
        const float dielectricView = PBR_DIELECTRIC_F0 * energy.x + energy.y;
        const float2 average = SamplePathTraceEnergyAverage(bsdf.roughness);
        const float dielectricAverage = PBR_DIELECTRIC_F0 * average.x + average.y;
        bsdf.diffuseViewScale = (1.0f - dielectricView) / max(1.0f - dielectricAverage, 1e-4f);
    }
    return bsdf;
}

// BSDF × cos（光への向き toLight と目への向き toEye。どちらも長さ 1）。光が面の裏なら 0
float3 EvaluatePathTraceBsdf(PathTraceBsdf bsdf, float3 toEye, float3 toLight)
{
    float3 result = 0.0f;
    const float3 normal = bsdf.normal;
    const float normalDotLight = saturate(dot(normal, toLight));
    if (normalDotLight > 0.0f)
    {
        float3 value = bsdf.diffuseColor * (1.0f / PBR_PI);
        if (bsdf.hasSpecular)
        {
            const float3 halfVector = normalize(toLight + toEye);
            const float normalDotView = max(dot(normal, toEye), PBR_MIN_NORMAL_DOT_VIEW);
            const float normalDotHalf = saturate(dot(normal, halfVector));
            const float viewDotHalf = saturate(dot(toEye, halfVector));
            if (bsdf.usesEnergyTable)
            {
                const float2 lightEnergy = SamplePathTraceEnergy(normalDotLight, bsdf.roughness);
                value *= bsdf.diffuseViewScale * (1.0f - (PBR_DIELECTRIC_F0 * lightEnergy.x + lightEnergy.y));
            }
            value += ComputeRoughFresnelPS(bsdf.f0, viewDotHalf, bsdf.roughness) * (ComputeGgxDistributionPS(normalDotHalf, bsdf.alpha) * ComputeSmithVisibilityPS(normalDotLight, normalDotView, bsdf.alpha)) *
                bsdf.specularScale;
        }
        result = value * normalDotLight;
    }
    return result;
}

// 光の向きの選び（絵の経路の BSDF のサンプル。PT3。計画の問 T26）: 拡散は余弦、鏡面は GGX の見える法線の分布（VNDF）。どちらを引くかはフレネルの見積もり
// （表の E）で決め、重みは 2 つの pdf を混ぜた形で割る（片方だけを引く 1 標本。偏りなし）。

// 法線 normal を z にする正規直交の 2 本（法線の向きによらずに続く形）
void MakePathTraceBasis(float3 normal, out float3 tangent, out float3 bitangent)
{
    const float sign = normal.z >= 0.0f ? 1.0f : -1.0f;
    const float a = -1.0f / (sign + normal.z);
    const float b = normal.x * normal.y * a;
    tangent = float3(1.0f + sign * normal.x * normal.x * a, sign * b, -sign * normal.x);
    bitangent = float3(b, sign + normal.y * normal.y * a, -normal.y);
}

// GGX の見える法線の分布から半ベクトルを引く（接空間。viewLocal.z > 0。alpha は粗さの 2 乗）
float3 SamplePathTraceGgxVisibleNormal(float3 viewLocal, float alpha, float2 random)
{
    const float3 stretched = normalize(float3(alpha * viewLocal.x, alpha * viewLocal.y, viewLocal.z));
    const float lengthSq = stretched.x * stretched.x + stretched.y * stretched.y;
    const float3 axis1 = lengthSq > 0.0f ? float3(-stretched.y, stretched.x, 0.0f) * rsqrt(lengthSq) : float3(1.0f, 0.0f, 0.0f);
    const float3 axis2 = cross(stretched, axis1);
    const float radius = sqrt(random.x);
    const float phi = 2.0f * PBR_PI * random.y;
    const float t1 = radius * cos(phi);
    const float s = 0.5f * (1.0f + stretched.z);
    const float t2 = (1.0f - s) * sqrt(max(1.0f - t1 * t1, 0.0f)) + s * radius * sin(phi);
    const float3 halfStretched = t1 * axis1 + t2 * axis2 + sqrt(max(1.0f - t1 * t1 - t2 * t2, 0.0f)) * stretched;
    return normalize(float3(alpha * halfStretched.x, alpha * halfStretched.y, max(halfStretched.z, 0.0f)));
}

// Smith の片側の見え方（G1。GGX）
float ComputePathTraceSmithG1(float normalDotView, float alpha)
{
    const float alphaSq = alpha * alpha;
    return 2.0f * normalDotView / (normalDotView + sqrt(alphaSq + (1.0f - alphaSq) * normalDotView * normalDotView));
}

// 鏡面を引く確率（拡散だけの物は 0、鏡面だけの物は 1）
float ComputePathTraceSpecularProbability(PathTraceBsdf bsdf, float3 toEye)
{
    float probability = 0.0f;
    if (bsdf.hasSpecular)
    {
        const float normalDotView = dot(bsdf.normal, toEye);
        const float2 energy = SamplePathTraceEnergy(max(normalDotView, PBR_MIN_NORMAL_DOT_VIEW), bsdf.roughness);
        const float specular = dot(bsdf.f0 * energy.x + energy.y, float3(0.2126f, 0.7152f, 0.0722f));
        const float diffuse = dot(bsdf.diffuseColor, float3(0.2126f, 0.7152f, 0.0722f)) * (1.0f - (PBR_DIELECTRIC_F0 * energy.x + energy.y)); // 拡散のアルベド ρ(1 − E(V))
        probability = specular + diffuse > 0.0f ? specular / (specular + diffuse) : 1.0f;
        // 片方に寄りすぎると、もう片方の重みが大きくなってざらつくので、端を少し残す（拡散の色が 0 の物は鏡面だけ）
        probability = diffuse > 0.0f ? clamp(probability, 0.1f, 0.9f) : 1.0f;
        // 目が面の裏（法線マップで傾いた所）は、見える法線が引けないので拡散だけ
        if (normalDotView <= PBR_MIN_NORMAL_DOT_VIEW)
        {
            probability = 0.0f;
        }
    }
    return probability;
}

// 向き toLight の pdf（立体角あたり。2 つの選び方を混ぜた形）
float ComputePathTraceBsdfPdf(PathTraceBsdf bsdf, float3 toEye, float3 toLight, float specularProbability)
{
    const float normalDotLight = dot(bsdf.normal, toLight);
    float pdf = 0.0f;
    if (normalDotLight > 0.0f)
    {
        pdf = (1.0f - specularProbability) * normalDotLight * (1.0f / PBR_PI);
        if (specularProbability > 0.0f)
        {
            const float3 halfVector = normalize(toLight + toEye);
            const float normalDotView = max(dot(bsdf.normal, toEye), PBR_MIN_NORMAL_DOT_VIEW);
            const float distribution = ComputeGgxDistributionPS(saturate(dot(bsdf.normal, halfVector)), bsdf.alpha);
            pdf += specularProbability * ComputePathTraceSmithG1(normalDotView, bsdf.alpha) * distribution / (4.0f * normalDotView);
        }
    }
    return pdf;
}

// 次の向きを引き、重み（BSDF × cos ÷ pdf）を返す。引けなければ重み 0。random は 3 つの 0〜1 の乱数（x で拡散か鏡面かを選ぶ）。pdf は引いた向きの pdf
// （立体角あたり。環境の MIS の重みに使う。PT4）
float3 SamplePathTraceBsdf(PathTraceBsdf bsdf, float3 toEye, float3 random, out float3 toLight, out float pdf)
{
    float3 tangent;
    float3 bitangent;
    MakePathTraceBasis(bsdf.normal, tangent, bitangent);
    const float specularProbability = ComputePathTraceSpecularProbability(bsdf, toEye);
    if (random.x < specularProbability)
    {
        const float3 viewLocal = float3(dot(toEye, tangent), dot(toEye, bitangent), dot(toEye, bsdf.normal));
        const float3 halfLocal = SamplePathTraceGgxVisibleNormal(viewLocal, bsdf.alpha, random.yz);
        const float3 halfVector = halfLocal.x * tangent + halfLocal.y * bitangent + halfLocal.z * bsdf.normal;
        toLight = reflect(-toEye, halfVector);
    }
    else
    {
        // 余弦の分布
        const float radius = sqrt(random.y);
        const float phi = 2.0f * PBR_PI * random.z;
        toLight = radius * cos(phi) * tangent + radius * sin(phi) * bitangent + sqrt(max(1.0f - random.y, 0.0f)) * bsdf.normal;
    }
    pdf = ComputePathTraceBsdfPdf(bsdf, toEye, toLight, specularProbability);
    return pdf > 0.0f ? EvaluatePathTraceBsdf(bsdf, toEye, toLight) / pdf : float3(0.0f, 0.0f, 0.0f);
}

// 光の表の index 番目の光を読む（リング全体の生の SRV から、バイトの位置で）
PunctualLight LoadPathTraceLight(uint index)
{
    const ByteAddressBuffer ring = ResourceDescriptorHeap[g_ptUploadRingIndex];
    const uint offset = g_ptLightTableOffset + index * PUNCTUAL_LIGHT_STRIDE;
    PunctualLight light;
    light.positionAndInvRangeSq = asfloat(ring.Load4(offset));
    light.colorAndSpotCosOuter = asfloat(ring.Load4(offset + 16));
    light.directionAndSpotCosInner = asfloat(ring.Load4(offset + 32));
    light.indices = ring.Load4(offset + 48); // パストレースは影の絵を読まない（影の番号はいつも「無い」。9e5b）
    return light;
}

// 影のレイの始点（面の向きの、光の側へ少し離す。faceNormal は三角形の面の法線（長さ 1））
float3 MakePathTraceShadowOrigin(float3 position, float3 faceNormal, float3 toLight)
{
    const float side = dot(faceNormal, toLight) < 0.0f ? -1.0f : 1.0f;
    const float magnitude = max(max(abs(position.x), abs(position.y)), abs(position.z));
    return position + faceNormal * (side * (PATH_TRACE_SHADOW_ABSOLUTE_OFFSET + magnitude * PATH_TRACE_SHADOW_RELATIVE_OFFSET));
}

// origin から direction へ maxDistance までの間に、影を落とす物があるか（最初の当たりで打ち切る。候補の loop はカメラのレイと同じ）
bool IsPathTraceOccluded(float3 origin, float3 direction, float maxDistance)
{
    const RaytracingAccelerationStructure scene = ResourceDescriptorHeap[g_ptSceneIndex];
    RayDesc ray;
    ray.Origin = origin;
    ray.TMin = 0.0f;
    ray.Direction = direction;
    ray.TMax = maxDistance;
    RayQuery<RAY_FLAG_FORCE_NON_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> query;
    query.TraceRayInline(scene, RAY_FLAG_FORCE_NON_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH, PATH_TRACE_SHADOW_INSTANCE_MASK, ray);
    while (query.Proceed())
    {
        if (query.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE &&
            IsPathTraceCandidateFaceVisible(query.CandidateInstanceID() + query.CandidateGeometryIndex(), query.CandidateTriangleFrontFace()) &&
            IsPathTraceCandidateHit(query.CandidateInstanceID() + query.CandidateGeometryIndex(), query.CandidatePrimitiveIndex(), query.CandidateTriangleBarycentrics()))
        {
            query.CommitNonOpaqueTriangleHit();
        }
    }
    return query.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
}

// 当たりの点の直接光（太陽と光の表の全部）。toEye は目への向き、bsdf はその点の BSDF、shouldTraceShadows が false なら影のレイを飛ばさない
float3 ShadePathTraceDirectLighting(PathTraceHit hit, float3 toEye, PathTraceBsdf bsdf, bool shouldTraceShadows)
{
    // 太陽
    float3 color = 0.0f;
    const float3 sun = EvaluatePathTraceBsdf(bsdf, toEye, g_ptSunToLight) * g_ptSunIrradiance;
    if (any(sun != 0.0f) &&
        (!shouldTraceShadows || !IsPathTraceOccluded(MakePathTraceShadowOrigin(hit.position, hit.faceNormal, g_ptSunToLight), g_ptSunToLight, PATH_TRACE_RAY_MAX_DISTANCE)))
    {
        color += sun;
    }
    // 点とスポット（減衰はラスターと同じ式。届かない光は影のレイを飛ばさない）
    [loop] for (uint index = 0; index < g_ptLightCount; ++index)
    {
        const PunctualLight light = LoadPathTraceLight(index);
        float3 toLight;
        const float attenuation = ComputePunctualAttenuationPS(light, hit.position, toLight);
        if (attenuation > 0.0f)
        {
            const float3 value = EvaluatePathTraceBsdf(bsdf, toEye, toLight) * (light.colorAndSpotCosOuter.rgb * attenuation);
            if (any(value != 0.0f))
            {
                const float3 origin = MakePathTraceShadowOrigin(hit.position, hit.faceNormal, toLight);
                const float3 offset = light.positionAndInvRangeSq.xyz - origin;
                const float distance = length(offset);
                if (!shouldTraceShadows || !IsPathTraceOccluded(origin, offset / max(distance, 1e-20f), distance))
                {
                    color += value;
                }
            }
        }
    }
    return color;
}

// 絵の経路の点とスポットの候補の数（PT4。計画の問 T31 の仮の値。確かめのノイズを見て直す）
static const uint PATH_TRACE_LIGHT_CANDIDATE_COUNT = 4;
// 光の輝度の重み（Rec. 709。C++ の ComputePathTraceLightWeight と同じ値）
static const float3 PATH_TRACE_LUMINANCE_WEIGHTS = float3(0.2126f, 0.7152f, 0.0722f);

// 別名の表の行 index（C++ の PathTraceLightAlias。x は i のままにする確率、y は別名の光の番号、z は光 index が選ばれる確率）
float4 LoadPathTraceLightAlias(uint index)
{
    const ByteAddressBuffer ring = ResourceDescriptorHeap[g_ptUploadRingIndex];
    return asfloat(ring.Load4(g_ptLightAliasOffset + index * 16u));
}

// 一様な乱数 u（0〜1）で別名の表から光を 1 つ選ぶ。probability は、その光が選ばれる確率
uint SamplePathTraceLightIndex(float u, out float probability)
{
    const float scaled = u * (float)g_ptLightCount;
    const uint row = min((uint)scaled, g_ptLightCount - 1u);
    const float4 entry = LoadPathTraceLightAlias(row);
    const uint index = scaled - (float)row < entry.x ? row : asuint(entry.y);
    probability = index == row ? entry.z : LoadPathTraceLightAlias(index).z;
    return index;
}

// 光 index の、影なしの寄与（BSDF × cos × 光の色 × 減衰）。toLight は光への向き
float3 EvaluatePathTracePunctualLight(uint index, PathTraceHit hit, float3 toEye, PathTraceBsdf bsdf, out float3 toLight)
{
    const PunctualLight light = LoadPathTraceLight(index);
    const float attenuation = ComputePunctualAttenuationPS(light, hit.position, toLight);
    return attenuation > 0.0f ? EvaluatePathTraceBsdf(bsdf, toEye, toLight) * (light.colorAndSpotCosOuter.rgb * attenuation) : float3(0.0f, 0.0f, 0.0f);
}

// 絵の経路の直接光（太陽と、別名の表から候補を引いて 1 つに絞った点かスポット。どちらも影のレイ 1 本。PT4）。random は候補の数 + 1 個の乱数を読む
// （dimension から。最後の 1 つで候補から選ぶ）
float3 ShadePathTraceSampledDirectLighting(PathTraceHit hit, float3 toEye, PathTraceBsdf bsdf, uint2 pixel, uint dimension)
{
    // 太陽
    float3 color = 0.0f;
    const float3 sun = EvaluatePathTraceBsdf(bsdf, toEye, g_ptSunToLight) * g_ptSunIrradiance;
    if (any(sun != 0.0f) && !IsPathTraceOccluded(MakePathTraceShadowOrigin(hit.position, hit.faceNormal, g_ptSunToLight), g_ptSunToLight, PATH_TRACE_RAY_MAX_DISTANCE))
    {
        color += sun;
    }
    if (g_ptLightCount == 0u)
    {
        return color;
    }
    // 候補を引き、寄与の見積もり ÷ 選ばれる確率 を重みにする
    uint candidates[PATH_TRACE_LIGHT_CANDIDATE_COUNT];
    float weights[PATH_TRACE_LIGHT_CANDIDATE_COUNT];
    float weightSum = 0.0f;
    [unroll] for (uint k = 0u; k < PATH_TRACE_LIGHT_CANDIDATE_COUNT; ++k)
    {
        float probability;
        candidates[k] = SamplePathTraceLightIndex(PathTraceRandom(pixel, g_ptSampleIndex, dimension + k), probability);
        float3 toLight;
        const float target = dot(EvaluatePathTracePunctualLight(candidates[k], hit, toEye, bsdf, toLight), PATH_TRACE_LUMINANCE_WEIGHTS);
        weights[k] = probability > 0.0f && target > 0.0f ? target / probability : 0.0f;
        weightSum += weights[k];
    }
    if (!(weightSum > 0.0f))
    {
        return color; // どの候補も、この点を照らさない
    }
    // 重みの比で 1 つ選ぶ
    float pick = PathTraceRandom(pixel, g_ptSampleIndex, dimension + PATH_TRACE_LIGHT_CANDIDATE_COUNT) * weightSum;
    uint chosen = PATH_TRACE_LIGHT_CANDIDATE_COUNT - 1u;
    [unroll] for (uint j = 0u; j < PATH_TRACE_LIGHT_CANDIDATE_COUNT; ++j)
    {
        if (weights[j] > 0.0f && pick < weights[j])
        {
            chosen = j;
            break;
        }
        pick -= weights[j];
    }
    while (!(weights[chosen] > 0.0f) && chosen > 0u) // 浮動小数の誤差で、重み 0 の終わりに落ちたとき
    {
        --chosen;
    }
    float3 toLight;
    const float3 value = EvaluatePathTracePunctualLight(candidates[chosen], hit, toEye, bsdf, toLight);
    const float target = dot(value, PATH_TRACE_LUMINANCE_WEIGHTS);
    if (target > 0.0f)
    {
        const PunctualLight light = LoadPathTraceLight(candidates[chosen]);
        const float3 origin = MakePathTraceShadowOrigin(hit.position, hit.faceNormal, toLight);
        const float3 offset = light.positionAndInvRangeSq.xyz - origin;
        const float distance = length(offset);
        if (!IsPathTraceOccluded(origin, offset / max(distance, 1e-20f), distance))
        {
            // 寄与 ÷ 見積もり × 重みの平均（RIS の重み）
            color += value * (weightSum / ((float)PATH_TRACE_LIGHT_CANDIDATE_COUNT * target));
        }
    }
    return color;
}

#endif // ENGINE_PATH_TRACE_LIGHTING_HLSLI
