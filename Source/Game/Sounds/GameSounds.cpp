#include "Game/Sounds/GameSounds.h"

#include <filesystem>
#include <string>
#include <utility>

#include "Engine/Graphics/Resources/AssetManager.h"

namespace {
    using SoundList = std::vector<std::pair<std::string, GameSounds::Clip*>>;

    /// @brief 番号付きの音（足音など。頭の名前 + 1 からの番号 + 尾の名前 + .wav）を、並びに足す。
    template <std::size_t N>
    void AddNumbered(SoundList& out, std::array<GameSounds::Clip, N>& clips, const char* prefix, const char* suffix = "") {
        for (std::size_t i = 0; i < N; ++i) {
            out.emplace_back(std::string("Sounds/") + prefix + std::to_string(i + 1) + suffix + ".wav", &clips[i]);
        }
    }

    /// @brief 全部の音の、ファイル（Assets からの相対パス）と入れる先（sounds の欄）。
    [[nodiscard]] SoundList ListSounds(GameSounds& sounds) {
        SoundList list = {
            { "Sounds/RiverLoop.wav", &sounds.m_riverLoop },
            { "Sounds/CastWhoosh.wav", &sounds.m_castWhoosh },
            { "Sounds/FloatPlop.wav", &sounds.m_floatPlop },
            { "Sounds/NibbleTick.wav", &sounds.m_nibbleTick },
            { "Sounds/BitePlop.wav", &sounds.m_bitePlop },
            { "Sounds/ReleaseSplash.wav", &sounds.m_releaseSplash },
            { "Sounds/ReelLoop.wav", &sounds.m_reelLoop },
            { "Sounds/BirdsMorningFar.wav", &sounds.m_birds }, // 鳥の声は遠い版（plan_bird_calls.md の B2。LT の make_sounds_far.py）
            { "Sounds/InsectsNight.wav", &sounds.m_insects },
            { "Sounds/KajikaFrog.wav", &sounds.m_frogs },
            { "Sounds/FireCrackle.wav", &sounds.m_fireCrackle },
            { "Sounds/FireSizzle.wav", &sounds.m_fireSizzle },
            { "Sounds/RainLoop.wav", &sounds.m_rain },
            { "Sounds/RainOnTarp.wav", &sounds.m_rainOnTarp },
            { "Sounds/WindTrees.wav", &sounds.m_wind },
            { "Sounds/WaterfallBig.wav", &sounds.m_waterfallBig },
            { "Sounds/WaterfallSmall.wav", &sounds.m_waterfallSmall },
            { "Sounds/TentZipper.wav", &sounds.m_tentZipper },
            { "Sounds/ChairCreak.wav", &sounds.m_chairCreak },
            { "Sounds/PageTurn.wav", &sounds.m_pageTurn },
            { "Sounds/FlashlightOn.wav", &sounds.m_flashlightOn },
            { "Sounds/FlashlightOff.wav", &sounds.m_flashlightOff },
            { "Sounds/OwlHootFar.wav", &sounds.m_owl },
        };
        AddNumbered(list, sounds.m_stepSoil, "StepSoil");
        AddNumbered(list, sounds.m_stepLeaves, "StepLeaves");
        AddNumbered(list, sounds.m_stepStone, "StepStone");
        AddNumbered(list, sounds.m_stepWater, "StepWater");
        AddNumbered(list, sounds.m_fishSplash, "FishSplash");
        AddNumbered(list, sounds.m_dayBirds, "DayBird", "Far");
        AddNumbered(list, sounds.m_woodpecker, "Woodpecker", "Far");
        return list;
    }
} // namespace

std::vector<Engine::AssetRequest> GameSounds::CollectPreloadRequests() {
    GameSounds names;
    std::vector<Engine::AssetRequest> requests;
    for (const auto& [path, member] : ListSounds(names)) {
        requests.push_back({ .m_kind = Engine::AssetRequestKind::Sound, .m_path = std::filesystem::path(path) });
    }
    return requests;
}

GameSounds GameSounds::Load(Engine::AssetManager& assetManager) {
    GameSounds sounds;
    for (const auto& [path, member] : ListSounds(sounds)) {
        *member = assetManager.LoadSound(std::filesystem::path(path));
    }
    return sounds;
}

const GameSounds::Clip& GameSounds::GetFootstep(FootstepSurface surface, std::uint32_t variant) const {
    const std::size_t index = variant % kStepVariants;
    switch (surface) {
    case FootstepSurface::Leaves:
        return m_stepLeaves[index];
    case FootstepSurface::Stone:
        return m_stepStone[index];
    case FootstepSurface::Water:
        return m_stepWater[index];
    case FootstepSurface::Soil:
        break;
    }
    return m_stepSoil[index];
}
