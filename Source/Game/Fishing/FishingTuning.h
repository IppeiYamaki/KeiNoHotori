#pragma once

#include "Game/Fishing/FishingBite.h"

/// @brief 手の確かめで動かすつまみ（F2 の段 f の f5・f6。SceneFlow が持ち、Debug と Development の「デバッグ」の窓で直す）。
/// @note  保存しない（f6）。決めた値は、手の確かめの答えで各定数に書き直す。Release には窓が無く、いつも既定の値。
///        歩く速さと感度は、ここに出さない（f5）。
struct FishingTuning final {
    BiteTuning m_bite;               ///< 当たりの間隔の倍率、合わせの窓、巻く秒の範囲
    float m_floatSpeedScale = 1.0f;  ///< 浮きの速さの倍率（FishingCast::ComputeFloatSpeed に掛ける）
    float m_riverVolume = 0.4f;      ///< 川の音の音量（0〜1。約 -5 dB。plan_sound_levels.md。前は 0.7）
    float m_footstepVolume = 0.22f;  ///< 足音の音量（0〜1。約 -3 dB。前は 0.3）
    float m_fishingVolume = 0.55f;   ///< 竿と浮きと魚の音の音量（0〜1。約 -3 dB。前は 0.8）
};
