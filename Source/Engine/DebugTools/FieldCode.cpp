#include "Engine/DebugTools/FieldCode.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <format>
#include <optional>
#include <string_view>
#include <utility>

#include "Engine/Scene/Component.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/Reflection/FieldJson.h"
#include "Engine/Scene/Reflection/FieldValue.h"
#include "Engine/Scene/Reflection/TypeRegistry.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Graphics/Material.h"
#include "Engine/Scene/Reflection/MaterialFields.h"
#include "Engine/Scene/Serialization/SceneFieldReferences.h"
#include "Engine/Utility/CodeLiteral.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        /// @brief UTF-8 の文を、C++ の文字列のリテラルにする（\、"、改行、復帰、タブを逃がす）。
        [[nodiscard]] std::string ToNarrowStringCodeLiteral(std::string_view text) {
            std::string literal = "\"";
            for (const char c : text) {
                switch (c) {
                case '\\': literal += "\\\\"; break;
                case '"': literal += "\\\""; break;
                case '\n': literal += "\\n"; break;
                case '\r': literal += "\\r"; break;
                case '\t': literal += "\\t"; break;
                default: literal += c; break;
                }
            }
            literal += "\"";
            return literal;
        }

        /// @brief code の {欄の名前} を、同じ物のその欄の値の式に置き換える（置き換えられない名前があれば空）。
        [[nodiscard]] std::string ExpandCodeTemplate(const FieldList& fields, const void* object, const std::string& code, IFieldReferenceResolver* resolver) {
            std::string result;
            std::size_t position = 0;
            while (position < code.size()) {
                const std::size_t open = code.find('{', position);
                if (open == std::string::npos) {
                    result += code.substr(position);
                    break;
                }
                const std::size_t close = code.find('}', open);
                if (close == std::string::npos) {
                    return {};
                }
                result += code.substr(position, open - position);
                const FieldInfo* field = fields.Find(std::string_view(code).substr(open + 1, close - open - 1));
                if (field == nullptr) {
                    return {};
                }
                const std::string literal = ToFieldCodeLiteral(*field, field->m_kind, field->GetValue(object, resolver));
                if (literal.empty()) {
                    return {};
                }
                result += literal;
                position = close + 1;
            }
            return result;
        }

        /// @brief 同じ行が無ければ足す（2 つ組のセッターを、2 つの欄が同じ形で持つため）。
        void AddUnique(std::vector<std::string>& lines, std::string line) {
            if (std::find(lines.begin(), lines.end(), line) == lines.end()) {
                lines.push_back(std::move(line));
            }
        }

        /// @brief 資産の参照を、Scene の OnLoad に貼れる読み込みの式にする（エンジン化の E2 ②）。
        /// @return Texture・Mesh・Motion・Sound・Font と Material の資産の参照だけ。null（無しか、参照にできない資産）とシェーダー・Scene の中の Material は空（コメントになる。
        ///         null を nullptr の式にすると、貼ったときにコードで作った資産を外してしまうため）
        [[nodiscard]] std::string ToAssetCodeLiteral(AssetKind kind, const JsonValue& value) {
            constexpr std::string_view kLoader = "GetServices().GetAssetManager().";
            if (kind == AssetKind::Font && value.IsObject()) {
                const std::optional<std::filesystem::path> family = TryUtf8ToPath(value.GetMemberString("family"));
                if (!family || family->empty()) {
                    return {};
                }
                const bool isBold = value.GetMemberString("weight") == "Bold";
                return std::format("{}LoadFont({}, Engine::FontWeight::{})", kLoader, ToWideStringCodeLiteral(family->native()), isBold ? "Bold" : "Normal");
            }
            if (!value.IsString()) {
                return {};
            }
            std::string_view path = value.GetString();
            switch (kind) {
            case AssetKind::Texture: {
                constexpr std::string_view kDataSuffix = "?data";
                if (path.ends_with(kDataSuffix)) {
                    path.remove_suffix(kDataSuffix.size());
                    return std::format("{}LoadTexture({}, Engine::TextureColorSpace::Data)", kLoader, ToNarrowStringCodeLiteral(path));
                }
                return std::format("{}LoadTexture({})", kLoader, ToNarrowStringCodeLiteral(path));
            }
            case AssetKind::Mesh: return std::format("{}LoadMesh({})", kLoader, ToNarrowStringCodeLiteral(path));
            case AssetKind::Motion: return std::format("{}LoadMotion({})", kLoader, ToNarrowStringCodeLiteral(path));
            case AssetKind::Sound: return std::format("{}LoadSound({})", kLoader, ToNarrowStringCodeLiteral(path));
            case AssetKind::Material:
                // Scene の中の Material（"#m<番号>"）は読み込みの式にできない（値はコメントの文に出す）
                return path.starts_with('#') ? std::string() : std::format("{}LoadMaterial({})", kLoader, ToNarrowStringCodeLiteral(path));
            default: return {};
            }
        }
    } // namespace

    std::string ToFieldCodeLiteral(const FieldInfo& field, FieldKind kind, const JsonValue& value) {
        switch (kind) {
        case FieldKind::Bool:
            return value.IsBool() ? ToCodeLiteral(value.GetBool()) : std::string();
        case FieldKind::Int:
            return value.IsNumber() ? std::to_string(static_cast<std::int64_t>(value.GetNumber())) : std::string();
        case FieldKind::UInt:
            return value.IsNumber() ? ToCodeLiteral(static_cast<std::uint32_t>(value.GetNumber())) : std::string();
        case FieldKind::Float:
            if (!value.IsNumber()) {
                return {};
            }
            return field.m_display == FieldDisplay::Angle ? ToAngleCodeLiteral(static_cast<float>(value.GetNumber())) : ToCodeLiteral(static_cast<float>(value.GetNumber()));
        case FieldKind::Vector2: {
            Vector2 v;
            return FieldValueTraits<Vector2>::FromJson(value, v, nullptr) ? ToCodeLiteral(v) : std::string();
        }
        case FieldKind::Vector3: {
            Vector3 v;
            return FieldValueTraits<Vector3>::FromJson(value, v, nullptr) ? ToCodeLiteral(v) : std::string();
        }
        case FieldKind::Vector4: {
            Vector4 v;
            return FieldValueTraits<Vector4>::FromJson(value, v, nullptr) ? ToCodeLiteral(v) : std::string();
        }
        case FieldKind::Quaternion: {
            Quaternion q;
            if (!FieldValueTraits<Quaternion>::FromJson(value, q, nullptr)) {
                return {};
            }
            return std::format("Engine::Quaternion({}, {}, {}, {})", ToCodeLiteral(q.x), ToCodeLiteral(q.y), ToCodeLiteral(q.z), ToCodeLiteral(q.w));
        }
        case FieldKind::Enum: {
            if (!value.IsNumber() || field.m_typeName.empty()) {
                return {};
            }
            const auto number = static_cast<std::int64_t>(value.GetNumber());
            if (const FieldEnumItem* item = field.FindEnumItem(number)) {
                return field.m_typeName + "::" + item->m_name; // 項目の名前は C++ の列挙子の名前にそろえる
            }
            return std::format("static_cast<{}>({})", field.m_typeName, number);
        }
        case FieldKind::String:
            return value.IsString() ? ToNarrowStringCodeLiteral(value.GetString()) : std::string();
        case FieldKind::WString: {
            std::wstring text;
            return FieldValueTraits<std::wstring>::FromJson(value, text, nullptr) ? ToWideStringCodeLiteral(text) : std::string();
        }
        case FieldKind::Optional:
            // 無しは std::nullopt、有りは中身の式（セッターは std::optional を受けるので、中身の式のまま渡せる）
            return value.IsNull() ? std::string("std::nullopt") : ToFieldCodeLiteral(field, field.m_elementKind, value);
        case FieldKind::Asset:
            return ToAssetCodeLiteral(field.m_assetKind, value);
        default:
            return {};
        }
    }

    void AppendFieldDebugCode(const FieldList& fields, const void* object, DebugCode& outCode, IFieldReferenceResolver* resolver) {
        for (const FieldInfo& field : fields.m_fields) {
            // 出ない欄（VisibleIf を満たさない欄。モーションの無い Animator のループなど）は、使っていない値なので書かない（保存はする。エンジン化の E2 ⓪）
            if (field.m_isReadOnly || !field.m_hasCodeLine || !field.IsVisible(object)) {
                continue;
            }
            const JsonValue value = field.GetValue(object, resolver);
            std::string call;
            if (!field.m_code.empty()) {
                if (field.m_code.find('{') != std::string::npos) {
                    call = ExpandCodeTemplate(fields, object, field.m_code, resolver);
                }
                else if (const std::string literal = ToFieldCodeLiteral(field, field.m_kind, value); !literal.empty()) {
                    call = field.m_code + "(" + literal + ")";
                }
            }
            if (!call.empty()) {
                AddUnique(field.m_isSaved ? outCode.m_calls : outCode.m_snapshotCalls, std::move(call));
            }
            else if (field.m_isSaved) {
                outCode.m_comments.push_back(field.m_name + " = " + WriteJson(ToFileFieldValue(field, value), JsonWriteStyle::Compact));
            }
        }
    }

    bool TryBuildComponentDebugCode(Component& component, DebugCode& outCode) {
        DebugCode ownCode;
        if (!component.TryBuildDebugCode(ownCode)) {
            return false;
        }
        DebugCode code;
        const ComponentTypeRegistration* registration = TypeRegistry::FindComponent(component.GetTypeId());
        if (registration != nullptr && registration->m_fields != nullptr) {
            // 資産と物の欄は、この Scene と AssetManager の口で参照の文字にする（エンジン化の E2 ②）
            SceneFieldReferences references(component.GetScene(), &component.GetScene().GetServices().GetAssetManager());
            AppendFieldDebugCode(*registration->m_fields, registration->m_toConstObject(component), code, &references);
            // 欄が指した Scene の中の Material の値は、Material の欄の表から、Material のセッターの呼び出しの文にする（Material を作るか直すコードに写す。エンジン化の E2 ③）
            for (std::size_t i = 0; i < references.GetSceneMaterials().size(); ++i) {
                const std::shared_ptr<Material> material = references.GetSceneMaterials()[i];
                DebugCode materialCode;
                AppendFieldDebugCode(GetMaterialFields(), material.get(), materialCode, &references);
                const std::string subject = std::format("Material {}: ", SceneFieldReferences::FormatSceneMaterialReference(i));
                for (const std::string& call : materialCode.m_calls) {
                    code.m_comments.push_back(subject + call);
                }
                for (const std::string& comment : materialCode.m_comments) {
                    code.m_comments.push_back(subject + comment);
                }
            }
        }
        code.m_calls.insert(code.m_calls.end(), ownCode.m_calls.begin(), ownCode.m_calls.end());
        code.m_snapshotCalls.insert(code.m_snapshotCalls.end(), ownCode.m_snapshotCalls.begin(), ownCode.m_snapshotCalls.end());
        code.m_comments.insert(code.m_comments.end(), ownCode.m_comments.begin(), ownCode.m_comments.end());
        outCode = std::move(code);
        return true;
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
