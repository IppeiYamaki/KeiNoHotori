#include "Engine/Scene/Scene.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <functional>
#include <limits>
#include <unordered_set>
#include <utility>

#include "Engine/Graphics/Resources/AssetPreload.h"
#include "Engine/Platform/Time.h"
#include "Engine/Render/DebugDraw.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Scene/Components/CameraComponent.h"
#include "Engine/Scene/Components/FireLightComponent.h"
#include "Engine/Scene/Components/FogVolumeComponent.h"
#include "Engine/Scene/Components/LightComponent.h"
#include "Engine/Scene/Components/SkyComponent.h"
#include "Engine/Scene/Components/WaterSprayComponent.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/PrefabLibrary.h"
#include "Engine/Scene/Serialization/SceneFile.h"
#include "Engine/Scene/ViewportInfo.h"
#include "Engine/Scene/IRenderable.h"
#include "Engine/Scene/QualitySettings.h"
#include "Engine/Scene/SceneManager.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Scene/World.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        // 雷の光（天気の見た目の w4。どれも自分で決めた値）
        constexpr Vector3 kLightningColor(0.75f, 0.8f, 1.0f); ///< 雷の光の色（見た目の色。青白い）
        constexpr float kLightningSunBoost = 1.5f;            ///< 平行光源に足す強さ（明るさ 1 のとき）
        constexpr float kLightningAmbientBoost = 0.4f;        ///< 環境光に足す強さ
        constexpr float kLightningLightHeight = 40.0f;        ///< 点光源を地面の点から上げる高さ（m）
        constexpr float kLightningLightIntensity = 40.0f;     ///< 点光源の強さ
        constexpr float kLightningLightRange = 150.0f;        ///< 点光源の届く範囲（m）
        constexpr float kLightningBoltWidth = 0.8f;           ///< 稲妻の帯の幅（m）
        constexpr float kLightningBoltIntensity = 30.0f;      ///< 稲妻の帯の明るさ（HDR。ブルームで光る）

        /// @brief object と、その子孫すべてを、親が子より先に来る順で outObjects に足す。足し済みのものは飛ばす。
        void CollectWithDescendants(GameObject& object, std::unordered_set<GameObject*>& visited, std::vector<GameObject*>& outObjects) {
            if (!visited.insert(&object).second) {
                return;
            }
            outObjects.push_back(&object);
            for (Transform* child : object.GetTransform().GetChildren()) {
                CollectWithDescendants(child->GetGameObject(), visited, outObjects);
            }
        }

        /// @brief 物の ID の乱数の列の種（std::random_device の 2 回分）。
        [[nodiscard]] std::uint64_t MakeObjectIdSeed() {
            std::random_device device;
            return (static_cast<std::uint64_t>(device()) << 32) ^ static_cast<std::uint64_t>(device());
        }
    } // namespace

    Scene::Scene() : m_objectIdRandom(MakeObjectIdSeed()) {}

    Scene::~Scene() {
        m_isUnloading = true;
        DestroyAllObjects();
    }

    GameObject* Scene::Instantiate(const std::filesystem::path& prefabPath, Transform* parent) {
        const std::shared_ptr<const PrefabAsset> asset = GetServices().GetPrefabs().Load(prefabPath);
        return asset != nullptr ? InstantiatePrefab(*this, *asset, parent) : nullptr;
    }

    GameObject& Scene::CreateObject(std::string name) {
        ENGINE_ASSERT(m_isLoaded, "CreateObject can be used only while the scene is loaded (from OnLoad).");
        std::uint32_t index = 0;
        if (!m_freeSlots.empty()) {
            index = m_freeSlots.back();
            m_freeSlots.pop_back();
        }
        else {
            index = static_cast<std::uint32_t>(m_slots.size());
            m_slots.emplace_back();
        }
        Slot& slot = m_slots[index];
        slot.m_object = std::make_unique<GameObject>(GameObject::ConstructionKey{}, *this, GameObjectHandle(m_sceneId, index, slot.m_generation), std::move(name));
        GameObject& created = *slot.m_object;
        created.m_sequence = ++m_lastObjectSequence; // Component を呼ぶ順の鍵（作られた順。DOD-1 の ④）
        // 保存と参照に使う ID（乱数。0 と、この Scene のほかの物の ID は引き直す。エンジン化の E2 ①）
        ObjectId id(m_objectIdRandom());
        while (!id.IsValid() || m_objectsById.contains(id)) {
            id = ObjectId(m_objectIdRandom());
        }
        created.m_id = id;
        m_objectsById.emplace(id, &created);
        m_pendingObjects.push_back(&created);
        AddRootTransform(created.GetTransform());
        m_hasPendingChanges = true;
        return created;
    }

    void Scene::Destroy(GameObjectHandle handle) {
        if (GameObject* object = Resolve(handle)) {
            Destroy(*object);
        }
    }

    void Scene::Destroy(GameObject& gameObject) {
        ENGINE_ASSERT(gameObject.m_scene == this, "The GameObject belongs to another scene.");
        if (gameObject.m_scene != this || gameObject.m_isPendingDestroy) {
            return;
        }
        gameObject.m_isPendingDestroy = true;
        m_pendingDestroyObjects.push_back(&gameObject);
    }

    GameObject* Scene::Resolve(GameObjectHandle handle) { return FindObject(handle); }

    const GameObject* Scene::Resolve(GameObjectHandle handle) const { return FindObject(handle); }

    void Scene::ReassignNewObjectId(GameObject& gameObject) {
        ENGINE_ASSERT(gameObject.m_scene == this, "The GameObject belongs to another scene.");
        ObjectId id(m_objectIdRandom());
        while (!id.IsValid() || m_objectsById.contains(id)) {
            id = ObjectId(m_objectIdRandom());
        }
        m_objectsById.erase(gameObject.m_id);
        gameObject.m_id = id;
        m_objectsById.emplace(id, &gameObject);
    }

    GameObject* Scene::FindById(ObjectId id) {
        const auto it = m_objectsById.find(id);
        return it != m_objectsById.end() ? it->second : nullptr;
    }

    const GameObject* Scene::FindById(ObjectId id) const {
        const auto it = m_objectsById.find(id);
        return it != m_objectsById.end() ? it->second : nullptr;
    }

    bool Scene::TrySetObjectId(GameObject& gameObject, ObjectId id) {
        ENGINE_ASSERT(gameObject.m_scene == this, "The GameObject belongs to another scene.");
        if (!id.IsValid()) {
            return false;
        }
        if (gameObject.m_id == id) {
            return true;
        }
        if (m_objectsById.contains(id)) {
            return false;
        }
        m_objectsById.erase(gameObject.m_id);
        gameObject.m_id = id;
        m_objectsById.emplace(id, &gameObject);
        return true;
    }

    GameObject* Scene::FindByName(std::string_view name) {
        return FindObjectIf([name](const GameObject& object) { return object.GetName() == name; });
    }

    const GameObject* Scene::FindByName(std::string_view name) const {
        return FindObjectIf([name](const GameObject& object) { return object.GetName() == name; });
    }

    std::vector<GameObject*> Scene::GetObjects() {
        std::vector<GameObject*> objects;
        objects.reserve(m_objects.size() + m_pendingObjects.size());
        objects.insert(objects.end(), m_objects.begin(), m_objects.end());
        objects.insert(objects.end(), m_pendingObjects.begin(), m_pendingObjects.end());
        return objects;
    }

    std::vector<const GameObject*> Scene::GetObjects() const {
        std::vector<const GameObject*> objects;
        objects.reserve(m_objects.size() + m_pendingObjects.size());
        objects.insert(objects.end(), m_objects.begin(), m_objects.end());
        objects.insert(objects.end(), m_pendingObjects.begin(), m_pendingObjects.end());
        return objects;
    }

    std::vector<GameObject*> Scene::GetRootObjects() {
        CompactRootTransforms();
        std::vector<GameObject*> objects;
        objects.reserve(m_rootTransforms.size());
        for (Transform* transform : m_rootTransforms) {
            objects.push_back(&transform->GetGameObject());
        }
        return objects;
    }

    std::vector<const GameObject*> Scene::GetRootObjects() const {
        CompactRootTransforms();
        std::vector<const GameObject*> objects;
        objects.reserve(m_rootTransforms.size());
        for (const Transform* transform : m_rootTransforms) {
            objects.push_back(&transform->GetGameObject());
        }
        return objects;
    }

    void Scene::AddRootTransform(Transform& transform) {
        CompactRootTransforms(); // 自分の古い行（親を持って外した印の行）を先に詰める（同じ物が 2 回並ばないように）
        m_rootTransforms.push_back(&transform);
    }

    void Scene::MarkRootTransformRemoved() {
        // 並びからは、次に並びを読むときにまとめて詰める（読み込みで物の数だけ外しても、物の数の 2 乗にならないように）
        ++m_removedRootCount;
    }

    void Scene::CompactRootTransforms() const {
        if (m_removedRootCount == 0) {
            return;
        }
        std::erase_if(m_rootTransforms, [](const Transform* transform) { return transform->FindParent() != nullptr; });
        m_removedRootCount = 0;
    }

    std::size_t Scene::GetRootIndex(const Transform& transform) const {
        CompactRootTransforms();
        const auto found = std::find(m_rootTransforms.begin(), m_rootTransforms.end(), &transform);
        return found != m_rootTransforms.end() ? static_cast<std::size_t>(found - m_rootTransforms.begin()) : 0;
    }

    void Scene::SetRootIndex(Transform& transform, std::size_t index) {
        CompactRootTransforms();
        const auto found = std::find(m_rootTransforms.begin(), m_rootTransforms.end(), &transform);
        if (found == m_rootTransforms.end()) {
            return;
        }
        m_rootTransforms.erase(found);
        m_rootTransforms.insert(m_rootTransforms.begin() + static_cast<std::ptrdiff_t>(std::min(index, m_rootTransforms.size())), &transform);
    }

    const EngineServices& Scene::GetServices() const {
        ENGINE_ASSERT(m_services != nullptr, "The scene is not loaded.");
        return *m_services;
    }

    void Scene::SetUiCanvasSettings(const UiCanvasSettings& settings) {
        const bool isUsable = IsValidUiCanvasSettings(settings);
        ENGINE_ASSERT(isUsable, "UI canvas settings need a finite positive reference resolution and a match within [0, 1].");
        if (!isUsable) {
            return;
        }
        m_uiCanvasSettings = settings;
    }

    void Scene::RequestScene(std::unique_ptr<Scene> scene) {
        ENGINE_ASSERT(m_world != nullptr, "The scene is not loaded.");
        if (m_world == nullptr) {
            return;
        }
        m_world->GetSceneManager().Request(std::move(scene));
    }

    void Scene::RequestScene(std::unique_ptr<Scene> scene, PreloadHandle preload) {
        ENGINE_ASSERT(m_world != nullptr, "The scene is not loaded.");
        if (m_world == nullptr) {
            return;
        }
        m_world->GetSceneManager().Request(std::move(scene), std::move(preload));
    }

    void Scene::Load(World& world, const EngineServices& services, std::uint32_t sceneId) {
        ENGINE_ASSERT(!m_isLoaded, "The scene is already loaded.");
        m_world = &world;
        m_services = &services;
        m_sceneId = sceneId;
        m_isLoaded = true;
        OnLoad();
    }

    void Scene::Unload() {
        if (!m_isLoaded) {
            return;
        }
        m_isUnloading = true;
        OnUnload();
        DestroyAllObjects();
        // 全体の濡れの値と口（雨、水面、しぶきを聞く口）は Scene ごとの値なので、下ろすときに既定に戻す（同じ Scene を読み直したときに口が重ならない。濡れの仕組みの wt1）
        m_wetness = WetnessSystem{};
        // 天気の値も Scene ごとの値なので、晴れに戻す（天気の見た目の w1）
        m_weather = WeatherSystem{};
        m_isUnloading = false;
        m_isLoaded = false;
        m_sceneId = 0;
        m_services = nullptr;
        m_world = nullptr;
    }

    void Scene::StartIfNeeded() {
        // まだ OnStart を呼んでいない物の列だけを回す（DOD-1 の ④。前は全部の GameObject の全部の Component を毎フレーム見た）。呼ぶ順は、GameObject の
        // 作られた順 → 付けた順（前と同じ）。列は回す間に変わらない（OnStart の中の CreateObject と AddComponent は、フレームの区切りで登録する）。
        // 途中の OnStart で無効にされた物は、m_isRunning が false になるので呼ばない（有効に戻るまで列に残る）
        PrepareComponentList(ComponentListKind::Start);
        std::vector<Component*>& items = m_componentLists[static_cast<std::size_t>(ComponentListKind::Start)].m_items;
        bool hasStarted = false;
        for (std::size_t i = 0; i < items.size(); ++i) {
            Component* const component = items[i];
            if (component != nullptr && component->m_isRunning && !component->m_hasStarted) {
                component->m_hasStarted = true;
                component->RecordReadyStep();
                component->OnStart();
                hasStarted = true;
            }
        }
        // 始まった物を列から外す（跡は次に回す前に詰める）
        if (hasStarted) {
            for (std::size_t i = 0; i < items.size(); ++i) {
                if (items[i] != nullptr && items[i]->m_hasStarted) {
                    RemoveFromComponentList(m_componentLists[static_cast<std::size_t>(ComponentListKind::Start)], ComponentListKind::Start, *items[i]);
                }
            }
        }
    }

    void Scene::FixedUpdate(float fixedDeltaTime) {
        CallComponents(ComponentListKind::FixedUpdate, [fixedDeltaTime](Component& component) { component.FixedUpdate(fixedDeltaTime); });
    }

    void Scene::Update(float deltaTime) {
        OnUpdate(deltaTime);
        CallComponents(ComponentListKind::Update, [deltaTime](Component& component) { component.Update(deltaTime); });
    }

    void Scene::LateUpdate(float deltaTime) {
        // 天気の雨を、Wetness の Component が LateUpdate で読む前に、濡れの仕組みへ渡す（天気の見た目の w1）
        m_weather.Update(deltaTime, m_wetness);
        CallComponents(ComponentListKind::LateUpdate, [deltaTime](Component& component) { component.LateUpdate(deltaTime); });
    }

    void Scene::ResumeCoroutines(float deltaTime, float unscaledDeltaTime) {
        // 登録した後に初めてコルーチンを持った物を、段の頭で列に入れる（段の途中で列を変えない。今の段で始めたコルーチンは、このフレームには動かないので、
        // 次の段からでよい）
        for (Component* const component : std::exchange(m_pendingCoroutineOwners, {})) {
            if (component->m_listPositions[static_cast<std::size_t>(ComponentListKind::Coroutines)] == kNotInComponentList) {
                AddToComponentList(m_componentLists[static_cast<std::size_t>(ComponentListKind::Coroutines)], ComponentListKind::Coroutines, *component);
            }
        }
        const std::uint64_t frameIndex = m_frameIndex;
        CallComponents(ComponentListKind::Coroutines,
            [deltaTime, unscaledDeltaTime, frameIndex](Component& component) { component.ResumeCoroutines(deltaTime, unscaledDeltaTime, frameIndex); });
    }

    void Scene::FlushPending() {
        // 反映の中で新しく予約されたものも、予約がなくなるまで繰り返して反映する（何段の入れ子でも、同じ区切りで反映する）
        for (int passCount = 0; m_hasPendingChanges || !m_pendingDestroyObjects.empty(); ++passCount) {
            if (passCount == kMaxFlushPassCount) {
                ENGINE_LOG_WARN("did not settle. The remaining changes are applied at the next frame boundary.");
                return;
            }
            FlushCreatedObjectsAndComponents();
            DestroyPendingObjects();
        }
    }

    void Scene::FlushCreatedObjectsAndComponents() {
        if (!m_hasPendingChanges) {
            return;
        }
        m_hasPendingChanges = false;
        for (GameObject* const object : m_pendingObjects) {
            object->m_isListed = true;
        }
        m_objects.insert(m_objects.end(), m_pendingObjects.begin(), m_pendingObjects.end());
        m_pendingObjects.clear();
        // Component の追加か削除の予約がある GameObject だけを、作られた順に反映する（DOD-1 の ⑤。前は一覧の全部の GameObject を回した）。
        // 前と同じ周と順にするため、反映の中（OnDestroy）で予約された物は、まだ回していない後ろの物（作られた順が今より後で、一覧にある物）なら同じ周で、
        // そうでなければ（前の物と、この周の中で作られた物）次の周で反映する
        std::vector<GameObject*> deferred;
        std::uint64_t lastSequence = 0;
        while (!m_flushQueue.empty()) {
            std::ranges::pop_heap(m_flushQueue, std::ranges::greater{}, &GameObject::m_sequence);
            GameObject* const object = m_flushQueue.back();
            m_flushQueue.pop_back();
            if (!object->m_isListed || object->m_sequence <= lastSequence) {
                deferred.push_back(object);
                continue;
            }
            object->m_isFlushQueued = false;
            lastSequence = object->m_sequence;
            object->FlushPending();
        }
        for (GameObject* const object : deferred) {
            m_flushQueue.push_back(object);
            std::ranges::push_heap(m_flushQueue, std::ranges::greater{}, &GameObject::m_sequence);
        }
        // 外した Component の跡を、区切りの終わりに詰める（区切りの途中の OnDestroy では、GetComponents が跡を飛ばす）
        CompactRegistries();
    }

    const CameraComponent* Scene::FindRenderCamera() const {
        // 動いているもののうち、優先度が最大のもの（同じなら先に登録されたもの）
        const CameraComponent* camera = nullptr;
        for (const CameraComponent* candidate : GetComponents<CameraComponent>()) {
            if (candidate->IsReadyToUpdate() && (camera == nullptr || candidate->GetPriority() > camera->GetPriority())) {
                camera = candidate;
            }
        }
        return camera;
    }

    void Scene::CollectRender(RenderFrame& frame) {
        frame.m_mainView = RenderView{};
        frame.m_light = LightData{};

        // カメラ: 描くカメラ（動いているもののうち、優先度が最大のもの。同じなら先に登録されたもの）
        const CameraComponent* camera = FindRenderCamera();
        if (camera != nullptr) {
            // 縦横比は画面の大きさ（Release は窓のクライアント領域、Debug は Game の窓の的。8c-1）から
            const ViewportInfo& viewport = GetServices().GetViewport();
            const int width = viewport.m_width;
            const int height = viewport.m_height;
            const float aspect = width > 0 && height > 0 ? static_cast<float>(width) / static_cast<float>(height) : 1.0f;
            frame.m_mainView = camera->BuildView(aspect);
            // 空: カメラと同じ GameObject の SkyComponent が動いていれば、その値を入れる（無いか止まっていれば off で、背景は消す色の 1 色）
            const SkyComponent* sky = camera->GetGameObject().FindComponent<SkyComponent>();
            if (sky != nullptr && sky->IsReadyToUpdate()) {
                frame.m_mainView.m_sky = sky->BuildSkySettings();
            }
            frame.m_mainView.m_hasCamera = true; // デバッグのギズモが、カメラの無いフレームを見分ける
            m_hasWarnedNoCamera = false;
        }
        else if (!m_hasWarnedNoCamera) {
            ENGINE_LOG_WARN("No active CameraComponent in the scene.");
            m_hasWarnedNoCamera = true;
        }

        // 平行光源: 動いている Directional のうち最初の 1 つ。LightComponent が動いているのに Directional が無ければ、平行光源の光と環境光を 0 にし、
        // 影を落とさない（置いた光だけで照らす）。LightComponent が 1 つも動いていない場面は、既定の LightData のまま
        bool hasActiveLight = false;
        bool hasDirectional = false;
        for (const LightComponent* light : std::as_const(*this).GetComponents<LightComponent>()) {
            if (!light->IsReadyToUpdate()) {
                continue;
            }
            hasActiveLight = true;
            if (light->GetType() == LightType::Directional) {
                frame.m_light = light->BuildLightData();
                hasDirectional = true;
                break;
            }
        }
        if (hasActiveLight && !hasDirectional) {
            frame.m_light.m_color = Vector4(0.0f, 0.0f, 0.0f, 1.0f);
            frame.m_light.m_ambientColor = Vector4(0.0f, 0.0f, 0.0f, 1.0f);
            frame.m_light.m_shouldCastShadows = false;
        }

        // 点光源とスポット: 動いている物を全部、登録の順に詰める（数の上限は無い。視点ごとに届く光だけに絞るのは RenderSystem::Draw。9e5a）。
        // 列は RenderFrame が持ち、フレームをまたいで確保した分を使い回す
        frame.m_punctualLights.clear();
        for (const LightComponent* light : std::as_const(*this).GetComponents<LightComponent>()) {
            if (!light->IsReadyToUpdate() || light->GetType() == LightType::Directional) {
                continue;
            }
            frame.m_punctualLights.push_back(light->BuildPunctualLightData());
        }

        // 雷（天気の見た目の w4）: 明るさの曲線を平行光源と環境光に足し、地面の点の上に点光源を 1 つ足し、帯を出す間は折れ線を入れる
        frame.m_lightning.m_pointCount = 0;
        if (const float flash = m_weather.GetLightningFlash(); flash > 0.0f) {
            const Vector3 color = ToShaderColor(kLightningColor);
            const Vector4 boost(color.x * flash, color.y * flash, color.z * flash, 0.0f);
            frame.m_light.m_color = frame.m_light.m_color + boost * kLightningSunBoost;
            frame.m_light.m_ambientColor = frame.m_light.m_ambientColor + boost * kLightningAmbientBoost;
            frame.m_light.m_ambientBoost = boost * kLightningAmbientBoost; // 空から作る環境の光が on のフレームは、シェーダーが環境の拡散にこれを足す
            PunctualLightData light;
            light.m_position = m_weather.GetLightningGroundPoint() + Vector3(0.0f, kLightningLightHeight, 0.0f);
            light.m_color = color * (flash * kLightningLightIntensity);
            light.m_range = kLightningLightRange;
            light.m_isDistanceFadeEnabled = false;
            frame.m_punctualLights.push_back(light);
            if (m_weather.IsLightningBoltVisible()) {
                std::array<Vector3, WeatherSystem::kLightningBoltPointCount> points{};
                WeatherSystem::BuildLightningBolt(m_weather.GetLightningGroundPoint(), m_weather.GetLightningSeed(), points);
                std::copy(points.begin(), points.end(), frame.m_lightning.m_points.begin());
                frame.m_lightning.m_pointCount = static_cast<std::uint32_t>(points.size());
                frame.m_lightning.m_width = kLightningBoltWidth;
                frame.m_lightning.m_color = color * kLightningBoltIntensity;
            }
        }

        // 天気の粒（雨と雪。天気の見た目の w2）: 強さと風と降る場所（列は使い回す）
        WeatherParticleSettings& weatherParticles = frame.m_weatherParticles;
        weatherParticles.m_rainIntensity = m_weather.GetRainIntensity();
        weatherParticles.m_snowIntensity = m_weather.GetSnowIntensity();
        weatherParticles.m_wind = m_weather.GetWindDirection() * m_weather.GetWindStrength();
        weatherParticles.m_areas.clear();
        weatherParticles.m_emberSources.clear();
        weatherParticles.m_spraySources.clear();
        // 水しぶき（R の水しぶき）: 出どころ（カメラから遠い物は外す。線への最短の距離が近い 64 個を選ぶのは WeatherParticlePass）
        for (const WaterSprayComponent* spray : std::as_const(*this).GetComponents<WaterSprayComponent>()) {
            if (spray->IsReadyToUpdate()) {
                spray->AppendRenderData(frame.m_mainView.m_position, weatherParticles.m_spraySources);
            }
        }
        // 燃える火の光（天気の見た目の w5）: まとまりごとの点光源と、火の粉の出どころ
        const double fireTime = Time::GetTotalTime();
        for (const FireLightComponent* fire : std::as_const(*this).GetComponents<FireLightComponent>()) {
            if (fire->IsReadyToUpdate()) {
                fire->AppendRenderData(fireTime, frame.m_punctualLights, weatherParticles.m_emberSources);
            }
        }
        for (std::size_t i = 0; i < m_weather.GetAreaCount(); ++i) {
            const WeatherArea& area = m_weather.GetArea(i);
            weatherParticles.m_areas.push_back(WeatherParticleArea{ area.m_center.x, area.m_center.z, area.m_radius, area.m_edgeWidth, area.m_intensity,
                area.m_kind == WeatherAreaKind::Snow, area.m_ceilingHeight });
        }

        // 霧: 天気の高さの霧と、動いている霧の箱（登録の順。視点ごとに近い箱を選ぶのは RenderSystem::Draw。天気の見た目の w3）。列は使い回す
        frame.m_fog.m_density = m_weather.GetFogDensity();
        frame.m_fog.m_baseHeight = m_weather.GetFogBaseHeight();
        frame.m_fog.m_heightFalloff = m_weather.GetFogHeightFalloff();
        frame.m_fog.m_maxDistance = m_weather.GetFogMaxDistance();
        frame.m_fog.m_tint = m_weather.GetFogTint();
        frame.m_fog.m_volumes.clear();
        for (const FogVolumeComponent* volume : std::as_const(*this).GetComponents<FogVolumeComponent>()) {
            FogVolumeData data;
            if (volume->IsReadyToUpdate() && volume->GetDensity() > 0.0f && volume->BuildFogVolumeData(data)) {
                frame.m_fog.m_volumes.push_back(data);
            }
        }

        // LOD の段を選ぶ視点（メインの視点。MeshRenderer::Submit が、同じ物の LodGroup の段を、積むときに選ぶ。LodGroup だけを別に回すと、物ごとに散らばった
        // LodGroup・GameObject・Transform をもう一度読むことになり、2 万個で 3 ms 余り重かった。DOD-2a の ③）。品質の偏りは settings.json の graphics.lodBias
        // （EngineServices::GetQualitySettings。Debug の窓の「描画」のつまみで変わる）
        bool isLodViewFrozen = false;
#if ENGINE_DEBUG_TOOLS
        // Debug の「LOD の視点を止める」の間は、前の視点を使い続ける（カメラがあった視点だけ。DOD-2 の ⑫b）
        isLodViewFrozen = frame.m_isLodViewFrozen && m_lodSelectionView.m_hasCamera;
#endif
        if (!isLodViewFrozen) {
            m_lodSelectionView = LodSelectionView{ frame.m_mainView.m_hasCamera, frame.m_mainView.m_position, frame.m_mainView.m_projection.Get(1, 1),
                GetServices().GetQualitySettings().m_lodBias };
        }

        // 描画の要求
        for (const Component* component : m_renderables.m_items) {
            if (component != nullptr && component->IsReadyToUpdate()) {
                component->m_renderable->Submit(frame.m_queue);
            }
        }

#if ENGINE_DEBUG_TOOLS
        // デバッグの線: 描画の要求と同じく、OnStart が済んで動いている Component だけ
        DebugDraw& debugDraw = GetServices().GetDebugDraw();
        if (debugDraw.IsEnabled()) {
            for (std::size_t i = 0; i < m_objects.size(); ++i) {
                m_objects[i]->NotifyReadyComponents([&debugDraw](const Component& component) { component.OnDebugDraw(debugDraw); });
            }
        }
#endif
    }

    void Scene::RegisterComponent(Component& component) {
        const std::uint32_t index = component.m_typeId.GetValue();
        if (index >= m_componentTable.size()) {
            m_componentTable.resize(static_cast<std::size_t>(index) + 1);
        }
        component.m_registrationOrder = ++m_lastRegistrationOrder;
        // 登録簿（登録の順。外すときは覚えた位置を跡にし、区切りの終わりに詰める。DOD-1 の ⑤）
        AddToComponentList(m_componentTable[index], ComponentListKind::Type, component);
        if (component.m_renderable != nullptr) {
            AddToComponentList(m_renderables, ComponentListKind::Renderable, component);
        }
        // 呼ぶ列（DOD-1 の ④）: OnStart の待ちと、型が上書きした毎フレームの関数の列と、登録の前にコルーチンを持った物（OnAwake の中の StartCoroutine）の列
        const auto addToCallList = [this, &component](ComponentListKind kind) { AddToComponentList(m_componentLists[static_cast<std::size_t>(kind)], kind, component); };
        addToCallList(ComponentListKind::Start);
        if ((component.m_callbackFlags & kComponentCallbackFixedUpdate) != 0) {
            addToCallList(ComponentListKind::FixedUpdate);
        }
        if ((component.m_callbackFlags & kComponentCallbackUpdate) != 0) {
            addToCallList(ComponentListKind::Update);
        }
        if ((component.m_callbackFlags & kComponentCallbackLateUpdate) != 0) {
            addToCallList(ComponentListKind::LateUpdate);
        }
        if (component.m_coroutines != nullptr) {
            addToCallList(ComponentListKind::Coroutines);
        }
    }

    void Scene::UnregisterComponent(Component& component) {
        // 全部を破棄するときは、登録簿をまとめて空にしてから解放するので、1 つずつ外さない
        if (m_isUnloading) {
            return;
        }
        // どの列も、覚えた位置を跡にするだけ（列を探さない。前は登録簿を std::erase で探し、壊す物の数 × 物の数かかった。DOD-1 の ⑤）
        const std::uint32_t index = component.m_typeId.GetValue();
        if (index < m_componentTable.size()) {
            RemoveFromComponentList(m_componentTable[index], ComponentListKind::Type, component);
        }
        RemoveFromComponentList(m_renderables, ComponentListKind::Renderable, component);
        for (std::size_t kind = 0; kind < kComponentCallListCount; ++kind) {
            RemoveFromComponentList(m_componentLists[kind], static_cast<ComponentListKind>(kind), component);
        }
        // 次の再開の段で列に入れる待ちにあれば外す（解放した後に触らない）
        if (!m_pendingCoroutineOwners.empty()) {
            std::erase(m_pendingCoroutineOwners, &component);
        }
        component.m_registrationOrder = 0;
    }

    void Scene::QueueFlush(GameObject& object) {
        m_hasPendingChanges = true;
        if (object.m_isFlushQueued) {
            return;
        }
        object.m_isFlushQueued = true;
        m_flushQueue.push_back(&object);
        std::ranges::push_heap(m_flushQueue, std::ranges::greater{}, &GameObject::m_sequence);
    }

    void Scene::QueueCoroutineOwner(Component& component) {
        // 登録の前（OnAwake の中）なら、登録のときに入れる
        if (component.m_registrationOrder == 0) {
            return;
        }
        m_pendingCoroutineOwners.push_back(&component);
    }

    void Scene::AddToComponentList(ComponentList& list, ComponentListKind kind, Component& component) {
        const std::size_t kindIndex = static_cast<std::size_t>(kind);
        ENGINE_ASSERT(component.m_listPositions[kindIndex] == kNotInComponentList, "The component is already in the list.");
        // 呼ぶ列は、呼ぶ順の鍵（GameObject の作られた順 → 登録の順）が、最後に足した物の鍵より小さければ、回す前に並べ直す（前に作られた GameObject に、
        // 後から付けた物など）。最後に足した物を外して跡にしても、残る物の鍵はそれより小さいので、覚えた鍵と比べればよい。登録簿は登録の順のまま（並べ直さない）
        if (IsComponentCallList(kind)) {
            const std::uint64_t sequence = component.m_gameObject->m_sequence;
            if (sequence < list.m_lastSequence || (sequence == list.m_lastSequence && component.m_registrationOrder < list.m_lastRegistrationOrder)) {
                list.m_isUnsorted = true;
            }
            else {
                list.m_lastSequence = sequence;
                list.m_lastRegistrationOrder = component.m_registrationOrder;
            }
        }
        component.m_listPositions[kindIndex] = static_cast<std::uint32_t>(list.m_items.size());
        list.m_items.push_back(&component);
    }

    void Scene::RemoveFromComponentList(ComponentList& list, ComponentListKind kind, Component& component) {
        const std::size_t kindIndex = static_cast<std::size_t>(kind);
        const std::uint32_t position = component.m_listPositions[kindIndex];
        if (position == kNotInComponentList) {
            return;
        }
        ENGINE_ASSERT(position < list.m_items.size() && list.m_items[position] == &component, "The component's list position is broken.");
        list.m_items[position] = nullptr;
        list.m_hasHoles = true;
        component.m_listPositions[kindIndex] = kNotInComponentList;
    }

    void Scene::PrepareComponentList(ComponentListKind kind) { CompactComponentList(m_componentLists[static_cast<std::size_t>(kind)], kind); }

    void Scene::CompactRegistries() {
        for (ComponentList& list : m_componentTable) {
            CompactComponentList(list, ComponentListKind::Type);
        }
        CompactComponentList(m_renderables, ComponentListKind::Renderable);
    }

    void Scene::CompactComponentList(ComponentList& list, ComponentListKind kind) {
        const std::size_t kindIndex = static_cast<std::size_t>(kind);
        if (!list.m_hasHoles && !list.m_isUnsorted) {
            return;
        }
        if (list.m_hasHoles) {
            std::erase(list.m_items, nullptr);
            list.m_hasHoles = false;
        }
        if (list.m_isUnsorted) {
            // 呼ぶ順（GameObject の作られた順 → 登録の順）。鍵は全部違うので、並べた結果は 1 通り
            std::ranges::sort(list.m_items, [](const Component* left, const Component* right) {
                const std::uint64_t leftSequence = left->m_gameObject->m_sequence;
                const std::uint64_t rightSequence = right->m_gameObject->m_sequence;
                return leftSequence != rightSequence ? leftSequence < rightSequence : left->m_registrationOrder < right->m_registrationOrder;
            });
            list.m_isUnsorted = false;
        }
        for (std::size_t i = 0; i < list.m_items.size(); ++i) {
            list.m_items[i]->m_listPositions[kindIndex] = static_cast<std::uint32_t>(i);
        }
    }

    void Scene::DestroyPendingObjects() {
        if (m_pendingDestroyObjects.empty()) {
            return;
        }
        // 1. 予約されたものと、その子孫を集める（親が先）
        std::unordered_set<GameObject*> visited;
        std::vector<GameObject*> doomed;
        for (GameObject* object : std::exchange(m_pendingDestroyObjects, {})) {
            CollectWithDescendants(*object, visited, doomed);
        }
        for (GameObject* object : doomed) {
            object->m_isPendingDestroy = true;
        }

        // 2. すべての OnDestroy を先に呼ぶ。この間は、どの Component もまだ登録簿にあり、メモリも残っている
        //    （子が親の Component を覚えていても、OnDestroy の中で使える）。ここで予約されたものは FlushPending の次の周で破棄する
        for (GameObject* object : doomed) {
            object->NotifyDestroy();
        }

        // 3. 登録簿から外して Component のメモリを解放する（コールバックは呼ばない）
        for (GameObject* object : doomed) {
            object->DestroyComponents();
        }

        // 4. OnDestroy の中で、破棄する GameObject の子にされた（破棄しない）GameObject は、ワールドの値を保って親から外す。
        //    ここではコールバックを呼ばない（呼ぶと、破棄する GameObject にまた子を付けられることがあるため）
        std::vector<GameObject*> survivors;
        for (GameObject* object : doomed) {
            const std::span<Transform* const> children = object->GetTransform().GetChildren();
            const std::vector<Transform*> childrenCopy(children.begin(), children.end());
            for (Transform* child : childrenCopy) {
                if (!visited.contains(&child->GetGameObject())) {
                    child->ChangeParent(nullptr, true);
                    survivors.push_back(&child->GetGameObject());
                }
            }
        }

        // 5. 一覧から外してから、GameObject のメモリを解放する（コールバックは呼ばない）
        const auto isDoomed = [&visited](GameObject* object) { return visited.contains(object); };
        std::erase_if(m_objects, isDoomed);
        std::erase_if(m_pendingObjects, isDoomed);
        // 反映の待ちにいる物も外す（解放した後に触らない。DOD-1 の ⑤）
        if (std::erase_if(m_flushQueue, isDoomed) > 0) {
            std::ranges::make_heap(m_flushQueue, std::ranges::greater{}, &GameObject::m_sequence);
        }
        FreeObjects(doomed);
        // 外した Component の跡を詰める（この後の OnEnable で GetComponents が呼ばれてもよい形にしておく）
        CompactRegistries();

        // 6. 親から外した GameObject の Component の状態を合わせる（親が消えて有効になったものに OnEnable を呼ぶ）。
        //    破棄した GameObject はもう Resolve でも見つからない。ここで予約されたものは FlushPending の次の周で反映する
        for (GameObject* survivor : survivors) {
            survivor->RefreshRunningStates();
        }
    }

    void Scene::DestroyAllObjects() {
        ENGINE_ASSERT(m_isUnloading, "DestroyAllObjects must be called while unloading.");
        // 1. すべての OnDestroy を先に呼ぶ（一覧と登録簿はそのまま残しておく）
        std::vector<GameObject*> objects = m_objects;
        objects.insert(objects.end(), m_pendingObjects.begin(), m_pendingObjects.end());
        const std::size_t pendingCountBefore = m_pendingObjects.size();
        for (GameObject* object : objects) {
            object->NotifyDestroy();
        }

        // 2. OnDestroy の中で作られたものは、OnDestroy を呼ばずに破棄する（呼ぶと作り直しが止まらないことがあるため）
        if (m_pendingObjects.size() > pendingCountBefore) {
            ENGINE_LOG_WARN("GameObjects were created while the scene was being unloaded. They are destroyed without OnDestroy (check Scene::IsUnloading).");
            for (std::size_t i = pendingCountBefore; i < m_pendingObjects.size(); ++i) {
                m_pendingObjects[i]->m_hasNotifiedDestroy = true;
                objects.push_back(m_pendingObjects[i]);
            }
        }

        // 3. 登録簿を空にしてから Component を解放し、最後に GameObject を解放する（コールバックは呼ばない）。
        //    接触の組も消す（下ろすときは Exit を呼ばない）
        m_componentTable.clear();
        m_renderables = ComponentList{};
        m_flushQueue.clear();
        for (ComponentList& list : m_componentLists) {
            list = ComponentList{};
        }
        m_pendingCoroutineOwners.clear();
        m_contacts.Clear();
        for (GameObject* object : objects) {
            object->DestroyComponents();
        }
        m_objects.clear();
        m_pendingObjects.clear();
        m_rootTransforms.clear();
        m_removedRootCount = 0;
        m_pendingDestroyObjects.clear();
        m_objectsById.clear();
        m_freeSlots.clear();
        m_hasPendingChanges = false;
        std::vector<Slot> slots = std::exchange(m_slots, {});
        slots.clear();
    }

    void Scene::FreeObjects(const std::vector<GameObject*>& objects) {
        // 先にスロットを空けて generation を進め、その後でメモリを解放する（解放の途中で m_slots に触られても壊れないように）
        std::vector<std::unique_ptr<GameObject>> released;
        released.reserve(objects.size());
        // 根の並びから外す（放した Transform を並びに残さない。親を持って外した印の行も、ここで詰める）
        if (!objects.empty()) {
            const std::unordered_set<const Transform*> freed = [&objects] {
                std::unordered_set<const Transform*> transforms;
                for (const GameObject* object : objects) {
                    transforms.insert(&object->GetTransform());
                }
                return transforms;
            }();
            std::erase_if(m_rootTransforms, [&freed](const Transform* transform) { return freed.contains(transform) || transform->FindParent() != nullptr; });
            m_removedRootCount = 0;
        }
        for (auto it = objects.rbegin(); it != objects.rend(); ++it) {
            const GameObjectHandle handle = (*it)->GetHandle();
            m_objectsById.erase((*it)->GetId());
            Slot& slot = m_slots[handle.m_index];
            released.push_back(std::move(slot.m_object));
            ++slot.m_generation;
            m_freeSlots.push_back(handle.m_index);
        }
        released.clear();
    }

    GameObject* Scene::FindObject(GameObjectHandle handle) const {
        if (handle.m_sceneId != m_sceneId || handle.m_index >= m_slots.size()) {
            return nullptr;
        }
        const Slot& slot = m_slots[handle.m_index];
        return slot.m_generation == handle.m_generation ? slot.m_object.get() : nullptr;
    }

    std::span<Component* const> Scene::GetComponentList(ComponentTypeId typeId) const {
        const std::uint32_t index = typeId.GetValue();
        if (index >= m_componentTable.size()) {
            return {};
        }
        // フレームの区切りの途中（OnDestroy の中）で外した跡があれば、読む前に詰める（口を前と同じ範囲に保つ。DOD-1 の ⑤）
        ComponentList& list = m_componentTable[index];
        CompactComponentList(list, ComponentListKind::Type);
        return list.m_items;
    }
} // namespace Engine
