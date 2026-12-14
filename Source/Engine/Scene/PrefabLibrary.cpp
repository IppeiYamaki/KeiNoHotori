#include "Engine/Scene/PrefabLibrary.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <optional>
#include <utility>

#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Resources/AssetManager.h"
#include "Engine/Scene/DataScene.h"
#include "Engine/Scene/Serialization/MaterialFile.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        /// @brief 覚える鍵（/ 区切りの、英字を小文字にしたパス）。
        [[nodiscard]] std::string MakeKey(const std::filesystem::path& path) {
            std::string key = WideToUtf8(path.lexically_normal().generic_wstring());
            std::ranges::transform(key, key.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
            return key;
        }
    } // namespace

    PrefabLibrary::PrefabLibrary(AssetManager& assets) : m_assets(&assets) {}

    PrefabLibrary::~PrefabLibrary() = default;

    std::shared_ptr<const PrefabAsset> PrefabLibrary::Load(const std::filesystem::path& path) {
        if (const auto found = m_prefabs.find(MakeKey(path)); found != m_prefabs.end()) {
            return found->second;
        }
        std::optional<JsonValue> json = ReadSceneFile(*m_assets, path);
        if (!json) {
            return nullptr; // Error は ReadSceneFile が出してある
        }
        return LoadFromJson(path, std::move(*json));
    }

    std::shared_ptr<const PrefabAsset> PrefabLibrary::LoadFromJson(const std::filesystem::path& path, JsonValue json) {
        const std::string name = PathToUtf8(path);
        const JsonValue* version = json.Find("version");
        if (!json.IsObject() || json.GetMemberString("format") != kPrefabFileFormat || version == nullptr || !version->IsNumber() || version->GetInt() < 1) {
            ENGINE_LOG_ERROR(std::format("failed: {} is not a prefab file (format \"{}\").", name, kPrefabFileFormat));
            return nullptr;
        }
        if (version->GetInt() > kPrefabFileVersion) {
            ENGINE_LOG_ERROR(std::format("failed: the prefab file {} has the version {}, newer than this build reads ({}).", name, version->GetInt(), kPrefabFileVersion));
            return nullptr;
        }
        const JsonValue* data = json.Find("data");
        const JsonValue* objects = data != nullptr ? data->Find("objects") : nullptr;
        if (objects == nullptr || !objects->IsArray()) {
            ENGINE_LOG_ERROR(std::format("failed: the prefab file {} has no \"objects\" array.", name));
            return nullptr;
        }
        std::size_t rootCount = 0;
        for (std::size_t i = 0; i < objects->GetSize(); ++i) {
            const JsonValue* parent = objects->At(i)->Find("parent");
            rootCount += parent == nullptr || parent->IsNull() ? 1 : 0;
        }
        if (rootCount != 1) {
            ENGINE_LOG_ERROR(std::format("failed: the prefab file {} must have exactly one root object (it has {}).", name, rootCount));
            return nullptr;
        }
        auto asset = std::make_shared<PrefabAsset>();
        asset->m_path = WideToUtf8(path.lexically_normal().generic_wstring());
        // プレハブの中の Material（置いた物どうしで共有する。シェーダーとテクスチャは AssetManager から）
        if (const JsonValue* materials = data->Find("materials"); materials != nullptr && materials->IsArray()) {
            AssetFieldReferences references(*m_assets);
            for (std::size_t i = 0; i < materials->GetSize(); ++i) {
                const JsonValue* fields = materials->At(i)->Find("fields");
                asset->m_materials.push_back(fields != nullptr && fields->IsObject()
                        ? CreateMaterialFromFields(*fields, references, std::format("Prefab {} material #m{}", name, i + 1))
                        : nullptr);
            }
        }
        asset->m_json = std::move(json);
        std::shared_ptr<const PrefabAsset> result = std::move(asset);
        m_prefabs[MakeKey(path)] = result;
        return result;
    }

    void PrefabLibrary::Forget(const std::filesystem::path& path) { m_prefabs.erase(MakeKey(path)); }
} // namespace Engine
