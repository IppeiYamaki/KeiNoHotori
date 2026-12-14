#pragma once

#if ENGINE_DEBUG_TOOLS

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string_view>

namespace Engine {
    class GraphicsDevice;
    class Texture;

    /// @brief Debug の道具のアイコン（EngineAssets/Editor/Icons の PNG。8c-2c）。並びは、ファイルの名前の表（GetEditorIconName）と、
    ///        アイコンを作る台本（Tools/Icons/make_editor_icons.py の ICONS）と同じ。
    enum class EditorIcon : std::uint8_t {
        Play,        ///< ▷ 再生
        Stop,        ///< □ 停止
        Pause,       ///< ‖ 一時停止
        Step,        ///< 1 フレーム進める
        ResetLayout, ///< 窓の配置（一番上の帯の右の端の配置の一覧の前に出す押せない絵。9l。8c-2c から 9l の前までは「既定の配置に戻す」のボタン）
        Hand,        ///< 手（平行移動）
        Move,        ///< 移動
        Rotate,      ///< 回転
        Scale,       ///< 拡大
        PivotCenter, ///< ギズモを物の中心に置く
        PivotPivot,  ///< ギズモを物の原点に置く
        SpaceWorld,  ///< ワールドの軸
        SpaceLocal,  ///< ローカルの軸
        Snap,        ///< 刻み
        Camera,      ///< カメラ
        PostEffect,  ///< ポストエフェクト
        DebugLines,  ///< デバッグの線
        Grid,        ///< 格子
        Stats,       ///< 数（FPS など）
        SoundOn,     ///< 音あり
        SoundOff,    ///< 音なし
        Light,       ///< 光
        Mesh,        ///< 形
        Ui,          ///< 画面の 2D
        Particles,   ///< 粒
        Object,      ///< ふつうの物
        LogInfo,     ///< Info
        LogWarn,     ///< Warn
        LogError,    ///< Error
        Maximize,    ///< Game の窓の最大表示
        HideBars,    ///< 最大表示の間、帯も隠す
        Count,
    };

    /// @brief アイコンの数。
    inline constexpr std::size_t kEditorIconCount = static_cast<std::size_t>(EditorIcon::Count);

    /// @brief アイコンのファイルの名前の頭（"play" なら play_16.png と play_32.png）。範囲の外は空。
    [[nodiscard]] constexpr std::string_view GetEditorIconName(EditorIcon icon) {
        constexpr std::array<std::string_view, kEditorIconCount> kNames = {
            "play",
            "stop",
            "pause",
            "step",
            "reset_layout",
            "hand",
            "move",
            "rotate",
            "scale",
            "pivot_center",
            "pivot_pivot",
            "space_world",
            "space_local",
            "snap",
            "camera",
            "post_effect",
            "debug_lines",
            "grid",
            "stats",
            "sound_on",
            "sound_off",
            "light",
            "mesh",
            "ui",
            "particles",
            "object",
            "log_info",
            "log_warn",
            "log_error",
            "maximize",
            "hide_bars",
        };
        const std::size_t index = static_cast<std::size_t>(icon);
        return index < kNames.size() ? kNames[index] : std::string_view();
    }

    /// @brief Debug の道具のアイコンのテクスチャ（8c-2c。ENGINE_DEBUG_TOOLS のときだけある。FW12-DBG-001）。
    /// @note  起動のとき（フレームの外）に、EngineAssets/Editor/Icons の 16 px と 32 px の PNG（<名前>_16.png と <名前>_32.png。32 px は、Debug の画面の倍率が
    ///        1.25 以上のときに描く。8d）を全部読み、1 枚ずつテクスチャにして終わりまで持つ
    ///        （AssetManager のキャッシュに入れないので、資産の窓には出ない）。PNG は Debug のときだけ実行ファイルの隣へ写す（Directory.Build.targets）。
    ///        無いファイルと読めないファイルは、名前を並べた Warn を 1 回出して飛ばす（16 px が無い印の部品は文字か図形で、32 px だけが無い印は 16 px の絵を
    ///        広げて出す。止めない）。
    ///        ImGui の部品（印のボタンなど）は DebugTools/EditorIconWidgets.h。Application が DebugImGuiSystem の後、窓の前に作り、窓の後に壊す。
    class EditorIcons final {
    public:
        /// @brief アイコンの 1 辺の画素（倍率 1 のとき。16 px の物を描く）。
        static constexpr float kIconSize = 16.0f;

        /// @brief 大きい方のアイコンの 1 辺の画素（描く大きさが kIconSize の 1.25 倍以上のときに描く。8d）。
        static constexpr float kLargeIconSize = 32.0f;

        EditorIcons();
        ~EditorIcons(); // Texture を前方宣言のまま持つので、.cpp で定義する
        EditorIcons(const EditorIcons&) = delete;
        EditorIcons& operator=(const EditorIcons&) = delete;

        /// @brief folder の PNG を読んでテクスチャにする（COM の初期化の後、フレームの外で 1 回。写し終わるまで 1 枚ずつ待つ）。
        /// @param device デバイス（借用。テクスチャを作り、Finalize で遅延解放に渡す）
        /// @param folder PNG のフォルダ（実行ファイルの隣の EngineAssets/Editor/Icons）
        void Initialize(GraphicsDevice& device, const std::filesystem::path& folder);

        /// @brief テクスチャを手放す（資源と枡は遅延解放の列へ）。何度呼んでもよい。
        void Finalize();

        /// @brief その印を読めたか。
        [[nodiscard]] bool Has(EditorIcon icon) const;

        /// @brief ImGui に渡す番号（テクスチャの SRV の枡の GPU のハンドルの値。ImTextureID）。読めていなければ 0。
        /// @param drawSize 描く 1 辺の画素（kIconSize の 1.25 倍以上なら、読めていれば 32 px の絵。8d）
        [[nodiscard]] std::uint64_t GetTextureId(EditorIcon icon, float drawSize = kIconSize) const;

        /// @brief 読めた印の数。
        [[nodiscard]] std::size_t GetLoadedCount() const;

    private:
        std::array<std::unique_ptr<Texture>, kEditorIconCount> m_textures;      ///< 印ごとの 16 px のテクスチャ（読めなかった印は空）
        std::array<std::unique_ptr<Texture>, kEditorIconCount> m_largeTextures; ///< 印ごとの 32 px のテクスチャ（読めなかった印は空。8d）
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
