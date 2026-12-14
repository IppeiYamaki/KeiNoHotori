// 色の空間の直し（sRGB の式。IEC 61966-2-1。C++ は Utility/Math/ColorSpace.h の GammaToLinear / LinearToGamma。9e1）。
// 色の決まり: シェーダーの中の色は線形の値（光の量）。C++ が cbuffer と頂点に書く所で直し、色のテクスチャは sRGB の形式の SRV で読む（読むと線形の値）。
// HLSL の中で直してよいのは 4 か所と Debug の表示だけ: 見た目の色で計算するシェーダー（Toon）の入口と出口、合成の出口、粒の頂点シェーダー（粒ごとの色）、
// Debug の途中の的の窓の表示（DebugTargetViewPS）と、材質の値を色で見る表示（MaterialDebugView.hlsli。色でない値を、画面の値が材質の値になるように直す。9e1b）。
#ifndef ENGINE_COLOR_SPACE_HLSLI
#define ENGINE_COLOR_SPACE_HLSLI

// sRGB の値（見た目の色）を線形の値にする（1 を超える値も同じ式で伸ばし、負の値は符号を残す）
float3 SrgbToLinear(float3 value)
{
    const float3 magnitude = abs(value);
    const float3 low = magnitude / 12.92f;
    const float3 high = pow((magnitude + 0.055f) / 1.055f, 2.4f);
    // HLSL 2021 のベクトルの三項演算子は誤りなので select にする
    return sign(value) * select(magnitude <= 0.04045f, low, high);
}

// 線形の値を sRGB の値にする（SrgbToLinear の逆。1 を超える値と負の値も同じ形で直す）
float3 LinearToSrgb(float3 value)
{
    const float3 magnitude = abs(value);
    const float3 low = magnitude * 12.92f;
    const float3 high = 1.055f * pow(magnitude, 1.0f / 2.4f) - 0.055f;
    return sign(value) * select(magnitude <= 0.0031308f, low, high);
}

#endif // ENGINE_COLOR_SPACE_HLSLI
