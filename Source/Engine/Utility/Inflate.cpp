#include "Engine/Utility/Inflate.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace Engine {
    namespace {
        /// @brief ハフマン符号の長さの上限（ビット。RFC 1951）。
        constexpr std::uint32_t kMaxCodeLength = 15;

        /// @brief リテラルと長さの記号の数（0〜255 がリテラル、256 が塊の終わり、257〜285 が長さ。286 と 287 は固定の表にだけ並び、使えない）。
        constexpr std::uint32_t kLiteralSymbolCount = 288;

        /// @brief 動的の塊が書ける、リテラルと長さの記号の数の上限と、距離の記号の数の上限。
        constexpr std::uint32_t kMaxDynamicLiteralCount = 286;
        constexpr std::uint32_t kMaxDynamicDistanceCount = 30;

        /// @brief 固定の表の距離の記号の数（30 と 31 は表にだけ並び、使えない）。
        constexpr std::uint32_t kFixedDistanceSymbolCount = 32;

        /// @brief 符号の長さの符号の記号の数（0〜15 は長さそのもの、16〜18 は繰り返し）。
        constexpr std::uint32_t kCodeLengthSymbolCount = 19;

        /// @brief 塊の終わりの記号と、最初の長さの記号。
        constexpr std::uint32_t kEndOfBlockSymbol = 256;
        constexpr std::uint32_t kFirstLengthSymbol = 257;

        /// @brief 長さの記号（257〜285）と距離の記号（0〜29）の数。
        constexpr std::uint32_t kLengthSymbolCount = 29;
        constexpr std::uint32_t kDistanceSymbolCount = 30;

        /// @brief どの符号にも当たらなかったとき（か、列が終わったとき）に HuffmanTable::Decode が返す値。
        constexpr std::uint32_t kInvalidSymbol = 0xFFFFFFFFu;

        // 長さの記号 257〜285 の、基本の長さと追加のビットの数（RFC 1951 の 3.2.5 の表）
        constexpr std::array<std::uint16_t, kLengthSymbolCount> kLengthBases = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
        constexpr std::array<std::uint8_t, kLengthSymbolCount> kLengthExtraBits = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };

        // 距離の記号 0〜29 の、基本の距離と追加のビットの数（RFC 1951 の 3.2.5 の表）
        constexpr std::array<std::uint16_t, kDistanceSymbolCount> kDistanceBases = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
        constexpr std::array<std::uint8_t, kDistanceSymbolCount> kDistanceExtraBits = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

        // 動的の塊で、符号の長さの符号の長さが並ぶ順（RFC 1951 の 3.2.7）
        constexpr std::array<std::uint8_t, kCodeLengthSymbolCount> kCodeLengthOrder = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };

        /// @brief 詰めた 1 バイトから出せるバイトの数の上限（いちばん縮む形は、長さ 258 の写しが 2 ビット = 1 バイトあたり 1,032 バイト）。
        constexpr std::size_t kMaxExpansionRatio = 1032;

        /// @brief Adler-32 の法と、法を取らずに足せるバイトの数（32 ビットに収まる上限。RFC 1950）。
        constexpr std::uint32_t kAdlerModulus = 65521;
        constexpr std::size_t kAdlerChunkSize = 5552;

        /// @brief 列を、下の位のビットから読む（RFC 1951 のビットの並び）。終わりを越えて読もうとしたら、失敗の印を立てて 0 を返す。
        class BitReader final {
        public:
            explicit BitReader(std::span<const std::uint8_t> bytes) : m_bytes(bytes) {}

            /// @brief count ビット（0〜16）を読む（先に読んだビットが下の位）。
            [[nodiscard]] std::uint32_t Read(std::uint32_t count) {
                // 足りる分だけバイトを足すので、読んだ後に残るビットは 8 より少ない（AlignToByte は、その残りを捨てればよい）
                while (m_bitCount < count) {
                    if (m_position >= m_bytes.size()) {
                        m_hasFailed = true;
                        return 0;
                    }
                    m_bits |= static_cast<std::uint32_t>(m_bytes[m_position]) << m_bitCount;
                    ++m_position;
                    m_bitCount += 8;
                }
                const std::uint32_t value = m_bits & ((1u << count) - 1u);
                m_bits >>= count;
                m_bitCount -= count;
                return value;
            }

            /// @brief 次のバイトの境目まで、読みかけのビットを捨てる。
            void AlignToByte() {
                m_bits = 0;
                m_bitCount = 0;
            }

            /// @brief バイトの境目にいるときに、count バイトの範囲を取る（読みかけのビットが残っているか、足りなければ、失敗の印を立てて空を返す）。
            [[nodiscard]] std::span<const std::uint8_t> ReadBytes(std::size_t count) {
                if (m_bitCount != 0 || count > m_bytes.size() - m_position) {
                    m_hasFailed = true;
                    return {};
                }
                const std::span<const std::uint8_t> range = m_bytes.subspan(m_position, count);
                m_position += count;
                return range;
            }

            /// @brief 終わりを越えて読もうとしたか。
            [[nodiscard]] bool HasFailed() const { return m_hasFailed; }

        private:
            std::span<const std::uint8_t> m_bytes;
            std::size_t m_position = 0;   ///< 次に読むバイト
            std::uint32_t m_bits = 0;     ///< 読みかけのビット（下の位が先）
            std::uint32_t m_bitCount = 0; ///< m_bits に残っているビットの数
            bool m_hasFailed = false;
        };

        /// @brief HuffmanTable::Build の結果。
        enum class HuffmanBuildResult : std::uint8_t {
            Complete,       ///< 長さの組が、ちょうど符号を使い切る
            Incomplete,     ///< 符号が余る（記号が 1 つ以下の表だけ使ってよい）
            OverSubscribed, ///< 長さの組が、符号の数を超える（使えない）
        };

        /// @brief 正準ハフマン符号の表（記号ごとの符号の長さから作る。RFC 1951 の 3.2.2 の決まりで、長さの短い順、同じ長さの中は記号の番号の順に符号が並ぶ）。
        class HuffmanTable final {
        public:
            /// @brief 符号の長さの列（記号の番号の順。0 は使わない記号）から表を作る。
            /// @param lengths 長さ（0〜15。kLiteralSymbolCount 個まで）
            [[nodiscard]] HuffmanBuildResult Build(std::span<const std::uint8_t> lengths) {
                m_counts.fill(0);
                for (const std::uint8_t length : lengths) {
                    ++m_counts[length];
                }
                m_usedSymbolCount = static_cast<std::uint32_t>(lengths.size()) - m_counts[0];
                m_counts[0] = 0;
                // 長さごとの最初の符号（前の長さの最初の符号 + その数、を 1 ビット伸ばす）と、並べた記号の中の最初の位置。
                // あわせて、符号の残りを数える（1 ビット伸ばすたびに倍になり、その長さの符号の数だけ減る。負なら多すぎ、最後に 0 ならちょうど）
                std::uint32_t code = 0;
                std::uint32_t index = 0;
                std::int32_t remaining = 1;
                for (std::uint32_t length = 1; length <= kMaxCodeLength; ++length) {
                    code = (code + m_counts[length - 1]) << 1;
                    m_firstCodes[length] = code;
                    m_firstIndices[length] = index;
                    index += m_counts[length];
                    remaining = remaining * 2 - static_cast<std::int32_t>(m_counts[length]);
                    if (remaining < 0) {
                        return HuffmanBuildResult::OverSubscribed;
                    }
                }
                // 記号を (長さ, 記号の番号) の順に並べる
                std::array<std::uint32_t, kMaxCodeLength + 1> next = m_firstIndices;
                for (std::size_t symbol = 0; symbol < lengths.size(); ++symbol) {
                    const std::uint8_t length = lengths[symbol];
                    if (length != 0) {
                        m_symbols[next[length]] = static_cast<std::uint16_t>(symbol);
                        ++next[length];
                    }
                }
                return remaining == 0 ? HuffmanBuildResult::Complete : HuffmanBuildResult::Incomplete;
            }

            /// @brief 使う記号の符号の長さが、全部 1 ビットか（符号が余る表を使ってよい形。使う記号の無い表と、1 ビットの符号が 1 つだけの表が当たる）。
            [[nodiscard]] bool HasOnlyOneBitCodes() const { return m_usedSymbolCount == m_counts[1]; }

            /// @brief 1 つの記号を読む。符号は上の位のビットから並ぶので、1 ビットずつ足して、その長さの符号の範囲に入るかを見る。
            /// @return 記号（どの符号にも当たらないか、列が終われば kInvalidSymbol）
            [[nodiscard]] std::uint32_t Decode(BitReader& reader) const {
                std::uint32_t code = 0;
                for (std::uint32_t length = 1; length <= kMaxCodeLength; ++length) {
                    code = (code << 1) | reader.Read(1);
                    if (reader.HasFailed()) {
                        return kInvalidSymbol;
                    }
                    // ここまで当たらなかった符号は、その長さの最初の符号より小さくならない（短い符号の後ろに並ぶ）ので、引き算は負にならない
                    const std::uint32_t offset = code - m_firstCodes[length];
                    if (offset < m_counts[length]) {
                        return m_symbols[m_firstIndices[length] + offset];
                    }
                }
                return kInvalidSymbol;
            }

        private:
            std::array<std::uint32_t, kMaxCodeLength + 1> m_counts{};       ///< 長さごとの符号の数（[0] は使わない）
            std::array<std::uint32_t, kMaxCodeLength + 1> m_firstCodes{};   ///< 長さごとの最初の符号
            std::array<std::uint32_t, kMaxCodeLength + 1> m_firstIndices{}; ///< 長さごとの、m_symbols の中の最初の位置
            std::array<std::uint16_t, kLiteralSymbolCount> m_symbols{};     ///< (長さ, 記号の番号) の順に並べた記号
            std::uint32_t m_usedSymbolCount = 0;                            ///< 使う記号（長さが 0 でない記号）の数
        };

        /// @brief 解いたバイトを、決まった大きさの列に前から書く（大きさを超えて書こうとしたら断る）。
        class OutputWriter final {
        public:
            explicit OutputWriter(std::vector<std::uint8_t>& bytes) : m_bytes(bytes) {}

            [[nodiscard]] std::size_t GetWrittenSize() const { return m_written; }
            [[nodiscard]] std::size_t GetRemainingSize() const { return m_bytes.size() - m_written; }

            /// @brief 1 バイト書く（空きは呼ぶ側が確かめてある）。
            void Put(std::uint8_t value) {
                m_bytes[m_written] = value;
                ++m_written;
            }

            /// @brief 範囲をそのまま書く（空きは呼ぶ側が確かめてある）。
            void PutBytes(std::span<const std::uint8_t> bytes) {
                if (!bytes.empty()) {
                    std::memcpy(m_bytes.data() + m_written, bytes.data(), bytes.size());
                    m_written += bytes.size();
                }
            }

            /// @brief distance バイト前から length バイトを写す（範囲は呼ぶ側が確かめてある）。写す元と先が重なる（距離が長さより小さい）ことがあるので、
            ///        前から 1 バイトずつ写す（書いたばかりのバイトを、続けて読む決まり）。
            void CopyFromBack(std::size_t distance, std::size_t length) {
                std::size_t from = m_written - distance;
                for (std::size_t i = 0; i < length; ++i) {
                    m_bytes[m_written] = m_bytes[from];
                    ++m_written;
                    ++from;
                }
            }

        private:
            std::vector<std::uint8_t>& m_bytes;
            std::size_t m_written = 0;
        };

        /// @brief 圧縮なしの塊を解く。
        /// @return 失敗の理由（成功なら nullptr）
        [[nodiscard]] const char* InflateStoredBlock(BitReader& reader, OutputWriter& out) {
            reader.AlignToByte();
            const std::uint32_t length = reader.Read(16);
            const std::uint32_t lengthCheck = reader.Read(16);
            if (reader.HasFailed()) {
                return "the stream ends inside a block";
            }
            if ((length ^ 0xFFFFu) != lengthCheck) {
                return "a stored block has a wrong length check";
            }
            if (length > out.GetRemainingSize()) {
                return "the output is longer than expected";
            }
            const std::span<const std::uint8_t> bytes = reader.ReadBytes(length);
            if (reader.HasFailed()) {
                return "the stream ends inside a block";
            }
            out.PutBytes(bytes);
            return nullptr;
        }

        /// @brief ハフマン符号の塊の中身（リテラルと、長さと距離の組）を、塊の終わりの記号まで解く。
        /// @param distanceLimit 使える距離の記号の数（これ以上の記号は誤り）
        /// @return 失敗の理由（成功なら nullptr）
        [[nodiscard]] const char* InflateCodes(BitReader& reader, const HuffmanTable& literalTable, const HuffmanTable& distanceTable, std::uint32_t distanceLimit, OutputWriter& out) {
            for (;;) {
                const std::uint32_t symbol = literalTable.Decode(reader);
                if (symbol == kInvalidSymbol) {
                    return reader.HasFailed() ? "the stream ends inside a block" : "a block has an invalid literal or length code";
                }
                if (symbol < kEndOfBlockSymbol) {
                    if (out.GetRemainingSize() == 0) {
                        return "the output is longer than expected";
                    }
                    out.Put(static_cast<std::uint8_t>(symbol));
                    continue;
                }
                if (symbol == kEndOfBlockSymbol) {
                    return nullptr;
                }
                const std::uint32_t lengthIndex = symbol - kFirstLengthSymbol;
                if (lengthIndex >= kLengthSymbolCount) {
                    return "a block has an invalid literal or length code";
                }
                const std::uint32_t length = kLengthBases[lengthIndex] + reader.Read(kLengthExtraBits[lengthIndex]);
                const std::uint32_t distanceSymbol = distanceTable.Decode(reader);
                if (distanceSymbol == kInvalidSymbol || distanceSymbol >= distanceLimit || distanceSymbol >= kDistanceSymbolCount) {
                    return reader.HasFailed() ? "the stream ends inside a block" : "a block has an invalid distance code";
                }
                const std::uint32_t distance = kDistanceBases[distanceSymbol] + reader.Read(kDistanceExtraBits[distanceSymbol]);
                if (reader.HasFailed()) {
                    return "the stream ends inside a block";
                }
                if (distance > out.GetWrittenSize()) {
                    return "a distance points before the start of the output";
                }
                if (length > out.GetRemainingSize()) {
                    return "the output is longer than expected";
                }
                out.CopyFromBack(distance, length);
            }
        }

        /// @brief 固定のハフマン符号の表（1 回の InflateZlib の中で、最初の固定の塊のときに 1 回だけ作る。塊ごとに作り直すと、中身の無い固定の塊
        ///        （10 ビット）を並べた列で、ふつうの列の約 100 倍の時間がかかった。単位 ① のレビューの C3）。
        struct FixedTables final {
            HuffmanTable m_literal;
            HuffmanTable m_distance;
            bool m_isBuilt = false;
        };

        /// @brief 固定のハフマン符号の塊を解く（リテラルと長さは 0〜143 が 8 ビット、144〜255 が 9 ビット、256〜279 が 7 ビット、280〜287 が 8 ビット。距離は 5 ビット）。
        [[nodiscard]] const char* InflateFixedBlock(BitReader& reader, FixedTables& tables, OutputWriter& out) {
            if (!tables.m_isBuilt) {
                std::array<std::uint8_t, kLiteralSymbolCount> literalLengths{};
                std::fill(literalLengths.begin(), literalLengths.begin() + 144, std::uint8_t{ 8 });
                std::fill(literalLengths.begin() + 144, literalLengths.begin() + 256, std::uint8_t{ 9 });
                std::fill(literalLengths.begin() + 256, literalLengths.begin() + 280, std::uint8_t{ 7 });
                std::fill(literalLengths.begin() + 280, literalLengths.end(), std::uint8_t{ 8 });
                std::array<std::uint8_t, kFixedDistanceSymbolCount> distanceLengths{};
                distanceLengths.fill(5);
                // 固定の表は、どちらもちょうど符号を使い切る（結果は見なくてよいが、[[nodiscard]] なので受ける）
                const HuffmanBuildResult literalResult = tables.m_literal.Build(literalLengths);
                const HuffmanBuildResult distanceResult = tables.m_distance.Build(distanceLengths);
                if (literalResult != HuffmanBuildResult::Complete || distanceResult != HuffmanBuildResult::Complete) {
                    return "the fixed code tables are wrong";
                }
                tables.m_isBuilt = true;
            }
            return InflateCodes(reader, tables.m_literal, tables.m_distance, kDistanceSymbolCount, out);
        }

        /// @brief 動的のハフマン符号の塊を解く（塊の頭に、符号の長さが、符号の長さの符号で書いてある）。
        [[nodiscard]] const char* InflateDynamicBlock(BitReader& reader, OutputWriter& out) {
            const std::uint32_t literalCount = reader.Read(5) + 257;
            const std::uint32_t distanceCount = reader.Read(5) + 1;
            const std::uint32_t codeLengthCount = reader.Read(4) + 4;
            if (reader.HasFailed()) {
                return "the stream ends inside a block";
            }
            if (literalCount > kMaxDynamicLiteralCount || distanceCount > kMaxDynamicDistanceCount) {
                return "a dynamic block has too many length or distance codes";
            }
            std::array<std::uint8_t, kCodeLengthSymbolCount> codeLengthLengths{};
            for (std::uint32_t i = 0; i < codeLengthCount; ++i) {
                codeLengthLengths[kCodeLengthOrder[i]] = static_cast<std::uint8_t>(reader.Read(3));
            }
            if (reader.HasFailed()) {
                return "the stream ends inside a block";
            }
            HuffmanTable codeLengthTable;
            if (codeLengthTable.Build(codeLengthLengths) != HuffmanBuildResult::Complete) {
                return "a dynamic block has an invalid set of code length codes";
            }
            // リテラルと長さの符号の長さと、距離の符号の長さを、続けて読む（繰り返しは 2 つの表の境目をまたいでよい）
            std::array<std::uint8_t, kMaxDynamicLiteralCount + kMaxDynamicDistanceCount> lengths{};
            const std::uint32_t totalCount = literalCount + distanceCount;
            std::uint32_t index = 0;
            while (index < totalCount) {
                const std::uint32_t symbol = codeLengthTable.Decode(reader);
                if (symbol == kInvalidSymbol) {
                    return reader.HasFailed() ? "the stream ends inside a block" : "a dynamic block has an invalid code length code";
                }
                if (symbol < 16) {
                    lengths[index] = static_cast<std::uint8_t>(symbol);
                    ++index;
                    continue;
                }
                // 16: 前の長さを 3〜6 回、17: 0 を 3〜10 回、18: 0 を 11〜138 回
                std::uint8_t repeatedLength = 0;
                std::uint32_t repeatCount = 0;
                if (symbol == 16) {
                    if (index == 0) {
                        return "a dynamic block repeats a code length before the first one";
                    }
                    repeatedLength = lengths[index - 1];
                    repeatCount = 3 + reader.Read(2);
                }
                else if (symbol == 17) {
                    repeatCount = 3 + reader.Read(3);
                }
                else {
                    repeatCount = 11 + reader.Read(7);
                }
                if (reader.HasFailed()) {
                    return "the stream ends inside a block";
                }
                if (repeatCount > totalCount - index) {
                    return "a dynamic block repeats code lengths past the end of the tables";
                }
                for (std::uint32_t i = 0; i < repeatCount; ++i) {
                    lengths[index] = repeatedLength;
                    ++index;
                }
            }
            if (lengths[kEndOfBlockSymbol] == 0) {
                return "a dynamic block has no end-of-block code";
            }
            // 符号が余る表は、使う符号が 1 ビットの 1 つだけか、1 つも無いときだけ使ってよい（距離を 1 つしか使わない塊と、距離を使わない塊）
            HuffmanTable literalTable;
            const HuffmanBuildResult literalResult = literalTable.Build(std::span<const std::uint8_t>(lengths).first(literalCount));
            if (literalResult == HuffmanBuildResult::OverSubscribed || (literalResult == HuffmanBuildResult::Incomplete && !literalTable.HasOnlyOneBitCodes())) {
                return "a dynamic block has an invalid set of literal and length codes";
            }
            HuffmanTable distanceTable;
            const HuffmanBuildResult distanceResult = distanceTable.Build(std::span<const std::uint8_t>(lengths).subspan(literalCount, distanceCount));
            if (distanceResult == HuffmanBuildResult::OverSubscribed || (distanceResult == HuffmanBuildResult::Incomplete && !distanceTable.HasOnlyOneBitCodes())) {
                return "a dynamic block has an invalid set of distance codes";
            }
            return InflateCodes(reader, literalTable, distanceTable, distanceCount, out);
        }

        /// @brief Adler-32（RFC 1950）。
        [[nodiscard]] std::uint32_t ComputeAdler32(std::span<const std::uint8_t> bytes) {
            std::uint32_t low = 1;
            std::uint32_t high = 0;
            std::size_t position = 0;
            while (position < bytes.size()) {
                // 法を取らずに足せる数だけ足してから、法を取る
                const std::size_t end = position + std::min(kAdlerChunkSize, bytes.size() - position);
                for (; position < end; ++position) {
                    low += bytes[position];
                    high += low;
                }
                low %= kAdlerModulus;
                high %= kAdlerModulus;
            }
            return (high << 16) | low;
        }

        /// @brief 失敗の結果を作る。
        [[nodiscard]] InflateResult MakeFailure(const char* reason) {
            InflateResult result;
            result.m_error = reason;
            return result;
        }
    } // namespace

    InflateResult InflateZlib(std::span<const std::uint8_t> compressed, std::size_t expectedSize) {
        // 頭（RFC 1950）: CMF（下 4 ビットが方式 8 = deflate、上 4 ビットが窓の大きさ）と FLG（2 バイトを 16 ビットの数と見て 31 の倍数。bit5 は辞書つき）
        if (compressed.size() < 2) {
            return MakeFailure("the zlib stream is shorter than its header");
        }
        const std::uint32_t method = compressed[0];
        const std::uint32_t flags = compressed[1];
        if ((method & 0x0Fu) != 8 || (method >> 4) > 7) {
            return MakeFailure("the zlib header is not deflate with a window of up to 32K");
        }
        if (((method << 8) | flags) % 31 != 0) {
            return MakeFailure("the zlib header check fails");
        }
        if ((flags & 0x20u) != 0) {
            return MakeFailure("the zlib stream needs a preset dictionary");
        }

        // 壊れた数で大きく確保しない: 列の長さから出せる上限を超える大きさは、確保する前に断る
        if (expectedSize / kMaxExpansionRatio > compressed.size()) {
            return MakeFailure("the expected size is larger than the stream can produce");
        }

        InflateResult result;
        result.m_bytes.resize(expectedSize);
        OutputWriter out(result.m_bytes);
        BitReader reader(compressed.subspan(2));
        FixedTables fixedTables;
        for (;;) {
            const std::uint32_t isFinal = reader.Read(1);
            const std::uint32_t type = reader.Read(2);
            if (reader.HasFailed()) {
                return MakeFailure("the stream ends before the last block");
            }
            const char* error = nullptr;
            if (type == 0) {
                error = InflateStoredBlock(reader, out);
            }
            else if (type == 1) {
                error = InflateFixedBlock(reader, fixedTables, out);
            }
            else if (type == 2) {
                error = InflateDynamicBlock(reader, out);
            }
            else {
                error = "a block has a reserved type";
            }
            if (error != nullptr) {
                return MakeFailure(error);
            }
            if (isFinal != 0) {
                break;
            }
        }
        if (out.GetWrittenSize() != expectedSize) {
            return MakeFailure("the output is shorter than expected");
        }
        // 終わり（RFC 1950）: バイトの境目から、解いたバイトの Adler-32（上の位のバイトが先）
        reader.AlignToByte();
        const std::span<const std::uint8_t> check = reader.ReadBytes(4);
        if (reader.HasFailed()) {
            return MakeFailure("the stream ends before the Adler-32 check");
        }
        const std::uint32_t expectedCheck =
            (static_cast<std::uint32_t>(check[0]) << 24) | (static_cast<std::uint32_t>(check[1]) << 16) | (static_cast<std::uint32_t>(check[2]) << 8) | static_cast<std::uint32_t>(check[3]);
        if (ComputeAdler32(result.m_bytes) != expectedCheck) {
            return MakeFailure("the Adler-32 check fails");
        }
        return result;
    }
} // namespace Engine
