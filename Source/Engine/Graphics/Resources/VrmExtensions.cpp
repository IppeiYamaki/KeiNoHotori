#include "Engine/Graphics/Resources/VrmExtensions.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <format>
#include <optional>
#include <utility>

#include "Engine/Graphics/Animation/HumanoidBones.h"
#include "Engine/Utility/Json.h"
#include "Engine/Utility/Math/ColorSpace.h"

namespace Engine {
    namespace {
        /// @brief VRM 1.0 で必須の人型の骨（0.x と同じ名前。人型の移し（9m6）が要る骨）。
        constexpr std::array<std::string_view, 15> kRequiredHumanBones = { "hips", "spine", "head", "leftUpperArm", "leftLowerArm", "leftHand", "rightUpperArm",
            "rightLowerArm", "rightHand", "leftUpperLeg", "leftLowerLeg", "leftFoot", "rightUpperLeg", "rightLowerLeg", "rightFoot" };

        [[nodiscard]] std::string ReadString(const JsonValue& object, std::string_view key) { return std::string(object.GetMemberString(key)); }

        /// @brief VRM 0.x の表情の preset の名前（小文字）と、VRM 1.0 の表情の名前の組。
        constexpr std::array<std::pair<std::string_view, std::string_view>, 17> kExpressionNames = { {
            { "neutral", "neutral" },
            { "a", "aa" },
            { "i", "ih" },
            { "u", "ou" },
            { "e", "ee" },
            { "o", "oh" },
            { "blink", "blink" },
            { "blink_l", "blinkLeft" },
            { "blink_r", "blinkRight" },
            { "joy", "happy" },
            { "angry", "angry" },
            { "sorrow", "sad" },
            { "fun", "relaxed" },
            { "lookup", "lookUp" },
            { "lookdown", "lookDown" },
            { "lookleft", "lookLeft" },
            { "lookright", "lookRight" },
        } };

        /// @brief 0 以上の整数の値（JSON の数で、小数でなく、2^32 より小さい物）なら、その値。
        [[nodiscard]] std::optional<std::uint32_t> TryGetIndex(const JsonValue* value) {
            const double number = value != nullptr && value->IsNumber() ? value->GetNumber(-1.0) : -1.0;
            if (!(number >= 0.0) || number != std::floor(number) || number >= 4294967296.0) {
                return std::nullopt;
            }
            return static_cast<std::uint32_t>(number);
        }

        /// @brief float にしても有限のままの数か（JSON の数は有限だが、1e39 のような float の範囲の外の値は、float にすると無限大になる。
        ///        単位 ② のレビューの C4）。
        [[nodiscard]] bool IsFloatRange(double number) { return std::isfinite(number) && std::abs(number) <= static_cast<double>(std::numeric_limits<float>::max()); }

        /// @brief JSON のオブジェクトの x・y・z を、3 つの数にする（無いか、数でないか、float の範囲の外なら fallback）。
        [[nodiscard]] std::array<float, 3> ReadVector3(const JsonValue* value, const std::array<float, 3>& fallback) {
            if (value == nullptr || !value->IsObject()) {
                return fallback;
            }
            std::array<float, 3> result{};
            const char* const keys[] = { "x", "y", "z" };
            for (std::size_t i = 0; i < 3; ++i) {
                const JsonValue* component = value->Find(keys[i]);
                if (component == nullptr || !component->IsNumber() || !IsFloatRange(component->GetNumber())) {
                    return fallback;
                }
                result[i] = static_cast<float>(component->GetNumber());
            }
            return result;
        }

        /// @brief JSON の配列 [x, y, z] を、3 つの数にする（無いか、配列でないか、数が 3 つでないか、float の範囲の外なら std::nullopt。VRM 1.0 の形。9m8b）。
        [[nodiscard]] std::optional<std::array<float, 3>> TryReadArray3(const JsonValue* value) {
            if (value == nullptr || !value->IsArray() || value->GetSize() != 3) {
                return std::nullopt;
            }
            std::array<float, 3> result{};
            for (std::size_t i = 0; i < 3; ++i) {
                const JsonValue* component = value->At(i);
                if (component == nullptr || !component->IsNumber() || !IsFloatRange(component->GetNumber())) {
                    return std::nullopt;
                }
                result[i] = static_cast<float>(component->GetNumber());
            }
            return result;
        }

        /// @brief float の範囲の中の 0 以上の数なら、その値（ほかは fallback）。
        [[nodiscard]] float ReadNonNegative(const JsonValue& object, std::string_view key, float fallback) {
            const JsonValue* value = object.Find(key);
            const double number = value != nullptr && value->IsNumber() ? value->GetNumber() : -1.0;
            return IsFloatRange(number) && number >= 0.0 ? static_cast<float>(number) : fallback;
        }

        /// @brief secondaryAnimation の colliderGroups と boneGroups を読む（9m3 の ③。直して読んだ物の数を、outWarnings に足す）。
        void ReadSecondaryAnimation(const JsonValue& vrm, std::size_t nodeCount, Vrm0Extension& out, std::vector<std::string>& outWarnings) {
            const JsonValue* secondary = vrm.Find("secondaryAnimation");
            if (secondary == nullptr || !secondary->IsObject()) {
                return;
            }
            std::size_t badCount = 0;
            if (const JsonValue* groups = secondary->Find("colliderGroups"); groups != nullptr && groups->IsArray()) {
                for (std::size_t i = 0; i < groups->GetSize(); ++i) {
                    const JsonValue* item = groups->At(i);
                    VrmColliderGroup group;
                    const std::optional<std::uint32_t> node = TryGetIndex(item != nullptr && item->IsObject() ? item->Find("node") : nullptr);
                    if (!node.has_value() || *node >= nodeCount) {
                        ++badCount;
                        out.m_colliderGroups.push_back(std::move(group)); // 番号を保つ（boneGroups が番号で指す）
                        continue;
                    }
                    group.m_node = *node;
                    if (const JsonValue* colliders = item->Find("colliders"); colliders != nullptr && colliders->IsArray()) {
                        for (std::size_t c = 0; c < colliders->GetSize(); ++c) {
                            const JsonValue* collider = colliders->At(c);
                            if (collider == nullptr || !collider->IsObject()) {
                                ++badCount;
                                continue;
                            }
                            group.m_colliders.push_back({ ReadVector3(collider->Find("offset"), { 0.0f, 0.0f, 0.0f }), ReadNonNegative(*collider, "radius", 0.0f) });
                        }
                    }
                    out.m_colliderGroups.push_back(std::move(group));
                }
            }
            if (const JsonValue* groups = secondary->Find("boneGroups"); groups != nullptr && groups->IsArray()) {
                for (std::size_t i = 0; i < groups->GetSize(); ++i) {
                    const JsonValue* item = groups->At(i);
                    if (item == nullptr || !item->IsObject()) {
                        ++badCount;
                        continue;
                    }
                    VrmSpringBoneGroup group;
                    group.m_comment = std::string(item->GetMemberString("comment"));
                    group.m_stiffness = ReadNonNegative(*item, "stiffiness", 1.0f);
                    group.m_gravityPower = ReadNonNegative(*item, "gravityPower", 0.0f);
                    group.m_gravityDirection = ReadVector3(item->Find("gravityDir"), { 0.0f, -1.0f, 0.0f });
                    group.m_dragForce = std::min(ReadNonNegative(*item, "dragForce", 0.4f), 1.0f);
                    group.m_hitRadius = ReadNonNegative(*item, "hitRadius", 0.02f);
                    const std::optional<std::uint32_t> center = TryGetIndex(item->Find("center"));
                    group.m_center = center.has_value() && *center < nodeCount ? static_cast<std::int32_t>(*center) : -1;
                    if (const JsonValue* bones = item->Find("bones"); bones != nullptr && bones->IsArray()) {
                        for (std::size_t b = 0; b < bones->GetSize(); ++b) {
                            const std::optional<std::uint32_t> bone = TryGetIndex(bones->At(b));
                            if (!bone.has_value() || *bone >= nodeCount) {
                                ++badCount;
                                continue;
                            }
                            group.m_bones.push_back(*bone);
                        }
                    }
                    if (const JsonValue* colliderGroups = item->Find("colliderGroups"); colliderGroups != nullptr && colliderGroups->IsArray()) {
                        for (std::size_t c = 0; c < colliderGroups->GetSize(); ++c) {
                            const std::optional<std::uint32_t> index = TryGetIndex(colliderGroups->At(c));
                            if (!index.has_value() || *index >= out.m_colliderGroups.size()) {
                                ++badCount;
                                continue;
                            }
                            group.m_colliderGroups.push_back(*index);
                        }
                    }
                    out.m_springBoneGroups.push_back(std::move(group));
                }
            }
            if (badCount > 0) {
                outWarnings.push_back(std::format("has {} spring bone entries (groups, bones, colliders or collider groups) that point outside the file or are not objects; they are ignored", badCount));
            }
        }

        /// @brief VRM 1.0 の揺れもの（extensions.VRMC_springBone）を読む（9m8b。直して読んだ物の数を、outWarnings に足す）。
        ///        当たりは番号を保つため、node か形の違う物も node -1 で残す。関節は、node か形の違う関節で、そこから先を切る。
        [[nodiscard]] Vrm1SpringBone ReadVrm1SpringBone(const JsonValue& springBone, std::size_t nodeCount, std::vector<std::string>& outWarnings) {
            Vrm1SpringBone result;
            std::size_t badCount = 0;
            const auto readNode = [nodeCount](const JsonValue* item) -> std::optional<std::uint32_t> {
                const std::optional<std::uint32_t> node = TryGetIndex(item != nullptr && item->IsObject() ? item->Find("node") : nullptr);
                return node.has_value() && *node < nodeCount ? node : std::nullopt;
            };
            if (const JsonValue* colliders = springBone.Find("colliders"); colliders != nullptr && colliders->IsArray()) {
                for (std::size_t i = 0; i < colliders->GetSize(); ++i) {
                    const JsonValue* item = colliders->At(i);
                    Vrm1SpringCollider collider;
                    const std::optional<std::uint32_t> node = readNode(item);
                    const JsonValue* shape = node.has_value() ? item->Find("shape") : nullptr;
                    const JsonValue* sphere = shape != nullptr && shape->IsObject() ? shape->Find("sphere") : nullptr;
                    const JsonValue* capsule = shape != nullptr && shape->IsObject() ? shape->Find("capsule") : nullptr;
                    const JsonValue* body = capsule != nullptr && capsule->IsObject() ? capsule : sphere != nullptr && sphere->IsObject() ? sphere
                                                                                                                                          : nullptr;
                    if (body == nullptr) {
                        ++badCount;
                        result.m_colliders.push_back(collider); // 番号を保つ（colliderGroups が番号で指す）
                        continue;
                    }
                    collider.m_node = static_cast<std::int32_t>(*node);
                    collider.m_isCapsule = body == capsule;
                    collider.m_offset = TryReadArray3(body->Find("offset")).value_or(std::array<float, 3>{ 0.0f, 0.0f, 0.0f });
                    collider.m_radius = ReadNonNegative(*body, "radius", 0.0f);
                    collider.m_tail = collider.m_isCapsule ? TryReadArray3(body->Find("tail")).value_or(std::array<float, 3>{ 0.0f, 0.0f, 0.0f }) : std::array<float, 3>{};
                    result.m_colliders.push_back(collider);
                }
            }
            const auto readIndices = [&badCount](const JsonValue* list, std::size_t limit) {
                std::vector<std::uint32_t> indices;
                for (std::size_t k = 0; list != nullptr && list->IsArray() && k < list->GetSize(); ++k) {
                    const std::optional<std::uint32_t> index = TryGetIndex(list->At(k));
                    if (!index.has_value() || *index >= limit) {
                        ++badCount;
                        continue;
                    }
                    indices.push_back(*index);
                }
                return indices;
            };
            if (const JsonValue* groups = springBone.Find("colliderGroups"); groups != nullptr && groups->IsArray()) {
                for (std::size_t i = 0; i < groups->GetSize(); ++i) {
                    const JsonValue* item = groups->At(i);
                    Vrm1ColliderGroup group;
                    if (item != nullptr && item->IsObject()) {
                        group.m_name = ReadString(*item, "name");
                        group.m_colliders = readIndices(item->Find("colliders"), result.m_colliders.size());
                    }
                    else {
                        ++badCount;
                    }
                    result.m_colliderGroups.push_back(std::move(group)); // 番号を保つ（springs が番号で指す）
                }
            }
            if (const JsonValue* springs = springBone.Find("springs"); springs != nullptr && springs->IsArray()) {
                for (std::size_t i = 0; i < springs->GetSize(); ++i) {
                    const JsonValue* item = springs->At(i);
                    if (item == nullptr || !item->IsObject()) {
                        ++badCount;
                        continue;
                    }
                    Vrm1Spring spring;
                    spring.m_name = ReadString(*item, "name");
                    const JsonValue* joints = item->Find("joints");
                    for (std::size_t j = 0; joints != nullptr && joints->IsArray() && j < joints->GetSize(); ++j) {
                        const JsonValue* jointItem = joints->At(j);
                        const std::optional<std::uint32_t> node = readNode(jointItem);
                        if (!node.has_value()) {
                            ++badCount; // 鎖はここで切る（根からの並びが続かないため）
                            break;
                        }
                        Vrm1SpringJoint joint;
                        joint.m_node = *node;
                        joint.m_hitRadius = ReadNonNegative(*jointItem, "hitRadius", 0.0f);
                        joint.m_stiffness = ReadNonNegative(*jointItem, "stiffness", 1.0f);
                        joint.m_gravityPower = ReadNonNegative(*jointItem, "gravityPower", 0.0f);
                        joint.m_gravityDirection = TryReadArray3(jointItem->Find("gravityDir")).value_or(std::array<float, 3>{ 0.0f, -1.0f, 0.0f });
                        joint.m_dragForce = std::min(ReadNonNegative(*jointItem, "dragForce", 0.5f), 1.0f);
                        spring.m_joints.push_back(joint);
                    }
                    spring.m_colliderGroups = readIndices(item->Find("colliderGroups"), result.m_colliderGroups.size());
                    const std::optional<std::uint32_t> center = TryGetIndex(item->Find("center"));
                    spring.m_center = center.has_value() && *center < nodeCount ? static_cast<std::int32_t>(*center) : -1;
                    result.m_springs.push_back(std::move(spring));
                }
            }
            if (badCount > 0) {
                outWarnings.push_back(std::format("has {} spring bone entries (springs, joints, colliders or collider groups) that point outside the file or are not usable; they are ignored", badCount));
            }
            return result;
        }

        /// @brief materialProperties を読む（9m3 の ④。形の違う欄は飛ばす）。
        [[nodiscard]] std::vector<VrmMaterialProperties> ReadMaterialProperties(const JsonValue& vrm) {
            std::vector<VrmMaterialProperties> result;
            const JsonValue* list = vrm.Find("materialProperties");
            if (list == nullptr || !list->IsArray()) {
                return result;
            }
            for (std::size_t i = 0; i < list->GetSize(); ++i) {
                const JsonValue* item = list->At(i);
                VrmMaterialProperties properties;
                if (item == nullptr || !item->IsObject()) {
                    result.push_back(std::move(properties)); // 番号を保つ（glTF の materials と同じ順）
                    continue;
                }
                properties.m_name = std::string(item->GetMemberString("name"));
                properties.m_shader = std::string(item->GetMemberString("shader"));
                if (const JsonObject* floats = item->Find("floatProperties") != nullptr ? item->Find("floatProperties")->FindObject() : nullptr) {
                    for (const JsonMember& member : *floats) {
                        if (member.m_value.IsNumber() && IsFloatRange(member.m_value.GetNumber())) {
                            properties.m_floats.emplace_back(member.m_key, static_cast<float>(member.m_value.GetNumber()));
                        }
                    }
                }
                if (const JsonObject* vectors = item->Find("vectorProperties") != nullptr ? item->Find("vectorProperties")->FindObject() : nullptr) {
                    for (const JsonMember& member : *vectors) {
                        if (!member.m_value.IsArray() || member.m_value.GetSize() > 4) {
                            continue;
                        }
                        std::array<float, 4> value{};
                        bool isValid = true;
                        for (std::size_t k = 0; isValid && k < member.m_value.GetSize(); ++k) {
                            const JsonValue* component = member.m_value.At(k);
                            isValid = component != nullptr && component->IsNumber() && IsFloatRange(component->GetNumber());
                            value[k] = isValid ? static_cast<float>(component->GetNumber()) : 0.0f;
                        }
                        if (isValid) {
                            properties.m_vectors.emplace_back(member.m_key, value);
                        }
                    }
                }
                if (const JsonObject* textures = item->Find("textureProperties") != nullptr ? item->Find("textureProperties")->FindObject() : nullptr) {
                    for (const JsonMember& member : *textures) {
                        if (const std::optional<std::uint32_t> index = TryGetIndex(&member.m_value)) {
                            properties.m_textures.emplace_back(member.m_key, *index);
                        }
                    }
                }
                if (const JsonObject* keywords = item->Find("keywordMap") != nullptr ? item->Find("keywordMap")->FindObject() : nullptr) {
                    for (const JsonMember& member : *keywords) {
                        if (member.m_value.IsBool() && member.m_value.GetBool()) {
                            properties.m_keywords.push_back(member.m_key);
                        }
                    }
                }
                result.push_back(std::move(properties));
            }
            return result;
        }

        /// @brief blendShapeMaster.blendShapeGroups を読む（直して読んだ物の数を、outWarnings に足す）。
        [[nodiscard]] std::vector<VrmBlendShapeGroup> ReadBlendShapeGroups(const JsonValue& vrm, std::vector<std::string>& outWarnings) {
            std::vector<VrmBlendShapeGroup> groups;
            const JsonValue* master = vrm.Find("blendShapeMaster");
            const JsonValue* list = master != nullptr && master->IsObject() ? master->Find("blendShapeGroups") : nullptr;
            if (list == nullptr || !list->IsArray()) {
                return groups;
            }
            std::size_t badBindCount = 0;
            std::size_t badValueCount = 0;
            for (std::size_t i = 0; i < list->GetSize(); ++i) {
                const JsonValue* item = list->At(i);
                if (item == nullptr || !item->IsObject()) {
                    continue;
                }
                VrmBlendShapeGroup group;
                group.m_name = std::string(item->GetMemberString("name"));
                group.m_presetName = std::string(item->GetMemberString("presetName"));
                group.m_isBinary = item->GetMemberBool("isBinary", false);
                if (const JsonValue* binds = item->Find("binds"); binds != nullptr && binds->IsArray()) {
                    for (std::size_t b = 0; b < binds->GetSize(); ++b) {
                        const JsonValue* bind = binds->At(b);
                        const bool isObject = bind != nullptr && bind->IsObject();
                        const std::optional<std::uint32_t> mesh = TryGetIndex(isObject ? bind->Find("mesh") : nullptr);
                        const std::optional<std::uint32_t> index = TryGetIndex(isObject ? bind->Find("index") : nullptr);
                        const JsonValue* weight = isObject ? bind->Find("weight") : nullptr;
                        const double weightValue = weight != nullptr && weight->IsNumber() ? weight->GetNumber() : 100.0;
                        if (!mesh.has_value() || !index.has_value() || !IsFloatRange(weightValue)) {
                            ++badBindCount;
                            continue;
                        }
                        group.m_binds.push_back({ *mesh, *index, static_cast<float>(weightValue / 100.0) });
                    }
                }
                if (const JsonValue* values = item->Find("materialValues"); values != nullptr && values->IsArray()) {
                    for (std::size_t v = 0; v < values->GetSize(); ++v) {
                        const JsonValue* value = values->At(v);
                        const bool isObject = value != nullptr && value->IsObject();
                        const JsonValue* target = isObject ? value->Find("targetValue") : nullptr;
                        VrmMaterialValue out;
                        out.m_materialName = isObject ? std::string(value->GetMemberString("materialName")) : std::string{};
                        out.m_propertyName = isObject ? std::string(value->GetMemberString("propertyName")) : std::string{};
                        bool isValid = !out.m_materialName.empty() && !out.m_propertyName.empty() && target != nullptr && target->IsArray() && target->GetSize() <= 4;
                        for (std::size_t k = 0; isValid && k < target->GetSize(); ++k) {
                            const JsonValue* component = target->At(k);
                            isValid = component != nullptr && component->IsNumber() && IsFloatRange(component->GetNumber());
                            out.m_targetValue[k] = isValid ? static_cast<float>(component->GetNumber()) : 0.0f;
                        }
                        if (!isValid) {
                            ++badValueCount;
                            continue;
                        }
                        group.m_materialValues.push_back(std::move(out));
                    }
                }
                groups.push_back(std::move(group));
            }
            if (badBindCount > 0) {
                outWarnings.push_back(std::format("has {} blend shape binds whose mesh or index is not a non-negative integer, or whose weight is not finite; they are ignored", badBindCount));
            }
            if (badValueCount > 0) {
                outWarnings.push_back(std::format("has {} blend shape material values without a name or with a target value that is not up to 4 numbers; they are ignored", badValueCount));
            }
            return groups;
        }

        /// @brief JSON の文字列の配列を ", " でつなぐ（文字列でない物は飛ばす）。
        [[nodiscard]] std::string JoinStrings(const JsonValue* list) {
            std::string result;
            if (list == nullptr || !list->IsArray()) {
                return result;
            }
            for (std::size_t i = 0; i < list->GetSize(); ++i) {
                const JsonValue* item = list->At(i);
                if (item != nullptr && item->IsString()) {
                    result += (result.empty() ? "" : ", ") + std::string(item->GetString());
                }
            }
            return result;
        }

        /// @brief VRM 1.0 の表情の上書きの値（"block"・"blend"。ほかは上書きしない）。
        [[nodiscard]] VrmExpressionOverride ReadExpressionOverride(const JsonValue& expression, std::string_view key) {
            const std::string_view value = expression.GetMemberString(key);
            return value == "block" ? VrmExpressionOverride::Block : value == "blend" ? VrmExpressionOverride::Blend
                                                                                      : VrmExpressionOverride::None;
        }

        /// @brief VRM 1.0 の materialColorBinds の型を、0.x の材質の欄の名前にする（知らない型は空）。
        [[nodiscard]] std::string_view ToVrm0MaterialPropertyName(std::string_view type) {
            constexpr std::array<std::pair<std::string_view, std::string_view>, 6> kNames = { {
                { "color", "_Color" },
                { "emissionColor", "_EmissionColor" },
                { "shadeColor", "_ShadeColor" },
                { "matcapColor", "_MatcapColor" },
                { "rimColor", "_RimColor" },
                { "outlineColor", "_OutlineColor" },
            } };
            const auto found = std::ranges::find(kNames, type, &std::pair<std::string_view, std::string_view>::first);
            return found != kNames.end() ? found->second : std::string_view{};
        }

        /// @brief glTF の nodes の node 番の mesh の番号（無ければ std::nullopt）。
        [[nodiscard]] std::optional<std::uint32_t> TryGetNodeMesh(const JsonValue* nodes, std::uint32_t node) {
            const JsonValue* item = nodes != nullptr && nodes->IsArray() && node < nodes->GetSize() ? nodes->At(node) : nullptr;
            return TryGetIndex(item != nullptr && item->IsObject() ? item->Find("mesh") : nullptr);
        }

        /// @brief glTF の materials の material 番の name（範囲の外なら std::nullopt。名前の無い材質は空の文字列）。
        [[nodiscard]] std::optional<std::string> TryGetMaterialName(const JsonValue* materials, std::uint32_t material) {
            const JsonValue* item = materials != nullptr && materials->IsArray() && material < materials->GetSize() ? materials->At(material) : nullptr;
            if (item == nullptr || !item->IsObject()) {
                return std::nullopt;
            }
            return std::string(item->GetMemberString("name"));
        }

        /// @brief VRM 1.0 の表情 1 つを、0.x の形の表情にする（bind の node は mesh に、材質の番号は名前に直す。直せない物は数える）。
        [[nodiscard]] VrmBlendShapeGroup ReadVrm1Expression(const JsonValue& expression, std::string name, const JsonValue& root, std::size_t& badBindCount,
            std::size_t& badValueCount) {
            VrmBlendShapeGroup group;
            group.m_name = std::move(name);
            group.m_isBinary = expression.GetMemberBool("isBinary", false);
            group.m_overrideBlink = ReadExpressionOverride(expression, "overrideBlink");
            group.m_overrideLookAt = ReadExpressionOverride(expression, "overrideLookAt");
            group.m_overrideMouth = ReadExpressionOverride(expression, "overrideMouth");
            const JsonValue* nodes = root.Find("nodes");
            const JsonValue* materials = root.Find("materials");
            if (const JsonValue* binds = expression.Find("morphTargetBinds"); binds != nullptr && binds->IsArray()) {
                for (std::size_t b = 0; b < binds->GetSize(); ++b) {
                    const JsonValue* bind = binds->At(b);
                    const bool isObject = bind != nullptr && bind->IsObject();
                    const std::optional<std::uint32_t> node = TryGetIndex(isObject ? bind->Find("node") : nullptr);
                    const std::optional<std::uint32_t> mesh = node.has_value() ? TryGetNodeMesh(nodes, *node) : std::nullopt;
                    const std::optional<std::uint32_t> index = TryGetIndex(isObject ? bind->Find("index") : nullptr);
                    const JsonValue* weight = isObject ? bind->Find("weight") : nullptr;
                    const double weightValue = weight != nullptr && weight->IsNumber() ? weight->GetNumber() : 1.0;
                    if (!mesh.has_value() || !index.has_value() || !IsFloatRange(weightValue)) {
                        ++badBindCount;
                        continue;
                    }
                    group.m_binds.push_back({ *mesh, *index, static_cast<float>(weightValue) });
                }
            }
            if (const JsonValue* binds = expression.Find("materialColorBinds"); binds != nullptr && binds->IsArray()) {
                for (std::size_t b = 0; b < binds->GetSize(); ++b) {
                    const JsonValue* bind = binds->At(b);
                    const bool isObject = bind != nullptr && bind->IsObject();
                    const std::optional<std::uint32_t> material = TryGetIndex(isObject ? bind->Find("material") : nullptr);
                    const std::optional<std::string> materialName = material.has_value() ? TryGetMaterialName(materials, *material) : std::nullopt;
                    const std::string_view propertyName = isObject ? ToVrm0MaterialPropertyName(bind->GetMemberString("type")) : std::string_view{};
                    const JsonValue* target = isObject ? bind->Find("targetValue") : nullptr;
                    VrmMaterialValue out;
                    bool isValid = materialName.has_value() && !materialName->empty() && !propertyName.empty() && target != nullptr && target->IsArray() &&
                        target->GetSize() <= 4;
                    for (std::size_t k = 0; isValid && k < target->GetSize(); ++k) {
                        const JsonValue* component = target->At(k);
                        isValid = component != nullptr && component->IsNumber() && IsFloatRange(component->GetNumber());
                        const float value = isValid ? static_cast<float>(component->GetNumber()) : 0.0f;
                        // 1.0 の色は glTF の材質の色と同じ線形の値（推測）なので、RGB を見た目の色に直す（0.x の値と同じ見た目の色にそろえる。FW12-COL-001）。
                        // A はそのまま
                        out.m_targetValue[k] = k < 3 ? LinearToGamma(value) : value;
                    }
                    if (!isValid) {
                        ++badValueCount;
                        continue;
                    }
                    out.m_materialName = *materialName;
                    out.m_propertyName = std::string(propertyName);
                    group.m_materialValues.push_back(std::move(out));
                }
            }
            if (const JsonValue* binds = expression.Find("textureTransformBinds"); binds != nullptr && binds->IsArray()) {
                for (std::size_t b = 0; b < binds->GetSize(); ++b) {
                    const JsonValue* bind = binds->At(b);
                    const bool isObject = bind != nullptr && bind->IsObject();
                    const std::optional<std::uint32_t> material = TryGetIndex(isObject ? bind->Find("material") : nullptr);
                    const std::optional<std::string> materialName = material.has_value() ? TryGetMaterialName(materials, *material) : std::nullopt;
                    if (!materialName.has_value() || materialName->empty()) {
                        ++badValueCount;
                        continue;
                    }
                    // 0.x の _MainTex_ST（倍率の x・y、ずらしの x・y）の形にする（今の道は読まず、数を Warn に出す）
                    const auto readPair = [bind](std::string_view key, float fallback) {
                        std::array<float, 2> value{ fallback, fallback };
                        const JsonValue* list = bind->Find(key);
                        for (std::size_t k = 0; list != nullptr && list->IsArray() && k < std::min<std::size_t>(list->GetSize(), 2); ++k) {
                            const JsonValue* component = list->At(k);
                            if (component != nullptr && component->IsNumber() && IsFloatRange(component->GetNumber())) {
                                value[k] = static_cast<float>(component->GetNumber());
                            }
                        }
                        return value;
                    };
                    const std::array<float, 2> scale = readPair("scale", 1.0f);
                    const std::array<float, 2> offset = readPair("offset", 0.0f);
                    VrmMaterialValue out;
                    out.m_materialName = *materialName;
                    out.m_propertyName = "_MainTex_ST";
                    out.m_targetValue = { scale[0], scale[1], offset[0], offset[1] };
                    group.m_materialValues.push_back(std::move(out));
                }
            }
            return group;
        }

        /// @brief humanoid の humanBones（{ 1.0 の名前: { node } } のオブジェクト）を、ファイルの順に読む（VRM 1.0 と VRMA で分け合う。9m8d）。
        ///        範囲の外の node と、VRM 1.0 の人型の骨でない名前は、数えて除き、知らせを 1 行ずつ足す。
        void ReadVrm1HumanBones(const JsonValue& humanoid, std::size_t nodeCount, std::vector<VrmHumanBone>& outBones, std::vector<std::string>& outWarnings) {
            const JsonValue* humanBones = humanoid.Find("humanBones");
            const JsonObject* bones = humanBones != nullptr ? humanBones->FindObject() : nullptr;
            if (bones == nullptr) {
                return;
            }
            std::size_t invalidCount = 0;
            std::size_t unknownCount = 0;
            for (const JsonMember& member : *bones) {
                const std::optional<std::uint32_t> node = TryGetIndex(member.m_value.IsObject() ? member.m_value.Find("node") : nullptr);
                if (!node.has_value() || *node >= nodeCount) {
                    ++invalidCount;
                    continue;
                }
                if (!TryParseHumanoidBoneName(member.m_key).has_value()) {
                    ++unknownCount;
                    continue;
                }
                outBones.push_back({ member.m_key, *node, -1 });
            }
            if (invalidCount > 0) {
                outWarnings.push_back(std::format("has {} humanoid bones whose node is not a node of the file; they are ignored", invalidCount));
            }
            if (unknownCount > 0) {
                outWarnings.push_back(std::format("has {} humanoid bones with names that are not VRM 1.0 humanoid bones; they are ignored", unknownCount));
            }
        }

        /// @brief 空なら "(none)"（Info の文で、欄が空なのが分かるように）。
        [[nodiscard]] std::string_view ValueOrNone(const std::string& value) { return value.empty() ? std::string_view("(none)") : std::string_view(value); }
    } // namespace

    const JsonValue* FindVrm0Extension(const JsonValue& root) {
        const JsonValue* extensions = root.Find("extensions");
        if (extensions == nullptr || !extensions->IsObject()) {
            return nullptr;
        }
        const JsonValue* vrm = extensions->Find("VRM");
        return vrm != nullptr && vrm->IsObject() ? vrm : nullptr;
    }

    Vrm0Extension ReadVrm0Extension(const JsonValue& vrm, std::size_t nodeCount, std::vector<std::string>& outWarnings) {
        Vrm0Extension result;
        if (const JsonValue* meta = vrm.Find("meta"); meta != nullptr && meta->IsObject()) {
            VrmMeta& out = result.m_meta;
            out.m_title = ReadString(*meta, "title");
            out.m_version = ReadString(*meta, "version");
            out.m_author = ReadString(*meta, "author");
            out.m_contactInformation = ReadString(*meta, "contactInformation");
            out.m_reference = ReadString(*meta, "reference");
            out.m_allowedUserName = ReadString(*meta, "allowedUserName");
            out.m_violentUsageName = ReadString(*meta, "violentUssageName");
            out.m_sexualUsageName = ReadString(*meta, "sexualUssageName");
            out.m_commercialUsageName = ReadString(*meta, "commercialUssageName");
            out.m_otherPermissionUrl = ReadString(*meta, "otherPermissionUrl");
            out.m_licenseName = ReadString(*meta, "licenseName");
            out.m_otherLicenseUrl = ReadString(*meta, "otherLicenseUrl");
        }
        if (const JsonValue* humanoid = vrm.Find("humanoid"); humanoid != nullptr && humanoid->IsObject()) {
            const JsonValue* humanBones = humanoid->Find("humanBones");
            if (humanBones != nullptr && humanBones->IsArray()) {
                std::size_t invalidCount = 0;
                std::size_t unknownCount = 0;
                std::size_t duplicateCount = 0;
                std::array<bool, kHumanoidBoneCount> isRead{};
                for (std::size_t i = 0; i < humanBones->GetSize(); ++i) {
                    const JsonValue* item = humanBones->At(i);
                    const JsonValue* node = item != nullptr && item->IsObject() ? item->Find("node") : nullptr;
                    const std::string_view bone = item != nullptr && item->IsObject() ? item->GetMemberString("bone") : std::string_view{};
                    // node は、nodes の範囲の中の 0 以上の整数だけ（小数と負と範囲の外は読まない）
                    const double value = node != nullptr && node->IsNumber() ? node->GetNumber(-1.0) : -1.0;
                    if (bone.empty() || !(value >= 0.0) || value != std::floor(value) || value >= static_cast<double>(nodeCount)) {
                        ++invalidCount;
                        continue;
                    }
                    // 人型の骨の名前でない物は読まない（人型の骨は 55 本までなので、重なりの確かめも数の 2 乗にならない。単位 ② のレビューの C6）
                    const std::optional<HumanoidBone> humanoidBone = TryParseVrm0HumanoidBoneName(bone);
                    if (!humanoidBone.has_value()) {
                        ++unknownCount;
                        continue;
                    }
                    if (isRead[static_cast<std::size_t>(*humanoidBone)]) {
                        ++duplicateCount;
                        continue;
                    }
                    isRead[static_cast<std::size_t>(*humanoidBone)] = true;
                    result.m_humanBones.push_back({ std::string(bone), static_cast<std::uint32_t>(value), -1 });
                }
                if (invalidCount > 0) {
                    outWarnings.push_back(std::format("has {} humanoid bones without a name or with a node outside the nodes; they are ignored", invalidCount));
                }
                if (unknownCount > 0) {
                    outWarnings.push_back(std::format("has {} humanoid bones whose names are not VRM 0.x humanoid bone names; they are ignored", unknownCount));
                }
                if (duplicateCount > 0) {
                    outWarnings.push_back(std::format("has {} humanoid bones whose name appears more than once; only the first one is used", duplicateCount));
                }
            }
        }
        if (const JsonValue* firstPerson = vrm.Find("firstPerson"); firstPerson != nullptr && firstPerson->IsObject()) {
            result.m_hasFirstPerson = true;
        }
        result.m_blendShapeGroups = ReadBlendShapeGroups(vrm, outWarnings);
        ReadSecondaryAnimation(vrm, nodeCount, result, outWarnings);
        result.m_materialProperties = ReadMaterialProperties(vrm);
        return result;
    }

    const JsonValue* FindVrmaExtension(const JsonValue& root) {
        const JsonValue* extensions = root.Find("extensions");
        if (extensions == nullptr || !extensions->IsObject()) {
            return nullptr;
        }
        const JsonValue* vrma = extensions->Find("VRMC_vrm_animation");
        return vrma != nullptr && vrma->IsObject() ? vrma : nullptr;
    }

    VrmaExtension ReadVrmaExtension(const JsonValue& extension, std::size_t nodeCount, std::vector<std::string>& outWarnings) {
        VrmaExtension result;
        if (const JsonValue* humanoid = extension.Find("humanoid"); humanoid != nullptr && humanoid->IsObject()) {
            ReadVrm1HumanBones(*humanoid, nodeCount, result.m_humanBones, outWarnings);
        }
        // expressions: preset と custom の { 名前: { node } }（そのノードの translation の X が重み）
        if (const JsonValue* expressions = extension.Find("expressions"); expressions != nullptr && expressions->IsObject()) {
            std::size_t invalidCount = 0;
            for (const std::string_view kind : { std::string_view("preset"), std::string_view("custom") }) {
                const JsonValue* list = expressions->Find(kind);
                const JsonObject* members = list != nullptr ? list->FindObject() : nullptr;
                if (members == nullptr) {
                    continue;
                }
                for (const JsonMember& member : *members) {
                    const std::optional<std::uint32_t> node = TryGetIndex(member.m_value.IsObject() ? member.m_value.Find("node") : nullptr);
                    if (member.m_key.empty() || !node.has_value() || *node >= nodeCount) {
                        ++invalidCount;
                        continue;
                    }
                    result.m_expressions.push_back({ member.m_key, *node });
                }
            }
            if (invalidCount > 0) {
                outWarnings.push_back(std::format("has {} expressions whose node is not a node of the file; they are ignored", invalidCount));
            }
        }
        // lookAt: 読まない（問 V4 (a)）。ノードは骨のトラックにしないために覚える
        if (const JsonValue* lookAt = extension.Find("lookAt"); lookAt != nullptr && lookAt->IsObject()) {
            result.m_hasLookAt = true;
            const std::optional<std::uint32_t> node = TryGetIndex(lookAt->Find("node"));
            result.m_lookAtNode = node.has_value() && *node < nodeCount ? static_cast<std::int32_t>(*node) : -1;
        }
        return result;
    }

    const JsonValue* FindVrm1Extension(const JsonValue& root) {
        const JsonValue* extensions = root.Find("extensions");
        if (extensions == nullptr || !extensions->IsObject()) {
            return nullptr;
        }
        const JsonValue* vrm = extensions->Find("VRMC_vrm");
        return vrm != nullptr && vrm->IsObject() ? vrm : nullptr;
    }

    Vrm0Extension ReadVrm1Extension(const JsonValue& vrm, const JsonValue& root, std::vector<std::string>& outWarnings) {
        Vrm0Extension result;
        result.m_isVrm1 = true;
        const JsonValue* nodes = root.Find("nodes");
        const std::size_t nodeCount = nodes != nullptr && nodes->IsArray() ? nodes->GetSize() : 0;
        // meta: 1.0 の欄を 0.x の欄に写す（資産の窓とプロジェクトの窓の題名・作者・ライセンスと、Info の 1 行）
        if (const JsonValue* meta = vrm.Find("meta"); meta != nullptr && meta->IsObject()) {
            VrmMeta& out = result.m_meta;
            const auto allow = [meta](std::string_view key) { return std::string(meta->GetMemberBool(key, false) ? "Allow" : "Disallow"); };
            out.m_title = ReadString(*meta, "name");
            out.m_version = ReadString(*meta, "version");
            out.m_author = JoinStrings(meta->Find("authors"));
            out.m_contactInformation = ReadString(*meta, "contactInformation");
            out.m_reference = JoinStrings(meta->Find("references"));
            out.m_allowedUserName = ReadString(*meta, "avatarPermission");
            out.m_violentUsageName = allow("allowExcessivelyViolentUsage");
            out.m_sexualUsageName = allow("allowExcessivelySexualUsage");
            out.m_commercialUsageName = ReadString(*meta, "commercialUsage");
            out.m_licenseName = ReadString(*meta, "licenseUrl");
            out.m_otherLicenseUrl = ReadString(*meta, "otherLicenseUrl");
        }
        // humanoid: humanBones は { 1.0 の名前: { node } } のオブジェクト（ファイルの順に読む）
        if (const JsonValue* humanoid = vrm.Find("humanoid"); humanoid != nullptr && humanoid->IsObject()) {
            ReadVrm1HumanBones(*humanoid, nodeCount, result.m_humanBones, outWarnings);
        }
        // expressions: preset と custom を、名前の順でなくファイルの順に読む（並びは、読み手が preset の順に並べ直す。9m7）
        if (const JsonValue* expressions = vrm.Find("expressions"); expressions != nullptr && expressions->IsObject()) {
            std::size_t badBindCount = 0;
            std::size_t badValueCount = 0;
            for (const std::string_view kind : { std::string_view("preset"), std::string_view("custom") }) {
                const JsonValue* list = expressions->Find(kind);
                const JsonObject* members = list != nullptr ? list->FindObject() : nullptr;
                if (members == nullptr) {
                    continue;
                }
                for (const JsonMember& member : *members) {
                    if (!member.m_value.IsObject() || member.m_key.empty()) {
                        continue;
                    }
                    result.m_blendShapeGroups.push_back(ReadVrm1Expression(member.m_value, member.m_key, root, badBindCount, badValueCount));
                }
            }
            if (badBindCount > 0) {
                outWarnings.push_back(std::format("has {} expression morph target binds whose node has no mesh, or whose index or weight is not usable; they are ignored", badBindCount));
            }
            if (badValueCount > 0) {
                outWarnings.push_back(std::format("has {} expression material binds whose material, type or target value is not usable; they are ignored", badValueCount));
            }
        }
        // 一人称の視点と視線は読まない（問 V4 の (a)。呼ぶ側が Info に 1 行出す）
        result.m_hasFirstPerson = vrm.Find("firstPerson") != nullptr || vrm.Find("lookAt") != nullptr;
        // 揺れもの（VRMC_vrm と別の、根の拡張。9m8b）
        if (const JsonValue* extensions = root.Find("extensions"); extensions != nullptr && extensions->IsObject()) {
            if (const JsonValue* springBone = extensions->Find("VRMC_springBone"); springBone != nullptr && springBone->IsObject()) {
                result.m_springBone1 = ReadVrm1SpringBone(*springBone, nodeCount, outWarnings);
            }
        }
        return result;
    }

    std::vector<std::string_view> FindMissingRequiredHumanBones(std::span<const VrmHumanBone> bones) {
        std::vector<std::string_view> missing;
        for (const std::string_view required : kRequiredHumanBones) {
            if (std::ranges::none_of(bones, [required](const VrmHumanBone& bone) { return bone.m_bone == required; })) {
                missing.push_back(required);
            }
        }
        return missing;
    }

    float VrmMaterialProperties::GetFloat(std::string_view name, float fallback) const {
        for (const auto& [key, value] : m_floats) {
            if (key == name) {
                return value;
            }
        }
        return fallback;
    }

    std::array<float, 4> VrmMaterialProperties::GetVector(std::string_view name, const std::array<float, 4>& fallback) const {
        for (const auto& [key, value] : m_vectors) {
            if (key == name) {
                return value;
            }
        }
        return fallback;
    }

    std::optional<std::uint32_t> VrmMaterialProperties::TryGetTexture(std::string_view name) const {
        for (const auto& [key, value] : m_textures) {
            if (key == name) {
                return value;
            }
        }
        return std::nullopt;
    }

    bool VrmMaterialProperties::HasKeyword(std::string_view name) const { return std::ranges::find(m_keywords, name) != m_keywords.end(); }

    std::size_t GetVrmExpressionPresetRank(std::string_view vrm1Name) {
        for (std::size_t i = 0; i < kExpressionNames.size(); ++i) {
            if (kExpressionNames[i].second == vrm1Name) {
                return i;
            }
        }
        return kExpressionNames.size();
    }

    std::string_view ToVrm1ExpressionName(std::string_view presetName) {
        std::string lower(presetName);
        for (char& character : lower) {
            if (character >= 'A' && character <= 'Z') {
                character = static_cast<char>(character - 'A' + 'a');
            }
        }
        for (const auto& [name0, name1] : kExpressionNames) {
            if (lower == name0) {
                return name1;
            }
        }
        return {};
    }

    std::string DescribeVrmMeta(const VrmMeta& meta) {
        return std::format("title '{}', author '{}', version '{}', license {} {}, allowed users {}, commercial use {}, violent use {}, sexual use {}, other permission {}",
            meta.m_title, meta.m_author, meta.m_version, ValueOrNone(meta.m_licenseName), ValueOrNone(meta.m_otherLicenseUrl), ValueOrNone(meta.m_allowedUserName),
            ValueOrNone(meta.m_commercialUsageName), ValueOrNone(meta.m_violentUsageName), ValueOrNone(meta.m_sexualUsageName), ValueOrNone(meta.m_otherPermissionUrl));
    }
} // namespace Engine
