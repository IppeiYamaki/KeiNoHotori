#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace Engine {
    struct ModelBone;

    // このヘッダーは、人型の骨の型（HumanoidBone）と、その名前・親・名前の表の関数をまとめて置く（ファイルの名前は表の集まりの名前にした。
    // 型だけを分けると、関数のヘッダーが型のヘッダーを include するだけになるため。CPP-HDR-005 の SHOULD から外れる理由）。

    /// @brief 人型の骨（VRM 1.0 の humanoid の骨。名前は GetHumanoidBoneName。9 の段の 9m6）。骨の表の骨の印（ModelBone::m_humanoidBone）と、
    ///        小数のフレームのクリップのトラックの印（MotionSampledBoneTrack::m_humanoidBone）に使い、骨の対応の違うモデルの間でモーションを移す。
    /// @note  並びは VRM 1.0 の文書の表の順（体、脚、腕、左の指、右の指）。親は GetHumanoidBoneParent（VRM 1.0 の決まりの親）。
    enum class HumanoidBone : std::uint8_t {
        Hips,
        Spine,
        Chest,
        UpperChest,
        Neck,
        Head,
        LeftEye,
        RightEye,
        Jaw,
        LeftUpperLeg,
        LeftLowerLeg,
        LeftFoot,
        LeftToes,
        RightUpperLeg,
        RightLowerLeg,
        RightFoot,
        RightToes,
        LeftShoulder,
        LeftUpperArm,
        LeftLowerArm,
        LeftHand,
        RightShoulder,
        RightUpperArm,
        RightLowerArm,
        RightHand,
        LeftThumbMetacarpal,
        LeftThumbProximal,
        LeftThumbDistal,
        LeftIndexProximal,
        LeftIndexIntermediate,
        LeftIndexDistal,
        LeftMiddleProximal,
        LeftMiddleIntermediate,
        LeftMiddleDistal,
        LeftRingProximal,
        LeftRingIntermediate,
        LeftRingDistal,
        LeftLittleProximal,
        LeftLittleIntermediate,
        LeftLittleDistal,
        RightThumbMetacarpal,
        RightThumbProximal,
        RightThumbDistal,
        RightIndexProximal,
        RightIndexIntermediate,
        RightIndexDistal,
        RightMiddleProximal,
        RightMiddleIntermediate,
        RightMiddleDistal,
        RightRingProximal,
        RightRingIntermediate,
        RightRingDistal,
        RightLittleProximal,
        RightLittleIntermediate,
        RightLittleDistal,
        Count,       ///< 人型の骨の数（印ではない）
        None = 0xFF, ///< 人型の骨でない
    };

    /// @brief 人型の骨の数（HumanoidBone::Count）。
    inline constexpr std::size_t kHumanoidBoneCount = static_cast<std::size_t>(HumanoidBone::Count);

    /// @brief 人型の骨の VRM 1.0 の名前（"hips"、"leftUpperArm" など）。
    /// @param bone 人型の骨
    /// @return 名前（None と Count は空）
    [[nodiscard]] std::string_view GetHumanoidBoneName(HumanoidBone bone);

    /// @brief 人型の骨の親（VRM 1.0 の決まりの親。upperChest の親は chest、neck と肩の親は upperChest、指の根の親は手）。
    /// @param bone 人型の骨
    /// @return 親（hips と、None と Count は None）
    [[nodiscard]] HumanoidBone GetHumanoidBoneParent(HumanoidBone bone);

    /// @brief VRM 1.0 の名前から人型の骨を引く（大文字と小文字は区別する）。
    /// @param name 名前（"hips" など）
    /// @return 人型の骨（無い名前は std::nullopt）
    [[nodiscard]] std::optional<HumanoidBone> TryParseHumanoidBoneName(std::string_view name);

    /// @brief VRM 0.x の humanoid の名前から人型の骨を引く。0.x の親指は 1.0 の名前に直す（thumbProximal → thumbMetacarpal、
    ///        thumbIntermediate → thumbProximal、thumbDistal はそのまま。VRM 0.x から 1.0 への決まりの直し方）。ほかの名前は 1.0 と同じ。
    /// @param name 0.x の名前（"leftThumbIntermediate" など）
    /// @return 人型の骨（無い名前と、1.0 にしか無い名前（thumbMetacarpal）は std::nullopt）
    [[nodiscard]] std::optional<HumanoidBone> TryParseVrm0HumanoidBoneName(std::string_view name);

    /// @brief Mixamo の骨の名前から人型の骨を引く（名前空間の印（最後の ':' まで。"mixamorig:" など）を外した名前で引く。大文字と小文字は区別する）。
    ///        Hips → hips、Spine → spine、Spine1 → chest、Spine2 → upperChest、Neck、Head、LeftShoulder、LeftArm → leftUpperArm、LeftForeArm → leftLowerArm、
    ///        LeftHand、LeftUpLeg → leftUpperLeg、LeftLeg → leftLowerLeg、LeftFoot、LeftToeBase → leftToes、LeftEye、LeftHandThumb1〜3 → leftThumbMetacarpal・
    ///        Proximal・Distal、LeftHandIndex1〜3（Middle、Ring、Pinky → little も同じ）→ Proximal・Intermediate・Distal（右も同じ）。
    /// @param name 骨の名前（"mixamorig:LeftArm" など）
    /// @return 人型の骨（表に無い名前（HeadTop_End、LeftToe_End、LeftHandIndex4 などの端の骨）は std::nullopt）
    [[nodiscard]] std::optional<HumanoidBone> TryGetMixamoHumanoidBone(std::string_view name);

    /// @brief 骨の表の骨に、Mixamo の名前の表（TryGetMixamoHumanoidBone）で人型の骨の印を付ける（FBX と glTF の読み手が、骨の表を作る前に呼ぶ）。
    /// @param bones 骨（m_humanoidBone を書く）
    /// @return 印を付けた骨の数。名前で hips に当たる骨が無ければ、どの骨にも付けない（0。たまたま同じ名前の骨のある別の形の骨を、人型にしない）。
    ///         すでに印のある骨と、同じ人型の骨の 2 本目からは付けない
    std::size_t AssignMixamoHumanoidBones(std::vector<ModelBone>& bones);
} // namespace Engine
