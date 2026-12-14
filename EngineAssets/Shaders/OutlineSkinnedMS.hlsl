// 標準の Outline のスキンのメッシュシェーダーの版（7b。ms_6_6）。OutlineSkinnedVS と同じ殻を、入力アセンブラーを使わずに作る（形は OutlineMS と同じ）。
// 頂点ごとに、スキンの重み（Mesh のバッファ）と頂点モーフの差分（アップロードのリングの、OutlinePass が置いた位置）を Bindless で読み、
// 骨の行（b4。描くときと同じ SkinBuffer）で OutlineSkinnedVS と同じ式（差分を足してからスキン）で位置と法線を作ってから押し出す。

#include "Meshlet.hlsli"
#include "ModelVertex.hlsli"
#include "Skinning.hlsli"

struct MS_OUT
{
    float4 Position : SV_POSITION;
};

[numthreads(128, 1, 1)]
[outputtopology("triangle")]
void main(uint groupThreadId : SV_GroupThreadID, uint groupId : SV_GroupID,
          out vertices MS_OUT verts[MESHLET_MAX_VERTICES], out indices uint3 tris[MESHLET_MAX_TRIANGLES])
{
    const Meshlet meshlet = LoadMeshlet(g_meshletFirst + groupId);
    SetMeshOutputCounts(meshlet.VertexCount, meshlet.TriangleCount);
    if (groupThreadId < meshlet.VertexCount)
    {
        const uint vertexIndex = LoadMeshletVertexIndex(meshlet.VertexOffset + groupThreadId);
        uint4 boneIndices;
        float4 boneWeights;
        LoadMeshletSkinWeights(vertexIndex, boneIndices, boneWeights);
        float3 selectedNormal;
        float outlineScale;
        SelectOutlineNormal(LoadMeshletVertexNormal(vertexIndex), LoadMeshletOutlineNormal(vertexIndex), LoadMeshletOutlineScale(vertexIndex), selectedNormal, outlineScale);
        float3 position;
        float3 normal;
        SkinPositionNormal(LoadMeshletVertexPosition(vertexIndex) + LoadMeshletMorphOffset(vertexIndex), selectedNormal, boneIndices, boneWeights, position, normal);
        verts[groupThreadId].Position = MakeOutlinePosition(position, normal, outlineScale);
    }
    if (groupThreadId < meshlet.TriangleCount)
    {
        tris[groupThreadId] = LoadMeshletTriangle(meshlet.TriangleOffset + groupThreadId);
    }
}
