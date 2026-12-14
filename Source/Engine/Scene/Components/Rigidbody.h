#pragma once

#include "Engine/Scene/Component.h"
#include "Engine/Scene/Reflection/TypeBuilderFwd.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class PhysicsSystem;

    /// @brief 物理で動かす物体。PhysicsSystem が固定ステップごとに、重力と減衰をかけて、速度で位置を、角速度で回転を進める。
    ///        ほかの Collider と重なったら、接点ごとに押し戻し、近づく速度を消して、摩擦と跳ね返りを付ける（物体は傾き、転がり、倒れる）。
    /// @note  回転の慣性と重心は、同じ GameObject の Trigger でない Collider の形から作る（同じ密度として、体積で質量を分ける）。
    ///        Collider が無ければ、接触で回らない（コードで決めた角速度では回る）。重心は SetCenterOfMass で決めることもできる。
    ///        立っていてほしい物（人の形のカプセルなど）は、SetFreezeRotation で回転を止める（止めた軸のまわりには、接触でも回らない）。
    ///        Kinematic にすると、物理では動かさない（重力も速度も使わず、押し戻されもしない）。動かすときは、コードで Transform を動かす。
    ///        Kinematic の物の速さ（前の固定ステップからの位置と回転の変わり）は、接触の摩擦と押しに使う（動く床に載った物が運ばれる）。
    ///        一度に遠くへ動かすときは Teleport を使う（使わないと、とても速く動いた物として、載っている物を飛ばす）。
    ///        止まった物は眠る（速さと角速度が小さいまま SetSleepDelay の時間が過ぎると、接触でつながった物ごと、物理で動かさなくなる）。
    ///        眠った物は、起きた物とぶつかる、動いている Kinematic の物に触れる、深くめり込む、SetVelocity などのセッター、コードでの Transform の
    ///        書き換え、同じ GameObject や触れている静的な Collider の形や値を変える、接触の相手が無くなる、重力を変えるときに起きる。
    ///        眠っている間も、接触のコールバック（OnCollisionStay）は続く。
    ///        親が動くと、その動きに加えて速度の分だけ動き、回る（速度と角速度は、親に対する動きになる）。
    ///        そのため、Rigidbody を付けた GameObject の子孫には Rigidbody を付けない。1 つの GameObject に付ける Rigidbody は 1 つだけにする
    ///        （当たり判定は、最初に見つかった Rigidbody で静的かどうかを決める）。
    ///        当たり判定の形は、同じ GameObject に Collider を付ける（子の GameObject の Collider は、一緒に動いても静的として扱う。Collider の説明を参照）。
    class Rigidbody final : public Component {
    public:
        Rigidbody();
        ~Rigidbody() override;

        /// @brief 欄の表（質量、減衰、回転の減衰、重力、Kinematic、回転の止め、眠らせるか、眠るまでの時間、重心、速度、角速度。インスペクター、
        ///        コードとしてコピー、保存に使う。エンジン化の E1）。
        static void Describe(TypeBuilder<Rigidbody>& t);

        /// @brief 重心の速度（ワールドの向き。メートル毎秒）。有限でない値は受け付けない。眠っていれば起こす。
        void SetVelocity(const Vector3& velocity);
        [[nodiscard]] const Vector3& GetVelocity() const { return m_velocity; }

        /// @brief 角速度（ワールドの向きの軸 × ラジアン毎秒。Quaternion::FromAxisAngle と同じ向きに回る）。有限でない値は受け付けない。眠っていれば起こす。
        /// @note  回転を止めた軸の成分は、次の固定ステップで 0 になる。
        void SetAngularVelocity(const Vector3& angularVelocity);
        [[nodiscard]] const Vector3& GetAngularVelocity() const { return m_angularVelocity; }

        /// @brief 質量（キログラム。0 より大きい有限の値）。重力での落ち方には影響しない。
        /// @note  物体どうしがぶつかったとき、押し戻しの量と速度の変わり方を、質量と慣性で分ける（重いほうが動きにくい）。
        void SetMass(float mass);
        [[nodiscard]] float GetMass() const { return m_mass; }

        /// @brief 重力を受けるか。眠っていれば起こす。
        void SetGravityEnabled(bool isGravityEnabled);
        [[nodiscard]] bool IsGravityEnabled() const { return m_isGravityEnabled; }

        /// @brief Kinematic にするか。Kinematic の物体は物理では動かさない（速度は保ったまま、位置を変えない。押し戻されもしない）。
        /// @note  押し戻しでは動かない物として扱い、相手だけを動かす。静的な Collider に押し付けた物体は、静的な Collider を後に解くので、
        ///        Kinematic の物体のほうが物体に重なることがある（押し潰さないようにする）。
        void SetKinematic(bool isKinematic);
        [[nodiscard]] bool IsKinematic() const { return m_isKinematic; }

        /// @brief 速度の減衰の強さ（毎秒。0 以上の有限の値。0 なら減衰しない）。
        /// @note  固定ステップごとに速度に 1 / (1 + 減衰 × 間隔) を掛けるので、1 秒で速度はおよそ e^(-減衰) 倍になる。
        void SetLinearDamping(float linearDamping);
        [[nodiscard]] float GetLinearDamping() const { return m_linearDamping; }

        /// @brief 角速度の減衰の強さ（毎秒。0 以上の有限の値。既定は 0.05）。式は SetLinearDamping と同じ。
        void SetAngularDamping(float angularDamping);
        [[nodiscard]] float GetAngularDamping() const { return m_angularDamping; }

        /// @brief ワールドの X / Y / Z 軸のまわりの回転を止めるか（軸ごと）。止めた軸のまわりには、接触でも角速度でも回らない。
        void SetFreezeRotation(bool freezeX, bool freezeY, bool freezeZ);

        /// @brief すべての軸の回転を止めるか（Rigidbody を回さない）。
        void SetFreezeRotation(bool freeze) { SetFreezeRotation(freeze, freeze, freeze); }

        [[nodiscard]] bool IsRotationFrozenX() const { return m_isRotationFrozen[0]; }
        [[nodiscard]] bool IsRotationFrozenY() const { return m_isRotationFrozen[1]; }
        [[nodiscard]] bool IsRotationFrozenZ() const { return m_isRotationFrozen[2]; }

        /// @brief 重心を決める（GameObject のローカルの位置。ワールド行列で変換する）。有限でない値は受け付けない。眠っていれば起こす。
        /// @note  決めなければ、Collider の形の重心（体積で重み付け）を使う。慣性は、形の重心のまわりの慣性を、この点のまわりへ移したもの。
        void SetCenterOfMass(const Vector3& localCenterOfMass);

        /// @brief 重心を、Collider の形から作る既定に戻す。眠っていれば起こす。
        void ResetCenterOfMass();

        /// @brief SetCenterOfMass で重心を決めたか。
        [[nodiscard]] bool HasCustomCenterOfMass() const { return m_hasCustomCenterOfMass; }

        /// @brief SetCenterOfMass で決めた重心（決めていなければ 0）。
        [[nodiscard]] const Vector3& GetCustomCenterOfMass() const { return m_centerOfMass; }

        /// @brief 眠るまでの時間（秒。0 より大きい有限の値。既定は 0.5）。速さと角速度が小さいまま、この時間が過ぎると眠る。
        void SetSleepDelay(float sleepDelay);
        [[nodiscard]] float GetSleepDelay() const { return m_sleepDelay; }

        /// @brief 眠らせるか（既定は true。false なら眠らず、今眠っていれば起こす。接触でつながった物も、一緒には眠らなくなる）。
        void SetSleepEnabled(bool isSleepEnabled);
        [[nodiscard]] bool IsSleepEnabled() const { return m_isSleepEnabled; }

        /// @brief 眠っているか（物理で動かしていないか）。
        [[nodiscard]] bool IsSleeping() const { return m_isSleeping; }

        /// @brief 起こす（次の固定ステップから物理で動かす）。
        void WakeUp();

        /// @brief Transform のワールドの位置と回転を一度に変える（瞬間移動）。次の固定ステップでは、この動きを速さとして扱わない（Kinematic の
        ///        物が載った物を飛ばさない）。速度と角速度は変えない。起こす。
        /// @note  位置を設定できない（祖先の大きさに 0 の軸がある）ときは、回転だけを変える。有限でない値は受け付けない。
        void Teleport(const Vector3& worldPosition, const Quaternion& worldRotation);

    protected:
        /// @brief 前の固定ステップの姿勢を捨てる（止まっている間の動きを、動き出したときに Kinematic の速さにしない。止めて動かし、
        ///        固定ステップを挟まずに戻したときも）。
        void OnDisable() override;

    private:
        friend class PhysicsSystem;

#if ENGINE_DEBUG_TOOLS
        /// @brief 眠っているかを出す（出すだけ。値の欄は欄の表。エンジン化の E1）。
        void OnDebugGui(IDebugGui& gui) override;

        /// @brief 決めた重心を SetCenterOfMass の行にする（決めたかどうかで呼ぶセッターが変わるので、欄の表では書けない。ほかの行は欄の表が出す。
        ///        エンジン化の E1）。
        [[nodiscard]] DebugCode BuildDebugCode() const override;
#endif

        Vector3 m_velocity;
        Vector3 m_angularVelocity;
        Vector3 m_centerOfMass;
        float m_mass = 1.0f;
        float m_linearDamping = 0.0f;
        float m_angularDamping = 0.05f;
        float m_sleepDelay = 0.5f;
        bool m_isGravityEnabled = true;
        bool m_isKinematic = false;
        bool m_isRotationFrozen[3] = { false, false, false };
        bool m_hasCustomCenterOfMass = false;
        bool m_isSleepEnabled = true;

        // PhysicsSystem が使う状態
        Vector3 m_lastPosition;    ///< 前の固定ステップで物理が見た（書いた）ワールドの位置
        Quaternion m_lastRotation; ///< 前の固定ステップで物理が見た（書いた）ワールドの回転
        float m_restTime = 0.0f;   ///< 速さと角速度が小さいまま続いた時間（秒）
        bool m_hasLastPose = false; ///< m_lastPosition と m_lastRotation が前の固定ステップの物か（物理から外れている間と Kinematic の切り替えで false）
        bool m_isSleeping = false;  ///< 眠っているか
    };
} // namespace Engine
