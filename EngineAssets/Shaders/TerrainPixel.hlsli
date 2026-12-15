// 標準の Terrain シェーダーのピクセルシェーダー（地形の層の塗り分け。9 の段の 9e2n の a②）。頂点のシェーダーは LitVS（TexCoord は、地形の xz を 0〜1 にした物）。
// 層（8 つまで）の絵を、重みの絵（1 枡 1 画素の RGBA8 が 2 枚。1 枚目の R・G・B・A が層 0〜3、2 枚目が層 4〜7）で混ぜて表面の値（PbrSurface）を作り、
// 標準の Pbr と同じ光の式（PbrPixel.hlsli の ShadePbrSurfacePS）を 1 回呼ぶ。光、影、環境の光、材質の値を色で見る表示は、Pbr と同じ。
// 値の渡し方（Engine/Graphics/Terrain/TerrainLayers.h と同じ決まり）: 地形の Material の自由欄 g_custom に、[0] = (層のバッファ, 重みの絵 0, 重みの絵 1,
// 重ね表示の絵) の SRV の枡の番号、[1] = (層の数, 重ね表示の濃さ, 切る距離, 濡れの絵の SRV の枡の番号)、[2] = (濡れ, 雪, 遠景の色むらの強さ, 近景の粒の強さ)、[3] = (色むらの大きさ, 粒の大きさ, 濡れの絵の乾いた分, 0) を float で置く（書くのは地形の Component。色むらと粒は 9e2n の続きの R3。濡れの絵は濡れの仕組みの wt1）。
// 層のバッファは、TerrainLayerValues（48 バイト）が 8 個の StructuredBuffer。
// 混ぜ方:
// - 画素ごとに、重みの大きい 4 層を選ぶ（読む絵の数を抑える。重みが全部 0 の所は層 0）。
// - 層の絵は、ワールドの xz に、絵 1 枚ぶんの大きさごとに繰り返して貼る。三平面の印の層（崖の岩など）は、面の向きで zy・xz・xy の 3 つの貼り方を混ぜる
//   （斜面で絵が伸びない）。
// - 高さの混ぜ: 層の混ぜる割合は、重み × 2^(指数 × 高さの混ぜの強さ ×（2 × 高さ − 1）) を、選んだ層の和で割った物（高さは、詰めた絵の B）。強さ 0 の層どうしは
//   重みのとおりに混ざり、強さを上げると、境で高さの高い方の層が上に出る（草の間から石がのぞく形）。
// - 視点から「切る距離」より遠い画素は、高さの混ぜを止め、三平面の層も xz だけで貼る（手前の 1/4 の幅でだんだん切る。切る距離 0 は切らない）。
// - 法線マップは、貼り方ごとに重みを付けて集めてから、それぞれの UV の接ベクトルでワールドに戻して足す（PbrPixel.hlsli の ApplyTangentNormalPS）。
// - 濡れと雪（地形の Component のフレームの値。0〜1。層を混ぜた後の表面の値に掛ける）: 濡れは、色を暗くして粗さを下げる。雪は、上を向いた面ほど白くし、
//   積もった所の凹凸をならす（急な面には積もらない）。どちらも 0 なら、値は変わらない。
// 層の数が 0 の地形は、Material の PBR の欄で描く（標準の Pbr と同じ絵）。
// 重ね表示（値を読むための色。光を当てた後に混ぜるので、光を受けない）: 重ね表示の絵（色の絵。RGB が色、A が濃さ）を、全体の濃さを掛けて上に混ぜる。
// 材質の値を色で見る表示の間は混ぜない。
// 本体は TerrainPS.hlsl（シャドウマップの影）と TerrainRtShadowPS.hlsl（レイの影）が共有する（入口の main もここにある。PbrPixel.hlsli と同じ形）。
#ifndef ENGINE_TERRAIN_PIXEL_HLSLI
#define ENGINE_TERRAIN_PIXEL_HLSLI

#ifndef ENGINE_TERRAIN_PIXEL_DEFINE_MAIN
#define ENGINE_TERRAIN_PIXEL_DEFINE_MAIN 1
#endif

// Pbr の入口の main は使わない（自分の main から、同じ光の式を呼ぶ）
#define ENGINE_PBR_PIXEL_DEFINE_MAIN 0
#include "PbrPixel.hlsli"

// C++ の kTerrainMaxLayerCount・kTerrainBlendLayerCount・kTerrainLayerFlag*（TerrainLayers.h）と同じ値
static const uint TERRAIN_MAX_LAYER_COUNT = 8u;
static const uint TERRAIN_BLEND_LAYER_COUNT = 4u;
static const uint TERRAIN_LAYER_FLAG_BASE_COLOR_TEXTURE = 1u; // 基本色の絵がある
static const uint TERRAIN_LAYER_FLAG_NORMAL_TEXTURE = 2u;     // 法線マップがある
static const uint TERRAIN_LAYER_FLAG_SURFACE_TEXTURE = 4u;    // 詰めた絵（R 遮蔽、G 粗さ、B 高さ）がある
static const uint TERRAIN_LAYER_FLAG_TRIPLANAR = 8u;          // 三平面で貼る
// 高さの混ぜの指数（自分で決めた値。強さ 1 の層は、高さ 1 の所で重みが 2^4 = 16 倍、高さ 0 の所で 1/16 倍になる）
static const float TERRAIN_HEIGHT_BLEND_EXPONENT = 4.0f;
// 三平面の重みの指数（自分で決めた値。大きいほど、面の向きに近い 1 つの貼り方だけが効く）
static const float TERRAIN_TRIPLANAR_SHARPNESS = 4.0f;
// 三平面の貼り方を読まない重みの上限（自分で決めた値。これより小さい貼り方は読まずに、残りに配る）
static const float TERRAIN_MIN_PROJECTION_WEIGHT = 0.02f;
// 切る距離の手前で、だんだん切る幅（切る距離に対する割合。自分で決めた値）
static const float TERRAIN_DETAIL_FADE_RATIO = 0.25f;
// 濡れの暗さと粗さは、Pbr の材質の「下を濡らす」と同じ値（SurfaceWetness.hlsli。PbrPixel.hlsli が include する。岩 R2 で移した）
// 雪（どれも自分で決めた値）: 雪の色（線形の色）と粗さ。法線の y が MIN_UP より小さい急な面には積もらず、FULL_UP より上を向いた面は全部積もる。
// 積もった所は、下の層の凹凸を SMOOTHING の割合でならす（法線を幾何の法線へ寄せる）
static const float3 TERRAIN_SNOW_COLOR = float3(0.82f, 0.86f, 0.9f);
static const float TERRAIN_SNOW_ROUGHNESS = 0.6f;
static const float TERRAIN_SNOW_MIN_UP = 0.5f;
static const float TERRAIN_SNOW_FULL_UP = 0.85f;
static const float TERRAIN_SNOW_SMOOTHING = 0.7f;

// 層のバッファの 1 要素（C++ の TerrainLayerGpuValues と同じ並び。48 バイト）
struct TerrainLayerValues
{
    float3 BaseColor;           // 基本色（線形の色）
    float UvScale;              // 1 ÷ 絵 1 枚ぶんの大きさ
    uint BaseColorTextureIndex; // 基本色の絵の SRV の枡の番号（印が立っているときだけ読む）
    uint NormalTextureIndex;    // 法線マップの SRV の枡の番号（同じ）
    uint SurfaceTextureIndex;   // 詰めた絵の SRV の枡の番号（同じ）
    uint Flags;                 // TERRAIN_LAYER_FLAG_* の OR
    float NormalScale;          // 法線マップの強さ
    float Roughness;            // 粗さ（詰めた絵があれば、G に掛ける）
    float Metallic;             // 金属
    float HeightBlend;          // 高さの混ぜの強さ（0〜1）
};

// 地形の Material の自由欄の読み方（並びはファイルの頭の注釈）
uint GetTerrainLayerBufferIndex() { return (uint)g_custom[0].x; }
uint GetTerrainWeightMap0Index() { return (uint)g_custom[0].y; }
uint GetTerrainWeightMap1Index() { return (uint)g_custom[0].z; }
uint GetTerrainOverlayMapIndex() { return (uint)g_custom[0].w; }
uint GetTerrainLayerCount() { return min((uint)g_custom[1].x, TERRAIN_MAX_LAYER_COUNT); }
float GetTerrainOverlayStrength() { return g_custom[1].y; }
float GetTerrainDetailDistance() { return g_custom[1].z; }
float GetTerrainWetness() { return saturate(g_custom[2].x); }
float GetTerrainSnow() { return saturate(g_custom[2].y); }
float GetTerrainColorVariation() { return saturate(g_custom[2].z); }
float GetTerrainGrain() { return saturate(g_custom[2].w); }
float GetTerrainColorVariationSize() { return g_custom[3].x; }
float GetTerrainGrainSize() { return g_custom[3].y; }
uint GetTerrainWetnessMapIndex() { return (uint)g_custom[1].w; }
float GetTerrainWetnessDryOffset() { return saturate(g_custom[3].z); }
// 地形の濡れの絵の R の 1 あたりの段（C++ の kTerrainWetnessLevelsPerUnit と同じ。TerrainLayers.h。濡れの仕組みの wt1）
static const float TERRAIN_WETNESS_LEVELS_PER_UNIT = 120.0f;

// 濡れの絵の濡れ（0〜1。絵の値 − 乾いた分。番号 0 の間は読まずに 0。重みの絵と同じ UV。濡れの仕組みの wt1）
float SampleTerrainWetnessMapPS(float2 uv)
{
    const uint index = GetTerrainWetnessMapIndex();
    if (index == 0u)
    {
        return 0.0f;
    }
    const Texture2D wetnessMap = ResourceDescriptorHeap[index];
    const float stored = wetnessMap.SampleLevel(g_LinearClampSampler, uv, 0.0f).r * 255.0f / TERRAIN_WETNESS_LEVELS_PER_UNIT;
    return saturate(stored - GetTerrainWetnessDryOffset());
}
// 近景の粒の傾きを測る、ノイズの格子に対する隣の点の間（自分で決めた値）と、法線を揺らす強さの倍率と、粗さのむらの割合（どれも自分で決めた値。R3）
static const float TERRAIN_GRAIN_STEP = 0.35f;
static const float TERRAIN_GRAIN_NORMAL_SCALE = 0.6f;
static const float TERRAIN_GRAIN_ROUGHNESS_SCALE = 0.25f;
// 遠景の色むらの色相の揺れ（明るさのむらに対する割合。暖色と寒色に少しずらす。自分で決めた値。R3）
static const float3 TERRAIN_COLOR_VARIATION_TINT = float3(0.35f, 0.0f, -0.35f);

// 層 1 つを 1 つの貼り方で読んだ値
struct TerrainProjectionSample
{
    float3 baseColor;     // 基本色（線形の色。層の基本色を掛ける前）
    float3 surface;       // 詰めた絵の値（R 遮蔽、G 粗さ、B 高さ）
    float3 tangentNormal; // 接空間の法線（−1〜1 に直して、強さを掛けた物）
};

// 層の絵 3 枚を、1 つの貼り方（uv）で読む。画素ごとに変わる分かれ道の中で呼ぶので、ミップを選ぶ導関数（uvDx・uvDy）は、呼ぶ側が分かれ道の外で作って渡す。
// 絵の無い欄は、基本色 1、遮蔽 1・粗さ 1・高さ 0.5、平らな法線
TerrainProjectionSample SampleTerrainLayerPS(TerrainLayerValues layer, float2 uv, float2 uvDx, float2 uvDy)
{
    TerrainProjectionSample result;
    result.baseColor = 1.0f;
    result.surface = float3(1.0f, 1.0f, 0.5f);
    result.tangentNormal = float3(0.0f, 0.0f, 1.0f);
    if ((layer.Flags & TERRAIN_LAYER_FLAG_BASE_COLOR_TEXTURE) != 0u)
    {
        // 色の絵なので、読むと線形の値
        const Texture2D baseColorTexture = ResourceDescriptorHeap[NonUniformResourceIndex(layer.BaseColorTextureIndex)];
        result.baseColor = baseColorTexture.SampleGrad(g_LinearWrapSampler, uv, uvDx, uvDy).rgb;
    }
    if ((layer.Flags & TERRAIN_LAYER_FLAG_SURFACE_TEXTURE) != 0u)
    {
        const Texture2D surfaceTexture = ResourceDescriptorHeap[NonUniformResourceIndex(layer.SurfaceTextureIndex)];
        result.surface = surfaceTexture.SampleGrad(g_LinearWrapSampler, uv, uvDx, uvDy).rgb;
    }
    if ((layer.Flags & TERRAIN_LAYER_FLAG_NORMAL_TEXTURE) != 0u)
    {
        // データの絵なので、線形の値のまま（緑が上。glTF の決まり）
        const Texture2D normalTexture = ResourceDescriptorHeap[NonUniformResourceIndex(layer.NormalTextureIndex)];
        result.tangentNormal = normalTexture.SampleGrad(g_LinearWrapSampler, uv, uvDx, uvDy).xyz * 2.0f - 1.0f;
        result.tangentNormal.xy *= layer.NormalScale;
    }
    return result;
}

// 貼り方ごとに集めた接空間の法線（重み付きの和）を、その貼り方の UV の接ベクトルでワールドの法線に戻して、重みを掛ける（重み 0 の貼り方は 0 を返す）。
// 導関数を使うので、画素ごとに変わる分かれ道の外で呼ぶ
float3 ApplyTerrainProjectionNormalPS(float3 normal, float3 worldPosition, float2 uv, float3 tangentNormalSum, float weight)
{
    // 重み 0 の貼り方は、平らな法線で計算してから 0 を掛ける（0 のベクトルを長さ 1 にしない）
    const bool isUsed = weight > 0.0f;
    const float3 tangentNormal = isUsed ? tangentNormalSum / weight : float3(0.0f, 0.0f, 1.0f);
    return ApplyTangentNormalPS(normal, worldPosition, uv, tangentNormal) * (isUsed ? weight : 0.0f);
}

// 層を混ぜて、表面の値を作る（層の数が 1 以上の地形）
PbrSurface MakeTerrainSurfacePS(PS_IN In)
{
    const uint layerCount = GetTerrainLayerCount();
    const float faceSign = In.IsFrontFace ? 1.0f : -1.0f;
    const float3 frontNormal = normalize(In.WorldNormal);
    const float3 position = In.WorldPosition;
    // 絵のミップを選ぶ導関数は、画素ごとに変わる分かれ道の外で取る（2 × 2 の画素の組が、違う層を読むことがあるため）
    const float3 positionDx = ddx(position);
    const float3 positionDy = ddy(position);

    // 重み（層の数より上の成分は使わない。層の数は描く物ごとに同じ値なので、分かれ道の中で絵を読んでよい）
    const Texture2D weightMap0 = ResourceDescriptorHeap[GetTerrainWeightMap0Index()];
    const float4 weights0 = weightMap0.Sample(g_LinearClampSampler, In.TexCoord);
    float4 weights1 = 0.0f;
    if (layerCount > 4u)
    {
        const Texture2D weightMap1 = ResourceDescriptorHeap[GetTerrainWeightMap1Index()];
        weights1 = weightMap1.Sample(g_LinearClampSampler, In.TexCoord);
    }
    float weights[TERRAIN_MAX_LAYER_COUNT] = { weights0.r, weights0.g, weights0.b, weights0.a, weights1.r, weights1.g, weights1.b, weights1.a };
    for (uint layerIndex = 0u; layerIndex < TERRAIN_MAX_LAYER_COUNT; ++layerIndex)
    {
        weights[layerIndex] = layerIndex < layerCount ? weights[layerIndex] : 0.0f;
    }

    // 重みの大きい順に、混ぜる層を選ぶ（選んだ層は −1 にして、次の回に選ばない）
    uint selectedLayers[TERRAIN_BLEND_LAYER_COUNT];
    float selectedWeights[TERRAIN_BLEND_LAYER_COUNT];
    for (uint selectSlot = 0u; selectSlot < TERRAIN_BLEND_LAYER_COUNT; ++selectSlot)
    {
        uint bestLayer = 0u;
        float bestWeight = -1.0f;
        for (uint candidate = 0u; candidate < TERRAIN_MAX_LAYER_COUNT; ++candidate)
        {
            if (weights[candidate] > bestWeight)
            {
                bestLayer = candidate;
                bestWeight = weights[candidate];
            }
        }
        selectedLayers[selectSlot] = bestLayer;
        selectedWeights[selectSlot] = max(bestWeight, 0.0f);
        weights[bestLayer] = -1.0f;
    }
    // 何も塗っていない所（重みが全部 0）は、層 0 で塗る
    if (selectedWeights[0] <= 0.0f)
    {
        selectedLayers[0] = 0u;
        selectedWeights[0] = 1.0f;
    }

    // 細かい貼り方（高さの混ぜと三平面）を使う割合（視点から遠い所は 0）
    const float detailDistance = GetTerrainDetailDistance();
    const float viewDistance = distance(g_cameraPosition, position);
    const float detail = detailDistance > 0.0f ? saturate((detailDistance - viewDistance) / (detailDistance * TERRAIN_DETAIL_FADE_RATIO)) : 1.0f;
    // 三平面の重み（x = zy に貼る分、y = xz に貼る分、z = xy に貼る分。和は 1。遠い所は xz だけ）
    float3 triplanarWeights = pow(abs(frontNormal), TERRAIN_TRIPLANAR_SHARPNESS);
    triplanarWeights /= triplanarWeights.x + triplanarWeights.y + triplanarWeights.z;
    triplanarWeights.xz *= detail;
    triplanarWeights.xz = select(triplanarWeights.xz < TERRAIN_MIN_PROJECTION_WEIGHT, 0.0f, triplanarWeights.xz);
    triplanarWeights.y = 1.0f - triplanarWeights.x - triplanarWeights.z;

    // 選んだ層を読む（層ごとに、貼り方を混ぜた値と、貼り方ごとの接空間の法線を持つ）
    const StructuredBuffer<TerrainLayerValues> layers = ResourceDescriptorHeap[GetTerrainLayerBufferIndex()];
    float3 slotBaseColors[TERRAIN_BLEND_LAYER_COUNT];
    float3 slotSurfaces[TERRAIN_BLEND_LAYER_COUNT];
    float3 slotTangentNormalsX[TERRAIN_BLEND_LAYER_COUNT];
    float3 slotTangentNormalsY[TERRAIN_BLEND_LAYER_COUNT];
    float3 slotTangentNormalsZ[TERRAIN_BLEND_LAYER_COUNT];
    float3 slotProjectionWeights[TERRAIN_BLEND_LAYER_COUNT];
    float2 slotRoughnessMetallic[TERRAIN_BLEND_LAYER_COUNT];
    float slotLevels[TERRAIN_BLEND_LAYER_COUNT];
    float levelSum = 0.0f;
    [loop] for (uint sampleSlot = 0u; sampleSlot < TERRAIN_BLEND_LAYER_COUNT; ++sampleSlot)
    {
        slotBaseColors[sampleSlot] = 0.0f;
        slotSurfaces[sampleSlot] = 0.0f;
        slotTangentNormalsX[sampleSlot] = 0.0f;
        slotTangentNormalsY[sampleSlot] = 0.0f;
        slotTangentNormalsZ[sampleSlot] = 0.0f;
        slotProjectionWeights[sampleSlot] = 0.0f;
        slotRoughnessMetallic[sampleSlot] = 0.0f;
        slotLevels[sampleSlot] = 0.0f;
        if (selectedWeights[sampleSlot] > 0.0f)
        {
            const TerrainLayerValues layer = layers[selectedLayers[sampleSlot]];
            const float3 projectionWeights = (layer.Flags & TERRAIN_LAYER_FLAG_TRIPLANAR) != 0u ? triplanarWeights : float3(0.0f, 1.0f, 0.0f);
            float3 baseColor = 0.0f;
            float3 surface = 0.0f;
            // xz に貼る分（上を向いた面。三平面でない層は、これだけ）
            if (projectionWeights.y > 0.0f)
            {
                const TerrainProjectionSample projection = SampleTerrainLayerPS(layer, position.xz * layer.UvScale, positionDx.xz * layer.UvScale, positionDy.xz * layer.UvScale);
                baseColor += projection.baseColor * projectionWeights.y;
                surface += projection.surface * projectionWeights.y;
                slotTangentNormalsY[sampleSlot] = projection.tangentNormal * projectionWeights.y;
            }
            // zy に貼る分（x の向きの面。絵の上が、ワールドの上になるように、v は −y）
            if (projectionWeights.x > 0.0f)
            {
                const TerrainProjectionSample projection = SampleTerrainLayerPS(layer, float2(position.z, -position.y) * layer.UvScale, float2(positionDx.z, -positionDx.y) * layer.UvScale,
                    float2(positionDy.z, -positionDy.y) * layer.UvScale);
                baseColor += projection.baseColor * projectionWeights.x;
                surface += projection.surface * projectionWeights.x;
                slotTangentNormalsX[sampleSlot] = projection.tangentNormal * projectionWeights.x;
            }
            // xy に貼る分（z の向きの面）
            if (projectionWeights.z > 0.0f)
            {
                const TerrainProjectionSample projection = SampleTerrainLayerPS(layer, float2(position.x, -position.y) * layer.UvScale, float2(positionDx.x, -positionDx.y) * layer.UvScale,
                    float2(positionDy.x, -positionDy.y) * layer.UvScale);
                baseColor += projection.baseColor * projectionWeights.z;
                surface += projection.surface * projectionWeights.z;
                slotTangentNormalsZ[sampleSlot] = projection.tangentNormal * projectionWeights.z;
            }
            slotBaseColors[sampleSlot] = baseColor * layer.BaseColor;
            slotSurfaces[sampleSlot] = surface;
            slotProjectionWeights[sampleSlot] = projectionWeights;
            slotRoughnessMetallic[sampleSlot] = float2(layer.Roughness, layer.Metallic);
            // 高さの混ぜ: 重みに、高さで決まる倍率を掛ける（強さ 0 か、遠い所は、重みのまま）
            slotLevels[sampleSlot] = selectedWeights[sampleSlot] * exp2(TERRAIN_HEIGHT_BLEND_EXPONENT * layer.HeightBlend * detail * (surface.b * 2.0f - 1.0f));
            levelSum += slotLevels[sampleSlot];
        }
    }

    // 混ぜる（割合の和は 1。1 つ目の層の重みは 0 より大きく、倍率も 0 より大きいので、和は 0 にならない）
    float3 baseColor = 0.0f;
    float occlusion = 0.0f;
    float roughness = 0.0f;
    float metallic = 0.0f;
    float3 tangentNormalSumX = 0.0f;
    float3 tangentNormalSumY = 0.0f;
    float3 tangentNormalSumZ = 0.0f;
    float3 projectionWeightSum = 0.0f;
    for (uint blendSlot = 0u; blendSlot < TERRAIN_BLEND_LAYER_COUNT; ++blendSlot)
    {
        const float ratio = slotLevels[blendSlot] / levelSum;
        baseColor += slotBaseColors[blendSlot] * ratio;
        occlusion += slotSurfaces[blendSlot].r * ratio;
        roughness += slotSurfaces[blendSlot].g * slotRoughnessMetallic[blendSlot].x * ratio;
        metallic += slotRoughnessMetallic[blendSlot].y * ratio;
        tangentNormalSumX += slotTangentNormalsX[blendSlot] * ratio;
        tangentNormalSumY += slotTangentNormalsY[blendSlot] * ratio;
        tangentNormalSumZ += slotTangentNormalsZ[blendSlot] * ratio;
        projectionWeightSum += slotProjectionWeights[blendSlot] * ratio;
    }
    // 法線: 貼り方ごとに、その UV の接ベクトルでワールドに戻して足す（UV の向きだけが要るので、絵 1 枚ぶんの大きさは掛けない。貼り方の重みの和は 1）
    float3 normal = normalize(ApplyTerrainProjectionNormalPS(frontNormal, position, position.xz, tangentNormalSumY, projectionWeightSum.y) +
                                    ApplyTerrainProjectionNormalPS(frontNormal, position, float2(position.z, -position.y), tangentNormalSumX, projectionWeightSum.x) +
                                    ApplyTerrainProjectionNormalPS(frontNormal, position, float2(position.x, -position.y), tangentNormalSumZ, projectionWeightSum.z));

    // 遠景の色むら（R3。強さ 0 なら、値は変わらない）: ワールドの xz の値のノイズ（大小 2 回重ね）で、基本色の明るさと色相を少し揺らす（同じ絵の繰り返しを隠す）
    const float colorVariation = GetTerrainColorVariation();
    const float colorVariationSize = GetTerrainColorVariationSize();
    if (colorVariation > 0.0f && colorVariationSize > 0.0f)
    {
        const float3 variationPosition = float3(position.x, 0.0f, position.z) / colorVariationSize;
        const float brightness = (SampleValueNoisePS(variationPosition) * 2.0f + SampleValueNoisePS(variationPosition * 2.7f + 41.0f)) / 3.0f;
        const float hue = SampleValueNoisePS(variationPosition * 0.6f + 97.0f);
        baseColor *= max(1.0f + colorVariation * (brightness + hue * TERRAIN_COLOR_VARIATION_TINT), 0.0f);
    }
    // 近景の粒（R3。強さ 0 か、「切る距離」より遠い画素は、値は変わらない）: 細かい値のノイズの傾き（隣の 2 点を足して 3 回読む）で、法線と粗さを少し揺らす
    const float grain = GetTerrainGrain() * detail;
    const float grainSize = GetTerrainGrainSize();
    if (grain > 0.0f && grainSize > 0.0f)
    {
        const float3 grainPosition = position / grainSize;
        const float grainValue = SampleValueNoisePS(grainPosition);
        const float slopeX = (SampleValueNoisePS(grainPosition + float3(TERRAIN_GRAIN_STEP, 0.0f, 0.0f)) - grainValue) / TERRAIN_GRAIN_STEP;
        const float slopeZ = (SampleValueNoisePS(grainPosition + float3(0.0f, 0.0f, TERRAIN_GRAIN_STEP)) - grainValue) / TERRAIN_GRAIN_STEP;
        normal = normalize(normal - float3(slopeX, 0.0f, slopeZ) * (grain * TERRAIN_GRAIN_NORMAL_SCALE));
        roughness *= 1.0f + grainValue * grain * TERRAIN_GRAIN_ROUGHNESS_SCALE;
    }

    // 濡れ（0〜1）: 色を暗くして、粗さを下げる（水を含んだ土と石の見え方。0 なら、値は変わらない）。地形の全体の値と、濡れの絵（しぶき・水辺。濡れの仕組みの wt1）の
    // 大きい方
    const float wetness = max(GetTerrainWetness(), SampleTerrainWetnessMapPS(In.TexCoord));
    g_materialDebugWetness = wetness; // 表示の「濡れ」の値（濡れの仕組みの wt2）
    ApplySurfaceWetnessPS(baseColor, roughness, wetness);
    // 雪（0〜1）: 上を向いた面ほど白くなる（急な面には積もらない。面の向きは、層の凹凸によらない幾何の法線で見る）。積もった所は、金属と遮蔽を消し、
    // 下の層の凹凸をならす（0 なら、値は変わらない）
    const float snowCover = GetTerrainSnow() * saturate((frontNormal.y - TERRAIN_SNOW_MIN_UP) / (TERRAIN_SNOW_FULL_UP - TERRAIN_SNOW_MIN_UP));
    baseColor = lerp(baseColor, TERRAIN_SNOW_COLOR, snowCover);
    roughness = lerp(roughness, TERRAIN_SNOW_ROUGHNESS, snowCover);
    metallic = lerp(metallic, 0.0f, snowCover);
    occlusion = lerp(occlusion, 1.0f, snowCover);
    const float3 weatherNormal = snowCover > 0.0f ? normalize(lerp(normal, frontNormal, TERRAIN_SNOW_SMOOTHING * snowCover)) : normal;

    PbrSurface surface;
    surface.baseColor = float4(baseColor, 1.0f);
    // 裏の面（両面の Material）は、表の面の向きで作ってから、最後に向きを裏返す（Pbr と同じ）
    surface.normal = weatherNormal * faceSign;
    surface.geometricNormal = frontNormal * faceSign;
    surface.metallic = saturate(metallic);
    surface.roughness = roughness;
    surface.occlusion = occlusion;
    surface.emissive = 0.0f;
    return surface;
}

// 地形の画素の色（層の数が 0 なら、Material の PBR の欄で描く。重ね表示を、光を当てた後に混ぜる）
float4 ShadeTerrainPixelPS(PS_IN In)
{
    // まとめた描画のインスタンスの番号（影を受ける印と色分けの番号を、自分の物の表から読む。DOD-2a の ②。地形は今はまとめて描かれないので 0）
    g_objectInstance = In.ObjectInstance;
    g_debugMeshletKey = In.DebugLodKey >> MATERIAL_DEBUG_MESHLET_KEY_SHIFT; // 「塊」の色分けの番号（上の 24 ビット。DOD-2 の ⑫a）
    float4 result;
    // 層の数と重ね表示の濃さは、描く物ごとに同じ値なので、分かれ道の中で絵を読んでよい
    if (GetTerrainLayerCount() == 0u)
    {
        // 標準の Pbr の main と同じ（テクスチャの色 × 基本色、切り抜き、Material の PBR の欄の光の式）
        float4 albedo = GetBaseColorTexture().Sample(g_LinearWrapSampler, In.TexCoord) * g_baseColor;
        albedo.a = ApplyAlphaCutoutPS(albedo.a);
        result = ShadePbrPixelPS(In, albedo);
    }
    else
    {
        result = ShadePbrSurfacePS(MakeTerrainSurfacePS(In), In.WorldPosition);
    }
    const float overlayStrength = GetTerrainOverlayStrength();
    if (overlayStrength > 0.0f && !IsMaterialDebugViewActive())
    {
        // 色の絵なので、読むと線形の値。A は濃さ
        const Texture2D overlayMap = ResourceDescriptorHeap[GetTerrainOverlayMapIndex()];
        const float4 overlay = overlayMap.Sample(g_LinearClampSampler, In.TexCoord);
        result.rgb = lerp(result.rgb, overlay.rgb, saturate(overlay.a * overlayStrength));
    }
    return result;
}

#if ENGINE_TERRAIN_PIXEL_DEFINE_MAIN
float4 main(PS_IN In) : SV_TARGET
{
    return ShadeTerrainPixelPS(In);
}
#endif

#endif // ENGINE_TERRAIN_PIXEL_HLSLI
