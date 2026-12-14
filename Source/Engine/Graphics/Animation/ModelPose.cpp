#include "Engine/Graphics/Animation/ModelPose.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>

#include "Engine/Graphics/Animation/ModelPhysics.h"
#include "Engine/Graphics/Animation/ModelSkeleton.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Math/MathConstants.h"

namespace Engine {
    namespace {
        /// @brief 回転の軸の長さ（クォータニオンの x、y、z の長さ）がこれより小さければ、回転なしとみなす。
        constexpr float kMinRotationAxisLength = 1.0e-8f;

        /// @brief ターゲットと IK の骨の距離（m）がこれより小さければ、届いたとして解くのをやめる（回の初めに見る。1 回目の前も見るので、休みの姿勢では解かない）。
        constexpr float kIkReachedDistance = 1.0e-5f;

        /// @brief リンクから IK の骨とターゲットへの向きの長さ（m）がこれより小さければ、そのリンクは回さない（0 のベクトルを正規化しない）。
        constexpr float kMinIkVectorLength = 1.0e-6f;

        /// @brief 制限なしのリンクで、回す角度がこれより小さければ回さない（1e-3 度。saba と同じ）。
        constexpr float kMinIkAngle = Math::ToRadians(1.0e-3f);

        /// @brief 制限なしのリンクで、回す軸（2 つの向きの外積）の長さがこれより小さければ回さない。
        constexpr float kMinIkAxisLength = 1.0e-8f;

        /// @brief 回転の角度に比を掛けた回転（付与の比の当て方）。
        /// @note  軸と角度に分け、角度に比を掛けて作り直す（負の比は逆向きに回す。Slerp の外挿には頼らない）。
        ///        w が負なら先に符号を変えて、短い方の回り方（角度が 180 度以下）にする。角度は acos ではなく 2 · atan2(|v|, w) で出す（0 の近くでも正確）。
        [[nodiscard]] Quaternion ScaleRotationAngle(const Quaternion& rotation, float ratio) {
            const float sign = rotation.w < 0.0f ? -1.0f : 1.0f;
            const Vector3 axis(rotation.x * sign, rotation.y * sign, rotation.z * sign);
            const float axisLength = axis.Length();
            if (axisLength < kMinRotationAxisLength) {
                return Quaternion::Identity();
            }
            const float angle = 2.0f * std::atan2(axisLength, rotation.w * sign);
            return Quaternion::FromAxisAngle(axis / axisLength, angle * ratio);
        }

        /// @brief 行列の平行移動（骨のモデルの空間の位置）。
        [[nodiscard]] Vector3 GetMatrixPosition(const Matrix& matrix) { return Vector3(matrix.Get(3, 0), matrix.Get(3, 1), matrix.Get(3, 2)); }

        /// @brief モデルの空間の点を、骨の空間（骨の行列の回転の後の軸）に移す。骨の行列は回転と移動だけなので、逆は (点 - 移動) × 回転の転置。
        [[nodiscard]] Vector3 ToBoneSpace(const Matrix& boneMatrix, const Vector3& point) {
            const Vector3 offset = point - GetMatrixPosition(boneMatrix);
            // 行ベクトルなので、行 i が骨の空間の軸 i（モデルの空間）。その軸との内積が成分 i になる
            return Vector3(offset.x * boneMatrix.Get(0, 0) + offset.y * boneMatrix.Get(0, 1) + offset.z * boneMatrix.Get(0, 2),
                offset.x * boneMatrix.Get(1, 0) + offset.y * boneMatrix.Get(1, 1) + offset.z * boneMatrix.Get(1, 2),
                offset.x * boneMatrix.Get(2, 0) + offset.y * boneMatrix.Get(2, 1) + offset.z * boneMatrix.Get(2, 2));
        }

        /// @brief 回転と移動だけの行列の回転の部分（0〜2 行の 3x3）を、長さ 1 のクォータニオンにする（Matrix::Rotation の逆。符号は決めない）。
        /// @note  Matrix::Rotation（行ベクトル）の要素は、(0, 1) = 2(xy + zw)、(1, 0) = 2(xy - zw) のように q の成分で決まる。対角の和が正なら w を、
        ///        そうでなければいちばん大きい対角の要素の成分を平方根で出し、残りの成分を対角の外の要素の和か差から出す（割る数が 0 に近くならない）。
        [[nodiscard]] Quaternion GetMatrixRotation(const Matrix& matrix) {
            const float m00 = matrix.Get(0, 0);
            const float m01 = matrix.Get(0, 1);
            const float m02 = matrix.Get(0, 2);
            const float m10 = matrix.Get(1, 0);
            const float m11 = matrix.Get(1, 1);
            const float m12 = matrix.Get(1, 2);
            const float m20 = matrix.Get(2, 0);
            const float m21 = matrix.Get(2, 1);
            const float m22 = matrix.Get(2, 2);
            const float trace = m00 + m11 + m22;
            Quaternion rotation;
            if (trace > 0.0f) {
                const float s = std::sqrt(trace + 1.0f) * 2.0f; // 4w
                rotation = Quaternion((m12 - m21) / s, (m20 - m02) / s, (m01 - m10) / s, 0.25f * s);
            }
            else if (m00 > m11 && m00 > m22) {
                const float s = std::sqrt(1.0f + m00 - m11 - m22) * 2.0f; // 4x
                rotation = Quaternion(0.25f * s, (m01 + m10) / s, (m20 + m02) / s, (m12 - m21) / s);
            }
            else if (m11 > m22) {
                const float s = std::sqrt(1.0f + m11 - m00 - m22) * 2.0f; // 4y
                rotation = Quaternion((m01 + m10) / s, 0.25f * s, (m12 + m21) / s, (m20 - m02) / s);
            }
            else {
                const float s = std::sqrt(1.0f + m22 - m00 - m11) * 2.0f; // 4z
                rotation = Quaternion((m20 + m02) / s, (m12 + m21) / s, 0.25f * s, (m01 - m10) / s);
            }
            return rotation.Normalized();
        }

        /// @brief 軸の番号（0 が X、1 が Y、2 が Z）の単位ベクトル。
        [[nodiscard]] Vector3 GetAxisVector(std::uint32_t axis) { return axis == 0 ? Vector3::Right() : axis == 1 ? Vector3::Up()
                                                                                                                  : Vector3::Forward(); }

        /// @brief ベクトルの、軸の番号（0 が X、1 が Y、2 が Z）の成分。
        [[nodiscard]] float GetAxisComponent(const Vector3& vector, std::uint32_t axis) { return axis == 0 ? vector.x : axis == 1 ? vector.y
                                                                                                                                  : vector.z; }
    } // namespace

    ModelPose::ModelPose(const ModelSkeleton& skeleton)
        : m_localPoses(skeleton.GetBones().size()), m_ikRotations(skeleton.GetBones().size(), Quaternion::Identity()), m_localRotations(skeleton.GetBones().size(), Quaternion::Identity()), m_ikStates(skeleton.GetBones().size(), IkBoneState::None), m_ikResults(skeleton.GetBones().size()), m_ikSavedRotations(skeleton.GetMaxIkLinkCount(), Quaternion::Identity()), m_ikBaseRotations(skeleton.GetMaxIkLinkCount(), Quaternion::Identity()), m_ikPlaneAngles(skeleton.GetMaxIkLinkCount(), 0.0f) {
        // 親が後に計算される骨が最初の Evaluate で読む「前の値」も、休みの姿勢（休みの位置への平行移動）にしておく（単位行列のままだと、休みの姿勢でもその骨がずれる）
        m_modelMatrices.reserve(skeleton.GetBones().size());
        if (skeleton.GetKind() == ModelSkeletonKind::General) {
            // 一般の骨の休みの姿勢は、休みのモデルの空間の回転の後に、休みの位置への平行移動（すぐ下の Evaluate が、親が先の順に同じ値を作る）
            const std::span<const ModelBone> bones = skeleton.GetBones();
            for (std::size_t i = 0; i < bones.size(); ++i) {
                m_modelMatrices.push_back(Matrix::Rotation(skeleton.GetRestModelRotation(static_cast<std::uint32_t>(i))) * Matrix::Translation(bones[i].m_restPosition));
            }
        }
        else {
            for (const ModelBone& bone : skeleton.GetBones()) {
                m_modelMatrices.push_back(Matrix::Translation(bone.m_restPosition));
            }
        }
        // 読み込んだモデルの IK は、既定で全部 on
        for (std::size_t i = 0; i < m_ikStates.size(); ++i) {
            if (skeleton.FindIkChain(static_cast<std::uint32_t>(i)) != nullptr) {
                m_ikStates[i] = IkBoneState::Enabled;
            }
        }
        Evaluate(skeleton);
    }

    void ModelPose::SetLocal(std::uint32_t boneIndex, const BoneLocalPose& pose) {
        ENGINE_ASSERT(boneIndex < m_localPoses.size(), "The bone index is out of range.");
        const Quaternion& rotation = pose.m_rotation;
        const Vector3& translation = pose.m_translation;
        // 確かめる式はアサートの中にだけ書く（アサートが無効な構成に、使わない値を残さない）
        ENGINE_ASSERT(std::isfinite(rotation.x) && std::isfinite(rotation.y) && std::isfinite(rotation.z) && std::isfinite(rotation.w) && std::isfinite(translation.x) &&
                std::isfinite(translation.y) && std::isfinite(translation.z),
            "A bone pose must be finite.");
        ENGINE_ASSERT(rotation.x * rotation.x + rotation.y * rotation.y + rotation.z * rotation.z + rotation.w * rotation.w > 0.0f, "A bone rotation must not be zero.");
        m_localPoses[boneIndex] = BoneLocalPose{ rotation.Normalized(), translation };
    }

    const BoneLocalPose& ModelPose::GetLocal(std::uint32_t boneIndex) const {
        ENGINE_ASSERT(boneIndex < m_localPoses.size(), "The bone index is out of range.");
        return m_localPoses[boneIndex];
    }

    void ModelPose::SetIkEnabled(std::uint32_t boneIndex, bool isEnabled) {
        const bool isInRange = boneIndex < m_ikStates.size();
        ENGINE_ASSERT(isInRange, "The bone index is out of range.");
        // 範囲の外と鎖の無い骨では何もしない
        if (!isInRange || m_ikStates[boneIndex] == IkBoneState::None) {
            return;
        }
        m_ikStates[boneIndex] = isEnabled ? IkBoneState::Enabled : IkBoneState::Disabled;
    }

    bool ModelPose::IsIkEnabled(std::uint32_t boneIndex) const {
        const bool isInRange = boneIndex < m_ikStates.size();
        ENGINE_ASSERT(isInRange, "The bone index is out of range.");
        return isInRange && m_ikStates[boneIndex] == IkBoneState::Enabled;
    }

    const IkSolveResult* ModelPose::FindIkSolveResult(std::uint32_t boneIndex) const {
        if (boneIndex >= m_ikStates.size() || m_ikStates[boneIndex] == IkBoneState::None) {
            return nullptr;
        }
        return &m_ikResults[boneIndex];
    }

    void ModelPose::Evaluate(const ModelSkeleton& skeleton) {
        // 物理の結果を置かずに、物理の前と後を続けて計算する（物理の無い物の道。物理後変形の骨が無ければ、全部の骨を (変形階層, 番号) の順に計算するのと同じ）
        EvaluateBeforePhysics(skeleton);
        EvaluateAfterPhysics(skeleton);
    }

    void ModelPose::EvaluateBeforePhysics(const ModelSkeleton& skeleton) {
        ENGINE_ASSERT(skeleton.GetBones().size() == m_localPoses.size(), "The skeleton does not match the pose.");
        // IK は毎回単位から解く（off にした IK の前の値も、ここで消える。物理後変形の骨の IK も、ここで単位に戻る）
        std::ranges::fill(m_ikRotations, Quaternion::Identity());
        EvaluateBones(skeleton, skeleton.GetEvaluationOrder().first(skeleton.GetPhysicsBoundary()));
    }

    void ModelPose::ApplyPhysics(const ModelSkeleton& skeleton, const ModelPhysics& physics, std::span<const Matrix> bodyModelMatrices) {
        const std::span<const ModelBone> bones = skeleton.GetBones();
        const std::span<const ModelRigidBody> rigidBodies = physics.GetRigidBodies();
        // 物理の表は PMX の骨の表の物（一般の骨の表は、剛体とジョイントの表を持たない）
        const bool isMatching = skeleton.GetKind() == ModelSkeletonKind::Pmx && bones.size() == m_localPoses.size() && physics.GetBoneCount() == bones.size() &&
            bodyModelMatrices.size() == rigidBodies.size();
        ENGINE_ASSERT(isMatching, "The skeleton, the physics table, or the rigid body matrices do not match the pose.");
        if (!isMatching) {
            return;
        }
        // 列は計算の順なので、前から回せば、どの骨も置き直した親と付与の元を読む
        for (const std::uint32_t boneIndex : physics.GetRefreshOrder()) {
            // 物理後変形の骨は、この後の EvaluateAfterPhysics が計算する（骨を動かす剛体があっても、物理後変形の計算が勝つ）
            if (bones[boneIndex].m_isAfterPhysics) {
                continue;
            }
            const std::optional<std::uint32_t> bodyIndex = physics.TryGetDrivingBody(boneIndex);
            if (!bodyIndex) {
                // 剛体の無い骨（物理で動く骨の子孫か付与の先）は、今の親と付与の元から計算し直す
                EvaluateBone(bones, boneIndex);
                continue;
            }
            PlacePhysicsBone(bones, boneIndex, rigidBodies[*bodyIndex], bodyModelMatrices[*bodyIndex]);
        }
    }

    void ModelPose::EvaluateAfterPhysics(const ModelSkeleton& skeleton) {
        ENGINE_ASSERT(skeleton.GetBones().size() == m_localPoses.size(), "The skeleton does not match the pose.");
        // 物理後変形の IK は、道と計算し直す骨を、付与、ポーズ、IK から計算し直す（物理の前の骨でも、ApplyPhysics が置いた値は残らない。ModelPose.h の説明）
        EvaluateBones(skeleton, skeleton.GetEvaluationOrder().subspan(skeleton.GetPhysicsBoundary()));
        // off の IK でも、インスペクターに出す距離は測る。全部の骨を計算し終えてから測る（ターゲットが IK の骨より後に計算されるモデルでも、この計算の値を読む）
        for (std::size_t i = 0; i < m_ikStates.size(); ++i) {
            if (m_ikStates[i] != IkBoneState::Disabled) {
                continue;
            }
            const ModelIkChain* chain = skeleton.FindIkChain(static_cast<std::uint32_t>(i));
            ENGINE_ASSERT(chain != nullptr, "The skeleton does not match the pose.");
            if (chain != nullptr) {
                m_ikResults[i] = IkSolveResult{ 0, MeasureIkDistance(*chain) };
            }
        }
    }

    void ModelPose::EvaluateBones(const ModelSkeleton& skeleton, std::span<const std::uint32_t> order) {
        if (skeleton.GetKind() == ModelSkeletonKind::General) {
            // 一般の骨は、親が先の順に 1 回ずつ計算する（付与と IK は無い）
            for (const std::uint32_t boneIndex : order) {
                EvaluateGeneralBone(skeleton, boneIndex);
            }
            return;
        }
        const std::span<const ModelBone> bones = skeleton.GetBones();
        for (const std::uint32_t boneIndex : order) {
            EvaluateBone(bones, boneIndex);
            // IK の骨の番で解く（MMD と同じ。後に計算される骨（D 骨など）は、解いた後の値を読む）
            if (m_ikStates[boneIndex] != IkBoneState::Enabled) {
                continue;
            }
            const ModelIkChain* chain = skeleton.FindIkChain(boneIndex);
            ENGINE_ASSERT(chain != nullptr, "The skeleton does not match the pose.");
            if (chain == nullptr) {
                continue;
            }
            SolveIk(bones, *chain);
        }
    }

    void ModelPose::EvaluateBone(std::span<const ModelBone> bones, std::uint32_t boneIndex) {
        // Hub の Quaternion と Matrix の a * b は「a の後に b」（行ベクトル）。glm（saba など、列ベクトル）の a * b は「b の後に a」で逆なので、
        // saba の式（ik * anim * append）を写すときは、掛ける順を逆にする（append * anim * ik）。
        const ModelBone& bone = bones[boneIndex];
        // 付与の元の値は、元の骨のローカルの回転の全部（元の付与 × アニメ × IK）。元が後に計算される骨なら、前の計算の値になる。
        // 移動の付与は使わず、ローカル付与の印は見ない（ふつうの付与として当てる。どちらも PmxParser が Warn を出してある）。自分自身を指す付与と親は、無しとして扱う（前の値を読み続けないため）
        const bool hasInherit = bone.m_isInheritRotation && bone.m_inheritSourceIndex >= 0 && static_cast<std::uint32_t>(bone.m_inheritSourceIndex) != boneIndex;
        const Quaternion inheritRotation =
            hasInherit ? ScaleRotationAngle(m_localRotations[static_cast<std::size_t>(bone.m_inheritSourceIndex)], bone.m_inheritRatio) : Quaternion::Identity();
        const BoneLocalPose& pose = m_localPoses[boneIndex];
        // 付与の後にアニメ、その後に IK
        const Quaternion rotation = inheritRotation * pose.m_rotation * m_ikRotations[boneIndex];
        m_localRotations[boneIndex] = rotation;

        const bool hasParent = bone.m_parentIndex >= 0 && static_cast<std::uint32_t>(bone.m_parentIndex) != boneIndex;
        const std::size_t parentIndex = hasParent ? static_cast<std::size_t>(bone.m_parentIndex) : 0;
        // ローカルの移動は、親からの休みの位置のずれ + アニメの移動。回転は骨の休みの位置を中心にする（回してから移す）
        const Vector3 restOffset = hasParent ? bone.m_restPosition - bones[parentIndex].m_restPosition : bone.m_restPosition;
        const Matrix local = Matrix::Rotation(rotation) * Matrix::Translation(restOffset + pose.m_translation);
        m_modelMatrices[boneIndex] = hasParent ? local * m_modelMatrices[parentIndex] : local;
    }

    void ModelPose::EvaluateGeneralBone(const ModelSkeleton& skeleton, std::uint32_t boneIndex) {
        const ModelBone& bone = skeleton.GetBones()[boneIndex];
        const BoneLocalPose& pose = m_localPoses[boneIndex];
        // ポーズは休みの姿勢のモデルの軸の値なので、休みのモデルの空間の回転 W で挟んで、親の空間の値にする（Hub の順で「W の後にポーズ、その後に
        // 親の W の逆」。ポーズが回転なしなら、W × 親の W⁻¹ = 休みのローカルの回転）。移動も、親の W の逆で回して、親の空間の向きにする
        const Quaternion& parentInverse = skeleton.GetParentRestModelRotationInverse(boneIndex);
        const Quaternion rotation = (skeleton.GetRestModelRotation(boneIndex) * pose.m_rotation * parentInverse).Normalized();
        m_localRotations[boneIndex] = rotation;
        const Matrix local = Matrix::Rotation(rotation) * Matrix::Translation(bone.m_restTranslation + parentInverse.Rotate(pose.m_translation));
        // 親は計算の順で先に計算してある（根に着かない親は、ModelSkeleton が根に直してある）
        m_modelMatrices[boneIndex] = bone.m_parentIndex >= 0 ? local * m_modelMatrices[static_cast<std::size_t>(bone.m_parentIndex)] : local;
    }

    void ModelPose::PlacePhysicsBone(std::span<const ModelBone> bones, std::uint32_t boneIndex, const ModelRigidBody& body, const Matrix& bodyModelMatrix) {
        const ModelBone& bone = bones[boneIndex];
        // 剛体の今の姿勢 = 剛体の休みの姿勢 × 骨のスキンの行列 S（S = T(-骨の休みの位置) × 骨のモデルの空間の行列）なので、
        // 骨のモデルの空間の行列 = T(骨の休みの位置) × 剛体の休みの姿勢⁻¹ × 剛体の今の姿勢（Hub の順で「A の後に B」）。
        // その回転は「剛体の休みの向きを戻した後に、剛体の今の向き」
        const Quaternion rotation = (body.m_rotation.Inverse() * GetMatrixRotation(bodyModelMatrix)).Normalized();
        Vector3 position;
        if (body.m_mode == ModelRigidBodyMode::PhysicsWithBonePosition) {
            // 位置は今の親から計算した位置（親が物理で動けば、その結果から。saba と babylon-mmd の手当てと同じ結果）。回転は下で剛体の物に置き換える
            EvaluateBone(bones, boneIndex);
            position = GetMatrixPosition(m_modelMatrices[boneIndex]);
        }
        else {
            // 上の式の平行移動: (骨の休みの位置 - 剛体の休みの位置) を骨の回転で回し、剛体の今の位置へ移す
            position = rotation.Rotate(bone.m_restPosition - body.m_position) + GetMatrixPosition(bodyModelMatrix);
        }
        m_modelMatrices[boneIndex] = Matrix::Rotation(rotation) * Matrix::Translation(position);

        // 付与の元に使うローカルの回転も、置いた向きから作り直す（骨の向き = ローカルの回転の後に親の向き、なので、ローカル = 骨の向き × 親の向き⁻¹）。
        // 親の扱いは EvaluateBone と同じ（自分自身を指す親は無し）
        const bool hasParent = bone.m_parentIndex >= 0 && static_cast<std::uint32_t>(bone.m_parentIndex) != boneIndex;
        m_localRotations[boneIndex] =
            hasParent ? (rotation * GetMatrixRotation(m_modelMatrices[static_cast<std::size_t>(bone.m_parentIndex)]).Inverse()).Normalized() : rotation;
    }

    void ModelPose::RecomputePath(std::span<const ModelBone> bones, const ModelIkChain& chain, std::size_t fromPathIndex) {
        // 道は親から子の順なので、前から計算すれば、どの骨も計算し直した親を読む
        for (std::size_t i = fromPathIndex; i < chain.m_path.size(); ++i) {
            EvaluateBone(bones, chain.m_path[i]);
        }
    }

    float ModelPose::MeasureIkDistance(const ModelIkChain& chain) const {
        return (GetMatrixPosition(m_modelMatrices[chain.m_targetIndex]) - GetMatrixPosition(m_modelMatrices[chain.m_ikBoneIndex])).Length();
    }

    void ModelPose::SolveIk(std::span<const ModelBone> bones, const ModelIkChain& chain) {
        const std::size_t linkCount = chain.m_links.size();
        ENGINE_ASSERT(linkCount <= m_ikBaseRotations.size(), "The skeleton does not match the pose.");
        if (linkCount > m_ikBaseRotations.size()) {
            return;
        }
        // リンクの IK の回転を単位に戻して道を計算し直し（ほかの IK が同じリンクを先に解いていても、このフレームのアニメの値から解く）、
        // リンクごとの 付与 × アニメ を覚える（IK の回転が単位なので、ローカルの回転がそのまま 付与 × アニメ）。ひざの平面の角度は 0 から解く
        for (const ModelIkChainLink& link : chain.m_links) {
            m_ikRotations[link.m_boneIndex] = Quaternion::Identity();
        }
        RecomputePath(bones, chain, 0);
        for (std::size_t i = 0; i < linkCount; ++i) {
            m_ikBaseRotations[i] = m_localRotations[chain.m_links[i].m_boneIndex];
            m_ikSavedRotations[i] = Quaternion::Identity();
            m_ikPlaneAngles[i] = 0.0f;
        }

        // IK の骨は計算し終えているので、目標の位置は解く間は変わらない
        const Vector3 ikPosition = GetMatrixPosition(m_modelMatrices[chain.m_ikBoneIndex]);
        // 単位角が 0 なら回さない（ひざの平面のリンクを、0 の角度に収めた範囲の端へ置き直さないため）
        const std::int32_t loopCount = chain.m_unitAngle > 0.0f ? chain.m_loopCount : 0;
        float distance = MeasureIkDistance(chain);
        // 最初の回は、離れても受け入れる（ひざの平面の角度は 0 から解くので、1 回目に脚が一度伸びることがある）
        float bestDistance = std::numeric_limits<float>::infinity();
        std::int32_t iterationCount = 0;
        for (std::int32_t iteration = 0; iteration < loopCount; ++iteration) {
            if (distance < kIkReachedDistance) {
                break;
            }
            ++iterationCount;
            // リンクは PMX の順（ターゲットの側から）に回す
            for (std::size_t i = 0; i < linkCount; ++i) {
                RotateIkLink(bones, chain, i, ikPosition, iteration == 0);
            }
            distance = MeasureIkDistance(chain);
            if (distance < bestDistance) {
                bestDistance = distance;
                for (std::size_t i = 0; i < linkCount; ++i) {
                    m_ikSavedRotations[i] = m_ikRotations[chain.m_links[i].m_boneIndex];
                }
                continue;
            }
            // 良くならなければ、いちばん良かった回の値に戻して止める（saba と同じ）
            for (std::size_t i = 0; i < linkCount; ++i) {
                m_ikRotations[chain.m_links[i].m_boneIndex] = m_ikSavedRotations[i];
            }
            RecomputePath(bones, chain, 0);
            distance = MeasureIkDistance(chain);
            break;
        }
        // 根の側のリンクより後、IK の骨より前に計算された子孫（つま先など）は、解く前の道の値で計算されているので、計算し直す
        for (const std::uint32_t boneIndex : chain.m_refreshBones) {
            EvaluateBone(bones, boneIndex);
        }
        m_ikResults[chain.m_ikBoneIndex] = IkSolveResult{ iterationCount, distance };
    }

    void ModelPose::RotateIkLink(std::span<const ModelBone> bones, const ModelIkChain& chain, std::size_t linkIndex, const Vector3& ikPosition, bool isFirstIteration) {
        const ModelIkChainLink& link = chain.m_links[linkIndex];
        if (link.m_kind == ModelIkLinkKind::Fixed) {
            return;
        }
        const std::uint32_t boneIndex = link.m_boneIndex;
        // リンクの空間で、ターゲットへの向きと IK の骨への向きを作る
        const Matrix& linkMatrix = m_modelMatrices[boneIndex];
        const Vector3 toIk = ToBoneSpace(linkMatrix, ikPosition);
        const Vector3 toTarget = ToBoneSpace(linkMatrix, GetMatrixPosition(m_modelMatrices[chain.m_targetIndex]));
        const float toIkLength = toIk.Length();
        const float toTargetLength = toTarget.Length();
        if (toIkLength < kMinIkVectorLength || toTargetLength < kMinIkVectorLength) {
            return;
        }
        const Vector3 toIkDirection = toIk / toIkLength;
        const Vector3 toTargetDirection = toTarget / toTargetLength;
        // ターゲットへの向きを IK の骨への向きへ回す軸と角度。角度は acos ではなく atan2(|a × b|, a · b)（小さい角度でも、内積が 1 に丸まって 0 にならない）
        const Vector3 axis = toTargetDirection.Cross(toIkDirection);
        const float axisLength = axis.Length();
        const float angle = std::atan2(axisLength, toTargetDirection.Dot(toIkDirection));
        // 1 回に回す角度は、単位角 × (リンクの番号 + 1) まで
        const float maxAngle = chain.m_unitAngle * static_cast<float>(linkIndex + 1);
        const Quaternion& baseRotation = m_ikBaseRotations[linkIndex];

        if (link.m_kind == ModelIkLinkKind::Plane) {
            // ひざの平面：決まった軸の周りの角度だけを持つ（解いた後のローカルの回転は、その軸の周りの平面の角度の回転だけになる。saba と同じ）
            const Vector3 planeAxis = GetAxisVector(link.m_planeAxis);
            const float step = std::min(angle, maxAngle);
            // 軸の周りに +step と -step 回して、ターゲットへの向きが IK の骨への向きに近づく方へ回す（saba と同じ）。2 つの内積の差は
            // 2 sin(step) × (軸 · (ターゲットへの向き × IK の骨への向き)) なので、外積の軸の成分の符号で決める（同じ決め方で、小さい角度でも
            // 2 つの内積が float で 1 に丸まって同じになり、向きを誤ることがない）
            const float direction = GetAxisComponent(axis, link.m_planeAxis) > 0.0f ? 1.0f : -1.0f;
            float planeAngle = m_ikPlaneAngles[linkIndex] + direction * step;
            const float lower = GetAxisComponent(link.m_lowerLimit, link.m_planeAxis);
            const float upper = GetAxisComponent(link.m_upperLimit, link.m_planeAxis);
            if (isFirstIteration && (planeAngle < lower || planeAngle > upper)) {
                // 1 回目だけ、範囲の外なら、符号を変えた角度が範囲の中か、範囲の真ん中に近ければ符号を変える（伸び切った脚が逆に曲がり始めないため。saba と同じ）
                const float middle = (lower + upper) * 0.5f;
                if ((-planeAngle > lower && -planeAngle < upper) || std::abs(middle - planeAngle) > std::abs(middle + planeAngle)) {
                    planeAngle = -planeAngle;
                }
            }
            planeAngle = std::clamp(planeAngle, lower, upper);
            m_ikPlaneAngles[linkIndex] = planeAngle;
            // ローカルの回転 = 付与 × アニメ × IK = R(軸, 平面の角度) になるように、IK = (付与 × アニメ)⁻¹ × R(軸, 平面の角度)
            m_ikRotations[boneIndex] = baseRotation.Inverse() * Quaternion::FromAxisAngle(planeAxis, planeAngle);
        }
        else {
            // 制限なし（2 軸以上の制限も、制限なしとして回す。PmxParser が Warn を出してある）
            if (angle < kMinIkAngle || axisLength < kMinIkAxisLength) {
                return;
            }
            // リンクの空間で回す R を、今のローカルの回転の前に足す（Hub の順で「R の後に今の回転」。アニメの回転は出発点として残る）。
            // ローカルの回転 = 付与 × アニメ × IK' = R × 今のローカルの回転 になるように、IK' = (付与 × アニメ)⁻¹ × R × 今のローカルの回転
            const Quaternion rotation = Quaternion::FromAxisAngle(axis / axisLength, std::min(angle, maxAngle));
            m_ikRotations[boneIndex] = (baseRotation.Inverse() * rotation * m_localRotations[boneIndex]).Normalized();
        }
        RecomputePath(bones, chain, link.m_pathIndex);
    }

    const Matrix& ModelPose::GetModelMatrix(std::uint32_t boneIndex) const {
        ENGINE_ASSERT(boneIndex < m_modelMatrices.size(), "The bone index is out of range.");
        return m_modelMatrices[boneIndex];
    }

    void ModelPose::SetModelMatrix(std::uint32_t boneIndex, const Matrix& modelMatrix) {
        const bool isInRange = boneIndex < m_modelMatrices.size();
        ENGINE_ASSERT(isInRange, "The bone index is out of range.");
        if (isInRange) {
            m_modelMatrices[boneIndex] = modelMatrix;
        }
    }

    void ModelPose::WriteSkinRows(const ModelSkeleton& skeleton, std::span<Vector4> outRows) const {
        const std::span<const ModelBone> bones = skeleton.GetBones();
        ENGINE_ASSERT(bones.size() == m_modelMatrices.size(), "The skeleton does not match the pose.");
        ENGINE_ASSERT(outRows.size() == m_modelMatrices.size() * 3, "The skin rows must be three per bone.");
        const bool isGeneral = skeleton.GetKind() == ModelSkeletonKind::General;
        for (std::size_t i = 0; i < m_modelMatrices.size(); ++i) {
            // 休みの姿勢のモデルの空間 → ポーズのモデルの空間（行ベクトル。休みの位置を原点に戻してから、骨の行列で移す）。
            // 一般の骨は、逆バインド行列（バインドの姿勢のモデルの空間 → 骨の空間）の後に、骨の行列で移す
            const Matrix skin = isGeneral ? bones[i].m_inverseBindMatrix * m_modelMatrices[i] : Matrix::Translation(-bones[i].m_restPosition) * m_modelMatrices[i];
            // 行ベクトルの v × S の成分 c は、S の c 列との内積なので、0〜2 列を float4 の行にする（シェーダーは dot(row, float4(v, 1)) で読む）
            for (int column = 0; column < 3; ++column) {
                outRows[i * 3 + static_cast<std::size_t>(column)] = Vector4(skin.Get(0, column), skin.Get(1, column), skin.Get(2, column), skin.Get(3, column));
            }
        }
    }

    BoneLocalPose MakeBoneLocalPose(const ModelSkeleton& skeleton, std::uint32_t boneIndex, const Quaternion& localRotation, const Vector3& localTranslation) {
        const std::span<const ModelBone> bones = skeleton.GetBones();
        const bool isInRange = boneIndex < bones.size();
        ENGINE_ASSERT(isInRange, "The bone index is out of range.");
        if (!isInRange) {
            return BoneLocalPose{};
        }
        const ModelBone& bone = bones[boneIndex];
        // 親からの休みの位置（一般の骨は読み手の値。PMX の骨は、モデルの空間の休みの位置の差。親の扱いは EvaluateBone と同じで、自分自身を指す親は無し）
        Vector3 restTranslation = bone.m_restTranslation;
        if (skeleton.GetKind() == ModelSkeletonKind::Pmx) {
            const bool hasParent = bone.m_parentIndex >= 0 && static_cast<std::uint32_t>(bone.m_parentIndex) != boneIndex;
            restTranslation = hasParent ? bone.m_restPosition - bones[static_cast<std::size_t>(bone.m_parentIndex)].m_restPosition : bone.m_restPosition;
        }
        // EvaluateGeneralBone の逆: ローカルの回転 = W × ポーズ × 親の W⁻¹ なので、ポーズ = W⁻¹ × ローカルの回転 × 親の W。
        // ローカルの位置 = 休みの位置 + 親の W⁻¹ で回したポーズの移動 なので、ポーズの移動 = 親の W で回した（ローカルの位置 − 休みの位置）。
        // PMX の骨の表は W がどれも回転なしなので、回転はそのまま（長さ 1 に直すだけ）、移動は休みの位置を引くだけになる
        const Quaternion parentRotation = skeleton.GetParentRestModelRotationInverse(boneIndex).Inverse();
        const Quaternion rotation = (skeleton.GetRestModelRotation(boneIndex).Inverse() * localRotation * parentRotation).Normalized();
        return BoneLocalPose{ rotation, parentRotation.Rotate(localTranslation - restTranslation) };
    }
} // namespace Engine
