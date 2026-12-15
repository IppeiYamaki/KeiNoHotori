#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#include "Engine/Graphics/FireVolume/FireVolumeBlackbody.h"
#include "Engine/Graphics/FireVolume/FireVolumeLog.h"
#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Vector3.h"

// 体積の火（流体の計算）の値の決まり。D3D12 に触れないので、Tests12 が直に試す。
// シェーダー（EngineAssets/Shaders/FireVolumeCommon.hlsli）の定数と同じ並び。どちらかを変えたら、同じコミットでもう一方も直す。

namespace Engine {
    /// @brief 格子の大きさ（マス）。
    inline constexpr std::uint32_t kFireVolumeGridX = 64;
    inline constexpr std::uint32_t kFireVolumeGridY = 96;
    inline constexpr std::uint32_t kFireVolumeGridZ = 64;
    /// @brief 1 マスの大きさ（m）。
    inline constexpr float kFireVolumeCellSize = 0.025f;
    /// @brief 計算の固定の刻み（秒）の元の値（重い側。Inspector の「元の値に戻す」。既定は kFireVolumeDefaultStepsPerSecond）。
    inline constexpr float kFireVolumeStepSeconds = 1.0f / 60.0f;
    /// @brief 1 フレームに進める刻みの最大の数の元の値（重いフレームで計算が追いつかなくならないように、残りは捨てる）。
    inline constexpr std::uint32_t kFireVolumeMaxStepsPerFrame = 2;
    /// @brief 圧力を解く回数（赤と黒を 1 回ずつで 1 回）の元の値。
    inline constexpr std::uint32_t kFireVolumePressureIterations = 20;
    /// @brief 軽い側の既定（2026-12-10。1 秒の刻みの数、1 フレームの最大の刻み、圧力を解く回数）。刻みの間は、描く側が前と今の場を混ぜてつなぐ。
    inline constexpr float kFireVolumeDefaultStepsPerSecond = 30.0f;
    inline constexpr std::uint32_t kFireVolumeDefaultMaxStepsPerFrame = 1;
    inline constexpr std::uint32_t kFireVolumeDefaultPressureIterations = 10;
    /// @brief Inspector で選べる範囲。
    inline constexpr float kFireVolumeMinStepsPerSecond = 10.0f;
    inline constexpr float kFireVolumeMaxStepsPerSecond = 120.0f;
    inline constexpr std::uint32_t kFireVolumeMaxStepsPerFrameLimit = 4;
    inline constexpr std::uint32_t kFireVolumeMaxPressureIterations = 60;

    /// @brief 断面の表示（Debug の欄で選ぶ）。
    enum class FireVolumeSliceMode : std::uint8_t {
        None,        ///< 描かない
        Temperature, ///< 温度（黒 → 赤 → 黄 → 白）
        Velocity,    ///< 速度（xyz の向きを色に）
    };

    /// @brief 流体の計算の値。
    /// @note  薪（m_logs の頭の m_logCount 本）があれば、燃料は薪の表の帯（厚さ m_fuelShell）から出し、薪の中は流れも熱も 0 にする。薪が無ければ、
    ///        箱の底の楕円（m_sourceCenter と m_sourceRadius）から出す（F1 の形）。
    struct FireVolumeSettings final {
        Vector3 m_wind;                                      ///< 風の速さ（m/秒）
        Vector3 m_sourceCenter = Vector3(0.8f, 0.12f, 0.8f); ///< 燃料が出る楕円の中心（m。火の箱の角から）
        Vector3 m_sourceRadius = Vector3(0.32f, 0.1f, 0.32f); ///< 燃料が出る楕円の半径（m）
        float m_fuelRate = 6.0f;                             ///< 燃料の出る速さ（1/秒）
        float m_burnRate = 5.0f;                             ///< 燃える速さ（1/秒）
        float m_heatRelease = 3.5f;                          ///< 燃料 1 が出す温度
        float m_cooling = 1.4f;                              ///< 冷える強さ
        float m_buoyancy = 9.0f;                             ///< 温度 1 の浮力（m/秒²）
        float m_vorticity = 8.0f;                            ///< 渦を強める強さ
        float m_velocityDamping = 0.6f;                      ///< 速度の減り（1/秒）
        float m_smokeYield = 0.4f;                           ///< 燃料 1 が出す煙
        float m_expansion = 0.6f;                            ///< 燃えて膨らむ強さ（1/秒）
        std::array<FireVolumeLog, kFireVolumeMaxLogs> m_logs{}; ///< 薪（頭の m_logCount 本を使う）
        std::uint32_t m_logCount = 0;                        ///< 薪の数（kFireVolumeMaxLogs より多い分は使わない）
        float m_fuelShell = 0.05f;                           ///< 燃料が出る、薪の表の帯の厚さ（m）
        float m_noiseScale = 9.0f;                           ///< 燃料のむらの細かさ（1/m。大きいほど細かい舌に分かれる）
        float m_noiseSpeed = 1.6f;                           ///< むらが薪に沿って昇る速さ（m/秒）
        float m_stepsPerSecond = kFireVolumeDefaultStepsPerSecond;               ///< 1 秒に進める計算の刻みの数（重さの値）
        std::uint32_t m_maxStepsPerFrame = kFireVolumeDefaultMaxStepsPerFrame;     ///< 1 フレームに進める刻みの最大の数（重さの値）
        std::uint32_t m_pressureIterations = kFireVolumeDefaultPressureIterations; ///< 圧力を解く回数（重さの値）
        bool m_isStepBlended = true; ///< 刻みの間を、前と今の場を混ぜて描くか（重さの値。false なら刻みの場をそのまま描く）
    };

    /// @brief 1 刻みの秒（1 秒の刻みの数を範囲に収めて逆にする。有限でなければ既定）。
    [[nodiscard]] inline float GetFireVolumeStepSeconds(const FireVolumeSettings& settings) {
        const float stepsPerSecond = std::isfinite(settings.m_stepsPerSecond) ? settings.m_stepsPerSecond : kFireVolumeDefaultStepsPerSecond;
        return 1.0f / std::clamp(stepsPerSecond, kFireVolumeMinStepsPerSecond, kFireVolumeMaxStepsPerSecond);
    }
    /// @brief 1 フレームの最大の刻み（1〜kFireVolumeMaxStepsPerFrameLimit）。
    [[nodiscard]] inline std::uint32_t GetFireVolumeMaxStepsPerFrame(const FireVolumeSettings& settings) {
        return std::clamp(settings.m_maxStepsPerFrame, 1u, kFireVolumeMaxStepsPerFrameLimit);
    }
    /// @brief 圧力を解く回数（1〜kFireVolumeMaxPressureIterations）。
    [[nodiscard]] inline std::uint32_t GetFireVolumePressureIterations(const FireVolumeSettings& settings) {
        return std::clamp(settings.m_pressureIterations, 1u, kFireVolumeMaxPressureIterations);
    }
    /// @brief 重さの値を、元の値（2026-12-10 より前。重い側）にする。
    inline void SetFireVolumeOriginalCost(FireVolumeSettings& settings) {
        settings.m_stepsPerSecond = 1.0f / kFireVolumeStepSeconds;
        settings.m_maxStepsPerFrame = kFireVolumeMaxStepsPerFrame;
        settings.m_pressureIterations = kFireVolumePressureIterations;
        settings.m_isStepBlended = false;
    }

    /// @brief 計算シェーダーの定数（b11。FireVolumeCommon.hlsli の cbuffer FireVolumeStep と同じ並び）。
    struct FireVolumeStepCB final {
        std::uint32_t g_fireGridSize[3] = { kFireVolumeGridX, kFireVolumeGridY, kFireVolumeGridZ };
        float g_fireCellSize = kFireVolumeCellSize;
        float g_fireWind[3] = {};
        float g_fireDeltaTime = kFireVolumeStepSeconds;
        float g_fireSourceCenter[3] = {};
        float g_fireTime = 0.0f;
        float g_fireSourceRadius[3] = {};
        float g_fireFuelRate = 0.0f;
        float g_fireBurnRate = 0.0f;
        float g_fireHeatRelease = 0.0f;
        float g_fireCooling = 0.0f;
        float g_fireBuoyancy = 0.0f;
        float g_fireVorticity = 0.0f;
        float g_fireVelocityDamping = 1.0f; ///< 1 刻みで速度に掛ける値（m_velocityDamping から作る）
        float g_fireSmokeYield = 0.0f;
        float g_fireExpansion = 0.0f;
        std::uint32_t g_fireLogCount = 0;   ///< 薪の数（0〜kFireVolumeMaxLogs）
        float g_fireFuelShell = 0.0f;       ///< 燃料の帯の厚さ（m。1 マス以上）
        float g_fireNoiseScale = 0.0f;
        float g_fireNoiseSpeed = 0.0f;
        std::array<std::array<float, 4>, kFireVolumeMaxLogs> g_fireLogStart{}; ///< 薪の端（xyz）と半径（w）
        std::array<std::array<float, 4>, kFireVolumeMaxLogs> g_fireLogEnd{};   ///< 薪のもう一方の端（xyz。w は使わない）
    };
    static_assert(sizeof(FireVolumeStepCB) == 112 + 32 * kFireVolumeMaxLogs, "FireVolumeStepCB must match cbuffer FireVolumeStep in FireVolumeCommon.hlsli.");

    /// @brief 計算の値から定数を作る（時間は秒。半径は、0 で割らないように 1 マス以上にする）。
    [[nodiscard]] inline FireVolumeStepCB MakeFireVolumeStepCB(const FireVolumeSettings& settings, float time) {
        FireVolumeStepCB constants;
        constants.g_fireWind[0] = settings.m_wind.x;
        constants.g_fireWind[1] = settings.m_wind.y;
        constants.g_fireWind[2] = settings.m_wind.z;
        constants.g_fireSourceCenter[0] = settings.m_sourceCenter.x;
        constants.g_fireSourceCenter[1] = settings.m_sourceCenter.y;
        constants.g_fireSourceCenter[2] = settings.m_sourceCenter.z;
        constants.g_fireTime = time;
        const float stepSeconds = GetFireVolumeStepSeconds(settings);
        constants.g_fireDeltaTime = stepSeconds;
        constants.g_fireSourceRadius[0] = std::max(settings.m_sourceRadius.x, kFireVolumeCellSize);
        constants.g_fireSourceRadius[1] = std::max(settings.m_sourceRadius.y, kFireVolumeCellSize);
        constants.g_fireSourceRadius[2] = std::max(settings.m_sourceRadius.z, kFireVolumeCellSize);
        constants.g_fireFuelRate = std::max(settings.m_fuelRate, 0.0f);
        constants.g_fireBurnRate = std::max(settings.m_burnRate, 0.0f);
        constants.g_fireHeatRelease = std::max(settings.m_heatRelease, 0.0f);
        constants.g_fireCooling = std::max(settings.m_cooling, 0.0f);
        constants.g_fireBuoyancy = settings.m_buoyancy;
        constants.g_fireVorticity = std::max(settings.m_vorticity, 0.0f);
        constants.g_fireVelocityDamping = std::exp(-std::max(settings.m_velocityDamping, 0.0f) * stepSeconds);
        constants.g_fireSmokeYield = std::max(settings.m_smokeYield, 0.0f);
        constants.g_fireExpansion = std::max(settings.m_expansion, 0.0f);
        // 薪: 上限より多い分と、半径が 0 以下か値が有限でない薪は捨てる（数は詰める）
        std::uint32_t logCount = 0;
        for (std::uint32_t i = 0; i < std::min(settings.m_logCount, kFireVolumeMaxLogs); ++i) {
            const FireVolumeLog& log = settings.m_logs[i];
            const bool isFinite = std::isfinite(log.m_start.x) && std::isfinite(log.m_start.y) && std::isfinite(log.m_start.z) && std::isfinite(log.m_end.x) &&
                                  std::isfinite(log.m_end.y) && std::isfinite(log.m_end.z) && std::isfinite(log.m_radius);
            if (!isFinite || log.m_radius <= 0.0f) {
                continue;
            }
            constants.g_fireLogStart[logCount] = { log.m_start.x, log.m_start.y, log.m_start.z, log.m_radius };
            constants.g_fireLogEnd[logCount] = { log.m_end.x, log.m_end.y, log.m_end.z, 0.0f };
            ++logCount;
        }
        constants.g_fireLogCount = logCount;
        constants.g_fireFuelShell = std::isfinite(settings.m_fuelShell) ? std::max(settings.m_fuelShell, kFireVolumeCellSize) : kFireVolumeCellSize;
        constants.g_fireNoiseScale = std::isfinite(settings.m_noiseScale) ? std::max(settings.m_noiseScale, 0.0f) : 0.0f;
        constants.g_fireNoiseSpeed = std::isfinite(settings.m_noiseSpeed) ? settings.m_noiseSpeed : 0.0f;
        return constants;
    }

    /// @brief 経った時間を、固定の刻みの数に直す（1 回に最大の刻みの数まで。入らない分は捨てる）。
    class FireVolumeStepClock final {
    public:
        /// @brief deltaSeconds だけ、元の値の刻み（kFireVolumeStepSeconds、最大 kFireVolumeMaxStepsPerFrame）で進める。
        /// @return このフレームに進める刻みの数（負か有限でない時間は 0）
        [[nodiscard]] std::uint32_t Advance(float deltaSeconds) { return Advance(deltaSeconds, kFireVolumeStepSeconds, kFireVolumeMaxStepsPerFrame); }

        /// @brief deltaSeconds だけ、stepSeconds の刻み（1 フレームに最大 maxSteps）で進める。
        /// @return このフレームに進める刻みの数（負か有限でない時間、正でない刻みは 0）
        [[nodiscard]] std::uint32_t Advance(float deltaSeconds, float stepSeconds, std::uint32_t maxSteps) {
            if (!std::isfinite(deltaSeconds) || deltaSeconds <= 0.0f || !std::isfinite(stepSeconds) || stepSeconds <= 0.0f) {
                return 0;
            }
            m_accumulated += deltaSeconds;
            const float whole = std::floor(m_accumulated / stepSeconds);
            const auto stepCount = static_cast<std::uint32_t>(std::min(whole, static_cast<float>(maxSteps)));
            // 上限を超えた分は持ち越さない（重いフレームの後に、計算が続けて重くならないように）
            m_accumulated = whole > static_cast<float>(maxSteps) ? 0.0f : m_accumulated - whole * stepSeconds;
            m_time += static_cast<float>(stepCount) * stepSeconds;
            return stepCount;
        }

        /// @brief 進めた刻みの合計の時間（秒）。
        [[nodiscard]] float GetTime() const { return m_time; }

        /// @brief 最後の刻みから、次の刻みまでの進み（0〜1。刻みの間を混ぜて描く割合）。
        [[nodiscard]] float GetBlend(float stepSeconds) const {
            return std::isfinite(stepSeconds) && stepSeconds > 0.0f ? std::clamp(m_accumulated / stepSeconds, 0.0f, 1.0f) : 0.0f;
        }

    private:
        float m_accumulated = 0.0f;
        float m_time = 0.0f;
    };

    /// @brief 描くときの歩数の既定と範囲（半分の解像度で、火の箱の中を歩く数。F2 の本文は 48 歩ほど。F3 で縞を減らすため 64 にした。重さは F5 で測る）。
    inline constexpr std::uint32_t kFireVolumeDefaultMarchSteps = 64;
    /// @brief 歩数の元の値（2026-12-10 より前。Inspector の「元の値に戻す」）。
    inline constexpr std::uint32_t kFireVolumeOriginalMarchSteps = 64;
    inline constexpr std::uint32_t kFireVolumeMinMarchSteps = 8;
    inline constexpr std::uint32_t kFireVolumeMaxMarchSteps = 128;

    /// @brief GPU の火の粉の数（火の F4 の H5。FireVolumeSparksCS の 1 粒 = 1 スレッド）。
    inline constexpr std::uint32_t kFireVolumeSparkCount = 384;

    /// @brief 描く値（色の表の引き方と明るさ。仮の値。F3 で動画の絵と並べて合わせる）。
    struct FireVolumeRenderSettings final {
        float m_brightness = 32.0f;     ///< 明るさの倍率（1 m あたりの発光。HDR の値）
        float m_temperatureMin = 0.5f;  ///< これより冷たい所は光らない（格子の温度。火の F6 の K2 で、縁を細くするため 0.45 から上げた）
        float m_temperatureMax = 1.6f;  ///< この温度で色の表のいちばん熱い色、明るさが最大
        float m_coreBoost = 3.0f;       ///< 芯の伸び（いちばん熱い所の明るさを 1 + この値の倍にする。熱の 4 乗で効くので縁は替わらない。0 で F5 までの明るさ。火の F6 の K1）
        std::uint32_t m_marchSteps = kFireVolumeDefaultMarchSteps; ///< 歩数
        float m_smokeDensity = 18.0f;                 ///< 煙の濃さ（煙の場 1 の、1 m あたりの吸収。0 で煙を描かない。火の F4 の H6）
        Vector3 m_smokeColor = Vector3(0.32f, 0.31f, 0.30f); ///< 煙が受ける空の明るさの色（Scene が昼と夜で替える）
        float m_smokeGlow = 0.6f;                     ///< 煙が炎から受ける照り返しの強さ（熱い所の煙ほど橙に光る）
        float m_sparkBrightness = 12.0f;              ///< 火の粉の明るさ（HDR。0 で火の粉を描かない。H5）
        float m_sparkSize = 0.006f;                   ///< 火の粉の板の太さの半分（m。速いほど速度の向きに伸びる）
        bool m_isBlueNoiseJitter = true;              ///< 歩きの始めのずらしに、青いノイズの表を使うか（false なら画素の位置の式。どちらもフレームでは変えない）
    };

    /// @brief 描く計算シェーダーの定数（b11。FireVolumeRender.hlsli の cbuffer FireVolumeRender と同じ並び）。
    struct FireVolumeRenderCB final {
        Matrix g_fireInverseViewProjection;   ///< クリップ空間 → ワールド
        float g_fireCameraPosition[3] = {};
        float g_fireBrightness = 0.0f;
        float g_fireBoxMin[3] = {};
        float g_fireTemperatureMin = 0.0f;
        float g_fireBoxSize[3] = {};
        float g_fireTemperatureMax = 1.0f;
        std::uint32_t g_fireFullSize[2] = {}; ///< 場面の的の大きさ
        std::uint32_t g_fireHalfSize[2] = {}; ///< 半分の解像度の的の大きさ
        std::uint32_t g_fireMarchSteps = kFireVolumeDefaultMarchSteps;
        float g_fireSmokeDensity = 0.0f;
        float g_fireCoreBoost = 0.0f;         ///< 芯の伸び
        float g_fireSmokeGlowHeat = 0.0f;     ///< 煙の照り返しの色を引く、色の表の位置（0〜1）
        float g_fireSmokeColor[3] = {};
        float g_fireSmokeGlow = 0.0f;
        float g_fireStepBlend = 1.0f;         ///< 前の刻みの場と今の場を混ぜる割合（1 で今の場だけ）
        std::uint32_t g_fireBlendScalars = 0; ///< 前の場を混ぜるか（0 か 1）
        std::uint32_t g_fireBlueNoise = 0;    ///< 歩きの始めのずらしに青いノイズの表を使うか（0 か 1）
        std::uint32_t g_firePadding = 0;
        std::array<std::array<float, 4>, kFireVolumeBlackbodyTableSize> g_fireBlackbody{}; ///< 色の表
    };
    static_assert(sizeof(FireVolumeRenderCB) == 64 + 16 * 7 + 16 * kFireVolumeBlackbodyTableSize, "FireVolumeRenderCB must match cbuffer FireVolumeRender in FireVolumeRender.hlsli.");

    /// @brief 半分の解像度の的の大きさ（切り上げ。0 は 0）。
    [[nodiscard]] constexpr std::uint32_t GetFireVolumeHalfExtent(std::uint32_t fullExtent) { return (fullExtent + 1) / 2; }

    /// @brief 描く値から定数を作る（行列・位置・大きさ以外）。明るさは 0 以上、温度の範囲は最小 < 最大（最大が最小以下なら、最小 + 0.01）、歩数は範囲に収める。
    [[nodiscard]] inline FireVolumeRenderCB MakeFireVolumeRenderCB(const FireVolumeRenderSettings& settings,
        const std::array<std::array<float, 4>, kFireVolumeBlackbodyTableSize>& blackbody) {
        FireVolumeRenderCB constants;
        constants.g_fireBrightness = std::isfinite(settings.m_brightness) ? std::max(settings.m_brightness, 0.0f) : 0.0f;
        constants.g_fireTemperatureMin = std::isfinite(settings.m_temperatureMin) ? std::max(settings.m_temperatureMin, 0.0f) : 0.0f;
        const float maximum = std::isfinite(settings.m_temperatureMax) ? settings.m_temperatureMax : constants.g_fireTemperatureMin + 0.01f;
        constants.g_fireTemperatureMax = std::max(maximum, constants.g_fireTemperatureMin + 0.01f);
        constants.g_fireCoreBoost = std::isfinite(settings.m_coreBoost) ? std::max(settings.m_coreBoost, 0.0f) : 0.0f;
        constants.g_fireSmokeGlowHeat = (kFireVolumeSmokeGlowKelvin - kFireVolumeBlackbodyMinKelvin) / (kFireVolumeBlackbodyMaxKelvin - kFireVolumeBlackbodyMinKelvin);
        constants.g_fireMarchSteps = std::clamp(settings.m_marchSteps, kFireVolumeMinMarchSteps, kFireVolumeMaxMarchSteps);
        constants.g_fireSmokeDensity = std::isfinite(settings.m_smokeDensity) ? std::max(settings.m_smokeDensity, 0.0f) : 0.0f;
        const auto clampColor = [](float value) { return std::isfinite(value) ? std::max(value, 0.0f) : 0.0f; };
        constants.g_fireSmokeColor[0] = clampColor(settings.m_smokeColor.x);
        constants.g_fireSmokeColor[1] = clampColor(settings.m_smokeColor.y);
        constants.g_fireSmokeColor[2] = clampColor(settings.m_smokeColor.z);
        constants.g_fireSmokeGlow = clampColor(settings.m_smokeGlow);
        constants.g_fireBlueNoise = settings.m_isBlueNoiseJitter ? 1u : 0u;
        constants.g_fireBlackbody = blackbody;
        return constants;
    }
} // namespace Engine
