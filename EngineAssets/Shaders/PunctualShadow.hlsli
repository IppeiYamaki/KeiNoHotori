// 点光源とスポットの影（9e5b）。Lit・Toon・Pbr・MToon のピクセルシェーダーが、光のループの中で、影の番号のある光だけ、影の絵（アトラス）を比べて読む。
// 影の絵は、RenderSystem が影を落とす光に配った枠（4 × 4 に並べた 512 × 512）に、PunctualShadowPass が光から見た深度を描いた物。枠の行列と位置は、
// 光の記録と同じリングの中の「影の枠の記録」（C++ の PunctualShadowRecord。80 バイト）を、光の記録の影の番号で読む。
// 光のループの中なので、画面の微分を使わない（勾配を取らない比べる読み SampleCmpLevelZero。平行光源の影の Shadow.hlsli と同じサンプラー s2）。
// 関数は途中で return しない（PunctualLights.hlsli の注を見る）。
#ifndef ENGINE_PUNCTUAL_SHADOW_HLSLI
#define ENGINE_PUNCTUAL_SHADOW_HLSLI

#include "Common.hlsli"
#include "PunctualLightMath.hlsli"

static const float PUNCTUAL_SHADOW_ATLAS_SIZE = 2048.0f;      // 影の絵の 1 辺の画素の数（C++ の kPunctualShadowAtlasSize）
static const float PUNCTUAL_SHADOW_TILES_PER_ROW = 4.0f;      // 1 行に並べる枠の数（C++ の kPunctualShadowTilesPerRow）
static const uint PUNCTUAL_SHADOW_RECORD_STRIDE = 80;         // 影の枠の記録 1 つの大きさ（バイト。C++ の PunctualShadowRecord）
static const float PUNCTUAL_SHADOW_NORMAL_BIAS = 1.5f;        // 法線の向きにずらす量（光までの距離での 1 テクセルの大きさ × この値。9e5b の b⑤ で合わせる）
static const float PUNCTUAL_SHADOW_NORMAL_BIAS_SLOPE_SCALE = 2.0f; // 光に対して傾いた面で、法線のずらしに足す倍率（Shadow.hlsli と同じ値）

// 影の枠の記録（C++ の PunctualShadowRecord）
struct PunctualShadowRecord
{
    float4 row0; // ワールド → 光のクリップ空間の行列の行（C++ の行優先の並びのまま。行ベクトルに右から掛ける）
    float4 row1;
    float4 row2;
    float4 row3;
    float4 tile; // xy 枠の左上の UV、z 1 m 先での 1 テクセルの大きさ、w 比べる深度から引くずらし
};

// 影の番号 shadowIndex の枠の記録を読む
PunctualShadowRecord LoadPunctualShadowPS(uint shadowIndex)
{
    ByteAddressBuffer records = ResourceDescriptorHeap[g_punctualLightBufferIndex];
    const uint offset = g_punctualShadowByteOffset + shadowIndex * PUNCTUAL_SHADOW_RECORD_STRIDE;
    PunctualShadowRecord record;
    record.row0 = asfloat(records.Load4(offset));
    record.row1 = asfloat(records.Load4(offset + 16));
    record.row2 = asfloat(records.Load4(offset + 32));
    record.row3 = asfloat(records.Load4(offset + 48));
    record.tile = asfloat(records.Load4(offset + 64));
    return record;
}

// 点光源の面の番号（光から位置への向き fromLight のいちばん大きな軸。0 +X、1 −X、2 +Y、3 −Y、4 +Z、5 −Z。C++ の MakePointShadowViewProjection と同じ順）
uint SelectPointShadowFace(float3 fromLight)
{
    const float3 a = abs(fromLight);
    uint face = fromLight.z >= 0.0f ? 4u : 5u;
    if (a.x >= a.y && a.x >= a.z)
    {
        face = fromLight.x >= 0.0f ? 0u : 1u;
    }
    else if (a.y >= a.z)
    {
        face = fromLight.y >= 0.0f ? 2u : 3u;
    }
    return face;
}

// 光 light の、位置 worldPosition（法線 worldNormal。長さ 1）での影の掛け値（0 は影、1 は照らす）。影の番号の無い光、光の後ろ、枠の外は 1。
// 点光源（cos(外側の半角) が -1 より小さい光）は、法線の向きにずらした位置の向きで 6 面から 1 つを選び、影の番号 + 面の番号の枠を読む
// （面の視野は 90 度より少し広いので、選んだ面の枠の中に収まる。9e5b の b③）。
// 枠の中は 3 × 3 の比べる読みの平均（枠の縁の 1.5 テクセルより外を読まないように、読む位置を枠の中に収める）
float ComputePunctualShadowPS(PunctualLight light, float3 worldPosition, float3 worldNormal)
{
    float result = 1.0f;
    const uint shadowIndex = light.indices.x;
    if (shadowIndex != PUNCTUAL_SHADOW_NONE)
    {
        // 1 テクセルの大きさは、点光源の 6 面で同じなので、最初の枠の値で法線のずらしを決める
        PunctualShadowRecord record = LoadPunctualShadowPS(shadowIndex);
        // 光から遠いほど、また光に対して傾いた面ほど、法線の向きに大きくずらす（面が自分の影を落とす縞を消す）
        const float3 toLight = light.positionAndInvRangeSq.xyz - worldPosition;
        const float distance = length(toLight);
        const float slope = 1.0f - saturate(dot(worldNormal, toLight / max(distance, 1e-4f)));
        const float3 position = worldPosition + worldNormal * (PUNCTUAL_SHADOW_NORMAL_BIAS * record.tile.z * distance * (1.0f + PUNCTUAL_SHADOW_NORMAL_BIAS_SLOPE_SCALE * slope));
        [branch]
        if (light.colorAndSpotCosOuter.w < -1.5f)
        {
            record = LoadPunctualShadowPS(shadowIndex + SelectPointShadowFace(position - light.positionAndInvRangeSq.xyz));
        }
        const float4 clip = position.x * record.row0 + position.y * record.row1 + position.z * record.row2 + record.row3;
        if (clip.w > 0.0f)
        {
            const float3 ndc = clip.xyz / clip.w;
            const float2 tileUv = ndc.xy * float2(0.5f, -0.5f) + 0.5f;
            if (all(tileUv >= 0.0f) && all(tileUv <= 1.0f) && ndc.z <= 1.0f)
            {
                const float tileSize = 1.0f / PUNCTUAL_SHADOW_TILES_PER_ROW;
                const float texel = 1.0f / PUNCTUAL_SHADOW_ATLAS_SIZE;
                const float2 atlasUv = record.tile.xy + tileUv * tileSize;
                const float2 minUv = record.tile.xy + texel * 1.5f;
                const float2 maxUv = record.tile.xy + tileSize - texel * 1.5f;
                const float depth = ndc.z - record.tile.w;
                Texture2D<float> shadowMap = ResourceDescriptorHeap[g_punctualShadowMapIndex];
                float sum = 0.0f;
                [unroll]
                for (int y = -1; y <= 1; ++y)
                {
                    [unroll]
                    for (int x = -1; x <= 1; ++x)
                    {
                        sum += shadowMap.SampleCmpLevelZero(g_ShadowComparisonSampler, clamp(atlasUv + float2(x, y) * texel, minUv, maxUv), depth);
                    }
                }
                result = sum / 9.0f;
            }
        }
    }
    return result;
}

// 光 light の模様（クッキー。9e5b の b④）の、位置 worldPosition での色（光の色に掛ける。模様の無い光、光の後ろは 1）。
// 模様の行列の記録（影のあるスポットは影の枠の記録、模様だけのスポットは枠の後ろの記録）で光から見た位置を出し、外側の角度の円がテクスチャの縁に内接するように、
// 視野の余裕（ComputeSpotShadowFieldOfView の 1.08 倍）の分を戻して UV にする（円の外は端の画素を伸ばす s1）。光のループの中なので、ミップ 0 だけを読む。
// 番号は光ごとに違うので NonUniformResourceIndex で読む
float3 ComputePunctualCookiePS(PunctualLight light, float3 worldPosition)
{
    float3 result = float3(1.0f, 1.0f, 1.0f);
    const uint textureIndex = light.indices.y;
    [branch]
    if (textureIndex != PUNCTUAL_SHADOW_NONE)
    {
        const PunctualShadowRecord record = LoadPunctualShadowPS(light.indices.z);
        const float4 clip = worldPosition.x * record.row0 + worldPosition.y * record.row1 + worldPosition.z * record.row2 + record.row3;
        if (clip.w > 0.0f)
        {
            // tan(視野 / 2) は、記録の「1 m 先での 1 テクセルの大きさ」× 枠の画素の数 / 2。tan(外側の半角) は cos(外側の半角) から
            const float tanHalfFieldOfView = record.tile.z * (PUNCTUAL_SHADOW_ATLAS_SIZE / PUNCTUAL_SHADOW_TILES_PER_ROW) * 0.5f;
            const float cosOuter = clamp(light.colorAndSpotCosOuter.w, 1e-4f, 1.0f);
            const float tanOuter = max(sqrt(max(1.0f - cosOuter * cosOuter, 0.0f)) / cosOuter, 1e-4f);
            const float2 ndc = clip.xy / clip.w * (tanHalfFieldOfView / tanOuter);
            Texture2D<float4> cookie = ResourceDescriptorHeap[NonUniformResourceIndex(textureIndex)];
            result = cookie.SampleLevel(g_LinearClampSampler, ndc * float2(0.5f, -0.5f) + 0.5f, 0.0f).rgb;
        }
    }
    return result;
}

// 減衰 attenuation に、光 light の影を掛ける（届かない光（減衰が 0）は、影の絵を読まずに 0 のまま）。光のループで、ComputePunctualAttenuationPS の値に掛ける
float ApplyPunctualShadowPS(float attenuation, PunctualLight light, float3 worldPosition, float3 worldNormal)
{
    float result = attenuation;
    [branch]
    if (attenuation > 0.0f && light.indices.x != PUNCTUAL_SHADOW_NONE)
    {
        result = attenuation * ComputePunctualShadowPS(light, worldPosition, worldNormal);
    }
    return result;
}

#endif // ENGINE_PUNCTUAL_SHADOW_HLSLI
