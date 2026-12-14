#include "Engine/Graphics/PipelineCacheFile.h"

#include <array>
#include <cstring>
#include <format>

namespace Engine {
    namespace {
        constexpr std::array<std::byte, 8> kMagic = { std::byte{ 'F' }, std::byte{ 'W' }, std::byte{ '1' }, std::byte{ '2' }, std::byte{ 'P' }, std::byte{ 'S' },
            std::byte{ 'O' }, std::byte{ 0 } };

        void WriteUint(std::vector<std::byte>& out, std::uint64_t value, std::size_t size) {
            for (std::size_t index = 0; index < size; ++index) {
                out.push_back(static_cast<std::byte>((value >> (index * 8)) & 0xFFu));
            }
        }

        std::uint64_t ReadUint(std::span<const std::byte> bytes, std::size_t offset, std::size_t size) {
            std::uint64_t value = 0;
            for (std::size_t index = 0; index < size; ++index) {
                value |= static_cast<std::uint64_t>(bytes[offset + index]) << (index * 8);
            }
            return value;
        }

        /// @brief CRC-32 の表（反転の多項式 0xEDB88320）。
        constexpr std::array<std::uint32_t, 256> MakeCrcTable() {
            std::array<std::uint32_t, 256> table{};
            for (std::uint32_t index = 0; index < 256; ++index) {
                std::uint32_t value = index;
                for (int bit = 0; bit < 8; ++bit) {
                    value = (value & 1u) != 0 ? (0xEDB88320u ^ (value >> 1)) : (value >> 1);
                }
                table[index] = value;
            }
            return table;
        }

        constexpr std::array<std::uint32_t, 256> kCrcTable = MakeCrcTable();
    } // namespace

    void Fnv1a64::Add(std::span<const std::byte> bytes) {
        for (const std::byte value : bytes) {
            m_value ^= static_cast<std::uint64_t>(value);
            m_value *= 1099511628211ull;
        }
    }

    void Fnv1a64::AddValue(std::uint64_t value) {
        std::array<std::byte, 8> bytes{};
        for (std::size_t index = 0; index < bytes.size(); ++index) {
            bytes[index] = static_cast<std::byte>((value >> (index * 8)) & 0xFFu);
        }
        Add(bytes);
    }

    void Fnv1a64::AddText(std::string_view text) {
        AddValue(text.size());
        Add(std::as_bytes(std::span<const char>(text.data(), text.size())));
    }

    std::uint32_t ComputeCrc32(std::span<const std::byte> bytes) {
        std::uint32_t crc = 0xFFFFFFFFu;
        for (const std::byte value : bytes) {
            crc = kCrcTable[(crc ^ static_cast<std::uint32_t>(value)) & 0xFFu] ^ (crc >> 8);
        }
        return crc ^ 0xFFFFFFFFu;
    }

    std::wstring MakePipelineCacheName(wchar_t kind, std::uint64_t hash) { return std::format(L"{}-{:016x}", kind, hash); }

    std::string_view GetPipelineCacheFileStatusName(PipelineCacheFileStatus status) {
        switch (status) {
        case PipelineCacheFileStatus::Ok:
            return "ok";
        case PipelineCacheFileStatus::TooSmall:
            return "too small";
        case PipelineCacheFileStatus::BadMagic:
            return "not a pipeline cache";
        case PipelineCacheFileStatus::BadVersion:
            return "old format version";
        case PipelineCacheFileStatus::IdentityMismatch:
            return "made for another GPU, driver or root signature";
        case PipelineCacheFileStatus::BadLength:
            return "truncated";
        case PipelineCacheFileStatus::BadCrc:
            return "corrupted (CRC mismatch)";
        }
        return "unknown";
    }

    std::vector<std::byte> BuildPipelineCacheFile(const PipelineCacheIdentity& identity, std::span<const std::byte> blob) {
        std::vector<std::byte> out;
        out.reserve(kPipelineCacheHeaderSize + blob.size());
        out.insert(out.end(), kMagic.begin(), kMagic.end());
        WriteUint(out, kPipelineCacheFileVersion, 4);
        WriteUint(out, 0, 4);
        WriteUint(out, identity.m_vendorId, 4);
        WriteUint(out, identity.m_deviceId, 4);
        WriteUint(out, identity.m_driverHash, 8);
        WriteUint(out, identity.m_rootSignatureHash, 8);
        WriteUint(out, blob.size(), 8);
        WriteUint(out, ComputeCrc32(blob), 4);
        WriteUint(out, 0, 4);
        out.insert(out.end(), blob.begin(), blob.end());
        return out;
    }

    PipelineCacheFileView TryReadPipelineCacheFile(std::span<const std::byte> bytes, const PipelineCacheIdentity& expected) {
        PipelineCacheFileView view;
        if (bytes.size() < kPipelineCacheHeaderSize) {
            view.m_status = PipelineCacheFileStatus::TooSmall;
            return view;
        }
        if (std::memcmp(bytes.data(), kMagic.data(), kMagic.size()) != 0) {
            view.m_status = PipelineCacheFileStatus::BadMagic;
            return view;
        }
        if (ReadUint(bytes, 8, 4) != kPipelineCacheFileVersion) {
            view.m_status = PipelineCacheFileStatus::BadVersion;
            return view;
        }
        PipelineCacheIdentity identity;
        identity.m_vendorId = static_cast<std::uint32_t>(ReadUint(bytes, 16, 4));
        identity.m_deviceId = static_cast<std::uint32_t>(ReadUint(bytes, 20, 4));
        identity.m_driverHash = ReadUint(bytes, 24, 8);
        identity.m_rootSignatureHash = ReadUint(bytes, 32, 8);
        if (!(identity == expected)) {
            view.m_status = PipelineCacheFileStatus::IdentityMismatch;
            return view;
        }
        const std::uint64_t blobSize = ReadUint(bytes, 40, 8);
        if (blobSize != bytes.size() - kPipelineCacheHeaderSize) {
            view.m_status = PipelineCacheFileStatus::BadLength;
            return view;
        }
        const std::span<const std::byte> blob = bytes.subspan(kPipelineCacheHeaderSize);
        if (ComputeCrc32(blob) != static_cast<std::uint32_t>(ReadUint(bytes, 48, 4))) {
            view.m_status = PipelineCacheFileStatus::BadCrc;
            return view;
        }
        view.m_status = PipelineCacheFileStatus::Ok;
        view.m_blob = blob;
        return view;
    }
} // namespace Engine
