// Debug の Scene の窓の「物の番号の的」の頂点シェーダーのスキンの版（EditorPickPass。レーン E）。位置にスロット 3 の頂点モーフの差分を足し、スロット 2 の
// 骨の番号と重みで、b4 の骨の行を混ぜてスキンしてから、EditorPickVS と同じ式で、編集用の視点のクリップ空間へ変換する（描いた姿勢のまま当たる）。

#include "EditorPick.hlsli"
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

VS_EDITOR_PICK_OUT main(VS_IN In)
{
    float3 position;
    float3 normal;
    SkinPositionNormal(In.Position + In.MorphOffset, In.Normal, In.BoneIndices, In.BoneWeights, position, normal);
    return MakeEditorPickVertex(position, In.TexCoord);
}
