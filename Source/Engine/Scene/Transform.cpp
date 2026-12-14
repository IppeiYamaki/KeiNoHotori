#include "Engine/Scene/Transform.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>

#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Math/FiniteChecks.h"
#include "Engine/Utility/Math/MathConstants.h"

namespace Engine {
    namespace {
        /// @brief 行列の row 行目の 3 成分。
        [[nodiscard]] Vector3 GetRow3(const Matrix& matrix, int row) { return { matrix.Get(row, 0), matrix.Get(row, 1), matrix.Get(row, 2) }; }

        /// @brief 2 つの回転の近さ（1 で同じ回転。q と -q は同じ回転なので絶対値を取る）。
        [[nodiscard]] float GetRotationSimilarity(const Quaternion& a, const Quaternion& b) {
            return std::abs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w);
        }

        /// @brief 行列の左上 3x3 の各行（回した後の各軸に、その軸の大きさを掛けたもの）を、長さ 1 の軸と長さに分けたもの。
        struct AxisBasis final {
            Vector3 m_axes[3];          ///< 長さ 1 の軸。長さ 0 の行が 1 つだけなら、残りの 2 つの外積で補う
            float m_lengths[3] = {};    ///< 各行の長さ（長さ 0 と見なした行は 0）
            float m_determinant = 1.0f; ///< 長さ 1 の軸の行列式（負なら反転を含む。0 に近いと向きは当てにならない）
            bool m_isSkewed = false;    ///< 軸が互いに直交していないか（ゆがみがあるか）
        };

        /// @brief 回転と、各軸の大きさに掛ける符号の組。
        struct SignedRotation final {
            Quaternion m_rotation;
            Vector3 m_signs = Vector3::One();
        };

        /// @brief matrix の左上 3x3 を AxisBasis に分ける。長さ 0 の行が 2 つ以上あれば false。
        /// @param worldMatrix 長さ 0 と見なすかを決めるワールド行列（matrix の行 i はワールドの軸 i に対応する）。
        ///                    行の長さ 0 はワールドで判定する（matrix の行だけが小さくても、ワールドでは小さくないことがあるため）
        [[nodiscard]] bool TryGetAxisBasis(const Matrix& matrix, const Matrix& worldMatrix, AxisBasis& outBasis) {
            const float orthogonalTolerance = 1.0e-4f;
            // 一番長い軸の 1 万分の 1 以下の軸は長さ 0 と見なす（0 の大きさを掛けた後の軸は、計算の誤差で向きが当てにならないため）
            const float zeroLengthRatio = 1.0e-4f;
            float worldLengths[3] = {};
            float maxWorldLength = 0.0f;
            for (int axis = 0; axis < 3; ++axis) {
                outBasis.m_axes[axis] = GetRow3(matrix, axis);
                outBasis.m_lengths[axis] = outBasis.m_axes[axis].Length();
                worldLengths[axis] = GetRow3(worldMatrix, axis).Length();
                maxWorldLength = std::max(maxWorldLength, worldLengths[axis]);
            }
            int zeroAxis = -1;
            for (int axis = 0; axis < 3; ++axis) {
                if (worldLengths[axis] <= zeroLengthRatio * maxWorldLength || outBasis.m_lengths[axis] <= 0.0f) {
                    if (zeroAxis >= 0) {
                        return false;
                    }
                    zeroAxis = axis;
                    outBasis.m_lengths[axis] = 0.0f;
                    continue;
                }
                outBasis.m_axes[axis] = outBasis.m_axes[axis] / outBasis.m_lengths[axis];
            }
            if (zeroAxis >= 0) {
                // 長さ 0 の軸は、残りの 2 つに直交する向きで補う（大きさは 0 なので、どちらの向きでも行列は同じ）
                const Vector3& next = outBasis.m_axes[(zeroAxis + 1) % 3];
                const Vector3& afterNext = outBasis.m_axes[(zeroAxis + 2) % 3];
                outBasis.m_axes[zeroAxis] = next.Cross(afterNext).Normalized();
                if (outBasis.m_axes[zeroAxis].LengthSquared() <= 0.0f) {
                    return false;
                }
            }
            const Vector3* axes = outBasis.m_axes;
            outBasis.m_isSkewed = std::abs(axes[0].Dot(axes[1])) > orthogonalTolerance || std::abs(axes[1].Dot(axes[2])) > orthogonalTolerance ||
                std::abs(axes[2].Dot(axes[0])) > orthogonalTolerance;
            outBasis.m_determinant = axes[0].Dot(axes[1].Cross(axes[2]));
            return true;
        }

        /// @brief 軸の符号の選び方のうち、回転になるもの（符号の積が行列式の符号と同じもの）の中で、回転が hint に一番近いものを選ぶ。
        [[nodiscard]] SignedRotation ChooseRotationClosestTo(const AxisBasis& basis, const Quaternion& hint) {
            const float determinantSign = basis.m_determinant < 0.0f ? -1.0f : 1.0f;
            SignedRotation best;
            float bestSimilarity = -1.0f;
            for (const float upSign : { 1.0f, -1.0f }) {
                for (const float forwardSign : { 1.0f, -1.0f }) {
                    // 行ベクトルの規約なので、各行が回した後の各軸。前（行 2）と上（行 1）から回転を作る（右は外積で決まる）
                    const Quaternion candidate = Quaternion::LookRotation(basis.m_axes[2] * forwardSign, basis.m_axes[1] * upSign);
                    const float similarity = GetRotationSimilarity(candidate, hint);
                    if (similarity > bestSimilarity) {
                        bestSimilarity = similarity;
                        best.m_rotation = candidate;
                        best.m_signs = Vector3(determinantSign * upSign * forwardSign, upSign, forwardSign);
                    }
                }
            }
            return best;
        }

        /// @brief transform と、その祖先のどれかが、負の大きさ（反転）を持つか。
        [[nodiscard]] bool HasNegativeScaleInChain(const Transform* transform) {
            for (; transform != nullptr; transform = transform->FindParent()) {
                const Vector3& scale = transform->GetLocalScale();
                if (scale.x < 0.0f || scale.y < 0.0f || scale.z < 0.0f) {
                    return true;
                }
            }
            return false;
        }
    } // namespace

    Transform::Transform(GameObject& gameObject) : m_gameObject(&gameObject) {}

    Transform::~Transform() {
        if (m_parent != nullptr) {
            m_parent->RemoveChild(this);
        }
        for (Transform* child : m_children) {
            child->m_parent = nullptr;
            child->MarkWorldDirty();
        }
    }

    void Transform::SetLocalPosition(const Vector3& position) {
        m_localPosition = position;
        MarkWorldDirty();
    }

    void Transform::SetLocalRotation(const Quaternion& rotation) {
        m_localRotation = rotation;
        MarkWorldDirty();
    }

    void Transform::SetLocalScale(const Vector3& scale) {
        m_localScale = scale;
        MarkWorldDirty();
    }

    const Matrix& Transform::GetWorldMatrix() const {
        if (m_isWorldDirty) {
            const Matrix local = Matrix::FromTranslationRotationScale(m_localPosition, m_localRotation, m_localScale);
            m_worldMatrix = m_parent != nullptr ? local * m_parent->GetWorldMatrix() : local;
            m_isWorldDirty = false;
        }
        return m_worldMatrix;
    }

    Vector3 Transform::GetWorldPosition() const {
        const Matrix& world = GetWorldMatrix();
        return { world.Get(3, 0), world.Get(3, 1), world.Get(3, 2) };
    }

    Quaternion Transform::GetWorldRotation() const {
        return m_parent != nullptr ? m_localRotation * m_parent->GetWorldRotation() : m_localRotation;
    }

    Vector3 Transform::GetWorldScale() const {
        const Matrix& world = GetWorldMatrix();
        const auto axisLength = [&world](int row) { return Vector3(world.Get(row, 0), world.Get(row, 1), world.Get(row, 2)).Length(); };
        return { axisLength(0), axisLength(1), axisLength(2) };
    }

    void Transform::SetWorldPosition(const Vector3& position) {
        if (m_parent == nullptr) {
            SetLocalPosition(position);
            return;
        }
        bool isInvertible = false;
        const Matrix parentInverse = m_parent->GetWorldMatrix().Inverse(&isInvertible);
        if (isInvertible) {
            // 親の位置を先に引いてから戻す（親が原点から遠くても精度が落ちにくい）
            SetLocalPosition(parentInverse.TransformDirection(position - m_parent->GetWorldPosition()));
        }
    }

    bool Transform::CanSetWorldPosition() const {
        if (m_parent == nullptr) {
            return true;
        }
        for (const Transform* ancestor = m_parent; ancestor != nullptr; ancestor = ancestor->m_parent) {
            const Vector3& scale = ancestor->m_localScale;
            if (scale.x == 0.0f || scale.y == 0.0f || scale.z == 0.0f) {
                return false;
            }
        }
        bool isInvertible = false;
        const Matrix inverse = m_parent->GetWorldMatrix().Inverse(&isInvertible);
        if (!isInvertible) {
            return false;
        }
        for (int row = 0; row < 4; ++row) {
            for (int column = 0; column < 4; ++column) {
                if (!std::isfinite(inverse.Get(row, column))) {
                    return false;
                }
            }
        }
        return true;
    }

    bool Transform::TrySetWorldPosition(const Vector3& position) {
        const Vector3 previous = m_localPosition;
        SetWorldPosition(position);
        if (IsFinite(m_localPosition)) {
            return true;
        }
        SetLocalPosition(previous);
        return false;
    }

    void Transform::SetWorldRotation(const Quaternion& rotation) {
        // world = local * parentWorld なので local = world * parentWorld^-1
        SetLocalRotation(m_parent != nullptr ? rotation * m_parent->GetWorldRotation().Inverse() : rotation);
    }

    Vector3 Transform::Forward() const { return GetWorldRotation().Rotate(Vector3::Forward()); }

    Vector3 Transform::Right() const { return GetWorldRotation().Rotate(Vector3::Right()); }

    Vector3 Transform::Up() const { return GetWorldRotation().Rotate(Vector3::Up()); }

    void Transform::LookAt(const Vector3& target, const Vector3& up) {
        const Vector3 direction = target - GetWorldPosition();
        if (direction.LengthSquared() < Math::kEpsilon * Math::kEpsilon) {
            return;
        }
        SetWorldRotation(Quaternion::LookRotation(direction, up));
    }

    void Transform::SetParent(Transform* parent, bool shouldKeepWorld) {
        if (parent == m_parent) {
            return;
        }
        for (const Transform* ancestor = parent; ancestor != nullptr; ancestor = ancestor->m_parent) {
            if (ancestor == this) {
                ENGINE_ASSERT(false, "Cannot set itself or its descendant as the parent.");
                return;
            }
        }
        if (parent != nullptr && parent->m_gameObject->m_scene != m_gameObject->m_scene) {
            ENGINE_ASSERT(false, "Cannot set a transform in another scene as the parent.");
            return;
        }

        ChangeParent(parent, shouldKeepWorld);

        // 親の有効・無効が変わったかもしれないので、自分と子孫の Component の状態を合わせる
        m_gameObject->RefreshRunningStates();
    }

    void Transform::ChangeParent(Transform* parent, bool shouldKeepWorld) {
        const Matrix worldMatrix = GetWorldMatrix();
        const Quaternion worldRotation = GetWorldRotation();
        // 自分、前の親の連なり、新しい親の連なりのどこかに反転があるか（回転の連なりでは反転を表せないため）
        const bool hasReflection = HasNegativeScaleInChain(this) || HasNegativeScaleInChain(parent);

        if (m_parent != nullptr) {
            m_parent->RemoveChild(this);
            if (parent == nullptr) {
                // 親から外した物は、根の並びの最後に入る（前の親がまだ付いている間に呼ぶ。並びに残る自分の古い行が、親を持つ行として詰められる）
                m_gameObject->m_scene->AddRootTransform(*this);
            }
        }
        else {
            m_gameObject->m_scene->MarkRootTransformRemoved();
        }
        m_parent = parent;
        if (m_parent != nullptr) {
            m_parent->m_children.push_back(this);
        }
        MarkWorldDirty();

        if (shouldKeepWorld) {
            KeepWorld(worldMatrix, worldRotation, hasReflection);
        }
    }

    void Transform::MarkWorldDirty() {
        // 汚れている Transform の子孫はすべて汚れている（計算し直すときは必ず親から先に計算する）ので、ここで止めてよい
        if (m_isWorldDirty) {
            return;
        }
        m_isWorldDirty = true;
        for (Transform* child : m_children) {
            child->MarkWorldDirty();
        }
    }

    void Transform::RemoveChild(const Transform* child) { std::erase(m_children, child); }

    std::size_t Transform::GetSiblingIndex() const {
        if (m_parent == nullptr) {
            return m_gameObject->m_scene->GetRootIndex(*this);
        }
        const auto found = std::find(m_parent->m_children.begin(), m_parent->m_children.end(), this);
        return static_cast<std::size_t>(found - m_parent->m_children.begin());
    }

    void Transform::SetSiblingIndex(std::size_t index) {
        if (m_parent == nullptr) {
            m_gameObject->m_scene->SetRootIndex(*this, index);
            return;
        }
        std::vector<Transform*>& siblings = m_parent->m_children;
        std::erase(siblings, this);
        siblings.insert(siblings.begin() + static_cast<std::ptrdiff_t>(std::min(index, siblings.size())), this);
    }

    void Transform::KeepWorld(const Matrix& worldMatrix, const Quaternion& worldRotation, bool hasReflection) {
        // 回転の連なり（GetWorldRotation と同じ定義）で前のワールドの回転を保つときのローカルの回転
        const Quaternion chainRotation = m_parent != nullptr ? (worldRotation * m_parent->GetWorldRotation().Inverse()).Normalized() : worldRotation;

        Matrix parentInverse;
        bool isParentInvertible = true;
        if (m_parent != nullptr) {
            parentInverse = m_parent->GetWorldMatrix().Inverse(&isParentInvertible);
        }
        if (!isParentInvertible) {
            // 親が大きさ 0 の軸を持つと位置と大きさを戻せないので、回転だけを合わせる
            m_localRotation = chainRotation;
            MarkWorldDirty();
            return;
        }

        // 位置: 親の位置を先に引いてから戻す（親が原点から遠くても精度が落ちにくい）
        const Vector3 worldPosition = GetRow3(worldMatrix, 3);
        m_localPosition = m_parent != nullptr ? parentInverse.TransformDirection(worldPosition - m_parent->GetWorldPosition()) : worldPosition;

        // 回転 rotation のとき、ローカルの大きさが 1 のワールドの軸（expected）
        const auto getExpectedAxis = [this](const Quaternion& rotation, int axis) {
            const Vector3 localAxes[] = { Vector3::Right(), Vector3::Up(), Vector3::Forward() };
            const Vector3 rotatedAxis = rotation.Rotate(localAxes[axis]);
            return m_parent != nullptr ? m_parent->GetWorldMatrix().TransformDirection(rotatedAxis) : rotatedAxis;
        };
        // 大きさ: 前のワールドの軸が expected に一番近くなる倍率（最小二乗）
        const auto fitScale = [this, &worldMatrix, &getExpectedAxis](const Quaternion& rotation) {
            float scales[] = { m_localScale.x, m_localScale.y, m_localScale.z };
            for (int axis = 0; axis < 3; ++axis) {
                const Vector3 expected = getExpectedAxis(rotation, axis);
                const float expectedLengthSquared = expected.LengthSquared();
                if (expectedLengthSquared > 0.0f) {
                    scales[axis] = GetRow3(worldMatrix, axis).Dot(expected) / expectedLengthSquared;
                }
            }
            return Vector3(scales[0], scales[1], scales[2]);
        };
        // 当てはめの誤差: 前のワールドの軸と、rotation と scale で作るワールドの軸の差の 2 乗の和
        const auto getFitError = [&worldMatrix, &getExpectedAxis](const Quaternion& rotation, const Vector3& scale) {
            const float scales[] = { scale.x, scale.y, scale.z };
            float error = 0.0f;
            for (int axis = 0; axis < 3; ++axis) {
                error += (GetRow3(worldMatrix, axis) - getExpectedAxis(rotation, axis) * scales[axis]).LengthSquared();
            }
            return error;
        };

        // ローカル行列（world * parentWorld^-1）の各行を軸に分ける
        const Matrix localMatrix = m_parent != nullptr ? worldMatrix * parentInverse : worldMatrix;
        AxisBasis basis;
        const bool hasBasis = TryGetAxisBasis(localMatrix, worldMatrix, basis);
        if (hasBasis && !basis.m_isSkewed) {
            // ゆがみがない: 正確に分ける。符号の選び方のうち、回転が前のワールドの回転に一番近いものを選ぶ（負の大きさを保つ）
            const SignedRotation signedRotation = ChooseRotationClosestTo(basis, chainRotation);
            m_localRotation = signedRotation.m_rotation;
            m_localScale = Vector3(signedRotation.m_signs.x * basis.m_lengths[0], signedRotation.m_signs.y * basis.m_lengths[1],
                signedRotation.m_signs.z * basis.m_lengths[2]);
            MarkWorldDirty();
            return;
        }

        // ゆがみがあって正確には表せない（または長さ 0 の軸が 2 つ以上ある）: 回転は前のワールドの回転を保ち、大きさは一番近い値にする。
        // ただし反転が絡むと、回転の連なりでは向きを表せず軸がつぶれることがあるので、ローカル行列の軸から作った回転と比べ、
        // 軸の向きが確かに反転している（行列式がはっきり負）か、誤差がずっと小さければ、そちらを使う
        Quaternion rotation = chainRotation;
        Vector3 scale = fitScale(chainRotation);
        if (hasBasis && hasReflection) {
            const float reliableNegativeDeterminant = -1.0e-3f;
            const float muchBetterRatio = 0.25f;
            const Quaternion axisRotation = ChooseRotationClosestTo(basis, chainRotation).m_rotation;
            const Vector3 axisScale = fitScale(axisRotation);
            if (basis.m_determinant < reliableNegativeDeterminant || getFitError(axisRotation, axisScale) < muchBetterRatio * getFitError(rotation, scale)) {
                rotation = axisRotation;
                scale = axisScale;
            }
        }
        m_localRotation = rotation;
        m_localScale = scale;
        MarkWorldDirty();
    }
} // namespace Engine
