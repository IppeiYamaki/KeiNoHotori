// 草木の影の頂点シェーダー（標準の VegetationShadow。9 の段の 9e2n の b③）。VegetationVS と同じ形で 1 本の置き方（見える列 → インスタンスのバッファ）を読み、
// 形の頂点を 1 本の向き・大きさ・傾きで回して置き、ShadowVS と同じ出力（光のクリップ空間の位置と UV）にする。VegetationPass が影の束で、段ごとに
// ExecuteIndirect で描く（PS は切り抜きの Material だけ ShadowCutoutPS。ほかは PS を置かない PSO）。
// 値の渡し方は VegetationVS と同じ（MaterialCB の写しの g_custom[0] = (インスタンスの SRV, 見える列の SRV, 群の番号, 群ごとの区画の大きさ)）。物の行列は物の表の行（b1）、
// 段の行列は b5（ShadowCasterCB）。風は VegetationVS と同じ関数（VegetationWind.hlsli）で揺らす。
#include "ShadowVertex.hlsli"
#include "Vegetation.hlsli"
#include "VegetationWind.hlsli"

// 1 なら木の版（標準の VegetationTree / VegetationTreeShadow。スロット 5 の風の重みを読み、試作の 3 段の風で揺らす）。0 なら Mesh の型の版（型の曲がりで揺らす）
#ifndef VEGETATION_TREE_WIND
#define VEGETATION_TREE_WIND 0
#endif

struct VS_IN
{
    float3 Position : POSITION0;
    float3 Normal : NORMAL0;
    float2 TexCoord : TEXCOORD0;
#if VEGETATION_TREE_WIND
    float4 WindWeights : WINDWEIGHTS0; // 枝の重み、枝の位相、葉の重み、幹の重み（スロット 5）
    float2 WindExtra : WINDEXTRA0;     // 葉ごとの乱数、木の高さ
#endif
    uint InstanceId : SV_InstanceID; // ExecuteIndirect の引数の「描く数」までの番号（見える列の区画の中の番号）
};

VS_SHADOW_OUT main(VS_IN In)
{
    const uint instanceBufferIndex = (uint)g_custom[0].x;
    const uint visibleBufferIndex = (uint)g_custom[0].y;
    const uint visibleStart = (uint)g_custom[0].z * (uint)g_custom[0].w;
    StructuredBuffer<uint> visibleInstances = ResourceDescriptorHeap[visibleBufferIndex];
    StructuredBuffer<VegetationInstance> instances = ResourceDescriptorHeap[instanceBufferIndex];
    const VegetationInstance instance = instances[visibleInstances[visibleStart + In.InstanceId] & VEGETATION_VISIBLE_INDEX_MASK];
    float yawSin;
    float yawCos;
    sincos(instance.Yaw, yawSin, yawCos);
    const float3 up = GetVegetationUp(instance);
    float3 position = RotateVegetationVector(In.Position * instance.Scale, yawSin, yawCos, up) + instance.Position;
    // 本体と同じ風で揺らす（影が本体と一緒に揺れる）
    const VegetationWind wind = LoadVegetationWind();
#if VEGETATION_TREE_WIND
    position = ApplyVegetationTreeWind(position, RotateVegetationVector(In.Normal, yawSin, yawCos, up), In.WindWeights, In.WindExtra, instance, wind);
#else
    position = ApplyVegetationBendWind(position, In.Position.y, instance, wind);
#endif
    return MakeShadowVertex(position, In.TexCoord);
}
