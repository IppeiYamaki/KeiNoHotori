// 体積の火: 半分の解像度の画素ごとに、火の箱の中を決めた歩数で、手前から奥へ歩く。温度から光る色と、煙が受ける光を、手前の煙の透過を掛けて足し、
// 煙の場で透過を減らす（火の F4 の H6）。場面の物の手前で止める（2 × 2 の全解像度の画素の、いちばん近い距離まで）。
// 出す色は rgb が足す光、a が後ろの透過。距離は別の 1 枚に書く（戻す PS が画素の距離と比べる）。
// 歩きの始めを、画素ごとに決まった乱れでずらす（縞を消す。毎フレーム同じなので、止めた絵がぶれない。E5）。乱れは青いノイズの表か、画素の位置の式
// （g_fireBlueNoise。2026-12-10）。刻みの間は、前の刻みの場と今の場を混ぜて読む（g_fireBlendScalars）。
#include "FireVolumeRender.hlsli"

// 画素の位置から 0〜1 の揺らぎ（FullScreen.hlsli の InterleavedGradientNoisePS と同じ式。時間では揺らさない）
float InterleavedGradientNoiseFire(float2 pixel)
{
    return frac(52.9829189f * frac(dot(pixel, float2(0.06711056f, 0.00583715f))));
}

// 温度の割合（0〜1）から、色の表を線形に引く
float3 SampleFireBlackbody(float heat)
{
    const float position = saturate(heat) * (FIRE_BLACKBODY_TABLE_SIZE - 1);
    const uint low = min((uint)position, FIRE_BLACKBODY_TABLE_SIZE - 2);
    return lerp(g_fireBlackbody[low].rgb, g_fireBlackbody[low + 1].rgb, position - (float)low);
}

[numthreads(FIRE_RENDER_GROUP_SIZE, FIRE_RENDER_GROUP_SIZE, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= g_fireHalfSize))
    {
        return;
    }
    Texture2D<float> distances = ResourceDescriptorHeap[GetComputeIndex(FIRE_RENDER_SLOT_DISTANCE)];
    Texture3D<float4> scalars = ResourceDescriptorHeap[GetComputeIndex(FIRE_RENDER_SLOT_SCALARS)];
    Texture3D<float4> previousScalars = ResourceDescriptorHeap[GetComputeIndex(FIRE_RENDER_SLOT_PREVIOUS_SCALARS)];
    RWTexture2D<float4> output = ResourceDescriptorHeap[GetComputeIndex(FIRE_RENDER_SLOT_OUTPUT)];
    RWTexture2D<float> halfDistance = ResourceDescriptorHeap[GetComputeIndex(FIRE_RENDER_SLOT_HALF_DISTANCE)];

    // 2 × 2 の全解像度の画素のいちばん近い距離（薪の縁で、炎が手前に漏れないように近い方を取る）
    const int2 fullBase = int2(id.xy) * 2;
    const int2 fullMax = int2(g_fireFullSize) - 1;
    float surface = distances.Load(int3(min(fullBase, fullMax), 0));
    surface = min(surface, distances.Load(int3(min(fullBase + int2(1, 0), fullMax), 0)));
    surface = min(surface, distances.Load(int3(min(fullBase + int2(0, 1), fullMax), 0)));
    surface = min(surface, distances.Load(int3(min(fullBase + int2(1, 1), fullMax), 0)));

    // 2 × 2 の真ん中を通る光線と、火の箱の交わり（板の方法）
    const float3 direction = MakeFireRayDirection(float2(fullBase) + 1.0f);
    const float3 safeDirection = select(abs(direction) > 1.0e-6f, direction, select(direction >= 0.0f, 1.0e-6f, -1.0e-6f));
    const float3 inverseDirection = 1.0f / safeDirection;
    const float3 t0 = (g_fireBoxMin - g_fireCameraPosition) * inverseDirection;
    const float3 t1 = (g_fireBoxMin + g_fireBoxSize - g_fireCameraPosition) * inverseDirection;
    const float3 tNearAxes = min(t0, t1);
    const float3 tFarAxes = max(t0, t1);
    const float tNear = max(max(tNearAxes.x, tNearAxes.y), max(tNearAxes.z, 0.0f));
    const float tFar = min(min(tFarAxes.x, tFarAxes.y), tFarAxes.z);
    const float tEnd = min(tFar, surface);
    halfDistance[id.xy] = surface;
    if (tEnd <= tNear)
    {
        output[id.xy] = float4(0.0f, 0.0f, 0.0f, 1.0f);
        return;
    }

    // 箱を通り抜ける長さを歩数で割った幅で歩く（場面の物で切っても、歩く幅は同じ）
    const float stepLength = max(tFar - tNear, 1.0e-4f) / (float)g_fireMarchSteps;
    float jitter = InterleavedGradientNoiseFire(float2(id.xy));
    if (g_fireBlueNoise != 0)
    {
        StructuredBuffer<float> blueNoise = ResourceDescriptorHeap[GetComputeIndex(FIRE_RENDER_SLOT_BLUE_NOISE)];
        jitter = blueNoise[(id.x % FIRE_BLUE_NOISE_SIZE) + (id.y % FIRE_BLUE_NOISE_SIZE) * FIRE_BLUE_NOISE_SIZE];
    }
    const float temperatureRange = g_fireTemperatureMax - g_fireTemperatureMin;
    float3 color = float3(0.0f, 0.0f, 0.0f);
    float transmittance = 1.0f;
    for (uint i = 0; i < g_fireMarchSteps; ++i)
    {
        const float t = tNear + ((float)i + jitter) * stepLength;
        if (t >= tEnd)
        {
            break;
        }
        const float3 uvw = (g_fireCameraPosition + direction * t - g_fireBoxMin) / g_fireBoxSize;
        float3 state = scalars.SampleLevel(g_fireRenderLinearClamp, uvw, 0.0f).xyz;
        if (g_fireBlendScalars != 0)
        {
            // 刻みの間: 前の刻みの場から今の場へ、進みの割合で混ぜる（計算を 30 回/秒にしても、動きがかくつかないように）
            state = lerp(previousScalars.SampleLevel(g_fireRenderLinearClamp, uvw, 0.0f).xyz, state, g_fireStepBlend);
        }
        const float temperature = state.x;
        const float heat = saturate((temperature - g_fireTemperatureMin) / temperatureRange);
        // 箱の面の 3 マスの内側で薄くする（箱の面で炎がまっすぐ切れて見えないように）
        const float3 edgeCells = min(uvw, 1.0f - uvw) * g_fireBoxSize / FIRE_RENDER_CELL_SIZE;
        const float edgeFade = saturate(min(min(edgeCells.x, edgeCells.y), edgeCells.z) / 3.0f);
        // 熱い所ほど白く明るい（明るさは熱の 1.5 乗に、芯で伸びる熱の 4 乗の分を掛ける。縁は細く暗く、芯は出口の曲線で白に飛ぶ。火の F6 の K1）
        const float heatSquared = heat * heat;
        const float3 emission = SampleFireBlackbody(heat) * (heat * sqrt(heat) * (1.0f + g_fireCoreBoost * heatSquared * heatSquared) * g_fireBrightness);
        // 煙: 濃さで後ろを隠し、空の明るさと、温かい所では炎の照り返しを受けて光る（散らした光は、吸った分の割合で見える）
        const float density = max(state.z, 0.0f) * g_fireSmokeDensity * edgeFade;
        const float3 smokeLight = g_fireSmokeColor + g_fireSmokeGlow * SampleFireBlackbody(g_fireSmokeGlowHeat) * saturate(temperature);
        color += transmittance * (emission * edgeFade + smokeLight * density) * stepLength;
        transmittance *= exp(-density * stepLength);
        if (transmittance < 0.01f)
        {
            transmittance = 0.0f;
            break;
        }
    }
    // NaN と無限は描かない（計算が壊れても、画面へ広げない）
    if (any(color != color) || any(abs(color) > 1.0e4f) || transmittance != transmittance)
    {
        color = float3(0.0f, 0.0f, 0.0f);
        transmittance = 1.0f;
    }
    output[id.xy] = float4(color, transmittance);
}
