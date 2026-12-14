#pragma once

#include <cstdint>

// 読み戻しの札と結果（D3D12 のヘッダを読まない部分。9e4）。Game の計算の口（GpuCompute.h）に、Windows と D3D12 のヘッダを持ち込まないために、GpuReadback.h から分けた。

namespace Engine {
    /// @brief GpuReadback::RecordCopy が返す札（0 は札なし）。
    struct GpuReadbackTicket {
        std::uint64_t m_id = 0;

        /// @brief 札を受け取れたか（RecordCopy が失敗すると札なし）。
        [[nodiscard]] bool IsValid() const { return m_id != 0; }
    };

    /// @brief GpuReadback::Poll（と GpuCompute::PollReadback）の結果。
    enum class GpuReadbackStatus : std::uint8_t {
        Pending, ///< まだ GPU が写し終えていない（次のフレームでまた読む）
        Ready,   ///< 読めた（出力に書いた。札はもう使えない）
        Lost,    ///< 読めない（知らない札か、もう読んだ札か、記録できなかった札か、デバイスが落ちた。出力は変えない）
    };
} // namespace Engine
