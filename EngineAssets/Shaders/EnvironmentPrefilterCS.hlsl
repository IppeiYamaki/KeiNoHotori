// 空から作る環境のキューブマップの 1 つのミップを書く計算シェーダー（9e1c。EnvironmentLighting が、前の束でミップごとに 1 回ずつ流す）。
// 出すミップのテクセルの向きを法線（= 視線 = 反射の向き）として、そのミップの粗さの GGX の分布に沿った点で空を評価し、N·L の重みで平均する
// （空を面に描かず、ほかのミップも読まない。ミップごとに書く先が違うので、ミップの間の状態の遷移と UAV のバリアが要らない）。
// 粗さ 0 のミップ（ミップ 0）は、向きそのものの 1 点。太陽の円は入れない（太陽は平行光源として足す。入れると、粗い鏡面に斑点が出る）。
// スレッドは 8 × 8 の組で、Z が面（Dispatch の Z は 6）。
#include "EnvironmentBuild.hlsli"

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= g_environmentOutputSize || id.y >= g_environmentOutputSize)
    {
        return;
    }
    const float3 normal = GetCubeMapDirection(id.z, (float2(id.xy) + 0.5f) / (float)g_environmentOutputSize);
    float3 sum = float3(0.0f, 0.0f, 0.0f);
    float weight = 0.0f;
    if (g_environmentSampleCount <= 1)
    {
        sum = EvaluateSkyRadiance(normal);
        weight = 1.0f;
    }
    else
    {
        const float alpha = g_environmentRoughness * g_environmentRoughness;
        // 点を法線のまわりに並べるための、法線に直交する 2 本
        float3 forward;
        float3 side;
        ComputeAxisFrame(normal, forward, side);
        for (uint i = 0; i < g_environmentSampleCount; ++i)
        {
            const float2 unitPoint = GetHammersleyPoint(i, g_environmentSampleCount);
            // 半ベクトル（法線となす角は GGX の分布に沿わせ、法線のまわりの角は等間隔に並べる）
            const float halfCosine = GetGgxHalfVectorCosine(unitPoint.y, alpha);
            const float halfSine = sqrt(saturate(1.0f - halfCosine * halfCosine));
            const float turn = 2.0f * ENVIRONMENT_PI * unitPoint.x;
            const float3 halfVector = normal * halfCosine + (forward * cos(turn) + side * sin(turn)) * halfSine;
            // 光の来る向きは、法線（= 視線）を半ベクトルについて折り返した向き。法線となす角の余弦は 2 × 半ベクトルの余弦の 2 乗 − 1 で、
            // 負になる点（法線の裏から来る向き）は使わない
            const float normalDotLight = 2.0f * halfCosine * halfCosine - 1.0f;
            if (normalDotLight > 0.0f)
            {
                const float3 toLight = halfVector * (2.0f * halfCosine) - normal;
                sum += EvaluateSkyRadiance(toLight) * normalDotLight;
                weight += normalDotLight;
            }
        }
    }
    RWTexture2DArray<float4> output = ResourceDescriptorHeap[g_environmentOutputIndex];
    output[id] = float4(max(sum / max(weight, 1e-6f), 0.0f), 1.0f);
}
