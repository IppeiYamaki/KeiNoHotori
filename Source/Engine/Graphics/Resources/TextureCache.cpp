#include "Engine/Graphics/Resources/TextureCache.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstring>
#include <format>
#include <fstream>
#include <string_view>
#include <system_error>
#include <utility>

#include "Engine/Utility/FileWrite.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        constexpr std::uint64_t kPrime1 = 0x9E3779B185EBCA87ull;
        constexpr std::uint64_t kPrime2 = 0xC2B2AE3D27D4EB4Full;
        constexpr std::uint64_t kPrime3 = 0x165667B19E3779F9ull;
        constexpr std::uint64_t kPrime4 = 0x85EBCA77C2B2AE63ull;
        constexpr std::uint64_t kPrime5 = 0x27D4EB2F165667C5ull;

        /// @brief ファイルの頭の印（8 バイト）。
        constexpr std::array<char, 8> kMagic = { 'F', 'W', '1', '2', 'T', 'E', 'X', 'C' };

        /// @brief 見出しの決まった部分の長さ（印 8、版 4、幅 4、高さ 4、段の数 4、色の空間 1、透ける画素 1、ミップ 1、空き 1、空き 4、元の要約 8）。
        ///        この後に段ごとの開始位置（8）と長さ（8）が段の数だけ続く。
        constexpr std::size_t kFixedHeaderSize = 40;
        constexpr std::size_t kLevelEntrySize = 16;
        constexpr std::size_t kTrailingHashSize = 8;
        /// @brief 段の数の上限（kMaxTextureDimension の 16384 で 15 段）。
        constexpr std::uint32_t kMaxLevelCount = 15;

        /// @brief 1 本の値に 8 バイトを混ぜる。
        [[nodiscard]] std::uint64_t MixLane(std::uint64_t lane, std::uint64_t word) { return std::rotl(lane + word * kPrime2, 31) * kPrime1; }

        /// @brief 段の数（ミップを作るなら 1×1 まで = floor(log2(max(幅, 高さ))) + 1。作らなければ 1）。
        [[nodiscard]] std::uint32_t CountLevels(std::uint32_t width, std::uint32_t height, bool hasMips) {
            return hasMips ? static_cast<std::uint32_t>(std::bit_width(std::max(width, height))) : 1u;
        }

        /// @brief 段 level のバイト数（max(1, 幅 >> level) × max(1, 高さ >> level) × 4）。
        [[nodiscard]] std::uint64_t GetLevelByteCount(std::uint32_t width, std::uint32_t height, std::uint32_t level) {
            return static_cast<std::uint64_t>(std::max(1u, width >> level)) * std::max(1u, height >> level) * 4u;
        }

        template <typename T>
        void AppendValue(std::vector<std::uint8_t>& bytes, T value) {
            const std::size_t offset = bytes.size();
            bytes.resize(offset + sizeof(T));
            std::memcpy(bytes.data() + offset, &value, sizeof(T));
        }

        template <typename T>
        [[nodiscard]] T ReadValue(std::span<const std::uint8_t> bytes, std::size_t offset) {
            T value{};
            std::memcpy(&value, bytes.data() + offset, sizeof(T));
            return value;
        }

        /// @brief 作り方と版の要約（名前の後ろの 16 桁）。
        [[nodiscard]] std::uint64_t HashSettings(TextureColorSpace colorSpace, bool hasMips) {
            const std::array<std::uint8_t, 6> settings = { static_cast<std::uint8_t>(kTextureCacheVersion & 0xFFu), static_cast<std::uint8_t>((kTextureCacheVersion >> 8) & 0xFFu),
                static_cast<std::uint8_t>((kTextureCacheVersion >> 16) & 0xFFu), static_cast<std::uint8_t>(kTextureCacheVersion >> 24), static_cast<std::uint8_t>(colorSpace),
                static_cast<std::uint8_t>(hasMips ? 1 : 0) };
            return HashTextureCacheBytes(settings);
        }

        [[nodiscard]] double ElapsedMilliseconds(std::chrono::steady_clock::time_point start) {
            return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        }

        void SetReason(std::string* outReason, std::string_view reason) {
            if (outReason != nullptr) {
                *outReason = reason;
            }
        }

        /// @brief 見出し（決まった部分と段の表）を確かめて読んだ物。
        struct TextureCacheLayout final {
            std::uint32_t m_width = 0;
            std::uint32_t m_height = 0;
            std::uint32_t m_levelCount = 0;
            bool m_hasTransparentPixels = false;
            std::size_t m_headerSize = 0; ///< 決まった部分と段の表の長さ（段 0 の開始位置）
        };

        /// @brief 見出しの決まった部分から段の数を読む（表の長さを決めるため。上限を越えれば std::nullopt）。
        [[nodiscard]] std::optional<std::uint32_t> TryReadLevelCount(std::span<const std::uint8_t> fixedHeader) {
            const std::uint32_t levelCount = ReadValue<std::uint32_t>(fixedHeader, 20);
            return levelCount >= 1 && levelCount <= kMaxLevelCount ? std::optional<std::uint32_t>(levelCount) : std::nullopt;
        }

        /// @brief 見出し（決まった部分と段の表）とファイルの長さを確かめる（中身と終わりの要約は見ない）。
        /// @param header   決まった部分と段の表（kFixedHeaderSize + kLevelEntrySize × 段の数 のバイト）
        /// @param fileSize ファイルの長さ
        [[nodiscard]] std::optional<TextureCacheLayout> TryCheckHeader(std::span<const std::uint8_t> header, std::uint64_t fileSize, std::uint64_t contentHash,
            TextureColorSpace colorSpace, bool hasMips, std::string* outReason) {
            if (std::memcmp(header.data(), kMagic.data(), kMagic.size()) != 0) {
                SetReason(outReason, "the file does not start with the texture cache mark");
                return std::nullopt;
            }
            if (ReadValue<std::uint32_t>(header, 8) != kTextureCacheVersion) {
                SetReason(outReason, "the format version differs");
                return std::nullopt;
            }
            TextureCacheLayout layout;
            layout.m_width = ReadValue<std::uint32_t>(header, 12);
            layout.m_height = ReadValue<std::uint32_t>(header, 16);
            layout.m_levelCount = ReadValue<std::uint32_t>(header, 20);
            const std::uint8_t storedColorSpace = ReadValue<std::uint8_t>(header, 24);
            const std::uint8_t hasTransparentPixels = ReadValue<std::uint8_t>(header, 25);
            const std::uint8_t storedHasMips = ReadValue<std::uint8_t>(header, 26);
            if (layout.m_width == 0 || layout.m_height == 0 || layout.m_width > kMaxTextureDimension || layout.m_height > kMaxTextureDimension) {
                SetReason(outReason, "the size is out of range");
                return std::nullopt;
            }
            if (storedColorSpace != static_cast<std::uint8_t>(colorSpace) || storedHasMips != (hasMips ? 1 : 0) || hasTransparentPixels > 1) {
                SetReason(outReason, "the color space or the mip setting differs");
                return std::nullopt;
            }
            if (ReadValue<std::uint64_t>(header, 32) != contentHash) {
                SetReason(outReason, "the source hash differs");
                return std::nullopt;
            }
            if (layout.m_levelCount != CountLevels(layout.m_width, layout.m_height, hasMips)) {
                SetReason(outReason, "the level count does not match the size");
                return std::nullopt;
            }
            layout.m_hasTransparentPixels = hasTransparentPixels != 0;
            layout.m_headerSize = kFixedHeaderSize + kLevelEntrySize * layout.m_levelCount;
            if (header.size() < layout.m_headerSize) {
                SetReason(outReason, "the file is too short");
                return std::nullopt;
            }
            std::uint64_t expectedOffset = layout.m_headerSize;
            for (std::uint32_t level = 0; level < layout.m_levelCount; ++level) {
                const std::size_t entry = kFixedHeaderSize + kLevelEntrySize * level;
                const std::uint64_t size = GetLevelByteCount(layout.m_width, layout.m_height, level);
                if (ReadValue<std::uint64_t>(header, entry) != expectedOffset || ReadValue<std::uint64_t>(header, entry + 8) != size) {
                    SetReason(outReason, "the level table does not match the size");
                    return std::nullopt;
                }
                expectedOffset += size;
            }
            if (fileSize != expectedOffset + kTrailingHashSize) {
                SetReason(outReason, "the file length does not match the header");
                return std::nullopt;
            }
            return layout;
        }

        /// @brief 確かめた見出しから、段の入れ物を用意した TextureData を作る（中身はまだ入れない）。
        [[nodiscard]] TextureData MakeEmptyData(const TextureCacheLayout& layout, TextureColorSpace colorSpace) {
            TextureData data;
            data.m_width = layout.m_width;
            data.m_height = layout.m_height;
            data.m_colorSpace = colorSpace;
            data.m_hasTransparentPixels = layout.m_hasTransparentPixels;
            data.m_levels.resize(layout.m_levelCount);
            for (std::uint32_t level = 0; level < layout.m_levelCount; ++level) {
                data.m_levels[level].resize(static_cast<std::size_t>(GetLevelByteCount(layout.m_width, layout.m_height, level)));
            }
            return data;
        }
    } // namespace

    TextureCacheHasher::TextureCacheHasher() : m_lanes{ kPrime5 + kPrime1 + kPrime2, kPrime5 + kPrime2, kPrime5, kPrime5 - kPrime1 } {}

    void TextureCacheHasher::MixStripe(const std::uint8_t* stripe) {
        std::array<std::uint64_t, 4> words{};
        std::memcpy(words.data(), stripe, 32);
        m_lanes[0] = MixLane(m_lanes[0], words[0]);
        m_lanes[1] = MixLane(m_lanes[1], words[1]);
        m_lanes[2] = MixLane(m_lanes[2], words[2]);
        m_lanes[3] = MixLane(m_lanes[3], words[3]);
    }

    void TextureCacheHasher::Add(std::span<const std::uint8_t> bytes) {
        m_length += bytes.size();
        std::size_t index = 0;
        // 前の Add の余りを 32 バイトに満たしてから混ぜる
        if (m_pendingCount > 0) {
            const std::size_t take = std::min(bytes.size(), m_pending.size() - m_pendingCount);
            std::memcpy(m_pending.data() + m_pendingCount, bytes.data(), take);
            m_pendingCount += take;
            index = take;
            if (m_pendingCount < m_pending.size()) {
                return;
            }
            MixStripe(m_pending.data());
            m_pendingCount = 0;
        }
        for (; index + 32 <= bytes.size(); index += 32) {
            MixStripe(bytes.data() + index);
        }
        m_pendingCount = bytes.size() - index;
        if (m_pendingCount > 0) {
            std::memcpy(m_pending.data(), bytes.data() + index, m_pendingCount);
        }
    }

    std::uint64_t TextureCacheHasher::Finish() const {
        // 4 本をまとめる（32 バイトに満たない物は、決まった値から始める）
        std::uint64_t hash = 0;
        if (m_length >= 32) {
            hash = std::rotl(m_lanes[0], 1) + std::rotl(m_lanes[1], 7) + std::rotl(m_lanes[2], 12) + std::rotl(m_lanes[3], 18);
            for (const std::uint64_t lane : m_lanes) {
                hash = (hash ^ MixLane(0, lane)) * kPrime1 + kPrime4;
            }
        }
        else {
            hash = kPrime5 + kPrime5;
        }
        hash += m_length;
        // 余り（0〜31 バイト）を 8・4・1 バイトずつ混ぜる
        std::size_t index = 0;
        for (; index + 8 <= m_pendingCount; index += 8) {
            std::uint64_t word = 0;
            std::memcpy(&word, m_pending.data() + index, 8);
            hash ^= MixLane(0, word);
            hash = std::rotl(hash, 27) * kPrime1 + kPrime4;
        }
        if (index + 4 <= m_pendingCount) {
            std::uint32_t word = 0;
            std::memcpy(&word, m_pending.data() + index, 4);
            hash ^= static_cast<std::uint64_t>(word) * kPrime1;
            hash = std::rotl(hash, 23) * kPrime2 + kPrime3;
            index += 4;
        }
        for (; index < m_pendingCount; ++index) {
            hash ^= m_pending[index] * kPrime5;
            hash = std::rotl(hash, 11) * kPrime1;
        }
        // 終わりのかき混ぜ
        hash ^= hash >> 33;
        hash *= kPrime2;
        hash ^= hash >> 29;
        hash *= kPrime3;
        hash ^= hash >> 32;
        return hash;
    }

    std::uint64_t HashTextureCacheBytes(std::span<const std::uint8_t> bytes) {
        TextureCacheHasher hasher;
        hasher.Add(bytes);
        return hasher.Finish();
    }

    std::string MakeTextureCacheFileName(std::uint64_t contentHash, TextureColorSpace colorSpace, bool hasMips) {
        return std::format("{:016x}_{:016x}.texcache", contentHash, HashSettings(colorSpace, hasMips));
    }

    std::vector<std::uint8_t> SerializeTextureCache(const TextureData& data, std::uint64_t contentHash, bool hasMips) {
        const std::uint32_t levelCount = static_cast<std::uint32_t>(data.m_levels.size());
        const std::size_t headerSize = kFixedHeaderSize + kLevelEntrySize * levelCount;
        std::uint64_t dataSize = 0;
        for (const std::vector<std::uint8_t>& level : data.m_levels) {
            dataSize += level.size();
        }
        std::vector<std::uint8_t> bytes;
        bytes.reserve(headerSize + static_cast<std::size_t>(dataSize) + kTrailingHashSize);
        bytes.insert(bytes.end(), kMagic.begin(), kMagic.end());
        AppendValue(bytes, kTextureCacheVersion);
        AppendValue(bytes, data.m_width);
        AppendValue(bytes, data.m_height);
        AppendValue(bytes, levelCount);
        AppendValue(bytes, static_cast<std::uint8_t>(data.m_colorSpace));
        AppendValue(bytes, static_cast<std::uint8_t>(data.m_hasTransparentPixels ? 1 : 0));
        AppendValue(bytes, static_cast<std::uint8_t>(hasMips ? 1 : 0));
        AppendValue(bytes, static_cast<std::uint8_t>(0));
        AppendValue(bytes, static_cast<std::uint32_t>(0));
        AppendValue(bytes, contentHash);
        std::uint64_t offset = headerSize;
        for (const std::vector<std::uint8_t>& level : data.m_levels) {
            AppendValue(bytes, offset);
            AppendValue(bytes, static_cast<std::uint64_t>(level.size()));
            offset += level.size();
        }
        for (const std::vector<std::uint8_t>& level : data.m_levels) {
            bytes.insert(bytes.end(), level.begin(), level.end());
        }
        AppendValue(bytes, HashTextureCacheBytes(bytes));
        return bytes;
    }

    std::optional<TextureData> TryParseTextureCache(std::span<const std::uint8_t> bytes, std::uint64_t contentHash, TextureColorSpace colorSpace, bool hasMips,
        std::string* outReason) {
        if (bytes.size() < kFixedHeaderSize + kTrailingHashSize) {
            SetReason(outReason, "the file is too short");
            return std::nullopt;
        }
        const std::optional<std::uint32_t> levelCount = TryReadLevelCount(bytes.first(kFixedHeaderSize));
        const std::size_t headerSize = kFixedHeaderSize + kLevelEntrySize * levelCount.value_or(0);
        const std::optional<TextureCacheLayout> layout = levelCount.has_value() && bytes.size() >= headerSize
            ? TryCheckHeader(bytes.first(headerSize), bytes.size(), contentHash, colorSpace, hasMips, outReason)
            : TryCheckHeader(bytes.first(kFixedHeaderSize), bytes.size(), contentHash, colorSpace, hasMips, outReason);
        if (!layout.has_value()) {
            return std::nullopt;
        }
        const std::size_t hashOffset = bytes.size() - kTrailingHashSize;
        if (HashTextureCacheBytes(bytes.first(hashOffset)) != ReadValue<std::uint64_t>(bytes, hashOffset)) {
            SetReason(outReason, "the content hash does not match (the file is broken)");
            return std::nullopt;
        }
        TextureData data = MakeEmptyData(*layout, colorSpace);
        std::size_t offset = layout->m_headerSize;
        for (std::vector<std::uint8_t>& level : data.m_levels) {
            std::memcpy(level.data(), bytes.data() + offset, level.size());
            offset += level.size();
        }
        return data;
    }

    void TextureCache::Open(std::filesystem::path folder, std::uint64_t limitBytes) {
        m_folder.clear();
        if (folder.empty()) {
            return;
        }
        std::error_code error;
        std::filesystem::create_directories(folder, error);
        if (error) {
            ENGINE_LOG_WARN(std::format("The texture cache folder could not be created ({}: {}). Textures are converted every time.", WideToUtf8(folder.native()),
                error.message()));
            return;
        }
        const std::uint32_t removed = TrimFolder(folder, limitBytes);
        if (removed > 0) {
            ENGINE_LOG_INFO(std::format("Texture cache: removed {} old files to keep the folder under {} MiB.", removed, limitBytes / (1024 * 1024)));
        }
        m_folder = std::move(folder);
    }

    std::optional<TextureData> TextureCache::TryLoad(std::uint64_t contentHash, TextureColorSpace colorSpace, bool hasMips, const std::filesystem::path& sourceName,
        double elapsedMilliseconds) {
        if (!IsEnabled()) {
            return std::nullopt;
        }
        const auto start = std::chrono::steady_clock::now();
        const std::filesystem::path path = m_folder / MakeTextureCacheFileName(contentHash, colorSpace, hasMips);
        std::error_code error;
        const std::uint64_t fileSize = std::filesystem::file_size(path, error);
        if (error) {
            return std::nullopt; // 無い（ログなし）
        }
        // 見出しを読んで確かめ、段の中身は段の入れ物へ直に読む（ファイルの全部を 1 つの入れ物に読んでから写さない。4096×4096 で約 85 MB あるため）。
        // 要約は読みながら足す
        std::ifstream file(path, std::ios::binary);
        if (!file) {
            return std::nullopt; // ほかのスレッドが置き換えている途中など。元から作り直す
        }
        std::string reason;
        std::optional<TextureData> data;
        std::vector<std::uint8_t> header(kFixedHeaderSize);
        if (fileSize < kFixedHeaderSize + kTrailingHashSize || !file.read(reinterpret_cast<char*>(header.data()), static_cast<std::streamsize>(header.size()))) {
            reason = "the file is too short";
        }
        else if (const std::optional<std::uint32_t> levelCount = TryReadLevelCount(header); !levelCount.has_value()) {
            reason = "the level count does not match the size";
        }
        else {
            header.resize(kFixedHeaderSize + kLevelEntrySize * *levelCount);
            if (!file.read(reinterpret_cast<char*>(header.data() + kFixedHeaderSize), static_cast<std::streamsize>(header.size() - kFixedHeaderSize))) {
                reason = "the file is too short";
            }
            else if (const std::optional<TextureCacheLayout> layout = TryCheckHeader(header, fileSize, contentHash, colorSpace, hasMips, &reason)) {
                TextureCacheHasher hasher;
                hasher.Add(header);
                TextureData levels = MakeEmptyData(*layout, colorSpace);
                bool isRead = true;
                for (std::vector<std::uint8_t>& level : levels.m_levels) {
                    if (!file.read(reinterpret_cast<char*>(level.data()), static_cast<std::streamsize>(level.size()))) {
                        isRead = false;
                        break;
                    }
                    hasher.Add(level);
                }
                std::uint64_t storedHash = 0;
                if (!isRead || !file.read(reinterpret_cast<char*>(&storedHash), sizeof(storedHash))) {
                    reason = "the file is too short";
                }
                else if (hasher.Finish() != storedHash) {
                    reason = "the content hash does not match (the file is broken)";
                }
                else {
                    data = std::move(levels);
                }
            }
        }
        file.close();
        if (!data.has_value()) {
            m_brokenCount.fetch_add(1, std::memory_order_relaxed);
            ENGINE_LOG_WARN(std::format("The texture cache file for {} is discarded and converted again ({}): {}", WideToUtf8(sourceName.generic_wstring()), reason,
                WideToUtf8(path.native())));
            std::filesystem::remove(path, error);
            return std::nullopt;
        }
        // 最後に使った時刻（古い物から消すときの順）を今にする。できなくても読めた物は使う
        std::filesystem::last_write_time(path, std::filesystem::file_time_type::clock::now(), error);
        m_loadedCount.fetch_add(1, std::memory_order_relaxed);
        AddMilliseconds(m_loadMicroseconds, elapsedMilliseconds + ElapsedMilliseconds(start));
        return data;
    }

    void TextureCache::Store(std::uint64_t contentHash, const TextureData& data, bool hasMips, const std::filesystem::path& sourceName) {
        if (!IsEnabled()) {
            return;
        }
        const auto start = std::chrono::steady_clock::now();
        const std::filesystem::path path = m_folder / MakeTextureCacheFileName(contentHash, data.m_colorSpace, hasMips);
        const std::vector<std::uint8_t> bytes = SerializeTextureCache(data, contentHash, hasMips);
        FileWriteError writeError;
        if (!TryWriteFileAtomically(path, std::as_bytes(std::span(bytes)), {}, &writeError)) {
            m_writeFailedCount.fetch_add(1, std::memory_order_relaxed);
            if (!m_hasWarnedWriteFailure.exchange(true)) {
                ENGINE_LOG_WARN(std::format("The texture cache file for {} could not be written ({}): {}. Later failures in this run are not logged.",
                    WideToUtf8(sourceName.generic_wstring()), DescribeFileWriteError(writeError), WideToUtf8(path.native())));
            }
            return;
        }
        m_writtenCount.fetch_add(1, std::memory_order_relaxed);
        AddMilliseconds(m_writeMicroseconds, ElapsedMilliseconds(start));
    }

    void TextureCache::RecordConversion(double milliseconds) {
        m_convertedCount.fetch_add(1, std::memory_order_relaxed);
        AddMilliseconds(m_convertMicroseconds, milliseconds);
    }

    TextureCacheStats TextureCache::GetStats() const {
        TextureCacheStats stats;
        stats.m_isEnabled = IsEnabled();
        stats.m_loadedCount = m_loadedCount.load(std::memory_order_relaxed);
        stats.m_convertedCount = m_convertedCount.load(std::memory_order_relaxed);
        stats.m_writtenCount = m_writtenCount.load(std::memory_order_relaxed);
        stats.m_brokenCount = m_brokenCount.load(std::memory_order_relaxed);
        stats.m_writeFailedCount = m_writeFailedCount.load(std::memory_order_relaxed);
        stats.m_loadMilliseconds = static_cast<double>(m_loadMicroseconds.load(std::memory_order_relaxed)) / 1000.0;
        stats.m_convertMilliseconds = static_cast<double>(m_convertMicroseconds.load(std::memory_order_relaxed)) / 1000.0;
        stats.m_writeMilliseconds = static_cast<double>(m_writeMicroseconds.load(std::memory_order_relaxed)) / 1000.0;
        return stats;
    }

    std::uint32_t TextureCache::TrimFolder(const std::filesystem::path& folder, std::uint64_t limitBytes) {
        struct Entry final {
            std::filesystem::path m_path;
            std::filesystem::file_time_type m_time;
            std::uint64_t m_size = 0;
        };
        std::vector<Entry> entries;
        std::uint64_t total = 0;
        std::error_code error;
        for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
            std::error_code entryError;
            if (it->path().extension() != L".texcache" || !it->is_regular_file(entryError)) {
                continue;
            }
            const std::uint64_t size = it->file_size(entryError);
            const std::filesystem::file_time_type time = it->last_write_time(entryError);
            if (entryError) {
                continue;
            }
            entries.push_back(Entry{ it->path(), time, size });
            total += size;
        }
        if (total <= limitBytes) {
            return 0;
        }
        std::ranges::sort(entries, [](const Entry& a, const Entry& b) { return a.m_time < b.m_time; });
        std::uint32_t removed = 0;
        for (const Entry& entry : entries) {
            if (total <= limitBytes) {
                break;
            }
            std::error_code removeError;
            if (std::filesystem::remove(entry.m_path, removeError)) {
                total -= entry.m_size;
                ++removed;
            }
        }
        return removed;
    }

    void TextureCache::AddMilliseconds(std::atomic<std::uint64_t>& total, double milliseconds) {
        if (milliseconds > 0.0) {
            total.fetch_add(static_cast<std::uint64_t>(milliseconds * 1000.0 + 0.5), std::memory_order_relaxed);
        }
    }
} // namespace Engine
