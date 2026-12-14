#include "Engine/Graphics/Animation/ModelBodyColliders.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#include "Engine/Graphics/Animation/HumanoidBones.h"
#include "Engine/Graphics/Animation/ModelPose.h"
#include "Engine/Graphics/Animation/ModelSkeleton.h"
#include "Engine/Graphics/VertexTypes.h"
#include "Engine/Utility/Math/Matrix.h"

namespace Engine {
    namespace {
        constexpr float kSliceHeight = 0.05f;          ///< 胴の輪切りの厚さ（m）
        constexpr float kLowPercentile = 0.02f;        ///< 胴の幅と奥行きの下の端の値（外れの値を除く）
        constexpr float kHighPercentile = 0.98f;       ///< 胴の幅と奥行きの上の端の値
        constexpr float kRadiusPercentile = 0.9f;      ///< 出っ張りの球の太さと、手の長さの値
        constexpr float kArmRadiusPercentile = 0.5f;   ///< 腕の太さの値（中ほど。広い袖は布で体に当たると潰れ、親指は手の線分から外れるので、外の端で測らない）
        constexpr std::size_t kMinPartVertexCount = 8; ///< 輪、球、腕の線分を作るのに要る頂点の数
        constexpr float kMinRadius = 0.005f;           ///< これより細い形は作らない（m）
        constexpr float kFallbackHandLength = 0.08f;   ///< 手と指の頂点が無いときの手の長さ（m）
        constexpr float kMinHandLength = 0.03f;        ///< 手の長さの下限（m）
        constexpr std::uint32_t kNoBone = std::numeric_limits<std::uint32_t>::max();

        /// @brief 頂点の主な骨（4 本の重みのうちいちばん大きい骨。重みが全部 0 なら kNoBone）。
        [[nodiscard]] std::uint32_t GetMainBone(const VertexSkinWeights& weights) {
            std::uint32_t bone = kNoBone;
            float best = 0.0f;
            for (std::size_t i = 0; i < weights.m_weights.size(); ++i) {
                if (weights.m_weights[i] > best) {
                    best = weights.m_weights[i];
                    bone = weights.m_boneIndices[i];
                }
            }
            return bone;
        }

        /// @brief 値の列の ratio の位置の値（列は並べ替える。空なら 0）。
        [[nodiscard]] float GetPercentile(std::vector<float>& values, float ratio) {
            if (values.empty()) {
                return 0.0f;
            }
            const std::size_t last = values.size() - 1;
            const std::size_t index = std::min(last, static_cast<std::size_t>(ratio * static_cast<float>(last) + 0.5f));
            std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(index), values.end());
            return values[index];
        }

        /// @brief 点と線分 [start, end] の距離。
        [[nodiscard]] float GetDistanceToSegment(const Vector3& point, const Vector3& start, const Vector3& end) {
            const Vector3 segment = end - start;
            const float lengthSquared = segment.LengthSquared();
            const float t = lengthSquared > 0.0f ? std::clamp((point - start).Dot(segment) / lengthSquared, 0.0f, 1.0f) : 0.0f;
            return (point - (start + segment * t)).Length();
        }

        [[nodiscard]] bool IsInRange(HumanoidBone bone, HumanoidBone first, HumanoidBone last) {
            return static_cast<std::uint8_t>(bone) >= static_cast<std::uint8_t>(first) && static_cast<std::uint8_t>(bone) <= static_cast<std::uint8_t>(last);
        }

        [[nodiscard]] bool IsTorso(HumanoidBone bone) { return bone == HumanoidBone::Spine || bone == HumanoidBone::Chest || bone == HumanoidBone::UpperChest; }

        /// @brief 骨の表の読み方の作業（持ち主の人型の骨、バインドの位置、骨の空間への移し）。
        class SkeletonView final {
        public:
            explicit SkeletonView(const ModelSkeleton& skeleton) : m_skeleton(skeleton), m_bones(skeleton.GetBones()), m_restPose(skeleton) {
                m_restPose.Evaluate(skeleton);
                // 持ち主（自分か祖先のいちばん近い人型の骨）と、持ち主のすぐ下の根の骨（人型でない骨の組の印）。親が先の順に決める
                m_owners.assign(m_bones.size(), HumanoidBone::None);
                m_groupRoots.assign(m_bones.size(), kNoBone);
                for (const std::uint32_t bone : skeleton.GetEvaluationOrder()) {
                    const ModelBone& data = m_bones[bone];
                    if (data.m_humanoidBone != HumanoidBone::None) {
                        m_owners[bone] = data.m_humanoidBone;
                        m_groupRoots[bone] = bone;
                        continue;
                    }
                    m_groupRoots[bone] = bone;
                    if (data.m_parentIndex >= 0) {
                        const auto parent = static_cast<std::uint32_t>(data.m_parentIndex);
                        m_owners[bone] = m_owners[parent];
                        if (m_bones[parent].m_humanoidBone == HumanoidBone::None) {
                            m_groupRoots[bone] = m_groupRoots[parent];
                        }
                    }
                }
            }

            [[nodiscard]] HumanoidBone GetOwner(std::uint32_t bone) const { return bone < m_owners.size() ? m_owners[bone] : HumanoidBone::None; }
            [[nodiscard]] std::uint32_t GetGroupRoot(std::uint32_t bone) const { return m_groupRoots[bone]; }
            [[nodiscard]] bool IsHumanoid(std::uint32_t bone) const { return m_bones[bone].m_humanoidBone != HumanoidBone::None; }

            [[nodiscard]] std::uint32_t Find(HumanoidBone bone) const {
                const std::optional<std::uint32_t> index = m_skeleton.TryGetHumanoidBoneIndex(bone);
                return index.has_value() ? *index : kNoBone;
            }

            /// @brief バインドのときの骨の位置（モデルの空間。逆バインド行列があればその逆の原点、無ければ休みの姿勢の位置）。頂点と同じ姿勢の位置。
            [[nodiscard]] Vector3 GetBindPosition(std::uint32_t bone) const {
                const ModelBone& data = m_bones[bone];
                return data.m_hasInverseBindMatrix ? data.m_inverseBindMatrix.Inverse().TransformPoint(Vector3::Zero())
                                                   : m_restPose.GetModelMatrix(bone).TransformPoint(Vector3::Zero());
            }

            /// @brief モデルの空間の点を、骨の空間に移す（逆バインド行列があればそれで。スキンの行と同じ移し方なので、今の骨の行列で戻すと絵と合う）。
            [[nodiscard]] Vector3 ToBoneSpace(std::uint32_t bone, const Vector3& point) const {
                const ModelBone& data = m_bones[bone];
                return data.m_hasInverseBindMatrix ? data.m_inverseBindMatrix.TransformPoint(point) : m_restPose.GetModelMatrix(bone).Inverse().TransformPoint(point);
            }

        private:
            const ModelSkeleton& m_skeleton;
            std::span<const ModelBone> m_bones;
            ModelPose m_restPose;
            std::vector<HumanoidBone> m_owners;
            std::vector<std::uint32_t> m_groupRoots;
        };

        /// @brief 片腕の人型の骨。
        struct ArmBones final {
            HumanoidBone m_upperArm;
            HumanoidBone m_lowerArm;
            HumanoidBone m_hand;
            HumanoidBone m_firstFinger;
            HumanoidBone m_lastFinger;
        };

        constexpr std::array<ArmBones, static_cast<std::size_t>(BodyArmSide::Count)> kArmBones = {
            ArmBones{ HumanoidBone::LeftUpperArm, HumanoidBone::LeftLowerArm, HumanoidBone::LeftHand, HumanoidBone::LeftThumbMetacarpal, HumanoidBone::LeftLittleDistal },
            ArmBones{ HumanoidBone::RightUpperArm, HumanoidBone::RightLowerArm, HumanoidBone::RightHand, HumanoidBone::RightThumbMetacarpal, HumanoidBone::RightLittleDistal },
        };

        /// @brief 腕の線分の太さ（点の、線分からの距離の中ほどの値。点が足りなければ nullopt）。
        /// @param minRatio 線分の上の位置（始め 0、終わり 1）がこれより始めの側の点は数えない（上腕の付け根の肩の頂点を除く）
        [[nodiscard]] std::optional<float> MeasureArmRadius(std::span<const Vector3> points, const Vector3& start, const Vector3& end, float minRatio = 0.0f) {
            const Vector3 segment = end - start;
            const float lengthSquared = segment.LengthSquared();
            std::vector<float> distances;
            distances.reserve(points.size());
            for (const Vector3& point : points) {
                if (minRatio > 0.0f && lengthSquared > 0.0f && (point - start).Dot(segment) / lengthSquared < minRatio) {
                    continue;
                }
                distances.push_back(GetDistanceToSegment(point, start, end));
            }
            if (distances.size() < kMinPartVertexCount) {
                return std::nullopt;
            }
            const float radius = GetPercentile(distances, kArmRadiusPercentile);
            return radius >= kMinRadius ? std::optional<float>(radius) : std::nullopt;
        }

        /// @brief 片腕の形を作る（上腕と前腕の頂点が足りなければ nullopt）。
        [[nodiscard]] std::optional<ModelBodyArm> BuildArm(const SkeletonView& view, std::span<const VertexPositionNormalTexture> vertices, std::span<const std::uint32_t> mainBones,
            const ArmBones& names) {
            const std::uint32_t upperArm = view.Find(names.m_upperArm);
            const std::uint32_t lowerArm = view.Find(names.m_lowerArm);
            const std::uint32_t hand = view.Find(names.m_hand);
            if (upperArm == kNoBone || lowerArm == kNoBone || hand == kNoBone) {
                return std::nullopt;
            }
            std::vector<Vector3> upperPoints;
            std::vector<Vector3> lowerPoints;
            std::vector<Vector3> handPoints;
            for (std::size_t i = 0; i < vertices.size(); ++i) {
                if (mainBones[i] == kNoBone) {
                    continue;
                }
                const HumanoidBone owner = view.GetOwner(mainBones[i]);
                if (owner == names.m_upperArm) {
                    upperPoints.push_back(vertices[i].m_position);
                }
                else if (owner == names.m_lowerArm) {
                    lowerPoints.push_back(vertices[i].m_position);
                }
                else if (owner == names.m_hand || IsInRange(owner, names.m_firstFinger, names.m_lastFinger)) {
                    handPoints.push_back(vertices[i].m_position);
                }
            }
            const Vector3 shoulder = view.GetBindPosition(upperArm);
            const Vector3 elbow = view.GetBindPosition(lowerArm);
            const Vector3 wrist = view.GetBindPosition(hand);
            const std::optional<float> upperRadius = MeasureArmRadius(upperPoints, shoulder, elbow, ModelBodyArm::kUpperArmRootTrimRatio);
            const std::optional<float> lowerRadius = MeasureArmRadius(lowerPoints, elbow, wrist);
            const Vector3 direction = (wrist - elbow).Normalized();
            if (!upperRadius.has_value() || !lowerRadius.has_value() || direction.LengthSquared() == 0.0f) {
                return std::nullopt;
            }
            // 手の先: 前腕から手への向きに、手と指の頂点の先の方（90 % の値）まで伸ばす
            float handLength = kFallbackHandLength;
            if (handPoints.size() >= kMinPartVertexCount) {
                std::vector<float> lengths;
                lengths.reserve(handPoints.size());
                for (const Vector3& point : handPoints) {
                    lengths.push_back(std::max(0.0f, (point - wrist).Dot(direction)));
                }
                handLength = std::max(kMinHandLength, GetPercentile(lengths, kRadiusPercentile));
            }
            const Vector3 tip = wrist + direction * handLength;
            const std::optional<float> handRadius = MeasureArmRadius(handPoints, wrist, tip);

            ModelBodyArm arm;
            arm.m_upperArm = upperArm;
            arm.m_lowerArm = lowerArm;
            arm.m_hand = hand;
            arm.m_handTip = view.ToBoneSpace(hand, tip);
            arm.m_upperArmRadius = *upperRadius;
            arm.m_lowerArmRadius = *lowerRadius;
            arm.m_handRadius = handRadius.value_or(*lowerRadius);
            return arm;
        }
    } // namespace

    ModelBodyColliders::ModelBodyColliders(std::vector<ModelBodyCapsule> capsules, std::vector<ModelBodySphere> spheres,
        const std::array<std::optional<ModelBodyArm>, static_cast<std::size_t>(BodyArmSide::Count)>& arms, std::size_t boneCount)
        : m_capsules(std::move(capsules)), m_spheres(std::move(spheres)), m_arms(arms), m_boneCount(boneCount) {}

    const ModelBodyArm* ModelBodyColliders::FindArm(BodyArmSide side) const {
        const auto index = static_cast<std::size_t>(side);
        return index < m_arms.size() && m_arms[index].has_value() ? &*m_arms[index] : nullptr;
    }

    std::shared_ptr<const ModelBodyColliders> BuildModelBodyColliders(
        const ModelSkeleton& skeleton, std::span<const VertexPositionNormalTexture> vertices, std::span<const VertexSkinWeights> skinWeights
    ) {
        if (skeleton.GetKind() != ModelSkeletonKind::General || skeleton.GetHumanoidBoneCount() == 0 || vertices.size() != skinWeights.size() || vertices.empty()) {
            return nullptr;
        }
        const SkeletonView view(skeleton);
        const std::size_t boneCount = skeleton.GetBones().size();
        std::vector<std::uint32_t> mainBones(vertices.size(), kNoBone);
        for (std::size_t i = 0; i < vertices.size(); ++i) {
            const std::uint32_t bone = GetMainBone(skinWeights[i]);
            mainBones[i] = bone < boneCount ? bone : kNoBone;
        }

        // 腕（左右）
        std::array<std::optional<ModelBodyArm>, static_cast<std::size_t>(BodyArmSide::Count)> arms;
        for (std::size_t side = 0; side < arms.size(); ++side) {
            arms[side] = BuildArm(view, vertices, mainBones, kArmBones[side]);
        }
        if (!arms[0].has_value() && !arms[1].has_value()) {
            return nullptr;
        }

        // 胴の輪切り: spine の高さから、上腕の付け根の高さ − 上腕の太さ（脇の下）まで
        const std::uint32_t spine = view.Find(HumanoidBone::Spine);
        if (spine == kNoBone) {
            return nullptr;
        }
        const std::array<std::uint32_t, 3> torsoBones = { spine, view.Find(HumanoidBone::Chest), view.Find(HumanoidBone::UpperChest) };
        float armpitHeight = 0.0f;
        std::size_t armCount = 0;
        std::array<float, static_cast<std::size_t>(BodyArmSide::Count)> shoulderXs = {};
        for (const std::optional<ModelBodyArm>& arm : arms) {
            if (arm.has_value()) {
                const Vector3 shoulder = view.GetBindPosition(arm->m_upperArm);
                armpitHeight += shoulder.y - arm->m_upperArmRadius;
                shoulderXs[armCount] = shoulder.x;
                ++armCount;
            }
        }
        armpitHeight /= static_cast<float>(armCount);
        // 胴の横の端の上限（輪の中心から、いちばん近い肩の関節まで）。脇の下の上着や袖の付け根の頂点が胴の骨に付いていても、腕の中に胴を作らない
        const auto getShoulderLimit = [&](float centerX) {
            float limit = std::numeric_limits<float>::infinity();
            for (std::size_t i = 0; i < armCount; ++i) {
                limit = std::min(limit, std::fabs(shoulderXs[i] - centerX));
            }
            return limit;
        };
        const float bottom = view.GetBindPosition(spine).y;
        std::vector<ModelBodyCapsule> capsules;
        if (armpitHeight > bottom + kSliceHeight) {
            const auto sliceCount = static_cast<std::size_t>(std::ceil((armpitHeight - bottom) / kSliceHeight));
            std::vector<std::vector<float>> xs(sliceCount);
            std::vector<std::vector<float>> zs(sliceCount);
            for (std::size_t i = 0; i < vertices.size(); ++i) {
                if (mainBones[i] == kNoBone || !IsTorso(skeleton.GetBones()[mainBones[i]].m_humanoidBone)) {
                    continue;
                }
                const Vector3& position = vertices[i].m_position;
                if (position.y < bottom || position.y >= armpitHeight) {
                    continue;
                }
                const auto slice = std::min(sliceCount - 1, static_cast<std::size_t>((position.y - bottom) / kSliceHeight));
                xs[slice].push_back(position.x);
                zs[slice].push_back(position.z);
            }
            for (std::size_t slice = 0; slice < sliceCount; ++slice) {
                if (xs[slice].size() < kMinPartVertexCount) {
                    continue;
                }
                const float left = GetPercentile(xs[slice], kLowPercentile);
                const float right = GetPercentile(xs[slice], kHighPercentile);
                const float back = GetPercentile(zs[slice], kLowPercentile);
                const float front = GetPercentile(zs[slice], kHighPercentile);
                const float centerX = (left + right) * 0.5f;
                const float centerZ = (back + front) * 0.5f;
                const float halfWidth = std::min((right - left) * 0.5f, getShoulderLimit(centerX));
                const float halfDepth = (front - back) * 0.5f;
                // 断面は、幅と奥行きの長い方の向きの線分を、短い方の半分で太らせた形
                const float radius = std::min(halfWidth, halfDepth);
                if (radius < kMinRadius) {
                    continue;
                }
                const bool isAlongWidth = halfWidth >= halfDepth;
                const float halfLength = (isAlongWidth ? halfWidth : halfDepth) - radius;
                // 輪の中心の高さ（いちばん上の輪は脇の下までの薄い輪なので、その範囲の中心）。カプセルは上にも半径だけ広がるので、
                // 上の端が脇の下を越える輪は作らない（肩の関節と上腕の付け根を胴の中に入れない。下げると、胸の太い断面が腹の高さに来る）
                const float sliceBottom = bottom + static_cast<float>(slice) * kSliceHeight;
                const float height = (sliceBottom + std::min(sliceBottom + kSliceHeight, armpitHeight)) * 0.5f;
                if (height + radius > armpitHeight) {
                    continue;
                }
                // 輪の中心の高さより下で、いちばん高い胴の骨に付ける（無ければ spine）
                std::uint32_t bone = spine;
                float boneHeight = -std::numeric_limits<float>::infinity();
                for (const std::uint32_t candidate : torsoBones) {
                    if (candidate == kNoBone) {
                        continue;
                    }
                    const float candidateHeight = view.GetBindPosition(candidate).y;
                    if (candidateHeight <= height && candidateHeight > boneHeight) {
                        bone = candidate;
                        boneHeight = candidateHeight;
                    }
                }
                ModelBodyCapsule capsule;
                capsule.m_bone = bone;
                const Vector3 axis = isAlongWidth ? Vector3(halfLength, 0.0f, 0.0f) : Vector3(0.0f, 0.0f, halfLength);
                capsule.m_start = view.ToBoneSpace(bone, Vector3(centerX, height, centerZ) - axis);
                capsule.m_end = view.ToBoneSpace(bone, Vector3(centerX, height, centerZ) + axis);
                capsule.m_radius = radius;
                capsules.push_back(capsule);
            }
        }

        // 胴に付いた出っ張り（chest と upperChest の下の、人型でない骨の組ごとの球）
        std::vector<ModelBodySphere> spheres;
        {
            std::vector<std::uint32_t> roots;
            std::vector<std::vector<Vector3>> points;
            for (std::size_t i = 0; i < vertices.size(); ++i) {
                const std::uint32_t bone = mainBones[i];
                if (bone == kNoBone || view.IsHumanoid(bone)) {
                    continue;
                }
                const HumanoidBone owner = view.GetOwner(bone);
                if (owner != HumanoidBone::Chest && owner != HumanoidBone::UpperChest) {
                    continue;
                }
                const std::uint32_t root = view.GetGroupRoot(bone);
                const auto found = std::find(roots.begin(), roots.end(), root);
                const auto index = static_cast<std::size_t>(found - roots.begin());
                if (found == roots.end()) {
                    roots.push_back(root);
                    points.emplace_back();
                }
                points[index].push_back(vertices[i].m_position);
            }
            for (std::size_t group = 0; group < roots.size(); ++group) {
                if (points[group].size() < kMinPartVertexCount) {
                    continue;
                }
                Vector3 center = Vector3::Zero();
                for (const Vector3& point : points[group]) {
                    center = center + point;
                }
                center = center * (1.0f / static_cast<float>(points[group].size()));
                std::vector<float> distances;
                distances.reserve(points[group].size());
                for (const Vector3& point : points[group]) {
                    distances.push_back((point - center).Length());
                }
                const float radius = GetPercentile(distances, kRadiusPercentile);
                if (radius < kMinRadius) {
                    continue;
                }
                const std::uint32_t owner = view.Find(view.GetOwner(roots[group]));
                ModelBodySphere sphere;
                sphere.m_bone = owner;
                sphere.m_center = view.ToBoneSpace(owner, center);
                sphere.m_radius = radius;
                spheres.push_back(sphere);
            }
        }
        if (capsules.empty() && spheres.empty()) {
            return nullptr;
        }
        return std::make_shared<const ModelBodyColliders>(std::move(capsules), std::move(spheres), arms, boneCount);
    }
} // namespace Engine
