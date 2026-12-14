// 遮蔽（AO。7c-2）の DXR のライブラリ（lib_6_6。入口は無く、[shader("...")] の関数を export する。Directory.Build.targets が、名前の終わりが Lib.hlsl の物を
// lib_6_6 でコンパイルする）。AmbientOcclusionPass が状態オブジェクト（この 2 つの export と、シェーダーの無い空のヒットグループ）にし、画素ごとに
// DispatchRays で AmbientOcclusionRayGen を呼ぶ。
// レイ生成: 場面の的の深度から画素のワールドの位置と法線を作り（法線は、左右と上下のそれぞれで深度の差の小さい方の隣の位置の外積）、原点を法線の向きに
// 少しずらして（にきびを抑える。影線（Shadow.hlsli）と同じ考え）、法線の半球に cos 重みの光線を数本飛ばす。向きは画素の位置だけで決まる 4 × 4 の模様で回し、
// 時間では動かさない（撮った絵が決まる）。当たりのシェーダーは呼ばず（FORCE_OPAQUE、最初の当たりで止め、クローゼストヒットを飛ばす）、ミスのシェーダーが
// 「届いた」（1）を返す。届いた割合（0〜1）を生の AO に書く（ぼかしと強さは AmbientOcclusionBlurCS）。当たるインスタンスはマスク RAYTRACING_INSTANCE_MASK_OCCLUSION
// （Common.hlsli。RaytracingScene が不透明の列の全部の物に立てる）。
// ミス: ペイロードに 1 を書くだけ。

#include "AmbientOcclusion.hlsli"

static const float AO_RAY_MIN_OFFSET = 0.002f;   // 原点のずらしの最小（m。近くの画素でも面に埋まらないように）
static const float AO_RAY_OFFSET_PIXELS = 2.0f;  // 原点を、その深さの何画素分だけ法線の向きにずらすか
static const float AO_GOLDEN_RATIO_FRACTION = 0.6180339887f; // 光線ごとの方位を散らす並び（黄金比の小数部）
static const float AO_TWO_PI = 6.2831853072f;

// 4 × 4 の決まった模様（Bayer の並びを 0〜1 にした物。画素の位置だけで決まる）。ぼかしの 4 × 4 の箱がこの 1 周期を平均する
static const float AO_ROTATION_PATTERN[16] = {
    0.0f / 16.0f, 8.0f / 16.0f, 2.0f / 16.0f, 10.0f / 16.0f,
    12.0f / 16.0f, 4.0f / 16.0f, 14.0f / 16.0f, 6.0f / 16.0f,
    3.0f / 16.0f, 11.0f / 16.0f, 1.0f / 16.0f, 9.0f / 16.0f,
    15.0f / 16.0f, 7.0f / 16.0f, 13.0f / 16.0f, 5.0f / 16.0f,
};

struct AmbientOcclusionPayload
{
    float m_visible; // 1 なら光線が半径の中で何にも当たらなかった（ミスのシェーダーが書く）
};

// 法線から接空間の基底を作る（Duff らの branchless ONB。分岐なしで、どの向きの法線にも使える）
void BuildTangentFrameAO(float3 normal, out float3 tangent, out float3 bitangent)
{
    const float sign = normal.z >= 0.0f ? 1.0f : -1.0f;
    const float a = -1.0f / (sign + normal.z);
    const float b = normal.x * normal.y * a;
    tangent = float3(1.0f + sign * normal.x * normal.x * a, sign * b, -sign * normal.x);
    bitangent = float3(b, sign + normal.y * normal.y * a, -normal.y);
}

// 深度の隣の画素から法線を作る。左右と上下のそれぞれで、深度の差の小さい方の隣を選ぶ（物の縁で、隣の物の位置を混ぜて法線が倒れないように）。
// 的の外の隣（画面の端の画素）は候補にしない（LoadDepthAO と ReconstructWorldPositionAO が端に収めるので、外の隣は自分と同じ深度と位置になり、差 0 で
// 選ばれて 0 ベクトルになり、normalize が NaN になる。下の端の行で、NaN の光線の分だけ暗くなっていた。7c-2 のレビューの直し）。外積の長さが 0 のとき（1 画素の幅の物など）は、カメラへ向く法線にする。外積の向きはカメラの側にそろえる
float3 ReconstructNormalAO(Texture2D<float> depthTexture, int2 pixel, float depth, float3 position)
{
    const int2 last = int2(g_aoWidth, g_aoHeight) - 1;
    const float depthLeft = LoadDepthAO(depthTexture, pixel + int2(-1, 0));
    const float depthRight = LoadDepthAO(depthTexture, pixel + int2(1, 0));
    const float depthUp = LoadDepthAO(depthTexture, pixel + int2(0, -1));
    const float depthDown = LoadDepthAO(depthTexture, pixel + int2(0, 1));
    // 的の外の隣は差を 2 にして、必ず負けるようにする（深度の差は最大 1）
    const float diffLeft = pixel.x > 0 ? abs(depthLeft - depth) : 2.0f;
    const float diffRight = pixel.x < last.x ? abs(depthRight - depth) : 2.0f;
    const float diffUp = pixel.y > 0 ? abs(depthUp - depth) : 2.0f;
    const float diffDown = pixel.y < last.y ? abs(depthDown - depth) : 2.0f;
    const float3 dx = diffRight < diffLeft ? ReconstructWorldPositionAO(pixel + int2(1, 0), depthRight) - position
                                           : position - ReconstructWorldPositionAO(pixel + int2(-1, 0), depthLeft);
    const float3 dy = diffDown < diffUp ? ReconstructWorldPositionAO(pixel + int2(0, 1), depthDown) - position
                                        : position - ReconstructWorldPositionAO(pixel + int2(0, -1), depthUp);
    const float3 cross_ = cross(dy, dx);
    const float lengthSquared = dot(cross_, cross_);
    if (lengthSquared <= 0.0f)
    {
        return normalize(g_aoCameraPosition - position);
    }
    float3 normal = cross_ * rsqrt(lengthSquared);
    if (dot(normal, g_aoCameraPosition - position) < 0.0f)
    {
        normal = -normal;
    }
    return normal;
}

[shader("raygeneration")]
void AmbientOcclusionRayGen()
{
    const uint2 pixel = DispatchRaysIndex().xy;
    const Texture2D<float> depthTexture = ResourceDescriptorHeap[g_aoDepthTextureIndex];
    RWTexture2D<float> output = ResourceDescriptorHeap[g_aoOutputTextureIndex];
    const float depth = depthTexture.Load(int3(pixel, 0));
    if (depth >= 1.0f)
    {
        output[pixel] = 1.0f; // 空と、何も描かれていない所は遮られない
        return;
    }
    const float3 position = ReconstructWorldPositionAO(int2(pixel), depth);
    const float3 normal = ReconstructNormalAO(depthTexture, int2(pixel), depth, position);
    const float viewDepth = GetViewDepthAO(position);
    const float offset = max(AO_RAY_MIN_OFFSET, AO_RAY_OFFSET_PIXELS * viewDepth * g_aoPixelSizePerDepth);
    const float3 origin = position + normal * offset;
    float3 tangent;
    float3 bitangent;
    BuildTangentFrameAO(normal, tangent, bitangent);
    const float rotation = AO_ROTATION_PATTERN[(pixel.y & 3) * 4 + (pixel.x & 3)];
    const RaytracingAccelerationStructure scene = ResourceDescriptorHeap[g_aoAccelerationStructureIndex];
    const uint rayCount = clamp(g_aoRayCount, 1u, AO_MAX_RAY_COUNT);
    float visible = 0.0f;
    for (uint i = 0; i < rayCount; ++i)
    {
        // cos 重みの半球（円板の一様な点を持ち上げる）。仰角は光線ごとの層、方位は模様の回転 + 黄金比の並び
        const float u1 = (i + 0.5f) / rayCount;
        const float u2 = frac(rotation + i * AO_GOLDEN_RATIO_FRACTION);
        const float r = sqrt(u1);
        const float phi = AO_TWO_PI * u2;
        const float3 local = float3(r * cos(phi), r * sin(phi), sqrt(1.0f - u1));
        RayDesc ray;
        ray.Origin = origin;
        ray.Direction = tangent * local.x + bitangent * local.y + normal * local.z;
        ray.TMin = 0.0f;
        ray.TMax = g_aoRadius;
        AmbientOcclusionPayload payload;
        payload.m_visible = 0.0f;
        // 当たりのシェーダーは呼ばない: 全部を不透明として扱い（切り抜きも塗りつぶし）、最初の当たりで止め、クローゼストヒットを飛ばす。
        // ヒットグループの記録は 1 つ（空のヒットグループ）なので、記録の番号はいつも 0 にする: RayContributionToHitGroupIndex を 0、幾何の番号に掛ける
        // MultiplierForGeometryContributionToHitGroupIndex を 0（1 にすると、サブメッシュが 2 つ以上の BLAS で番号が表の外を指す。7c-2 のレビューの直し）。
        // ミスの記録の番号も 0（1 つ）
        TraceRay(scene, RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_CLOSEST_HIT_SHADER, RAYTRACING_INSTANCE_MASK_OCCLUSION, 0, 0, 0, ray, payload);
        visible += payload.m_visible;
    }
    output[pixel] = visible / rayCount;
}

[shader("miss")]
void AmbientOcclusionMiss(inout AmbientOcclusionPayload payload)
{
    payload.m_visible = 1.0f;
}
