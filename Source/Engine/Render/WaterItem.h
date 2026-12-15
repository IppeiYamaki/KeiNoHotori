#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "Engine/Graphics/Water/WaterHeightField.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief 水面の見た目（WaterSurface の欄。色は見た目の色で、WaterPass が線形に直す。9 の段の 9e2w の c③）。
    struct WaterLook final {
        Vector3 m_shallowColor = Vector3(0.55f, 0.75f, 0.70f); ///< 浅い所の水の色（底の色に掛ける）
        Vector3 m_deepColor = Vector3(0.02f, 0.16f, 0.14f);    ///< 深い所の水の色（エメラルドの深い緑）
        float m_clarity = 3.0f;                                ///< 透けて見える深さ（メートル。この深さで、底がほぼ水の色に隠れる）
        float m_waveStrength = 0.35f;                          ///< さざ波の法線の強さ（0 で平らな鏡）
        float m_waveScale = 1.5f;                              ///< さざ波の模様の 1 枚の大きさ（メートル）
        float m_foamStrength = 1.0f;                           ///< 泡の強さ（高さ場の泡と、岸の浅さの泡に掛ける）
        float m_reflectionStrength = 1.0f;                     ///< 反射の強さ（0〜1）
        float m_edgeBlendDepth = 0.05f;                        ///< 水際の溶け込みの深さ（メートル。0 より大きい。視線の当たった底との高さの差がこれより小さい所を、
                                                               ///< 水を描く前の色へなめらかに戻す。広げると浅い水も透ける。9e2w の w1。Game01 の浅瀬は 0.3）
    };

    /// @brief 水面の要求（WaterSurface が積み、WaterPass が描く。9e2w の c②）。1 フレームだけ生きる値型。
    struct WaterItem final {
        std::uint64_t m_waterId = 0;                               ///< Component ごとの番号（WaterPass が GPU の点の写しを Component ごとに持つ）
        std::uint64_t m_revision = 0;                              ///< CPU の点を変えるたびに増える番号（変わったら GPU へ写し直す）
        WaterGridDesc m_grid;                                      ///< 格子の置き方
        std::shared_ptr<const std::vector<WaterSample>> m_samples; ///< CPU の点（m_gpuSamplesSrvIndex が 0 のときに使う。行は z の順）
        std::uint32_t m_gpuSamplesSrvIndex = 0;                    ///< GPU の点（StructuredBuffer<WaterSample> の SRV の枡の番号。0 でなければ CPU の点より優先し、毎フレームそのまま読む）
        WaterLook m_look;
        float m_time = 0.0f; ///< 流れの模様を動かす時間（秒）
    };
} // namespace Engine
