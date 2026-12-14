// 渓流の浅い水の計算（水の作り方の見直しの ws1）: 1 歩ぶん、枡ごとに周りの 4 つの面の流束を集めて、深さと運動量を進める（2 本の状態のバッファを交互に使う）。
// 式は C++ の RiverShallowWater::Step（Source/Game/River/RiverShallowWater.cpp）と同じ: HLL の流束、静水圧の再構成、端の壁の圧力、南の端の出口、
// 北の端の入口、マニングの摩擦、速さの上限。式を変えたら、同じコミットで C++ の版も直す（RiverWaterSimulation の答え合わせが比べる）。
// b11 の定数は C++ の RiverShallowWaterCB（Source/Game/River/RiverWaterSimulation.h）と同じ並びと名前。
// 資源の番号: 0 は読む状態（SRV。float4 = 深さ、深さ × x の速さ、深さ × z の速さ、泡の量（0〜1。ws3。C++ の版は持たない））、1 は動かない値（SRV。float2 = 川床の高さ、入口の深さの増え方）、
// 2 は書く状態（UAV）、3 は水面の点（UAV。Engine の WaterSurface が読む WaterSample の並び。ws2）。
#include "ComputeCommon.hlsli"

// 水面の点（Engine の WaterSample と同じ並び。20 バイト。Source/Engine/Graphics/Water/WaterHeightField.h）
struct RiverWaterSample
{
    float surfaceHeight; // 水面の高さ（ワールドの y）
    float depth;         // 水の深さ（0 以下は水なし）
    float flowX;         // 流れ（m/s）
    float flowZ;
    float foam;          // 泡（0〜1。ws3 で運ぶ泡の量）
};

// 1 つの群のスレッドの数（1 辺。C++ の kRiverShallowWaterGroupSize と同じ）
static const uint RIVER_WATER_GROUP_SIZE = 8;

cbuffer RiverShallowWaterBuffer : register(ENGINE_COMPUTE_CONSTANTS_REGISTER)
{
    uint g_waterWidth;     // 枡の数（x）
    uint g_waterHeight;    // 枡の数（z）
    float g_waterCellSize; // 枡の大きさ（m）
    float g_waterTimeStep; // 1 歩の時間（秒）
    float g_waterGravity;  // 重力（m/s²）
    float g_waterDryDepth; // 乾いたとみなす深さ（m）
    float g_waterMaxSpeed; // 速さの上限（m/s）
    float g_waterManning;  // マニングの粗さ
    uint g_waterHasOutflow; // 南の端から流し出すか（0 か 1）
    float g_waterPad0;
    float g_waterPad1;
    float g_waterPad2;
};

float Velocity(float h, float momentum)
{
    if (h <= g_waterDryDepth)
    {
        return 0.0f;
    }
    return clamp(momentum / h, -g_waterMaxSpeed, g_waterMaxSpeed);
}

// 面の法線の向きの HLL の流束（法線の速さ un、横の速さ ut。返す値は [h·un, h·un² + g h²/2, h·un·ut]）
float3 ComputeHll(float hL, float unL, float utL, float hR, float unR, float utR)
{
    const float g = g_waterGravity;
    if (hL <= g_waterDryDepth && hR <= g_waterDryDepth)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float cL = sqrt(g * max(hL, 0.0f));
    const float cR = sqrt(g * max(hR, 0.0f));
    float sL;
    float sR;
    if (hL <= g_waterDryDepth)
    {
        sL = unR - 2.0f * cR;
        sR = unR + cR;
    }
    else if (hR <= g_waterDryDepth)
    {
        sL = unL - cL;
        sR = unL + 2.0f * cL;
    }
    else
    {
        sL = min(unL - cL, unR - cR);
        sR = max(unL + cL, unR + cR);
    }
    const float3 fL = float3(hL * unL, hL * unL * unL + 0.5f * g * hL * hL, hL * unL * utL);
    const float3 fR = float3(hR * unR, hR * unR * unR + 0.5f * g * hR * hR, hR * unR * utR);
    if (sL >= 0.0f)
    {
        return fL;
    }
    if (sR <= 0.0f)
    {
        return fR;
    }
    const float3 uL = float3(hL, hL * unL, hL * utL);
    const float3 uR = float3(hR, hR * unR, hR * utR);
    return (sR * fL - sL * fR + sL * sR * (uR - uL)) / (sR - sL);
}

// 面 1 つの、この枡の増え方（深さ、x の運動量、z の運動量）。isLeft はこの枡が面の左（x か z の小さい側）か
float3 FaceDelta(float4 self, float selfBed, float4 other, float otherBed, bool isLeft, bool isX, float ratio)
{
    const float4 left = isLeft ? self : other;
    const float4 right = isLeft ? other : self;
    const float bedL = isLeft ? selfBed : otherBed;
    const float bedR = isLeft ? otherBed : selfBed;
    const float zFace = max(bedL, bedR);
    const float hL = max(0.0f, left.x + bedL - zFace);
    const float hR = max(0.0f, right.x + bedR - zFace);
    if (hL <= g_waterDryDepth && hR <= g_waterDryDepth && left.x <= g_waterDryDepth && right.x <= g_waterDryDepth)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float uL = Velocity(left.x, left.y);
    const float vL = Velocity(left.x, left.z);
    const float uR = Velocity(right.x, right.y);
    const float vR = Velocity(right.x, right.z);
    const float3 flux = isX ? ComputeHll(hL, uL, vL, hR, uR, vR) : ComputeHll(hL, vL, uL, hR, vR, uR);
    const float pressure = isLeft ? 0.5f * g_waterGravity * (left.x * left.x - hL * hL) : 0.5f * g_waterGravity * (right.x * right.x - hR * hR);
    const float sign = isLeft ? -1.0f : 1.0f;
    const float dh = sign * ratio * flux.x;
    const float dNormal = sign * ratio * (flux.y + pressure);
    const float dTangent = sign * ratio * flux.z;
    return isX ? float3(dh, dNormal, dTangent) : float3(dh, dTangent, dNormal);
}

// 水面の点（川床の高さ、深さ、速さから。乾いた枡は深さ 0）
RiverWaterSample MakeSample(float bed, float depth, float2 velocity, float foam)
{
    RiverWaterSample sample;
    sample.surfaceHeight = bed + depth;
    sample.depth = depth > g_waterDryDepth ? depth : 0.0f;
    sample.flowX = velocity.x;
    sample.flowZ = velocity.y;
    sample.foam = foam;
    return sample;
}

// 白い水（ws3。計画 plan_ws3.md）: 泡の量は流れに乗せて下流へ運び（前の状態を、流れを遡った所で読む）、時間で消し、速い所・跳水・落ち口・岩の前で足す。
// 泡は GPU だけが持つ（C++ の RiverShallowWater は持たず、答え合わせは深さと運動量だけを比べる）
static const float FOAM_HALF_LIFE = 3.0f;          // 泡が半分になるまでの秒
static const float FOAM_FAST_SPEED = 2.0f;         // これより速い流れで泡が生まれ始める（m/s）
static const float FOAM_FAST_RATE = 1.2f;          // 速い流れの、毎秒の泡
static const float FOAM_JUMP_DROP = 0.8f;          // 流れを遡った所よりこれだけ遅くなると跳水（m/s）
static const float FOAM_JUMP_RATE = 3.0f;
static const float FOAM_FALL_DROP = 0.3f;          // 流れを遡った所の川床がこれだけ高いと落ち口の下（m）
static const float FOAM_FALL_RATE = 4.0f;
static const float FOAM_ROCK_RISE = 0.25f;         // 流れの先の川床がこれだけ高いと岩の前（m）
static const float FOAM_ROCK_SPEED = 0.8f;         // 岩の前で泡を出す、一番遅い流れ（m/s）
static const float FOAM_ROCK_RATE = 2.0f;
static const float FOAM_PLUNGE_DROP = 1.0f;        // 6 枡までの隣の水面がこれだけ高いと、水が落ちてくる滝つぼ（m）
static const float FOAM_PLUNGE_RATE = 5.0f;

// 格子の点 (fx, fz)（枡の番号。小数でよい）の、前の状態の泡の量と速さ（4 つの枡をなめらかに混ぜる）
float2 SampleFoamAndSpeed(StructuredBuffer<float4> state, float fx, float fz)
{
    fx = clamp(fx, 0.0f, (float)(g_waterWidth - 1));
    fz = clamp(fz, 0.0f, (float)(g_waterHeight - 1));
    const uint x0 = (uint)floor(fx);
    const uint z0 = (uint)floor(fz);
    const uint x1 = min(x0 + 1, g_waterWidth - 1);
    const uint z1 = min(z0 + 1, g_waterHeight - 1);
    const float tx = fx - (float)x0;
    const float tz = fz - (float)z0;
    const float4 a = state[z0 * g_waterWidth + x0];
    const float4 b = state[z0 * g_waterWidth + x1];
    const float4 c = state[z1 * g_waterWidth + x0];
    const float4 d = state[z1 * g_waterWidth + x1];
    const float2 fa = float2(a.w, length(float2(Velocity(a.x, a.y), Velocity(a.x, a.z))));
    const float2 fb = float2(b.w, length(float2(Velocity(b.x, b.y), Velocity(b.x, b.z))));
    const float2 fc = float2(c.w, length(float2(Velocity(c.x, c.y), Velocity(c.x, c.z))));
    const float2 fd = float2(d.w, length(float2(Velocity(d.x, d.y), Velocity(d.x, d.z))));
    return lerp(lerp(fa, fb, tx), lerp(fc, fd, tx), tz);
}

// 格子の点の川床の高さ（いちばん近い枡）
float SampleBed(StructuredBuffer<float2> fixedCells, float fx, float fz)
{
    const uint x = (uint)clamp(round(fx), 0.0f, (float)(g_waterWidth - 1));
    const uint z = (uint)clamp(round(fz), 0.0f, (float)(g_waterHeight - 1));
    return fixedCells[z * g_waterWidth + x].x;
}

// この枡の、1 歩の後の泡の量（0〜1）
float ComputeFoam(StructuredBuffer<float4> state, StructuredBuffer<float2> fixedCells, uint x, uint z, float bed, float2 velocity)
{
    const float speed = length(velocity);
    const float2 cellVelocity = velocity * (g_waterTimeStep / g_waterCellSize);
    // 運ぶ: 流れを遡った所の泡を持ってきて、時間で消す
    const float2 upstream = SampleFoamAndSpeed(state, (float)x - cellVelocity.x, (float)z - cellVelocity.y);
    float foam = upstream.x * exp2(-g_waterTimeStep / FOAM_HALF_LIFE);
    // 生まれる: 流れの向きに 1 枡遡った所と、1 枡先の所を見る
    float rate = FOAM_FAST_RATE * saturate((speed - FOAM_FAST_SPEED) / FOAM_FAST_SPEED);
    if (speed > 0.05f)
    {
        const float2 along = velocity / speed;
        const float2 behind = SampleFoamAndSpeed(state, (float)x - along.x, (float)z - along.y);
        rate += FOAM_JUMP_RATE * saturate((behind.y - speed - FOAM_JUMP_DROP) / 1.5f);
        const float bedBehind = SampleBed(fixedCells, (float)x - along.x, (float)z - along.y);
        rate += FOAM_FALL_RATE * saturate((bedBehind - bed - FOAM_FALL_DROP) / 1.0f);
        const float bedAhead = SampleBed(fixedCells, (float)x + along.x, (float)z + along.y);
        rate += FOAM_ROCK_RATE * saturate((bedAhead - bed - FOAM_ROCK_RISE) / 0.5f) * saturate((speed - FOAM_ROCK_SPEED) / FOAM_ROCK_SPEED);
    }
    // 滝つぼ: 6 枡（3 m）までの隣に、水のある高い水面がある（水が落ちてくる。滝の面の水は薄いので、ごく浅い水も数える）
    const float surface = bed + state[z * g_waterWidth + x].x;
    float plunge = 0.0f;
    for (int reach = 1; reach <= 6; ++reach)
    {
        const int2 offsets[4] = { int2(reach, 0), int2(-reach, 0), int2(0, reach), int2(0, -reach) };
        for (int k = 0; k < 4; ++k)
        {
            const int nx = (int)x + offsets[k].x;
            const int nz = (int)z + offsets[k].y;
            if (nx < 0 || nz < 0 || nx >= (int)g_waterWidth || nz >= (int)g_waterHeight)
            {
                continue;
            }
            const uint n = (uint)nz * g_waterWidth + (uint)nx;
            const float depth = state[n].x;
            if (depth > 0.003f)
            {
                plunge = max(plunge, fixedCells[n].x + depth - surface);
            }
        }
    }
    rate += FOAM_PLUNGE_RATE * saturate((plunge - FOAM_PLUNGE_DROP) / 2.0f);
    return saturate(foam + rate * g_waterTimeStep);
}

[numthreads(RIVER_WATER_GROUP_SIZE, RIVER_WATER_GROUP_SIZE, 1)]
void main(uint3 DispatchThreadId : SV_DispatchThreadID)
{
    const uint x = DispatchThreadId.x;
    const uint z = DispatchThreadId.y;
    if (x >= g_waterWidth || z >= g_waterHeight)
    {
        return;
    }
    StructuredBuffer<float4> sourceState = ResourceDescriptorHeap[GetComputeIndex(0)];
    StructuredBuffer<float2> fixedCells = ResourceDescriptorHeap[GetComputeIndex(1)];
    RWStructuredBuffer<float4> destinationState = ResourceDescriptorHeap[GetComputeIndex(2)];
    RWStructuredBuffer<RiverWaterSample> surfaceSamples = ResourceDescriptorHeap[GetComputeIndex(3)];
    const uint index = z * g_waterWidth + x;
    const float ratio = g_waterTimeStep / g_waterCellSize;
    const float halfG = 0.5f * g_waterGravity;
    const float4 self = sourceState[index];
    const float2 fixedSelf = fixedCells[index];
    float3 next = self.xyz;
    // 中の面（x の正と負、z の正と負）
    if (x + 1 < g_waterWidth)
    {
        next += FaceDelta(self, fixedSelf.x, sourceState[index + 1], fixedCells[index + 1].x, true, true, ratio);
    }
    if (x > 0)
    {
        next += FaceDelta(self, fixedSelf.x, sourceState[index - 1], fixedCells[index - 1].x, false, true, ratio);
    }
    if (z + 1 < g_waterHeight)
    {
        next += FaceDelta(self, fixedSelf.x, sourceState[index + g_waterWidth], fixedCells[index + g_waterWidth].x, true, false, ratio);
    }
    if (z > 0)
    {
        next += FaceDelta(self, fixedSelf.x, sourceState[index - g_waterWidth], fixedCells[index - g_waterWidth].x, false, false, ratio);
    }
    // 端の面: 西・東・北は壁、南は出口（外へ向かう流れだけ流し出し、内へ向かうなら壁）
    const float h = self.x;
    if (x == 0)
    {
        next.y += ratio * halfG * h * h;
    }
    if (x + 1 == g_waterWidth)
    {
        next.y -= ratio * halfG * h * h;
    }
    if (z + 1 == g_waterHeight)
    {
        next.z -= ratio * halfG * h * h;
    }
    if (z == 0)
    {
        const float v = Velocity(h, self.z);
        if (g_waterHasOutflow != 0 && h > g_waterDryDepth && v < 0.0f)
        {
            const float outflow = min(-h * v * ratio, max(next.x, 0.0f));
            next.x -= outflow;
            next.z += ratio * (h * v * v + halfG * h * h);
        }
        else
        {
            next.z += ratio * halfG * h * h;
        }
    }
    // 入口、乾いた所、摩擦、速さの上限
    next.x += fixedSelf.y * g_waterTimeStep;
    if (next.x <= g_waterDryDepth)
    {
        destinationState[index] = float4(max(next.x, 0.0f), 0.0f, 0.0f, 0.0f);
        surfaceSamples[index] = MakeSample(fixedSelf.x, 0.0f, float2(0.0f, 0.0f), 0.0f);
        return;
    }
    const float u = next.y / next.x;
    const float w = next.z / next.x;
    const float speed = sqrt(u * u + w * w);
    const float damp = 1.0f / (1.0f + g_waterTimeStep * g_waterGravity * g_waterManning * g_waterManning * speed / pow(next.x, 4.0f / 3.0f));
    float2 momentum = next.yz * damp;
    const float limited = length(momentum) / next.x;
    if (limited > g_waterMaxSpeed)
    {
        momentum *= g_waterMaxSpeed / limited;
    }
    const float2 velocity = momentum / next.x;
    const float foam = ComputeFoam(sourceState, fixedCells, x, z, fixedSelf.x, velocity);
    destinationState[index] = float4(next.x, momentum, foam);
    surfaceSamples[index] = MakeSample(fixedSelf.x, next.x, velocity, foam);
}
