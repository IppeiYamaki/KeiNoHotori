#include "Engine/Scene/Components/ParticleEmitter.h"

#include <algorithm>
#include <cmath>

#include "Engine/Render/RenderQueue.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Math/FiniteChecks.h"
#include "Engine/Utility/Math/MathConstants.h"
#include "Engine/Utility/Math/Quaternion.h"

#include "Engine/Scene/Reflection/ComponentRegistration.h"

#if ENGINE_DEBUG_TOOLS
#include "Engine/Scene/DebugCode.h"
#endif

namespace {
    /// @brief インスペクターの欄の範囲と速さ。寿命は 0 より大きくないとセッターがアサートで止まるので、範囲の下を 0 にしない。
    constexpr float kMaxEmissionRate = 10000.0f;
    constexpr float kEmissionRateDragSpeed = 0.1f;
    constexpr float kMinLifetime = 0.01f;
    constexpr float kMaxLifetime = 60.0f;
    constexpr float kMaxSpeed = 100.0f;
    constexpr float kConeAngleDragSpeedDegrees = 0.5f;
    constexpr float kMaxRadius = 100.0f;
    constexpr float kMaxDamping = 100.0f;
    constexpr float kMaxSize = 100.0f;
    constexpr float kDragSpeed = 0.01f;
} // namespace

namespace Engine {
    namespace {
        /// @brief PCG32 の増分（奇数。1 つの列だけを使う）。
        constexpr std::uint64_t kRandomIncrement = 1442695040888963407ull;
        constexpr std::uint64_t kRandomMultiplier = 6364136223846793005ull;

        /// @brief 幅 [min, max] の中の値（u は 0 以上 1 未満）。
        [[nodiscard]] float Between(float min, float max, float u) { return min + (max - min) * u; }
    } // namespace

    ParticleEmitter::ParticleEmitter() {
        SetSeed(m_seed);
        // 描く値の列の場所が、Emit で動かないように、最大の数の分を取っておく
        m_instances.reserve(m_maxParticles);
    }

    ParticleEmitter::~ParticleEmitter() = default;

    void ParticleEmitter::SetEmissionRate(float particlesPerSecond) {
        const bool isValid = particlesPerSecond >= 0.0f && std::isfinite(particlesPerSecond);
        ENGINE_ASSERT(isValid, "Emission rate must be finite and not negative.");
        if (isValid) {
            m_emissionRate = particlesPerSecond;
        }
    }

    void ParticleEmitter::SetLifetime(float minSeconds, float maxSeconds) {
        // 寿命 0 の粒は年の割合（年 ÷ 寿命）が作れないので受け付けない
        const bool isValid = minSeconds > 0.0f && minSeconds <= maxSeconds && std::isfinite(maxSeconds);
        ENGINE_ASSERT(isValid, "Lifetime must be finite and 0 < min <= max.");
        if (isValid) {
            m_minLifetime = minSeconds;
            m_maxLifetime = maxSeconds;
        }
    }

    void ParticleEmitter::SetSpeed(float minSpeed, float maxSpeed) {
        const bool isValid = minSpeed >= 0.0f && minSpeed <= maxSpeed && std::isfinite(maxSpeed);
        ENGINE_ASSERT(isValid, "Speed must be finite and 0 <= min <= max.");
        if (isValid) {
            m_minSpeed = minSpeed;
            m_maxSpeed = maxSpeed;
        }
    }

    void ParticleEmitter::SetConeAngle(float radians) {
        const bool isValid = radians >= 0.0f && radians <= Math::kPi;
        ENGINE_ASSERT(isValid, "Cone angle must be in [0, pi].");
        if (isValid) {
            m_coneAngle = radians;
        }
    }

    void ParticleEmitter::SetSpawnRadius(float radius) {
        const bool isValid = radius >= 0.0f && std::isfinite(radius);
        ENGINE_ASSERT(isValid, "Spawn radius must be finite and not negative.");
        if (isValid) {
            m_spawnRadius = radius;
        }
    }

    void ParticleEmitter::SetAcceleration(const Vector3& acceleration) {
        const bool isValid = IsFinite(acceleration);
        ENGINE_ASSERT(isValid, "Acceleration must be finite.");
        if (isValid) {
            m_acceleration = acceleration;
        }
    }

    void ParticleEmitter::SetDamping(float damping) {
        const bool isValid = damping >= 0.0f && std::isfinite(damping);
        ENGINE_ASSERT(isValid, "Damping must be finite and not negative.");
        if (isValid) {
            m_damping = damping;
        }
    }

    void ParticleEmitter::SetStartSize(float size) {
        const bool isValid = size >= 0.0f && std::isfinite(size);
        ENGINE_ASSERT(isValid, "Particle size must be finite and not negative.");
        if (isValid) {
            m_startSize = size;
        }
    }

    void ParticleEmitter::SetEndSize(float size) {
        const bool isValid = size >= 0.0f && std::isfinite(size);
        ENGINE_ASSERT(isValid, "Particle size must be finite and not negative.");
        if (isValid) {
            m_endSize = size;
        }
    }

    void ParticleEmitter::SetStartColor(const Vector4& color) {
        const bool isValid = IsFinite(color);
        ENGINE_ASSERT(isValid, "Particle color must be finite.");
        if (isValid) {
            m_startColor = color;
        }
    }

    void ParticleEmitter::SetEndColor(const Vector4& color) {
        const bool isValid = IsFinite(color);
        ENGINE_ASSERT(isValid, "Particle color must be finite.");
        if (isValid) {
            m_endColor = color;
        }
    }

    void ParticleEmitter::SetMaxParticles(std::uint32_t maxParticles) {
        const bool isValid = maxParticles >= 1 && maxParticles <= kMaxParticleLimit;
        ENGINE_ASSERT(isValid, "Max particles must be in [1, kMaxParticleLimit].");
        if (!isValid) {
            return;
        }
        m_maxParticles = maxParticles;
        m_particles.reserve(maxParticles);
        m_instances.reserve(maxParticles);
        // 減らしたら、列の後ろの粒から消す
        if (m_particles.size() > maxParticles) {
            m_particles.resize(maxParticles);
            RebuildInstances();
        }
    }

    void ParticleEmitter::SetSeed(std::uint32_t seed) {
        m_seed = seed;
        // PCG32 の種の入れ方（状態を 0 から 1 歩進め、種を足して、もう 1 歩進める）
        m_randomState = 0;
        static_cast<void>(NextRandom());
        m_randomState += seed;
        static_cast<void>(NextRandom());
    }

    void ParticleEmitter::Stop() {
        m_isPlaying = false;
        m_emissionAccumulator = 0.0f;
    }

    void ParticleEmitter::Emit(std::uint32_t count) {
        Spawn(count);
        RebuildInstances();
    }

    void ParticleEmitter::Clear() {
        m_particles.clear();
        m_instances.clear();
        m_emissionAccumulator = 0.0f;
    }

    void ParticleEmitter::Submit(RenderQueue& queue) const {
        if (m_instances.empty()) {
            return;
        }
        ParticleItem item;
        item.m_particles = m_instances;
        item.m_texture = m_texture.get();
        item.m_blendMode = m_blendMode;
        item.m_origin = GetTransform().GetWorldPosition();
        item.m_layer = m_layer;
        item.m_orderInLayer = m_orderInLayer;
        queue.SubmitParticles(item);
    }

    void ParticleEmitter::LateUpdate(float deltaTime) {
        // 粒を進める。寿命を越えた粒は、後ろの粒と入れ替えて消す（順は保たない）
        const float dampingFactor = 1.0f / (1.0f + m_damping * deltaTime);
        for (std::size_t i = 0; i < m_particles.size();) {
            Particle& particle = m_particles[i];
            particle.m_age += deltaTime;
            if (particle.m_age >= particle.m_lifetime) {
                particle = m_particles.back();
                m_particles.pop_back();
                continue;
            }
            particle.m_velocity = (particle.m_velocity + m_acceleration * deltaTime) * dampingFactor;
            particle.m_position += particle.m_velocity * deltaTime;
            ++i;
        }

        // 毎秒の数で出す（端数はためて、次のフレームに出す）。出した粒は、このフレームには進めない（出した所に描く）
        if (m_isPlaying) {
            m_emissionAccumulator += m_emissionRate * deltaTime;
            const float whole = std::floor(m_emissionAccumulator);
            m_emissionAccumulator -= whole;
            Spawn(static_cast<std::uint32_t>(std::min(whole, static_cast<float>(kMaxParticleLimit))));
        }
        RebuildInstances();
    }

    void ParticleEmitter::OnDisable() { Clear(); }

    void ParticleEmitter::Spawn(std::uint32_t count) {
        const std::size_t room = m_maxParticles > m_particles.size() ? m_maxParticles - m_particles.size() : 0;
        const std::size_t spawnCount = std::min<std::size_t>(count, room);
        if (spawnCount == 0) {
            return;
        }
        const Transform& transform = GetTransform();
        const Vector3 origin = transform.GetWorldPosition();
        const Quaternion rotation = transform.GetWorldRotation();
        const float cosCone = std::cos(m_coneAngle);
        for (std::size_t n = 0; n < spawnCount; ++n) {
            Particle particle;
            // 出す所: 球の中の一様な点（箱の中の点を選び、球の外なら選び直す。16 回で入らなければ中心）
            if (m_spawnRadius > 0.0f) {
                for (int attempt = 0; attempt < 16; ++attempt) {
                    const Vector3 candidate(NextRandom() * 2.0f - 1.0f, NextRandom() * 2.0f - 1.0f, NextRandom() * 2.0f - 1.0f);
                    if (candidate.LengthSquared() <= 1.0f) {
                        particle.m_position = candidate * m_spawnRadius;
                        break;
                    }
                }
            }
            particle.m_position += origin;
            // 向き: 局所の +Y の周りの円錐の中の一様な向き（球の帽子の上の一様な点。cos の幅 [cos(半角), 1] で選ぶ）
            const float cosTheta = Between(1.0f, cosCone, NextRandom());
            const float sinTheta = std::sqrt(std::max(0.0f, 1.0f - cosTheta * cosTheta));
            const float phi = NextRandom() * 2.0f * Math::kPi;
            const Vector3 localDirection(sinTheta * std::cos(phi), cosTheta, sinTheta * std::sin(phi));
            const float speed = Between(m_minSpeed, m_maxSpeed, NextRandom());
            particle.m_velocity = rotation.Rotate(localDirection) * speed;
            particle.m_lifetime = Between(m_minLifetime, m_maxLifetime, NextRandom());
            m_particles.push_back(particle);
        }
    }

    void ParticleEmitter::RebuildInstances() {
        m_instances.resize(m_particles.size());
        for (std::size_t i = 0; i < m_particles.size(); ++i) {
            const Particle& particle = m_particles[i];
            const float t = std::clamp(particle.m_age / particle.m_lifetime, 0.0f, 1.0f);
            ParticleInstance& instance = m_instances[i];
            instance.m_position = particle.m_position;
            instance.m_size = m_startSize + (m_endSize - m_startSize) * t;
            instance.m_color = m_startColor + (m_endColor - m_startColor) * t;
        }
    }

    float ParticleEmitter::NextRandom() {
        const std::uint64_t old = m_randomState;
        m_randomState = old * kRandomMultiplier + kRandomIncrement;
        const std::uint32_t xorShifted = static_cast<std::uint32_t>(((old >> 18u) ^ old) >> 27u);
        const std::uint32_t rotation = static_cast<std::uint32_t>(old >> 59u);
        const std::uint32_t value = (xorShifted >> rotation) | (xorShifted << ((0u - rotation) & 31u));
        // 上位 24 ビットを [0, 1) の float にする（float の仮数に収まるので、1 にならない）
        return static_cast<float>(value >> 8) * (1.0f / 16777216.0f);
    }

    void ParticleEmitter::Describe(TypeBuilder<ParticleEmitter>& t) {
        // 粒のテクスチャ（資産の欄。エンジン化の E2 ②）
        t.Property("texture", [](const ParticleEmitter& emitter) { return emitter.m_texture; }, &ParticleEmitter::SetTexture).Label("テクスチャ", "Texture").Code("SetTexture");
        // 再生中は、その瞬間の状態なので保存しない（コードとしてコピーは、止めていれば BuildDebugCode が Stop() をその瞬間の行に出す）
        t.Property("playing", &ParticleEmitter::IsPlaying,
             [](ParticleEmitter& emitter, bool isPlaying) {
                 if (isPlaying) {
                     emitter.Play();
                 }
                 else {
                     emitter.Stop();
                 }
             })
            .Label("再生中", "Playing")
            .NotSaved();
        // 今の粒の数は読むだけ（書く関数は呼ばれない）
        t.Property("particleCount", &ParticleEmitter::GetParticleCount, [](ParticleEmitter&, std::uint32_t) {}).Label("粒の数", "Particle count").ReadOnly();
        ENGINE_PROPERTY(t, "emissionRate", GetEmissionRate, SetEmissionRate).Label("毎秒の数", "Emission rate").Speed(kEmissionRateDragSpeed).DragRange(0.0, kMaxEmissionRate).Min(0.0);
        // 寿命と速さの幅は、2 つ組のセッターに片方ずつ入れる。下を上より大きくしたら上を、上を下より小さくしたら下を一緒に動かす
        // （読み込みの途中でも下 ≤ 上を崩さず、セッターのアサートに当たらないように）
        t.Property("minLifetime", &ParticleEmitter::GetMinLifetime,
             [](ParticleEmitter& emitter, float minLifetime) { emitter.SetLifetime(minLifetime, std::max(emitter.GetMaxLifetime(), minLifetime)); })
            .Label("寿命の下", "Min lifetime")
            .Speed(kDragSpeed)
            .DragRange(kMinLifetime, kMaxLifetime).MinExclusive(0.0)
            .Code("SetLifetime({minLifetime}, {maxLifetime})");
        t.Property("maxLifetime", &ParticleEmitter::GetMaxLifetime,
             [](ParticleEmitter& emitter, float maxLifetime) { emitter.SetLifetime(std::min(emitter.GetMinLifetime(), maxLifetime), maxLifetime); })
            .Label("寿命の上", "Max lifetime")
            .Speed(kDragSpeed)
            .DragRange(kMinLifetime, kMaxLifetime).MinExclusive(0.0)
            .Code("SetLifetime({minLifetime}, {maxLifetime})");
        t.Property("minSpeed", &ParticleEmitter::GetMinSpeed, [](ParticleEmitter& emitter, float minSpeed) { emitter.SetSpeed(minSpeed, std::max(emitter.GetMaxSpeed(), minSpeed)); })
            .Label("速さの下", "Min speed")
            .Speed(kDragSpeed)
            .DragRange(0.0, kMaxSpeed).Min(0.0)
            .Code("SetSpeed({minSpeed}, {maxSpeed})");
        t.Property("maxSpeed", &ParticleEmitter::GetMaxSpeed, [](ParticleEmitter& emitter, float maxSpeed) { emitter.SetSpeed(std::min(emitter.GetMinSpeed(), maxSpeed), maxSpeed); })
            .Label("速さの上", "Max speed")
            .Speed(kDragSpeed)
            .DragRange(0.0, kMaxSpeed).Min(0.0)
            .Code("SetSpeed({minSpeed}, {maxSpeed})");
        // 円錐の角の範囲の上は、セッターの上と同じ float の π にする（度の 180 を倍精度でラジアンにすると float の π より少し小さくなり、π で保存した値が
        // 読み込みの範囲の確かめで外れるため）
        ENGINE_PROPERTY(t, "coneAngle", GetConeAngle, SetConeAngle).Label("円錐の角", "Cone angle").Angle(kConeAngleDragSpeedDegrees).Range(0.0, Math::kPi);
        ENGINE_PROPERTY(t, "spawnRadius", GetSpawnRadius, SetSpawnRadius).Label("出す所の半径", "Spawn radius").Speed(kDragSpeed).DragRange(0.0, kMaxRadius).Min(0.0);
        ENGINE_PROPERTY(t, "acceleration", GetAcceleration, SetAcceleration).Label("加速度", "Acceleration");
        ENGINE_PROPERTY(t, "damping", GetDamping, SetDamping).Label("減衰", "Damping").Speed(kDragSpeed).DragRange(0.0, kMaxDamping).Min(0.0);
        ENGINE_PROPERTY(t, "startSize", GetStartSize, SetStartSize).Label("始めの大きさ", "Start size").Speed(kDragSpeed).DragRange(0.0, kMaxSize).Min(0.0);
        ENGINE_PROPERTY(t, "endSize", GetEndSize, SetEndSize).Label("終わりの大きさ", "End size").Speed(kDragSpeed).DragRange(0.0, kMaxSize).Min(0.0);
        // 色の欄は RGBA を 1 つの欄で直す（欄では 0〜1 に収まる。1 を超える色はコードとファイルで入れる）
        ENGINE_PROPERTY(t, "startColor", GetStartColor, SetStartColor).Label("始めの色", "Start color").Color();
        ENGINE_PROPERTY(t, "endColor", GetEndColor, SetEndColor).Label("終わりの色", "End color").Color();
        ENGINE_PROPERTY(t, "blendMode", GetBlendMode, SetBlendMode)
            .Label("混ぜ方", "Blend mode")
            .Enum({ EnumItem(ParticleBlendMode::Additive, "Additive", "Additive", "Additive"), EnumItem(ParticleBlendMode::AlphaBlend, "AlphaBlend", "AlphaBlend", "AlphaBlend") });
        ENGINE_PROPERTY(t, "maxParticles", GetMaxParticles, SetMaxParticles)
            .Label("最大の数", "Max particles")
            .Range(1.0, kMaxParticleLimit)
            .InspectorReadOnly()
            .Tooltip("同時に生きる粒の最大の数。インスペクターでは直さない（増やすと、Submit が借りた描く値の列の場所が動き、離した所を読む）。"
                     "コードでは Update か LateUpdate で変える",
                "Maximum number of live particles. Not editable here (growing it moves the instance list borrowed by Submit, which then reads freed memory). "
                "In code, change it in Update or LateUpdate.");
        ENGINE_PROPERTY(t, "seed", GetSeed, SetSeed).Label("乱数の種", "Seed");
        // 描画の層はどの数も並べの鍵として正しい（0 背景、100 既定、200 前景。ScreenFade は 255）ので、列挙の項目でなく 0〜255 の整数の欄にする
        t.Property("layer", [](const ParticleEmitter& c) { return static_cast<std::uint8_t>(c.GetLayer()); }, [](ParticleEmitter& c, std::uint8_t layer) { c.SetLayer(static_cast<RenderLayer>(layer)); })
            .Label("描画の層", "Render layer")
            .Tooltip("小さい層から描く（0 背景、100 既定、200 前景）", "Drawn from the smallest layer (0 background, 100 default, 200 foreground)")
            .Code("SetLayer(static_cast<Engine::RenderLayer>({layer}))");
        ENGINE_PROPERTY(t, "orderInLayer", GetOrderInLayer, SetOrderInLayer).Label("層の中の順", "Order in layer");
    }

#if ENGINE_DEBUG_TOOLS
    DebugCode ParticleEmitter::BuildDebugCode() const {
        DebugCode code;
        // 再生中かは、その瞬間の状態なので、止めていれば Stop() をコメントにして出す（表の「再生中」の欄は保存せず、セッターの名前も持たない）
        if (!m_isPlaying) {
            code.m_snapshotCalls = { "Stop()" };
        }
        return code;
    }
#endif

    ENGINE_REGISTER_COMPONENT(ParticleEmitter, "Effects");
} // namespace Engine
