// モデルのメッシュシェーダーの道のメッシュシェーダー（DOD-2 の ⑩。ms_6_6）。標準の Lit・Toon・Unlit・Pbr・MToon の、LitVS と同じ出力（VS_OUT。式は ModelVertex.hlsli の
// MakeLitVertex と、頂点の水と筋の模様）を、入力アセンブラーを使わずに塊（メッシュレット）から作る。ピクセルシェーダーは Material の物のまま。
// ModelAS が残した塊の番号を payload で受け取り、グループ 1 つが塊 1 つを出す（128 スレッドのうち、頂点の数までが頂点を、三角形の数までが三角形を 1 つずつ）。

#include "ModelMeshlet.hlsli"
#include "ModelVertex.hlsli"

[numthreads(128, 1, 1)]
[outputtopology("triangle")]
void main(uint groupThreadId : SV_GroupThreadID, uint groupId : SV_GroupID, in payload ModelMeshletPayload modelPayload,
          out vertices VS_OUT verts[MESHLET_MAX_VERTICES], out indices uint3 tris[MESHLET_MAX_TRIANGLES])
{
    g_objectInstance = modelPayload.ObjectInstance;
    const uint meshletIndex = modelPayload.MeshletIndices[groupId];
    const Meshlet meshlet = LoadMeshlet(meshletIndex);
    // 出す頂点と三角形の数を、書く前に 1 回だけ宣言する（呼ばないと出力が無い）
    SetMeshOutputCounts(meshlet.VertexCount, meshlet.TriangleCount);
    if (groupThreadId < meshlet.VertexCount)
    {
        const uint vertexIndex = LoadMeshletVertexIndex(meshlet.VertexOffset + groupThreadId);
        const float3 position = LoadMeshletVertexPosition(vertexIndex);
        const float3 normal = LoadMeshletVertexNormal(vertexIndex);
        // LitVS と同じ順（MakeLitVertex の後に、頂点の水と筋の模様を Mesh の頂点の番号で読む）
        VS_OUT Out = MakeLitVertex(position, normal, LoadMeshletVertexTexCoord(vertexIndex));
        Out.VertexWater = LoadVertexWaterVS(vertexIndex);
        // 「塊」の色分けの番号（上の 24 ビットに塊の番号 + 1。下の 8 ビットは MakeLitVertex の 0xFF のまま。MaterialDebugView.hlsli。DOD-2 の ⑫a）。
        // 表示が「塊」の視点だけで入れる（FrameCB の値なので視点の中で同じ分かれ道）。いつもの表示は、どの頂点も同じ 0xFF を出す（入れ続けると MS の道が 1〜2 % 重かった）
        if (g_materialDebugView == 18u) // MaterialDebugView.hlsli の MATERIAL_DEBUG_VIEW_MESHLET
        {
            Out.DebugLodKey |= ((meshletIndex + 1u) & 0xFFFFFFu) << 8u; // MaterialDebugView.hlsli の MATERIAL_DEBUG_MESHLET_KEY_SHIFT
        }
        LoadVertexFlowVS(vertexIndex, position, normal, Out);
        verts[groupThreadId] = Out;
    }
    if (groupThreadId < meshlet.TriangleCount)
    {
        tris[groupThreadId] = LoadMeshletTriangle(meshlet.TriangleOffset + groupThreadId);
    }
}
