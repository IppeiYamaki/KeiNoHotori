#pragma once

#include <cstdint>
#include <memory>

#include "Engine/Graphics/FireVolume/FireVolumeHeat.h"
#include "Engine/Graphics/FireVolume/FireVolumeSettings.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief 体積の火の要求（FireVolumeComponent が積み、FireVolumePass が計算して描く）。1 フレームだけ生きる値型。
    struct FireVolumeItem final {
        Vector3 m_boxMin;                 ///< 火の箱の角（ワールド）
        FireVolumeSettings m_settings;    ///< 流体の計算の値
        FireVolumeRenderSettings m_render; ///< 描く値（色の表の引き方と明るさ）
        std::uint64_t m_volumeId = 0;     ///< Component ごとの番号（変わったら、格子を 0 に戻す）
        std::uint64_t m_stepSerial = 0;   ///< 刻みを進めるたびに増える番号（同じ番号は 2 度計算しない）
        std::uint32_t m_stepCount = 0;    ///< この番号で進める刻みの数
        float m_time = 0.0f;              ///< 進めた時間（秒）
        FireVolumeSliceMode m_sliceMode = FireVolumeSliceMode::None; ///< 断面の表示（Release では None のまま）
        float m_slicePosition = 0.5f;     ///< 断面の奥行きの位置（0〜1）
        std::shared_ptr<FireVolumeHeatFeedback> m_heatFeedback; ///< パスが読み戻した熱を書く先（Component と共有。H4）
    };
} // namespace Engine
