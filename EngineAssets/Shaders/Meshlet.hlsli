// メッシュシェーダー（OutlineMS、OutlineSkinnedMS）が、MeshletBuffer（b10。Common.hlsli）の番号で Bindless に引く物の読み方（7b）。
// C++ の Meshlets.h（メッシュレットの形）と MeshletResources（バッファと生の SRV）、OutlinePass（b10 に書く）と対応する。
// どのバッファも ByteAddressBuffer（生の SRV。4 バイトずつ）で、頂点の番号 × 1 つ分のバイトの位置で読む。
#ifndef ENGINE_MESHLET_HLSLI
#define ENGINE_MESHLET_HLSLI

#include "Common.hlsli"

// OutlineMS / OutlineSkinnedMS は numthreads(128) のスレッドが頂点と三角形を 1 回ずつ書くので、上限は 128 以下（C++ の Meshlets.h の static_assert と対。
// 超えた分は誰も書かず、文も出ずに三角形が欠ける）
_Static_assert(MESHLET_MAX_VERTICES <= 128 && MESHLET_MAX_TRIANGLES <= 128, "the mesh shaders write each vertex and triangle once with 128 threads.");

// メッシュレット 1 つ（C++ の Meshlet（Meshlets.h）と同じ 16 バイト）
struct Meshlet
{
    uint VertexOffset;   // 頂点の番号の表の中の、このメッシュレットの頭
    uint VertexCount;    // 頂点の数（1〜MESHLET_MAX_VERTICES）
    uint TriangleOffset; // 三角形の表の中の、このメッシュレットの頭
    uint TriangleCount;  // 三角形の数（1〜MESHLET_MAX_TRIANGLES）
};

// 1 頂点分のバイト（C++ の VertexPositionNormalTexture（32）、VertexOutlineNormal（16）、VertexSkinWeights（24）、頂点モーフの差分の float3（12）、倍率の float（4））
static const uint MESHLET_VERTEX_STRIDE = 32;
static const uint MESHLET_OUTLINE_NORMAL_STRIDE = 16;
static const uint MESHLET_SKIN_WEIGHT_STRIDE = 24;
static const uint MESHLET_MORPH_OFFSET_STRIDE = 12;
static const uint MESHLET_OUTLINE_SCALE_STRIDE = 4;

ByteAddressBuffer GetMeshletTable() { return ResourceDescriptorHeap[g_meshletTableIndex]; }
ByteAddressBuffer GetMeshletVertexBuffer() { return ResourceDescriptorHeap[g_meshletVertexBufferIndex]; }
ByteAddressBuffer GetMeshletOutlineNormalBuffer() { return ResourceDescriptorHeap[g_meshletOutlineNormalIndex]; }

// メッシュレットの表の meshletIndex 番目（OutlinePass が置いた g_meshletFirst に SV_GroupID を足した番号）
Meshlet LoadMeshlet(uint meshletIndex)
{
    const uint4 values = GetMeshletTable().Load4(meshletIndex * 16);
    Meshlet meshlet;
    meshlet.VertexOffset = values.x;
    meshlet.VertexCount = values.y;
    meshlet.TriangleOffset = values.z;
    meshlet.TriangleCount = values.w;
    return meshlet;
}

// 頂点の番号の表の slot 番目（Meshlet.VertexOffset + メッシュレットの中の局所の番号）→ Mesh の頂点の番号
uint LoadMeshletVertexIndex(uint slot) { return GetMeshletTable().Load(g_meshletVertexIndexOffset + slot * 4); }

// 三角形の表の slot 番目（Meshlet.TriangleOffset + メッシュレットの中の番号）→ 局所の番号 3 つ（C++ の PackMeshletTriangle と対。8 ビットずつ）
uint3 LoadMeshletTriangle(uint slot)
{
    const uint packed = GetMeshletTable().Load(g_meshletTriangleOffset + slot * 4);
    return uint3(packed & 0xFF, (packed >> 8) & 0xFF, (packed >> 16) & 0xFF);
}

// Mesh の頂点（VertexPositionNormalTexture）の位置と法線（モデルの空間。入力アセンブラーの POSITION0 と NORMAL0 と同じ値）
float3 LoadMeshletVertexPosition(uint vertexIndex) { return asfloat(GetMeshletVertexBuffer().Load3(vertexIndex * MESHLET_VERTEX_STRIDE)); }
float3 LoadMeshletVertexNormal(uint vertexIndex) { return asfloat(GetMeshletVertexBuffer().Load3(vertexIndex * MESHLET_VERTEX_STRIDE + 12)); }

// 頂点ごとの輪郭線の倍率（スロット 1 の OUTLINESCALE0 と同じ値。倍率を持たない Mesh（MESHLET_NO_BUFFER）は、頂点シェーダーの道のストライド 0 の 1.0 と同じく 1.0）
float LoadMeshletOutlineScale(uint vertexIndex)
{
    if (g_meshletOutlineScaleIndex == MESHLET_NO_BUFFER)
    {
        return 1.0f;
    }
    ByteAddressBuffer scales = ResourceDescriptorHeap[g_meshletOutlineScaleIndex];
    return asfloat(scales.Load(vertexIndex * MESHLET_OUTLINE_SCALE_STRIDE));
}

// 輪郭線の平均した法線（スロット 4 の OUTLINENORMAL0 と同じ値。xyz が向き、w が太さの倍率）
float4 LoadMeshletOutlineNormal(uint vertexIndex) { return asfloat(GetMeshletOutlineNormalBuffer().Load4(vertexIndex * MESHLET_OUTLINE_NORMAL_STRIDE)); }

// スキンの重み（スロット 2 の BLENDINDICES0（16 ビット × 4）と BLENDWEIGHT0（float × 4）と同じ値。スキンの版だけが読む。重みを持たない Mesh では呼ばない）
void LoadMeshletSkinWeights(uint vertexIndex, out uint4 boneIndices, out float4 boneWeights)
{
    if (g_meshletSkinWeightIndex == MESHLET_NO_BUFFER)
    {
        // 重みを持たない Mesh にスキンの要求が来た（RenderQueue::Submit のアサートが止める前提の破れ）。枡の外を引かず、頂点シェーダーの道が置かれていないスロット 2 を
        // 0 で読むのと同じく、骨 0・重み 0 にする
        boneIndices = uint4(0, 0, 0, 0);
        boneWeights = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }
    ByteAddressBuffer weights = ResourceDescriptorHeap[g_meshletSkinWeightIndex];
    const uint2 packedIndices = weights.Load2(vertexIndex * MESHLET_SKIN_WEIGHT_STRIDE);
    boneIndices = uint4(packedIndices.x & 0xFFFF, packedIndices.x >> 16, packedIndices.y & 0xFFFF, packedIndices.y >> 16);
    boneWeights = asfloat(weights.Load4(vertexIndex * MESHLET_SKIN_WEIGHT_STRIDE + 8));
}

// 頂点モーフの差分（スロット 3 の MORPHOFFSET0 と同じ値。アップロードのリングの、OutlinePass が置いた位置から読む。差分の無い物（MESHLET_NO_BUFFER）と、
// 列の大きさの外の頂点は 0（リングの SRV はリング全体なので、列の外を読むとほかの切り出しを読んでしまう。頂点シェーダーの道の頂点バッファのビューの外と同じく 0 にする））
float3 LoadMeshletMorphOffset(uint vertexIndex)
{
    const uint byteOffset = vertexIndex * MESHLET_MORPH_OFFSET_STRIDE;
    if (g_meshletMorphOffsetIndex == MESHLET_NO_BUFFER || byteOffset + MESHLET_MORPH_OFFSET_STRIDE > g_meshletMorphOffsetByteSize)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    ByteAddressBuffer ring = ResourceDescriptorHeap[g_meshletMorphOffsetIndex];
    return asfloat(ring.Load3(g_meshletMorphOffsetByteOffset + byteOffset));
}

#endif // ENGINE_MESHLET_HLSLI
