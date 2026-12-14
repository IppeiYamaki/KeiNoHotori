#pragma once

#if ENGINE_DEBUG_TOOLS

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Engine {
    /// @brief コードのエディターの種類（Debug のプロジェクトの窓で、コードとシェーダーと文字のファイルを開く。9 の段のレーン J）。
    enum class CodeEditorKind : std::uint8_t {
        VisualStudio,     ///< Visual Studio（devenv.exe。vswhere で見つける。版ごとに 1 つ）
        VisualStudioCode, ///< Visual Studio Code（Code.exe）
        Notepad,          ///< メモ帳（notepad.exe。行に飛べない）
    };

    /// @brief 見つけたエディター 1 つ。
    struct CodeEditor final {
        CodeEditorKind m_kind = CodeEditorKind::Notepad;
        std::string m_id;                   ///< settings.json の debug.codeEditor に書く名前（"visualstudio:18"、"vscode"、"notepad"）
        std::string m_displayName;          ///< メニューに出す名前（Visual Studio は vswhere の displayName。例 "Visual Studio Community 2026"）
        std::filesystem::path m_executable; ///< 起こす exe の絶対パス
        std::string m_version;              ///< 版（Visual Studio は installationVersion。ほかは空）
    };

    /// @brief ダブルクリックで、そのファイルを何で開くか（拡張子で決める。英字の大文字と小文字は区別しない）。
    enum class ProjectOpenTarget : std::uint8_t {
        None,       ///< 決まった開き方が無い（.cso・.bin・セーブの予備の .bak .broken・実行できるファイルなど。OS の既定のアプリでは開かない。
                    ///< プロジェクトの窓は、文字として読める物（IsProjectTextPreviewable）だけをエディターで開く）
        CodeEditor, ///< コードのエディター（.cpp .h .hpp .inl .ixx .hlsl .hlsli .md .json .txt .mtl）
        Shell,      ///< OS の既定のアプリ（テクスチャ・音・形・モーション。実行できる種類は入れない）
    };

    /// @brief settings.json の debug.codeEditor の既定（一番新しい Visual Studio、無ければ VS Code、無ければメモ帳）。
    inline constexpr std::string_view kCodeEditorAuto = "auto";

    /// @brief ダブルクリックで開く先を、拡張子で決める。
    [[nodiscard]] ProjectOpenTarget ClassifyProjectOpenTarget(const std::filesystem::path& path);

    /// @brief 引数 1 つを、CommandLineToArgvW（と C の実行時の argv）が元の文字に戻せる形に引用する（空白・タブ・" が無く空でなければそのまま）。
    /// @note  " の前の \ は倍にし、" は \" にし、終わりの \ は倍にしてから " で閉じる（CreateProcessW に渡す 1 本の文字を、shell を通さずに作るため）。
    [[nodiscard]] std::wstring QuoteCommandLineArgument(std::wstring_view argument);

    /// @brief エディターに渡す引数（exe の名前を除いた所。line は 1 始まりで、0 か空なら行に飛ばない）。
    /// @note  Visual Studio は /Edit "<ファイル>"（開いている同じ版の窓で開く）と、行があれば /Command "Edit.GoTo <行>"。VS Code は --goto "<ファイル>:<行>"
    ///        か "<ファイル>"。メモ帳は "<ファイル>"（行は無視する）。
    [[nodiscard]] std::wstring BuildCodeEditorArguments(const CodeEditor& editor, const std::filesystem::path& file, std::optional<std::uint32_t> line);

    /// @brief vswhere の -format json の出力から、Visual Studio の一覧を作る（productPath が devenv.exe の物だけ。新しい版が先。同じ大きい版は先の 1 つだけ）。
    /// @note  ファイルがあるかは見ない（FindCodeEditors が見る）。読めない JSON は空。
    [[nodiscard]] std::vector<CodeEditor> ParseVswhereJson(std::string_view json);

    /// @brief "17.14.36717.8" のような版を比べる（数の並びとして。a が新しければ正）。
    [[nodiscard]] int CompareVersionText(std::string_view a, std::string_view b);

    /// @brief 設定の値（debug.codeEditor）から、使うエディターの番号を決める。
    /// @return "auto" と空は 0 番（editors が空なら空）。名前が一覧にあればその番号。知らない名前は空（呼ぶ側が Warn を出して 0 番を使う）。
    [[nodiscard]] std::optional<std::size_t> ResolveCodeEditorSetting(std::span<const CodeEditor> editors, std::string_view setting);

    /// @brief この PC のエディターを見つける（Visual Studio を新しい順に、VS Code、メモ帳。vswhere を 1 回走らせる。数百ミリ秒かかることがある）。
    /// @note  メインスレッドで呼ぶ。呼ぶ側が結果を覚えておく（毎回呼ばない）。vswhere が 10 秒で終わらなければ止めて Warn を出し、Visual Studio は無しとする。
    [[nodiscard]] std::vector<CodeEditor> FindCodeEditors();

    /// @brief エディターでファイルを開く（CreateProcessW。cmd.exe も PowerShell も通さない。起こしたら待たない）。
    /// @return 起こせたか（起こせなければ Warn のログ）
    bool TryOpenInCodeEditor(const CodeEditor& editor, const std::filesystem::path& file, std::optional<std::uint32_t> line = std::nullopt);

    /// @brief OS の既定のアプリでファイルを開く（ShellExecuteW の "open"。関連付けが無ければ "openas" で「アプリを選ぶ」の窓）。
    /// @note  ClassifyProjectOpenTarget が Shell を返す種類だけを開く（実行できるファイルを起こさないため。ほかの種類は Warn を出して開かない）。
    bool TryOpenWithShell(const std::filesystem::path& file);
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
