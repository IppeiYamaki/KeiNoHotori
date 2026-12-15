#pragma once

#if ENGINE_DEBUG_TOOLS

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

#include "Engine/Utility/DebugLanguage.h"

namespace Engine {
    /// @brief プロジェクトの窓の「作る > C++ の Component」: 名前を打って、雛形の .cpp（分ければ .h も）を書き、Game の .vcxproj と .filters に足す（作った物の名前の C4）。
    /// @note  Debug と Development だけ。Application が持つ。ビルドはしない（ビルドし直すと「Component を足す」の一覧に出る。計画の問 9 の A）。
    ///        書く場所・分類・プロジェクトは Target で受ける（Game の名前を Engine に書かない）。再生の間も作れる（場面には触らない）。
    class ComponentFileCommands final {
    public:
        /// @brief 書く場所（Main.cpp が ApplicationSettings に置き、Application が渡す）。どれかが空なら作れない。
        struct Target final {
            std::filesystem::path m_codeDirectory; ///< 雛形を書くフォルダ（絶対パス。例: リポジトリの Source/Game/Components）
            std::filesystem::path m_includeRoot;   ///< include の起点（絶対パス。例: リポジトリの Source。.h に分けた時の include の文字を作る）
            std::filesystem::path m_projectFile;   ///< 足す .vcxproj（絶対パス。隣の <名前>.filters にも足す）
            std::string m_category;                ///< ENGINE_REGISTER_COMPONENT の分類（例: "Game"）
        };

        /// @brief Application が渡す口（どれも無ければ何もしない）。
        struct Hooks final {
            std::function<void(const std::filesystem::path&)> m_openInEditor; ///< 作った .cpp を既定のエディターで開く（絶対パス）
            std::function<void()> m_onFilesWritten;                          ///< ファイルを書いた（プロジェクトの窓の木を調べ直す）
        };

        /// @brief CreateComponentFiles の結果。
        enum class CreateResult : std::uint8_t {
            Created,     ///< 書いて、.vcxproj と .filters に足した
            InvalidName, ///< 型の名前に使えない（IsValidComponentTypeName）
            Exists,      ///< 同じ名前のファイル・プロジェクトの項目・登録した型がある（何も書かない）
            Failed,      ///< 書く場所が無い・プロジェクトを読めない・足す場所が見つからない・書き込みの失敗（書いた物は戻す）
        };

        ComponentFileCommands(Target target, Hooks hooks);

        /// @brief 作れる形か（Target が全部あり、フォルダと .vcxproj と .filters がある）。メニューの項目を押せるかに使う（ファイルを見るので、メニューを開いている間だけ呼ぶ）。
        [[nodiscard]] bool IsAvailable() const;

        /// @brief 名前の小窓を開く（プロジェクトの窓の「作る > C++ の Component」）。
        void RequestCreate();

        /// @brief 名前の小窓と、作った後の知らせの小窓を出す（1 フレームに 1 回。ImGui のフレームの中）。
        void Show(DebugLanguage language);

        /// @brief 名前が、ほかのファイル・プロジェクトの項目・登録した型と重なるか（小窓の「作る」を押せなくする。英字の大文字と小文字は区別しない）。
        [[nodiscard]] bool IsNameTaken(const std::string& name) const;

        /// @brief 名前の小窓の「作る」の中身（窓なしの試しからも呼ぶ）。
        /// @param isSplit .h と .cpp に分ける（既定は .cpp 1 つ。計画の問 11 の A）
        /// @note  順番: 名前と重なりを確かめ、.vcxproj と .filters に足した文字を先に作り（足せなければ何も書かない）、.cpp（と .h）→ .vcxproj → .filters の順に書く。
        ///        途中で書けなければ、それまでに書いた物を戻す。作れたら Info のログ、木の調べ直し、エディターで開くの順（知らせの小窓は、名前の小窓から呼んだ時だけ出す）。
        CreateResult CreateComponentFiles(const std::string& name, bool isSplit);

        /// @brief 前に作った .cpp（知らせの小窓に出す。作っていなければ空）。
        [[nodiscard]] const std::filesystem::path& GetLastCreatedSource() const { return m_lastCreatedSource; }

    private:
        void ShowNamePrompt(DebugLanguage language);
        void ShowCreatedNotice(DebugLanguage language);

        Target m_target;
        Hooks m_hooks;
        bool m_shouldOpenNamePrompt = false;
        std::string m_nameBuffer;
        bool m_isSplit = false;
        bool m_isNameTaken = false;           ///< 打った名前が重なるか（名前を変えた時だけ調べ直す）
        bool m_shouldOpenCreatedNotice = false;
        bool m_isLastCreateFailed = false;    ///< 名前の小窓の「作る」で作れなかったか（知らせの小窓の文を替える）
        std::filesystem::path m_lastCreatedSource;
        std::string m_lastCreatedName;
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
