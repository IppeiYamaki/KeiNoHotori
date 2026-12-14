#pragma once

/// @brief 手の確かめで動かす景色のつまみ（渓流への作り直しの g2-4。釣りのつまみ（FishingTuning）の代わりに SceneFlow が持ち、Debug と Development の
///        「デバッグ」の窓で直す）。
/// @note  保存しない。決めた値は、手の確かめの答えで各定数に書き直す。Release には窓が無く、いつも既定の値。
///        水面の値は、ws2 で FW12 の WaterSurface に替えたときに消した（見た目は RiverScene の定数）。
struct SceneryTuning final {
    float m_riverVolume = 0.4f;      ///< 川の音の音量（0〜1。約 -5 dB。plan_sound_levels.md。前は 0.7）
    float m_footstepVolume = 0.22f;  ///< 足音の音量（0〜1。約 -3 dB。前は 0.3）
};
