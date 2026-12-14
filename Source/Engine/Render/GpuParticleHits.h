#pragma once

#include <cstdint>
#include <vector>

#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    /// @brief GPU の粒の土台（GpuParticlePass）の、粒の種類ごとの値の表の番号（GpuParticles.hlsli の GPU_PARTICLE_KIND_* と同じ値）。
    /// @note  種類を足すときは、表の終わりに足す（GpuParticles.hlsli の種類の表と、GpuParticleUpdateCS と GpuParticleVS / PS の分かれ道も同じコミットで直す）。
    ///        R の雨と雪は、ここに種類を足して同じ粒の列に乗る（計画の問 H7 と W4-1 の A）。
    enum class GpuParticleKind : std::uint8_t {
        WaterDrip = 0,   ///< 濡れの仕組みの滴（重力で落ち、場面の深度で面に当たると、当たった点を書いてしぶきに変わる。wt4）
        WaterSplash = 1, ///< 滴が当たった所の小さなしぶき（その場で散って消える。当たらない）。雨が当たった所のしぶきも、この種類
        Rain = 2,        ///< 雨（天気の見た目の w2。WeatherParticlePass が生む。深度に当たるとしぶきに替わる。当たりの列には書かない）
        Snow = 3,        ///< 雪（w2。横に揺れながら落ち、深度に当たると止まって消える）
        Ember = 4,       ///< 火の粉（w5。浮いて揺れながら消える。深度に当てない）
        WaterfallSpray = 5, ///< 滝つぼのしぶき（9e2w の c⑤。WaterfallParticlePass が生む。跳ねて重力で落ち、滝つぼの水面の高さに戻る頃に消える。深度に当てない）
        WaterfallMist = 6,  ///< 滝つぼと川の霧（9e2w の c⑤。大きく薄い板。ゆっくり上って広がり、消える。深度に当てない。R の水しぶきで、柔らかい縁と逆光の前方散乱を足した）
        SprayCloud = 7,     ///< 密なしぶき（R の水しぶき。WaterSprayComponent が生む。柔らかい板を細胞の模様で削って消す。柔らかい縁）
        FoamRing = 8,       ///< 泡の輪（R の水しぶき。水平に寝かせた板が広がって薄れる。柔らかい縁）
    };

    /// @brief 柔らかい縁の種類か（GpuParticlePass が 2 回目の描画で、場面の深度を読んで描く。GpuParticles.hlsli の IsGpuParticleSoftKind と同じ）。
    [[nodiscard]] constexpr bool IsGpuParticleSoftKind(GpuParticleKind kind) {
        return kind == GpuParticleKind::WaterfallMist || kind == GpuParticleKind::SprayCloud || kind == GpuParticleKind::FoamRing;
    }

    /// @brief 粒の列の枠の数（全部の種類の合計。問 W4-4 の A）。生む口は、空きが無ければ生まずに、生めなかった数を数える。
    inline constexpr std::uint32_t kGpuParticleCapacity = 16384; ///< 天気の見た目の w2 で 8,192 から上げた（雨と雪と滴が分け合う。32,768 は内蔵の Intel で雨の強さ 1 の GpuParticlePass が 1.70 ms、16,384 は 1.07 ms）

    /// @brief 粒 1 つのバイト数（GpuParticles.hlsli の struct GpuParticle と同じ。位置 12、残りの秒 4、速さ 12、種類と生まれた時の秒 4）。
    inline constexpr std::uint32_t kGpuParticleStride = 32;

    /// @brief 読み戻す当たりの数の上限（読み戻しの間隔の間に、これを超えた当たりは捨てる）。
    inline constexpr std::uint32_t kGpuParticleMaxHits = 64;

    /// @brief GPU の粒の当たり（面に当たった点）と、生めなかった数の読み戻しの結果を書く入れ物（要求に持たせて、パスと Scene の側が分け合う。火の熱と同じ形）。
    /// @note  GpuParticlePass が、読み戻しが済んだフレームに m_hits へ足し（読み戻しは数フレーム遅れる）、持ち主（濡れの仕組みは WetnessSystem）が読んで空にする。
    ///        どちらも主のスレッドだけで触る。
    struct GpuParticleHitFeedback final {
        std::vector<Vector4> m_hits;          ///< 当たった点（ワールド。xyz）と量（w。種類の表の値）
        std::uint64_t m_emitFailureCount = 0; ///< 空きが無くて生めなかった粒の数（読み戻すたびに足す）
        std::uint64_t m_totalHitCount = 0;    ///< 当たりの数の合計（読み戻すたびに足す。m_hits を空にしても減らない。Debug の窓「濡れ」が出す）
        std::uint32_t m_liveCount = 0;        ///< 最後に読み戻した時の生きている粒の数（枠の数 − 空きの数）
    };
} // namespace Engine
