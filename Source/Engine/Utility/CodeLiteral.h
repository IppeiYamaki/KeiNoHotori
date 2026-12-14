#pragma once

#if ENGINE_DEBUG_TOOLS

#include <cstdint>
#include <string>
#include <string_view>

#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    /// @brief float を C++ のリテラルにする（例: 5.5f、1000.0f、1e-05f）。読み戻すと同じ値になる最短の桁にする。
    /// @param value 書く値
    /// @return リテラルの文字。-0 は 0.0f、NaN と無限大は std::numeric_limits<float> の式
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（デバッグ表示の「コードとしてコピー」用）。状態を持たず、Scene からも使える。
    [[nodiscard]] std::string ToCodeLiteral(float value);

    /// @brief Vector2 を C++ の式にする（例: Engine::Vector2(1.0f, 2.0f)。FW12-NAM-003）。
    /// @param value 書く値
    /// @return 式の文字
    [[nodiscard]] std::string ToCodeLiteral(const Vector2& value);

    /// @brief Vector3 を C++ の式にする（例: Engine::Vector3(1.0f, 2.0f, 3.0f)。FW12-NAM-003）。
    /// @param value 書く値
    /// @return 式の文字
    [[nodiscard]] std::string ToCodeLiteral(const Vector3& value);

    /// @brief Vector4 を C++ の式にする（例: Engine::Vector4(0.1f, 0.1f, 0.15f, 1.0f)。色の A も書く）。
    /// @param value 書く値
    /// @return 式の文字
    [[nodiscard]] std::string ToCodeLiteral(const Vector4& value);

    /// @brief bool を C++ のリテラルにする（true / false）。
    /// @param value 書く値
    /// @return リテラルの文字
    /// @note  int、double、std::size_t を渡すと、float の版、この版、std::uint32_t の版のどれにもなり、あいまいな呼び出しになる
    ///        （小数は float に、符号なし整数は std::uint32_t にしてから渡す）。
    [[nodiscard]] std::string ToCodeLiteral(bool value);

    /// @brief 符号なし整数を C++ のリテラルにする（例: 1000u）。設定の値が符号なし整数のセッターの行に使う。
    /// @param value 書く値
    /// @return リテラルの文字
    [[nodiscard]] std::string ToCodeLiteral(std::uint32_t value);

    /// @brief UTF-16 の文を、C++ のワイド文字列のリテラルにする（例: L"板を出し入れ"。UTF-8 の文字で返す。ソースは /utf-8 なので、そのまま貼れる）。
    /// @param text 書く文
    /// @return リテラルの文字。\、"、改行（\n）、復帰（\r）、タブ（\t）は逃がし、ほかの制御文字は 8 進の 3 桁で逃がす。対になっていないサロゲートは U+FFFD
    [[nodiscard]] std::string ToWideStringCodeLiteral(std::wstring_view text);

    /// @brief ポインタ（文字列を含む）を渡したとき、bool の版が黙って選ばれないようにする。
    /// @param value 渡されたポインタ
    /// @return 無い（= delete なので、呼ぶとビルドエラーになる）
    std::string ToCodeLiteral(const void* value) = delete;

    /// @brief 度を、ラジアンにする式にする（例: Engine::Math::ToRadians(60.0f)）。度は 1e-4 で丸める（ToDegrees(ToRadians(1)) が 0.99999994 になるため）。
    /// @param degrees 角度（度）
    /// @return 式の文字（Engine::Math::ToRadians( で包んだもの）
    [[nodiscard]] std::string ToDegreeCodeLiteral(float degrees);

    /// @brief ラジアンの角度を C++ の式にする。1e-4 で丸めた度から作り直して同じ値になるときは Engine::Math::ToRadians(<度>)、
    ///        ならないときはラジアンのリテラル（例: 0.5f）。どちらも読み戻すと同じ値になる。
    /// @param radians 角度（ラジアン）
    /// @return 式の文字
    [[nodiscard]] std::string ToAngleCodeLiteral(float radians);
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
