#include "Engine/Scene/Components/Rigidbody.h"

#include <cmath>
#include <optional>

#include "Engine/Scene/Reflection/ComponentRegistration.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Math/FiniteChecks.h"

#if ENGINE_DEBUG_TOOLS
#include "Engine/Scene/DebugCode.h"
#include "Engine/Scene/IDebugGui.h"
#include "Engine/Utility/CodeLiteral.h"
#include "Engine/Utility/DebugLanguage.h"
#endif

namespace {
    /// @brief インスペクターの欄の範囲と速さ（範囲は、セッターのアサートに当たらない所に収める）。質量は 0 より大きくないとセッターがアサートで止まるので、
    ///        範囲の下を 0 にしない。
    constexpr float kMinMass = 0.001f;
    constexpr float kMaxMass = 1000.0f;
    constexpr float kMassDragSpeed = 0.01f;
    constexpr float kMaxDamping = 100.0f;
    constexpr float kDampingDragSpeed = 0.01f;
    constexpr float kMinSleepDelay = 0.01f;
    constexpr float kMaxSleepDelay = 60.0f;
    constexpr float kSleepDelayDragSpeed = 0.01f;
} // namespace

namespace Engine {
    namespace {
        [[nodiscard]] bool IsNonNegativeFinite(float value) { return value >= 0.0f && std::isfinite(value); }
    } // namespace

    Rigidbody::Rigidbody() = default;

    Rigidbody::~Rigidbody() = default;

    void Rigidbody::SetVelocity(const Vector3& velocity) {
        const bool isFinite = IsFinite(velocity);
        ENGINE_ASSERT(isFinite, "Velocity must be finite.");
        // 無限大や NaN が入ると、位置と子の位置まで壊れたままになるので受け付けない
        if (isFinite) {
            m_velocity = velocity;
            WakeUp();
        }
    }

    void Rigidbody::SetAngularVelocity(const Vector3& angularVelocity) {
        const bool isFinite = IsFinite(angularVelocity);
        ENGINE_ASSERT(isFinite, "Angular velocity must be finite.");
        if (isFinite) {
            m_angularVelocity = angularVelocity;
            WakeUp();
        }
    }

    void Rigidbody::SetMass(float mass) {
        const bool isValid = mass > 0.0f && std::isfinite(mass);
        ENGINE_ASSERT(isValid, "Mass must be positive and finite.");
        // 0 以下と NaN は質量として意味がなく、無限大は、物体どうしがぶつかったときに質量の比が NaN（inf / inf）になって、
        // 押し戻しも速度も壊れるので受け付けない
        if (isValid) {
            m_mass = mass;
            WakeUp();
        }
    }

    void Rigidbody::SetGravityEnabled(bool isGravityEnabled) {
        m_isGravityEnabled = isGravityEnabled;
        WakeUp();
    }

    void Rigidbody::SetKinematic(bool isKinematic) {
        if (m_isKinematic != isKinematic) {
            // 切り替えた固定ステップで、Kinematic の速さを前の姿勢から出さない
            m_hasLastPose = false;
        }
        m_isKinematic = isKinematic;
        WakeUp();
    }

    void Rigidbody::SetLinearDamping(float linearDamping) {
        const bool isValid = IsNonNegativeFinite(linearDamping);
        ENGINE_ASSERT(isValid, "Linear damping must be finite and not negative.");
        if (isValid) {
            m_linearDamping = linearDamping;
        }
    }

    void Rigidbody::SetAngularDamping(float angularDamping) {
        const bool isValid = IsNonNegativeFinite(angularDamping);
        ENGINE_ASSERT(isValid, "Angular damping must be finite and not negative.");
        if (isValid) {
            m_angularDamping = angularDamping;
        }
    }

    void Rigidbody::SetFreezeRotation(bool freezeX, bool freezeY, bool freezeZ) {
        m_isRotationFrozen[0] = freezeX;
        m_isRotationFrozen[1] = freezeY;
        m_isRotationFrozen[2] = freezeZ;
        WakeUp();
    }

    void Rigidbody::SetCenterOfMass(const Vector3& localCenterOfMass) {
        const bool isFinite = IsFinite(localCenterOfMass);
        ENGINE_ASSERT(isFinite, "Center of mass must be finite.");
        if (isFinite) {
            m_centerOfMass = localCenterOfMass;
            m_hasCustomCenterOfMass = true;
            WakeUp();
        }
    }

    void Rigidbody::ResetCenterOfMass() {
        m_centerOfMass = Vector3::Zero();
        m_hasCustomCenterOfMass = false;
        WakeUp();
    }

    void Rigidbody::SetSleepDelay(float sleepDelay) {
        const bool isValid = sleepDelay > 0.0f && std::isfinite(sleepDelay);
        ENGINE_ASSERT(isValid, "Sleep delay must be positive and finite.");
        if (isValid) {
            m_sleepDelay = sleepDelay;
        }
    }

    void Rigidbody::SetSleepEnabled(bool isSleepEnabled) {
        m_isSleepEnabled = isSleepEnabled;
        if (!isSleepEnabled) {
            WakeUp();
        }
    }

    void Rigidbody::WakeUp() {
        m_isSleeping = false;
        m_restTime = 0.0f;
    }

    void Rigidbody::Teleport(const Vector3& worldPosition, const Quaternion& worldRotation) {
        const bool isFinite = IsFinite(worldPosition) && IsFinite(worldRotation);
        ENGINE_ASSERT(isFinite, "Teleport position and rotation must be finite.");
        if (!isFinite) {
            return;
        }
        Transform& transform = GetTransform();
        if (transform.CanSetWorldPosition()) {
            transform.TrySetWorldPosition(worldPosition);
        }
        transform.SetWorldRotation(worldRotation);
        // 次の固定ステップでは、ここからの動きだけを速さにする
        m_lastPosition = transform.GetWorldPosition();
        m_lastRotation = transform.GetWorldRotation();
        m_hasLastPose = true;
        WakeUp();
    }

    void Rigidbody::OnDisable() {
        m_hasLastPose = false;
    }

#if ENGINE_DEBUG_TOOLS
    void Rigidbody::OnDebugGui(IDebugGui& gui) {
        const DebugLanguage language = gui.GetLanguage();
        gui.ShowText(m_isSleeping ? SelectDebugText(language, "眠っている", "Sleeping") : SelectDebugText(language, "起きている", "Awake"));
    }

    DebugCode Rigidbody::BuildDebugCode() const {
        DebugCode code;
        if (m_hasCustomCenterOfMass) {
            code.m_calls.push_back("SetCenterOfMass(" + ToCodeLiteral(m_centerOfMass) + ")");
        }
        return code;
    }
#endif

    void Rigidbody::Describe(TypeBuilder<Rigidbody>& t) {
        ENGINE_PROPERTY(t, "mass", GetMass, SetMass).Label("質量", "Mass").Speed(kMassDragSpeed).DragRange(kMinMass, kMaxMass).MinExclusive(0.0);
        ENGINE_PROPERTY(t, "linearDamping", GetLinearDamping, SetLinearDamping).Label("減衰", "Linear damping").Speed(kDampingDragSpeed).DragRange(0.0, kMaxDamping).Min(0.0);
        ENGINE_PROPERTY(t, "angularDamping", GetAngularDamping, SetAngularDamping).Label("回転の減衰", "Angular damping").Speed(kDampingDragSpeed).DragRange(0.0, kMaxDamping).Min(0.0);
        ENGINE_PROPERTY(t, "gravity", IsGravityEnabled, SetGravityEnabled).Label("重力", "Gravity");
        ENGINE_PROPERTY(t, "kinematic", IsKinematic, SetKinematic).Label("Kinematic", "Kinematic");
        // 回転の止めは 3 つの軸を 1 つのセッターで置くので、ほかの 2 つの軸は今の値のまま渡す（コピーの行は 3 つの欄で同じ 1 行）
        constexpr const char* kFreezeRotationCode = "SetFreezeRotation({freezeRotationX}, {freezeRotationY}, {freezeRotationZ})";
        t.Property("freezeRotationX", &Rigidbody::IsRotationFrozenX, [](Rigidbody& body, bool isFrozen) { body.SetFreezeRotation(isFrozen, body.IsRotationFrozenY(), body.IsRotationFrozenZ()); })
            .Label("回転を止める X", "Freeze rotation X")
            .Code(kFreezeRotationCode);
        t.Property("freezeRotationY", &Rigidbody::IsRotationFrozenY, [](Rigidbody& body, bool isFrozen) { body.SetFreezeRotation(body.IsRotationFrozenX(), isFrozen, body.IsRotationFrozenZ()); })
            .Label("回転を止める Y", "Freeze rotation Y")
            .Code(kFreezeRotationCode);
        t.Property("freezeRotationZ", &Rigidbody::IsRotationFrozenZ, [](Rigidbody& body, bool isFrozen) { body.SetFreezeRotation(body.IsRotationFrozenX(), body.IsRotationFrozenY(), isFrozen); })
            .Label("回転を止める Z", "Freeze rotation Z")
            .Code(kFreezeRotationCode);
        ENGINE_PROPERTY(t, "sleepEnabled", IsSleepEnabled, SetSleepEnabled).Label("眠らせる", "Sleep enabled");
        ENGINE_PROPERTY(t, "sleepDelay", GetSleepDelay, SetSleepDelay).Label("眠るまでの時間", "Sleep delay").Speed(kSleepDelayDragSpeed).DragRange(kMinSleepDelay, kMaxSleepDelay).MinExclusive(0.0);
        // 重心は、決めたときだけ値を持つ（無しは Collider の形から作る既定）。コピーの行は、決めたかどうかで呼ぶセッターが変わるので BuildDebugCode が書く
        t.Property(
             "centerOfMass",
             [](const Rigidbody& body) { return body.HasCustomCenterOfMass() ? std::optional<Vector3>(body.GetCustomCenterOfMass()) : std::nullopt; },
             [](Rigidbody& body, const std::optional<Vector3>& centerOfMass) {
                 if (centerOfMass.has_value()) {
                     body.SetCenterOfMass(*centerOfMass);
                 }
                 else {
                     body.ResetCenterOfMass();
                 }
             })
            .Label("重心（決めるとき）", "Center of mass")
            .NoCode();
        // 速度と角速度は、物理が固定ステップごとに書き換える、その瞬間の値なので保存しない（物理で動く物体では、次の固定ステップから物理がこの値で動かす）
        ENGINE_PROPERTY(t, "velocity", GetVelocity, SetVelocity).Label("速度", "Velocity").NotSaved();
        ENGINE_PROPERTY(t, "angularVelocity", GetAngularVelocity, SetAngularVelocity).Label("角速度", "Angular velocity").NotSaved();
    }

    ENGINE_REGISTER_COMPONENT(Rigidbody, "Physics");
} // namespace Engine
