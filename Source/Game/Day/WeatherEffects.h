#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "Engine/Scene/Component.h"
#include "Engine/Scene/GameObjectHandle.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class SoundClip;
    class Texture;
} // namespace Engine

/// @brief 雨の見え方と音（カメラの周りに降る筋と、雨の音。空の GameObject に付ける。計画 plan_weather.md の w3・w4）。
/// @note  雨の強さは DayClock::GetRainIntensity から毎フレーム読む。降る筋は、カメラの少し上に格子に並べた ParticleEmitter が出し、
///        数は雨の強さで替える（雨よけの上の出口は止める）。音は外の雨と、雨よけ（タープ）の下の屋根を打つ音の 2 つのループを、カメラが下にいるかで混ぜる。
class WeatherEffects final : public Engine::Component {
public:
    /// @brief 降る筋を出す所の、カメラからの高さ（m）。
    static constexpr float kEmitterHeight = 7.0f;
    /// @brief 出口の格子の 1 辺の数、間（m）、出口ごとの球の半径（m）。カメラの周り約 ±13.5 m に降らせる。
    static constexpr int kGridCount = 9;
    static constexpr float kCellSpacing = 3.0f;
    static constexpr float kCellSpawnRadius = 1.8f;
    /// @brief 一番強い雨の、毎秒の筋の数（全部の出口の和）と、出口ごとに同時に生きる数の上限。
    static constexpr float kMaxEmissionRate = 5500.0f;
    static constexpr std::uint32_t kMaxParticlesPerCell = 120;
    /// @brief 雨の音の一番大きい音量。
    // 雨・タープ・風は約 -4〜5 dB 下げた（plan_sound_levels.md。ユーザーの言葉「BGMもそうだし全体的に音がでかい」。前は 0.5・0.6・0.22）
    static constexpr float kRainVolume = 0.3f;
    static constexpr float kShelterVolume = 0.35f;
    /// @brief 風の音量（晴れの時と、一番強い雨で足す分）と、雨がたき火に当たる音の一番大きい音量。
    static constexpr float kWindVolume = 0.15f;
    static constexpr float kWindRainVolume = 0.15f;
    static constexpr float kFireSizzleVolume = 0.6f;

    /// @brief 雨よけの下か（上から見た向きの付いた四角と、屋根の高さ）。
    struct Shelter final {
        Engine::Vector3 m_center; ///< 真ん中（y は地面）
        float m_halfX = 1.0f;     ///< 局所の x の半分の長さ（m）
        float m_halfZ = 1.0f;     ///< 局所の z の半分の長さ（m）
        float m_yaw = 0.0f;       ///< 左右の向き（ラジアン）
        float m_roofHeight = 2.0f;///< 屋根の、地面からの高さ（m）

        /// @brief 点が四角の中で、屋根より下か。
        [[nodiscard]] bool Contains(const Engine::Vector3& point) const;
        /// @brief 上から見て、点が四角を grow（m）だけ広げた中か（高さは見ない）。
        [[nodiscard]] bool ContainsFootprint(const Engine::Vector3& point, float grow) const;
    };

    /// @brief 時刻と天気の持ち主・カメラ・筋の絵・音を決める（AddComponent の直後に呼ぶ）。
    void Setup(Engine::GameObjectHandle dayClock, Engine::GameObjectHandle camera, std::shared_ptr<Engine::Texture> streak,
        std::shared_ptr<const Engine::SoundClip> rain, std::shared_ptr<const Engine::SoundClip> rainOnShelter);
    /// @brief 森を抜ける風（2D のループ。いつも小さく鳴らし、雨の間は少し大きくする）と、雨がたき火に当たる音の所（3D のループの AudioSource の
    ///        GameObject。雨の強さで音量を決める）を決める（plan_sounds.md の 16・28）。
    void SetAmbience(std::shared_ptr<const Engine::SoundClip> wind, Engine::GameObjectHandle fireSizzle);
    /// @brief 雨よけを決める（タープ。無ければ屋根の音は鳴らさない）。
    void SetShelter(const Shelter& shelter) { m_shelter = shelter; }

private:
    void Update(float deltaTime) override;

    Engine::GameObjectHandle m_dayClock;
    Engine::GameObjectHandle m_camera;
    std::vector<Engine::GameObjectHandle> m_emitters; ///< 降る筋の ParticleEmitter（格子の順）
    Engine::GameObjectHandle m_rainSound; ///< 外の雨の音
    Engine::GameObjectHandle m_roofSound; ///< 屋根を打つ雨の音
    Engine::GameObjectHandle m_windSound; ///< 森を抜ける風の音
    Engine::GameObjectHandle m_fireSizzle; ///< 雨がたき火に当たる音
    std::optional<Shelter> m_shelter;
    float m_shelterBlend = 0.0f;          ///< 雨よけの下の度合い（0〜1。出入りでなめらかに替える）
};
