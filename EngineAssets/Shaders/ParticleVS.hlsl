// 標準の Particle シェーダーの頂点シェーダー。粒ごとの頂点（ワールドの位置、板の 1 辺の長さ、色）と SV_VertexID（0〜3）から、
// カメラを向く板の 4 つの角を作る（ParticlePass が三角形の帯で 4 頂点 × 粒の数を描く）。

#include "ColorSpace.hlsli"
#include "Common.hlsli"

struct VS_IN
{
    float3 Position : POSITION0; // 粒の中心（ワールドの位置。C++ の ParticleInstance::m_position）
    float Size : SIZE0;          // 板の 1 辺の長さ（ワールドの長さ）
    float4 Color : COLOR0;       // 粒の色（乗算済みでないアルファ）
    uint VertexId : SV_VertexID; // 板の角の番号（0 左下、1 左上、2 右下、3 右上。三角形の帯の順）
};

struct VS_OUT
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEXCOORD0;
    float4 Color : COLOR0;
};

VS_OUT main(VS_IN In)
{
    // 角の (x, y) は 0 か 1。番号の bit1 が x、bit0 が y
    const float2 corner = float2((In.VertexId >> 1) & 1, In.VertexId & 1);
    // カメラの右と上の向き（ワールドの向き）は、ビュー行列の 0 列と 1 列（行ベクトルの形の行列なので、列がカメラの軸）
    const float3 cameraRight = float3(g_view._11, g_view._21, g_view._31);
    const float3 cameraUp = float3(g_view._12, g_view._22, g_view._32);
    const float3 worldPosition = In.Position + (cameraRight * (corner.x - 0.5f) + cameraUp * (corner.y - 0.5f)) * In.Size;

    VS_OUT Out;
    Out.Position = mul(float4(worldPosition, 1.0f), g_viewProjection);
    // テクスチャの v は下向きなので、板の上の角を v = 0 にする
    Out.TexCoord = float2(corner.x, 1.0f - corner.y);
    // 粒の色は見た目の色で頂点に入っている（ParticlePass が粒ごとの頂点をそのまま写す）ので、ここで線形の値にする（A はそのまま。9e1）
    Out.Color = float4(SrgbToLinear(In.Color.rgb), In.Color.a);
    return Out;
}
