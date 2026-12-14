// 影を受ける側の関数（Lit・Toon・Pbr・MToon のピクセルシェーダーが include する）。ShadowPass がテクスチャの番号 4 に置いた影の絵（段ごとの枠を並べた深度のアトラス）を、
// s2 の比べるサンプラーで読み、光が当たる割合（0〜1）を返す。値と行列は FrameBuffer（b0）の g_shadow*、受ける印は物の表（Common.hlsli の LoadObjectReceiveShadows。描く要求ごとの値。DOD-1 の ③）。
// 関数は途中で return しない（FXC の頃からの書き方。fxc が、途中の return の後の変数を「初期化していないかもしれない」と警告した X4000 のため）。
// ENGINE_RAY_TRACED_SHADOW が 1（LitRtShadowPS.hlsl、ToonRtShadowPS.hlsl、PbrRtShadowPS.hlsl）なら、平行光源の向きへの影線を RayQuery で場面の TLAS に
// 問い合わせる（7c。影の距離、強さ、薄め方はシャドウマップと同じ）。TLAS に入らない草木の影は、草木だけを描いた影の絵を重ねる（T1 の形 M。g_vegetationShadow*）。RayQuery の命令を含むので、その版は DXR の段 1.1 以上の GPU でだけ PSO を作る。
#ifndef ENGINE_SHADOW_HLSLI
#define ENGINE_SHADOW_HLSLI

#ifndef ENGINE_RAY_TRACED_SHADOW
#define ENGINE_RAY_TRACED_SHADOW 0
#endif

#include "Common.hlsli"
#include "CloudShadow.hlsli"

static const float SHADOW_ATLAS_SIZE = 2048.0f;        // 影の絵の 1 辺の画素の数（C++ の kShadowAtlasSize）
static const uint SHADOW_ATLAS_TILES_PER_ROW = 2;      // 1 行に並べる段の枠の数（C++ の kShadowAtlasTilesPerRow）
static const float SHADOW_CASCADE_BLEND_RATIO = 0.1f;  // 段の終わりのこの割合で、次の段と混ぜる（境目の線を見えにくくする。C++ の kShadowCascadeBlendRatio）
static const float SHADOW_DISTANCE_FADE_RATIO = 0.1f;  // 影の距離の最後のこの割合で、影を薄める
static const float SHADOW_NORMAL_BIAS_SLOPE_SCALE = 2.0f; // 光に対して傾いた面で、法線のずらしに足す倍率（N·L が 0 の面で 1 + 2 = 3 倍）

// 段 cascade の影の絵を、3 × 3 の PCF で読む（比べるサンプラーの 2 × 2 の補間 × 9 回）。光が当たる割合（0〜1）を返す。
// 枠の外（範囲の球の外）の画素は、光が当たる扱い
float SampleShadowCascadePS(uint cascade, float3 worldPosition, float3 worldNormal)
{
    // にきび（自分の影の縞）を抑えるため、法線の向きに位置をずらしてから光の空間へ移し、比べる深度も少し手前にする。
    // 光に対して傾いた面（光がほぼ横から当たる面）ほど、ずらしを大きくする（N·L が 1 で 1 倍、0 で 3 倍。PCF が、隣の光の側の面の深度を読まないように）
    const float slope = 1.0f - saturate(dot(worldNormal, -g_lightDirection));
    const float3 offsetPosition = worldPosition + worldNormal * (g_shadowNormalBias * g_shadowTexelSizes[cascade] * (1.0f + SHADOW_NORMAL_BIAS_SLOPE_SCALE * slope));
    const float4 lightClip = mul(float4(offsetPosition, 1.0f), g_shadowViewProjections[cascade]);
    const float2 tileUv = lightClip.xy * float2(0.5f, -0.5f) + 0.5f;
    const float depth = lightClip.z - g_shadowDepthBiases[cascade];
    // PCF の 1.5 テクセルの外側が、隣の段の枠を読まないように、枠の端の近くも外として扱う
    const float tileTexels = SHADOW_ATLAS_SIZE / SHADOW_ATLAS_TILES_PER_ROW;
    const float margin = 1.5f / tileTexels;
    float lit = 1.0f;
    if (all(tileUv >= margin) && all(tileUv <= 1.0f - margin) && depth <= 1.0f)
    {
        const float2 tile = float2(cascade % SHADOW_ATLAS_TILES_PER_ROW, cascade / SHADOW_ATLAS_TILES_PER_ROW);
        const float2 atlasUv = (tileUv + tile) / SHADOW_ATLAS_TILES_PER_ROW;
        const float texel = 1.0f / SHADOW_ATLAS_SIZE;
        float sum = 0.0f;
        [unroll]
        for (int y = -1; y <= 1; ++y)
        {
            [unroll]
            for (int x = -1; x <= 1; ++x)
            {
                sum += GetShadowMap().SampleCmpLevelZero(g_ShadowComparisonSampler, atlasUv + float2(x, y) * texel, depth);
            }
        }
        lit = sum / 9.0f;
    }
    return lit;
}

// 画素のビューの深さ（カメラの前の向きの距離）
float GetViewDepthPS(float3 worldPosition)
{
    return mul(float4(worldPosition, 1.0f), g_view).z;
}

// ビューの深さを受け持つ段（cascadeCount 個の段のうち、受け持ちの終わりがその深さ以上の、最初の段。最後の段は、影の距離まで受け持つ）
uint GetShadowCascadeForCountPS(float viewDepth, uint cascadeCount)
{
    uint cascade = 0;
    [unroll]
    for (uint i = 0; i + 1 < SHADOW_MAX_CASCADES; ++i)
    {
        if (i + 1 < cascadeCount && viewDepth > g_shadowCascadeSplits[i])
        {
            cascade = i + 1;
        }
    }
    return cascade;
}

// 影の絵の段（g_shadowCascadeCount 個）のうち、ビューの深さを受け持つ段
uint GetShadowCascadePS(float viewDepth)
{
    return GetShadowCascadeForCountPS(viewDepth, g_shadowCascadeCount);
}

// cascadeCount 個の段の影の絵から、光が当たる割合（0〜1）を読む。段の終わりの近くは、次の段と混ぜる（normal は長さ 1）
float SampleShadowCascadesPS(float3 worldPosition, float3 normal, float viewDepth, uint cascadeCount)
{
    const uint cascade = GetShadowCascadeForCountPS(viewDepth, cascadeCount);
    float lit = SampleShadowCascadePS(cascade, worldPosition, normal);
    const float cascadeEnd = g_shadowCascadeSplits[cascade];
    const float cascadeStart = cascade > 0 ? g_shadowCascadeSplits[cascade - 1] : 0.0f;
    const float blendStart = cascadeEnd - (cascadeEnd - cascadeStart) * SHADOW_CASCADE_BLEND_RATIO;
    if (cascade + 1 < cascadeCount && viewDepth > blendStart)
    {
        const float nextLit = SampleShadowCascadePS(cascade + 1, worldPosition, normal);
        lit = lerp(lit, nextLit, saturate((viewDepth - blendStart) / (cascadeEnd - blendStart)));
    }
    return lit;
}

#if ENGINE_RAY_TRACED_SHADOW
static const float SHADOW_RAY_MAX_DISTANCE = 1000.0f;   // 影線の長さ（平行光源なので、場面の大きさより長ければよい）
static const float SHADOW_RAY_MIN_OFFSET = 0.002f;      // 影線の原点を法線の向きにずらす最小の量（m）
// 幾何の表の 1 つ（C++ の RaytracingGeometryEntry と同じ並びの 32 バイト。ShaderConstants.h）
static const uint RAYTRACING_GEOMETRY_ENTRY_SIZE = 32;
static const uint RAYTRACING_GEOMETRY_OPAQUE = 0;       // 不透明（候補をそのまま当たりにする）
static const uint RAYTRACING_GEOMETRY_CUTOUT = 1;       // 切り抜き（候補の UV で基本色のアルファを読み、境目以上なら当たり）
static const uint RAYTRACING_GEOMETRY_NO_SHADOW = 2;    // 影を落とさない（不透明の列で描かないサブメッシュ。候補を当たりにしない）
static const uint VERTEX_POSITION_NORMAL_TEXTURE_SIZE = 32; // 頂点の大きさ（C++ の VertexPositionNormalTexture）
static const uint VERTEX_TEXCOORD_OFFSET = 24;              // 頂点の中の UV の位置

// 不透明でない候補の三角形を、影線の当たりにするか（幾何の表の種類で決める。切り抜きは、シャドウマップの ShadowCutoutPS と同じ式）。
// 表の番号と三角形ごとの番号は、描く物ごとに揃わないので、テクスチャとバッファの番号を NonUniformResourceIndex で包む
bool IsShadowCandidateHitPS(uint entryIndex, uint primitiveIndex, float2 barycentrics)
{
    const uint4 entry = GetRaytracingGeometryTable().Load4(entryIndex * RAYTRACING_GEOMETRY_ENTRY_SIZE);
    const uint4 entryValues = GetRaytracingGeometryTable().Load4(entryIndex * RAYTRACING_GEOMETRY_ENTRY_SIZE + 16);
    // entry: x 種類、y 基本色のテクスチャの番号、z 頂点の生の SRV の番号、w インデックスの生の SRV の番号
    // entryValues: x 最初のインデックス、y 基本色のアルファ、z 切り抜きの境目
    bool isHit = entry.x == RAYTRACING_GEOMETRY_OPAQUE;
    if (entry.x == RAYTRACING_GEOMETRY_CUTOUT)
    {
        const ByteAddressBuffer indices = ResourceDescriptorHeap[NonUniformResourceIndex(entry.w)];
        const ByteAddressBuffer vertices = ResourceDescriptorHeap[NonUniformResourceIndex(entry.z)];
        const uint3 triangleIndices = indices.Load3((entryValues.x + primitiveIndex * 3) * 4);
        const float2 uv0 = asfloat(vertices.Load2(triangleIndices.x * VERTEX_POSITION_NORMAL_TEXTURE_SIZE + VERTEX_TEXCOORD_OFFSET));
        const float2 uv1 = asfloat(vertices.Load2(triangleIndices.y * VERTEX_POSITION_NORMAL_TEXTURE_SIZE + VERTEX_TEXCOORD_OFFSET));
        const float2 uv2 = asfloat(vertices.Load2(triangleIndices.z * VERTEX_POSITION_NORMAL_TEXTURE_SIZE + VERTEX_TEXCOORD_OFFSET));
        const float2 uv = uv0 * (1.0f - barycentrics.x - barycentrics.y) + uv1 * barycentrics.x + uv2 * barycentrics.y;
        const Texture2D baseColor = ResourceDescriptorHeap[NonUniformResourceIndex(entry.y)];
        const float alpha = baseColor.SampleLevel(g_LinearWrapSampler, uv, 0.0f).a * asfloat(entryValues.y);
        isHit = alpha >= asfloat(entryValues.z);
    }
    return isHit;
}

// 平行光源の向きへの影線が、場面の TLAS の何かに当たるか（当たれば 0、当たらなければ 1）。にきびを抑えるため、原点を法線の向きに、
// その深さの 1 画素の大きさ（g_pixelSizePerDepth）に比例してずらす（光に対して傾いた面ほど大きく。シャドウマップの法線のずらしと同じ考え）
float TraceShadowRayPS(float3 worldPosition, float3 worldNormal, float viewDepth)
{
    const float slope = 1.0f - saturate(dot(worldNormal, -g_lightDirection));
    const float offset = max(SHADOW_RAY_MIN_OFFSET, g_shadowNormalBias * viewDepth * g_pixelSizePerDepth * (1.0f + SHADOW_NORMAL_BIAS_SLOPE_SCALE * slope));
    RayDesc ray;
    ray.Origin = worldPosition + worldNormal * offset;
    ray.Direction = -g_lightDirection;
    ray.TMin = 0.0f;
    ray.TMax = SHADOW_RAY_MAX_DISTANCE;
    // 最初に当たった所で止める（どれに当たったかは要らない）。不透明でない三角形の候補（切り抜きか影を落とさないサブメッシュのあるインスタンス）は、
    // 幾何の表で当たりにするかを決める（DXR の専用のパイプラインの any hit のシェーダーに当たる所）
    RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> query;
    // マスクは影を落とす物（RaytracingScene が、影を落とす印の物のインスタンスにだけ立てる。影を落とさない物は、遮蔽（AO）の光線にだけ当たる。7c-2）
    query.TraceRayInline(GetSceneAccelerationStructure(), RAY_FLAG_NONE, RAYTRACING_INSTANCE_MASK_SHADOW, ray);
    while (query.Proceed())
    {
        if (query.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE)
        {
            if (IsShadowCandidateHitPS(query.CandidateInstanceID() + query.CandidateGeometryIndex(), query.CandidatePrimitiveIndex(), query.CandidateTriangleBarycentrics()))
            {
                query.CommitNonOpaqueTriangleHit();
            }
        }
    }
    return query.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? 0.0f : 1.0f;
}
#endif

// 平行光源の光が当たる割合（影の強さを掛けた後。1 が影なし）。影なし（段が 0 か、受けない物か、影の距離の外）は、ちょうど 1 を返す
// （影の無い絵が、影の仕組みを入れる前とビットまで同じになるように、掛けても値が変わらない 1 にする）
float ComputeShadowPS(float3 worldPosition, float3 worldNormal)
{
    float result = 1.0f;
    const float viewDepth = GetViewDepthPS(worldPosition);
#if ENGINE_RAY_TRACED_SHADOW
    // レイの影: 影の絵の段は使わない（C++ は、影を落とす光があるときだけこの版を使う）。影の距離の中だけ影線を飛ばす
    if (LoadObjectReceiveShadows() != 0.0f && viewDepth < g_shadowDistance)
    {
        const float3 normal = normalize(worldNormal);
        float lit = TraceShadowRayPS(worldPosition, normal, viewDepth);
        // 草木の影（T1 の形 M）: 影を落とす草木だけを描いた影の絵を、草木の影の距離の中で掛ける（レイが当たって影の画素は読まない。
        // 草木の段が 0 個のフレームは読まず、値を変えない）。距離の最後の 1 割で薄める
        if (lit > 0.0f && g_vegetationShadowCascadeCount != 0 && viewDepth < g_vegetationShadowDistance)
        {
            float vegetationLit = SampleShadowCascadesPS(worldPosition, normal, viewDepth, g_vegetationShadowCascadeCount);
            const float vegetationFadeStart = g_vegetationShadowDistance * (1.0f - SHADOW_DISTANCE_FADE_RATIO);
            vegetationLit = lerp(vegetationLit, 1.0f, saturate((viewDepth - vegetationFadeStart) / (g_vegetationShadowDistance - vegetationFadeStart)));
            lit *= vegetationLit;
        }
#else
    if (g_shadowCascadeCount != 0 && LoadObjectReceiveShadows() != 0.0f && viewDepth < g_shadowDistance)
    {
        float lit = SampleShadowCascadesPS(worldPosition, normalize(worldNormal), viewDepth, g_shadowCascadeCount);
#endif
        // 影の距離の最後の近くは、影を薄める（急に消えないように）
        const float fadeStart = g_shadowDistance * (1.0f - SHADOW_DISTANCE_FADE_RATIO);
        lit = lerp(lit, 1.0f, saturate((viewDepth - fadeStart) / (g_shadowDistance - fadeStart)));
        result = lerp(1.0f, lit, g_shadowStrength);
    }
    // 雲の影（9e2w の b③。影を受ける物にだけ。影の距離の外にも掛ける。雲なしなら 1 を掛けて値を変えない）
    if (LoadObjectReceiveShadows() != 0.0f)
    {
        result *= ComputeCloudShadowPS(worldPosition);
    }
    return result;
}

// Debug の確かめ用（g_shadowShowCascades が 1 のとき）: 段ごとに色を付ける（0 赤、1 緑、2 青、3 黄。影の距離の外はそのまま）
float3 ApplyShadowCascadeTintPS(float3 color, float3 worldPosition)
{
    float3 result = color;
    const float viewDepth = GetViewDepthPS(worldPosition);
    if (g_shadowShowCascades != 0 && g_shadowCascadeCount != 0 && viewDepth < g_shadowDistance)
    {
        const float3 tints[SHADOW_MAX_CASCADES] = { float3(1.0f, 0.3f, 0.3f), float3(0.3f, 1.0f, 0.3f), float3(0.3f, 0.3f, 1.0f), float3(1.0f, 1.0f, 0.3f) };
        result = color * tints[GetShadowCascadePS(viewDepth)];
    }
    return result;
}

#endif // ENGINE_SHADOW_HLSLI
