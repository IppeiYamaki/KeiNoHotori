#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace Engine {
    /// @brief InflateZlib の結果。
    struct InflateResult final {
        std::vector<std::uint8_t> m_bytes; ///< 解いたバイト（失敗なら空）
        std::string m_error;               ///< 失敗の理由（英語。成功なら空。呼ぶ側が、どのファイルのどこかと一緒に Error に出す）

        /// @brief 解けたか。
        [[nodiscard]] bool IsOk() const { return m_error.empty(); }
    };

    /// @brief zlib の形（RFC 1950 の 2 バイトの頭 + RFC 1951 の DEFLATE の列 + Adler-32）で詰めたバイトを解く（9 の段の 9m5。バイナリの FBX の配列を読むのに使う）。
    /// @param compressed   zlib の形の列
    /// @param expectedSize 解いた後のバイトの数（呼ぶ側が、詰める前の大きさを知っている。FBX の配列は、数 × 要素の大きさ）
    /// @return 解いたバイト（expectedSize バイト）。失敗（頭の誤り、辞書つき、知らない塊の種類、符号の表の誤り、列の途中で終わる、戻る距離が頭より前、
    ///         解いた大きさが expectedSize と違う、Adler-32 が合わない、expectedSize が列の長さの 1,032 倍を超える（確保の前に断る））なら、理由を m_error に入れて、m_bytes は空
    /// @note  CPU の仕事だけで、ログを出さない（どのスレッドから呼んでもよい。FW12-THR-001）。確保するのは expectedSize バイトだけ（壊れた列で大きく確保しない。
    ///        expectedSize を超えて書こうとしたら、そこで失敗にする）。ハフマン符号は 1 ビットずつ読む簡単な形（FBX の配列の大きさなら足りる）。
    [[nodiscard]] InflateResult InflateZlib(std::span<const std::uint8_t> compressed, std::size_t expectedSize);
} // namespace Engine
