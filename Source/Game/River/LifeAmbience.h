#pragma once

#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>

#include "Engine/Scene/Component.h"
#include "Engine/Scene/GameObjectHandle.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Game/Day/DayCycle.h"
#include "Game/River/CallRhythm.h"

namespace Engine {
    class SoundClip;
} // namespace Engine

/// @brief 生き物の声の種類（plan_life.md の l3）。
enum class LifeVoice : std::uint8_t {
    Birds,   ///< 朝の小鳥
    Insects, ///< 秋の夜の虫
    Frogs,   ///< 夜の川辺のカジカガエル
    Count,
};

/// @brief 時刻で替わる生き物の声（3D のループ。空の GameObject に付ける。l3）。
/// @note  鳴く所は Setup で受け、音量は DayClock の時刻から ComputeLevel で毎フレーム決める。
class LifeAmbience final : public Engine::Component {
public:
    /// @brief 声が減り始める距離と、聞こえなくなる距離（m）と、一番大きい時の音量。
    static constexpr float kMinDistance = 3.0f;
    static constexpr float kMaxDistance = 35.0f;
    static constexpr float kVolume = 0.4f; // 虫・カジカガエル。約 -3 dB（plan_sound_levels.md。ユーザーの言葉「BGMもそうだし全体的に音がでかい」。前は 0.55）
    /// @brief 鳥の声（朝の小鳥のループと、時々鳴く声）を鳴らす、聞く人からの水平の距離（m）と高さ（m）と、減り方の距離（m）。
    ///        聞く人の近くで鳴かないように、いつも遠くの木の上で鳴かせる（手の確かめの指摘 1「鳥の鳴き声はもっと遠くで鳴いているようにして」）。
    ///        30〜50 m から 60〜100 m に離した（ユーザーの言葉「鳥とかは遠くの方から聞こえてきてこの森にいるんだなって感じにしたい」。plan_bird_calls.md の B3）。
    static constexpr float kBirdNearDistance = 60.0f;
    static constexpr float kBirdFarDistance = 100.0f;
    static constexpr float kBirdHeight = 10.0f;
    static constexpr float kBirdMinDistance = 6.0f;
    static constexpr float kBirdMaxDistance = 120.0f;
    /// @brief 鳥のループを鳴らす所の数と、鳥のループの音量（plan_bird_calls.md の Q1 A・Q2 A。所は 6 → 2。合計の大きさを前の約 4 分の 1 にする計算の値:
    ///        前は 2 ×（6/30 + 6/40 + 6/50）× 0.55 ≒ 0.52、今は（6/60 + 6/80）× 0.74 ≒ 0.13。耳では測っていない）。
    static constexpr std::size_t kBirdLoopCount = 2;
    static constexpr float kBirdLoopVolume = 0.74f;
    /// @brief 時々鳴く声の、鳴く時ごとの大きさの倍率の幅と、同じ鳴く時の中で向きをずらす幅（ラジアン。B1）。
    static constexpr float kCallVolumeMin = 0.6f;
    static constexpr float kCallVolumeMax = 1.0f;
    static constexpr float kBurstAngleJitter = 0.15f;

    /// @brief 声 1 つの鳴く所。
    struct Spot final {
        LifeVoice m_voice = LifeVoice::Birds;
        Engine::Vector3 m_position;
    };

    /// @brief 時刻（時）の、声ごとの大きさの割合（0〜1。朝は鳥、夕方から夜明けまでは虫、夜は蛙）。
    [[nodiscard]] static float ComputeLevel(LifeVoice voice, float hour) {
        switch (voice) {
        case LifeVoice::Birds:
            // 夜明けから朝が一番にぎやかで、昼は少し、夕方にもう一度
            return std::max({ Window(hour, 5.0f, 10.0f, 0.7f), 0.35f * Window(hour, 9.5f, 16.5f, 0.5f), 0.5f * Window(hour, 16.0f, 18.5f, 0.5f) });
        case LifeVoice::Insects:
            return Window(hour, 17.5f, 5.5f, 1.0f);
        case LifeVoice::Frogs:
            return Window(hour, 19.0f, 3.5f, 0.8f);
        case LifeVoice::Count:
            break;
        }
        return 0.0f;
    }

    /// @brief 時刻 hour が from から to の間（日をまたいでよい）で、端の fade 時間はなめらかに上がり下がりする割合（0〜1）。
    [[nodiscard]] static float Window(float hour, float from, float to, float fade) {
        const float sinceFrom = DayCycle::WrapHour(hour - from);
        const float length = DayCycle::WrapHour(to - from);
        if (sinceFrom > length) {
            return 0.0f;
        }
        return std::clamp(std::min(sinceFrom, length - sinceFrom) / fade, 0.0f, 1.0f);
    }

    /// @brief 時々鳴く声（フクロウ・昼の鳥・キツツキ。plan_sounds.md の 26・27）。時刻の窓の中で、鳴く時と黙る時を交互にする（CallRhythm。plan_bird_calls.md の B1）。
    struct OccasionalCall final {
        std::vector<std::shared_ptr<const Engine::SoundClip>> m_clips; ///< 鳴らす音（毎回どれか 1 つ）
        float m_fromHour = 0.0f;     ///< 鳴く時刻の窓の始まり（時。日をまたいでよい）
        float m_toHour = 0.0f;       ///< 終わり
        CallPattern m_pattern;       ///< 鳴く時と黙る時（実の秒）
        float m_volume = 0.5f;
    };

    /// @brief 時々鳴く声を足す（Setup の後に呼ぶ。聞く人があれば、聞く人から kBirdNearDistance〜kBirdFarDistance 離れた向きを毎回選ぶ。
    ///        無ければ、鳥の鳴く所（LifeVoice::Birds）から毎回選ぶ）。
    void AddOccasionalCall(OccasionalCall call);

    /// @brief 鳴く所と音と時刻の持ち主を決める（AddComponent の直後に呼ぶ）。
    /// @param spots    鳴く所
    /// @param clips    声の音（LifeVoice の順。nullptr の声は鳴らさない）
    /// @param dayClock DayClock の GameObject
    void Setup(const std::vector<Spot>& spots, const std::vector<std::shared_ptr<const Engine::SoundClip>>& clips, Engine::GameObjectHandle dayClock);
    /// @brief 聞く人（カメラ）を決める（Setup の後に呼ぶ。鳥の声を、聞く人の周りの遠くに動かす）。
    void SetListener(Engine::GameObjectHandle listener) { m_listener = listener; }

private:
    void Update(float deltaTime) override;

    struct Emitter final {
        Engine::GameObjectHandle m_object;
        LifeVoice m_voice = LifeVoice::Birds;
    };

    std::vector<Emitter> m_emitters;
    Engine::GameObjectHandle m_dayClock;
    Engine::GameObjectHandle m_listener;       ///< 聞く人（無ければ鳥の声は鳴く所のまま）
    struct CallState final {
        OccasionalCall m_call;
        CallRhythm m_rhythm;        ///< 鳴く時と黙る時
        float m_angle = 0.0f;       ///< 今の鳴く時の向き（ラジアン）
        float m_distance = 0.0f;    ///< 今の鳴く時の距離（m）
        float m_volumeScale = 1.0f; ///< 今の鳴く時の大きさの倍率
    };
    std::vector<CallState> m_calls;
    std::vector<Engine::Vector3> m_callSpots;  ///< 時々鳴く声の鳴く所（鳥の鳴く所）
    Engine::GameObjectHandle m_callObject;     ///< 時々鳴く声を鳴らす 3D の所（鳴らす前に動かす）
    std::uint32_t m_random = 0x2545F491u;      ///< 乱数の状態
    ChorusRhythm m_chorus{ 0x6C8E9CF5u };      ///< 鳥のループの、にぎやかな時と静かな時（Q1 A）

    /// @brief 0 以上 1 未満の乱数。
    [[nodiscard]] float NextRandom();
};
