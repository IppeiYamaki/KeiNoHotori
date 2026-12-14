#pragma once

#if ENGINE_DEBUG_TOOLS

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace Engine {
    /// @brief 窓を置く場所の種類（DebugImGuiSystem::RegisterDefaultDock。8c-1）。配置（DebugLayout）ごとに、どの節へ入れるかが決まる（GetDebugLayoutSlot。9l）。
    enum class DebugDockArea : std::uint8_t {
        Left,         ///< 階層
        Center,       ///< Game の窓
        RightTop,     ///< インスペクター
        RightBottom,  ///< Game の「デバッグ」の窓
        Bottom,       ///< ログ・資産と、ほかの見る物の窓（同じ場所の窓はタブで並ぶ）
        SceneView,    ///< Scene の窓（9l）
        Project,      ///< プロジェクトの窓（9l）
        SceneTools,   ///< Scene の窓の隣のタブ（途中の的の窓。従来の配置ではログと同じ所。配置の頼み 2026-11-25）
    };

    /// @brief 窓の配置（Unity の Layout。画面の一番上の帯の右の端の一覧と「窓 > 配置」で選ぶ。9l）。並びは一覧の順。
    enum class DebugLayout : std::uint8_t {
        FourColumns, ///< 4 列（既定）。左の列に Scene と途中の的（上）と Game（下）、真ん中の上に階層とプロジェクト、真ん中の下に資産・デバッグ・ログ、右にインスペクター
        Classic,     ///< 従来（8c-1 からの既定。左に階層、真ん中に Game と Scene のタブ、右にインスペクターと「デバッグ」、真ん中の下にログとプロジェクト。前の名前 Default）
        Tall,        ///< 縦長（Unity の Tall）。左に大きく Scene・Game・途中の的のタブ、真ん中の上に階層、下にプロジェクトと資産・デバッグ・ログ、右にインスペクター
        Wide,        ///< 横長（Unity の Wide）。上に Scene・Game・途中の的のタブ、左に階層、右にインスペクター、下の端から端までにプロジェクトと資産・デバッグ・ログ
    };

    /// @brief 起動で使う配置（imgui.ini に名前が無いとき）。
    inline constexpr DebugLayout kDefaultDebugLayout = DebugLayout::FourColumns;

    /// @brief 配置の数（DebugLayout の値は 0 から続く）。
    inline constexpr std::size_t kDebugLayoutCount = 4;

    /// @brief 配置の中の節（DockBuilder で分けた 1 つの場所）。配置ごとに使う節が違う（1 つの配置を作る間だけ使うので、名前の違う配置で同じ節を使い回す）。
    enum class DebugLayoutSlot : std::uint8_t {
        // 従来（Classic）
        Left,        ///< 左
        Center,      ///< 真ん中
        RightTop,    ///< 右の上
        RightBottom, ///< 右の下
        Bottom,      ///< 真ん中の下
        // 4 列（FourColumns）・縦長（Tall）・横長（Wide）
        ViewTop,     ///< 絵の場所（4 列: 左の列の上の Scene と途中の的。縦長と横長: Scene・Game・途中の的のタブ）
        ViewBottom,  ///< 4 列の左の列の下（Game）
        Hierarchy,   ///< 階層（4 列: 真ん中の上の左。縦長: 真ん中の上。横長: 左）
        ToolTop,     ///< 4 列の真ん中の上の右（プロジェクト）
        ToolBottom,  ///< 見る物のタブ（4 列: 真ん中の下の広い節。縦長: 真ん中の下。横長: 下の端から端まで）
        Inspector,   ///< インスペクター（右の列）
    };

    /// @brief 節の数（DebugLayoutSlot の値は 0 から続く。節の ID の表の大きさ）。
    inline constexpr std::size_t kDebugLayoutSlotCount = static_cast<std::size_t>(DebugLayoutSlot::Inspector) + 1;

    /// @brief 配置の中で、その場所の種類の窓を入れる節（値の関数。ImGui を使わない）。
    [[nodiscard]] DebugLayoutSlot GetDebugLayoutSlot(DebugLayout layout, DebugDockArea area);

    /// @brief imgui.ini に残す配置の名前（英字。[FW12Editor][Layout] の Name= の値）。
    [[nodiscard]] std::string_view GetDebugLayoutKey(DebugLayout layout);

    /// @brief imgui.ini の名前から配置を引く。
    /// @return 知らない名前（後の版で消した配置など）は std::nullopt
    [[nodiscard]] std::optional<DebugLayout> FindDebugLayoutByKey(std::string_view key);

    /// @brief 絵を出す窓（Game と Scene）の大きさのうち、絵の場所でない分（画素。タブの行、道具の帯、Scene の左の道具の列と下の帯。9l）。
    struct DebugViewChrome {
        float m_width = 0.0f;  ///< 横の分（窓の幅 − 絵の場所の幅）
        float m_height = 0.0f; ///< 縦の分（窓の高さ − 絵の場所の高さ）
    };

    /// @brief 4 列の配置の左の列（上に Game、下に Scene）の大きさ（SolveDebugViewColumn。9l）。
    struct DebugViewColumnSize {
        float m_width = 0.0f;        ///< 列の幅（画素）
        float m_topHeight = 0.0f;    ///< 上の窓（Game）の高さ（画素。下の窓は列の高さの残り）
        bool m_isAspectKept = false; ///< 上と下の絵の場所が、両方とも縦横比どおりか（限りで止めたときは false）
    };

    /// @brief 4 列の配置の左の列の幅と、上と下の分け目を求める（値の関数。ImGui を使わない。9l）。
    ///        上の窓の絵の場所（幅 W − 上の横の分、高さ h − 上の縦の分）と、下の窓の絵の場所（幅 W − 下の横の分、高さ H − h − 下の縦の分）が、
    ///        両方とも aspect（幅 ÷ 高さ）になる W と h を、2 つの式で解く。
    /// @param columnHeight 列の高さ H（dockspace の高さ）
    /// @param top          上の窓（Game）の飾り
    /// @param bottom       下の窓（Scene）の飾り
    /// @param aspect       絵の縦横比（16:9 なら 16 / 9）
    /// @param minWidth     列の幅の下限（窓の最小の幅）
    /// @param maxWidth     列の幅の上限（ほかの列の場所を残す幅）
    /// @param minHeight    上と下の窓の高さの下限（窓の最小の高さ）
    /// @return 列の幅と上の高さ。上と下の高さは [minHeight, H − minHeight] に、幅は [minWidth, maxWidth] に収める（収めたら m_isAspectKept は false。
    ///         上の高さを止めたときの幅は、上と下の絵がはみ出さない方の幅）。高さが足りない（H < 2 × minHeight）か、縦横比が 0 以下か、上限が下限より
    ///         小さいときは、幅 maxWidth と minWidth の大きい方、上の高さ H / 2。値が有限でないときは、幅 0、上の高さ 0。どちらも m_isAspectKept は false
    [[nodiscard]] DebugViewColumnSize SolveDebugViewColumn(float columnHeight, DebugViewChrome top, DebugViewChrome bottom, float aspect, float minWidth,
        float maxWidth, float minHeight);
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
