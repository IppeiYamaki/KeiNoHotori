#include "Engine/DebugTools/MaterialEditRecorder.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <format>
#include <optional>
#include <string_view>
#include <utility>

#include "Engine/DebugTools/EditorCommands.h"
#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Resources/AssetManager.h"
#include "Engine/Scene/GameObjectHandle.h"
#include "Engine/Scene/Reflection/FieldJson.h"
#include "Engine/Scene/Reflection/MaterialFields.h"
#include "Engine/Scene/Serialization/MaterialFile.h"
#include "Engine/Utility/Json.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        /// @brief 命令の名前に出す、Material の名前（ファイルの名前から .material.json を除いた物）。
        [[nodiscard]] std::string MakeMaterialName(const std::filesystem::path& path) {
            std::string name = PathToUtf8(path.filename());
            constexpr std::string_view kSuffix = ".material.json";
            if (name.size() > kSuffix.size() && name.ends_with(kSuffix)) {
                name.resize(name.size() - kSuffix.size());
            }
            return name;
        }
    } // namespace

    void MaterialEditRecorder::Track(AssetManager& assets, const std::shared_ptr<Material>& material) {
        if (material == nullptr) {
            return;
        }
        const bool isTracked = std::ranges::any_of(m_entries, [&](const Entry& entry) { return entry.m_material.lock() == material; });
        if (isTracked) {
            return;
        }
        const JsonValue reference = assets.FindAssetReference(AssetKind::Material, material.get());
        if (!reference.IsString()) {
            return; // 資産でない（Scene の中の Material）
        }
        const std::optional<std::filesystem::path> path = TryUtf8ToPath(reference.GetString());
        if (!path) {
            return;
        }
        m_entries.push_back({ *path, material, MakeValueText(assets, *material), &assets });
    }

    std::size_t MaterialEditRecorder::Commit(EditorCommandHistory& history, std::string_view label, std::string_view labelEnglish) {
        std::size_t count = 0;
        for (Entry& entry : m_entries) {
            const std::shared_ptr<Material> material = entry.m_material.lock();
            if (material == nullptr) {
                continue;
            }
            std::string after = MakeValueText(*entry.m_assets, *material);
            if (after == entry.m_before) {
                continue;
            }
            const std::string name = MakeMaterialName(entry.m_path);
            const auto apply = [assets = entry.m_assets, path = entry.m_path, weak = entry.m_material](const std::string& text) {
                static_cast<void>(ApplyValueText(*assets, path, weak, text));
                return GameObjectHandle{}; // 選んでいる物は替えない
            };
            history.Push({ std::format("{}（{}）", label, name), std::format("{} {}", labelEnglish, name),
                [apply, before = std::move(entry.m_before)](Scene&) { return apply(before); }, [apply, after = std::move(after)](Scene&) { return apply(after); } });
            ++count;
        }
        m_entries.clear();
        return count;
    }

    std::string MaterialEditRecorder::MakeValueText(AssetManager& assets, const Material& material) {
        AssetFieldReferences references(assets);
        return WriteJson(WriteMaterialFields(material, &references), JsonWriteStyle::Compact);
    }

    bool MaterialEditRecorder::ApplyValueText(AssetManager& assets, const std::filesystem::path& path, const std::weak_ptr<Material>& fallback, const std::string& text) {
        std::shared_ptr<Material> material = fallback.lock();
        if (material == nullptr) {
            for (const auto& [livePath, live] : assets.CollectMaterialAssets()) {
                if (livePath == path) {
                    material = live;
                    break;
                }
            }
        }
        if (material == nullptr) {
            ENGINE_LOG_WARN(std::format("Undo: the material {} is not loaded now, so its values were not changed.", PathToUtf8(path)));
            return false;
        }
        const std::optional<JsonValue> json = TryParseJson(text);
        if (!json || !json->IsObject()) {
            ENGINE_LOG_WARN(std::format("Undo: the values of the material {} could not be read, so they were not changed.", PathToUtf8(path)));
            return false;
        }
        AssetFieldReferences references(assets);
        static_cast<void>(ReadFieldsFromJson(GetMaterialFields(), material.get(), *json, std::format("Undo {}", PathToUtf8(path)), &references));
        return true;
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
