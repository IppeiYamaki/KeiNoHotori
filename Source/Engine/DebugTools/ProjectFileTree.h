#pragma once

#if ENGINE_DEBUG_TOOLS

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Engine {
    /// @brief プロジェクトの窓（8c-3）の木の項目の種類（拡張子で分ける。英字の大文字と小文字は区別しない）。
    enum class ProjectFileKind : std::uint8_t {
        Folder,       ///< フォルダ
        Texture,      ///< テクスチャ（.png .jpg .jpeg .bmp .gif .tif .tiff .webp。読めるかは中身で決まる（WIC）ので、見込み）
        Mesh,         ///< 形（.obj .pmx .gltf .glb .fbx .vrm。.fbx・.gltf・.glb は、アニメを持てばモーションとしても読める。IsProjectMotionFile）
        Motion,       ///< モーション（.vmd .vrma。.vrma は 9m8d）
        Sound,        ///< 音（.wav .mp3 .flac .m4a .wma）
        ShaderSource, ///< シェーダーの元（.hlsl .hlsli）
        Text,         ///< 文字（.md .txt .json .mtl と、セーブの予備の .bak .broken）
        Code,         ///< コード（.cpp .h .hpp .inl .ixx。プロジェクトの窓の Source の根に並ぶ。9 の段のレーン J）
        Other,        ///< その他（.bin、.cso など）
    };

    /// @brief 親の無い項目の印（根）。
    inline constexpr std::size_t kProjectNoParent = static_cast<std::size_t>(-1);

    /// @brief 文字の下見で読む上限（バイト。先頭の 256 KiB）。
    inline constexpr std::size_t kProjectTextPreviewBytes = 256 * 1024;

    /// @brief 木の 1 項目（平らな配列の中。親と子は番号で指す）。
    struct ProjectFileEntry final {
        std::string m_name;                                         ///< 名前（UTF-8。根は根の名前）
        std::filesystem::path m_relativePath;                       ///< 根からの相対パス（根は空）
        ProjectFileKind m_kind = ProjectFileKind::Other;            ///< 種類
        std::uint64_t m_bytes = 0;                                  ///< 大きさ（バイト。フォルダは 0）
        std::optional<std::filesystem::file_time_type> m_writeTime; ///< 更新日時（取れなければ無し）
        std::size_t m_parent = kProjectNoParent;                    ///< 親の番号（根は kProjectNoParent）
        std::vector<std::size_t> m_children;                        ///< 子の番号（フォルダが先、その中は名前の順。英字の大文字と小文字は区別しない）
        bool m_isLink = false;                                      ///< リンクのフォルダ（シンボリックリンクとジャンクション。輪を避けるため、中に入らない）
    };

    /// @brief 調べる上限（ファイルの多いフォルダでも、調べる時間が決まった所で止まるように）。
    struct ProjectFileTreeLimits final {
        std::size_t m_maxEntries = 20000; ///< 項目の数（根を含む）
        std::size_t m_maxDepth = 16;      ///< 深さ（根の直下が 1）
    };

    /// @brief フォルダを調べた木（ScanProjectFolder が作る。8c-3）。
    struct ProjectFileTree final {
        std::vector<ProjectFileEntry> m_entries; ///< 0 番が根（根のフォルダが無いときも、0 番に根だけを置く）
        bool m_isRootMissing = false;            ///< 根のフォルダが無い（実行ファイルをリポジトリの外へ写して走らせた、など）
        bool m_isTruncated = false;              ///< 上限（項目の数か深さ）で打ち切った
    };

    /// @brief 文字の下見（ReadProjectTextPreview が作る）。
    struct ProjectTextPreview final {
        std::string m_text;         ///< UTF-8（BOM と CR を除いた物）
        bool m_isReadable = false;  ///< 開いて読めたか
        bool m_isBinary = false;    ///< NUL が入っていた（文字のファイルではない。m_text は空）
        bool m_isTruncated = false; ///< 上限で切った（先頭だけ）
        bool m_isCp932 = false;     ///< UTF-8 として正しくないので、cp932 として読んだ
    };

    /// @brief ファイルの種類を、拡張子で決める（英字の大文字と小文字は区別しない）。
    [[nodiscard]] ProjectFileKind ClassifyProjectFile(const std::filesystem::path& path);

    /// @brief AssetManager::LoadMotion で読める拡張子か（.vmd、.fbx、.gltf、.glb、.vrma。英字の大文字と小文字は区別しない。プロジェクトの窓の「選んだ物に付ける」が
    ///        見る。9m7。.gltf と .glb は 9m2、.vrma は 9m8d）。
    /// @note  .fbx・.gltf・.glb の種類は形（ProjectFileKind::Mesh）のままで、形としてもモーションとしても読める（アニメを持つかは、読むまで分からない）。
    [[nodiscard]] bool IsProjectMotionFile(const std::filesystem::path& path);

    /// @brief 文字として下見できる種類か（.hlsl .hlsli .md .mtl .json .txt .gltf .obj、コードの .cpp .h .hpp .inl .ixx と、セーブの予備の .bak .broken）。
    [[nodiscard]] bool IsProjectTextPreviewable(const std::filesystem::path& path);

    /// @brief root を調べて木にする（Debug のプロジェクトの窓。8c-3）。
    /// @param root     調べるフォルダ（無ければ m_isRootMissing を立て、根だけの木を返す）
    /// @param rootName 根の名前（窓に出す文字）
    /// @param limits   上限（越えたら、そこで止めて m_isTruncated を立てる）
    /// @note  例外を出さず、ログも出さない（読めないフォルダとファイルは飛ばすか、大きさと日時を無しにする）。リンクのフォルダは行を出すが、中には入らない。
    ///        メインスレッドで呼ぶ（窓が初めて見えたときと「更新」のときだけ）。
    [[nodiscard]] ProjectFileTree ScanProjectFolder(const std::filesystem::path& root, std::string_view rootName, const ProjectFileTreeLimits& limits = {});

    /// @brief 絞り込み: 名前に filter を含むファイルと、その先祖のフォルダと根を残す印（m_entries と同じ数。英字の大文字と小文字は区別しない）。
    /// @return filter が空なら全部 true
    [[nodiscard]] std::vector<bool> FilterProjectFileTree(const ProjectFileTree& tree, std::string_view filter);

    /// @brief 木の中で、根からの相対パスが relativePath の項目の番号（英字の大文字と小文字、/ と \ は区別しない。無ければ無し。空のパスは根の 0 番）。
    /// @note  エディターが作ったファイルを、プロジェクトの窓の木で選ぶ（作った物の名前の C2）。
    [[nodiscard]] std::optional<std::size_t> FindProjectFileEntry(const ProjectFileTree& tree, const std::filesystem::path& relativePath);

    /// @brief 元（リポジトリ）の相対パスから、写し（実行ファイルの隣。ゲームが読む所）の相対パスを作る。
    /// @return .hlsl は同じ名前の .cso、.hlsli と .md は写さない種類（std::nullopt）、ほかは同じパス（ビルドの写しの決まり。Directory.Build.targets）
    [[nodiscard]] std::optional<std::filesystem::path> MapProjectSourceToCopy(const std::filesystem::path& relativePath);

    /// @brief 文字のファイルを、上限まで読む（UTF-8 の BOM を飛ばし、CR を消す。UTF-8 として正しくなければ cp932 として読む。NUL があれば文字のファイルでないとする）。
    /// @note  上限で切るときは、UTF-8 の字の途中で切らない。UTF-16 は NUL があるので、文字のファイルでないとする（簡易）。
    [[nodiscard]] ProjectTextPreview ReadProjectTextPreview(const std::filesystem::path& path, std::size_t maxBytes = kProjectTextPreviewBytes);

    /// @brief 更新日時を、ローカル時刻の "YYYY-MM-DD HH:MM" にする（変換できなければ "-"）。
    [[nodiscard]] std::string FormatProjectFileTime(std::filesystem::file_time_type time);

    /// @brief text が UTF-8 として正しいか（長すぎる形、サロゲート、U+10FFFF より大きい物は正しくない）。
    [[nodiscard]] bool IsValidUtf8Text(std::string_view text);
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
