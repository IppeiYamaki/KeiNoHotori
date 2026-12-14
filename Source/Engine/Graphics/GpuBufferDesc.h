#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// GpuBuffer の形（D3D12 のヘッダを読まない部分。9e4）。Game の計算の口（GpuCompute.h）と、それを include する Game のヘッダと Tests12 のファイルに、
// Windows と D3D12 のヘッダ（とその #define）を持ち込まないために、GpuBuffer.h から分けた（枡の番号を取る Game の .cpp は GpuBuffer.h を読む。
// .cpp への間接の include は FW12-ARC-002 が許す）。

namespace Engine {
    /// @brief GpuBuffer の形（9e4）。
    enum class GpuBufferKind : std::uint8_t {
        Structured, ///< 構造化バッファ（HLSL の StructuredBuffer<T> / RWStructuredBuffer<T>。要素の大きさは T の大きさ）
        Raw,        ///< 生のバッファ（HLSL の ByteAddressBuffer / RWByteAddressBuffer。4 バイトの並び。数や ExecuteIndirect の引数にも使う）
    };

    /// @brief GpuBuffer::Create に渡す形（9e4）。
    struct GpuBufferDesc {
        GpuBufferKind m_kind = GpuBufferKind::Structured;
        std::uint32_t m_elementSize = 4;    ///< 要素のバイト数（構造化: 4 の倍数で 4〜kMaxGpuBufferStructureSize。生: 4）
        std::uint32_t m_elementCount = 0;   ///< 要素の数（1 以上。全体は kMaxGpuBufferBytes まで）
        bool m_isUnorderedAccess = false;   ///< 計算シェーダーで書くか（資源に ALLOW_UNORDERED_ACCESS を付け、UAV の枡も取る）
        std::wstring m_name = L"GpuBuffer"; ///< 資源の名前（SetName。PIX と DRED で見える）
    };

    /// @brief GpuBuffer の大きさの上限（256 MiB。上げるときは、使う所の数を測ってから）。
    inline constexpr std::uint64_t kMaxGpuBufferBytes = 256ull * 1024ull * 1024ull;

    /// @brief 構造化バッファの要素の大きさの上限（D3D12 の StructureByteStride の上限 2048 バイト）。
    inline constexpr std::uint32_t kMaxGpuBufferStructureSize = 2048;

    /// @brief desc と初めの中身の大きさが使えるかを確かめる（GpuBuffer::Create が呼ぶ。D3D12 に触れない。Tests12 の組 gpu-buffer）。
    /// @param desc            形
    /// @param initialDataSize 初めの中身のバイト数（0 なら中身なし。0 でなければ、全体の大きさと同じでなければならない）
    /// @return 使えなければ理由（英語。Error の文に入れる）。使えれば空
    [[nodiscard]] std::string ValidateGpuBufferDesc(const GpuBufferDesc& desc, std::size_t initialDataSize);
} // namespace Engine
