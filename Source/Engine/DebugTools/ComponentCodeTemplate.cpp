#include "Engine/DebugTools/ComponentCodeTemplate.h"

#if ENGINE_DEBUG_TOOLS

#include <cstddef>
#include <format>
#include <initializer_list>
#include <utility>
#include <vector>

namespace Engine {
    namespace {
        /// @brief 型の名前の長さの上限（資産の名前と同じ）。
        constexpr std::size_t kMaxComponentTypeNameLength = 64;

        [[nodiscard]] constexpr bool IsAsciiUpper(char c) { return c >= 'A' && c <= 'Z'; }
        [[nodiscard]] constexpr bool IsAsciiLower(char c) { return c >= 'a' && c <= 'z'; }
        [[nodiscard]] constexpr bool IsAsciiDigit(char c) { return c >= '0' && c <= '9'; }
        [[nodiscard]] constexpr char ToAsciiLower(char c) { return IsAsciiUpper(c) ? static_cast<char>(c - 'A' + 'a') : c; }

        /// @brief 英字の大文字と小文字を区別せずに比べる（負なら a が先）。
        [[nodiscard]] int CompareIgnoringCase(std::string_view a, std::string_view b) {
            const std::size_t count = a.size() < b.size() ? a.size() : b.size();
            for (std::size_t i = 0; i < count; ++i) {
                const char ca = ToAsciiLower(a[i]);
                const char cb = ToAsciiLower(b[i]);
                if (ca != cb) {
                    return ca < cb ? -1 : 1;
                }
            }
            if (a.size() == b.size()) {
                return 0;
            }
            return a.size() < b.size() ? -1 : 1;
        }

        [[nodiscard]] bool EqualsIgnoringCase(std::string_view a, std::string_view b) { return CompareIgnoringCase(a, b) == 0; }

        /// @brief 行を newline でつなぐ（最後の行の後にも付ける）。
        [[nodiscard]] std::string JoinLines(std::initializer_list<std::string_view> lines, std::string_view newline) {
            std::string text;
            for (const std::string_view line : lines) {
                text.append(line);
                text.append(newline);
            }
            return text;
        }

        /// @brief 文字の 1 行（中身と、その後の改行の文字）。
        struct TextLine final {
            std::size_t m_begin = 0;     ///< 行の頭の位置
            std::string_view m_body;     ///< 改行を除いた中身
            std::string_view m_newline;  ///< 行の後の改行（"\r\n"・"\n"。最後の行で改行が無ければ空）
            [[nodiscard]] std::size_t GetEnd() const { return m_begin + m_body.size() + m_newline.size(); }
        };

        [[nodiscard]] std::vector<TextLine> SplitLines(std::string_view text) {
            std::vector<TextLine> lines;
            std::size_t begin = 0;
            while (begin < text.size()) {
                const std::size_t lineFeed = text.find('\n', begin);
                if (lineFeed == std::string_view::npos) {
                    lines.push_back(TextLine{ begin, text.substr(begin), {} });
                    break;
                }
                const bool hasCarriageReturn = lineFeed > begin && text[lineFeed - 1] == '\r';
                const std::size_t bodyEnd = hasCarriageReturn ? lineFeed - 1 : lineFeed;
                lines.push_back(TextLine{ begin, text.substr(begin, bodyEnd - begin), text.substr(bodyEnd, lineFeed + 1 - bodyEnd) });
                begin = lineFeed + 1;
            }
            return lines;
        }

        [[nodiscard]] std::string_view TrimLeft(std::string_view text) {
            const std::size_t first = text.find_first_not_of(" \t");
            return first == std::string_view::npos ? std::string_view() : text.substr(first);
        }

        [[nodiscard]] std::string_view GetIndent(std::string_view body) { return body.substr(0, body.size() - TrimLeft(body).size()); }

        [[nodiscard]] std::string_view GetTagName(ProjectItemKind kind) { return kind == ProjectItemKind::Compile ? "ClCompile" : "ClInclude"; }

        /// @brief 行が <tag Include="..." で始まれば、その Include の値。
        [[nodiscard]] std::optional<std::string_view> FindItemInclude(std::string_view body, std::string_view tag) {
            const std::string_view trimmed = TrimLeft(body);
            const std::string prefix = std::format("<{} Include=\"", tag);
            if (!trimmed.starts_with(prefix)) {
                return std::nullopt;
            }
            const std::string_view rest = trimmed.substr(prefix.size());
            const std::size_t quote = rest.find('"');
            if (quote == std::string_view::npos) {
                return std::nullopt;
            }
            return rest.substr(0, quote);
        }

        /// @brief "A\B\C.cpp" を、フォルダ（"A\B\"）とファイルの名前（"C.cpp"）に分ける。
        [[nodiscard]] std::pair<std::string_view, std::string_view> SplitFolder(std::string_view includePath) {
            const std::size_t slash = includePath.find_last_of('\\');
            if (slash == std::string_view::npos) {
                return { std::string_view(), includePath };
            }
            return { includePath.substr(0, slash + 1), includePath.substr(slash + 1) };
        }

        /// @brief 同じフォルダの同じ種類の項目（行の番号と、項目の終わりの行の番号）。
        struct ItemSpan final {
            std::size_t m_firstLine = 0;
            std::size_t m_lastLine = 0;
            std::string_view m_fileName;
        };

        /// @brief 足す場所を決める。同じフォルダの項目が無い時と、もうある時は無し。
        /// @param isBlock .filters の項目（<tag Include="..."> から </tag> まで）か。false なら 1 行の <tag Include="..." />
        [[nodiscard]] std::optional<std::vector<ItemSpan>> CollectSiblingItems(const std::vector<TextLine>& lines, std::string_view includePath, ProjectItemKind kind, bool isBlock) {
            const std::string_view tag = GetTagName(kind);
            const std::string_view folder = SplitFolder(includePath).first;
            const std::string closing = std::format("</{}>", tag);
            std::vector<ItemSpan> siblings;
            for (std::size_t i = 0; i < lines.size(); ++i) {
                const std::optional<std::string_view> include = FindItemInclude(lines[i].m_body, tag);
                if (!include) {
                    continue;
                }
                if (EqualsIgnoringCase(*include, includePath)) {
                    return std::nullopt; // もうある
                }
                const auto [otherFolder, otherName] = SplitFolder(*include);
                if (!EqualsIgnoringCase(otherFolder, folder)) {
                    continue;
                }
                ItemSpan span{ i, i, otherName };
                if (isBlock) {
                    // <tag Include="..."> の後、</tag> の行までを 1 つの項目にする（1 行の <tag ... /> は、その行だけ）
                    if (!lines[i].m_body.ends_with("/>")) {
                        std::size_t end = i + 1;
                        while (end < lines.size() && TrimLeft(lines[end].m_body) != closing) {
                            ++end;
                        }
                        if (end >= lines.size()) {
                            return std::nullopt; // 閉じていない（読めない形には足さない）
                        }
                        span.m_lastLine = end;
                    }
                }
                else if (!lines[i].m_body.ends_with("/>")) {
                    continue; // 中に欄のある項目（<ClCompile ...>）は並びの手本にしない
                }
                siblings.push_back(span);
                i = span.m_lastLine;
            }
            if (siblings.empty()) {
                return std::nullopt;
            }
            return siblings;
        }

        /// @brief 足す行の、前に置く位置（並びの中で、新しい名前より後の名前の最初の項目の頭。無ければ最後の項目の後）と、手本にする行。
        struct InsertPlace final {
            std::size_t m_offset = 0;
            const TextLine* m_model = nullptr;
        };

        [[nodiscard]] InsertPlace FindInsertPlace(const std::vector<TextLine>& lines, const std::vector<ItemSpan>& siblings, std::string_view fileName) {
            for (const ItemSpan& span : siblings) {
                if (CompareIgnoringCase(fileName, span.m_fileName) < 0) {
                    return InsertPlace{ lines[span.m_firstLine].m_begin, &lines[span.m_firstLine] };
                }
            }
            const ItemSpan& last = siblings.back();
            return InsertPlace{ lines[last.m_lastLine].GetEnd(), &lines[last.m_firstLine] };
        }
    } // namespace

    bool IsValidComponentTypeName(std::string_view name) {
        if (name.empty() || name.size() > kMaxComponentTypeNameLength || !IsAsciiUpper(name.front())) {
            return false;
        }
        for (const char c : name) {
            if (!IsAsciiUpper(c) && !IsAsciiLower(c) && !IsAsciiDigit(c) && c != '_') {
                return false;
            }
        }
        return name.find("__") == std::string_view::npos;
    }

    std::string MakeComponentSingleSourceText(const ComponentCodeNames& names) {
        const std::string& type = names.m_typeName;
        const std::string headLine = std::format("// {}（プロジェクトの窓の「作る > C++ の Component」で作った雛形）。", type);
        const std::string useLine = std::format("// 宣言・中身・登録を、この .cpp 1 つに書く。ほかのコードから型で使う（GetComponent<{}> など）ときは、宣言を .h に分ける。", type);
        const std::string classLine = std::format("class {} final : public Engine::Component {{", type);
        const std::string describeLine = std::format("    static void Describe([[maybe_unused]] Engine::TypeBuilder<{}>& t) {{}}", type);
        const std::string registerLine = std::format("ENGINE_REGISTER_COMPONENT({}, \"{}\");", type, names.m_category);
        return JoinLines({ headLine,
                             useLine,
                             "// 型は無名の名前空間に入れない（登録する型には名前が要る。FW12-ARC-004）。",
                             "",
                             "#include \"Engine/Scene/Component.h\"",
                             "#include \"Engine/Scene/Reflection/ComponentRegistration.h\"",
                             "#include \"Engine/Scene/Reflection/TypeBuilder.h\"",
                             "",
                             "/// @brief （ここに、この Component がすることを 1 行で書く）",
                             classLine,
                             "public:",
                             "    /// @brief 欄の表（インスペクターに出す値、コードとしてコピー、場面の保存に使う）。値を足すときは ENGINE_PROPERTY の行を書く。",
                             describeLine,
                             "",
                             "private:",
                             "    /// @brief 最初の Update の前に 1 回呼ばれる。",
                             "    void OnStart() override {}",
                             "",
                             "    /// @brief 毎フレーム呼ばれる。",
                             "    /// @param deltaTime 前のフレームからの時間（秒）",
                             "    void Update([[maybe_unused]] float deltaTime) override {}",
                             "};",
                             "",
                             registerLine },
            names.m_newline);
    }

    std::string MakeComponentHeaderText(const ComponentCodeNames& names) {
        const std::string& type = names.m_typeName;
        const std::string classLine = std::format("class {} final : public Engine::Component {{", type);
        const std::string describeLine = std::format("    static void Describe(Engine::TypeBuilder<{}>& t);", type);
        return JoinLines({ "#pragma once",
                             "",
                             "#include \"Engine/Scene/Component.h\"",
                             "#include \"Engine/Scene/Reflection/TypeBuilderFwd.h\"",
                             "",
                             "/// @brief （ここに、この Component がすることを 1 行で書く）",
                             classLine,
                             "public:",
                             "    /// @brief 欄の表（インスペクターに出す値、コードとしてコピー、場面の保存に使う）。値を足すときは ENGINE_PROPERTY の行を書く。",
                             describeLine,
                             "",
                             "private:",
                             "    /// @brief 最初の Update の前に 1 回呼ばれる。",
                             "    void OnStart() override;",
                             "",
                             "    /// @brief 毎フレーム呼ばれる。",
                             "    /// @param deltaTime 前のフレームからの時間（秒）",
                             "    void Update(float deltaTime) override;",
                             "};" },
            names.m_newline);
    }

    std::string MakeComponentSplitSourceText(const ComponentCodeNames& names) {
        const std::string& type = names.m_typeName;
        const std::string includeLine = std::format("#include \"{}\"", names.m_headerInclude);
        const std::string describeLine = std::format("void {0}::Describe([[maybe_unused]] Engine::TypeBuilder<{0}>& t) {{}}", type);
        const std::string startLine = std::format("void {}::OnStart() {{}}", type);
        const std::string updateLine = std::format("void {}::Update([[maybe_unused]] float deltaTime) {{}}", type);
        const std::string registerLine = std::format("ENGINE_REGISTER_COMPONENT({}, \"{}\");", type, names.m_category);
        return JoinLines({ includeLine,
                             "",
                             "#include \"Engine/Scene/Reflection/ComponentRegistration.h\"",
                             "",
                             describeLine,
                             "",
                             startLine,
                             "",
                             updateLine,
                             "",
                             registerLine },
            names.m_newline);
    }

    bool ContainsProjectItem(std::string_view projectText, std::string_view includePath) {
        for (const TextLine& line : SplitLines(projectText)) {
            for (const ProjectItemKind kind : { ProjectItemKind::Compile, ProjectItemKind::Include }) {
                const std::optional<std::string_view> include = FindItemInclude(line.m_body, GetTagName(kind));
                if (include && EqualsIgnoringCase(*include, includePath)) {
                    return true;
                }
            }
        }
        return false;
    }

    std::optional<std::string> InsertProjectItem(std::string_view projectText, std::string_view includePath, ProjectItemKind kind) {
        const std::vector<TextLine> lines = SplitLines(projectText);
        const std::optional<std::vector<ItemSpan>> siblings = CollectSiblingItems(lines, includePath, kind, false);
        if (!siblings) {
            return std::nullopt;
        }
        const InsertPlace place = FindInsertPlace(lines, *siblings, SplitFolder(includePath).second);
        const std::string_view newline = place.m_model->m_newline.empty() ? std::string_view("\r\n") : place.m_model->m_newline;
        const std::string added = std::format("{}<{} Include=\"{}\" />{}", GetIndent(place.m_model->m_body), GetTagName(kind), includePath, newline);
        std::string text(projectText);
        text.insert(place.m_offset, added);
        return text;
    }

    std::optional<std::string> InsertFilterItem(std::string_view filtersText, std::string_view includePath, std::string_view filterName, ProjectItemKind kind) {
        const std::vector<TextLine> lines = SplitLines(filtersText);
        // Filter が宣言されていること（無い名前の Filter を指すと、Visual Studio が項目を根に出す）
        const std::string filterDeclaration = std::format("<Filter Include=\"{}\">", filterName);
        bool hasFilter = false;
        for (const TextLine& line : lines) {
            if (EqualsIgnoringCase(TrimLeft(line.m_body), filterDeclaration)) {
                hasFilter = true;
                break;
            }
        }
        if (!hasFilter) {
            return std::nullopt;
        }
        const std::optional<std::vector<ItemSpan>> siblings = CollectSiblingItems(lines, includePath, kind, true);
        if (!siblings) {
            return std::nullopt;
        }
        const InsertPlace place = FindInsertPlace(lines, *siblings, SplitFolder(includePath).second);
        const std::string_view newline = place.m_model->m_newline.empty() ? std::string_view("\r\n") : place.m_model->m_newline;
        const std::string_view indent = GetIndent(place.m_model->m_body);
        const std::string_view tag = GetTagName(kind);
        // 中の行の字下げは、項目の行の字下げに 2 つ足す（Visual Studio の書く形）
        const std::string added = std::format("{0}<{1} Include=\"{2}\">{4}{0}  <Filter>{3}</Filter>{4}{0}</{1}>{4}", indent, tag, includePath, filterName, newline);
        std::string text(filtersText);
        text.insert(place.m_offset, added);
        return text;
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
