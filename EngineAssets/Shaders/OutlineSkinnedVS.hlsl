// 標準の Outline のスキンの版の頂点シェーダー。位置にスロット 3 の頂点モーフの差分を足してスキンしてから、スキンした法線の向きに
// OutlineVS と同じ式で押し出す（ModelVertex.hlsli。LitSkinnedVS と同じ形にして、輪郭線が本体の面に付いていくようにする）。
// Material の印が on なら、スロット 4 の輪郭線用の法線（休みの姿勢で平均した向き）を選んでからスキンする。

#include "ModelVertex.hlsli"
#include "Skinning.hlsli"

struct VS_IN
{
    float3 Position : POSITION0;
    float3 Normal : NORMAL0;               // 入力レイアウトの TEXCOORD0 は使わない
    float OutlineScale : OUTLINESCALE0;    // スロット 1 の、頂点ごとの輪郭線の倍率（0 の頂点は押し出さない）
    uint4 BoneIndices : BLENDINDICES0;     // スロット 2 の骨の番号（R16G16B16A16_UINT）
    float4 BoneWeights : BLENDWEIGHT0;     // スロット 2 の重み（R32G32B32A32_FLOAT）
    float3 MorphOffset : MORPHOFFSET0;     // スロット 3 の頂点モーフの差分（R32G32B32_FLOAT。モデルの空間。差分の無い物は 0）
    float4 OutlineNormal : OUTLINENORMAL0; // スロット 4 の、輪郭線用の法線（xyz が平均した向き、w が太さの倍率。印が on のときだけ使う）
};

float4 main(VS_IN In) : SV_POSITION
{
    float3 selectedNormal;
    float outlineScale;
    SelectOutlineNormal(In.Normal, In.OutlineNormal, In.OutlineScale, selectedNormal, outlineScale);
    float3 position;
    float3 normal;
    SkinPositionNormal(In.Position + In.MorphOffset, selectedNormal, In.BoneIndices, In.BoneWeights, position, normal);
    return MakeOutlinePosition(position, normal, outlineScale);
}
