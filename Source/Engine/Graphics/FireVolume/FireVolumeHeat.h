#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <span>

#include "Engine/Graphics/FireVolume/FireVolumeSettings.h"
#include "Engine/Utility/Math/Vector3.h"

// 体積の火の熱の集め（明かりを熱から決める。LT12 の plan09/final_photo_fire.md の H4）。D3D12 に触れないので、Tests12 が直に試す。
// FireVolumePass が格子の温度を 8 × 8 × 8 マスの群ごとに足し（FireVolumeHeatCS）、GpuReadback で読み戻して、ここで 1 つにまとめる。

namespace Engine {
    /// @brief 熱を集める群の 1 辺のマスの数（FireVolumeHeatCS の FIRE_HEAT_GROUP_SIZE と同じ）。
    inline constexpr std::uint32_t kFireVolumeHeatGroupSize = 8;
    /// @brief 群の数（格子を 1 辺 8 マスで割った数の積）。
    inline constexpr std::uint32_t kFireVolumeHeatGroupCount =
        (kFireVolumeGridX / kFireVolumeHeatGroupSize) * (kFireVolumeGridY / kFireVolumeHeatGroupSize) * (kFireVolumeGridZ / kFireVolumeHeatGroupSize);
    static_assert(kFireVolumeGridX % kFireVolumeHeatGroupSize == 0 && kFireVolumeGridY % kFireVolumeHeatGroupSize == 0 && kFireVolumeGridZ % kFireVolumeHeatGroupSize == 0,
        "the fire volume grid must be a multiple of the heat group size.");
    /// @brief 何フレームに 1 回、熱を集めるか（読み戻しは数フレーム遅れて届く）。
    inline constexpr std::uint32_t kFireVolumeHeatInterval = 4;

    /// @brief 格子の熱をまとめた値。
    struct FireVolumeHeatStats final {
        float m_total = 0.0f;    ///< 温度の合計 × 1 マスの体積（m³。明かりの強さの元）
        Vector3 m_center;        ///< 温度で重み付けた中心（m。火の箱の角から）
        bool m_isValid = false;  ///< 読み戻せた値があるか（無ければ、明かりは Scene の既定のまま）
    };

    /// @brief 群ごとの和（x が温度の和、y・z・w が温度 × マスの中心の x・y・z（m）の和）を 1 つにまとめる。
    /// @return 合計が 0 か、値が有限でなければ、中心は箱の底の真ん中で m_isValid は true（読めたが熱が無い）
    [[nodiscard]] inline FireVolumeHeatStats SumFireVolumeHeat(std::span<const std::array<float, 4>> groups) {
        double total = 0.0;
        double x = 0.0;
        double y = 0.0;
        double z = 0.0;
        for (const std::array<float, 4>& group : groups) {
            if (!std::isfinite(group[0]) || !std::isfinite(group[1]) || !std::isfinite(group[2]) || !std::isfinite(group[3]) || group[0] <= 0.0f) {
                continue;
            }
            total += group[0];
            x += group[1];
            y += group[2];
            z += group[3];
        }
        FireVolumeHeatStats stats;
        stats.m_isValid = true;
        const double cellVolume = static_cast<double>(kFireVolumeCellSize) * kFireVolumeCellSize * kFireVolumeCellSize;
        stats.m_total = static_cast<float>(total * cellVolume);
        if (total > 0.0) {
            stats.m_center = Vector3(static_cast<float>(x / total), static_cast<float>(y / total), static_cast<float>(z / total));
        }
        else {
            stats.m_center = Vector3(static_cast<float>(kFireVolumeGridX) * kFireVolumeCellSize * 0.5f, 0.0f, static_cast<float>(kFireVolumeGridZ) * kFireVolumeCellSize * 0.5f);
        }
        return stats;
    }

    /// @brief パスが読み戻した熱を、Component へ返す入れ物（FireVolumeItem が共有の持ち手で運ぶ。どちらも主のスレッドで触る）。
    struct FireVolumeHeatFeedback final {
        FireVolumeHeatStats m_stats; ///< 最後に読み戻せた値
    };
} // namespace Engine
