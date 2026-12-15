#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

// 体積の火のレイマーチの、歩きの始めをずらす青いノイズの表（2026-12-10。歩数を減らしても縞が見えにくいように）。D3D12 に触れないので、Tests12 が直に試す。
// 作り方: 空の表から、いちばん空いた所（まわりの点のガウスの重みの和がいちばん小さい所）へ 1 点ずつ置き、置いた順を値にする（void-and-cluster の「空き」の段だけ。
// 表の端は反対の端へつながる）。同じ大きさなら、いつも同じ表になる。

namespace Engine {
    /// @brief 青いノイズの表の 1 辺（画素。シェーダーは画素の位置をこの大きさで折り返して引く）。
    inline constexpr std::uint32_t kFireVolumeBlueNoiseSize = 64;

    /// @brief 青いノイズの表を作る（kFireVolumeBlueNoiseSize の 2 乗の値。行ごとに並ぶ。値は 0〜1 の間で、どれも違う（(置いた順 + 0.5) / 数））。
    [[nodiscard]] inline std::vector<float> MakeFireVolumeBlueNoise() {
        constexpr int kSize = static_cast<int>(kFireVolumeBlueNoiseSize);
        constexpr int kCount = kSize * kSize;
        constexpr int kRadius = 6;       // 重みを足す範囲（ガウスの σ = 1.5 の 4 倍）
        constexpr float kSigma = 1.5f;
        // 重みの表（中心からのずれごと）
        std::array<float, (2 * kRadius + 1) * (2 * kRadius + 1)> kernel{};
        for (int dy = -kRadius; dy <= kRadius; ++dy) {
            for (int dx = -kRadius; dx <= kRadius; ++dx) {
                kernel[static_cast<std::size_t>((dy + kRadius) * (2 * kRadius + 1) + (dx + kRadius))] =
                    std::exp(-static_cast<float>(dx * dx + dy * dy) / (2.0f * kSigma * kSigma));
            }
        }
        std::vector<float> energy(static_cast<std::size_t>(kCount), 0.0f);
        std::vector<int> rank(static_cast<std::size_t>(kCount), -1);
        for (int order = 0; order < kCount; ++order) {
            // いちばん空いた所（同じ重みなら、表の頭に近い所）
            int best = -1;
            float bestEnergy = std::numeric_limits<float>::max();
            for (int index = 0; index < kCount; ++index) {
                if (rank[static_cast<std::size_t>(index)] < 0 && energy[static_cast<std::size_t>(index)] < bestEnergy) {
                    bestEnergy = energy[static_cast<std::size_t>(index)];
                    best = index;
                }
            }
            rank[static_cast<std::size_t>(best)] = order;
            // 置いた点の重みを、まわりへ足す（端は反対の端へつながる）
            const int x = best % kSize;
            const int y = best / kSize;
            for (int dy = -kRadius; dy <= kRadius; ++dy) {
                const int wy = (y + dy + kSize) % kSize;
                for (int dx = -kRadius; dx <= kRadius; ++dx) {
                    const int wx = (x + dx + kSize) % kSize;
                    energy[static_cast<std::size_t>(wy * kSize + wx)] += kernel[static_cast<std::size_t>((dy + kRadius) * (2 * kRadius + 1) + (dx + kRadius))];
                }
            }
        }
        std::vector<float> values(static_cast<std::size_t>(kCount));
        for (int index = 0; index < kCount; ++index) {
            values[static_cast<std::size_t>(index)] = (static_cast<float>(rank[static_cast<std::size_t>(index)]) + 0.5f) / static_cast<float>(kCount);
        }
        return values;
    }
} // namespace Engine
