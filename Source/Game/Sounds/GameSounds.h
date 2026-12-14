#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include "Engine/Graphics/Resources/AssetPreload.h"
#include "Game/Player/FootstepCadence.h"

namespace Engine {
    class AssetManager;
    class SoundClip;
} // namespace Engine

/// @brief 川辺の音（Assets/Sounds/ の WAV。48 kHz、16 bit、モノラル）。
/// @note  ユーザーが用意した録音の音を、LT の make_sounds_game01.py で切り出して詰めた物（計画 plan_sounds.md。出どころは Assets/README.md）。
///        RiverScene が OnLoad で Load して、川の音・足音・釣りの音などの Component に渡す。読めなかった音は nullptr で、その音だけ鳴らない。
struct GameSounds final {
    using Clip = std::shared_ptr<const Engine::SoundClip>;
    /// @brief 地面ごとの足音の数（FootstepCadence::kVariantCount と同じ）。
    static constexpr std::size_t kStepVariants = FootstepCadence::kVariantCount;

    Clip m_riverLoop;                                  ///< 川のざわめき（ループ）
    std::array<Clip, kStepVariants> m_stepSoil{};      ///< 足音（土）
    std::array<Clip, kStepVariants> m_stepLeaves{};    ///< 足音（落ち葉）
    std::array<Clip, kStepVariants> m_stepStone{};     ///< 足音（川原の石）
    std::array<Clip, kStepVariants> m_stepWater{};     ///< 足音（浅瀬）
    Clip m_castWhoosh;                                 ///< 投げる「ひゅっ」
    Clip m_floatPlop;                                  ///< 浮きの着水
    Clip m_nibbleTick;                                 ///< つつき
    Clip m_bitePlop;                                   ///< 本当たり
    Clip m_releaseSplash;                              ///< 魚を放す
    std::array<Clip, 2> m_fishSplash{};                ///< 巻いている間に魚が跳ねる
    Clip m_reelLoop;                                   ///< リールを巻く（ループ）
    Clip m_birds;                                      ///< 朝の小鳥（ループ）
    Clip m_insects;                                    ///< 秋の夜の虫（ループ）
    Clip m_frogs;                                      ///< 川辺のカジカガエル（ループ）
    Clip m_fireCrackle;                                ///< たき火のパチパチ（ループ）
    Clip m_fireSizzle;                                 ///< 雨がたき火に当たる「じゅっ」（ループ）
    Clip m_rain;                                       ///< 外の雨（ループ）
    Clip m_rainOnTarp;                                 ///< タープを打つ雨（ループ）
    Clip m_wind;                                       ///< 森を抜ける風（ループ）
    Clip m_waterfallBig;                               ///< 大きい滝（ループ）
    Clip m_waterfallSmall;                             ///< 小さな滝（ループ）
    Clip m_tentZipper;                                 ///< テントのファスナー
    Clip m_chairCreak;                                 ///< 椅子のきしみ
    Clip m_pageTurn;                                   ///< 手帳をめくる
    Clip m_flashlightOn;                               ///< 懐中電灯を点ける
    Clip m_flashlightOff;                              ///< 懐中電灯を消す
    Clip m_owl;                                        ///< 夜のフクロウ（時々）
    std::array<Clip, 2> m_dayBirds{};                  ///< 昼に時々鳴く鳥
    std::array<Clip, 2> m_woodpecker{};                ///< 遠くのキツツキ（時々）

    /// @brief 裏読みの頼み（RiverScene::CollectPreloadRequests が足す）。
    [[nodiscard]] static std::vector<Engine::AssetRequest> CollectPreloadRequests();

    /// @brief 全部の音を読む（裏読みが済んでいれば、すぐ返る）。
    [[nodiscard]] static GameSounds Load(Engine::AssetManager& assetManager);

    /// @brief 地面と番号の足音（無ければ nullptr）。
    [[nodiscard]] const Clip& GetFootstep(FootstepSurface surface, std::uint32_t variant) const;
};
