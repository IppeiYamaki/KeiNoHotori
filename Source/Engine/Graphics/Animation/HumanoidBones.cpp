#include "Engine/Graphics/Animation/HumanoidBones.h"

#include <algorithm>
#include <array>
#include <utility>

#include "Engine/Graphics/Animation/ModelSkeleton.h"

namespace Engine {
    namespace {
        /// @brief 人型の骨ごとの、VRM 1.0 の名前と親（HumanoidBone の順）。
        struct HumanoidBoneInfo {
            std::string_view m_name;
            HumanoidBone m_parent = HumanoidBone::None;
        };

        using enum HumanoidBone;

        constexpr std::array<HumanoidBoneInfo, kHumanoidBoneCount> kHumanoidBoneInfos = { {
            { "hips", None },
            { "spine", Hips },
            { "chest", Spine },
            { "upperChest", Chest },
            { "neck", UpperChest },
            { "head", Neck },
            { "leftEye", Head },
            { "rightEye", Head },
            { "jaw", Head },
            { "leftUpperLeg", Hips },
            { "leftLowerLeg", LeftUpperLeg },
            { "leftFoot", LeftLowerLeg },
            { "leftToes", LeftFoot },
            { "rightUpperLeg", Hips },
            { "rightLowerLeg", RightUpperLeg },
            { "rightFoot", RightLowerLeg },
            { "rightToes", RightFoot },
            { "leftShoulder", UpperChest },
            { "leftUpperArm", LeftShoulder },
            { "leftLowerArm", LeftUpperArm },
            { "leftHand", LeftLowerArm },
            { "rightShoulder", UpperChest },
            { "rightUpperArm", RightShoulder },
            { "rightLowerArm", RightUpperArm },
            { "rightHand", RightLowerArm },
            { "leftThumbMetacarpal", LeftHand },
            { "leftThumbProximal", LeftThumbMetacarpal },
            { "leftThumbDistal", LeftThumbProximal },
            { "leftIndexProximal", LeftHand },
            { "leftIndexIntermediate", LeftIndexProximal },
            { "leftIndexDistal", LeftIndexIntermediate },
            { "leftMiddleProximal", LeftHand },
            { "leftMiddleIntermediate", LeftMiddleProximal },
            { "leftMiddleDistal", LeftMiddleIntermediate },
            { "leftRingProximal", LeftHand },
            { "leftRingIntermediate", LeftRingProximal },
            { "leftRingDistal", LeftRingIntermediate },
            { "leftLittleProximal", LeftHand },
            { "leftLittleIntermediate", LeftLittleProximal },
            { "leftLittleDistal", LeftLittleIntermediate },
            { "rightThumbMetacarpal", RightHand },
            { "rightThumbProximal", RightThumbMetacarpal },
            { "rightThumbDistal", RightThumbProximal },
            { "rightIndexProximal", RightHand },
            { "rightIndexIntermediate", RightIndexProximal },
            { "rightIndexDistal", RightIndexIntermediate },
            { "rightMiddleProximal", RightHand },
            { "rightMiddleIntermediate", RightMiddleProximal },
            { "rightMiddleDistal", RightMiddleIntermediate },
            { "rightRingProximal", RightHand },
            { "rightRingIntermediate", RightRingProximal },
            { "rightRingDistal", RightRingIntermediate },
            { "rightLittleProximal", RightHand },
            { "rightLittleIntermediate", RightLittleProximal },
            { "rightLittleDistal", RightLittleIntermediate },
        } };

        /// @brief Mixamo の骨の名前（名前空間の印を外した名前）と人型の骨。
        constexpr std::array<std::pair<std::string_view, HumanoidBone>, 54> kMixamoBones = { {
            { "Hips", Hips },
            { "Spine", Spine },
            { "Spine1", Chest },
            { "Spine2", UpperChest },
            { "Neck", Neck },
            { "Head", Head },
            { "LeftEye", LeftEye },
            { "RightEye", RightEye },
            { "LeftUpLeg", LeftUpperLeg },
            { "LeftLeg", LeftLowerLeg },
            { "LeftFoot", LeftFoot },
            { "LeftToeBase", LeftToes },
            { "RightUpLeg", RightUpperLeg },
            { "RightLeg", RightLowerLeg },
            { "RightFoot", RightFoot },
            { "RightToeBase", RightToes },
            { "LeftShoulder", LeftShoulder },
            { "LeftArm", LeftUpperArm },
            { "LeftForeArm", LeftLowerArm },
            { "LeftHand", LeftHand },
            { "RightShoulder", RightShoulder },
            { "RightArm", RightUpperArm },
            { "RightForeArm", RightLowerArm },
            { "RightHand", RightHand },
            { "LeftHandThumb1", LeftThumbMetacarpal },
            { "LeftHandThumb2", LeftThumbProximal },
            { "LeftHandThumb3", LeftThumbDistal },
            { "LeftHandIndex1", LeftIndexProximal },
            { "LeftHandIndex2", LeftIndexIntermediate },
            { "LeftHandIndex3", LeftIndexDistal },
            { "LeftHandMiddle1", LeftMiddleProximal },
            { "LeftHandMiddle2", LeftMiddleIntermediate },
            { "LeftHandMiddle3", LeftMiddleDistal },
            { "LeftHandRing1", LeftRingProximal },
            { "LeftHandRing2", LeftRingIntermediate },
            { "LeftHandRing3", LeftRingDistal },
            { "LeftHandPinky1", LeftLittleProximal },
            { "LeftHandPinky2", LeftLittleIntermediate },
            { "LeftHandPinky3", LeftLittleDistal },
            { "RightHandThumb1", RightThumbMetacarpal },
            { "RightHandThumb2", RightThumbProximal },
            { "RightHandThumb3", RightThumbDistal },
            { "RightHandIndex1", RightIndexProximal },
            { "RightHandIndex2", RightIndexIntermediate },
            { "RightHandIndex3", RightIndexDistal },
            { "RightHandMiddle1", RightMiddleProximal },
            { "RightHandMiddle2", RightMiddleIntermediate },
            { "RightHandMiddle3", RightMiddleDistal },
            { "RightHandRing1", RightRingProximal },
            { "RightHandRing2", RightRingIntermediate },
            { "RightHandRing3", RightRingDistal },
            { "RightHandPinky1", RightLittleProximal },
            { "RightHandPinky2", RightLittleIntermediate },
            { "RightHandPinky3", RightLittleDistal },
        } };

        /// @brief 名前空間の印（最後の ':' まで）を外した名前（MotionBinding の名前の比べと同じ外し方）。
        [[nodiscard]] std::string_view StripNameSpace(std::string_view name) {
            const std::size_t colon = name.rfind(':');
            return colon == std::string_view::npos ? name : name.substr(colon + 1);
        }
    } // namespace

    std::string_view GetHumanoidBoneName(HumanoidBone bone) {
        const auto index = static_cast<std::size_t>(bone);
        return index < kHumanoidBoneCount ? kHumanoidBoneInfos[index].m_name : std::string_view();
    }

    HumanoidBone GetHumanoidBoneParent(HumanoidBone bone) {
        const auto index = static_cast<std::size_t>(bone);
        return index < kHumanoidBoneCount ? kHumanoidBoneInfos[index].m_parent : None;
    }

    std::optional<HumanoidBone> TryParseHumanoidBoneName(std::string_view name) {
        for (std::size_t i = 0; i < kHumanoidBoneCount; ++i) {
            if (kHumanoidBoneInfos[i].m_name == name) {
                return static_cast<HumanoidBone>(i);
            }
        }
        return std::nullopt;
    }

    std::optional<HumanoidBone> TryParseVrm0HumanoidBoneName(std::string_view name) {
        // 0.x の親指の 3 本は、1.0 では 1 つずつ根の側へずれた名前になる
        constexpr std::array<std::pair<std::string_view, HumanoidBone>, 6> kVrm0Thumbs = { {
            { "leftThumbProximal", LeftThumbMetacarpal },
            { "leftThumbIntermediate", LeftThumbProximal },
            { "leftThumbDistal", LeftThumbDistal },
            { "rightThumbProximal", RightThumbMetacarpal },
            { "rightThumbIntermediate", RightThumbProximal },
            { "rightThumbDistal", RightThumbDistal },
        } };
        for (const auto& [vrm0Name, bone] : kVrm0Thumbs) {
            if (vrm0Name == name) {
                return bone;
            }
        }
        const std::optional<HumanoidBone> bone = TryParseHumanoidBoneName(name);
        // 1.0 にしか無い名前（親指の Metacarpal）は 0.x の名前ではない
        if (bone == LeftThumbMetacarpal || bone == RightThumbMetacarpal) {
            return std::nullopt;
        }
        return bone;
    }

    std::optional<HumanoidBone> TryGetMixamoHumanoidBone(std::string_view name) {
        const std::string_view stripped = StripNameSpace(name);
        for (const auto& [mixamoName, bone] : kMixamoBones) {
            if (mixamoName == stripped) {
                return bone;
            }
        }
        return std::nullopt;
    }

    std::size_t AssignMixamoHumanoidBones(std::vector<ModelBone>& bones) {
        std::array<bool, kHumanoidBoneCount> isAssigned{};
        for (const ModelBone& bone : bones) {
            if (bone.m_humanoidBone != None && static_cast<std::size_t>(bone.m_humanoidBone) < kHumanoidBoneCount) {
                isAssigned[static_cast<std::size_t>(bone.m_humanoidBone)] = true;
            }
        }
        // 名前で hips に当たる骨が無い骨の表は、Mixamo の形でないので、どの骨にも付けない
        const bool hasHips = std::ranges::any_of(bones, [](const ModelBone& bone) { return TryGetMixamoHumanoidBone(bone.m_name) == Hips; });
        if (!hasHips) {
            return 0;
        }
        std::size_t count = 0;
        for (ModelBone& bone : bones) {
            if (bone.m_humanoidBone != None) {
                continue;
            }
            const std::optional<HumanoidBone> humanoid = TryGetMixamoHumanoidBone(bone.m_name);
            if (!humanoid.has_value() || isAssigned[static_cast<std::size_t>(*humanoid)]) {
                continue;
            }
            bone.m_humanoidBone = *humanoid;
            isAssigned[static_cast<std::size_t>(*humanoid)] = true;
            ++count;
        }
        return count;
    }
} // namespace Engine
