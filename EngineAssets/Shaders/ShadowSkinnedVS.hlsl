// 影の絵を描く頂点シェーダーのスキンの版（ShadowPass）。位置にスロット 3 の頂点モーフの差分を足し、スロット 2 の骨の番号と重みで、
// b4 の骨の行を混ぜてスキンしてから、ShadowVS と同じ式で、今描いている段の光のクリップ空間へ変換する（ShadowVertex.hlsli）。

#include "ShadowVertex.hlsli"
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

VS_SHADOW_OUT main(VS_IN In)
{
    float3 position;
    float3 normal;
    SkinPositionNormal(In.Position + In.MorphOffset, In.Normal, In.BoneIndices, In.BoneWeights, position, normal);
    return MakeShadowVertex(position, In.TexCoord);
}
