#pragma once

#if ENGINE_DEBUG_TOOLS
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>

namespace Engine {
    struct TrackedResource;

    /// @brief 途中の的を Debug の窓に出すときの表示の方式（9e1 の a⑤。DebugTargetViewPS.hlsl の DEBUG_TARGET_VIEW_* と同じ番号）。
    enum class DebugTargetViewMode : std::uint8_t {
        LinearColor,   ///< 線形の色（表示の露出を掛けて 0〜1 に切り、sRGB に直す。場面の的、ブルームの段、環境のキューブマップと球面調和）
        DisplayColor,  ///< 見た目の色（そのまま。FXAA の中間の的）
        Depth,         ///< 透視の深度（近い面と遠い面から距離に直し、表示の距離で 0〜1 にした灰色。近いほど明るい。場面の深度）
        SingleChannel, ///< 1 つの値（R を灰色。AO の的、影の絵）
        MotionVector,  ///< 2 つの値の向き（R と G に表示の露出を掛けて 0.5 を足した色。動かない画素は灰色。モーションベクトルの的。TAA の t1）
    };

    /// @brief 途中の的の、番号 5 に置く SRV の形（9e1c の c②。DebugTargetViewPS.hlsl の DEBUG_TARGET_SHAPE_* と同じ番号）。PS は番号 5 を、この形の型でだけ引く
    ///        （SRV と違う型で引くのは未定義の動作で、文は GPU ベースの検証にしか出ない）。窓で選ぶ面やミップでは変わらない。
    enum class DebugTargetShape : std::uint8_t {
        Texture2D, ///< TEXTURE2D の SRV
        CubeFaces, ///< キューブの 6 面を並べた TEXTURE2DARRAY の SRV（ArraySize 6、面は kDebugTargetCubeFaceNames の並び。TEXTURECUBE の SRV は配列の 1 枚として読めないので渡さない）
    };

    /// @brief キューブの面の数と名前（D3D の面の並び。DebugTargetShape::CubeFaces の配列の 1 枚の番号と同じ順。窓の「面」の欄が出し、パスが面を収める。
    ///        言語で変わらないので訳さない。字は ASCII の - にする（ImGui の字形に無い字を避ける））。
    inline constexpr std::uint32_t kDebugTargetCubeFaceCount = 6;
    inline constexpr std::array<const char*, kDebugTargetCubeFaceCount> kDebugTargetCubeFaceNames = { "+X", "-X", "+Y", "-Y", "+Z", "-Z" };

    /// @brief 表示用の的の長い辺の上限と、整数倍に広げる目安（画素）。
    inline constexpr std::uint32_t kDebugTargetMaxDisplaySize = 1024;
    inline constexpr std::uint32_t kDebugTargetMinDisplaySize = 256;
    static_assert(kDebugTargetMinDisplaySize <= kDebugTargetMaxDisplaySize);

    /// @brief 表示用の的の大きさ（画素）。
    struct DebugTargetDisplaySize final {
        std::uint32_t m_width = 0;
        std::uint32_t m_height = 0;
    };

    /// @brief 読む的のミップ 0 の大きさから、表示用の的の大きさを決める（縦横の比を保つ。長い辺が kDebugTargetMaxDisplaySize を超える的は、それに縮める（9e1 の a⑤ の式）。
    ///        長い辺が kDebugTargetMinDisplaySize の半分以下の的は、それを超えない整数倍に広げる（PS が最も近い画素を読むので、1 画素が四角の塊になる。9 × 1 は 252 × 28、
    ///        64 × 64 は 256 × 256）。あいだの的はそのまま）。幅か高さが 0 なら 0 × 0。
    /// @note  大きさはミップ 0 で決めるので、キューブの面やミップを替えても表示用の的を作り直さない（9e1c の c②）。
    [[nodiscard]] inline DebugTargetDisplaySize ComputeDebugTargetDisplaySize(std::uint32_t width, std::uint32_t height) {
        if (width == 0 || height == 0) {
            return {};
        }
        const std::uint32_t longSide = std::max(width, height);
        if (longSide > kDebugTargetMaxDisplaySize) {
            const double scale = static_cast<double>(kDebugTargetMaxDisplaySize) / static_cast<double>(longSide);
            return { std::max(1u, static_cast<std::uint32_t>(std::lround(width * scale))), std::max(1u, static_cast<std::uint32_t>(std::lround(height * scale))) };
        }
        const std::uint32_t factor = std::max(1u, kDebugTargetMinDisplaySize / longSide);
        return { width * factor, height * factor };
    }

    /// @brief 長い辺の比を保ったまま、width × height の的を maxWidth × maxHeight の枠に収める大きさ（拡大もする。Game の窓いっぱいに途中の的を出すとき。
    ///        どれかが 0 なら 0 × 0。どちらの辺も 1 以上にする）。
    [[nodiscard]] inline DebugTargetDisplaySize ComputeDebugTargetFitSize(std::uint32_t width, std::uint32_t height, std::uint32_t maxWidth, std::uint32_t maxHeight) {
        if (width == 0 || height == 0 || maxWidth == 0 || maxHeight == 0) {
            return {};
        }
        const double scale = std::min(static_cast<double>(maxWidth) / static_cast<double>(width), static_cast<double>(maxHeight) / static_cast<double>(height));
        return { std::clamp(static_cast<std::uint32_t>(std::lround(width * scale)), 1u, maxWidth), std::clamp(static_cast<std::uint32_t>(std::lround(height * scale)), 1u, maxHeight) };
    }

    /// @brief 途中の的を写す先（DebugTargetViewPass が 1 フレームに写す枚数。Panel は途中の的の窓、GameView は Game の窓の「表示」の「途中の的」）。
    enum class DebugTargetViewChannel : std::uint8_t {
        Panel,    ///< 途中の的の窓（表示用の的の大きさは ComputeDebugTargetDisplaySize）
        GameView, ///< Game の窓いっぱい（表示用の的の大きさは、窓の中身の大きさに ComputeDebugTargetFitSize で収めた大きさ）
        Count,
    };

    /// @brief 途中の的の、このフレームの読み先（DebugTargetEntry::m_find が返す。読めないときは m_resource が nullptr）。
    struct DebugTargetSource final {
        TrackedResource* m_resource = nullptr; ///< 状態を追う資源（読む前に、写すパスが資源ごと（全部のサブリソース）PIXEL_SHADER_RESOURCE へ遷移させる。借用）
        std::uint32_t m_srvIndex = 0;          ///< 1 サンプルで読める SRV の枡の番号（次元は行の m_shape の物。違う次元の SRV を返さない）
        std::uint32_t m_width = 0;             ///< 幅（画素。ミップ 0。キューブは面の一辺）
        std::uint32_t m_height = 0;            ///< 高さ（画素。ミップ 0）
    };

    /// @brief 途中の的の一覧の 1 行（的を持つパスが、Initialize で RenderSystem::RegisterDebugTarget に渡す。RenderSystem も、自分が持つ環境の光の 2 行を
    ///        Initialize で一覧の頭に足す。9e1c）。
    /// @note  的は大きさの変更や MSAA の切り替えで作り直されて枡の番号が変わるので、番号は登録せず、写すフレームごとに m_find で引く。SRV の形とミップの数は、
    ///        作り直しても変わらない物として登録する（窓が m_find を呼ばずに欄を出すため）。
    ///        m_find は、登録した物が生きている間だけ呼ばれる（RenderSystem はパスと環境の光を終える前に一覧を消す）。
    ///        欄は末尾に既定値つきで足す（{ 名前, 方式, 読み先 } の 3 つで登録する行は、今までどおり TEXTURE2D の 1 ミップ）。
    struct DebugTargetEntry final {
        std::string m_name; ///< 一覧に出す名前（英語。的の資源の名前と同じにするとよい）
        DebugTargetViewMode m_mode = DebugTargetViewMode::LinearColor;
        std::function<DebugTargetSource()> m_find;              ///< メインの視点の、このフレームの読み先を返す（主のスレッドの、後の束の記録の中で呼ばれる）
        DebugTargetShape m_shape = DebugTargetShape::Texture2D; ///< m_find が返す SRV の形（9e1c の c②）
        std::uint32_t m_mipCount = 1;                           ///< SRV のミップの数（2 以上なら、窓がミップの欄を出す。1 はミップ 0 だけ）
        float m_exposureScale = 1.0f;                           ///< 線形の色の表示の露出に掛ける倍率（値が 1 よりずっと大きい的を、窓の露出 1 で見るため。球面調和は l = 0 の基底の値）
    };

    /// @brief 途中の的の窓の頼み（RenderTargetDebugPanel が毎フレーム RenderSystem::SetDebugTargetViewRequest で渡し、DebugTargetViewPass が読む）。
    struct DebugTargetViewRequest final {
        int m_index = -1;           ///< 写す的（一覧の番号。-1 なら写さない）
        float m_exposure = 1.0f;    ///< 線形の色の表示の露出
        float m_depthRange = 50.0f; ///< 深度の表示の距離（m。これより遠い所は黒）
        int m_cubeFace = 0;         ///< キューブの面（kDebugTargetCubeFaceNames の番号。CubeFaces の行だけが読み、パスが 0〜5 に収める）
        int m_mipLevel = 0;         ///< 読むミップ（0 が一番細かい。パスが行の m_mipCount に収める）
        std::uint32_t m_fitWidth = 0;  ///< 表示用の的を収める枠の幅（画素。GameView の頼みだけが使う。0 なら写さない）
        std::uint32_t m_fitHeight = 0; ///< 表示用の的を収める枠の高さ（同じ）
    };
} // namespace Engine
#endif
