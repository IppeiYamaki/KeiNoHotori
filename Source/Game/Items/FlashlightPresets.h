#pragma once

#include <string_view>

/// @brief 懐中電灯の光の値（スポット）。
struct FlashlightValues final {
    float m_intensity = 0.0f;  ///< 強さ
    float m_range = 0.0f;      ///< 届く距離（m）
    float m_outerAngle = 0.0f; ///< 外側の全角（ラジアン）
    float m_innerAngle = 0.0f; ///< 内側の全角（ラジアン）
};

/// @brief 懐中電灯の光の値の案（D3D12 にも Scene にも触れない CPU の値。見た目の計画 plan_settings_look.md の S3 の続き）。
/// @note  手の確かめの間だけの仮の口: 環境変数 G01_FLASHLIGHT が "X" か "Y" なら、起動の時にその案の値にする（無いか、ほかの値なら今の値）。
///        "Z" か "W" なら、手の確かめの答え（「懐中電灯はもっと明るくていいのと、境目をもっとはっきりしていいです」）の後に足した案。
///        ユーザーが選んだら、その値を kCurrent にして、この口と起動の .bat を外す。
namespace FlashlightPresets {
    /// @brief 案を選ぶ環境変数の名前。
    inline constexpr const char* kVariable = "G01_FLASHLIGHT";
    /// @brief 今の値（S3。強さは 5 から、届く距離は 24 m から上げた。ユーザーの言葉「懐中電灯はもう少し明るく」。夜の露出を 2.4 → 1.5 に下げた分も足した）。
    inline constexpr FlashlightValues kCurrent{ 12.0f, 30.0f, 0.62f, 0.30f };
    /// @brief 案 X（広く、強く。照らす丸が約 1.5 倍の幅）と、案 Y（もっと広く、もっと強く。約 1.7 倍の幅）。
    inline constexpr FlashlightValues kWide{ 24.0f, 35.0f, 0.90f, 0.50f };
    inline constexpr FlashlightValues kWider{ 40.0f, 40.0f, 1.05f, 0.60f };
    /// @brief 案 Z（Y より明るく、縁をはっきり。外は Y と同じ幅、内を外に近づけて、明るさが落ちる帯を Y の約 3 割に）と、
    ///        案 W（もっと明るく、もっとはっきり。帯は Y の約 2 割）。縁の帯は、外と内の半角の差（FW12 は cos の間で直線に落とす）。
    inline constexpr FlashlightValues kBrightSharp{ 70.0f, 45.0f, 1.05f, 0.92f };
    inline constexpr FlashlightValues kBrighterSharper{ 110.0f, 50.0f, 1.10f, 1.00f };

    /// @brief 環境変数の値から、光の値を選ぶ。
    /// @param value 環境変数の値（"X"・"Y"・"Z"・"W"。大文字だけ）
    /// @return 選んだ値（ほかの値なら kCurrent）
    [[nodiscard]] constexpr FlashlightValues Choose(std::string_view value) {
        if (value == "X") {
            return kWide;
        }
        if (value == "Y") {
            return kWider;
        }
        if (value == "Z") {
            return kBrightSharp;
        }
        if (value == "W") {
            return kBrighterSharper;
        }
        return kCurrent;
    }
} // namespace FlashlightPresets
