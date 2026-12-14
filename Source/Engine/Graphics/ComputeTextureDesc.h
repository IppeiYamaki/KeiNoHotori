#pragma once

#include <cstdint>
#include <string>

// ComputeTexture の形（D3D12 のヘッダを読まない部分。9e2w の a①）。GpuBufferDesc.h と同じく、Tests12 のファイルと、後で Game の口を足すときのヘッダに、
// Windows と D3D12 のヘッダ（とその #define）を持ち込まないために、ComputeTexture.h から分けた。

namespace Engine {
    /// @brief ComputeTexture の次元（9e2w）。
    enum class ComputeTextureDimension : std::uint8_t {
        Texture2D, ///< 2D（HLSL の Texture2D<T> / RWTexture2D<T>。大気の透過と空の見え方の表、雲のノイズ）
        Texture3D, ///< 3D（HLSL の Texture3D<T> / RWTexture3D<T>。大気の霞の表、体積の雲のノイズ）
    };

    /// @brief ComputeTexture の形式（9e2w）。どれも計算シェーダーが UAV で書け、シェーダーが SRV で読める。
    /// @note  UAV のまま読む（typed UAV load）のは、どの GPU でも使える R32Float だけにする（ほかの形式は、書いてから SRV で読む）。
    enum class ComputeTextureFormat : std::uint8_t {
        R8Unorm,           ///< 1 チャンネル 8 ビット（0〜1。雲と体積のノイズ）
        R8G8Unorm,         ///< 2 チャンネル 8 ビット（0〜1）
        R8G8B8A8Unorm,     ///< 4 チャンネル 8 ビット（0〜1）
        R16Float,          ///< 1 チャンネル 16 ビットの浮動小数
        R16G16Float,       ///< 2 チャンネル 16 ビットの浮動小数
        R16G16B16A16Float, ///< 4 チャンネル 16 ビットの浮動小数（大気の表。線形の HDR の値）
        R11G11B10Float,    ///< 3 チャンネルの小さい浮動小数（HDR の色。アルファ無し、負の値無し）
        R32Float,          ///< 1 チャンネル 32 ビットの浮動小数（UAV のまま読める）
    };

    /// @brief ComputeTexture::Create に渡す形（9e2w）。ミップは 1 段だけ。
    struct ComputeTextureDesc {
        ComputeTextureDimension m_dimension = ComputeTextureDimension::Texture2D;
        ComputeTextureFormat m_format = ComputeTextureFormat::R16G16B16A16Float;
        std::uint32_t m_width = 1;                ///< 幅（画素。1 以上）
        std::uint32_t m_height = 1;               ///< 高さ（画素。1 以上）
        std::uint32_t m_depth = 1;                ///< 奥行き（3D の層の数。2D では 1）
        std::wstring m_name = L"ComputeTexture"; ///< 資源の名前（SetName。PIX と DRED で見える）
    };

    /// @brief 2D の一辺の上限（画素）。
    inline constexpr std::uint32_t kMaxComputeTexture2DSize = 8192;
    /// @brief 3D の一辺の上限（画素。D3D12 の上限 2048 より小さくする。上げるときは、使う所の大きさを測ってから）。
    inline constexpr std::uint32_t kMaxComputeTexture3DSize = 512;
    /// @brief 全体の大きさの上限（256 MiB。GpuBuffer と同じ）。
    inline constexpr std::uint64_t kMaxComputeTextureBytes = 256ull * 1024ull * 1024ull;

    /// @brief 1 画素のバイト数（知らない形式は 0）。
    [[nodiscard]] std::uint32_t GetComputeTextureBytesPerTexel(ComputeTextureFormat format);

    /// @brief 全体のバイト数（幅 × 高さ × 奥行き × 1 画素のバイト数。並びの詰め物は数えない目安）。
    [[nodiscard]] std::uint64_t GetComputeTextureByteSize(const ComputeTextureDesc& desc);

    /// @brief desc が使えるかを確かめる（ComputeTexture::Create が呼ぶ。D3D12 に触れない。Tests12 の組 compute-texture）。
    /// @return 使えなければ理由（英語。Error の文に入れる）。使えれば空
    [[nodiscard]] std::string ValidateComputeTextureDesc(const ComputeTextureDesc& desc);
} // namespace Engine
