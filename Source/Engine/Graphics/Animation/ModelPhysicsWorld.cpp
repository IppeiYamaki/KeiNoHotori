#include "Engine/Graphics/Animation/ModelPhysicsWorld.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <string_view>
#include <utility>
#include <vector>

#include "Engine/Graphics/Animation/ModelPhysics.h"
#include "Engine/Graphics/Animation/ModelPhysicsRuntime.h"
#include "Engine/Graphics/Animation/ModelPose.h"
#include "Engine/Graphics/Animation/ModelSkeleton.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/Math/FiniteChecks.h"
#include "Engine/Utility/Math/MathConstants.h"
#include "Engine/Utility/Math/Quaternion.h"

// Jolt のほかのヘッダーは Jolt.h の定義を前提にするので、Jolt.h を先に置く（Jolt を include するのは、この .cpp と ModelPhysicsRuntime.cpp だけ）
#include "ThirdParty/JoltPhysics/Jolt/Jolt.h"

#include "ThirdParty/JoltPhysics/Jolt/Core/JobSystemSingleThreaded.h"
#include "ThirdParty/JoltPhysics/Jolt/Core/TempAllocator.h"
#include "ThirdParty/JoltPhysics/Jolt/Physics/Body/Body.h"
#include "ThirdParty/JoltPhysics/Jolt/Physics/Body/BodyCreationSettings.h"
#include "ThirdParty/JoltPhysics/Jolt/Physics/Body/BodyInterface.h"
#include "ThirdParty/JoltPhysics/Jolt/Physics/Body/BodyLockInterface.h"
#include "ThirdParty/JoltPhysics/Jolt/Physics/Collision/BroadPhase/BroadPhaseLayerInterfaceMask.h"
#include "ThirdParty/JoltPhysics/Jolt/Physics/Collision/BroadPhase/ObjectVsBroadPhaseLayerFilterMask.h"
#include "ThirdParty/JoltPhysics/Jolt/Physics/Collision/ObjectLayerPairFilterMask.h"
#include "ThirdParty/JoltPhysics/Jolt/Physics/Collision/Shape/BoxShape.h"
#include "ThirdParty/JoltPhysics/Jolt/Physics/Collision/Shape/CapsuleShape.h"
#include "ThirdParty/JoltPhysics/Jolt/Physics/Collision/Shape/SphereShape.h"
#include "ThirdParty/JoltPhysics/Jolt/Physics/Constraints/ContactConstraintManager.h"
#include "ThirdParty/JoltPhysics/Jolt/Physics/Constraints/SixDOFConstraint.h"
#include "ThirdParty/JoltPhysics/Jolt/Physics/PhysicsSystem.h"

namespace Engine {
    namespace {
        /// @brief 刻みの一時のメモリのうち、接触の列（GetTempAllocatorBytes）のほかに使う分（バイト。剛体の組の列、島の組み立てなど）。
        constexpr JPH::uint kTempAllocatorBaseBytes = 1024 * 1024;

        /// @brief 接触 1 つあたりに、Jolt が Update のたびに一時のメモリから取る大きさ（バイト。接触の拘束 1 つの最大の大きさと、
        ///        接触の番号の列 2 つ（ContactConstraintManager の位置の列と、IslandBuilder の接触のつながりの列）の 1 つずつ）。
        constexpr JPH::uint kTempAllocatorBytesPerContact = JPH::ContactConstraintManager::cMaxConstraintSize + 2 * sizeof(JPH::uint32);

        // 容量が上限（kMaxPairCapacity）のときの一時のメモリも、Jolt の大きさの型（JPH::uint）に入る
        static_assert(static_cast<std::uint64_t>(kTempAllocatorBaseBytes) + static_cast<std::uint64_t>(ModelPhysicsWorld::kMaxPairCapacity) * kTempAllocatorBytesPerContact <= std::numeric_limits<JPH::uint>::max(),
            "The temporary memory of a physics world must fit in JPH::uint.");

        /// @brief 刻みの一時のメモリの大きさ（バイト。Initialize で 1 回だけ取る）。Jolt は Update のたびに、接触の拘束の列を「接触の拘束の容量 ×
        ///        拘束 1 つの最大の大きさ」で一時のメモリから取り、Update の終わりに返す。固定の塊に入らなければ毎刻み malloc と free に戻り
        ///        （Debug の CRT は、そのたびに塊の全部を埋める）刻みが遅くなるので、容量の分を基の分に足す（それでも足りなければ、Jolt が malloc に戻る）。
        [[nodiscard]] JPH::uint GetTempAllocatorBytes(JPH::uint contactCapacity) { return kTempAllocatorBaseBytes + contactCapacity * kTempAllocatorBytesPerContact; }

        /// @brief 2 つの剛体の摩擦を掛けた値の上限（Bullet の btManifoldResult と同じ 10）。下限は 0（Jolt は、合わせた摩擦が負だと解けない）。
        constexpr float kMaxCombinedFriction = 10.0f;

        /// @brief 刻む数を出すときに、ためた時間に足す量（刻みに対する比）。1/30 秒（float）を 4 回の刻みにぴったり分けるため。
        constexpr double kStepCountTolerance = 1.0e-6;

        /// @brief 剛体の姿勢（物理の世界。位置は PMX の単位）。
        struct BodyPose {
            Vector3 m_position;
            Quaternion m_rotation;
        };

        /// @brief 剛体と骨のつながり（Initialize で、剛体の表と骨の表から 1 回だけ作る）。
        struct BodyBinding {
            std::uint32_t m_boneIndex = 0; ///< 付く骨（骨が -1 の剛体は 0 番）
            bool m_hasBone = false;        ///< その骨が骨の表にあるか（無ければ、目標はいつも休みの姿勢）
            bool m_isKinematic = false;    ///< 骨に付いて動く剛体か（演算が FollowBone か、溶接した剛体）
            bool m_isWelded = false;       ///< 溶接した剛体か（目標は、つながる元の剛体の目標から決める。自分の骨は使わない）
            float m_linearDamping = 0.0f;  ///< 移動の減衰の Jolt の係数（調整の倍率を掛ける前。ToJoltDamping の結果）
            float m_angularDamping = 0.0f; ///< 回転の減衰の Jolt の係数（調整の倍率を掛ける前）
            Vector3 m_restPosition;        ///< 剛体の休みの位置（モデルの空間、m）
            Vector3 m_restOffset;          ///< 剛体の休みの位置 − 骨の休みの位置（m。骨が無ければ剛体の休みの位置）
            Quaternion m_restRotation;     ///< 剛体の休みの向き
        };

        /// @brief 溶接した剛体 1 つ（6 軸とも固定のジョイントで、骨に付いて動く剛体へつながる物理の剛体。FollowBone の剛体に近い順に並べる）。
        struct WeldedBody {
            std::uint32_t m_bodyIndex = 0;   ///< 溶接した剛体の番号
            std::uint32_t m_sourceIndex = 0; ///< つながる元の剛体の番号（FollowBone の剛体か、列の前にある溶接した剛体）
            BodyPose m_restRelativePose;     ///< 元の剛体に対する休みの姿勢（元の剛体の局所。位置は PMX の単位）
        };

        [[nodiscard]] JPH::Vec3 ToJolt(const Vector3& vector) { return JPH::Vec3(vector.x, vector.y, vector.z); }

        /// @brief 回転の成分はそのまま写す（Hub と Jolt は、同じ成分が同じ回転になる。ただし掛け算の順は逆で、Hub の a * b（a の後に b）は Jolt の b * a）。
        [[nodiscard]] JPH::Quat ToJolt(const Quaternion& rotation) { return JPH::Quat(rotation.x, rotation.y, rotation.z, rotation.w); }

        [[nodiscard]] Vector3 ToEngine(JPH::Vec3Arg vector) { return Vector3(vector.GetX(), vector.GetY(), vector.GetZ()); }

        [[nodiscard]] Quaternion ToEngine(JPH::QuatArg rotation) { return Quaternion(rotation.GetX(), rotation.GetY(), rotation.GetZ(), rotation.GetW()); }

        /// @brief Hub の行列（行ベクトルに右から掛ける）を、Jolt の行列（列ベクトルに左から掛ける）にする（Jolt の列 i が Hub の行 i）。
        [[nodiscard]] JPH::Mat44 ToJolt(const Matrix& matrix) {
            const auto row = [&matrix](int index) { return JPH::Vec4(matrix.Get(index, 0), matrix.Get(index, 1), matrix.Get(index, 2), matrix.Get(index, 3)); };
            return JPH::Mat44(row(0), row(1), row(2), row(3));
        }

        /// @brief 姿勢を、モデルの空間（m）の行列にする（回転の後に移動）。
        [[nodiscard]] Matrix ToModelMatrix(const BodyPose& pose) { return Matrix::Rotation(pose.m_rotation) * Matrix::Translation(pose.m_position / ModelPhysicsWorld::kUnitsPerMeter); }

        /// @brief 剛体の休みの姿勢（物理の世界）。
        [[nodiscard]] BodyPose GetRestPose(const BodyBinding& binding) { return BodyPose{ binding.m_restPosition * ModelPhysicsWorld::kUnitsPerMeter, binding.m_restRotation }; }

        /// @brief 姿勢 pose を、元の姿勢 source の局所で表した姿勢（ComposePose(source, 結果) が pose になる）。
        [[nodiscard]] BodyPose GetRelativePose(const BodyPose& source, const BodyPose& pose) {
            const JPH::Quat inverse = ToJolt(source.m_rotation).Conjugated();
            // Jolt の a * b は「b の後に a」
            const JPH::Vec3 position = inverse * (ToJolt(pose.m_position) - ToJolt(source.m_position));
            const JPH::Quat rotation = (inverse * ToJolt(pose.m_rotation)).Normalized();
            return BodyPose{ ToEngine(position), ToEngine(rotation) };
        }

        /// @brief 元の姿勢 source に、その局所で表した姿勢 relative を重ねた姿勢（relative の後に source の回転と移動）。
        [[nodiscard]] BodyPose ComposePose(const BodyPose& source, const BodyPose& relative) {
            const JPH::Quat sourceRotation = ToJolt(source.m_rotation);
            const JPH::Vec3 position = sourceRotation * ToJolt(relative.m_position) + ToJolt(source.m_position);
            const JPH::Quat rotation = (sourceRotation * ToJolt(relative.m_rotation)).Normalized();
            return BodyPose{ ToEngine(position), ToEngine(rotation) };
        }

        /// @brief PMX（Bullet）の減衰 d を、Jolt の減衰の係数 c にする。Bullet は 1 刻みごとに速度へ (1 − d)^h を掛け、Jolt は max(0, 1 − c·h) を掛けるので、
        ///        c = (1 − (1 − d)^h) ÷ h なら毎刻み同じになる（h は kStepSeconds。d は 0〜1 に収める。d = 1 なら c = 1/h で、毎刻み速度が 0）。
        ///        d が 1 に近い（0.999999 など）と 1 − d が 1e-6 の桁になり、float では桁が落ちるので、double で計算する。
        [[nodiscard]] float ToJoltDamping(float damping) {
            const double d = std::clamp(static_cast<double>(damping), 0.0, 1.0);
            const double step = static_cast<double>(ModelPhysicsWorld::kStepSeconds);
            return static_cast<float>((1.0 - std::pow(1.0 - d, step)) / step);
        }

        /// @brief 調整の倍率が使えるか（どれも有限で、減衰とばねは 0 以上、回転の制限は 1 以上）。
        [[nodiscard]] bool IsUsableTuning(const ModelPhysicsTuning& tuning) {
            const auto isInRange = [](float scale, float min) { return std::isfinite(scale) && scale >= min; };
            return isInRange(tuning.m_dampingScale, 0.0f) && isInRange(tuning.m_linearSpringScale, 0.0f) && isInRange(tuning.m_angularSpringScale, 0.0f) &&
                isInRange(tuning.m_rotationLimitScale, 1.0f);
        }

        /// @brief Jolt の形の設定から形を作る。設定は呼ぶ側の関数の中の変数なので、参照の数えで消されないように埋め込みの印を付ける（Jolt の HelloWorld と
        ///        同じ形）。作った形は Jolt の参照の数え（Ref）で結果が持ち、設定より長く残る（Jolt の決まり。剛体が持ち、剛体と一緒に消える）。
        [[nodiscard]] JPH::ShapeSettings::ShapeResult CreateFromSettings(const JPH::ShapeSettings& settings) {
            settings.SetEmbedded();
            return settings.Create();
        }

        /// @brief 剛体の形を作る（大きさは PMX の単位）。new は書かず、Jolt の形の設定から作る（CPP-OWN-001。new は Jolt の中）。
        /// @return 作れなければ、結果が Jolt の理由を持つ（ModelPhysics が大きさを下限より小さくしないので、ふつうは作れる）
        [[nodiscard]] JPH::ShapeSettings::ShapeResult CreateShape(const ModelRigidBody& body) {
            const Vector3 size = body.m_size * ModelPhysicsWorld::kUnitsPerMeter;
            switch (body.m_shape) {
            case ModelRigidBodyShape::Box: {
                // 角の丸みは Jolt の既定（0.05）と、半分の大きさのいちばん小さい辺の小さい方（薄い箱でも、丸みが箱より大きくならない）
                const float convexRadius = std::min(JPH::cDefaultConvexRadius, std::min({ size.x, size.y, size.z }));
                const JPH::BoxShapeSettings settings(ToJolt(size), convexRadius);
                return CreateFromSettings(settings);
            }
            case ModelRigidBodyShape::Capsule:
                // 局所の Y の向きに、両端の球の中心の間が size.y（ModelPhysics は 0 より大きい値にしてある。0 以下なら球にする）
                if (size.y > 0.0f) {
                    const JPH::CapsuleShapeSettings settings(size.y * 0.5f, size.x);
                    return CreateFromSettings(settings);
                }
                break;
            case ModelRigidBodyShape::Sphere:
            default:
                break;
            }
            const JPH::SphereShapeSettings settings(size.x);
            return CreateFromSettings(settings);
        }

        /// @brief 剛体の慣性（物理の世界の単位。局所の軸ごとの対角の値）を、Bullet 2.75（MMD）の calculateLocalInertia と同じ式で求める。
        /// @note  箱は 1 辺の長さ（半分の大きさ × 2）の箱で m/12·(b² + c²)。カプセルは、各軸の半分の長さ（半径。上の軸（局所の Y）は半径 + 両端の球の
        ///        中心の間の半分）に kBulletConvexMargin を足して 2 倍した辺の箱で、同じ式。球は 0.4·m·r²（CreateShape と同じく、長さの無いカプセルも球）。
        ///        箱と球は Jolt が形から求める慣性と同じ。カプセルは、Jolt が本当の形から求める慣性より大きく、ジョイントの周りに回りにくい（MMD と同じ回りにくさ）。
        [[nodiscard]] JPH::Mat44 ToBulletInertia(const ModelRigidBody& body) {
            // Bullet の凸の形の余白（CONVEX_DISTANCE_MARGIN。PMX の単位）
            constexpr float kBulletConvexMargin = 0.04f;
            const Vector3 size = body.m_size * ModelPhysicsWorld::kUnitsPerMeter;
            const auto boxInertia = [&body](float lengthX, float lengthY, float lengthZ) {
                const float scale = body.m_mass / 12.0f;
                return JPH::Vec3(scale * (lengthY * lengthY + lengthZ * lengthZ), scale * (lengthX * lengthX + lengthZ * lengthZ), scale * (lengthX * lengthX + lengthY * lengthY));
            };
            switch (body.m_shape) {
            case ModelRigidBodyShape::Box:
                return JPH::Mat44::sScale(boxInertia(2.0f * size.x, 2.0f * size.y, 2.0f * size.z));
            case ModelRigidBodyShape::Capsule:
                if (size.y > 0.0f) {
                    const float side = 2.0f * (size.x + kBulletConvexMargin);
                    const float up = 2.0f * (size.x + size.y * 0.5f + kBulletConvexMargin);
                    return JPH::Mat44::sScale(boxInertia(side, up, side));
                }
                break;
            case ModelRigidBodyShape::Sphere:
            default:
                break;
            }
            return JPH::Mat44::sScale(JPH::Vec3::sReplicate(0.4f * body.m_mass * size.x * size.x));
        }

        /// @brief 2 つの剛体の摩擦を合わせる（Bullet と同じ積。0〜kMaxCombinedFriction に収める）。
        float CombineFriction(const JPH::Body& body1, [[maybe_unused]] const JPH::SubShapeID& subShape1, const JPH::Body& body2, [[maybe_unused]] const JPH::SubShapeID& subShape2) {
            return std::clamp(body1.GetFriction() * body2.GetFriction(), 0.0f, kMaxCombinedFriction);
        }

        /// @brief 2 つの剛体の反発を合わせる（Bullet と同じ積）。
        float CombineRestitution(const JPH::Body& body1, [[maybe_unused]] const JPH::SubShapeID& subShape1, const JPH::Body& body2, [[maybe_unused]] const JPH::SubShapeID& subShape2) {
            return body1.GetRestitution() * body2.GetRestitution();
        }

        /// @brief 2 つの剛体が、グループとマスクで当たり得るか（両向き。Jolt の ObjectLayerPairFilterMask と同じ判定）。
        [[nodiscard]] bool CanCollide(const ModelRigidBody& a, const ModelRigidBody& b) {
            return ((1u << a.m_group) & b.m_collisionMask) != 0 && ((1u << b.m_group) & a.m_collisionMask) != 0;
        }

        /// @brief マスクで当たり得る剛体の組のうち、少なくとも片方が物理で動く組の数（Jolt の剛体の組と接触の拘束の容量に使う）。
        /// @param isKinematic 剛体ごとの、骨に付いて動く剛体か（FollowBone の剛体と溶接した剛体。Jolt は、骨に付いて動く剛体どうしを当てない）
        [[nodiscard]] std::size_t CountCollidablePairs(std::span<const ModelRigidBody> bodies, const std::vector<bool>& isKinematic) {
            std::size_t count = 0;
            for (std::size_t i = 0; i < bodies.size(); ++i) {
                const bool isKinematicI = isKinematic[i];
                for (std::size_t j = i + 1; j < bodies.size(); ++j) {
                    if (CanCollide(bodies[i], bodies[j]) && !(isKinematicI && isKinematic[j])) {
                        ++count;
                    }
                }
            }
            return count;
        }

        /// @brief ジョイントの 6 軸の下限と上限（Jolt の軸の順: 移動の X、Y、Z は物理の世界の単位、回転の X、Y、Z はラジアン）。
        struct JointLimits {
            std::array<float, JPH::SixDOFConstraintSettings::EAxis::Num> m_lowers{};
            std::array<float, JPH::SixDOFConstraintSettings::EAxis::Num> m_uppers{};
        };

        /// @brief ジョイントの制限（物理の表の、PMX の値のまま）を、Jolt の 6 軸の拘束へ渡す下限と上限にする。回転は Bullet 2.75（MMD）の 6DOF と同じ向きに読む。
        /// @note  Bullet の 6DOF の角は、B から見た A の回転（B⁻¹A = Rx(x)·Ry(y)·Rz(z) の x、y、z。btGeneric6DofConstraint の calculateAngleInfo は
        ///        A⁻¹B を matrixToEulerXYZ に渡すが、btGetMatrixElem が転置を読むので、分けるのは B⁻¹A）。Jolt の角は A から見た B の回転（A⁻¹B）なので、
        ///        回転は 3 軸とも符号が逆に効く。そのため回転の X・Y・Z は、下限と上限の符号を変えて入れ替える（[下限, 上限] → [−上限, −下限]）。移動は、
        ///        Bullet も Jolt も A の枠で B − A を測るので、そのまま（物理の世界の単位にするだけ）。下限 = 上限（固定）と下限 > 上限（自由）は、入れ替えた
        ///        後もそのまま。ばねは休みの姿勢（0）へ引くので、向きによらない。
        ///        前提: MMD は PMX の値をそのまま Bullet 2.75 の 6DOF に渡す（MMD の中は確かめられない。PMX の値をそのまま
        ///        Bullet に渡すと、この向きになる）。逆に見えるモデルが見つかれば、この関数の rotationLower と rotationUpper の 2 行を戻す。
        ///        回転の制限の倍率（ModelPhysicsTuning::m_rotationLimitScale。1 以上）は、範囲のある回転の軸（下限 < 上限）の、読んだ後の範囲を広げる
        ///        向きにだけ掛ける（下限は min(下限, 下限 × 倍率)、上限は max(上限, 上限 × 倍率)。固定と自由の軸は変えない。[−π, π] に収めるのは
        ///        SetJointAxes）。倍率 1 なら PMX の範囲のまま。0 を含む範囲は両端が倍率倍になり、0 を含まない範囲（下限と上限が同じ符号）は、0 に近い端を
        ///        そのままにして、遠い端だけを倍率倍にする（[10°, 30°] は倍率 2 で [10°, 60°]。両端に掛けると [20°, 60°] にずれ、[10°, 20°) へ回れなくなる）。
        [[nodiscard]] JointLimits ToJoltLimits(const ModelPhysicsJoint& joint, float rotationLimitScale) {
            const Vector3 translationLower = joint.m_translationLower * ModelPhysicsWorld::kUnitsPerMeter;
            const Vector3 translationUpper = joint.m_translationUpper * ModelPhysicsWorld::kUnitsPerMeter;
            const Vector3 rotationLower = -joint.m_rotationUpper;
            const Vector3 rotationUpper = -joint.m_rotationLower;
            JointLimits limits{ { translationLower.x, translationLower.y, translationLower.z, rotationLower.x, rotationLower.y, rotationLower.z },
                { translationUpper.x, translationUpper.y, translationUpper.z, rotationUpper.x, rotationUpper.y, rotationUpper.z } };
            for (int axisIndex = JPH::SixDOFConstraintSettings::EAxis::RotationX; axisIndex < JPH::SixDOFConstraintSettings::EAxis::Num; ++axisIndex) {
                if (limits.m_lowers[axisIndex] < limits.m_uppers[axisIndex]) {
                    limits.m_lowers[axisIndex] = std::min(limits.m_lowers[axisIndex], limits.m_lowers[axisIndex] * rotationLimitScale);
                    limits.m_uppers[axisIndex] = std::max(limits.m_uppers[axisIndex], limits.m_uppers[axisIndex] * rotationLimitScale);
                }
            }
            return limits;
        }

        /// @brief ジョイントの 1 つの軸の下限と上限を置く（下限 = 上限は固定（休みの姿勢の 0 に固定する）、下限 < 上限は範囲、下限 > 上限は自由）。
        /// @return 固定の軸なら true（ばねを付けない）
        bool SetJointAxisLimit(JPH::SixDOFConstraintSettings& settings, JPH::SixDOFConstraintSettings::EAxis axis, float lower, float upper) {
            if (lower == upper) {
                settings.MakeFixedAxis(axis);
                return true;
            }
            if (lower < upper) {
                settings.SetLimitedAxis(axis, lower, upper);
            }
            else {
                // Jolt は下限 > 上限を固定にするので、自由の軸は自分で作る
                settings.MakeFreeAxis(axis);
            }
            return false;
        }

        /// @brief ジョイントの 6 軸の下限と上限とばねを、Jolt の 6 軸の拘束の設定に置く（回転は Bullet と同じ向きに読み、調整の倍率を当てる。Initialize と、
        ///        倍率を当て直す SetTuning が同じ決め方を使う）。
        /// @return 軸ごとに、ばね（休みの姿勢へ引く位置のモーター）を置いたか
        std::array<bool, JPH::SixDOFConstraintSettings::EAxis::Num> SetJointAxes(JPH::SixDOFConstraintSettings& settings, const ModelPhysicsJoint& joint, const ModelPhysicsTuning& tuning) {
            const JointLimits limits = ToJoltLimits(joint, tuning.m_rotationLimitScale);
            const float springs[] = { joint.m_translationSpring.x, joint.m_translationSpring.y, joint.m_translationSpring.z, joint.m_rotationSpring.x, joint.m_rotationSpring.y,
                joint.m_rotationSpring.z };
            std::array<bool, JPH::SixDOFConstraintSettings::EAxis::Num> hasSpring{};
            for (int axisIndex = 0; axisIndex < JPH::SixDOFConstraintSettings::EAxis::Num; ++axisIndex) {
                const auto axis = static_cast<JPH::SixDOFConstraintSettings::EAxis>(axisIndex);
                const bool isRotation = axisIndex >= JPH::SixDOFConstraintSettings::EAxis::RotationX;
                float lower = limits.m_lowers[axisIndex];
                float upper = limits.m_uppers[axisIndex];
                if (isRotation && lower < upper) {
                    // 回転の範囲は [−π, π]（両端まで届けば、Jolt はその軸を自由として扱う）
                    lower = std::clamp(lower, -Math::kPi, Math::kPi);
                    upper = std::clamp(upper, -Math::kPi, Math::kPi);
                }
                const bool isFixed = SetJointAxisLimit(settings, axis, lower, upper);
                // ばね（PMX の硬さに倍率を掛けた k が 0 より大きい、固定でない軸）は、休みの姿勢へ引く位置のモーター（力 = k × ずれ。減衰 0）。
                // 倍率 0 の軸は、ばねを付けない（硬さ 0 の位置のモーターは、軸を休みの姿勢に固く留めるため）
                const float stiffness = springs[axisIndex] * (isRotation ? tuning.m_angularSpringScale : tuning.m_linearSpringScale);
                if (stiffness > 0.0f && !isFixed) {
                    settings.mMotorSettings[axisIndex].mSpringSettings = JPH::SpringSettings(JPH::ESpringMode::StiffnessAndDamping, stiffness, 0.0f);
                    hasSpring[axisIndex] = true;
                }
            }
            return hasSpring;
        }

        /// @brief 6 軸とも固定のジョイントか（移動と回転の 3 軸とも、下限 = 上限）。
        [[nodiscard]] bool IsAllFixed(const ModelPhysicsJoint& joint) { return joint.m_translationLower == joint.m_translationUpper && joint.m_rotationLower == joint.m_rotationUpper; }

        /// @brief 溶接する剛体を、FollowBone の剛体に近い順に求める（元の剛体に対する休みの姿勢は、まだ入れない）。
        /// @note  FollowBone の剛体から、6 軸とも固定のジョイントだけをたどって幅優先で広げ、たどり着いた物理の剛体（演算が Physics か
        ///        PhysicsWithBonePosition）を、たどってきた剛体を元にして並べる（剛体の番号の順、ジョイントの PMX の順にたどる）。
        ///        PMX の意味では、固定のジョイントでつないだ剛体は元の剛体と一緒に動くだけだが、Jolt の反復では、質量の比のある固定の鎖を固く保てず、
        ///        鎖が倒れる。そのため、骨に付いて動く剛体として動かす。
        [[nodiscard]] std::vector<WeldedBody> ComputeWeldedBodies(std::span<const ModelRigidBody> bodies, std::span<const ModelPhysicsJoint> joints) {
            std::vector<bool> isReached(bodies.size(), false);
            std::vector<std::uint32_t> queue;
            for (std::size_t i = 0; i < bodies.size(); ++i) {
                if (bodies[i].m_mode == ModelRigidBodyMode::FollowBone) {
                    isReached[i] = true;
                    queue.push_back(static_cast<std::uint32_t>(i));
                }
            }
            std::vector<WeldedBody> welded;
            for (std::size_t head = 0; head < queue.size(); ++head) {
                const std::uint32_t source = queue[head];
                for (const ModelPhysicsJoint& joint : joints) {
                    if ((joint.m_bodyA != source && joint.m_bodyB != source) || !IsAllFixed(joint)) {
                        continue;
                    }
                    const std::uint32_t other = joint.m_bodyA == source ? joint.m_bodyB : joint.m_bodyA;
                    if (isReached[other]) {
                        continue;
                    }
                    isReached[other] = true;
                    queue.push_back(other);
                    welded.push_back(WeldedBody{ other, source, BodyPose{} });
                }
            }
            return welded;
        }
    } // namespace

    struct ModelPhysicsWorld::Impl {
        Impl() = default;
        ~Impl(); ///< ジョイントと剛体を世界から外して壊す
        Impl(const Impl&) = delete;
        Impl& operator=(const Impl&) = delete;

        /// @brief 重力を置く（向きを長さ 1 にして kGravity を掛ける。使えない向きなら下（−Y））。
        void SetGravity(const Vector3& direction);

        /// @brief 調整の倍率を m_tuning にし、剛体の減衰と、ジョイントの回転の制限とばねを、その場で書き替える（剛体の姿勢と速度は変えない）。
        void ApplyTuning(const ModelPhysicsTuning& tuning);

        /// @brief 全部の剛体の、今のポーズでの骨の姿勢（目標）を m_currentTargets に書く（溶接した剛体は、元の剛体の目標 × 元の剛体に対する休みの姿勢）。
        /// @return 骨の数が Initialize のときと違えば、プログラムの誤りとしてアサートし、何も書かずに false
        bool ComputeTargets(const ModelSkeleton& skeleton, const ModelPose& pose);

        /// @brief 骨に付いて動く剛体のどれかが、前の目標から kJumpDistance より大きく動いたか。
        [[nodiscard]] bool HasKinematicJump() const;

        /// @brief 全部の剛体を目標へ置き直して速度を 0 にし、骨を止めたまま温め、物理で動く剛体の速度をもう一度 0 にする（ためた時間も 0 にする）。
        void ResetToTargets();

        /// @brief 骨に付いて動く剛体を、前の目標と今の目標の間の fraction の所へ、1 刻みで動かす（速度を付けて動かすので、ほかの剛体を押す）。
        ///        溶接した剛体は、元の剛体のその刻みの姿勢 × 元の剛体に対する休みの姿勢へ動かす（m_weldedBodies の順）。
        void MoveKinematicBodies(float fraction);

        /// @brief 1 刻み回し、Update の誤りを、原因ごとに世界ごとに 1 回 Warn にする。
        void UpdateOnce();

        /// @brief 物理で動く剛体の位置と向きが、どれも有限か。
        [[nodiscard]] bool AreDynamicBodiesFinite() const;

        /// @brief 剛体の絵の姿勢を m_bodyModelMatrices に書く（物理で動く剛体は、速度で m_pendingSeconds だけ前へ進めた姿勢。骨に付いて動く剛体は目標。
        ///        溶接した剛体の目標は、元の剛体の目標（= 絵の姿勢）× 元の剛体に対する休みの姿勢）。
        void WriteBodyModelMatrices();

        // PhysicsSystem が参照する物は、PhysicsSystem より前に置く（後に壊れる）
        std::unique_ptr<JPH::TempAllocatorImplWithMallocFallback> m_tempAllocator;
        std::unique_ptr<JPH::JobSystemSingleThreaded> m_jobSystem;
        std::unique_ptr<JPH::BroadPhaseLayerInterfaceMask> m_broadPhaseLayers;
        std::unique_ptr<JPH::ObjectVsBroadPhaseLayerFilterMask> m_objectVsBroadPhase;
        std::unique_ptr<JPH::ObjectLayerPairFilterMask> m_objectPairs;
        std::unique_ptr<JPH::PhysicsSystem> m_system;
        std::vector<JPH::BodyID> m_bodyIds;                   ///< 剛体の番号の順（世界に足した物だけ）
        std::vector<JPH::Ref<JPH::Constraint>> m_constraints; ///< 世界に足したジョイント
        std::vector<ModelPhysicsJoint> m_constraintJoints;    ///< 世界に足したジョイントの、物理の表の値の写し（m_constraints と同じ順。倍率を当て直すときに使う）
        ModelPhysicsTuning m_tuning;                          ///< 今の世界に当てた調整の倍率
        std::vector<BodyBinding> m_bindings;                  ///< 剛体の番号の順
        std::vector<WeldedBody> m_weldedBodies;               ///< 溶接した剛体（FollowBone の剛体に近い順）
        std::vector<BodyPose> m_previousTargets;              ///< 前の Step（か Reset）の目標
        std::vector<BodyPose> m_currentTargets;               ///< 今のポーズの目標
        std::vector<BodyPose> m_stepTargets;                  ///< 今の刻みの、骨に付いて動く剛体の姿勢（MoveKinematicBodies が使う。物理で動く剛体の値は使わない）
        std::vector<Matrix> m_bodyModelMatrices;              ///< 剛体の絵の姿勢（モデルの空間、m）
        std::size_t m_boneCount = 0;                          ///< Initialize のときの骨の数
        JPH::uint m_pairCapacity = 0;                         ///< 剛体の組と接触の拘束の容量
        double m_pendingSeconds = 0.0;                        ///< ためた時間の余り（秒）
        bool m_hasPreviousTargets = false;                    ///< Reset を済ませ、前の目標があるか
        bool m_hasWarnedBodyPairs = false;                    ///< 剛体の組の列が満ちた Warn を出したか
        bool m_hasWarnedContactConstraints = false;           ///< 接触の拘束が満ちた Warn を出したか
        bool m_hasWarnedManifolds = false;                    ///< 接触の覚えが満ちた Warn を出したか
        bool m_hasWarnedNonFinite = false;                    ///< 有限でない姿勢の Warn を出したか
    };

    ModelPhysicsWorld::Impl::~Impl() {
        if (m_system == nullptr) {
            return;
        }
        for (const JPH::Ref<JPH::Constraint>& constraint : m_constraints) {
            m_system->RemoveConstraint(constraint.GetPtr());
        }
        m_constraints.clear();
        if (!m_bodyIds.empty()) {
            JPH::BodyInterface& bodies = m_system->GetBodyInterfaceNoLock();
            bodies.RemoveBodies(m_bodyIds.data(), static_cast<int>(m_bodyIds.size()));
            bodies.DestroyBodies(m_bodyIds.data(), static_cast<int>(m_bodyIds.size()));
            m_bodyIds.clear();
        }
    }

    void ModelPhysicsWorld::Impl::SetGravity(const Vector3& direction) {
        Vector3 down = IsFinite(direction) ? direction.Normalized() : Vector3::Zero();
        if (down == Vector3::Zero()) {
            down = -Vector3::Up();
        }
        m_system->SetGravity(ToJolt(down * kGravity));
    }

    void ModelPhysicsWorld::Impl::ApplyTuning(const ModelPhysicsTuning& tuning) {
        m_tuning = tuning;
        // 剛体の減衰は、倍率を掛ける前の係数に掛け直す（Jolt は刻みのたびにこの係数を読むので、次の刻みから効く）。刻みの外で、1 スレッドなので錠は取らない
        const JPH::BodyLockInterfaceNoLock& bodies = m_system->GetBodyLockInterfaceNoLock();
        for (std::size_t i = 0; i < m_bodyIds.size(); ++i) {
            JPH::Body* body = bodies.TryGetBody(m_bodyIds[i]);
            // 世界に足した剛体なので、いつも取れる（取れなければプログラムの誤り）
            ENGINE_ASSERT(body != nullptr, "A rigid body of a swing physics world is missing.");
            if (body == nullptr) {
                continue;
            }
            JPH::MotionProperties& motion = *body->GetMotionProperties();
            motion.SetLinearDamping(m_bindings[i].m_linearDamping * tuning.m_dampingScale);
            motion.SetAngularDamping(m_bindings[i].m_angularDamping * tuning.m_dampingScale);
        }
        // ジョイントは、作るときと同じ決め方（SetJointAxes）で、回転の制限とばねを求め直して書き替える（拘束は作り直さない。移動の制限は倍率で変わらない）。
        // Jolt は、自由か固定の軸の組が変わった拘束（SetRotationLimits）と、モーターの状態が変わった軸（SetMotorState）の温め始めの力を捨てる
        using EAxis = JPH::SixDOFConstraintSettings::EAxis;
        for (std::size_t i = 0; i < m_constraints.size(); ++i) {
            JPH::SixDOFConstraintSettings axes; // 求め直した値の入れ物（拘束は作らない）
            const std::array<bool, EAxis::Num> hasSpring = SetJointAxes(axes, m_constraintJoints[i], tuning);
            // SixDOFConstraintSettings から作った物なので、型は SixDOFConstraint
            auto& sixDof = static_cast<JPH::SixDOFConstraint&>(*m_constraints[i]);
            sixDof.SetRotationLimits(JPH::Vec3(axes.mLimitMin[EAxis::RotationX], axes.mLimitMin[EAxis::RotationY], axes.mLimitMin[EAxis::RotationZ]),
                JPH::Vec3(axes.mLimitMax[EAxis::RotationX], axes.mLimitMax[EAxis::RotationY], axes.mLimitMax[EAxis::RotationZ]));
            for (int axisIndex = 0; axisIndex < EAxis::Num; ++axisIndex) {
                const auto axis = static_cast<EAxis>(axisIndex);
                if (hasSpring[axisIndex]) {
                    sixDof.GetMotorSettings(axis).mSpringSettings = axes.mMotorSettings[axisIndex].mSpringSettings;
                    sixDof.SetMotorState(axis, JPH::EMotorState::Position);
                }
                else {
                    // ばねの無い軸と、倍率を 0 にした軸（モーターを付けたことの無い軸は、もとから Off）
                    sixDof.SetMotorState(axis, JPH::EMotorState::Off);
                }
            }
        }
    }

    bool ModelPhysicsWorld::Impl::ComputeTargets(const ModelSkeleton& skeleton, const ModelPose& pose) {
        const bool isMatching = skeleton.GetBones().size() == m_boneCount;
        ENGINE_ASSERT(isMatching, "The skeleton does not match the physics world.");
        if (!isMatching) {
            return false;
        }
        for (std::size_t i = 0; i < m_bindings.size(); ++i) {
            const BodyBinding& binding = m_bindings[i];
            if (binding.m_isWelded) {
                continue; // 元の剛体の目標が決まった後に決める
            }
            if (!binding.m_hasBone) {
                m_currentTargets[i] = GetRestPose(binding);
                continue;
            }
            // 剛体の姿勢 = 剛体の休みの姿勢 × 骨のスキンの行列（T(−骨の休みの位置) × 骨の行列）。骨の行列は回転と移動だけなので、
            // 回転は「剛体の休みの向きの後に骨の向き」、位置は (剛体の休みの位置 − 骨の休みの位置) を骨の向きで回して骨の位置へ移した所
            const JPH::Mat44 bone = ToJolt(pose.GetModelMatrix(binding.m_boneIndex));
            const JPH::Quat boneRotation = bone.GetQuaternion().Normalized();
            const JPH::Vec3 position = boneRotation * ToJolt(binding.m_restOffset) + bone.GetTranslation();
            // Jolt の a * b は「b の後に a」
            const JPH::Quat rotation = (boneRotation * ToJolt(binding.m_restRotation)).Normalized();
            m_currentTargets[i] = BodyPose{ ToEngine(position) * kUnitsPerMeter, ToEngine(rotation) };
        }
        // 溶接した剛体は、元の剛体に付いて動く（元の剛体は、列の前で決まっている）
        for (const WeldedBody& welded : m_weldedBodies) {
            m_currentTargets[welded.m_bodyIndex] = ComposePose(m_currentTargets[welded.m_sourceIndex], welded.m_restRelativePose);
        }
        return true;
    }

    bool ModelPhysicsWorld::Impl::HasKinematicJump() const {
        const float limit = kJumpDistance * kUnitsPerMeter;
        for (std::size_t i = 0; i < m_bindings.size(); ++i) {
            if (m_bindings[i].m_isKinematic && (m_currentTargets[i].m_position - m_previousTargets[i].m_position).LengthSquared() > limit * limit) {
                return true;
            }
        }
        return false;
    }

    void ModelPhysicsWorld::Impl::ResetToTargets() {
        JPH::BodyInterface& bodies = m_system->GetBodyInterfaceNoLock();
        for (std::size_t i = 0; i < m_bodyIds.size(); ++i) {
            const BodyPose& target = m_currentTargets[i];
            bodies.SetPositionAndRotation(m_bodyIds[i], ToJolt(target.m_position), ToJolt(target.m_rotation).Normalized(), JPH::EActivation::Activate);
            bodies.SetLinearAndAngularVelocity(m_bodyIds[i], JPH::Vec3::sZero(), JPH::Vec3::sZero());
            // 前の姿勢の接触とジョイントの力（次の刻みの温め始め）を使わない
            bodies.InvalidateContactCache(m_bodyIds[i]);
        }
        for (const JPH::Ref<JPH::Constraint>& constraint : m_constraints) {
            constraint->ResetWarmStart();
        }
        // 骨に付いて動く剛体は速度 0 のまま止め、物理で動く剛体を重力とジョイントで落ち着かせる
        for (std::uint32_t i = 0; i < kWarmUpSteps; ++i) {
            UpdateOnce();
        }
        for (std::size_t i = 0; i < m_bodyIds.size(); ++i) {
            if (!m_bindings[i].m_isKinematic) {
                bodies.SetLinearAndAngularVelocity(m_bodyIds[i], JPH::Vec3::sZero(), JPH::Vec3::sZero());
            }
        }
        m_previousTargets = m_currentTargets;
        m_hasPreviousTargets = true;
        m_pendingSeconds = 0.0;
    }

    void ModelPhysicsWorld::Impl::MoveKinematicBodies(float fraction) {
        JPH::BodyInterface& bodies = m_system->GetBodyInterfaceNoLock();
        for (std::size_t i = 0; i < m_bodyIds.size(); ++i) {
            if (!m_bindings[i].m_isKinematic || m_bindings[i].m_isWelded) {
                continue;
            }
            const BodyPose& from = m_previousTargets[i];
            const BodyPose& to = m_currentTargets[i];
            // 位置は線形、回転は球面の線形（短い方を回る）で補う
            const Vector3 position = Lerp(from.m_position, to.m_position, fraction);
            const Quaternion rotation = Slerp(from.m_rotation, to.m_rotation, fraction).Normalized();
            m_stepTargets[i] = BodyPose{ position, rotation };
            bodies.MoveKinematic(m_bodyIds[i], ToJolt(position), ToJolt(rotation), kStepSeconds);
        }
        // 溶接した剛体は、元の剛体のこの刻みの姿勢に付ける（どの刻みでも、元の剛体と休みの姿勢の形のまま動く）
        for (const WeldedBody& welded : m_weldedBodies) {
            const BodyPose pose = ComposePose(m_stepTargets[welded.m_sourceIndex], welded.m_restRelativePose);
            m_stepTargets[welded.m_bodyIndex] = pose;
            bodies.MoveKinematic(m_bodyIds[welded.m_bodyIndex], ToJolt(pose.m_position), ToJolt(pose.m_rotation), kStepSeconds);
        }
    }

    void ModelPhysicsWorld::Impl::UpdateOnce() {
        const JPH::EPhysicsUpdateError error = m_system->Update(kStepSeconds, 1, m_tempAllocator.get(), m_jobSystem.get());
        if (error == JPH::EPhysicsUpdateError::None) {
            return;
        }
        // 満ちた容量の接触は、Jolt が黙って捨てる（剛体が通り抜ける）ので、原因ごとに 1 回知らせる
        const auto hasError = [error](JPH::EPhysicsUpdateError flag) { return (static_cast<JPH::uint32>(error) & static_cast<JPH::uint32>(flag)) != 0; };
        if (hasError(JPH::EPhysicsUpdateError::BodyPairCacheFull) && !m_hasWarnedBodyPairs) {
            ENGINE_LOG_WARN(std::format("the body pair cache of a swing physics world is full ({} pairs); some contacts are ignored, and rigid bodies may pass through each other.", m_pairCapacity));
            m_hasWarnedBodyPairs = true;
        }
        if (hasError(JPH::EPhysicsUpdateError::ContactConstraintsFull) && !m_hasWarnedContactConstraints) {
            ENGINE_LOG_WARN(std::format("the contact constraint buffer of a swing physics world is full ({} contacts); some contacts are ignored, and rigid bodies may pass through each other.", m_pairCapacity));
            m_hasWarnedContactConstraints = true;
        }
        if (hasError(JPH::EPhysicsUpdateError::ManifoldCacheFull) && !m_hasWarnedManifolds) {
            ENGINE_LOG_WARN(std::format("the contact manifold cache of a swing physics world is full ({} contacts); some contacts are ignored, and rigid bodies may pass through each other.", m_pairCapacity));
            m_hasWarnedManifolds = true;
        }
    }

    bool ModelPhysicsWorld::Impl::AreDynamicBodiesFinite() const {
        const JPH::BodyInterface& bodies = m_system->GetBodyInterfaceNoLock();
        for (std::size_t i = 0; i < m_bodyIds.size(); ++i) {
            if (m_bindings[i].m_isKinematic) {
                continue;
            }
            JPH::RVec3 position;
            JPH::Quat rotation;
            bodies.GetPositionAndRotation(m_bodyIds[i], position, rotation);
            if (!IsFinite(ToEngine(position)) || !IsFinite(ToEngine(rotation))) {
                return false;
            }
        }
        return true;
    }

    void ModelPhysicsWorld::Impl::WriteBodyModelMatrices() {
        const JPH::BodyInterface& bodies = m_system->GetBodyInterfaceNoLock();
        // 余りが許しの分だけ負のときは、前へ進めない（戻さない）
        const float pendingSeconds = static_cast<float>(std::max(0.0, m_pendingSeconds));
        for (std::size_t i = 0; i < m_bodyIds.size(); ++i) {
            if (m_bindings[i].m_isKinematic) {
                m_bodyModelMatrices[i] = ToModelMatrix(m_currentTargets[i]);
                continue;
            }
            // 最後の刻みの姿勢を、その刻みの速度で余りの時間だけ前へ進める（MMD の Bullet 2.75 と同じ。剛体そのものは動かさない）。
            // 角速度はワールド（この世界）の向きなので、今の向きの後に、その軸の周りに回す（Jolt の a * b は「b の後に a」）
            JPH::RVec3 position;
            JPH::Quat rotation;
            bodies.GetPositionAndRotation(m_bodyIds[i], position, rotation);
            const JPH::Vec3 linearVelocity = bodies.GetLinearVelocity(m_bodyIds[i]);
            const JPH::Vec3 angularVelocity = bodies.GetAngularVelocity(m_bodyIds[i]);
            position += linearVelocity * pendingSeconds;
            const float angularSpeed = angularVelocity.Length();
            if (angularSpeed > 0.0f && pendingSeconds > 0.0f) {
                rotation = (JPH::Quat::sRotation(angularVelocity / angularSpeed, angularSpeed * pendingSeconds) * rotation).Normalized();
            }
            const BodyPose pose{ ToEngine(position), ToEngine(rotation) };
            // 壊れた姿勢は描かず、骨に戻す（Step が Warn を出して Reset する。Reset でも直らないときの守り）
            m_bodyModelMatrices[i] = ToModelMatrix(IsFinite(pose.m_position) && IsFinite(pose.m_rotation) ? pose : m_currentTargets[i]);
        }
    }

    ModelPhysicsWorld::ModelPhysicsWorld() = default;

    ModelPhysicsWorld::~ModelPhysicsWorld() { Finalize(); }

    bool ModelPhysicsWorld::Initialize(const ModelPhysicsRuntime& runtime, const ModelPhysics& physics, const ModelSkeleton& skeleton, const ModelPhysicsTuning& tuning) {
        if (m_impl != nullptr) {
            return true;
        }
        const bool isTuningUsable = IsUsableTuning(tuning);
        ENGINE_ASSERT(isTuningUsable, "A physics tuning scale must be finite, not negative, and at least 1 for the rotation limit.");
        if (!runtime.IsInitialized()) {
            ENGINE_LOG_ERROR("failed: the physics runtime (ModelPhysicsRuntime) is not initialized.");
            return false;
        }
        const std::span<const ModelBone> bones = skeleton.GetBones();
        if (physics.GetBoneCount() != bones.size()) {
            ENGINE_LOG_ERROR(std::format("failed: the physics table was made for {} bones, but the skeleton has {} bones.", physics.GetBoneCount(), bones.size()));
            return false;
        }
        const std::span<const ModelRigidBody> rigidBodies = physics.GetRigidBodies();
        if (rigidBodies.empty() || rigidBodies.size() > static_cast<std::size_t>(JPH::BodyID::cMaxBodyIndex)) {
            ENGINE_LOG_ERROR(std::format("failed: {} rigid bodies are out of the range a physics world holds (1 to {}).", rigidBodies.size(), JPH::BodyID::cMaxBodyIndex));
            return false;
        }

        auto impl = std::make_unique<Impl>();
        impl->m_boneCount = bones.size();
        // 使えない倍率（プログラムの誤り）は、Release でも当てず、既定の倍率（PMX の値のまま）で作る
        impl->m_tuning = isTuningUsable ? tuning : ModelPhysicsTuning{};

        // 溶接する剛体（6 軸とも固定のジョイントの鎖で、骨に付いて動く剛体へつながる物理の剛体）は、骨に付いて動く剛体にする
        impl->m_weldedBodies = ComputeWeldedBodies(rigidBodies, physics.GetJoints());
        std::vector<bool> isKinematic(rigidBodies.size(), false);
        std::vector<bool> isWelded(rigidBodies.size(), false);
        for (std::size_t i = 0; i < rigidBodies.size(); ++i) {
            isKinematic[i] = rigidBodies[i].m_mode == ModelRigidBodyMode::FollowBone;
        }
        for (const WeldedBody& welded : impl->m_weldedBodies) {
            isKinematic[welded.m_bodyIndex] = true;
            isWelded[welded.m_bodyIndex] = true;
        }

        // 容量: マスクで当たり得る組（少なくとも片方が物理で動く）の数。超えた組と接触は、同時に触れたときに Jolt が黙って捨てる
        const std::size_t pairCount = CountCollidablePairs(rigidBodies, isKinematic);
        if (pairCount > kMaxPairCapacity) {
            ENGINE_LOG_WARN(std::format("the rigid bodies can touch in {} pairs, more than the {} pairs a swing physics world holds; when more pairs touch at once, some contacts are ignored.",
                pairCount, kMaxPairCapacity));
        }
        impl->m_pairCapacity = static_cast<JPH::uint>(std::clamp(pairCount, static_cast<std::size_t>(kMinPairCapacity), static_cast<std::size_t>(kMaxPairCapacity)));

        // 1 スレッドで回す。広い段階の層は 1 つにし、グループとマスクは ObjectLayerPairFilterMask で両向きに見る（層の値 = (1 << グループ) | (マスク << 16)）
        impl->m_tempAllocator = std::make_unique<JPH::TempAllocatorImplWithMallocFallback>(GetTempAllocatorBytes(impl->m_pairCapacity));
        impl->m_jobSystem = std::make_unique<JPH::JobSystemSingleThreaded>(JPH::cMaxPhysicsJobs);
        impl->m_broadPhaseLayers = std::make_unique<JPH::BroadPhaseLayerInterfaceMask>(1);
        impl->m_broadPhaseLayers->ConfigureLayer(JPH::BroadPhaseLayer(0), JPH::ObjectLayerPairFilterMask::cMask, 0);
        impl->m_objectVsBroadPhase = std::make_unique<JPH::ObjectVsBroadPhaseLayerFilterMask>(*impl->m_broadPhaseLayers);
        impl->m_objectPairs = std::make_unique<JPH::ObjectLayerPairFilterMask>();
        impl->m_system = std::make_unique<JPH::PhysicsSystem>();
        impl->m_system->Init(static_cast<JPH::uint>(rigidBodies.size()), 0, impl->m_pairCapacity, impl->m_pairCapacity, *impl->m_broadPhaseLayers, *impl->m_objectVsBroadPhase,
            *impl->m_objectPairs);
        impl->SetGravity(-Vector3::Up());
        impl->m_system->SetCombineFriction(&CombineFriction);
        impl->m_system->SetCombineRestitution(&CombineRestitution);
        // 解きの反復の数。Jolt の既定（速度 10、位置 2）では、根が重く先が軽い鎖（質量の比 20 など）の制限を守れず、鎖が制限を大きく超えて振れる
        JPH::PhysicsSettings physicsSettings = impl->m_system->GetPhysicsSettings();
        physicsSettings.mNumVelocitySteps = kVelocitySteps;
        physicsSettings.mNumPositionSteps = kPositionSteps;
        impl->m_system->SetPhysicsSettings(physicsSettings);

        // 剛体を休みの姿勢で置く（ジョイントの枠は、休みの姿勢の剛体から求める）
        JPH::BodyInterface& bodyInterface = impl->m_system->GetBodyInterfaceNoLock();
        impl->m_bindings.reserve(rigidBodies.size());
        impl->m_bodyIds.reserve(rigidBodies.size());
        for (std::size_t bodyIndex = 0; bodyIndex < rigidBodies.size(); ++bodyIndex) {
            const ModelRigidBody& body = rigidBodies[bodyIndex];
            BodyBinding binding;
            binding.m_isKinematic = isKinematic[bodyIndex];
            binding.m_isWelded = isWelded[bodyIndex];
            binding.m_linearDamping = ToJoltDamping(body.m_linearDamping);
            binding.m_angularDamping = ToJoltDamping(body.m_angularDamping);
            binding.m_restPosition = body.m_position;
            binding.m_restRotation = body.m_rotation.Normalized();
            // 骨が -1 の剛体は、骨 0 番に付く物として扱う（骨へは書かない）
            const std::size_t boneIndex = body.m_boneIndex >= 0 ? static_cast<std::size_t>(body.m_boneIndex) : 0;
            binding.m_hasBone = boneIndex < bones.size();
            binding.m_boneIndex = binding.m_hasBone ? static_cast<std::uint32_t>(boneIndex) : 0;
            binding.m_restOffset = binding.m_hasBone ? body.m_position - bones[boneIndex].m_restPosition : body.m_position;

            const JPH::ObjectLayer layer = JPH::ObjectLayerPairFilterMask::sGetObjectLayer(1u << body.m_group, body.m_collisionMask);
            const JPH::ShapeSettings::ShapeResult shapeResult = CreateShape(body);
            if (shapeResult.HasError()) {
                // 作った剛体とジョイントは、impl と一緒に片付く（Impl のデストラクター）
                ENGINE_LOG_ERROR(std::format("failed: the shape of the rigid body {} could not be made in the physics world ({}).", impl->m_bodyIds.size(),
                    std::string_view(shapeResult.GetError())));
                return false;
            }
            const JPH::Ref<JPH::Shape> shape = shapeResult.Get();
            JPH::BodyCreationSettings settings(shape.GetPtr(), ToJolt(body.m_position * kUnitsPerMeter), ToJolt(binding.m_restRotation),
                binding.m_isKinematic ? JPH::EMotionType::Kinematic : JPH::EMotionType::Dynamic, layer);
            // MMD と同じく眠らせない（止めている間も揺れが続き、落ち着いていく）
            settings.mAllowSleeping = false;
            settings.mFriction = body.m_friction;
            settings.mRestitution = body.m_restitution;
            // 減衰は、PMX の減衰を換算した係数に調整の倍率を掛ける（倍率 1 なら換算した値のまま）
            settings.mLinearDamping = binding.m_linearDamping * impl->m_tuning.m_dampingScale;
            settings.mAngularDamping = binding.m_angularDamping * impl->m_tuning.m_dampingScale;
            if (!binding.m_isKinematic) {
                // 質量は PMX の値、慣性は Bullet 2.75 と同じ式（MMD と同じ回りにくさ）
                settings.mOverrideMassProperties = JPH::EOverrideMassProperties::MassAndInertiaProvided;
                settings.mMassPropertiesOverride.mMass = body.m_mass;
                settings.mMassPropertiesOverride.mInertia = ToBulletInertia(body);
            }
            JPH::Body* created = bodyInterface.CreateBody(settings);
            if (created == nullptr) {
                ENGINE_LOG_ERROR(std::format("failed: the rigid body {} could not be made in the physics world.", impl->m_bodyIds.size()));
                return false;
            }
            bodyInterface.AddBody(created->GetID(), JPH::EActivation::Activate);
            impl->m_bodyIds.push_back(created->GetID());
            impl->m_bindings.push_back(binding);
        }

        // 溶接した剛体の、元の剛体に対する休みの姿勢
        for (WeldedBody& welded : impl->m_weldedBodies) {
            welded.m_restRelativePose = GetRelativePose(GetRestPose(impl->m_bindings[welded.m_sourceIndex]), GetRestPose(impl->m_bindings[welded.m_bodyIndex]));
        }

        // ジョイント: 6 軸の拘束。枠はワールド（この世界）の空間で、休みの姿勢で 2 つの剛体の枠が重なる
        const std::span<const ModelPhysicsJoint> joints = physics.GetJoints();
        for (std::size_t jointIndex = 0; jointIndex < joints.size(); ++jointIndex) {
            const ModelPhysicsJoint& joint = joints[jointIndex];
            if (impl->m_bindings[joint.m_bodyA].m_isKinematic && impl->m_bindings[joint.m_bodyB].m_isKinematic) {
                continue; // 両方が骨に付いて動く剛体（溶接した剛体を含む）なら、骨が姿勢を決める
            }
            JPH::SixDOFConstraintSettings settings;
            settings.mSpace = JPH::EConstraintSpace::WorldSpace;
            const JPH::Vec3 position = ToJolt(joint.m_position * kUnitsPerMeter);
            const JPH::Quat rotation = ToJolt(joint.m_rotation).Normalized();
            settings.mPosition1 = position;
            settings.mPosition2 = position;
            settings.mAxisX1 = rotation.RotateAxisX();
            settings.mAxisX2 = settings.mAxisX1;
            settings.mAxisY1 = rotation.RotateAxisY();
            settings.mAxisY2 = settings.mAxisY1;
            // 回転の X はねじれ、Y と Z は振り（Bullet の角と同じ順: X を先に B の側で、Y と Z を後に A の側で回す）。振りは上下が非対称でよいピラミッドの形
            settings.mSwingType = JPH::ESwingType::Pyramid;
            // 下限と上限とばね（回転は Bullet と同じ向きに読み、調整の倍率を当てる）
            const std::array<bool, JPH::SixDOFConstraintSettings::EAxis::Num> hasSpring = SetJointAxes(settings, joint, impl->m_tuning);
            JPH::TwoBodyConstraint* created = bodyInterface.CreateConstraint(&settings, impl->m_bodyIds[joint.m_bodyA], impl->m_bodyIds[joint.m_bodyB]);
            if (created == nullptr) {
                ENGINE_LOG_ERROR(std::format("failed: the joint {} could not be made in the physics world.", jointIndex));
                return false;
            }
            const JPH::Ref<JPH::Constraint> constraint = created;
            // SixDOFConstraintSettings から作った物なので、型は SixDOFConstraint。目標の位置と向きは既定の 0 と回転なし（休みの姿勢）
            auto& sixDof = static_cast<JPH::SixDOFConstraint&>(*created);
            for (int axisIndex = 0; axisIndex < JPH::SixDOFConstraintSettings::EAxis::Num; ++axisIndex) {
                if (hasSpring[axisIndex]) {
                    sixDof.SetMotorState(static_cast<JPH::SixDOFConstraintSettings::EAxis>(axisIndex), JPH::EMotorState::Position);
                }
            }
            impl->m_system->AddConstraint(constraint.GetPtr());
            impl->m_constraints.push_back(constraint);
            impl->m_constraintJoints.push_back(joint);
        }

        // 目標と絵の姿勢は休みの姿勢で始める（最初の Reset か Step で骨の姿勢になる）
        impl->m_currentTargets.reserve(rigidBodies.size());
        impl->m_bodyModelMatrices.reserve(rigidBodies.size());
        for (const BodyBinding& binding : impl->m_bindings) {
            impl->m_currentTargets.push_back(GetRestPose(binding));
            impl->m_bodyModelMatrices.push_back(ToModelMatrix(GetRestPose(binding)));
        }
        impl->m_stepTargets = impl->m_currentTargets;
        impl->m_previousTargets = impl->m_currentTargets;
        m_impl = std::move(impl);
        return true;
    }

    void ModelPhysicsWorld::SetTuning(const ModelPhysicsTuning& tuning) {
        const bool isUsable = IsUsableTuning(tuning);
        ENGINE_ASSERT(isUsable, "A physics tuning scale must be finite, not negative, and at least 1 for the rotation limit.");
        // 使えない値は Release でも当てない（剛体とジョイントの値が壊れるため）。同じ倍率なら書き替えない
        if (m_impl == nullptr || !isUsable || tuning == m_impl->m_tuning) {
            return;
        }
        m_impl->ApplyTuning(tuning);
    }

    void ModelPhysicsWorld::Finalize() { m_impl.reset(); }

    void ModelPhysicsWorld::Reset(const ModelSkeleton& skeleton, const ModelPose& pose, const Vector3& gravityDirection) {
        if (m_impl == nullptr) {
            return;
        }
        Impl& impl = *m_impl;
        if (!impl.ComputeTargets(skeleton, pose)) {
            return;
        }
        impl.SetGravity(gravityDirection);
        impl.ResetToTargets();
        impl.WriteBodyModelMatrices();
    }

    std::uint32_t ModelPhysicsWorld::Step(const ModelSkeleton& skeleton, const ModelPose& pose, float deltaTime, const Vector3& gravityDirection) {
        if (m_impl == nullptr || !std::isfinite(deltaTime) || deltaTime <= 0.0f) {
            return 0;
        }
        Impl& impl = *m_impl;
        if (!impl.ComputeTargets(skeleton, pose)) {
            return 0;
        }
        impl.SetGravity(gravityDirection);
        // Reset をまだしていないか、骨に付いて動く剛体が大きく飛んだ（ループの継ぎ目、瞬間移動）なら、刻む前に骨の姿勢へ置き直す
        if (!impl.m_hasPreviousTargets || impl.HasKinematicJump()) {
            impl.ResetToTargets();
        }

        // 時間をためて、固定の刻みで回す。i 回目の刻みの時刻は「前のフレームの時刻 − 前の余り + i × 刻み」で、骨に付いて動く剛体は、その時刻の
        // 骨の姿勢（前と今のフレームの間を時刻の比で補間した所）へ動かす（1 フレームの刻みの数が 1、2、3 と変わっても、錨の速さが変わらない）
        const double step = static_cast<double>(kStepSeconds);
        const double previousPending = impl.m_pendingSeconds;
        const double pending = previousPending + static_cast<double>(deltaTime);
        const double possibleCount = std::floor((pending + step * kStepCountTolerance) / step);
        // 上限を超えた分の時間は捨て、目標は i ÷ 上限 の所にする（最後の刻みで今の姿勢に着く）
        const bool isCapped = possibleCount > static_cast<double>(kMaxStepsPerFrame);
        const std::uint32_t stepCount = isCapped ? kMaxStepsPerFrame : static_cast<std::uint32_t>(possibleCount);
        for (std::uint32_t i = 1; i <= stepCount; ++i) {
            const double fraction = isCapped ? static_cast<double>(i) / static_cast<double>(kMaxStepsPerFrame)
                                             : std::clamp((static_cast<double>(i) * step - previousPending) / static_cast<double>(deltaTime), 0.0, 1.0);
            impl.MoveKinematicBodies(static_cast<float>(fraction));
            impl.UpdateOnce();
        }
        // 余りは、許し（刻み × 1e-6）の分だけ負になることがあるが、0 に切り上げない（切り上げると、その分だけ時間がずれていく）
        impl.m_pendingSeconds = isCapped ? 0.0 : pending - static_cast<double>(stepCount) * step;
        impl.m_previousTargets = impl.m_currentTargets;

        // 壊れた剛体（有限でない姿勢）は、骨の姿勢へ置き直す
        if (!impl.AreDynamicBodiesFinite()) {
            if (!impl.m_hasWarnedNonFinite) {
                ENGINE_LOG_WARN("a rigid body of a swing physics world got a non-finite pose; the rigid bodies are put back to the bones.");
                impl.m_hasWarnedNonFinite = true;
            }
            impl.ResetToTargets();
        }
        impl.WriteBodyModelMatrices();
        return stepCount;
    }

    std::span<const Matrix> ModelPhysicsWorld::GetBodyModelMatrices() const {
        if (m_impl == nullptr) {
            return {};
        }
        return m_impl->m_bodyModelMatrices;
    }

    double ModelPhysicsWorld::GetPendingSeconds() const { return m_impl != nullptr ? m_impl->m_pendingSeconds : 0.0; }

    std::size_t ModelPhysicsWorld::GetWeldedBodyCount() const { return m_impl != nullptr ? m_impl->m_weldedBodies.size() : 0; }
} // namespace Engine
