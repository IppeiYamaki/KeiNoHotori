#pragma once

#if ENGINE_DEBUG_TOOLS

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace Engine {
    /// @brief C++ の Component の雛形の文字と、.vcxproj と .vcxproj.filters に 1 行足す文字の操作（プロジェクトの窓の「作る > C++ の Component」。作った物の名前の C4）。
    /// @note  ファイルには触らない（読み書きは ComponentFileCommands）。Game の名前（フォルダ・分類・プロジェクト）は引数で受け、ここには書かない。
    ///        改行は newline で受ける（書く先の .vcxproj に合わせる）。

    /// @brief 雛形の .cpp と .h に入れる名前など。
    struct ComponentCodeNames final {
        std::string m_typeName;      ///< 型の名前（IsValidComponentTypeName を通った物）
        std::string m_category;      ///< ENGINE_REGISTER_COMPONENT の分類（"Game" など）
        std::string m_headerInclude; ///< .h と .cpp に分けたとき、.cpp が include する文字（"Game/Components/<名前>.h"。1 つの .cpp なら使わない）
        std::string_view m_newline = "\r\n";
    };

    /// @brief 型の名前に使えるか（英大文字で始まり、英数字と _ だけ、1〜64 文字。__ を含まない）。
    /// @note  英大文字で始めるので、C++ のキーワードと、_ で始まる予約の名前にはならない（Component の型の名前は PascalCase。CPP-NAM の決まり）。
    [[nodiscard]] bool IsValidComponentTypeName(std::string_view name);

    /// @brief 1 つの .cpp の雛形（宣言・中身・登録を全部 .cpp に書く。計画の問 11 の A）。
    [[nodiscard]] std::string MakeComponentSingleSourceText(const ComponentCodeNames& names);

    /// @brief .h と .cpp に分けるときの .h の雛形。
    [[nodiscard]] std::string MakeComponentHeaderText(const ComponentCodeNames& names);

    /// @brief .h と .cpp に分けるときの .cpp の雛形（m_headerInclude を include する）。
    [[nodiscard]] std::string MakeComponentSplitSourceText(const ComponentCodeNames& names);

    /// @brief .vcxproj の項目の種類。
    enum class ProjectItemKind : std::uint8_t {
        Compile, ///< ClCompile（.cpp）
        Include, ///< ClInclude（.h）
    };

    /// @brief .vcxproj か .filters に、その Include の項目があるか（"Source\Game\Components\X.cpp" の形。英字の大文字と小文字は区別しない）。
    [[nodiscard]] bool ContainsProjectItem(std::string_view projectText, std::string_view includePath);

    /// @brief .vcxproj の、同じフォルダの同じ種類の項目の並びに 1 行足した文字（名前の順の場所。字下げと改行は隣の行に合わせる）。
    /// @param includePath "Source\Game\Components\X.cpp" の形（\ 区切り）
    /// @return 足した文字。同じフォルダの同じ種類の項目が 1 つも無い時と、もうある時は無し（呼ぶ側が書かずにやめる）
    [[nodiscard]] std::optional<std::string> InsertProjectItem(std::string_view projectText, std::string_view includePath, ProjectItemKind kind);

    /// @brief .vcxproj.filters の、同じフォルダの同じ種類の項目の並びに、<Filter> の付いた 3 行を足した文字（名前の順の場所）。
    /// @param filterName <Filter> に書く名前（"Source\Game\Components"。その Filter が宣言されていなければ無し）
    /// @return 足した文字。同じフォルダの同じ種類の項目が無い時と、もうある時と、Filter が無い時は無し
    [[nodiscard]] std::optional<std::string> InsertFilterItem(std::string_view filtersText, std::string_view includePath, std::string_view filterName, ProjectItemKind kind);
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
