// 影の絵のメッシュシェーダーの道のメッシュシェーダー（DOD-2 の ⑩b。ms_6_6）。ShadowVS と同じ出力（VS_SHADOW_OUT。式は ShadowVertex.hlsli の MakeShadowVertex）を、
// 入力アセンブラーを使わずに塊（メッシュレット）から作る。切り抜きの物は ShadowCutoutPS、ほかの物はピクセルシェーダーを置かない（ShadowItemDrawer）。
// ShadowAS が残した塊の番号を payload で受け取り、グループ 1 つが塊 1 つを出す（128 スレッドのうち、頂点の数までが頂点を、三角形の数までが三角形を 1 つずつ）。

#include "ModelMeshlet.hlsli"
#include "ShadowVertex.hlsli"

[numthreads(128, 1, 1)]
[outputtopology("triangle")]
void main(uint groupThreadId : SV_GroupThreadID, uint groupId : SV_GroupID, in payload ModelMeshletPayload shadowPayload,
          out vertices VS_SHADOW_OUT verts[MESHLET_MAX_VERTICES], out indices uint3 tris[MESHLET_MAX_TRIANGLES])
{
    g_objectInstance = shadowPayload.ObjectInstance;
    const Meshlet meshlet = LoadMeshlet(shadowPayload.MeshletIndices[groupId]);
    // 出す頂点と三角形の数を、書く前に 1 回だけ宣言する（呼ばないと出力が無い）
    SetMeshOutputCounts(meshlet.VertexCount, meshlet.TriangleCount);
    if (groupThreadId < meshlet.VertexCount)
    {
        const uint vertexIndex = LoadMeshletVertexIndex(meshlet.VertexOffset + groupThreadId);
        verts[groupThreadId] = MakeShadowVertex(LoadMeshletVertexPosition(vertexIndex), LoadMeshletVertexTexCoord(vertexIndex));
    }
    if (groupThreadId < meshlet.TriangleCount)
    {
        tris[groupThreadId] = LoadMeshletTriangle(meshlet.TriangleOffset + groupThreadId);
    }
}
