#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Engine {
    class JsonValue;

    // このヘッダーには、VRM 0.x の拡張から読む物の型（meta、人型の骨、表情、揺れもの、材質の値）と読む関数を一緒に置く（どれも 1 つの拡張の
    // 一揃いで、Vrm0Extension が全部を持つ。別のヘッダーに分けると include が増えるだけのため。CPP-HDR-005 の SHOULD から外れる理由）。

    /// @brief VRM 0.x の meta（題名、作者、利用の条件。9 の段の 9m3 の ①）。
    /// @note  値は、ファイルの文字列のまま（UTF-8 のバイト）。条件を確かめて読むのを止めることはしない（利用者が、配る前に確かめる）。
    struct VrmMeta final {
        std::string m_title;               ///< title
        std::string m_version;             ///< version（モデルの版）
        std::string m_author;              ///< author
        std::string m_contactInformation;  ///< contactInformation
        std::string m_reference;           ///< reference
        std::string m_allowedUserName;     ///< allowedUserName（OnlyAuthor、ExplicitlyLicensedPerson、Everyone）
        std::string m_violentUsageName;    ///< violentUssageName（綴りは仕様のまま読む）
        std::string m_sexualUsageName;     ///< sexualUssageName
        std::string m_commercialUsageName; ///< commercialUssageName
        std::string m_otherPermissionUrl;  ///< otherPermissionUrl
        std::string m_licenseName;         ///< licenseName（CC0、CC_BY、Other など）
        std::string m_otherLicenseUrl;     ///< otherLicenseUrl
    };

    /// @brief VRM 0.x の humanoid の 1 本（人型の骨の名前と、glTF のノード）。
    struct VrmHumanBone final {
        std::string m_bone;               ///< 人型の骨の名前（"hips"、"leftUpperArm" など。0.x の名前のまま）
        std::uint32_t m_node = 0;         ///< glTF の nodes の番号
        std::int32_t m_skeletonBone = -1; ///< 骨の表の番号（GltfParser が入れる。骨の表が無いか、ノードが骨でなければ -1）
    };

    /// @brief VRM 0.x の表情の 1 つの bind（形の targets の 1 つを、重みを掛けて動かす）。
    struct VrmBlendShapeBind final {
        std::uint32_t m_mesh = 0;        ///< glTF の meshes の番号
        std::uint32_t m_morphTarget = 0; ///< その mesh の targets の番号
        float m_weight = 1.0f;           ///< 表情の重みが 1 のときの、targets の重み（ファイルの 0〜100 を 100 で割った値）
    };

    /// @brief VRM 0.x の表情の 1 つの材質の値（材質の欄を、表情の重みで targetValue へ近づける）。
    struct VrmMaterialValue final {
        std::string m_materialName;           ///< glTF の materials の name
        std::string m_propertyName;           ///< MToon の欄の名前（"_Color"、"_ShadeColor"、"_OutlineColor"、"_MainTex_ST" など）
        std::array<float, 4> m_targetValue{}; ///< 重みが 1 のときの値（足りない成分は 0）
    };

    /// @brief VRM 1.0 の表情の上書き（overrideBlink・overrideLookAt・overrideMouth。9m8a）。
    enum class VrmExpressionOverride : std::uint8_t {
        None,  ///< 上書きしない（"none"。0.x の表情はいつもこれ）
        Block, ///< この表情の重みが 0 より大きい間、まばたき・視線・口の表情を 0 にする（"block"）
        Blend, ///< この表情の重み w の分だけ、まばたき・視線・口の表情を (1 − w) 倍にする（"blend"）
    };

    /// @brief VRM 0.x の表情（blendShapeMaster.blendShapeGroups の 1 つ）。VRM 1.0 の表情（expressions の preset と custom の 1 つ）も、この形に写す（9m8a）。
    struct VrmBlendShapeGroup final {
        std::string m_name;                                                   ///< name（0.x の名前。"Joy" など）
        std::string m_presetName;                                             ///< presetName（0.x の名前。"joy"、"a"、"blink_l"、"unknown" など。無ければ空）
        std::vector<VrmBlendShapeBind> m_binds;                               ///< binds（ファイルの順。mesh と index が 0 以上の整数でない物と、重みが有限でない物は除いてある）
        std::vector<VrmMaterialValue> m_materialValues;                       ///< materialValues（ファイルの順。名前の無い物と、数でない値は除いてある）
        bool m_isBinary = false;                                              ///< isBinary（重みを 0.5 で 0 か 1 に切る）
        VrmExpressionOverride m_overrideBlink = VrmExpressionOverride::None;  ///< 1.0 の overrideBlink（0.x は None）
        VrmExpressionOverride m_overrideLookAt = VrmExpressionOverride::None; ///< 1.0 の overrideLookAt（0.x は None）
        VrmExpressionOverride m_overrideMouth = VrmExpressionOverride::None;  ///< 1.0 の overrideMouth（0.x は None）
    };

    /// @brief VRM 0.x の揺れものの当たりの 1 つ（colliderGroups の colliders の 1 つ。ノードのローカルの空間の球。glTF の座標のまま）。
    struct VrmSpringCollider final {
        std::array<float, 3> m_offset{}; ///< 中心（ノードのローカルの空間。glTF の座標）
        float m_radius = 0.0f;           ///< 半径（0 以上）
    };

    /// @brief VRM 0.x の揺れものの当たりの組（secondaryAnimation.colliderGroups の 1 つ）。
    struct VrmColliderGroup final {
        std::uint32_t m_node = 0;                   ///< 当たりが付くノード（glTF の nodes の番号）
        std::vector<VrmSpringCollider> m_colliders; ///< 球（ファイルの順。オブジェクトでない物は除き、数でない offset と radius は 0 で埋める）
    };

    /// @brief VRM 0.x の揺れものの組（secondaryAnimation.boneGroups の 1 つ。無い欄は VRM 0.x の既定の値で埋める）。
    struct VrmSpringBoneGroup final {
        std::string m_comment;                                        ///< comment
        float m_stiffness = 1.0f;                                     ///< stiffiness（綴りは仕様のまま読む。0 以上）
        float m_gravityPower = 0.0f;                                  ///< gravityPower（0 以上）
        std::array<float, 3> m_gravityDirection{ 0.0f, -1.0f, 0.0f }; ///< gravityDir（glTF の座標のまま）
        float m_dragForce = 0.4f;                                     ///< dragForce（0〜1 に収める）
        std::int32_t m_center = -1;                                   ///< center（glTF の nodes の番号。-1 は無し）
        float m_hitRadius = 0.02f;                                    ///< hitRadius（0 以上）
        std::vector<std::uint32_t> m_bones;                           ///< bones（鎖の根のノード。範囲の外は除いてある）
        std::vector<std::uint32_t> m_colliderGroups;                  ///< colliderGroups（Vrm0Extension::m_colliderGroups の番号。範囲の外は除いてある）
    };

    /// @brief VRM 1.0 の揺れものの当たりの 1 つ（VRMC_springBone の colliders の 1 つ。ノードのローカルの空間の球かカプセル。glTF の座標のまま。9m8b）。
    struct Vrm1SpringCollider final {
        std::int32_t m_node = -1;        ///< 当たりが付くノード（glTF の nodes の番号。範囲の外か形の違う物は -1。番号を保つため列には残す）
        bool m_isCapsule = false;        ///< shape が capsule か（false は sphere）
        std::array<float, 3> m_offset{}; ///< 中心（カプセルは始めの端の球の中心。ノードのローカルの空間。glTF の座標）
        float m_radius = 0.0f;           ///< 半径（0 以上）
        std::array<float, 3> m_tail{};   ///< カプセルの終わりの端の球の中心（球では 0）
    };

    /// @brief VRM 1.0 の揺れものの当たりの組（VRMC_springBone の colliderGroups の 1 つ）。
    struct Vrm1ColliderGroup final {
        std::string m_name;                     ///< name
        std::vector<std::uint32_t> m_colliders; ///< colliders（Vrm1SpringBone::m_colliders の番号。範囲の外は除いてある）
    };

    /// @brief VRM 1.0 の揺れものの関節（springs の joints の 1 つ。無い欄は JSON スキーマの既定の値で埋める）。
    struct Vrm1SpringJoint final {
        std::uint32_t m_node = 0;                                     ///< node（glTF の nodes の番号）
        float m_hitRadius = 0.0f;                                     ///< hitRadius（0 以上）
        float m_stiffness = 1.0f;                                     ///< stiffness（0 以上）
        float m_gravityPower = 0.0f;                                  ///< gravityPower（0 以上）
        std::array<float, 3> m_gravityDirection{ 0.0f, -1.0f, 0.0f }; ///< gravityDir（glTF の座標のまま）
        float m_dragForce = 0.5f;                                     ///< dragForce（0〜1 に収める）
    };

    /// @brief VRM 1.0 の揺れものの鎖（VRMC_springBone の springs の 1 つ。最後の関節は尾としてだけ使う）。
    struct Vrm1Spring final {
        std::string m_name;                          ///< name
        std::vector<Vrm1SpringJoint> m_joints;       ///< joints（根から先の順。node が範囲の外か形の違う関節で、そこから先を切ってある）
        std::vector<std::uint32_t> m_colliderGroups; ///< colliderGroups（Vrm1SpringBone::m_colliderGroups の番号。範囲の外は除いてある）
        std::int32_t m_center = -1;                  ///< center（glTF の nodes の番号。-1 は無し）
    };

    /// @brief VRM 1.0 の揺れもの（extensions.VRMC_springBone。9m8b）。
    struct Vrm1SpringBone final {
        std::vector<Vrm1SpringCollider> m_colliders;     ///< colliders（ファイルの順）
        std::vector<Vrm1ColliderGroup> m_colliderGroups; ///< colliderGroups（ファイルの順）
        std::vector<Vrm1Spring> m_springs;               ///< springs（ファイルの順）
    };

    /// @brief VRM 0.x の材質の値（materialProperties の 1 つ。glTF の materials と同じ番号の材質。MToon の欄の名前と値のまま。9m3 の ④）。
    struct VrmMaterialProperties final {
        std::string m_name;                                                  ///< name（glTF の材質の name と同じ見込み）
        std::string m_shader;                                                ///< shader（"VRM/MToon"、"VRM/UnlitTexture" など）
        std::vector<std::pair<std::string, float>> m_floats;                 ///< floatProperties（有限の数だけ）
        std::vector<std::pair<std::string, std::array<float, 4>>> m_vectors; ///< vectorProperties（4 つまでの有限の数。足りない成分は 0）
        std::vector<std::pair<std::string, std::uint32_t>> m_textures;       ///< textureProperties（glTF の textures の番号）
        std::vector<std::string> m_keywords;                                 ///< keywordMap の true の物

        /// @brief 数の欄（無ければ fallback）。
        [[nodiscard]] float GetFloat(std::string_view name, float fallback) const;
        /// @brief 4 つの数の欄（無ければ fallback）。
        [[nodiscard]] std::array<float, 4> GetVector(std::string_view name, const std::array<float, 4>& fallback) const;
        /// @brief テクスチャの欄（glTF の textures の番号。無ければ std::nullopt）。
        [[nodiscard]] std::optional<std::uint32_t> TryGetTexture(std::string_view name) const;
        /// @brief keywordMap に true で書いてあるか。
        [[nodiscard]] bool HasKeyword(std::string_view name) const;
    };

    /// @brief VRM 0.x の拡張（extensions.VRM）から読んだ物（9 の段の 9m3。①は meta と humanoid と firstPerson の有無、②は表情、③は揺れもの、
    ///        ④は材質の値）。VRM 1.0 の拡張（extensions.VRMC_vrm。9m8a）も、0.x の形に写してこの型で持つ（m_isVrm1 が true。下流の人型の印、
    ///        表情のモーフ、meta の表示を、0.x と同じ道で使う）。
    struct Vrm0Extension final {
        bool m_isVrm1 = false; ///< VRM 1.0 から写した物か（人型の骨の名前は 1.0 の名前、表情の名前は 1.0 の名前、揺れものと材質の値は 1.0 の別の拡張で読む）
        VrmMeta m_meta;
        std::vector<VrmHumanBone> m_humanBones;                  ///< humanoid.humanBones（ファイルの順。node が範囲の外の物と、人型の骨の名前でない物と、同じ骨の名前の
                                                                 ///< 2 つ目からは除いてある）
        bool m_hasFirstPerson = false;                           ///< firstPerson があるか（一人称の視点と視線は読まない）
        std::vector<VrmBlendShapeGroup> m_blendShapeGroups;      ///< 表情（blendShapeMaster.blendShapeGroups。ファイルの順。9m3 の ②）
        std::vector<VrmSpringBoneGroup> m_springBoneGroups;      ///< 揺れものの組（secondaryAnimation.boneGroups。ファイルの順。9m3 の ③）
        std::vector<VrmMaterialProperties> m_materialProperties; ///< 材質の値（materialProperties。glTF の materials と同じ番号の順。9m3 の ④）
        std::vector<VrmColliderGroup> m_colliderGroups;          ///< 揺れものの当たりの組（secondaryAnimation.colliderGroups。ファイルの順。node が範囲の外の組も、
                                                                 ///< 番号を保つため空の組で残す）
        Vrm1SpringBone m_springBone1;                            ///< VRM 1.0 の揺れもの（extensions.VRMC_springBone。1.0 だけ。0.x は空。9m8b）
    };

    /// @brief glTF の JSON の根から、VRM 0.x の拡張（extensions.VRM。オブジェクトのときだけ）を探す（無ければ nullptr）。
    /// @note  VRM 0.x のモデルは、glTF の決まり（前が +Z）と違い、前が −Z を向く。GltfParser は、この拡張のあるファイルを、X でなく Z の符号を変えて
    ///        左手系に直す（前が +Z になる。FW12-AST-003）。
    [[nodiscard]] const JsonValue* FindVrm0Extension(const JsonValue& root);

    /// @brief VRM 0.x の拡張を読む（CPU の仕事だけで、ログを出さない。どのスレッドから呼んでもよい。FW12-THR-001）。
    /// @param vrm         extensions.VRM の値（オブジェクト）
    /// @param nodeCount   glTF の nodes の数（humanoid の node の範囲を確かめる）
    /// @param outWarnings 直して読んだ物の知らせ（英語の文の後ろ半分。呼ぶ側が、ファイルのパスを前に付けて Warn に出す）
    /// @return 読んだ物（meta や humanoid が無いか、形が違えば、その欄は空のまま）
    [[nodiscard]] Vrm0Extension ReadVrm0Extension(const JsonValue& vrm, std::size_t nodeCount, std::vector<std::string>& outWarnings);

    /// @brief glTF の JSON の根から、VRM 1.0 の拡張（extensions.VRMC_vrm。オブジェクトのときだけ）を探す（無ければ nullptr。9m8a）。
    /// @note  VRM 1.0 のモデルは、glTF の決まりのとおり前が +Z を向く（0.x と違う）。GltfParser は、この拡張のあるファイルを、glTF と同じく X の
    ///        符号を変えて左手系に直す。
    [[nodiscard]] const JsonValue* FindVrm1Extension(const JsonValue& root);

    /// @brief VRM 1.0 の拡張を読み、0.x の形に写す（CPU の仕事だけで、ログを出さない。どのスレッドから呼んでもよい。FW12-THR-001。9m8a）。
    /// @param vrm         extensions.VRMC_vrm の値（オブジェクト）
    /// @param root        glTF の JSON の根（表情の bind のノードの mesh と、材質の名前を引く）
    /// @param outWarnings 直して読んだ物の知らせ（英語の文の後ろ半分。呼ぶ側が、ファイルのパスを前に付けて Warn に出す）
    /// @return 読んだ物（m_isVrm1 が true。meta は 1.0 の欄を 0.x の欄に写す: name は題名、authors と references は ", " でつなぎ、licenseUrl は
    ///         ライセンスの欄。人型の骨の名前は 1.0 の名前のまま。表情は preset と custom の名前を name にし、presetName は空。bind の重みは 0〜1 のまま。
    ///         materialColorBinds の型は 0.x の欄の名前（color は _Color など）、textureTransformBinds は _MainTex_ST にする。根の extensions.VRMC_springBone
    ///         があれば、m_springBone1 に読む（9m8b））
    [[nodiscard]] Vrm0Extension ReadVrm1Extension(const JsonValue& vrm, const JsonValue& root, std::vector<std::string>& outWarnings);

    /// @brief VRMA（VRMC_vrm_animation 1.0）の表情のノード（9m8d）。
    struct VrmaExpression final {
        std::string m_name;       ///< 表情の名前（preset は VRM 1.0 の名前、custom はファイルの名前のまま。VRM の表情のモーフの名前と同じ）
        std::uint32_t m_node = 0; ///< glTF の nodes の番号（そのノードの translation の X が重み）
    };

    /// @brief VRMA の拡張（根の extensions.VRMC_vrm_animation）を読んだ物（9m8d）。
    struct VrmaExtension final {
        std::vector<VrmHumanBone> m_humanBones;    ///< 人型の骨（1.0 の名前と node。m_skeletonBone は使わない）
        std::vector<VrmaExpression> m_expressions; ///< 表情（preset、custom の順。それぞれファイルの順）
        std::int32_t m_lookAtNode = -1;            ///< 視線のノード（無いか範囲の外なら -1。読まない。問 V4 (a)）
        bool m_hasLookAt = false;                  ///< lookAt があったか（読まないことを Info に 1 行出す）
    };

    /// @brief glTF の JSON の根から、VRMA の拡張（extensions.VRMC_vrm_animation。オブジェクトのときだけ）を探す（無ければ nullptr。9m8d）。
    [[nodiscard]] const JsonValue* FindVrmaExtension(const JsonValue& root);

    /// @brief VRMA の拡張を読む（CPU の仕事だけで、ログを出さない。どのスレッドから呼んでもよい。FW12-THR-001。9m8d）。
    /// @param extension   extensions.VRMC_vrm_animation の値（オブジェクト）
    /// @param nodeCount   glTF の nodes の数（node の範囲を確かめる）
    /// @param outWarnings 直して読んだ物の知らせ（英語の文の後ろ半分。呼ぶ側が、ファイルのパスを前に付けて Warn に出す）
    /// @return 読んだ物（範囲の外の node と、知らない人型の骨の名前は、数えて除く）
    [[nodiscard]] VrmaExtension ReadVrmaExtension(const JsonValue& extension, std::size_t nodeCount, std::vector<std::string>& outWarnings);

    /// @brief VRM 1.0 で必須の人型の骨（hips、spine、head と、左右の upperArm・lowerArm・hand・upperLeg・lowerLeg・foot の 15 本）のうち、無い物の名前（その順）。
    /// @note  0.x の仕様の必須は chest と neck も含むが、1.0 で外れたので、1.0 の 15 本で見る（人型の移し（9m6）が要る骨）。
    [[nodiscard]] std::vector<std::string_view> FindMissingRequiredHumanBones(std::span<const VrmHumanBone> bones);

    /// @brief VRM 0.x の表情の preset の名前を、VRM 1.0 の表情の名前にする（"a" → "aa"、"joy" → "happy"、"blink_l" → "blinkLeft" など。大文字と小文字は
    ///        区別しない）。知らない名前と "unknown" と空は、空を返す（呼ぶ側が、表情の name を使う）。
    [[nodiscard]] std::string_view ToVrm1ExpressionName(std::string_view presetName);

    /// @brief VRM 1.0 の表情の名前の、preset の並びの順位（インスペクターの表情の欄の順に使う。9m7）。
    /// @param vrm1Name VRM 1.0 の表情の名前（"aa"、"happy" など。大文字と小文字は区別する）
    /// @return 小さいほど前。preset でない名前は、どの preset より後ろの同じ値
    [[nodiscard]] std::size_t GetVrmExpressionPresetRank(std::string_view vrm1Name);

    /// @brief meta を、Info の 1 行の文（英語）にする（題名、作者、版、ライセンス、利用者、商用・暴力・性的な利用、ほかの条件の URL）。
    [[nodiscard]] std::string DescribeVrmMeta(const VrmMeta& meta);
} // namespace Engine
