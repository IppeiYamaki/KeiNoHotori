#include "Engine/Scene/Components/Collider.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <optional>

#include "Engine/Scene/Components/Rigidbody.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Math/FiniteChecks.h"
#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Quaternion.h"

#include "Engine/Scene/Reflection/ComponentRegistration.h"

#if ENGINE_DEBUG_TOOLS
#include "Engine/Render/DebugDraw.h"
#include "Engine/Scene/DebugCode.h"
#include "Engine/Utility/CodeLiteral.h"
#include "Engine/Utility/Math/Vector4.h"
#endif

namespace Engine {
    namespace {
        /// @brief ワールド行列の軸の長さを 0 とみなす値。
        constexpr float kMinAxisLength = 1.0e-12f;

        /// @brief 軸を直交させた残りを 0 とみなす、最も長い軸に対する割合。
        constexpr float kRelativeAxisEpsilon = 1.0e-6f;

        [[nodiscard]] bool IsPositiveFinite(float value) { return value > 0.0f && std::isfinite(value); }

        /// @brief 回転 rotation で回した X / Y / Z 軸（長さ 1）。
        /// @note  回転の長さが 1 でなくても、軸の長さを 1 にして使う。長さが 0 か有限でなく、軸が作れないときは、回さない軸を返す。
        [[nodiscard]] std::array<Vector3, 3> GetRotatedAxes(const Quaternion& rotation) {
            std::array<Vector3, 3> axes = { rotation.Rotate(Vector3::Right()), rotation.Rotate(Vector3::Up()), rotation.Rotate(Vector3::Forward()) };
            for (Vector3& axis : axes) {
                const float length = axis.Length();
                if (!(length > kMinAxisLength) || !std::isfinite(length)) {
                    return { Vector3::Right(), Vector3::Up(), Vector3::Forward() };
                }
                axis = axis / length;
            }
            return axes;
        }

        /// @brief 長さ 1 の軸 first と、first と平行でない向き second から、互いに直交する長さ 1 の 3 つの軸 { first, second を直交させたもの, 外積 } を作る。
        /// @param minPerpendicularLength second の、first に直交する成分の長さが、これ以下なら作らない
        /// @note  second から first の成分を 2 回引く（平行に近いと、1 回目は桁落ちで直交しきらないため。2 回目は桁落ちしない）。
        [[nodiscard]] std::optional<std::array<Vector3, 3>> TryBuildAxesFrom(const Vector3& first, const Vector3& second, float minPerpendicularLength) {
            const Vector3 perpendicular = second - first * first.Dot(second);
            const float perpendicularLength = perpendicular.Length();
            if (!(perpendicularLength > minPerpendicularLength) || !(perpendicularLength > kMinAxisLength)) {
                return std::nullopt;
            }
            const Vector3 unitPerpendicular = perpendicular / perpendicularLength;
            const Vector3 refined = unitPerpendicular - first * first.Dot(unitPerpendicular);
            const Vector3 secondAxis = refined / refined.Length();
            return std::array<Vector3, 3>{ first, secondAxis, first.Cross(secondAxis) };
        }

        /// @brief ワールド行列の 3 つの軸 rows（長さが大きさ、向きが回転・反転・ゆがみを表す）から、互いに直交する長さ 1 の 3 つの軸を作る。
        /// @param fallback すべての軸の長さが 0 のときなどに、向きを決めるのに使う回転
        /// @note  ふつうは X、Y の順に直交させるので、返す軸はローカルの X / Y / Z の順になる（ゆがみがなければ、見た目の軸と同じ向き）。
        ///        X か Y の軸の長さが 0 か、X と Y が平行なときは、長い軸から順に使う（返す軸の順番はローカルの順とは限らない）。
        [[nodiscard]] std::array<Vector3, 3> BuildOrthonormalAxes(const std::array<Vector3, 3>& rows, const Quaternion& fallback) {
            const std::array<float, 3> lengths = { rows[0].Length(), rows[1].Length(), rows[2].Length() };
            if (lengths[0] > kMinAxisLength && lengths[1] > kMinAxisLength) {
                if (const auto axes = TryBuildAxesFrom(rows[0] / lengths[0], rows[1], kRelativeAxisEpsilon * std::max(lengths[0], lengths[1]))) {
                    return *axes;
                }
            }
            const std::array<Vector3, 3> fallbackAxes = GetRotatedAxes(fallback);
            std::array<std::size_t, 3> order = { 0, 1, 2 };
            std::sort(order.begin(), order.end(), [&lengths](std::size_t lhs, std::size_t rhs) { return lengths[lhs] > lengths[rhs]; });
            if (!(lengths[order[0]] > kMinAxisLength)) {
                return fallbackAxes;
            }
            const Vector3 first = rows[order[0]] / lengths[order[0]];
            for (const std::size_t index : { order[1], order[2] }) {
                if (const auto axes = TryBuildAxesFrom(first, rows[index], kRelativeAxisEpsilon * lengths[order[0]])) {
                    return *axes;
                }
            }
            // 残りの軸の長さが 0 か、first と平行: first に直交する向きを、fallback の軸から作る
            // （fallback の軸は長さ 1 で互いに直交するので、どれか 1 つは first に直交する成分の長さが 0.5 より大きい）
            for (const Vector3& axis : fallbackAxes) {
                if (const auto axes = TryBuildAxesFrom(first, axis, 0.5f)) {
                    return *axes;
                }
            }
            return fallbackAxes;
        }

        /// @brief インスペクターの寸法の範囲と速さ。半径と箱の大きさは 0 より大きくないとセッターがアサートで止まるので、範囲の下を 0 にしない。
        constexpr float kMinShapeSize = 0.001f;
        constexpr float kMaxShapeSize = 1000.0f;
        constexpr float kRadiusDragSpeed = 0.005f;
        constexpr float kSizeDragSpeed = 0.01f;
        constexpr float kMaxFriction = 10.0f;
        constexpr float kFrictionDragSpeed = 0.01f;

        /// @brief 欄の表の書き込み: 形を shapeType にし、3 つの寸法（半径、箱の大きさ、カプセルの高さ）を入れる。
        /// @note  形のセッターは、その形の寸法だけを入れて形を変えるので、今の形で使わない寸法も、その寸法を持つ形のセッターで入れてから、
        ///        shapeType のセッターを呼ぶ（ファイルから読むときに、形の欄の後に読むほかの形の寸法も残し、後で形を変えたときに同じ値にするため）。
        ///        値はどれもセッターの範囲の中で渡す（欄の範囲で守る。持っている値はいつも正しい）。
        void ApplyShape(Collider& collider, CollisionShapeType shapeType, float radius, const Vector3& size, float height) {
            collider.SetBox(size);
            collider.SetCapsule(radius, height);
            switch (shapeType) {
            case CollisionShapeType::Sphere:  collider.SetSphere(radius); break;
            case CollisionShapeType::Box:     collider.SetBox(size); break;
            case CollisionShapeType::Capsule: break; // 直前の SetCapsule で済んでいる
            }
        }

#if ENGINE_DEBUG_TOOLS
        /// @brief デバッグの線の色（Collider の種類ごと）。
        constexpr Vector4 kTriggerColor(1.0f, 0.3f, 1.0f, 1.0f);
        constexpr Vector4 kStaticColor(0.75f, 0.75f, 0.75f, 1.0f);
        constexpr Vector4 kDynamicColor(0.2f, 1.0f, 0.3f, 1.0f);
        constexpr Vector4 kSleepingColor(0.15f, 0.5f, 0.2f, 1.0f);
        constexpr Vector4 kKinematicColor(0.2f, 0.7f, 1.0f, 1.0f);

        /// @brief collider の種類ごとの、デバッグの線の色。
        /// @note  静的かどうかは、同じ GameObject に、有効で取り除く予約の無い Rigidbody があるかで決める
        ///        （PhysicsSystem は OnStart が済んだものだけを見るので、Rigidbody の OnStart が済む前のフレーム（付けたフレームなど）は違うことがある）。
        [[nodiscard]] const Vector4& GetDebugColor(const Collider& collider) {
            if (collider.IsTrigger()) {
                return kTriggerColor;
            }
            const Rigidbody* body = collider.GetGameObject().FindComponent<Rigidbody>();
            if (body == nullptr || !body->IsActiveAndEnabled() || body->IsPendingDestroy()) {
                return kStaticColor;
            }
            if (body->IsKinematic()) {
                return kKinematicColor;
            }
            return body->IsSleeping() ? kSleepingColor : kDynamicColor;
        }
#endif
    } // namespace

    Collider::Collider() = default;

    Collider::~Collider() = default;

    void Collider::SetSphere(float radius) {
        const bool isValid = IsPositiveFinite(radius);
        ENGINE_ASSERT(isValid, "Sphere radius must be positive and finite.");
        if (isValid) {
            m_shapeType = CollisionShapeType::Sphere;
            m_radius = radius;
            WakeAttachedBody();
        }
    }

    void Collider::SetBox(const Vector3& size) {
        const bool isValid = IsPositiveFinite(size.x) && IsPositiveFinite(size.y) && IsPositiveFinite(size.z);
        ENGINE_ASSERT(isValid, "Box size must be positive and finite.");
        if (isValid) {
            m_shapeType = CollisionShapeType::Box;
            m_size = size;
            WakeAttachedBody();
        }
    }

    void Collider::SetCapsule(float radius, float height) {
        const bool isValid = IsPositiveFinite(radius) && height >= 0.0f && std::isfinite(height);
        ENGINE_ASSERT(isValid, "Capsule radius must be positive and height must not be negative (both finite).");
        if (isValid) {
            m_shapeType = CollisionShapeType::Capsule;
            m_radius = radius;
            m_height = height;
            WakeAttachedBody();
        }
    }

    void Collider::SetCenter(const Vector3& center) {
        const bool isValid = IsFinite(center);
        ENGINE_ASSERT(isValid, "Collider center must be finite.");
        if (isValid) {
            m_center = center;
            WakeAttachedBody();
        }
    }

    void Collider::SetFriction(float friction) {
        const bool isValid = friction >= 0.0f && std::isfinite(friction);
        ENGINE_ASSERT(isValid, "Friction must be finite and not negative.");
        if (isValid) {
            m_friction = friction;
            WakeAttachedBody();
        }
    }

    void Collider::SetBounciness(float bounciness) {
        const bool isValid = bounciness >= 0.0f && bounciness <= 1.0f;
        ENGINE_ASSERT(isValid, "Bounciness must be between 0 and 1.");
        if (isValid) {
            m_bounciness = bounciness;
            WakeAttachedBody();
        }
    }

    void Collider::SetRollingFriction(float rollingFriction) {
        const bool isValid = rollingFriction >= 0.0f && std::isfinite(rollingFriction);
        ENGINE_ASSERT(isValid, "Rolling friction must be finite and not negative.");
        if (isValid) {
            m_rollingFriction = rollingFriction;
            WakeAttachedBody();
        }
    }

    void Collider::SetTrigger(bool isTrigger) {
        m_isTrigger = isTrigger;
        WakeAttachedBody();
    }

    void Collider::WakeAttachedBody() {
        m_hasChangedValues = true;
        if (Rigidbody* body = GetGameObject().FindComponent<Rigidbody>()) {
            body->WakeUp();
        }
    }

    CollisionShape Collider::BuildWorldShape() const {
        const Transform& transform = GetTransform();
        const Matrix& world = transform.GetWorldMatrix();
        const Vector3 center = world.TransformPoint(m_center);
        // ワールド行列の軸（ローカルの X / Y / Z 軸がワールドでどうなるか。長さが大きさ、向きが回転・反転・ゆがみ）。
        // 描画も同じワールド行列を使うので、見た目と形がそろう（回転の連なり GetWorldRotation は、祖先の反転を表せない）
        const std::array<Vector3, 3> rows = {
            world.TransformDirection(Vector3::Right()),
            world.TransformDirection(Vector3::Up()),
            world.TransformDirection(Vector3::Forward()),
        };
        const std::array<float, 3> lengths = { rows[0].Length(), rows[1].Length(), rows[2].Length() };
        switch (m_shapeType) {
        case CollisionShapeType::Sphere:
            return CollisionShape::FromSphere(center, m_radius * std::max({ lengths[0], lengths[1], lengths[2] }));
        case CollisionShapeType::Box: {
            // 向きはワールド行列の軸を直交させたもの。大きさは、見た目の形（ゆがんでいれば平行六面体）を、その向きの箱で囲む大きさ
            // （ゆがんでいなければ、見た目の箱と同じになる）
            const std::array<Vector3, 3> axes = BuildOrthonormalAxes(rows, transform.GetWorldRotation());
            const std::array<float, 3> halfSizes = { m_size.x * 0.5f, m_size.y * 0.5f, m_size.z * 0.5f };
            std::array<float, 3> halfExtents = {};
            for (std::size_t j = 0; j < 3; ++j) {
                for (std::size_t i = 0; i < 3; ++i) {
                    halfExtents[j] += std::fabs(rows[i].Dot(axes[j])) * halfSizes[i];
                }
            }
            return CollisionShape::FromBoxAxes(center, axes[0], axes[1], axes[2], Vector3(halfExtents[0], halfExtents[1], halfExtents[2]));
        }
        case CollisionShapeType::Capsule: {
            const float radius = m_radius * std::max(lengths[0], lengths[2]);
            const float halfSegment = std::max(m_height * 0.5f * lengths[1] - radius, 0.0f);
            // 軸の向きは、ワールド行列の Y 軸（反転やゆがみがあっても、見た目の軸の向きになる）
            const Vector3 axisDirection = lengths[1] > kMinAxisLength ? rows[1] / lengths[1] : GetRotatedAxes(transform.GetWorldRotation())[1];
            const Vector3 halfAxis = axisDirection * halfSegment;
            return CollisionShape::FromCapsule(center - halfAxis, center + halfAxis, radius);
        }
        }
        return CollisionShape::FromSphere(center, 0.0f);
    }

#if ENGINE_DEBUG_TOOLS
    void Collider::OnDebugDraw(DebugDraw& draw) const {
        const CollisionShape shape = BuildWorldShape();
        const Vector4& color = GetDebugColor(*this);
        switch (shape.m_type) {
        case CollisionShapeType::Sphere:
            draw.Sphere(shape.m_center, shape.m_radius, color);
            break;
        case CollisionShapeType::Box: {
            // 1 辺 1 の立方体を、箱の軸の向きに全体の大きさ（中心から面までの距離の 2 倍）だけ伸ばし、中心へ動かす行列
            // （行ベクトルに右から掛けるので、1〜3 行目が伸ばした軸、4 行目が中心。4 列目は単位行列のまま）
            const std::array<Vector3, 4> rows = {
                shape.m_axisX * (shape.m_halfExtents.x * 2.0f),
                shape.m_axisY * (shape.m_halfExtents.y * 2.0f),
                shape.m_axisZ * (shape.m_halfExtents.z * 2.0f),
                shape.m_center,
            };
            Matrix transform;
            for (std::size_t i = 0; i < rows.size(); ++i) {
                const int row = static_cast<int>(i);
                transform.Set(row, 0, rows[i].x);
                transform.Set(row, 1, rows[i].y);
                transform.Set(row, 2, rows[i].z);
            }
            draw.Box(transform, color);
            break;
        }
        case CollisionShapeType::Capsule:
            draw.Capsule(shape.m_segmentStart, shape.m_segmentEnd, shape.m_radius, color);
            break;
        }
    }
#endif

    void Collider::Describe(TypeBuilder<Collider>& t) {
        // 形の欄を先に並べる（ファイルから読むとき、形を決めてから寸法を入れる）。寸法の欄は今の形で使う物だけを出し（半径は球とカプセルで同じ値）、
        // 書き込みは今の形のセッターを通す（ApplyShape。持っている値はいつも正しいので、形を変えてもセッターのアサートに当たらない）。保存は形によらず全部
        t.Property("shapeType", &Collider::GetShapeType, [](Collider& collider, CollisionShapeType shapeType) { ApplyShape(collider, shapeType, collider.GetRadius(), collider.GetSize(), collider.GetHeight()); })
            .Label("形", "Shape")
            .Enum({ EnumItem(CollisionShapeType::Sphere, "Sphere", "Sphere", "Sphere"), EnumItem(CollisionShapeType::Box, "Box", "Box", "Box"),
                EnumItem(CollisionShapeType::Capsule, "Capsule", "Capsule", "Capsule") })
            .NoCode(); // 形と寸法のコピーの行は、今の形のセッター 1 行を BuildDebugCode が書く
        t.Property("radius", &Collider::GetRadius, [](Collider& collider, float radius) { ApplyShape(collider, collider.GetShapeType(), radius, collider.GetSize(), collider.GetHeight()); })
            .Label("半径", "Radius")
            .Speed(kRadiusDragSpeed)
            .DragRange(kMinShapeSize, kMaxShapeSize).MinExclusive(0.0)
            .VisibleIf([](const Collider& collider) { return collider.GetShapeType() != CollisionShapeType::Box; })
            .NoCode();
        t.Property("size", &Collider::GetSize, [](Collider& collider, const Vector3& size) { ApplyShape(collider, collider.GetShapeType(), collider.GetRadius(), size, collider.GetHeight()); })
            .Label("大きさ", "Size")
            .Speed(kSizeDragSpeed)
            .DragRange(kMinShapeSize, kMaxShapeSize).MinExclusive(0.0)
            .VisibleIf([](const Collider& collider) { return collider.GetShapeType() == CollisionShapeType::Box; })
            .NoCode();
        t.Property("height", &Collider::GetHeight, [](Collider& collider, float height) { ApplyShape(collider, collider.GetShapeType(), collider.GetRadius(), collider.GetSize(), height); })
            .Label("高さ", "Height")
            .Speed(kSizeDragSpeed)
            .DragRange(0.0, kMaxShapeSize).Min(0.0)
            .VisibleIf([](const Collider& collider) { return collider.GetShapeType() == CollisionShapeType::Capsule; })
            .NoCode();
        ENGINE_PROPERTY(t, "center", GetCenter, SetCenter).Label("中心", "Center");
        ENGINE_PROPERTY(t, "friction", GetFriction, SetFriction).Label("摩擦", "Friction").Speed(kFrictionDragSpeed).DragRange(0.0, kMaxFriction).Min(0.0);
        ENGINE_PROPERTY(t, "bounciness", GetBounciness, SetBounciness).Label("跳ね返り", "Bounciness").Speed(kFrictionDragSpeed).Range(0.0, 1.0);
        ENGINE_PROPERTY(t, "rollingFriction", GetRollingFriction, SetRollingFriction)
            .Label("転がりの抵抗", "Rolling friction")
            .Speed(kFrictionDragSpeed * 0.1f)
            .DragRange(0.0, 1.0).Min(0.0);
        ENGINE_PROPERTY(t, "trigger", IsTrigger, SetTrigger).Label("Trigger", "Trigger");
    }

#if ENGINE_DEBUG_TOOLS
    DebugCode Collider::BuildDebugCode() const {
        DebugCode code;
        // 今の形のセッターの 1 行だけを出す（形で呼ぶセッターが変わるので、欄の表では書けない。中心、摩擦、跳ね返り、転がりの抵抗、Trigger の行は
        // 欄の表が出す。形のセッターはそれらを変えないので、表の行との順番に意味は無い）
        switch (m_shapeType) {
        case CollisionShapeType::Sphere:  code.m_calls.push_back("SetSphere(" + ToCodeLiteral(m_radius) + ")"); break;
        case CollisionShapeType::Box:     code.m_calls.push_back("SetBox(" + ToCodeLiteral(m_size) + ")"); break;
        case CollisionShapeType::Capsule: code.m_calls.push_back("SetCapsule(" + ToCodeLiteral(m_radius) + ", " + ToCodeLiteral(m_height) + ")"); break;
        }
        return code;
    }
#endif

    ENGINE_REGISTER_COMPONENT(Collider, "Physics");
} // namespace Engine
