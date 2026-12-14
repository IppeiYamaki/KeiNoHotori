#pragma once

#include <array>

#include "Engine/Utility/Math/Vector2.h"

namespace Engine {

    /// @brief 画面の 2D の UI の、基準の解像度と、縦横比が違う画面での合わせ方（Scene が 1 つ持つ。Scene::SetUiCanvasSettings）。
    /// @note  UI の置き方の単位は「基準の解像度の画素」。画面が基準と違う大きさなら、置き方の全部を同じ倍率（ComputeUiCanvasScale）で拡大して、画面の画素にする。
    struct UiCanvasSettings {
        Vector2 m_referenceResolution = { 1280.0f, 720.0f }; ///< 基準の解像度（各成分が有限で 0 より大きい。既定は窓の既定の大きさと同じで、1 単位 = 1 画素）
        float m_matchWidthOrHeight = 0.5f;                   ///< 合わせ（0〜1。0 は幅の比に、1 は高さの比に合わせ、間は 2 つの比を重み付きの幾何平均で混ぜる）
    };

    /// @brief 置き方の設定が使える値か（基準の解像度の各成分が有限で 0 より大きく、合わせが 0〜1）。
    [[nodiscard]] bool IsValidUiCanvasSettings(const UiCanvasSettings& settings);

    /// @brief 画面の 2D の四角 1 つの置き方（y は上向きで、画面の左下が (0, 0)）。単位は基準の解像度の画素。
    /// @note  四角の大きさ = (アンカーの最大 − 最小) × 画面の大きさ + 大きさの差。ピボット（四角の中の 0〜1 の点。左下が (0, 0)）の位置 =
    ///        アンカーの最小と最大をピボットで混ぜた点 + アンカーからの位置。回転は、ピボットの周りに左回りが正。
    ///        アンカーの最小と最大が同じ（点のアンカー）なら、大きさの差がそのまま四角の大きさになる。違えば（伸びるアンカー）、画面に合わせて伸びる。
    struct UiRectLayout {
        Vector2 m_anchorMin = { 0.5f, 0.5f };     ///< アンカーの最小（画面の大きさに対する 0〜1。各成分が m_anchorMax 以下）
        Vector2 m_anchorMax = { 0.5f, 0.5f };     ///< アンカーの最大（0〜1）
        Vector2 m_pivot = { 0.5f, 0.5f };         ///< ピボット（四角の大きさに対する割合。有限なら 0〜1 の外でもよい）
        Vector2 m_anchoredPosition;               ///< アンカーからの位置（ピボットの位置を、アンカーの点からずらす量。有限）
        Vector2 m_sizeDelta = { 100.0f, 100.0f }; ///< 大きさの差（アンカーの四角の大きさに足す量。有限。点のアンカーなら大きさそのもの）
        float m_rotation = 0.0f;                  ///< 回転（ラジアン。有限。ピボットの周りに左回りが正）
    };

    /// @brief 置き方が使える値か（アンカーが 0〜1 で最小 ≤ 最大、ほかが有限）。
    [[nodiscard]] bool IsValidUiRectLayout(const UiRectLayout& layout);

    /// @brief 置き方の単位（基準の解像度の画素）を、画面の画素にする倍率。
    ///        倍率 = (画面の幅 ÷ 基準の幅)^(1 − 合わせ) × (画面の高さ ÷ 基準の高さ)^合わせ（幅と高さの比の重み付きの幾何平均。2 倍の画面と 1/2 倍の画面で
    ///        同じ形に効く）。
    /// @return 画面の幅か高さが 0 以下か、設定が使えない値なら 0
    [[nodiscard]] float ComputeUiCanvasScale(int screenWidth, int screenHeight, const UiCanvasSettings& settings);

    /// @brief 置き方から、画面の画素（Release はクライアント領域、Debug は Game の窓の絵（出力）の左上が原点。y は下。Input::GetMousePosition と同じ）の 4 つの角を作る。
    /// @param screenWidth  画面の幅（画素）
    /// @param screenHeight 画面の高さ（画素）
    /// @param settings     基準の解像度と合わせ方
    /// @param layout       置き方
    /// @param outCorners   作った角（絵の左上・右上・左下・右下の順。回した四角でも絵の同じ角。false のときは変えない）
    /// @return 作れたら true。画面が 0 の大きさ、使えない設定か置き方、四角の大きさのどちらかの軸が 0 以下、角が有限でない、画素にした角が float の丸めで
    ///         潰れて面積が 0 になる（とても遠い位置や、とても小さい大きさ）ときは false（描かない）
    [[nodiscard]] bool TryBuildUiQuad(int screenWidth, int screenHeight, const UiCanvasSettings& settings, const UiRectLayout& layout, std::array<Vector2, 4>& outCorners);

    /// @brief 置き方から作った四角（画面の画素の 4 つの角と、基準の解像度の画素での大きさ。TryBuildUiRectFrame の結果）。
    struct UiRectFrame {
        std::array<Vector2, 4> m_corners; ///< 画面の画素の、左上・右上・左下・右下の角（TryBuildUiQuad と同じ）
        Vector2 m_size;                   ///< 四角の大きさ（基準の解像度の画素。各成分が 0 より大きい）
    };

    /// @brief 置き方から、画面の画素の 4 つの角と、四角の大きさ（基準の解像度の画素）を作る（UiText が、四角の中に字を並べるのに使う）。
    /// @param outFrame 作った四角（false のときは変えない）
    /// @return TryBuildUiQuad と同じ条件で、作れたら true
    [[nodiscard]] bool TryBuildUiRectFrame(int screenWidth, int screenHeight, const UiCanvasSettings& settings, const UiRectLayout& layout, UiRectFrame& outFrame);

    /// @brief 親の四角（UiRectFrame）の中に、子の置き方の四角を作る（UI の入れ子。9e4b）。子のアンカーは親の四角の大きさに対する割合、位置と大きさの差は
    ///        基準の解像度の画素（画面が親のときと同じ単位）。子の四角は、親の回転のない枠の中で置いて子の回転を掛け、親の角で画面の画素にする（親の回転と
    ///        倍率が、そのまま子に効く）。
    /// @param parent   親の四角（TryBuildUiRectFrame か、この関数で作った物）
    /// @param outFrame 作った四角（false のときは変えない）
    /// @return 作れたら true。親の四角が大きさか面積を持たない、置き方が使えない値、四角の大きさのどちらかの軸が 0 以下、角が有限でないか面積が 0 なら false
    [[nodiscard]] bool TryBuildUiRectFrameInParent(const UiRectFrame& parent, const UiRectLayout& layout, UiRectFrame& outFrame);

    /// @brief 四角の左上を原点にした点（x は右、y は下。基準の解像度の画素）を、回転と拡大を含めて画面の画素にする。
    /// @return 左上の角 + x ÷ 幅 × (右上 − 左上) + y ÷ 高さ × (左下 − 左上)（大きさが 0 の軸は割らずに 0 として扱う）
    [[nodiscard]] Vector2 MapUiRectPoint(const UiRectFrame& frame, const Vector2& point);

    /// @brief 点が、4 つの角（TryBuildUiQuad の順）の四角の中か（縁を含む）。面積が 0 か有限でない四角は、どの点も中にしない。
    [[nodiscard]] bool IsPointInsideUiQuad(const std::array<Vector2, 4>& corners, const Vector2& point);

} // namespace Engine
