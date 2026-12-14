#pragma once

#include <algorithm>
#include <array>
#include <cmath>

#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"

// 色の空間の直し（sRGB の式。IEC 61966-2-1）。FW のコード（Hub の engine-math には入れていない。HUB-MOD-006）。
// 色の決まり（9e1）: C++ の色の欄（Material、光、背景、空、粒、UI、デバッグの線）は「見た目の色（sRGB の値）」で持ち、シェーダーへ書く所（cbuffer と頂点）で 1 回だけ
// 線形の値（光の量）に直す（ToShaderColor）。強さ（光、発光）は、線形に直した色に掛ける倍率。
namespace Engine {
    /// @brief 線形の色の値を、sRGB の式でガンマの値にする（0〜1 に収めてから直す）。
    /// @note  モデルの材質の色（OBJ の .mtl の Kd、glTF の baseColorFactor。どちらも線形の値で書かれる）を、見た目の色で持つ Material に写すのに使う
    ///        （ObjParser と GltfParser。8f で ObjParser の無名の名前空間から出した）。
    [[nodiscard]] inline float LinearToGamma(float value) {
        // 1 が 1 のままになるように double で計算する（float の 1.055f - 0.055f は 1 より少し小さい）
        const double linear = std::clamp(static_cast<double>(value), 0.0, 1.0);
        const double gamma = linear <= 0.0031308 ? linear * 12.92 : 1.055 * std::pow(linear, 1.0 / 2.4) - 0.055;
        return static_cast<float>(std::clamp(gamma, 0.0, 1.0));
    }

    /// @brief ガンマの値（見た目の色。sRGB の値）を、sRGB の式で線形の値（光の量）にする（LinearToGamma の逆。9e1）。
    /// @note  0〜1 に収めない: 1 を超える値は同じ式で伸ばし（HDR の色。1.5 → 約 2.54）、負の値は符号を残して大きさを直す（式が 0 で連続なので、0 の前後で滑らか）。
    ///        0 と 1 はそのまま（1 は double で計算して 1 に戻す）。
    [[nodiscard]] inline float GammaToLinear(float value) {
        const double magnitude = std::abs(static_cast<double>(value));
        const double linear = magnitude <= 0.04045 ? magnitude / 12.92 : std::pow((magnitude + 0.055) / 1.055, 2.4);
        return static_cast<float>(value < 0.0f ? -linear : linear);
    }

    /// @brief RGB の 3 つをガンマの値から線形の値にする（GammaToLinear を成分ごとに）。
    [[nodiscard]] inline Vector3 GammaToLinear(const Vector3& color) { return Vector3(GammaToLinear(color.x), GammaToLinear(color.y), GammaToLinear(color.z)); }

    /// @brief RGB をガンマの値から線形の値にし、A（不透明度。色でない）はそのまま返す。
    [[nodiscard]] inline Vector4 GammaToLinear(const Vector4& color) { return Vector4(GammaToLinear(color.x), GammaToLinear(color.y), GammaToLinear(color.z), color.w); }

    /// @brief C++ の色の欄（見た目の色）を、シェーダーへ書く値（線形の値）にする（cbuffer に色を書く所は、全部この関数を通す。9e1）。
    /// @note  中身は GammaToLinear（9e1a の ③ で切り替えた。① では恒等）。強さを掛ける色（光、発光）は、この関数で直した後に強さを掛ける。
    ///        通す所の一覧は LT12 の plan09e/notes09e1.md。
    [[nodiscard]] inline Vector3 ToShaderColor(const Vector3& color) { return GammaToLinear(color); }

    /// @brief ToShaderColor の Vector4 の版（RGB を直し、A はそのまま）。
    [[nodiscard]] inline Vector4 ToShaderColor(const Vector4& color) { return GammaToLinear(color); }

    /// @brief ToShaderColor の、RGBA の並び（的の消す色）の版（RGB を直し、A はそのまま）。
    [[nodiscard]] inline std::array<float, 4> ToShaderColor(const std::array<float, 4>& color) {
        const Vector4 converted = ToShaderColor(Vector4(color[0], color[1], color[2], color[3]));
        return { converted.x, converted.y, converted.z, converted.w };
    }
} // namespace Engine
