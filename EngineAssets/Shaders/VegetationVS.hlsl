// 草木（Mesh の型。9 の段の 9e2n の b②）の頂点シェーダー。VegetationPass が ExecuteIndirect で描くインスタンスごとに、見える列からインスタンスの番号を引き、
// その 1 本の置き方（大きさ → Y 軸の周りの回転 → 上向きの軸へ倒す → 位置。Vegetation.hlsli）で形を置いてから、Lit と同じ式（ModelVertex.hlsli）で
// ワールドとクリップ空間へ変換する。出力は Lit と同じ VS_OUT なので、ピクセルシェーダーは標準の Pbr の物（PbrPS と PbrRtShadowPS）をそのまま使う。
// バッファの番号は、VegetationPass が MaterialCB の g_custom[0] に float の値で書く（x インスタンスのバッファの SRV の枡の番号、y 見える列の SRV の枡の番号、
// z 群の番号、w 見える列の群ごとの区画の大きさ。どれも 2^24 より小さい整数なので、float でそのまま戻る）。g_custom[1].x は群の LOD の段。物の行列（g_world）は、草木を持つ GameObject のワールド行列。

#include "ModelVertex.hlsli"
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

VS_OUT main(VS_IN In)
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
    const float3 normal = RotateVegetationVector(In.Normal, yawSin, yawCos, up);
    const VegetationWind wind = LoadVegetationWind();
#if VEGETATION_TREE_WIND
    position = ApplyVegetationTreeWind(position, normal, In.WindWeights, In.WindExtra, instance, wind);
#else
    position = ApplyVegetationBendWind(position, In.Position.y, instance, wind);
#endif
    VS_OUT Out = MakeLitVertex(position, normal, In.TexCoord);
    Out.DebugLodKey = (uint)g_custom[1].x; // この群の LOD の段（「色分け: LOD の段」の色。VegetationPass が群ごとに書く）
    return Out;
}
