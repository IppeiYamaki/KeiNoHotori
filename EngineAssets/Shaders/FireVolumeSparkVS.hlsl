// 体積の火の火の粉（火の F4 の H5）: 1 粒 = 1 つのインスタンス、4 頂点の帯。速度の向きに伸ばした、カメラを向く小さな板を作る。
// Common.hlsli は b7 に SkyBuffer を持つので読まず、使う分だけ同じ並びで書く（行列は Common.hlsli と同じ行優先）。
#pragma pack_matrix(row_major)

cbuffer FrameBuffer : register(b0)
{
    float4x4 g_viewProjection;
    float3 g_cameraPosition;
    float g_time;
};

cbuffer FireVolumeSparks : register(b7)
{
    float3 g_sparkBoxMin;       // 火の箱の角（ワールド）
    uint g_sparkBufferIndex;    // 火の粉（StructuredBuffer<FireSpark>）の SRV の枡の番号
    float g_sparkBrightness;    // 明るさ（HDR）
    float g_sparkSize;          // 板の太さ（m）
    float2 g_sparkPadding;
};

struct FireSpark
{
    float4 PositionLife; // xyz 位置（m。火の箱の角から）、w 残りの時間（秒。0 以下は消えている）
    float4 VelocitySeed; // xyz 速度（m/秒）、w 生まれた時の残りの時間
};

struct VS_OUT
{
    float4 Position : SV_POSITION;
    float2 Corner : TEXCOORD0; // 板の中の位置（−1〜1）
    float3 Color : TEXCOORD1;  // 光る色（HDR）
};

VS_OUT main(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
{
    StructuredBuffer<FireSpark> sparks = ResourceDescriptorHeap[g_sparkBufferIndex];
    const FireSpark spark = sparks[instanceId];
    VS_OUT output;
    const float2 corner = float2(((vertexId >> 1) & 1) * 2.0f - 1.0f, (vertexId & 1) * 2.0f - 1.0f);
    output.Corner = corner;
    if (spark.PositionLife.w <= 0.0f)
    {
        // 消えている粒は、画面の外へ出して描かない
        output.Position = float4(2.0f, 2.0f, 2.0f, 1.0f);
        output.Color = float3(0.0f, 0.0f, 0.0f);
        return output;
    }
    const float3 center = g_sparkBoxMin + spark.PositionLife.xyz;
    const float3 toCamera = normalize(g_cameraPosition - center);
    const float3 speed = spark.VelocitySeed.xyz;
    const float speedLength = length(speed);
    // 板の長さの向きは速度（止まっていれば上）。幅の向きは、それとカメラの向きに直交
    const float3 along = speedLength > 1.0e-3f ? speed / speedLength : float3(0.0f, 1.0f, 0.0f);
    float3 across = cross(along, toCamera);
    across = length(across) > 1.0e-3f ? normalize(across) : float3(1.0f, 0.0f, 0.0f);
    const float age = saturate(spark.PositionLife.w / max(spark.VelocitySeed.w, 1.0e-3f)); // 1 で生まれたて、0 で消える
    const float halfLength = g_sparkSize * (1.0f + speedLength * 3.0f);
    const float halfWidth = g_sparkSize * (0.4f + 0.6f * age);
    const float3 world = center + along * corner.y * halfLength + across * corner.x * halfWidth;
    output.Position = mul(float4(world, 1.0f), g_viewProjection);
    // 熱い黄から、冷めると赤く暗くなる
    output.Color = lerp(float3(1.0f, 0.18f, 0.03f), float3(1.0f, 0.62f, 0.22f), age) * (g_sparkBrightness * age);
    return output;
}
