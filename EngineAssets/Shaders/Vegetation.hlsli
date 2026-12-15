// 草木（同じ形をたくさん置く物。9 の段の 9e2n の b②）のシェーダーが共有する定義。カリングの計算シェーダー（VegetationCullCS.hlsl）と頂点シェーダー
// （VegetationVS.hlsl）が include する。C++ 側は Source/Engine/Graphics/Vegetation の VegetationInstances.h（1 本の形と向きの式）と
// VegetationGpuLayout.h（バッファの並び）。どちらかを変えたら、同じコミットでもう一方も直す。
// - インスタンスのバッファ: VegetationInstance（32 バイト）の並び。
// - 群: 変種 × LOD（番号は 変種 × LOD の数 + LOD）。
// - 見える列のバッファ: 32 ビットの値の並び。群 g の区画は g × 容量 から。値の下の 24 ビットがインスタンスの番号。
// - 引数のバッファ: 群ごとに DrawIndexedInstanced の引数 20 バイト。描く数は 4 バイト目から。
#ifndef ENGINE_VEGETATION_HLSLI
#define ENGINE_VEGETATION_HLSLI

// 行列は行優先で扱い、mul(ベクトル, 行列) の順で掛ける（Common.hlsli と同じ。Common.hlsli を include しない計算シェーダーのために、ここにも書く）
#pragma pack_matrix(row_major)

// 草木の 1 本（C++ の VegetationInstance と同じ並び）
struct VegetationInstance
{
    float3 Position;  // 根元の位置（草木を持つ GameObject のローカルの空間）
    float Yaw;        // 向き（倒す前の、Y 軸の周りの回転。ラジアン）
    float Scale;      // 大きさの倍率（0 なら描かない）
    float Age;        // 年齢（0〜1。手続きの木だけが使う）
    uint BurnAndTilt; // 焼けた度合い（下の 16 ビット）と、上向きの軸の x（次の 8 ビット）と z（上の 8 ビット）。x と z は符号つき
    uint Packed;      // 変種（下の 8 ビット）、色のゆらぎ、風の位相、印（各 8 ビット）
};

// 見える列の値のうち、インスタンスの番号のビット（C++ の kVegetationVisibleIndexMask。上の 8 ビットは、間引きの縮める量）
static const uint VEGETATION_VISIBLE_INDEX_MASK = 0x00FFFFFF;

// 見える列の値から、1 本を読み、間引きの縮める量（上の 8 ビット。0 = 縮めない）を大きさに掛ける（頂点シェーダーが使う）
VegetationInstance LoadVegetationVisibleInstance(StructuredBuffer<VegetationInstance> instances, uint visibleEntry)
{
    VegetationInstance instance = instances[visibleEntry & VEGETATION_VISIBLE_INDEX_MASK];
    instance.Scale *= 1.0f - (float)(visibleEntry >> 24) * (1.0f / 255.0f);
    return instance;
}
// 引数 1 つの大きさと、その中の描く数の位置（バイト。C++ の sizeof(VegetationDrawArguments) と kVegetationDrawInstanceCountOffset）
static const uint VEGETATION_DRAW_ARGUMENTS_BYTES = 20;
static const uint VEGETATION_DRAW_INSTANCE_COUNT_OFFSET = 4;

// 変種の番号（0〜255）
uint GetVegetationVariant(VegetationInstance instance)
{
    return instance.Packed & 0xFF;
}

// 符号つきの 8 ビット（下の 8 ビット）を −1〜1 に戻す（−128 は −1 に収める。C++ の FromSnorm8 と同じ）
float UnpackVegetationSnorm8(uint bits)
{
    const int value = (int)(bits << 24) >> 24; // 上へ詰めてから符号つきで戻して、符号を広げる
    return max((float)value / 127.0f, -1.0f);
}

// 上向きの軸（長さ 1。y は 0 以上。C++ の UnpackVegetationInstanceBurnAndTilt と同じ）
float3 GetVegetationUp(VegetationInstance instance)
{
    float upX = UnpackVegetationSnorm8(instance.BurnAndTilt >> 16);
    float upZ = UnpackVegetationSnorm8(instance.BurnAndTilt >> 24);
    // x と z を別々に丸めてあるので、長さが 1 をわずかに超えることがある（そのときは、水平の向きに収める）
    const float horizontalSquared = upX * upX + upZ * upZ;
    if (horizontalSquared > 1.0f)
    {
        const float scale = rsqrt(horizontalSquared);
        upX *= scale;
        upZ *= scale;
    }
    return float3(upX, sqrt(max(0.0f, 1.0f - upX * upX - upZ * upZ)), upZ);
}

// 向きを、1 本の向きで回す（先に Y 軸の周りに回し、それから Y 軸を up へ最短で倒す。大きさは掛けない。C++ の RotateVegetationVector と同じ式）。
// yawSin と yawCos は、instance.Yaw の sin と cos
float3 RotateVegetationVector(float3 direction, float yawSin, float yawCos, float3 up)
{
    // Y 軸の周りの回転（+Z が +X へ回る向き）
    const float3 yawed = float3(direction.x * yawCos + direction.z * yawSin, direction.y, -direction.x * yawSin + direction.z * yawCos);
    // Y 軸を up へ最短で倒す回転の、X 軸と Z 軸の行き先（Y 軸の行き先は up）。up.y は 0 以上なので、割る数は 1 以上
    const float k = 1.0f / (1.0f + up.y);
    const float3 axisX = float3(1.0f - up.x * up.x * k, -up.x, -up.x * up.z * k);
    const float3 axisZ = float3(-up.x * up.z * k, -up.z, 1.0f - up.z * up.z * k);
    return yawed.x * axisX + yawed.y * up + yawed.z * axisZ;
}

#endif // ENGINE_VEGETATION_HLSLI
