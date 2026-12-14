// パストレース（Debug の「表示」の描き方。PT1〜）の場面の読み方: 場面の TLAS にレイを飛ばし（RayQuery。切り抜きは候補の loop で決める）、当たった三角形の
// 頂点（位置・法線・UV）と材質の表の行（幾何の表の m_pad の番号）から、表面の値を作る。PathTraceCS.hlsl だけが include する。
// - 幾何の表（RaytracingGeometryEntry の 32 バイト）は ShaderConstants.h の struct と Shadow.hlsli と同じ並び。材質の表（PathTraceMaterial の 128 バイト）は
//   PathTraceConstants.h と同じ並び。どちらかを変えたら、同じコミットでここも直す。
// - 表面の値の式は、PbrPixel.hlsli の MakeMaterialPbrSurfacePS（Pbr）と LitPixel・ToonPixel の基本色と同じ。式だけの部分は PbrSurfaceMath.hlsli と
//   SurfaceWetness.hlsli を共有する。違いは、テクスチャを SampleLevel のミップ 0 で読むこと（画面の導関数が無い。ジッターで画素の中の平均になる）と、
//   法線マップの接ベクトルを、画面の導関数でなく三角形の辺と UV の差で作ること。
// - PT1 の範囲: 不透明の列の物だけ（透明は PT7）。スキンの物の法線と UV は、元の Mesh の頂点を読む（動いた後の法線は PT7）。
// - 光（太陽・点・スポット）と影のレイは PathTraceLighting.hlsli（PT2）。
#ifndef ENGINE_PATH_TRACE_SCENE_HLSLI
#define ENGINE_PATH_TRACE_SCENE_HLSLI

#include "ColorSpace.hlsli"
#include "Common.hlsli"
#include "PathTrace.hlsli"
#include "PbrSurfaceMath.hlsli"
#include "SurfaceWetness.hlsli"

// レイの長さ（場面の大きさより長ければよい）
static const float PATH_TRACE_RAY_MAX_DISTANCE = 100000.0f;
// カメラのレイが当たるインスタンスのマスク（不透明の列の全部の物。Common.hlsli の RAYTRACING_INSTANCE_MASK_OCCLUSION と同じ値）
static const uint PATH_TRACE_INSTANCE_MASK = 0x02;
// 幾何の表（RaytracingGeometryEntry）
static const uint PATH_TRACE_GEOMETRY_ENTRY_SIZE = 32;
static const uint PATH_TRACE_GEOMETRY_OPAQUE = 0;
static const uint PATH_TRACE_GEOMETRY_CUTOUT = 1;
static const uint PATH_TRACE_GEOMETRY_NO_SHADOW = 2; // 不透明の列で描かないサブメッシュ（当たりにしない）
// 頂点（VertexPositionNormalTexture の 32 バイト。位置 0、法線 12、UV 24）
static const uint PATH_TRACE_VERTEX_SIZE = 32;
static const uint PATH_TRACE_VERTEX_NORMAL_OFFSET = 12;
static const uint PATH_TRACE_VERTEX_TEXCOORD_OFFSET = 24;
// 材質の表（PathTraceMaterial の 128 バイト。C++ の PathTraceMaterialKind と kPathTraceMaterialFlag* と同じ値）
static const uint PATH_TRACE_MATERIAL_SIZE = 128;
static const uint PATH_TRACE_NO_MATERIAL = 0xFFFFFFFFu;
static const uint PATH_TRACE_MATERIAL_KIND_PBR = 0;
static const uint PATH_TRACE_MATERIAL_KIND_DIFFUSE = 1;
static const uint PATH_TRACE_MATERIAL_FLAG_UNLIT = 1u << 0;
static const uint PATH_TRACE_MATERIAL_FLAG_NORMAL_MAP = 1u << 1;
static const uint PATH_TRACE_MATERIAL_FLAG_DOUBLE_SIDED = 1u << 2;
static const uint PATH_TRACE_MATERIAL_FLAG_TRIPLANAR = 1u << 3;
static const uint PATH_TRACE_MATERIAL_FLAG_MOSS = 1u << 4;
static const uint PATH_TRACE_MATERIAL_FLAG_WET = 1u << 5;
static const uint PATH_TRACE_MATERIAL_FLAG_EMISSION_ALPHA_MASK = 1u << 6;

// 材質の表の 1 行（C++ の PathTraceMaterial）
struct PathTraceMaterial
{
    uint kind;
    uint flags;
    uint baseColorTexture;
    uint normalTexture;
    uint metallicRoughnessTexture;
    uint emissiveTexture;
    uint mossTexture;
    float alphaCutoff;
    float4 baseColor;
    float3 emissive; // Pbr: 発光の色 × 強さ。Diffuse: x が強さ
    float normalScale;
    float metallic;
    float roughness;
    float triplanarTileSize;
    float mossAmount;
    float3 mossColor;
    float mossRoughness;
    float mossUpStart;
    float mossUpFull;
    float mossNoiseScale;
    float mossNoiseStrength;
    float wetBelowY;
    float wetFade;
};

// 当たった点の表面の値（PbrPixel.hlsli の PbrSurface と同じ意味。値を出す「出す物」の元）
struct PathTraceSurface
{
    float3 baseColor;       // 基本色（線形）
    float3 normal;          // 法線（長さ 1。法線マップの後。Pbr の裏の面は裏返した後）
    float3 geometricNormal; // 頂点の法線（長さ 1。法線マップの前。Pbr の裏の面は裏返した後）
    float metallic;
    float roughness;        // 粗さ（下限で収める前）
    float3 emissive;        // 発光（線形）
    bool isUnlit;           // 光を当てない（基本色をそのまま返す）
    bool isPbr;             // Pbr の材質か（鏡面がある。PT2）。false は Diffuse の形（拡散だけ）
    bool isFrontFace;       // 表の面に当たったか（Diffuse の形の経路で、裏の面なら法線を裏返す。PT3）
};

// 材質の表の行を読む（アップロードのリング全体の生の SRV から、バイトの位置で）
PathTraceMaterial LoadPathTraceMaterial(uint index)
{
    const ByteAddressBuffer ring = ResourceDescriptorHeap[g_ptUploadRingIndex];
    const uint base = g_ptMaterialTableOffset + index * PATH_TRACE_MATERIAL_SIZE;
    const uint4 header0 = ring.Load4(base);
    const uint4 header1 = ring.Load4(base + 16);
    const float4 values0 = asfloat(ring.Load4(base + 32));
    const float4 values1 = asfloat(ring.Load4(base + 48));
    const float4 values2 = asfloat(ring.Load4(base + 64));
    const float4 values3 = asfloat(ring.Load4(base + 80));
    const float4 values4 = asfloat(ring.Load4(base + 96));
    const float4 values5 = asfloat(ring.Load4(base + 112));
    PathTraceMaterial material;
    material.kind = header0.x;
    material.flags = header0.y;
    material.baseColorTexture = header0.z;
    material.normalTexture = header0.w;
    material.metallicRoughnessTexture = header1.x;
    material.emissiveTexture = header1.y;
    material.mossTexture = header1.z;
    material.alphaCutoff = asfloat(header1.w);
    material.baseColor = values0;
    material.emissive = values1.xyz;
    material.normalScale = values1.w;
    material.metallic = values2.x;
    material.roughness = values2.y;
    material.triplanarTileSize = values2.z;
    material.mossAmount = values2.w;
    material.mossColor = values3.xyz;
    material.mossRoughness = values3.w;
    material.mossUpStart = values4.x;
    material.mossUpFull = values4.y;
    material.mossNoiseScale = values4.z;
    material.mossNoiseStrength = values4.w;
    material.wetBelowY = values5.x;
    material.wetFade = values5.y;
    return material;
}

// テクスチャを番号で引いて、ミップ 0 で読む（番号は当たった物ごとに違うので NonUniformResourceIndex で包む）
float4 SamplePathTraceTexture(uint textureIndex, float2 uv)
{
    const Texture2D source = ResourceDescriptorHeap[NonUniformResourceIndex(textureIndex)];
    return source.SampleLevel(g_LinearWrapSampler, uv, 0.0f); // s0（PathTracePass の計算のルートシグネチャの static sampler。Common.hlsli と同じ番号）
}

// 絵を三平面で読む（PbrPixel.hlsli の SampleTriplanarPS のミップ 0 の形）
float4 SamplePathTraceTriplanar(uint textureIndex, float3 position, float3 weights, float scale)
{
    float2 uvX;
    float2 uvY;
    float2 uvZ;
    MakeTriplanarUvsPS(position, scale, uvX, uvY, uvZ);
    return SamplePathTraceTexture(textureIndex, uvX) * weights.x + SamplePathTraceTexture(textureIndex, uvY) * weights.y +
        SamplePathTraceTexture(textureIndex, uvZ) * weights.z;
}

// 幾何の表の 1 つ（entry: x 種類、y 基本色のテクスチャの番号、z 頂点の生の SRV の番号、w インデックスの生の SRV の番号。values: x 最初のインデックス、
// y 基本色のアルファ、z 切り抜きの境目、w 材質の表の番号（m_pad））
void LoadPathTraceGeometryEntry(uint entryIndex, out uint4 entry, out uint4 values)
{
    const ByteAddressBuffer table = ResourceDescriptorHeap[g_ptGeometryTableIndex];
    entry = table.Load4(entryIndex * PATH_TRACE_GEOMETRY_ENTRY_SIZE);
    values = table.Load4(entryIndex * PATH_TRACE_GEOMETRY_ENTRY_SIZE + 16);
}

// 三角形の 3 つの頂点の番号
uint3 LoadPathTraceTriangleIndices(uint4 entry, uint4 values, uint primitiveIndex)
{
    const ByteAddressBuffer indices = ResourceDescriptorHeap[NonUniformResourceIndex(entry.w)];
    return indices.Load3((values.x + primitiveIndex * 3) * 4);
}

// 重心の重み（barycentrics は 2 つ目と 3 つ目の頂点の重み）
float3 MakePathTraceBarycentricWeights(float2 barycentrics)
{
    return float3(1.0f - barycentrics.x - barycentrics.y, barycentrics.x, barycentrics.y);
}

// 不透明でない候補の三角形を当たりにするか（Shadow.hlsli の IsShadowCandidateHitPS と同じ式。切り抜きは基本色のアルファと境目で決め、影を落とさない
// サブメッシュ（不透明の列で描かない物）は当たりにしない）
bool IsPathTraceCandidateHit(uint entryIndex, uint primitiveIndex, float2 barycentrics)
{
    uint4 entry;
    uint4 values;
    LoadPathTraceGeometryEntry(entryIndex, entry, values);
    bool isHit = entry.x == PATH_TRACE_GEOMETRY_OPAQUE;
    if (entry.x == PATH_TRACE_GEOMETRY_CUTOUT)
    {
        const ByteAddressBuffer vertices = ResourceDescriptorHeap[NonUniformResourceIndex(entry.z)];
        const uint3 triangleIndices = LoadPathTraceTriangleIndices(entry, values, primitiveIndex);
        const float3 weights = MakePathTraceBarycentricWeights(barycentrics);
        const float2 uv = asfloat(vertices.Load2(triangleIndices.x * PATH_TRACE_VERTEX_SIZE + PATH_TRACE_VERTEX_TEXCOORD_OFFSET)) * weights.x +
            asfloat(vertices.Load2(triangleIndices.y * PATH_TRACE_VERTEX_SIZE + PATH_TRACE_VERTEX_TEXCOORD_OFFSET)) * weights.y +
            asfloat(vertices.Load2(triangleIndices.z * PATH_TRACE_VERTEX_SIZE + PATH_TRACE_VERTEX_TEXCOORD_OFFSET)) * weights.z;
        const float alpha = SamplePathTraceTexture(entry.y, uv).a * asfloat(values.y);
        isHit = alpha >= asfloat(values.z);
    }
    return isHit;
}

// 候補の面が見えるか（表の面か、両面の材質。材質の無い物は IsPathTraceCandidateHit が落とすので、ここでは通す）
bool IsPathTraceCandidateFaceVisible(uint entryIndex, bool isFrontFace)
{
    if (isFrontFace)
    {
        return true;
    }
    const ByteAddressBuffer table = ResourceDescriptorHeap[g_ptGeometryTableIndex];
    const uint materialIndex = table.Load(entryIndex * PATH_TRACE_GEOMETRY_ENTRY_SIZE + 28);
    if (materialIndex >= g_ptMaterialCount)
    {
        return true;
    }
    const ByteAddressBuffer ring = ResourceDescriptorHeap[g_ptUploadRingIndex];
    const uint flags = ring.Load(g_ptMaterialTableOffset + materialIndex * PATH_TRACE_MATERIAL_SIZE + 4);
    return (flags & PATH_TRACE_MATERIAL_FLAG_DOUBLE_SIDED) != 0u;
}

// 当たった三角形の値（ワールドの頂点の位置と、重心で補間した法線と UV）
struct PathTraceTriangle
{
    float3 positions[3]; // ワールドの位置（元の Mesh の頂点。スキンの物は休みの姿勢）
    float3 normal;       // 補間した頂点の法線（ワールド。長さ 1）
    float2 texCoords[3];
    float2 texCoord;     // 補間した UV
    uint materialIndex;  // 材質の表の番号（無ければ PATH_TRACE_NO_MATERIAL）
    uint entryIndex;     // 幾何の表の番号（幾何ごとの濡れの表を引く。濡れの仕組みの wt5）
};

// 当たった三角形の頂点を読む。objectToWorld と worldToObject は、そのインスタンスの行列（RayQuery の Committed*3x4）
PathTraceTriangle LoadPathTraceTriangle(uint entryIndex, uint primitiveIndex, float2 barycentrics, float3x4 objectToWorld, float3x4 worldToObject)
{
    uint4 entry;
    uint4 values;
    LoadPathTraceGeometryEntry(entryIndex, entry, values);
    const ByteAddressBuffer vertices = ResourceDescriptorHeap[NonUniformResourceIndex(entry.z)];
    const uint3 triangleIndices = LoadPathTraceTriangleIndices(entry, values, primitiveIndex);
    const float3 weights = MakePathTraceBarycentricWeights(barycentrics);
    PathTraceTriangle result;
    float3 normal = 0.0f;
    result.texCoord = 0.0f;
    [unroll]
    for (uint corner = 0; corner < 3; ++corner)
    {
        const uint offset = triangleIndices[corner] * PATH_TRACE_VERTEX_SIZE;
        const float3 position = asfloat(vertices.Load3(offset));
        result.positions[corner] = mul(objectToWorld, float4(position, 1.0f));
        normal += asfloat(vertices.Load3(offset + PATH_TRACE_VERTEX_NORMAL_OFFSET)) * weights[corner];
        result.texCoords[corner] = asfloat(vertices.Load2(offset + PATH_TRACE_VERTEX_TEXCOORD_OFFSET));
        result.texCoord += result.texCoords[corner] * weights[corner];
    }
    // 法線は、ワールドからモデルへの行列の転置で戻す（一様でない拡大にも正しい向き）
    result.normal = normalize(mul(normal, (float3x3)worldToObject));
    result.materialIndex = values.w;
    result.entryIndex = entryIndex;
    return result;
}

// 幾何ごとの濡れ（x 濡れ、y 吸い込み、z 濡れの粗さ、w くぼみの水。C++ の PathTraceWetness。表の無いフレームと、表の外の番号は 0。濡れの仕組みの wt5）
float4 LoadPathTraceWetness(uint entryIndex)
{
    if (entryIndex >= g_ptWetnessCount)
    {
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    }
    ByteAddressBuffer ring = ResourceDescriptorHeap[g_ptUploadRingIndex];
    return asfloat(ring.Load4(g_ptWetnessTableOffset + entryIndex * 16u));
}

// 物の濡れ（ラスターの SurfaceWetness.hlsli と同じ式。頂点の水・筋と水滴・くぼみの水は写さない）の材質の濡れの見え方
SurfaceWaterResponse MakePathTraceWaterResponse(float4 wet)
{
    SurfaceWaterResponse response;
    response.porosity = wet.y;
    response.wetRoughness = wet.z;
    response.puddle = wet.w;
    response.streak = 0.0f;
    return response;
}

// 三平面の法線マップ（PbrPixel.hlsli の ApplyTriplanarNormalMapPS と同じ式。貼り方ごとの UV は位置の 1 次式なので、三角形の頂点の UV の差で接ベクトルを作る）
float3 ApplyPathTraceTriplanarNormalMap(PathTraceMaterial material, PathTraceTriangle hit, float3 normal, float3 position, float3 weights, float scale)
{
    const float3 edge1 = hit.positions[1] - hit.positions[0];
    const float3 edge2 = hit.positions[2] - hit.positions[0];
    float2 uvX[3];
    float2 uvY[3];
    float2 uvZ[3];
    [unroll]
    for (uint corner = 0; corner < 3; ++corner)
    {
        MakeTriplanarUvsPS(hit.positions[corner], scale, uvX[corner], uvY[corner], uvZ[corner]);
    }
    float2 hitX;
    float2 hitY;
    float2 hitZ;
    MakeTriplanarUvsPS(position, scale, hitX, hitY, hitZ);
    float3 tangentX = SamplePathTraceTexture(material.normalTexture, hitX).xyz * 2.0f - 1.0f;
    float3 tangentY = SamplePathTraceTexture(material.normalTexture, hitY).xyz * 2.0f - 1.0f;
    float3 tangentZ = SamplePathTraceTexture(material.normalTexture, hitZ).xyz * 2.0f - 1.0f;
    tangentX.xy *= material.normalScale;
    tangentY.xy *= material.normalScale;
    tangentZ.xy *= material.normalScale;
    return normalize(ApplyTangentFrame(normal, edge1, edge2, uvX[1] - uvX[0], uvX[2] - uvX[0], tangentX) * weights.x +
                     ApplyTangentFrame(normal, edge1, edge2, uvY[1] - uvY[0], uvY[2] - uvY[0], tangentY) * weights.y +
                     ApplyTangentFrame(normal, edge1, edge2, uvZ[1] - uvZ[0], uvZ[2] - uvZ[0], tangentZ) * weights.z);
}

// 当たった点の表面の値（Pbr は PbrPixel.hlsli の MakeMaterialPbrSurfacePS と ApplyMossAndWetnessPS、Lit と Toon は基本色と Emission.hlsli の発光）。
// position はワールドの位置、isFrontFace は表の面に当たったか
PathTraceSurface MakePathTraceSurface(PathTraceMaterial material, PathTraceTriangle hit, float3 position, bool isFrontFace)
{
    PathTraceSurface surface;
    surface.isUnlit = (material.flags & PATH_TRACE_MATERIAL_FLAG_UNLIT) != 0u;
    surface.isPbr = material.kind == PATH_TRACE_MATERIAL_KIND_PBR;
    surface.isFrontFace = isFrontFace;
    const float3 frontNormal = hit.normal;
    if (material.kind != PATH_TRACE_MATERIAL_KIND_PBR)
    {
        // Lit・Toon・Game のシェーダー・地形: 基本色の絵 × 基本色。法線は頂点の法線（裏返さない）。発光は 基本色 × 絵 × 強さ（× 絵のアルファ）
        const float4 texColor = SamplePathTraceTexture(material.baseColorTexture, hit.texCoord);
        surface.baseColor = texColor.rgb * material.baseColor.rgb;
        surface.normal = frontNormal;
        surface.geometricNormal = frontNormal;
        surface.metallic = 0.0f;
        surface.roughness = 0.0f;
        const float mask = (material.flags & PATH_TRACE_MATERIAL_FLAG_EMISSION_ALPHA_MASK) != 0u ? texColor.a : 1.0f;
        surface.emissive = material.baseColor.rgb * texColor.rgb * (material.emissive.x * mask);
        // 物の濡れ（Lit の暗さと彩度。ラスターの LitPixel.hlsli と同じ割合。Toon の弱めの暗さは区別しない。濡れの仕組みの wt5）
        const float4 wet = LoadPathTraceWetness(hit.entryIndex);
        if (wet.x > 0.0f && !surface.isUnlit)
        {
            surface.baseColor = ApplySurfaceWaterColorPS(surface.baseColor, wet.x, MakePathTraceWaterResponse(wet), SURFACE_WET_DARKENING);
        }
        return surface;
    }
    // Pbr: 表の面の向きで法線を作り、裏の面は最後に向きを裏返す
    const float faceSign = isFrontFace ? 1.0f : -1.0f;
    const bool isTriplanar = (material.flags & PATH_TRACE_MATERIAL_FLAG_TRIPLANAR) != 0u;
    const float3 triplanarWeights = ComputeTriplanarWeightsPS(frontNormal);
    const float triplanarScale = isTriplanar ? 1.0f / material.triplanarTileSize : 1.0f;
    const float4 baseColor = isTriplanar ? SamplePathTraceTriplanar(material.baseColorTexture, position, triplanarWeights, triplanarScale)
                                         : SamplePathTraceTexture(material.baseColorTexture, hit.texCoord);
    surface.baseColor = baseColor.rgb * material.baseColor.rgb;
    float3 normal = frontNormal;
    if ((material.flags & PATH_TRACE_MATERIAL_FLAG_NORMAL_MAP) != 0u)
    {
        if (isTriplanar)
        {
            normal = ApplyPathTraceTriplanarNormalMap(material, hit, frontNormal, position, triplanarWeights, triplanarScale);
        }
        else
        {
            float3 tangentNormal = SamplePathTraceTexture(material.normalTexture, hit.texCoord).xyz * 2.0f - 1.0f;
            tangentNormal.xy *= material.normalScale;
            normal = ApplyTangentFrame(frontNormal, hit.positions[1] - hit.positions[0], hit.positions[2] - hit.positions[0], hit.texCoords[1] - hit.texCoords[0],
                hit.texCoords[2] - hit.texCoords[0], tangentNormal);
        }
    }
    surface.normal = normal * faceSign;
    surface.geometricNormal = frontNormal * faceSign;
    const float4 metallicRoughness = isTriplanar ? SamplePathTraceTriplanar(material.metallicRoughnessTexture, position, triplanarWeights, triplanarScale)
                                                 : SamplePathTraceTexture(material.metallicRoughnessTexture, hit.texCoord);
    surface.metallic = saturate(material.metallic * metallicRoughness.b);
    surface.roughness = material.roughness * metallicRoughness.g;
    surface.emissive = material.emissive * SamplePathTraceTexture(material.emissiveTexture, hit.texCoord).rgb;
    // 苔と濡れ（PbrPixel.hlsli の ApplyMossAndWetnessPS と同じ式）
    if ((material.flags & PATH_TRACE_MATERIAL_FLAG_MOSS) != 0u)
    {
        const float up = (surface.geometricNormal.y + surface.normal.y) * 0.5f;
        const float coverage = ComputeMossCoverage(up, position, material.mossUpStart, material.mossUpFull, material.mossNoiseScale, material.mossNoiseStrength,
            material.mossAmount);
        const float tileSize = isTriplanar ? material.triplanarTileSize : PBR_MOSS_DEFAULT_TILE_SIZE;
        const float3 mossColor = material.mossColor * SamplePathTraceTriplanar(material.mossTexture, position, triplanarWeights, 1.0f / tileSize).rgb;
        surface.baseColor = lerp(surface.baseColor, mossColor, coverage);
        surface.roughness = lerp(surface.roughness, material.mossRoughness, coverage);
        surface.metallic = lerp(surface.metallic, 0.0f, coverage);
        surface.normal = normalize(lerp(surface.normal, surface.geometricNormal, coverage * PBR_MOSS_SMOOTHING));
    }
    if ((material.flags & PATH_TRACE_MATERIAL_FLAG_WET) != 0u)
    {
        const float wetness = ComputeWetBelowAmount(position.y, material.wetBelowY, material.wetFade);
        float3 wetBaseColor = surface.baseColor;
        float wetRoughness = surface.roughness;
        ApplySurfaceWetnessPS(wetBaseColor, wetRoughness, wetness);
        surface.baseColor = wetBaseColor;
        surface.roughness = wetRoughness;
    }
    // 物の濡れ（PbrPixel.hlsli の MakeMaterialPbrSurfacePS の ApplySurfaceWaterPS と同じ式。遮蔽の絵は持たないので 1（くぼみの水は出ない）。濡れの仕組みの wt5）
    const float4 wet = LoadPathTraceWetness(hit.entryIndex);
    if (wet.x > 0.0f)
    {
        float3 wetBaseColor = surface.baseColor;
        float wetRoughness = surface.roughness;
        float3 wetNormal = surface.normal;
        ApplySurfaceWaterPS(wetBaseColor, wetRoughness, wetNormal, surface.geometricNormal, surface.metallic, 1.0f, wet.x, MakePathTraceWaterResponse(wet));
        surface.baseColor = wetBaseColor;
        surface.roughness = wetRoughness;
        surface.normal = wetNormal;
    }
    return surface;
}

// 当たり（hit が当たったか。当たったら surface と position に値を入れる）
struct PathTraceHit
{
    bool isHit;
    float3 position;
    float3 faceNormal; // 三角形の面の法線（ワールド。長さ 1。向きは巻きと行列で変わるので、表裏には使わない。影のレイの始点を離す軸。PT2）
    PathTraceSurface surface;
};

// レイを場面に飛ばし、いちばん近い当たりの表面の値を作る（切り抜きは候補の loop で決める。材質の無い当たりは外れにする）
PathTraceHit TracePathTraceRay(float3 origin, float3 direction)
{
    const RaytracingAccelerationStructure scene = ResourceDescriptorHeap[g_ptSceneIndex];
    RayDesc ray;
    ray.Origin = origin;
    ray.TMin = 0.0f;
    ray.Direction = direction;
    ray.TMax = PATH_TRACE_RAY_MAX_DISTANCE;
    // 不透明の物も候補にして（FORCE_NON_OPAQUE）、片面の材質の裏の面を落とす（ラスターが裏を消すのと同じ。TLAS は影・AO と共用なので、旗は変えない）
    RayQuery<RAY_FLAG_FORCE_NON_OPAQUE> query;
    query.TraceRayInline(scene, RAY_FLAG_FORCE_NON_OPAQUE, PATH_TRACE_INSTANCE_MASK, ray);
    while (query.Proceed())
    {
        if (query.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE &&
            IsPathTraceCandidateFaceVisible(query.CandidateInstanceID() + query.CandidateGeometryIndex(), query.CandidateTriangleFrontFace()) &&
            IsPathTraceCandidateHit(query.CandidateInstanceID() + query.CandidateGeometryIndex(), query.CandidatePrimitiveIndex(), query.CandidateTriangleBarycentrics()))
        {
            query.CommitNonOpaqueTriangleHit();
        }
    }
    PathTraceHit result;
    result.isHit = false;
    result.position = 0.0f;
    result.faceNormal = float3(0.0f, 1.0f, 0.0f);
    result.surface = (PathTraceSurface)0;
    if (query.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
    {
        return result;
    }
    const PathTraceTriangle hit = LoadPathTraceTriangle(query.CommittedInstanceID() + query.CommittedGeometryIndex(), query.CommittedPrimitiveIndex(),
        query.CommittedTriangleBarycentrics(), query.CommittedObjectToWorld3x4(), query.CommittedWorldToObject3x4());
    if (hit.materialIndex >= g_ptMaterialCount)
    {
        return result;
    }
    result.isHit = true;
    result.position = origin + direction * query.CommittedRayT();
    // 面の法線（潰れた三角形は頂点の法線で代える）
    const float3 faceCross = cross(hit.positions[1] - hit.positions[0], hit.positions[2] - hit.positions[0]);
    const float faceLengthSq = dot(faceCross, faceCross);
    result.faceNormal = faceLengthSq > 0.0f ? faceCross * rsqrt(faceLengthSq) : hit.normal;
    result.surface = MakePathTraceSurface(LoadPathTraceMaterial(hit.materialIndex), hit, result.position, query.CommittedTriangleFrontFace());
    return result;
}

#endif // ENGINE_PATH_TRACE_SCENE_HLSLI
