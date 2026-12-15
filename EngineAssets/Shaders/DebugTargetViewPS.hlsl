// 途中の的を Debug の窓に出すため、8 ビットの表示用の的へ写す全画面の三角形のピクセルシェーダー（DebugTargetViewPass。頂点のシェーダーは FullScreenVS。
// Debug の確かめの道具。9e1 の a⑤。キューブの面とミップの読み方は 9e1c の c②）。番号 5（ポストエフェクトの入力）に読む的の SRV（1 サンプル）を置き、値は
// MaterialBuffer（b2）の g_custom で受ける（標準のシェーダーは g_custom を読まないので、このパスが自分の値に使う）:
//   g_custom[0] = (表示の方式, 表示の露出（行の倍率を掛けた物）, 深度の表示の距離, 0)、g_custom[1] = (射影行列の _33, 射影行列の _43, 0, 0)、
//   g_custom[2] = (番号 5 の SRV の形, キューブの面, ミップ, 0)
// SRV の形（C++ の DebugTargetShape。一覧の行が決め、窓で選ぶ面やミップでは変わらない）が、番号 5 の SRV の次元を決める: Texture2D は TEXTURE2D、CubeFaces は
// キューブの 6 面を並べた TEXTURE2DARRAY（D3D の面の並び +X、-X、+Y、-Y、+Z、-Z。TEXTURECUBE の SRV は配列の 1 枚として読めないので置かない）。番号 5 は、
// その形の型で、一様な分かれ道の中でだけ引く（SRV と違う型で引くのは未定義の動作で、デバッグレイヤーは何も言わず、GPU ベースの検証だけが文を出す。9aa の
// Texture2DMS と同じ。番号 12 を一様な分かれ道の中でだけ TextureCube で引く PbrPixel.hlsli と同じ形）。面とミップは、C++ が行の数に収めた後、ここでも SRV の
// 枚数とミップの数で収める（外を読まない）。
// 読む的の画素は、表示用の的の UV から、読むミップの最も近い画素を Load で読む。表示用の的の大きさは、読む的のミップ 0 の大きさで決まる（長い的は縮め、短い的は
// 整数倍に広げる。C++ の ComputeDebugTargetDisplaySize）ので、縮めた的は細い線が抜けることがあり、広げた的と粗いミップは 1 画素が四角の塊になる。キューブの面の
// 絵は D3D の決まりのまま（面の中の左上が (0, 0)、v は下へ。裏返さない）。

#include "ColorSpace.hlsli"
#include "FullScreen.hlsli"

// 表示の方式（C++ の DebugTargetViewMode と同じ番号）
static const uint DEBUG_TARGET_VIEW_LINEAR_COLOR = 0u;
static const uint DEBUG_TARGET_VIEW_DISPLAY_COLOR = 1u;
static const uint DEBUG_TARGET_VIEW_DEPTH = 2u;
static const uint DEBUG_TARGET_VIEW_SINGLE_CHANNEL = 3u;
static const uint DEBUG_TARGET_VIEW_MOTION_VECTOR = 4u;

// 番号 5 の SRV の形（C++ の DebugTargetShape と同じ番号）
static const uint DEBUG_TARGET_SHAPE_TEXTURE_2D = 0u;
static const uint DEBUG_TARGET_SHAPE_CUBE_FACES = 1u;

// 番号 5 を、キューブの 6 面を並べた TEXTURE2DARRAY として引く（形が DEBUG_TARGET_SHAPE_CUBE_FACES の描画でだけ呼ぶ。共有の Common.hlsli には置かない
// （全部のシェーダーと Game のシェーダーに口を増やさない））
Texture2DArray<float4> GetDebugTargetCubeFaces() { return ResourceDescriptorHeap[g_postEffectSourceTextureIndex]; }

// 表示用の的の UV（左上 (0, 0)、右下 (1, 1)）に最も近い、size の的の画素
int2 GetDebugTargetPixelPS(float2 uv, uint2 size)
{
    return int2(min(uint2(uv * float2(size)), size - 1u));
}

// 頼まれたミップを、SRV のミップの数 levels の中に収める
uint ClampDebugTargetMipPS(uint requestedMip, uint levels)
{
    return min(requestedMip, max(levels, 1u) - 1u);
}

// TEXTURE2D の SRV の、ミップ requestedMip を読む（ミップが 1 つの的は 0。9e1 の a⑤ の読み方）
float4 LoadDebugTargetTexture2D(float2 uv, uint requestedMip)
{
    const Texture2D source = GetPostEffectSourceTexture();
    uint width;
    uint height;
    uint levels;
    source.GetDimensions(0u, width, height, levels);
    const uint mip = ClampDebugTargetMipPS(requestedMip, levels);
    const uint2 size = max(uint2(width, height) >> mip, uint2(1u, 1u));
    return source.Load(int3(GetDebugTargetPixelPS(uv, size), int(mip)));
}

// キューブの 6 面の TEXTURE2DARRAY の SRV（EnvironmentMap::GetCubeArraySrvIndex）の、面 requestedFace・ミップ requestedMip の 1 枚を読む（9e1c の c②）
float4 LoadDebugTargetCubeFace(float2 uv, uint requestedFace, uint requestedMip)
{
    const Texture2DArray<float4> faces = GetDebugTargetCubeFaces();
    uint width;
    uint height;
    uint elements;
    uint levels;
    faces.GetDimensions(0u, width, height, elements, levels);
    const uint face = min(requestedFace, max(elements, 1u) - 1u);
    const uint mip = ClampDebugTargetMipPS(requestedMip, levels);
    const uint2 size = max(uint2(width, height) >> mip, uint2(1u, 1u));
    return faces.Load(int4(GetDebugTargetPixelPS(uv, size), int(face), int(mip)));
}

float4 main(VS_FULL_SCREEN_OUT In) : SV_TARGET
{
    // 一様な分かれ道（1 回の描画の全部の画素が同じ道）。型の違う引き方を両方の道で行わないように、平らにしない
    float4 value;
    [branch]
    if (uint(g_custom[2].x) == DEBUG_TARGET_SHAPE_CUBE_FACES)
    {
        value = LoadDebugTargetCubeFace(In.TexCoord, uint(g_custom[2].y), uint(g_custom[2].z));
    }
    else
    {
        value = LoadDebugTargetTexture2D(In.TexCoord, uint(g_custom[2].z));
    }
    const uint mode = uint(g_custom[0].x);
    float3 color = value.rgb;
    if (mode == DEBUG_TARGET_VIEW_LINEAR_COLOR)
    {
        color = LinearToSrgb(saturate(value.rgb * g_custom[0].y));
    }
    else if (mode == DEBUG_TARGET_VIEW_DEPTH)
    {
        // 透視の射影（左手系。標準の Z）の深度 d から、ビューの奥行き z = _43 / (d − _33) を求め、表示の距離で 0〜1 にして、近いほど明るい灰色にする（消したままの 1 は黒）。
        // _43 は負なので d − _33（= _43 / z）もいつも負で、0 で割らないように −1e-6 より 0 に近づけない（z が約 1e5 を超える所だけに効き、そこは黒）
        const float depth = value.r;
        const float viewZ = g_custom[1].y / min(depth - g_custom[1].x, -1e-6f);
        const float gray = depth >= 1.0f ? 0.0f : 1.0f - saturate(viewZ / max(g_custom[0].z, 1e-3f));
        color = float3(gray, gray, gray);
    }
    else if (mode == DEBUG_TARGET_VIEW_SINGLE_CHANNEL)
    {
        color = float3(value.r, value.r, value.r);
    }
    else if (mode == DEBUG_TARGET_VIEW_MOTION_VECTOR)
    {
        // 画面の UV の差（今 − 前）に表示の露出を掛け、0.5 を足す（動かない画素は灰色。右へ動くと赤く、下へ動くと緑に寄る。TAA の t1）
        color = float3(0.5f + value.r * g_custom[0].y, 0.5f + value.g * g_custom[0].y, 0.5f);
    }
    return float4(saturate(color), 1.0f);
}
