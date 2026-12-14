#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include "Engine/Render/ParticleItem.h"
#include "Engine/Render/RenderItem.h"
#include "Engine/Scene/Component.h"
#include "Engine/Scene/IRenderable.h"
#include "Engine/Scene/Reflection/TypeBuilderFwd.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    class Texture;

    /// @brief 粒を出して CPU で動かし、カメラを向く板として描く（ParticlePass）。粒はワールドの空間に置く（出した後に GameObject が動いても、
    ///        出した粒はその場で動き続ける）。
    /// @note  出す所は GameObject の位置を中心にした球（半径 SetSpawnRadius）の中、向きは GameObject の局所の +Y の周りの円錐（半角 SetConeAngle）の中、
    ///        速さは SetSpeed の幅の中で、どれも乱数で決める（乱数は SetSeed の種から作り、同じ種と同じ deltaTime の列なら、同じ粒になる）。
    ///        LateUpdate で、粒を進め（年を足して寿命を越えた粒を消し、速度に加速度を足して減衰を掛け、位置を進める）、再生中なら毎秒の数で出し
    ///        （端数はためる）、描く値（大きさと色は、始めと終わりの値を年の割合で線形に混ぜる）を作り直す。Submit は、その描く値を借りて積む。
    ///        無効になったら、粒を全部消す（有効に戻したときに、止まっていた粒が残らないように）。
    ///        出した数が最大の数に着いたら、それ以上は出さない（毎秒の数の分も、Emit の分も捨てる）。
    ///        描く値の列は、最大の数の分を先に取っておく（Submit が貸した列の場所が、Emit で動かないように）。ただし、Submit の後、そのフレームの描画
    ///        までの間（Game と Component の OnDebugGui、インスペクターの「最大の数」の欄など）に、SetMaxParticles で最大の数を増やすと、列の場所が動くので、そのフレームの絵が壊れる
    ///        （増やすのは Update か LateUpdate で行う）。
    class ParticleEmitter final : public Component, public IRenderable {
    public:
        /// @brief SetMaxParticles に渡せる最大の数。
        static constexpr std::uint32_t kMaxParticleLimit = 65536;

        ParticleEmitter();
        ~ParticleEmitter() override;

        /// @brief 欄の表（再生中、粒の数、毎秒の数、寿命、速さ、円錐の角、出す所の半径、加速度、減衰、大きさ、色、混ぜ方、最大の数、種、層と順。インスペクター、
        ///        コードとしてコピー、保存に使う。エンジン化の E1）。
        static void Describe(TypeBuilder<ParticleEmitter>& t);

        /// @brief 毎秒に出す数（0 以上の有限の値。0 なら Emit の分だけ出す）。既定 20。
        void SetEmissionRate(float particlesPerSecond);
        [[nodiscard]] float GetEmissionRate() const { return m_emissionRate; }

        /// @brief 寿命の幅（秒。0 < min <= max の有限の値）。粒ごとに、幅の中から乱数で選ぶ。既定 1〜1.5。
        void SetLifetime(float minSeconds, float maxSeconds);
        [[nodiscard]] float GetMinLifetime() const { return m_minLifetime; }
        [[nodiscard]] float GetMaxLifetime() const { return m_maxLifetime; }

        /// @brief 出す速さの幅（m/s。0 <= min <= max の有限の値）。既定 1〜2。
        void SetSpeed(float minSpeed, float maxSpeed);
        [[nodiscard]] float GetMinSpeed() const { return m_minSpeed; }
        [[nodiscard]] float GetMaxSpeed() const { return m_maxSpeed; }

        /// @brief 出す向きの円錐の半角（ラジアン。0〜π。0 なら局所の +Y へまっすぐ、π なら全部の向き）。既定 0.4。
        void SetConeAngle(float radians);
        [[nodiscard]] float GetConeAngle() const { return m_coneAngle; }

        /// @brief 出す所の球の半径（ワールドの長さ。0 以上の有限の値。0 なら GameObject の位置から出す）。既定 0。
        void SetSpawnRadius(float radius);
        [[nodiscard]] float GetSpawnRadius() const { return m_spawnRadius; }

        /// @brief 粒の加速度（ワールドの向き。m/s²。有限の値。重力なら (0, -9.8, 0)）。既定 0。
        void SetAcceleration(const Vector3& acceleration);
        [[nodiscard]] const Vector3& GetAcceleration() const { return m_acceleration; }

        /// @brief 速度の減衰の強さ（毎秒。0 以上の有限の値）。毎フレーム、速度に 1 / (1 + 減衰 × deltaTime) を掛ける（Rigidbody と同じ式）。既定 0。
        void SetDamping(float damping);
        [[nodiscard]] float GetDamping() const { return m_damping; }

        /// @brief 出したときと、寿命の終わりの、板の 1 辺の長さ（ワールドの長さ。0 以上の有限の値）。既定 0.2 → 0.2。
        void SetStartSize(float size);
        void SetEndSize(float size);
        [[nodiscard]] float GetStartSize() const { return m_startSize; }
        [[nodiscard]] float GetEndSize() const { return m_endSize; }

        /// @brief 出したときと、寿命の終わりの色（RGBA。乗算済みでないアルファ。有限の値。RGB は 1 を超えてもよい）。既定 白 → 白の A 0。
        void SetStartColor(const Vector4& color);
        void SetEndColor(const Vector4& color);
        [[nodiscard]] const Vector4& GetStartColor() const { return m_startColor; }
        [[nodiscard]] const Vector4& GetEndColor() const { return m_endColor; }

        /// @brief 混ぜ方（加算かアルファ）。既定は加算。
        void SetBlendMode(ParticleBlendMode mode) { m_blendMode = mode; }
        [[nodiscard]] ParticleBlendMode GetBlendMode() const { return m_blendMode; }

        /// @brief 粒のテクスチャ（RGBA × 粒の色で描く。nullptr なら、ParticlePass が持つ丸い粒）。既定 nullptr。
        void SetTexture(std::shared_ptr<Texture> texture) { m_texture = std::move(texture); }
        [[nodiscard]] const Texture* FindTexture() const { return m_texture.get(); }

        /// @brief 同時に生きる粒の最大の数（1〜kMaxParticleLimit）。今の数より小さくしたら、列の後ろの粒から消す（消した粒で列を詰めるので、
        ///        出した順とは限らない）。既定 1,000。
        void SetMaxParticles(std::uint32_t maxParticles);
        [[nodiscard]] std::uint32_t GetMaxParticles() const { return m_maxParticles; }

        /// @brief 乱数の種。乱数の列を、この種の初めに戻す。既定 1。
        void SetSeed(std::uint32_t seed);
        [[nodiscard]] std::uint32_t GetSeed() const { return m_seed; }

        /// @brief 描画の層と、同じ層の中の順（RenderQueue の粒の列の並べ替えに使う）。
        void SetLayer(RenderLayer layer) { m_layer = layer; }
        void SetOrderInLayer(std::uint16_t orderInLayer) { m_orderInLayer = orderInLayer; }
        [[nodiscard]] RenderLayer GetLayer() const { return m_layer; }
        [[nodiscard]] std::uint16_t GetOrderInLayer() const { return m_orderInLayer; }

        /// @brief 毎秒の数で出し始める（出した粒はそのまま）。既定は再生中。
        void Play() { m_isPlaying = true; }

        /// @brief 毎秒の数で出すのをやめる。出した粒は寿命まで動く（ためた端数は捨てる）。
        void Stop();
        [[nodiscard]] bool IsPlaying() const { return m_isPlaying; }

        /// @brief count 個をすぐに出す（最大の数で止める。再生中でなくても出す）。描く値も作り直す（そのフレームの Submit から描かれる）。
        /// @note  Update で呼ぶと、そのフレームの LateUpdate で deltaTime 分だけ進んでから描かれる（毎秒の数で出した粒は、出した所に描かれる）。
        ///        寿命が deltaTime より短い粒は、描かれずに消える。
        void Emit(std::uint32_t count);

        /// @brief 粒を全部消す（ためた端数も捨てる）。
        void Clear();

        /// @brief 今生きている粒の数。
        [[nodiscard]] std::uint32_t GetParticleCount() const { return static_cast<std::uint32_t>(m_particles.size()); }

        /// @brief 今の粒の描く値（LateUpdate と Emit で作り直す。借用。次に作り直すまで有効）。
        [[nodiscard]] std::span<const ParticleInstance> GetInstances() const { return m_instances; }

        /// @brief 粒があれば、描く値を借りて ParticleItem を 1 つ積む（出す物の位置は GameObject の位置）。
        void Submit(RenderQueue& queue) const override;

    private:
        /// @brief 粒 1 つの動く値。
        struct Particle {
            Vector3 m_position;
            Vector3 m_velocity;
            float m_age = 0.0f;
            float m_lifetime = 1.0f;
        };

        void LateUpdate(float deltaTime) override;
        void OnDisable() override;

#if ENGINE_DEBUG_TOOLS
        /// @brief 欄の表で書けない物だけを出す（止めていれば Stop() を、その瞬間の状態として m_snapshotCalls に入れる。テクスチャがあれば、
        ///        コードにできない値として m_comments に入れる。値の行は欄の表 Describe が出す。エンジン化の E1）。
        [[nodiscard]] DebugCode BuildDebugCode() const override;
#endif

        /// @brief count 個を出す（最大の数で止める）。描く値は作り直さない。
        void Spawn(std::uint32_t count);

        /// @brief 粒の今の値から、描く値（m_instances）を作り直す。
        void RebuildInstances();

        /// @brief 0 以上 1 未満の乱数（PCG32 の上位 24 ビット）。
        [[nodiscard]] float NextRandom();

        float m_emissionRate = 20.0f;
        float m_minLifetime = 1.0f;
        float m_maxLifetime = 1.5f;
        float m_minSpeed = 1.0f;
        float m_maxSpeed = 2.0f;
        float m_coneAngle = 0.4f;
        float m_spawnRadius = 0.0f;
        Vector3 m_acceleration;
        float m_damping = 0.0f;
        float m_startSize = 0.2f;
        float m_endSize = 0.2f;
        Vector4 m_startColor = { 1.0f, 1.0f, 1.0f, 1.0f };
        Vector4 m_endColor = { 1.0f, 1.0f, 1.0f, 0.0f };
        ParticleBlendMode m_blendMode = ParticleBlendMode::Additive;
        std::shared_ptr<Texture> m_texture;
        std::uint32_t m_maxParticles = 1000;
        std::uint32_t m_seed = 1;
        std::uint64_t m_randomState = 0; ///< PCG32 の状態（SetSeed で種から作る）
        RenderLayer m_layer = RenderLayer::Default;
        std::uint16_t m_orderInLayer = 0;
        bool m_isPlaying = true;
        float m_emissionAccumulator = 0.0f;        ///< 毎秒の数で出す分の、まだ出していない端数
        std::vector<Particle> m_particles;         ///< 生きている粒（順は保たない。消すときは後ろと入れ替える）
        std::vector<ParticleInstance> m_instances; ///< 描く値（m_particles と同じ順。Submit が借りて積む）
    };
} // namespace Engine
