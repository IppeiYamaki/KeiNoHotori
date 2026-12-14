#pragma once

#include <cmath>
#include <cstdint>

namespace Engine {
    /// @brief 手続きの形の乱数（自作。PCG の 32 ビットの形 RXS-M-XS 32/32。9 の段の 9e2n。木の試作 tree_proto.html の Rng と同じ式と数）。
    /// @note  状態 32 ビット、出力 32 ビット。種と列の番号から最初の状態を作り、作る段ごとに別の列を使う（ある段のつまみを変えても、ほかの段の乱数が
    ///        ずれない）。標準ライブラリの分布（std::uniform_real_distribution など）は、実装によって結果が違いうる（C++ の規格が作り方を決めていない）
    ///        ので使わない。同じ種と列なら、どの PC・どのコンパイラーでも同じ整数の列になる（小数への直しも、2^24 で割るだけなので同じ値）。
    ///        決まった値（Tests12 の組 tree が確かめる）: 種 1・列 0 の最初の 4 つは 2203113421, 594548367, 1506139377, 329127059。
    class ProceduralRandom final {
    public:
        /// @brief 状態を 1 つ進める（状態 × 747796405 + 2891336453。2^32 で割った余り）。
        [[nodiscard]] static constexpr std::uint32_t Step(std::uint32_t state) { return state * 747796405u + 2891336453u; }

        /// @brief 状態から出力を作る（RXS-M-XS）。
        [[nodiscard]] static constexpr std::uint32_t Output(std::uint32_t state) {
            const std::uint32_t word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
            return (word >> 22u) ^ word;
        }

        /// @brief 32 ビットの値を混ぜる（PCG の 1 回分。決まった値: hash(0, 1, 2, 2^32 − 1) = 129708002, 2831084092, 2055130248, 3861530882）。
        [[nodiscard]] static constexpr std::uint32_t Hash(std::uint32_t value) { return Output(Step(value)); }

        /// @brief 種と列の番号から、列の最初の状態を作る（hash(hash(種) + 列 × 0x9E3779B9)）。
        [[nodiscard]] static constexpr std::uint32_t MakeStreamState(std::uint32_t seed, std::uint32_t stream) { return Hash(Hash(seed) + stream * 0x9E3779B9u); }

        /// @param seed   種
        /// @param stream 列の番号（作る段ごとに別の番号にする）
        ProceduralRandom(std::uint32_t seed, std::uint32_t stream) : m_state(MakeStreamState(seed, stream)) {}

        /// @brief 次の 32 ビットの整数。
        [[nodiscard]] std::uint32_t NextUint() {
            const std::uint32_t old = m_state;
            m_state = Step(old);
            return Output(old);
        }

        /// @brief 0 以上 1 未満の小数（上の 24 ビットを 2^24 で割る。float でもちょうど表せる値だけになる）。
        [[nodiscard]] double NextUnit() { return static_cast<double>(NextUint() >> 8u) * (1.0 / 16777216.0); }

        /// @brief from 以上 to 未満の小数（from + (to − from) × NextUnit）。
        [[nodiscard]] double NextRange(double from, double to) { return from + (to - from) * NextUnit(); }

        /// @brief −1 以上 1 未満の小数（NextUnit × 2 − 1）。
        [[nodiscard]] double NextSigned() { return NextUnit() * 2.0 - 1.0; }

        /// @brief 0 以上 count 未満の整数（floor(NextUnit × count)）。
        [[nodiscard]] int NextInt(int count) { return static_cast<int>(std::floor(NextUnit() * static_cast<double>(count))); }

    private:
        std::uint32_t m_state = 0;
    };
} // namespace Engine
