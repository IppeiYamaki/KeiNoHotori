#include "Engine/Scene/DataScene.h"

#include <algorithm>
#include <format>
#include <string>
#include <utility>
#include <vector>

#include "Engine/Graphics/Resources/AssetDecoding.h"
#include "Engine/Graphics/Resources/AssetManager.h"
#include "Engine/Scene/Components/CameraComponent.h"
#include "Engine/Scene/Components/LightComponent.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Scene/SceneManager.h"
#include "Engine/Scene/Serialization/SceneFile.h"
#include "Engine/Utility/FileRead.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        // プレハブの編集の場面の、見るためのカメラと光の向き（ラジアン）
        constexpr float kHelperCameraPitch = 0.1745329f; // 10 度下を見る
        constexpr float kHelperLightPitch = 0.8726646f;  // 50 度
        constexpr float kHelperLightYaw = 0.5235988f;    // 30 度

        /// @brief JSON の Scene のファイルを scene に読み込む（読めない物は Warn。包みの違いは ReadSceneJson が Error を出す）。
        bool ReadInto(Scene& scene, const JsonValue& json, const std::filesystem::path& path) {
            SceneReadReport report;
            if (!ReadSceneJson(scene, json, report)) {
                ENGINE_LOG_ERROR(std::format("failed: the scene file {} cannot be read; the scene is left empty.", PathToUtf8(path)));
                return false;
            }
            if (!report.m_warnings.empty()) {
                ENGINE_LOG_WARN(std::format("Scene file {}: {} warning(s) while reading (first: {}).", PathToUtf8(path), report.m_warnings.size(), report.m_warnings.front()));
            }
            return true;
        }
    } // namespace

    DataScene::DataScene(std::filesystem::path path, std::optional<JsonValue> json, DataSceneKind kind) : m_path(std::move(path)), m_json(std::move(json)), m_kind(kind) {}

    void DataScene::OnLoad() {
        if (!m_json) {
            return; // 読めなかったファイル（Error は読んだ側が出してある）。空の Scene
        }
        if (m_kind == DataSceneKind::Scene) {
            static_cast<void>(ReadInto(*this, *m_json, m_path));
            return;
        }
        // プレハブの編集の場面: プレハブの物をそのまま作り、見るためのカメラと平行光源を足す（保存しない。細部 3）
        SceneReadReport report;
        if (!ReadPrefabJsonAsScene(*this, *m_json, report)) {
            ENGINE_LOG_ERROR(std::format("failed: the prefab file {} cannot be read; the scene is left empty.", PathToUtf8(m_path)));
            return;
        }
        GameObject& camera = CreateObject("(Prefab camera)");
        camera.GetTransform().SetLocalPosition(Vector3(0.0f, 2.0f, -6.0f));
        camera.GetTransform().SetLocalRotation(Quaternion::FromEuler(kHelperCameraPitch, 0.0f, 0.0f));
        camera.AddComponent<CameraComponent>();
        GameObject& light = CreateObject("(Prefab light)");
        light.GetTransform().SetLocalRotation(Quaternion::FromEuler(kHelperLightPitch, kHelperLightYaw, 0.0f));
        light.AddComponent<LightComponent>();
        m_helperObjects = { camera.GetHandle(), light.GetHandle() };
    }

    GameObject* DataScene::FindPrefabRoot() { return const_cast<GameObject*>(std::as_const(*this).FindPrefabRoot()); }

    const GameObject* DataScene::FindPrefabRoot() const {
        if (m_kind != DataSceneKind::Prefab) {
            return nullptr;
        }
        const GameObject* root = nullptr;
        for (const GameObject* object : GetObjects()) {
            if (object->IsPendingDestroy() || object->GetTransform().FindParent() != nullptr ||
                std::ranges::find(m_helperObjects, object->GetHandle()) != m_helperObjects.end()) {
                continue;
            }
            if (root != nullptr) {
                return nullptr; // 根が 2 つ以上
            }
            root = object;
        }
        return root;
    }

#if ENGINE_DEBUG_TOOLS
    std::unique_ptr<Scene> DataScene::CreateFreshCopy() const {
        if (m_kind == DataSceneKind::Prefab) {
            // プレハブの編集の場面は、プレハブの木を書いた写し（根が 1 つでなければ作り直せない）
            const GameObject* root = FindPrefabRoot();
            return root != nullptr ? std::make_unique<DataScene>(m_path, WritePrefabJson(*root), DataSceneKind::Prefab) : nullptr;
        }
        return std::make_unique<DataScene>(m_path, WriteSceneJson(*this));
    }
#endif

    std::optional<JsonValue> ReadSceneFile(const AssetManager& assets, const std::filesystem::path& path) {
        std::filesystem::path relative;
        std::filesystem::path key;
        if (!TryMakeAssetKey(path, relative, key)) {
            ENGINE_LOG_ERROR(std::format("failed: asset path must be relative and stay inside the asset folder ({}).", PathToUtf8(path)));
            return std::nullopt;
        }
        const std::filesystem::path fullPath = assets.GetProjectAssetRoot() / relative;
        const std::optional<std::string> text = TryReadFile(fullPath);
        if (!text) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the scene file ({}, {}).", PathToUtf8(path), PathToUtf8(fullPath)));
            return std::nullopt;
        }
        JsonParseError parseError;
        std::optional<JsonValue> json = TryParseJson(*text, &parseError);
        if (!json) {
            ENGINE_LOG_ERROR(std::format("failed: the scene file {} is not valid JSON ({}).", PathToUtf8(path), DescribeJsonParseError(parseError)));
        }
        return json;
    }

    bool LoadSceneFile(Scene& scene, const std::filesystem::path& path) {
        const std::optional<JsonValue> json = ReadSceneFile(scene.GetServices().GetAssetManager(), path);
        return json && ReadInto(scene, *json, path);
    }

    bool RequestSceneFile(SceneManager& sceneManager, AssetManager& assets, const std::filesystem::path& path) {
        std::optional<JsonValue> json = ReadSceneFile(assets, path);
        if (!json) {
            return false;
        }
        // ファイルの資産を裏で読み、読み終えてから切り替える（OnLoad が同期で読んで止まらないように。問 ④-1 の A）
        const std::vector<AssetRequest> requests = CollectSceneAssetRequests(*json);
        PreloadHandle preload = requests.empty() ? PreloadHandle() : assets.RequestPreload(requests);
        sceneManager.Request(std::make_unique<DataScene>(path, std::move(json)), std::move(preload));
        return true;
    }
} // namespace Engine
