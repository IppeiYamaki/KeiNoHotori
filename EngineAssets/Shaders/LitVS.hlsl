// 標準の Lit シェーダーの頂点シェーダー（Toon も使う）。頂点をワールドとクリップ空間へ変換する（式は ModelVertex.hlsli）。

#include "ModelVertex.hlsli"

struct VS_IN
{
    float3 Position : POSITION0;
    float3 Normal : NORMAL0;
    float2 TexCoord : TEXCOORD0;
};

// instanceId: まとめた描画（自動のインスタンス化。DOD-2a の ②）の中の番号。物の表は b1 の番号にこれを足して読み、ピクセルのシェーダーへも渡す
VS_OUT main(VS_IN In, uint instanceId : SV_InstanceID, uint vertexId : SV_VertexID)
{
    g_objectInstance = instanceId;
    VS_OUT Out = MakeLitVertex(In.Position, In.Normal, In.TexCoord);
    Out.VertexWater = LoadVertexWaterVS(vertexId); // 頂点の水（濡れの仕組みの wt2）
    LoadVertexFlowVS(vertexId, In.Position, In.Normal, Out);  // 筋と水滴の模様（wt3）
    return Out;
}
