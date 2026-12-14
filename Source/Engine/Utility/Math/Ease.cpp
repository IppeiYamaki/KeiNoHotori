#include "Engine/Utility/Math/Ease.h"

#include <cmath>
#include <numbers>

#include "Engine/Utility/Assert.h"

namespace Engine {
    namespace {
        constexpr float kPi = std::numbers::pi_v<float>;

        /// @brief Back のはみ出しの量（Penner の既定。約 10% はみ出す。0 にすると 3 乗の曲線になる）。
        constexpr float kBackOvershoot = 1.70158f;
        /// @brief InOut の Back で、はみ出しの量に掛ける値（Penner の値。前半と後半で、はみ出しが約 10% になる）。
        constexpr float kBackInOutScale = 1.525f;
        /// @brief Elastic の周期（長さ 1 に対する割合。Penner の既定）。
        constexpr float kElasticPeriod = 0.3f;
        /// @brief InOut の Elastic の周期（Penner の既定の 0.3 × 1.5）。
        constexpr float kElasticInOutPeriod = 0.3f * 1.5f;
        /// @brief Bounce の放物線の係数（Penner の値。2.75 の 2 乗。最初の放物線が t = 1 / 2.75 で 1 に届く）。
        constexpr float kBounceCoefficient = 7.5625f;
        /// @brief Bounce の区切りの分母（Penner の値。1 回目の落ちと 3 回の弾みを、1 / 2.75、2 / 2.75、2.5 / 2.75 で区切る）。
        constexpr float kBounceDivisor = 2.75f;

        // 端（t = 0 と t = 1）は EvaluateEase が式を通さずに返すので、Penner の Expo と Elastic の端の分かれ（t == 0、t == d）は書かない。
        // InOut の族は、Penner の t /= d / 2 を t *= 2 にした（d = 1。0.5 で割るのと 2 を掛けるのは、float でも同じ値になる）。

        [[nodiscard]] float InQuad(float t) { return t * t; }

        [[nodiscard]] float OutQuad(float t) { return -t * (t - 2.0f); }

        [[nodiscard]] float InOutQuad(float t) {
            t *= 2.0f;
            if (t < 1.0f) {
                return 0.5f * t * t;
            }
            t -= 1.0f;
            return -0.5f * (t * (t - 2.0f) - 1.0f);
        }

        [[nodiscard]] float InCubic(float t) { return t * t * t; }

        [[nodiscard]] float OutCubic(float t) {
            t -= 1.0f;
            return t * t * t + 1.0f;
        }

        [[nodiscard]] float InOutCubic(float t) {
            t *= 2.0f;
            if (t < 1.0f) {
                return 0.5f * t * t * t;
            }
            t -= 2.0f;
            return 0.5f * (t * t * t + 2.0f);
        }

        [[nodiscard]] float InQuart(float t) { return t * t * t * t; }

        [[nodiscard]] float OutQuart(float t) {
            t -= 1.0f;
            return -(t * t * t * t - 1.0f);
        }

        [[nodiscard]] float InOutQuart(float t) {
            t *= 2.0f;
            if (t < 1.0f) {
                return 0.5f * t * t * t * t;
            }
            t -= 2.0f;
            return -0.5f * (t * t * t * t - 2.0f);
        }

        [[nodiscard]] float InQuint(float t) { return t * t * t * t * t; }

        [[nodiscard]] float OutQuint(float t) {
            t -= 1.0f;
            return t * t * t * t * t + 1.0f;
        }

        [[nodiscard]] float InOutQuint(float t) {
            t *= 2.0f;
            if (t < 1.0f) {
                return 0.5f * t * t * t * t * t;
            }
            t -= 2.0f;
            return 0.5f * (t * t * t * t * t + 2.0f);
        }

        [[nodiscard]] float InSine(float t) { return -std::cos(t * (kPi / 2.0f)) + 1.0f; }

        [[nodiscard]] float OutSine(float t) { return std::sin(t * (kPi / 2.0f)); }

        [[nodiscard]] float InOutSine(float t) { return -0.5f * (std::cos(kPi * t) - 1.0f); }

        [[nodiscard]] float InExpo(float t) { return std::pow(2.0f, 10.0f * (t - 1.0f)); }

        [[nodiscard]] float OutExpo(float t) { return -std::pow(2.0f, -10.0f * t) + 1.0f; }

        [[nodiscard]] float InOutExpo(float t) {
            t *= 2.0f;
            if (t < 1.0f) {
                return 0.5f * std::pow(2.0f, 10.0f * (t - 1.0f));
            }
            t -= 1.0f;
            return 0.5f * (-std::pow(2.0f, -10.0f * t) + 2.0f);
        }

        [[nodiscard]] float InCirc(float t) { return -(std::sqrt(1.0f - t * t) - 1.0f); }

        [[nodiscard]] float OutCirc(float t) {
            t -= 1.0f;
            return std::sqrt(1.0f - t * t);
        }

        [[nodiscard]] float InOutCirc(float t) {
            t *= 2.0f;
            if (t < 1.0f) {
                return -0.5f * (std::sqrt(1.0f - t * t) - 1.0f);
            }
            t -= 2.0f;
            return 0.5f * (std::sqrt(1.0f - t * t) + 1.0f);
        }

        // Elastic の振幅は変化の量（1）にするので、Penner の式の s（揺れの位相のずれ）は周期の 1 / 4 になる。
        // Penner の式の t * d は、d = 1 なので t にした。

        [[nodiscard]] float InElastic(float t) {
            constexpr float period = kElasticPeriod;
            constexpr float shift = period / 4.0f;
            t -= 1.0f;
            return -(std::pow(2.0f, 10.0f * t) * std::sin((t - shift) * (2.0f * kPi) / period));
        }

        [[nodiscard]] float OutElastic(float t) {
            constexpr float period = kElasticPeriod;
            constexpr float shift = period / 4.0f;
            return std::pow(2.0f, -10.0f * t) * std::sin((t - shift) * (2.0f * kPi) / period) + 1.0f;
        }

        [[nodiscard]] float InOutElastic(float t) {
            constexpr float period = kElasticInOutPeriod;
            constexpr float shift = period / 4.0f;
            t *= 2.0f;
            if (t < 1.0f) {
                t -= 1.0f;
                return -0.5f * (std::pow(2.0f, 10.0f * t) * std::sin((t - shift) * (2.0f * kPi) / period));
            }
            t -= 1.0f;
            return std::pow(2.0f, -10.0f * t) * std::sin((t - shift) * (2.0f * kPi) / period) * 0.5f + 1.0f;
        }

        [[nodiscard]] float InBack(float t) {
            constexpr float s = kBackOvershoot;
            return t * t * ((s + 1.0f) * t - s);
        }

        [[nodiscard]] float OutBack(float t) {
            constexpr float s = kBackOvershoot;
            t -= 1.0f;
            return t * t * ((s + 1.0f) * t + s) + 1.0f;
        }

        [[nodiscard]] float InOutBack(float t) {
            constexpr float s = kBackOvershoot * kBackInOutScale;
            t *= 2.0f;
            if (t < 1.0f) {
                return 0.5f * (t * t * ((s + 1.0f) * t - s));
            }
            t -= 2.0f;
            return 0.5f * (t * t * ((s + 1.0f) * t + s) + 2.0f);
        }

        [[nodiscard]] float OutBounce(float t) {
            if (t < 1.0f / kBounceDivisor) {
                return kBounceCoefficient * t * t;
            }
            if (t < 2.0f / kBounceDivisor) {
                t -= 1.5f / kBounceDivisor;
                return kBounceCoefficient * t * t + 0.75f;
            }
            if (t < 2.5f / kBounceDivisor) {
                t -= 2.25f / kBounceDivisor;
                return kBounceCoefficient * t * t + 0.9375f;
            }
            t -= 2.625f / kBounceDivisor;
            return kBounceCoefficient * t * t + 0.984375f;
        }

        // Bounce の In は、Penner の元のコードのとおり Out を裏返して作る。
        [[nodiscard]] float InBounce(float t) { return 1.0f - OutBounce(1.0f - t); }

        [[nodiscard]] float InOutBounce(float t) {
            if (t < 0.5f) {
                return InBounce(t * 2.0f) * 0.5f;
            }
            return OutBounce(t * 2.0f - 1.0f) * 0.5f + 0.5f;
        }
    } // namespace

    float EvaluateEase(Ease ease, float t) {
        ENGINE_ASSERT(!std::isnan(t), "The time of an ease must not be NaN.");
        ENGINE_ASSERT(static_cast<std::uint8_t>(ease) <= static_cast<std::uint8_t>(Ease::InOutBounce), "Unknown Ease value.");
        if (std::isnan(t)) {
            return 0.0f;
        }
        // 端は式を通さずに返す（[0, 1] の外と -0.0 も、ここで収まる）。式から b を落とすと端で -0.0 を返す曲線（InBack、InOutBack、
        // InCirc、InOutCirc、OutQuart、InOutSine の 0）と、Expo の端（2 の -10 乗のずれ）と、float の丸めで 1 にならない曲線が、これで無くなる。
        if (t <= 0.0f) {
            return 0.0f;
        }
        if (t >= 1.0f) {
            return 1.0f;
        }

        switch (ease) {
        case Ease::Linear:
            return t;
        case Ease::InQuad:
            return InQuad(t);
        case Ease::OutQuad:
            return OutQuad(t);
        case Ease::InOutQuad:
            return InOutQuad(t);
        case Ease::InCubic:
            return InCubic(t);
        case Ease::OutCubic:
            return OutCubic(t);
        case Ease::InOutCubic:
            return InOutCubic(t);
        case Ease::InQuart:
            return InQuart(t);
        case Ease::OutQuart:
            return OutQuart(t);
        case Ease::InOutQuart:
            return InOutQuart(t);
        case Ease::InQuint:
            return InQuint(t);
        case Ease::OutQuint:
            return OutQuint(t);
        case Ease::InOutQuint:
            return InOutQuint(t);
        case Ease::InSine:
            return InSine(t);
        case Ease::OutSine:
            return OutSine(t);
        case Ease::InOutSine:
            return InOutSine(t);
        case Ease::InExpo:
            return InExpo(t);
        case Ease::OutExpo:
            return OutExpo(t);
        case Ease::InOutExpo:
            return InOutExpo(t);
        case Ease::InCirc:
            return InCirc(t);
        case Ease::OutCirc:
            return OutCirc(t);
        case Ease::InOutCirc:
            return InOutCirc(t);
        case Ease::InElastic:
            return InElastic(t);
        case Ease::OutElastic:
            return OutElastic(t);
        case Ease::InOutElastic:
            return InOutElastic(t);
        case Ease::InBack:
            return InBack(t);
        case Ease::OutBack:
            return OutBack(t);
        case Ease::InOutBack:
            return InOutBack(t);
        case Ease::InBounce:
            return InBounce(t);
        case Ease::OutBounce:
            return OutBounce(t);
        case Ease::InOutBounce:
            return InOutBounce(t);
        }
        // 範囲の外の値（アサートの後の Release）は線形にする
        return t;
    }
} // namespace Engine
