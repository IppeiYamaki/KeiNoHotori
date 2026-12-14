#pragma once

#include <memory>
#include <vector>

#include "Engine/Scene/Component.h"
#include "Engine/Scene/GameObjectHandle.h"
#include "Game/River/RiverSoundSpots.h"

namespace Engine {
    class SoundClip;
} // namespace Engine

struct SceneryTuning;

/// @brief 川のざわめきを、川に沿った数か所の 3D の音で鳴らす（F2 の段 f の f3。空の GameObject に付ける）。
/// @note  置き場所ごとに子の GameObject を作り、3D でループする AudioSource を付ける。音量は「置き場所の倍率 × つまみの川の音量」を毎フレーム当てる。
class RiverAmbience final : public Engine::Component {
public:
    static constexpr float kMinDistance = 4.0f;  ///< これより近いと減らない（m）
    static constexpr float kMaxDistance = 45.0f; ///< ここで聞こえなくなる（m）

    /// @brief 置き場所ごとに音を作る（AddComponent の直後に呼ぶ）。
    /// @param spots  置き場所（RiverSoundSpots::Compute）
    /// @param clip   川のざわめき（nullptr なら何も作らない）
    /// @param tuning つまみ（借用。SceneFlow が持ち、Scene より長く生きる。nullptr なら既定の音量）
    void Setup(const std::vector<RiverSoundSpot>& spots, std::shared_ptr<const Engine::SoundClip> clip, const SceneryTuning* tuning);

private:
    void Update(float deltaTime) override;

    /// @brief 1 か所の音。
    struct Emitter final {
        Engine::GameObjectHandle m_object;
        float m_volume = 0.0f; ///< 置き場所の倍率
    };

    std::vector<Emitter> m_emitters;
    const SceneryTuning* m_tuning = nullptr;
};
