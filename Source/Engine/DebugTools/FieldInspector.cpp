#include "Engine/DebugTools/FieldInspector.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Engine/DebugTools/EditorDragDrop.h"
#include "Engine/Graphics/Material.h"
#include "Engine/Scene/Reflection/FieldReferences.h"
#include "Engine/Scene/Reflection/FieldValue.h"
#include "Engine/Scene/Reflection/MaterialFields.h"
#include "Engine/Utility/Math/EulerAngles.h"
#include "Engine/Utility/Math/MathConstants.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "ThirdParty/imgui/imgui.h"

namespace Engine {
    namespace {
        constexpr const char* kNumberFormat = "%.3f"; ///< 数の欄の書式（ImGuiDebugGui と SceneDebugPanel の Transform と同じ）
        constexpr ImGuiColorEditFlags kColorEditFlags = ImGuiColorEditFlags_NoPicker | ImGuiColorEditFlags_NoOptions | ImGuiColorEditFlags_NoDragDrop |
            ImGuiColorEditFlags_Float | ImGuiColorEditFlags_DisplayRGB | ImGuiColorEditFlags_InputRGB; ///< 色の欄（ImGuiDebugGui と同じ）

        /// @brief 欄のラベル（言語で選ぶ。ラベルが無ければ欄の名前）。
        [[nodiscard]] const char* GetLabel(const FieldInfo& field, DebugLanguage language) {
            if (field.m_label.empty()) {
                return field.m_name.c_str();
            }
            return SelectDebugText(language, field.m_label.c_str(), field.m_labelEnglish.c_str());
        }

        /// @brief ImGui のラベルの、見せる所（"##" の前。"<日本語>###<英語>" の "###" から後は ID なので見せない）。
        [[nodiscard]] std::string_view GetVisibleLabel(const char* label) {
            const std::string_view text(label);
            return text.substr(0, text.find("##"));
        }

        /// @brief 色の欄か（アルファを出すかによらない）。
        [[nodiscard]] bool IsColorDisplay(const FieldInfo& field) { return field.m_display == FieldDisplay::Color || field.m_display == FieldDisplay::ColorRgb; }

        /// @brief 種類 kind の既定の値（Optional を入れたとき、配列に足したとき）。
        [[nodiscard]] JsonValue MakeDefaultValue(const FieldInfo& field, FieldKind kind) {
            switch (kind) {
            case FieldKind::Bool: return JsonValue(false);
            case FieldKind::Int:
            case FieldKind::UInt:
            case FieldKind::Float:
            case FieldKind::Enum:
                if (!field.m_enumItems.empty()) {
                    return JsonValue(field.m_enumItems.front().m_value);
                }
                return JsonValue(field.m_hasRange ? std::clamp(0.0, field.m_min, field.m_max) : 0.0); // 受け付ける範囲に収める（読み込みと同じ確かめに通るように）
            case FieldKind::Vector2: return FieldValueTraits<Vector2>::ToJson(Vector2(), nullptr);
            case FieldKind::Vector3: return FieldValueTraits<Vector3>::ToJson(Vector3(), nullptr);
            case FieldKind::Vector4:
                return FieldValueTraits<Vector4>::ToJson(IsColorDisplay(field) ? Vector4(1.0f, 1.0f, 1.0f, 1.0f) : Vector4(), nullptr);
            case FieldKind::Quaternion: return FieldValueTraits<Quaternion>::ToJson(Quaternion(), nullptr);
            case FieldKind::String:
            case FieldKind::WString: return JsonValue(std::string());
            case FieldKind::Struct: return JsonValue::MakeObject();
            case FieldKind::Optional: return JsonValue(nullptr);
            case FieldKind::Array: return JsonValue::MakeArray();
            case FieldKind::Asset:
            case FieldKind::Object: return JsonValue(nullptr);
            }
            return JsonValue(nullptr);
        }

        /// @brief ドラッグの範囲（DragRange があればそれ、無ければ受け付ける範囲。どちらも無ければ無し。エンジン化の E2 ⓪）。持っている単位。
        [[nodiscard]] std::optional<std::pair<double, double>> FindDragBounds(const FieldInfo& field) {
            if (field.m_hasDragRange) {
                return std::pair<double, double>(field.m_dragMin, field.m_dragMax);
            }
            // 受け付ける範囲は、両方の端があるときだけドラッグに使う（片側だけの範囲は、ImGui の Drag に渡せない）
            if (field.m_hasRange && std::isfinite(field.m_min) && std::isfinite(field.m_max)) {
                return std::pair<double, double>(field.m_min, field.m_max);
            }
            return std::nullopt;
        }

        /// @brief 数の範囲（ImGui の Drag の min と max と、範囲で止める印）。範囲が無ければ両方 0。
        struct DragRange final {
            float m_min = 0.0f;
            float m_max = 0.0f;
            ImGuiSliderFlags m_flags = ImGuiSliderFlags_None;
        };

        [[nodiscard]] DragRange MakeDragRange(const FieldInfo& field, double scale) {
            const std::optional<std::pair<double, double>> bounds = FindDragBounds(field);
            if (!bounds.has_value()) {
                return {};
            }
            return { static_cast<float>(bounds->first * scale), static_cast<float>(bounds->second * scale), ImGuiSliderFlags_AlwaysClamp };
        }

        /// @brief 長さ count の float の配列を、値の JSON（数の配列）から読む（足りなければ 0）。
        void ReadFloats(const JsonValue& value, float* out, std::size_t count) {
            for (std::size_t i = 0; i < count; ++i) {
                const JsonValue* element = value.IsArray() ? value.At(i) : nullptr;
                out[i] = element != nullptr && element->IsNumber() ? static_cast<float>(element->GetNumber()) : 0.0f;
            }
        }

        [[nodiscard]] JsonValue WriteFloats(const float* values, std::size_t count) {
            JsonValue array = JsonValue::MakeArray();
            for (std::size_t i = 0; i < count; ++i) {
                array.Add(values[i]);
            }
            return array;
        }

        [[nodiscard]] bool IsAllFinite(const float* values, std::size_t count) {
            return std::all_of(values, values + count, [](float value) { return std::isfinite(value); });
        }

        /// @brief std::string を ImGui の文字の欄に渡すときの、大きさを変える呼び返し（打った文字が入りきらないとき）。
        int ResizeStringCallback(ImGuiInputTextCallbackData* data) {
            if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
                auto* text = static_cast<std::string*>(data->UserData);
                text->resize(static_cast<std::size_t>(data->BufTextLen));
                data->Buf = text->data();
            }
            return 0;
        }
    } // namespace

    namespace {
        /// @brief プレハブの値と違う欄の字の色（Unity の上書きの印に近い、明るい青）。
        constexpr ImVec4 kOverriddenFieldColor(0.45f, 0.75f, 1.0f, 1.0f);
    } // namespace

    bool FieldInspector::Show(const FieldList& fields, void* object, DebugLanguage language, IFieldReferenceResolver* resolver) {
        bool isChanged = false;
        std::string currentGroup;
        // プレハブの値と違う欄（この 1 回だけ。中の Material の欄の表には当てない。エンジン化の E2 ⑥）
        const std::vector<std::string> overriddenFields = std::exchange(m_overriddenFields, {});
        const std::function<void(const std::string&)> revertOverride = std::exchange(m_revertOverride, nullptr);
        std::optional<std::string> revertedField;
        for (const FieldInfo& field : fields.m_fields) {
            if (!field.IsVisible(object)) {
                continue;
            }
            if (field.m_group != currentGroup) {
                currentGroup = field.m_group;
                if (!currentGroup.empty()) {
                    ImGui::SeparatorText(SelectDebugText(language, field.m_group.c_str(), field.m_groupEnglish.c_str()));
                }
            }
            ImGui::PushID(field.m_name.c_str());
            ImGui::BeginDisabled(field.m_isReadOnly || field.m_isInspectorReadOnly);
            JsonValue value = field.GetValue(object, resolver);
            m_resolver = resolver;
            m_canDropReference = resolver != nullptr && !field.m_isReadOnly && !field.m_isInspectorReadOnly;
            m_didDropReference = false;
            const bool isOverridden = std::ranges::find(overriddenFields, field.m_name) != overriddenFields.end();
            if (isOverridden) {
                ImGui::PushStyleColor(ImGuiCol_Text, kOverriddenFieldColor);
            }
            const bool isEdited = DrawValue(field, field.m_kind, GetLabel(field, language), value, language);
            if (isOverridden) {
                ImGui::PopStyleColor();
                if (revertOverride && ImGui::BeginPopupContextItem("PrefabOverrideMenu")) {
                    if (ImGui::MenuItem(SelectDebugText(language, "プレハブの値に戻す###Revert to prefab", "Revert to prefab"))) {
                        revertedField = field.m_name;
                    }
                    ImGui::EndPopup();
                }
            }
            if (isEdited) {
                if (m_didDropReference) {
                    // 資産を手放すと、このフレームに積んだ描画の要求が困るので、次のフレームの頭で入れる（ApplyPendingReference）
                    m_pendingReference = PendingReference{ &field, object, std::move(value) };
                }
                else {
                    isChanged = field.TrySetValue(object, value, nullptr, resolver) || isChanged;
                }
            }
            m_resolver = nullptr;
            if (!field.m_tooltip.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("%s", SelectDebugText(language, field.m_tooltip.c_str(), field.m_tooltipEnglish.c_str()));
            }
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        // 戻すのは、欄を出し終えてから（出している途中で値を替えない）
        if (revertedField && revertOverride) {
            revertOverride(*revertedField);
            isChanged = true;
        }
        return isChanged;
    }

    bool FieldInspector::DrawValue(const FieldInfo& field, FieldKind kind, const char* label, JsonValue& value, DebugLanguage language) {
        // 列挙と、番号を選ぶ欄（項目のある整数と数）は選ぶ欄にする
        if (!field.m_enumItems.empty() && (kind == FieldKind::Enum || kind == FieldKind::Int || kind == FieldKind::UInt || kind == FieldKind::Float)) {
            std::vector<const char*> items;
            items.reserve(field.m_enumItems.size());
            int current = -1;
            const auto number = value.IsNumber() ? static_cast<std::int64_t>(value.GetNumber()) : 0;
            for (std::size_t i = 0; i < field.m_enumItems.size(); ++i) {
                const FieldEnumItem& item = field.m_enumItems[i];
                items.push_back(SelectDebugText(language, item.m_label.c_str(), item.m_labelEnglish.c_str()));
                if (item.m_value == number) {
                    current = static_cast<int>(i);
                }
            }
            int edited = current;
            if (!ImGui::Combo(label, &edited, items.data(), static_cast<int>(items.size())) || edited == current || edited < 0) {
                return false;
            }
            value = JsonValue(field.m_enumItems[static_cast<std::size_t>(edited)].m_value);
            return true;
        }
        switch (kind) {
        case FieldKind::Bool: {
            bool isChecked = value.GetBool();
            if (!ImGui::Checkbox(label, &isChecked)) {
                return false;
            }
            value = JsonValue(isChecked);
            return true;
        }
        case FieldKind::Int:
        case FieldKind::UInt:
        case FieldKind::Enum: {
            // 整数は型の範囲と欄の範囲の狭い方で止める（ドラッグの量が小さすぎると動かないので、0.1 未満は 0.2 にする）
            const bool isSigned = kind != FieldKind::UInt;
            const double typeMin = static_cast<double>(field.m_integerMin);
            const double typeMax = static_cast<double>(field.m_integerMax);
            const std::optional<std::pair<double, double>> bounds = FindDragBounds(field);
            const double min = bounds.has_value() ? std::max(bounds->first, typeMin) : typeMin;
            const double max = bounds.has_value() ? std::min(bounds->second, typeMax) : typeMax;
            const float speed = field.m_speed < 0.1f ? 0.2f : field.m_speed;
            if (isSigned) {
                auto edited = static_cast<std::int64_t>(value.GetNumber());
                const auto lo = static_cast<std::int64_t>(min);
                const auto hi = static_cast<std::int64_t>(max);
                if (!ImGui::DragScalar(label, ImGuiDataType_S64, &edited, speed, &lo, &hi, nullptr, ImGuiSliderFlags_AlwaysClamp)) {
                    return false;
                }
                value = JsonValue(edited);
            }
            else {
                auto edited = static_cast<std::uint64_t>(std::max(value.GetNumber(), 0.0));
                const auto lo = static_cast<std::uint64_t>(std::max(min, 0.0));
                const auto hi = static_cast<std::uint64_t>(max);
                if (!ImGui::DragScalar(label, ImGuiDataType_U64, &edited, speed, &lo, &hi, nullptr, ImGuiSliderFlags_AlwaysClamp)) {
                    return false;
                }
                value = JsonValue(static_cast<std::int64_t>(edited));
            }
            return true;
        }
        case FieldKind::Float: {
            const bool isAngle = field.m_display == FieldDisplay::Angle;
            // 度とラジアンの行き来は、TypeBuilder の Angle の範囲と同じ倍精度の π で行う（float の π だと、範囲の端の度がラジアンで端を少し越え、検査で断られる）
            const double scale = isAngle ? 180.0 / std::numbers::pi : 1.0;
            const DragRange range = MakeDragRange(field, scale);
            float edited = static_cast<float>(value.GetNumber() * scale);
            const char* format = isAngle ? SelectDebugText(language, "%.2f 度", "%.2f deg") : kNumberFormat;
            if (!ImGui::DragFloat(label, &edited, field.m_speed, range.m_min, range.m_max, format, range.m_flags) || !std::isfinite(edited)) {
                return false;
            }
            value = JsonValue(static_cast<double>(edited) / scale);
            return true;
        }
        case FieldKind::Vector2:
        case FieldKind::Vector3:
        case FieldKind::Vector4: {
            const std::size_t count = kind == FieldKind::Vector2 ? 2 : (kind == FieldKind::Vector3 ? 3 : 4);
            float edited[4] = {};
            ReadFloats(value, edited, count);
            bool isEdited = false;
            if (IsColorDisplay(field) && count >= 3) {
                // ColorRgb の Vector4 は RGB だけを直し、アルファは今の値のまま保つ
                const bool hasAlpha = count == 4 && field.m_display == FieldDisplay::Color;
                isEdited = hasAlpha ? ImGui::ColorEdit4(label, edited, kColorEditFlags | ImGuiColorEditFlags_AlphaBar) : ImGui::ColorEdit3(label, edited, kColorEditFlags);
                // 色は範囲があれば範囲に、無ければ 0〜1 に収める（今の色の欄と同じ）
                const std::optional<std::pair<double, double>> bounds = FindDragBounds(field);
                const float lo = bounds.has_value() ? static_cast<float>(bounds->first) : 0.0f;
                const float hi = bounds.has_value() ? static_cast<float>(bounds->second) : 1.0f;
                const std::size_t editedCount = hasAlpha ? count : 3;
                for (std::size_t i = 0; i < editedCount; ++i) {
                    edited[i] = std::clamp(edited[i], lo, hi);
                }
            }
            else {
                const DragRange range = MakeDragRange(field, 1.0);
                isEdited = count == 2   ? ImGui::DragFloat2(label, edited, field.m_speed, range.m_min, range.m_max, kNumberFormat, range.m_flags)
                           : count == 3 ? ImGui::DragFloat3(label, edited, field.m_speed, range.m_min, range.m_max, kNumberFormat, range.m_flags)
                                        : ImGui::DragFloat4(label, edited, field.m_speed, range.m_min, range.m_max, kNumberFormat, range.m_flags);
            }
            if (!isEdited || !IsAllFinite(edited, count)) {
                return false;
            }
            value = WriteFloats(edited, count);
            return true;
        }
        case FieldKind::Quaternion: return DrawQuaternion(field, label, value);
        case FieldKind::String:
        case FieldKind::WString: return DrawText(label, value);
        case FieldKind::Struct: return DrawStruct(field, label, value, language);
        case FieldKind::Optional: return DrawOptional(field, label, value, language);
        case FieldKind::Array: return DrawArray(field, label, value, language);
        case FieldKind::Asset:
        case FieldKind::Object: return DrawReference(field, kind, label, value, language);
        }
        return false;
    }

    bool FieldInspector::ApplyPendingReference(IFieldReferenceResolver& resolver) {
        if (!m_pendingReference) {
            return false;
        }
        const PendingReference pending = std::move(*m_pendingReference);
        m_pendingReference.reset();
        return pending.m_field->TrySetValue(pending.m_object, pending.m_value, nullptr, &resolver);
    }

    bool FieldInspector::DrawReference(const FieldInfo& field, FieldKind kind, const char* label, JsonValue& value, DebugLanguage language) {
        // 資産は参照の文字（相対パスか builtin:、フォントとシェーダーは短い JSON）、物は物の名前。無しは、コードで作った資産（ファイルに書けない物）も同じに見える
        std::string text;
        if (value.IsNull()) {
            text = kind == FieldKind::Asset ? SelectDebugText(language, "無し（かコードで作った資産）", "None (or an asset made by code)") : SelectDebugText(language, "無し", "None");
        }
        else if (kind == FieldKind::Object && m_resolver != nullptr) {
            text = m_resolver->DescribeObjectReference(value);
        }
        else if (value.IsString()) {
            text = std::string(value.GetString());
        }
        else {
            text = WriteJson(value, JsonWriteStyle::Compact);
        }
        ImGui::LabelText(label, "%s", text.c_str());
        // Scene の中の Material（"#m<番号>"）は、右クリックで Material の資産にできる（エンジン化の E2 ⑤）
        if (kind == FieldKind::Asset && field.m_assetKind == AssetKind::Material && value.IsString() && value.GetString().starts_with("#m") && m_saveMaterialAsAsset &&
            m_resolver != nullptr && m_canDropReference && ImGui::BeginPopupContextItem("MaterialMenu")) {
            if (ImGui::MenuItem(SelectDebugText(language, "Material を資産として保存###Save material as asset", "Save material as asset"))) {
                if (const std::shared_ptr<const void> asset = m_resolver->ReadAssetReference(AssetKind::Material, value)) {
                    m_saveMaterialAsAsset(std::const_pointer_cast<Material>(std::static_pointer_cast<const Material>(asset)));
                }
            }
            ImGui::EndPopup();
        }
        // プロジェクトの窓（資産）と階層（物）から引っ張って置く
        const char* const payloadType = kind == FieldKind::Object ? kEditorObjectPayload : FindEditorAssetPayload(field.m_assetKind);
        const bool canDrop = m_canDropReference && payloadType != nullptr && ImGui::BeginDragDropTarget();
        // Material の欄は、指している Material の値を下に出す（置く先の枠は、ラベルの行のすぐ後で調べる）
        const auto drawMaterial = [&]() {
            if (kind == FieldKind::Asset && field.m_assetKind == AssetKind::Material && !value.IsNull()) {
                DrawMaterialFields(value, language);
            }
        };
        if (!canDrop) {
            drawMaterial();
            return false;
        }
        bool isDropped = false;
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(payloadType)) {
            std::string reference(static_cast<const char*>(payload->Data), static_cast<std::size_t>(payload->DataSize));
            // データの絵で読んでいた欄は、置き替えてもデータの絵のまま
            if (kind == FieldKind::Asset && field.m_assetKind == AssetKind::Texture && value.IsString() && value.GetString().ends_with("?data")) {
                reference += "?data";
            }
            value = JsonValue(std::move(reference));
            m_didDropReference = true;
            isDropped = true;
        }
        ImGui::EndDragDropTarget();
        drawMaterial();
        return isDropped;
    }

    void FieldInspector::DrawMaterialFields(const JsonValue& reference, DebugLanguage language) {
        if (m_resolver == nullptr || m_materialDepth > 0) {
            return;
        }
        // 参照の口から Material を引く（Scene の中の Material は、この口が今のフレームに書いた "#m<番号>" の表から。資産は AssetManager のキャッシュから）
        const std::shared_ptr<const void> asset = m_resolver->ReadAssetReference(AssetKind::Material, reference);
        if (asset == nullptr || !ImGui::TreeNodeEx(SelectDebugText(language, "Material の値###Material values", "Material values"), ImGuiTreeNodeFlags_None)) {
            return;
        }
        // 中の欄の Show は、今の欄の印（口、置けるか、置いたか）を使うので、出し終えたら戻す
        IFieldReferenceResolver* const resolver = m_resolver;
        const bool canDropReference = m_canDropReference;
        const bool didDropReference = m_didDropReference;
        if (m_materialShown) {
            m_materialShown(std::const_pointer_cast<Material>(std::static_pointer_cast<const Material>(asset)));
        }
        ++m_materialDepth;
        auto* material = const_cast<void*>(asset.get());
        static_cast<void>(Show(GetMaterialFields(), material, language, resolver));
        --m_materialDepth;
        m_resolver = resolver;
        m_canDropReference = canDropReference;
        m_didDropReference = didDropReference;
        ImGui::TreePop();
    }

    bool FieldInspector::DrawQuaternion(const FieldInfo& field, const char* label, JsonValue& value) {
        Quaternion rotation;
        if (!FieldValueTraits<Quaternion>::FromJson(value, rotation, nullptr)) {
            rotation = Quaternion();
        }
        const ImGuiID id = ImGui::GetID(label);
        // 回している間は出していた度を保つ（毎フレーム四元数から読み直すと、(100, 20, 0) が (80, -160, 180) に飛ぶ）。それ以外は、出していた度に近い角で出す
        const auto found = m_rotationDegrees.find(id);
        Vector3 degrees;
        if (found != m_rotationDegrees.end() && m_activeRotationId == id) {
            degrees = found->second;
        }
        else {
            const Vector3 reference = found != m_rotationDegrees.end() ? Vector3(Math::ToRadians(found->second.x), Math::ToRadians(found->second.y), Math::ToRadians(found->second.z))
                                                                       : Vector3();
            const Vector3 radians = ToEulerNearest(rotation, reference);
            degrees = Vector3(Math::ToDegrees(radians.x), Math::ToDegrees(radians.y), Math::ToDegrees(radians.z));
        }
        float edited[3] = { degrees.x, degrees.y, degrees.z };
        const float speed = field.m_speed < 0.1f ? 0.5f : field.m_speed;
        const bool isEdited = ImGui::DragFloat3(label, edited, speed, 0.0f, 0.0f, "%.2f") && IsAllFinite(edited, 3);
        m_activeRotationId = ImGui::IsItemActive() ? id : (m_activeRotationId == id ? 0u : m_activeRotationId);
        if (isEdited) {
            degrees = Vector3(edited[0], edited[1], edited[2]);
            value = FieldValueTraits<Quaternion>::ToJson(Quaternion::FromEuler(Math::ToRadians(degrees.x), Math::ToRadians(degrees.y), Math::ToRadians(degrees.z)), nullptr);
        }
        m_rotationDegrees[id] = degrees;
        return isEdited;
    }

    bool FieldInspector::DrawText(const char* label, JsonValue& value) {
        const ImGuiID id = ImGui::GetID(label);
        // 打っている間は打ちかけの文字を持ち、欄を離れたときだけ入れる
        auto found = m_textBuffers.find(id);
        if (found == m_textBuffers.end()) {
            found = m_textBuffers.emplace(id, std::string(value.GetString())).first;
        }
        std::string& text = found->second;
        ImGui::InputText(label, text.data(), text.capacity() + 1, ImGuiInputTextFlags_CallbackResize, &ResizeStringCallback, &text);
        const bool isCommitted = ImGui::IsItemDeactivatedAfterEdit();
        const bool isActive = ImGui::IsItemActive();
        if (isCommitted) {
            value = JsonValue(text);
        }
        if (!isActive) {
            m_textBuffers.erase(id); // 次のフレームは、入れた後の値（か、外で変わった値）から読み直す
        }
        return isCommitted;
    }

    bool FieldInspector::DrawStruct(const FieldInfo& field, const char* label, JsonValue& value, DebugLanguage language) {
        if (field.m_struct == nullptr || !ImGui::TreeNodeEx(label, ImGuiTreeNodeFlags_DefaultOpen)) {
            return false;
        }
        if (!value.IsObject()) {
            value = JsonValue::MakeObject();
        }
        bool isChanged = false;
        for (const FieldInfo& sub : field.m_struct->m_fields) {
            ImGui::PushID(sub.m_name.c_str());
            ImGui::BeginDisabled(sub.m_isReadOnly || sub.m_isInspectorReadOnly);
            const JsonValue* member = value.Find(sub.m_name);
            JsonValue subValue = member != nullptr ? *member : MakeDefaultValue(sub, sub.m_kind);
            if (DrawValue(sub, sub.m_kind, GetLabel(sub, language), subValue, language)) {
                value.Set(sub.m_name, std::move(subValue));
                isChanged = true;
            }
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::TreePop();
        return isChanged;
    }

    bool FieldInspector::DrawOptional(const FieldInfo& field, const char* label, JsonValue& value, DebugLanguage language) {
        bool hasValue = !value.IsNull();
        bool isChanged = false;
        if (ImGui::Checkbox("##HasValue", &hasValue)) {
            value = hasValue ? MakeDefaultValue(field, field.m_elementKind) : JsonValue(nullptr);
            isChanged = true;
        }
        ImGui::SameLine();
        if (!hasValue) {
            const std::string_view visibleLabel = GetVisibleLabel(label);
            ImGui::TextDisabled("%.*s: %s", static_cast<int>(visibleLabel.size()), visibleLabel.data(), SelectDebugText(language, "（無し）", "(none)"));
            return isChanged;
        }
        return DrawValue(field, field.m_elementKind, label, value, language) || isChanged;
    }

    bool FieldInspector::DrawArray(const FieldInfo& field, const char* label, JsonValue& value, DebugLanguage language) {
        if (!value.IsArray()) {
            value = JsonValue::MakeArray();
        }
        const bool isOpen = ImGui::TreeNodeEx(label, ImGuiTreeNodeFlags_DefaultOpen);
        ImGui::SameLine();
        ImGui::TextDisabled("(%zu)", value.GetSize());
        if (!isOpen) {
            return false;
        }
        // 並べ替えと消すは、ループの後で 1 つだけ行う（並びを回しながら変えない）
        enum class ArrayAction : std::uint8_t { None, MoveUp, MoveDown, Remove };
        ArrayAction action = ArrayAction::None;
        std::size_t actionIndex = 0;
        bool isChanged = false;
        JsonArray elements = *value.FindArray();
        for (std::size_t i = 0; i < elements.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::SmallButton(SelectDebugText(language, "上###Up", "Up")) && i > 0) {
                action = ArrayAction::MoveUp;
                actionIndex = i;
            }
            ImGui::SameLine();
            if (ImGui::SmallButton(SelectDebugText(language, "下###Down", "Down")) && i + 1 < elements.size()) {
                action = ArrayAction::MoveDown;
                actionIndex = i;
            }
            ImGui::SameLine();
            if (ImGui::SmallButton(SelectDebugText(language, "消す###Remove", "Remove"))) {
                action = ArrayAction::Remove;
                actionIndex = i;
            }
            ImGui::SameLine();
            const std::string elementLabel = "[" + std::to_string(i) + "]";
            isChanged = DrawValue(field, field.m_elementKind, elementLabel.c_str(), elements[i], language) || isChanged;
            ImGui::PopID();
        }
        switch (action) {
        case ArrayAction::MoveUp:
            std::swap(elements[actionIndex - 1], elements[actionIndex]);
            isChanged = true;
            break;
        case ArrayAction::MoveDown:
            std::swap(elements[actionIndex], elements[actionIndex + 1]);
            isChanged = true;
            break;
        case ArrayAction::Remove:
            elements.erase(elements.begin() + static_cast<std::ptrdiff_t>(actionIndex));
            isChanged = true;
            break;
        case ArrayAction::None:
            break;
        }
        // 足すときは、最後の要素の写し（無ければ既定の値）を足す
        if (ImGui::SmallButton(SelectDebugText(language, "足す###Add", "Add"))) {
            elements.push_back(elements.empty() ? MakeDefaultValue(field, field.m_elementKind) : elements.back());
            isChanged = true;
        }
        ImGui::TreePop();
        if (isChanged) {
            value = JsonValue(std::move(elements));
        }
        return isChanged;
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
