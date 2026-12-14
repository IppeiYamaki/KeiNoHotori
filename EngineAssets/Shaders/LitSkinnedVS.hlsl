// 標準の Lit と Toon のスキンの版の頂点シェーダー。位置にスロット 3 の頂点モーフの差分を足し、スロット 2 の骨の番号と重みで、
// b4 の骨の行を混ぜてスキンしてから、LitVS と同じ式でワールドとクリップ空間へ変換する（ModelVertex.hlsli）。
// 頂点モーフは位置だけを動かす（MMD の頂点モーフと同じく、法線は変えない）。

#include "ModelVertex.hlsli"
#include "Skinning.hlsli"

struct VS_IN
{
    float3 Position : POSITION0;
    float3 Normal : NORMAL0;
    float2 TexCoord : TEXCOORD0;
    uint4 BoneIndices : BLENDINDICES0; // スロット 2 の骨の番号（R16G16B16A16_UINT）
    float4 BoneWeights : BLENDWEIGHT0; // スロット 2 の重み（R32G32B32A32_FLOAT）
    float3 MorphOffset : MORPHOFFSET0; // スロット 3 の頂点モーフの差分（R32G32B32_FLOAT。モデルの空間。差分の無い物は 0）
};

VS_OUT main(VS_IN In, uint vertexId : SV_VertexID)
{
    float3 position;
    float3 normal;
    SkinPositionNormal(In.Position + In.MorphOffset, In.Normal, In.BoneIndices, In.BoneWeights, position, normal);
    VS_OUT Out = MakeLitVertex(position, normal, In.TexCoord);
    Out.VertexWater = LoadVertexWaterVS(vertexId); // 頂点の水（濡れの仕組みの wt2）
    LoadVertexFlowVS(vertexId, In.Position, In.Normal, Out);  // 筋と水滴の模様（休みの姿勢の位置で作る。wt3）
    return Out;
}
