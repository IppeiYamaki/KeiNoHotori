#include "Engine/DebugTools/ProjectFileTree.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <array>
#include <chrono>
#include <ctime>
#include <cwctype>
#include <format>
#include <fstream>
#include <string>
#include <system_error>
#include <utility>

#include "Engine/DebugTools/AssetDebugText.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        /// @brief 英字を小文字にした文字（並べる鍵と、拡張子の比べに使う）。
        [[nodiscard]] std::string ToLowerAscii(std::string_view text) {
            std::string lower(text);
            std::transform(lower.begin(), lower.end(), lower.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
            return lower;
        }

        /// @brief 英字を小文字にした拡張子（".png" など。無ければ空）。
        [[nodiscard]] std::string GetLowerExtension(const std::filesystem::path& path) { return ToLowerAscii(PathToUtf8(path.extension())); }

        /// @brief extension が list のどれかか。
        template <std::size_t N>
        [[nodiscard]] bool IsOneOf(std::string_view extension, const std::array<std::string_view, N>& list) {
            return std::find(list.begin(), list.end(), extension) != list.end();
        }

        constexpr std::array<std::string_view, 8> kTextureExtensions = { ".png", ".jpg", ".jpeg", ".bmp", ".gif", ".tif", ".tiff", ".webp" };
        constexpr std::array<std::string_view, 6> kMeshExtensions = { ".obj", ".pmx", ".gltf", ".glb", ".fbx", ".vrm" };
        // LoadMotion で読める物（.fbx・.gltf・.glb は、種類は形のまま、モーションとしても読める。.gltf と .glb は 9m2）
        constexpr std::array<std::string_view, 5> kMotionExtensions = { ".vmd", ".fbx", ".gltf", ".glb", ".vrma" };
        constexpr std::array<std::string_view, 5> kSoundExtensions = { ".wav", ".mp3", ".flac", ".m4a", ".wma" };
        constexpr std::array<std::string_view, 2> kShaderExtensions = { ".hlsl", ".hlsli" };
        constexpr std::array<std::string_view, 6> kTextExtensions = { ".md", ".txt", ".json", ".mtl", ".bak", ".broken" };
        constexpr std::array<std::string_view, 5> kCodeExtensions = { ".cpp", ".h", ".hpp", ".inl", ".ixx" };
        constexpr std::array<std::string_view, 15> kPreviewExtensions = { ".hlsl", ".hlsli", ".md", ".mtl", ".json", ".txt", ".gltf", ".obj", ".bak", ".broken", ".cpp", ".h", ".hpp",
            ".inl", ".ixx" };

        /// @brief リンクのフォルダか（シンボリックリンクと、Windows のジャンクション）。
        [[nodiscard]] bool IsLinkStatus(const std::filesystem::file_status& status) {
            if (status.type() == std::filesystem::file_type::symlink) {
                return true;
            }
#if defined(_MSC_VER)
            return status.type() == std::filesystem::file_type::junction;
#else
            return false;
#endif
        }

        /// @brief 調べた子 1 つ（並べてから木に入れる）。
        struct ScannedChild {
            std::filesystem::path m_name;                               ///< 名前（パスの最後の部分）
            std::string m_utf8Name;                                     ///< 名前（UTF-8）
            std::string m_sortKey;                                      ///< 並べる鍵（英字を小文字にした名前）
            bool m_isFolder = false;                                    ///< フォルダか（リンクのフォルダも）
            bool m_isLink = false;                                      ///< リンクのフォルダか
            std::uint64_t m_bytes = 0;                                  ///< 大きさ
            std::optional<std::filesystem::file_time_type> m_writeTime; ///< 更新日時
        };

        /// @brief フォルダの中に何かあるか（深さの上限で止めたフォルダに、打ち切りの印を付けるか決める）。
        [[nodiscard]] bool HasAnyChild(const std::filesystem::path& folder) {
            std::error_code error;
            const std::filesystem::directory_iterator it(folder, std::filesystem::directory_options::skip_permission_denied, error);
            return !error && it != std::filesystem::directory_iterator();
        }

        /// @brief folder の中を調べて、木の folderIndex の子にする（フォルダは深さの上限まで続けて調べる）。
        void ScanFolder(ProjectFileTree& tree, const ProjectFileTreeLimits& limits, std::size_t folderIndex, const std::filesystem::path& folder, std::size_t depth) {
            std::vector<ScannedChild> children;
            std::error_code error;
            std::filesystem::directory_iterator it(folder, std::filesystem::directory_options::skip_permission_denied, error);
            if (error) {
                return; // 読めないフォルダは、空のフォルダとして出す
            }
            for (const std::filesystem::directory_iterator end; it != end; it.increment(error)) {
                if (error) {
                    break;
                }
                const std::filesystem::directory_entry& entry = *it;
                ScannedChild child;
                child.m_name = entry.path().filename();
                child.m_utf8Name = PathToUtf8(child.m_name);
                child.m_sortKey = ToLowerAscii(child.m_utf8Name);
                std::error_code statusError;
                const std::filesystem::file_status linkStatus = entry.symlink_status(statusError);
                child.m_isLink = !statusError && IsLinkStatus(linkStatus);
                std::error_code folderError;
                child.m_isFolder = child.m_isLink ? entry.is_directory(folderError) : (!statusError && linkStatus.type() == std::filesystem::file_type::directory);
                if (child.m_isLink && !child.m_isFolder) {
                    child.m_isLink = false; // ファイルへのリンクは、ふつうのファイルとして出す
                }
                if (!child.m_isFolder) {
                    std::error_code sizeError;
                    const std::uintmax_t bytes = entry.file_size(sizeError);
                    child.m_bytes = sizeError ? 0 : static_cast<std::uint64_t>(bytes);
                }
                std::error_code timeError;
                const std::filesystem::file_time_type writeTime = entry.last_write_time(timeError);
                if (!timeError) {
                    child.m_writeTime = writeTime;
                }
                children.push_back(std::move(child));
            }
            // フォルダが先、その中は名前の順（英字の大文字と小文字は区別しない。同じなら元の名前の順）
            std::sort(children.begin(), children.end(), [](const ScannedChild& a, const ScannedChild& b) {
                if (a.m_isFolder != b.m_isFolder) {
                    return a.m_isFolder;
                }
                if (a.m_sortKey != b.m_sortKey) {
                    return a.m_sortKey < b.m_sortKey;
                }
                return a.m_utf8Name < b.m_utf8Name;
            });
            const std::size_t firstChild = tree.m_entries.size();
            for (ScannedChild& child : children) {
                if (tree.m_entries.size() >= limits.m_maxEntries) {
                    tree.m_isTruncated = true;
                    break;
                }
                ProjectFileEntry entry;
                entry.m_name = std::move(child.m_utf8Name);
                entry.m_relativePath = tree.m_entries[folderIndex].m_relativePath / child.m_name;
                entry.m_kind = child.m_isFolder ? ProjectFileKind::Folder : ClassifyProjectFile(child.m_name);
                entry.m_bytes = child.m_bytes;
                entry.m_writeTime = child.m_writeTime;
                entry.m_parent = folderIndex;
                entry.m_isLink = child.m_isLink;
                tree.m_entries[folderIndex].m_children.push_back(tree.m_entries.size());
                tree.m_entries.push_back(std::move(entry));
            }
            // 子のフォルダを調べる（リンクのフォルダには入らない。深さの上限では、中に何かあれば打ち切りの印を付ける）
            const std::size_t lastChild = tree.m_entries.size();
            for (std::size_t index = firstChild; index < lastChild; ++index) {
                if (tree.m_entries[index].m_kind != ProjectFileKind::Folder || tree.m_entries[index].m_isLink) {
                    continue;
                }
                const std::filesystem::path childFolder = folder / tree.m_entries[index].m_relativePath.filename();
                if (depth + 1 >= limits.m_maxDepth) {
                    tree.m_isTruncated = tree.m_isTruncated || HasAnyChild(childFolder);
                    continue;
                }
                ScanFolder(tree, limits, index, childFolder, depth + 1);
            }
        }

        /// @brief UTF-8 の字の途中で切れた終わりを除いた長さ（上限で切った文字を、字の境目にそろえる）。
        [[nodiscard]] std::size_t TrimIncompleteUtf8Tail(std::string_view text) {
            std::size_t start = text.size();
            // 終わりから、続きのバイト（10xxxxxx）を最大 3 つ戻って、字の頭のバイトを探す
            for (std::size_t back = 0; back < 4 && start > 0; ++back) {
                --start;
                const unsigned char byte = static_cast<unsigned char>(text[start]);
                if ((byte & 0xC0u) != 0x80u) {
                    const std::size_t length = byte < 0x80u ? 1 : (byte & 0xE0u) == 0xC0u ? 2
                        : (byte & 0xF0u) == 0xE0u                                         ? 3
                        : (byte & 0xF8u) == 0xF0u                                         ? 4
                                                                                          : 1;
                    return start + length <= text.size() ? text.size() : start;
                }
            }
            return text.size();
        }
    } // namespace

    ProjectFileKind ClassifyProjectFile(const std::filesystem::path& path) {
        const std::string extension = GetLowerExtension(path);
        if (IsOneOf(extension, kTextureExtensions)) {
            return ProjectFileKind::Texture;
        }
        if (IsOneOf(extension, kMeshExtensions)) {
            return ProjectFileKind::Mesh;
        }
        if (extension == ".vmd" || extension == ".vrma") {
            return ProjectFileKind::Motion;
        }
        if (IsOneOf(extension, kSoundExtensions)) {
            return ProjectFileKind::Sound;
        }
        if (IsOneOf(extension, kShaderExtensions)) {
            return ProjectFileKind::ShaderSource;
        }
        if (IsOneOf(extension, kTextExtensions)) {
            return ProjectFileKind::Text;
        }
        if (IsOneOf(extension, kCodeExtensions)) {
            return ProjectFileKind::Code;
        }
        return ProjectFileKind::Other;
    }

    bool IsProjectMotionFile(const std::filesystem::path& path) { return IsOneOf(GetLowerExtension(path), kMotionExtensions); }

    bool IsProjectTextPreviewable(const std::filesystem::path& path) { return IsOneOf(GetLowerExtension(path), kPreviewExtensions); }

    ProjectFileTree ScanProjectFolder(const std::filesystem::path& root, std::string_view rootName, const ProjectFileTreeLimits& limits) {
        ProjectFileTree tree;
        ProjectFileEntry rootEntry;
        rootEntry.m_name = std::string(rootName);
        rootEntry.m_kind = ProjectFileKind::Folder;
        tree.m_entries.push_back(std::move(rootEntry));
        std::error_code error;
        if (root.empty() || !std::filesystem::is_directory(root, error)) {
            tree.m_isRootMissing = true;
            return tree;
        }
        const std::filesystem::file_time_type writeTime = std::filesystem::last_write_time(root, error);
        if (!error) {
            tree.m_entries[0].m_writeTime = writeTime;
        }
        if (limits.m_maxDepth == 0) {
            tree.m_isTruncated = HasAnyChild(root);
            return tree;
        }
        ScanFolder(tree, limits, 0, root, 0);
        return tree;
    }

    std::vector<bool> FilterProjectFileTree(const ProjectFileTree& tree, std::string_view filter) {
        std::vector<bool> visible(tree.m_entries.size(), filter.empty());
        if (filter.empty() || tree.m_entries.empty()) {
            return visible;
        }
        visible[0] = true; // 根はいつも出す（当たる物が無いことも分かるように）
        for (std::size_t index = 1; index < tree.m_entries.size(); ++index) {
            const ProjectFileEntry& entry = tree.m_entries[index];
            if (entry.m_kind == ProjectFileKind::Folder || !HasTextIgnoringCase(entry.m_name, filter)) {
                continue;
            }
            // 当たったファイルから根へ向かって、まだ出していない先祖を出す
            for (std::size_t ancestor = index; ancestor != kProjectNoParent && !visible[ancestor]; ancestor = tree.m_entries[ancestor].m_parent) {
                visible[ancestor] = true;
            }
        }
        return visible;
    }

    std::optional<std::size_t> FindProjectFileEntry(const ProjectFileTree& tree, const std::filesystem::path& relativePath) {
        const auto makeKey = [](const std::filesystem::path& path) {
            std::wstring key = path.lexically_normal().generic_wstring();
            for (wchar_t& c : key) {
                c = static_cast<wchar_t>(std::towlower(static_cast<std::wint_t>(c)));
            }
            return key;
        };
        if (tree.m_entries.empty()) {
            return std::nullopt;
        }
        if (relativePath.empty()) {
            return std::size_t{ 0 };
        }
        const std::wstring wanted = makeKey(relativePath);
        for (std::size_t index = 1; index < tree.m_entries.size(); ++index) {
            if (makeKey(tree.m_entries[index].m_relativePath) == wanted) {
                return index;
            }
        }
        return std::nullopt;
    }

    std::optional<std::filesystem::path> MapProjectSourceToCopy(const std::filesystem::path& relativePath) {
        const std::string extension = GetLowerExtension(relativePath);
        if (extension == ".hlsl") {
            std::filesystem::path copy = relativePath;
            copy.replace_extension(".cso");
            return copy;
        }
        if (extension == ".hlsli" || extension == ".md") {
            return std::nullopt;
        }
        return relativePath;
    }

    ProjectTextPreview ReadProjectTextPreview(const std::filesystem::path& path, std::size_t maxBytes) {
        ProjectTextPreview preview;
        std::ifstream file(path, std::ios::binary);
        if (!file) {
            return preview;
        }
        // 上限より 1 バイト多く読もうとして、上限を越えるかを見る
        std::string bytes(maxBytes + 1, '\0');
        file.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        const std::size_t readCount = static_cast<std::size_t>(file.gcount());
        if (file.bad()) {
            return preview;
        }
        bytes.resize(readCount);
        preview.m_isReadable = true;
        if (bytes.size() > maxBytes) {
            bytes.resize(maxBytes);
            preview.m_isTruncated = true;
        }
        if (bytes.find('\0') != std::string::npos) {
            preview.m_isBinary = true;
            return preview;
        }
        std::string_view text(bytes);
        constexpr std::string_view kUtf8Bom = "\xEF\xBB\xBF";
        if (text.starts_with(kUtf8Bom)) {
            text.remove_prefix(kUtf8Bom.size());
        }
        if (preview.m_isTruncated) {
            text = text.substr(0, TrimIncompleteUtf8Tail(text));
        }
        std::string decoded;
        if (IsValidUtf8Text(text)) {
            decoded.assign(text);
        }
        else {
            decoded = Cp932ToUtf8(text);
            preview.m_isCp932 = true;
        }
        decoded.erase(std::remove(decoded.begin(), decoded.end(), '\r'), decoded.end());
        preview.m_text = std::move(decoded);
        return preview;
    }

    std::string FormatProjectFileTime(std::filesystem::file_time_type time) {
        const auto systemTime = std::chrono::time_point_cast<std::chrono::system_clock::duration>(std::chrono::clock_cast<std::chrono::system_clock>(time));
        const std::time_t seconds = std::chrono::system_clock::to_time_t(systemTime);
        std::tm local{};
        if (localtime_s(&local, &seconds) != 0) {
            return "-";
        }
        return std::format("{:04}-{:02}-{:02} {:02}:{:02}", local.tm_year + 1900, local.tm_mon + 1, local.tm_mday, local.tm_hour, local.tm_min);
    }

    bool IsValidUtf8Text(std::string_view text) {
        std::size_t index = 0;
        while (index < text.size()) {
            const unsigned char lead = static_cast<unsigned char>(text[index]);
            std::size_t length = 0;
            char32_t codePoint = 0;
            if (lead < 0x80u) {
                ++index;
                continue;
            }
            if ((lead & 0xE0u) == 0xC0u) {
                length = 2;
                codePoint = lead & 0x1Fu;
            }
            else if ((lead & 0xF0u) == 0xE0u) {
                length = 3;
                codePoint = lead & 0x0Fu;
            }
            else if ((lead & 0xF8u) == 0xF0u) {
                length = 4;
                codePoint = lead & 0x07u;
            }
            else {
                return false; // 続きのバイトが頭にある、か 5 バイト以上の形
            }
            if (index + length > text.size()) {
                return false;
            }
            for (std::size_t offset = 1; offset < length; ++offset) {
                const unsigned char next = static_cast<unsigned char>(text[index + offset]);
                if ((next & 0xC0u) != 0x80u) {
                    return false;
                }
                codePoint = (codePoint << 6) | (next & 0x3Fu);
            }
            // 長すぎる形、サロゲート、U+10FFFF より大きい物は正しくない
            constexpr std::array<char32_t, 5> kMinimum = { 0, 0, 0x80, 0x800, 0x10000 };
            if (codePoint < kMinimum[length] || (codePoint >= 0xD800 && codePoint <= 0xDFFF) || codePoint > 0x10FFFF) {
                return false;
            }
            index += length;
        }
        return true;
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
