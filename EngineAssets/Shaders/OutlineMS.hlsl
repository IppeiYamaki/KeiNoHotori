// 標準の Outline シェーダーのメッシュシェーダーの版（7b。ms_6_6）。OutlineVS と同じ殻（頂点を法線の向きに押し出した物）を、入力アセンブラーを使わずに作る。
// グループ 1 つがメッシュレット 1 つ（頂点 64・三角形 126 まで。CPU の BuildMeshlets が分け、MeshletResources が 1 本のバッファに持つ）を受け持ち、
// 128 スレッドのうち、頂点の数までのスレッドが頂点を 1 つずつ（Bindless で読んで、OutlineVS と同じ式で押し出す）、三角形の数までのスレッドが三角形を 1 つずつ出す。
// 読む物の番号と、描くサブメッシュのメッシュレットの範囲は、OutlinePass が MeshletBuffer（b10）に置く（Meshlet.hlsli）。
// OutlinePass が DispatchMesh(サブメッシュのメッシュレットの数, 1, 1) で描く。出力は OutlineVS と同じ SV_POSITION だけ（OutlinePS の PS_IN）。

#include "Meshlet.hlsli"
#include "ModelVertex.hlsli"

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
    // 出す頂点と三角形の数を、書く前に 1 回だけ宣言する（呼ばないと出力が無い。上限（配列の大きさ）より多くは渡せない）
    SetMeshOutputCounts(meshlet.VertexCount, meshlet.TriangleCount);
    if (groupThreadId < meshlet.VertexCount)
    {
        const uint vertexIndex = LoadMeshletVertexIndex(meshlet.VertexOffset + groupThreadId);
        float3 normal;
        float outlineScale;
        SelectOutlineNormal(LoadMeshletVertexNormal(vertexIndex), LoadMeshletOutlineNormal(vertexIndex), LoadMeshletOutlineScale(vertexIndex), normal, outlineScale);
        verts[groupThreadId].Position = MakeOutlinePosition(LoadMeshletVertexPosition(vertexIndex), normal, outlineScale);
    }
    if (groupThreadId < meshlet.TriangleCount)
    {
        tris[groupThreadId] = LoadMeshletTriangle(meshlet.TriangleOffset + groupThreadId);
    }
}
