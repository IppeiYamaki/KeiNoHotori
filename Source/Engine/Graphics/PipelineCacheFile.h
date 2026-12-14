#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Engine {
    /// @brief 64 ビットの FNV-1a（PSO のディスクの名前と、キャッシュのファイルの見出しの値に使う。暗号のハッシュではない）。
    class Fnv1a64 final {
    public:
        /// @brief バイトの列を足す。
        void Add(std::span<const std::byte> bytes);

        /// @brief 値を、リトルエンディアンの 8 バイトとして足す（列の長さや種類の区切りにも使う）。
        void AddValue(std::uint64_t value);

        /// @brief 文字（UTF-8 のバイト）を、長さを先に足してから足す（続けて足した 2 つの文字の区切りがずれても同じ値にならない）。
        void AddText(std::string_view text);

        /// @brief 今の値。
        [[nodiscard]] std::uint64_t GetValue() const { return m_value; }

    private:
        std::uint64_t m_value = 14695981039346656037ull; ///< FNV の 64 ビットの初めの値
    };

    /// @brief バイトの列の CRC-32（IEEE 802.3、反転の多項式 0xEDB88320。zlib と PNG と同じ値）。
    [[nodiscard]] std::uint32_t ComputeCrc32(std::span<const std::byte> bytes);

    /// @brief PSO のディスクのキャッシュ（ID3D12PipelineLibrary）での名前（L"G-<16 桁の 16 進>"。kind は描画が 'G'、計算が 'C'）。
    /// @param kind 種類の 1 文字
    /// @param hash PSO の記述（バイトコード、入力レイアウト、状態、形式、サンプルの数）のハッシュ
    [[nodiscard]] std::wstring MakePipelineCacheName(wchar_t kind, std::uint64_t hash);

    /// @brief キャッシュのファイルを使ってよい環境（どれかが違えば、中の塊をドライバーに渡さずに捨てる）。
    struct PipelineCacheIdentity {
        std::uint32_t m_vendorId = 0;
        std::uint32_t m_deviceId = 0;
        std::uint64_t m_driverHash = 0;        ///< ドライバーの版の文字のハッシュ
        std::uint64_t m_rootSignatureHash = 0; ///< 描画と計算のルートシグネチャの、直列化した塊のハッシュ

        [[nodiscard]] bool operator==(const PipelineCacheIdentity&) const = default;
    };

    /// @brief キャッシュのファイルを読んだ結果。
    enum class PipelineCacheFileStatus : std::uint8_t {
        Ok,               ///< 使える（m_blob が ID3D12PipelineLibrary::Serialize の塊）
        TooSmall,         ///< 見出しより短い
        BadMagic,         ///< 印が違う（別のファイル）
        BadVersion,       ///< 形式の版が違う
        IdentityMismatch, ///< 環境（GPU、ドライバー、ルートシグネチャ）が違う
        BadLength,        ///< 中身の長さが見出しと違う（途中で切れた）
        BadCrc,           ///< 中身の CRC が違う（壊れた）
    };

    /// @brief 結果の名前（英語。ログに出す）。
    [[nodiscard]] std::string_view GetPipelineCacheFileStatusName(PipelineCacheFileStatus status);

    /// @brief TryReadPipelineCacheFile の結果。
    struct PipelineCacheFileView {
        PipelineCacheFileStatus m_status = PipelineCacheFileStatus::TooSmall;
        std::span<const std::byte> m_blob; ///< m_status が Ok のときだけ。読んだバイトの列の中を指す
    };

    /// @brief ファイルの形の版（見出しか塊の扱いを変えたら進める。違う版のファイルは捨てて作り直す）。
    inline constexpr std::uint32_t kPipelineCacheFileVersion = 1;

    /// @brief 見出しのバイトの数（印 8、版 4、予約 4、ベンダー 4、デバイス 4、ドライバー 8、ルートシグネチャ 8、塊の長さ 8、CRC 4、予約 4）。
    inline constexpr std::size_t kPipelineCacheHeaderSize = 56;

    /// @brief 見出しと塊を 1 つのファイルの中身にする（リトルエンディアン）。
    [[nodiscard]] std::vector<std::byte> BuildPipelineCacheFile(const PipelineCacheIdentity& identity, std::span<const std::byte> blob);

    /// @brief ファイルの中身の見出しを確かめ、塊を返す（塊をドライバーに渡す前に、壊れと環境の違いをここで止める）。
    [[nodiscard]] PipelineCacheFileView TryReadPipelineCacheFile(std::span<const std::byte> bytes, const PipelineCacheIdentity& expected);
} // namespace Engine
