#include "Game/Scenes/RiverScene.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "Engine/Graphics/Resources/AssetManager.h"
#include "Engine/Graphics/Terrain/TerrainHeightField.h"
#include "Engine/Graphics/Water/WaterfallShape.h"
#include "Engine/Scene/Components/WaterSprayComponent.h"
#include "Engine/Scene/Components/Waterfall.h"
#include "Engine/Scene/Components/AudioListener.h"
#include "Engine/Scene/Components/CameraComponent.h"
#include "Engine/Scene/Components/LightComponent.h"
#include "Engine/Scene/Components/MeshRenderer.h"
#include "Engine/Scene/Components/SkyComponent.h"
#include "Engine/Scene/Components/TerrainComponent.h"
#include "Engine/Scene/Components/WaterSurface.h"
#include "Engine/Platform/SaveStore.h"
#include "Engine/Scene/Components/AudioSource.h"
#include "Engine/Scene/Components/UiText.h"
#include "Engine/Scene/Components/WorldText.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"
#include "Game/Camp/CampFire.h"
#include "Game/Fishing/FishingRod.h"
#include "Game/Fishing/JournalScreen.h"
#include "Game/Items/HandItems.h"
#include "Game/Camp/CampLayout.h"
#include "Game/Camp/CampRest.h"
#include "Game/Camp/CampReturn.h"
#include "Game/Day/DayClock.h"
#include "Game/Day/DayCycle.h"
#include "Game/Day/GameSave.h"
#include "Game/Day/WeatherEffects.h"
#include "Game/Camp/CampSite.h"
#include "Game/Camp/CampTarp.h"
#include "Game/Camp/FishCooking.h"
#include "Game/GameActions.h"
#include "Game/GameUi.h"
#include "Game/Player/FirstPersonWalker.h"
#include "Game/River/LifeAmbience.h"
#include "Game/River/RiverAmbience.h"
#include "Game/River/RiverSoundSpots.h"
#include "Game/Day/MorningMist.h"
#include "Game/River/RiverSpray.h"
#include "Game/River/RiverWaterfalls.h"
#include "Game/River/RiverWaterSimulation.h"
#include "Game/River/ValleyForestScene.h"
#include "Game/River/ValleyTerrain.h"
#include "Game/SceneFlow.h"
#include "Game/Scenes/FrameTimeLog.h"
#include "Game/Scenes/ShotView.h"
#include "Game/Ui/GuideRouting.h"
#include "Game/Ui/OptionsMenu.h"
#include "Game/Ui/OptionsPause.h"

namespace {
    /// @brief 拠点の位置（試作の x と z。試作の z は南が正。森の置き方と同じ値を CampLayout に置く）。
    constexpr float kCampPrototypeX = CampLayout::kValleyPrototypeX;
    constexpr float kCampPrototypeZ = CampLayout::kValleyPrototypeZ;
    /// @brief 始めの左右の向き（ラジアン。南西の峡谷の方。0 が北（+Z）、正が東）。
    constexpr float kStartYaw = -2.356f;
    /// @brief 始めの上下の向き（ラジアン。正が下。少し下の淵を見下ろす）。
    constexpr float kStartPitch = 0.1f;
    /// @brief 谷を読めなかったときの、カメラの高さ（m）。
    constexpr float kFallbackEyeHeight = 1.6f;
    /// @brief 空の地面の色（地平線より下。環境の光の下からの照り返しになるので、谷の森の深い緑に寄せる。景色の段の s0-3）。
    constexpr Engine::Vector3 kSkyGroundColor(0.10f, 0.16f, 0.07f);
    /// @brief 大気の厚さ（1 より厚くして、空をやや白っぽくする。s0-1 の明るい薄曇りに近い晴れ）。
    constexpr float kSkyAtmosphereThickness = 1.35f;
    /// @brief 空からの環境の光の強さ（光は空を主にする。s0-1、s0-3）。
    constexpr float kSkyEnvironmentIntensity = 1.6f;
    /// @brief 雲の層の高さ（m）と、雲の影の強さ（d1）。
    constexpr float kCloudHeight = 1500.0f;
    constexpr float kCloudShadowStrength = 0.7f;
    /// @brief 日の光の向き（光の進む向き。太陽は南東（方位 135°）の高さ 45°。s0-1）。
    constexpr Engine::Vector3 kSunDirection(-0.5f, -0.7071f, 0.5f);
    /// @brief 日の光の強さと色（抑えて、やわらかくする。わずかに暖かい白。s0-1）。
    constexpr float kSunIntensity = 0.85f;
    constexpr Engine::Vector3 kSunColor(1.0f, 0.96f, 0.90f);
    /// 日の光の影の距離（m）と、レイの影のフレームで草木（木の型）の影の絵を付ける距離（m）。木の影 T1（N の T1 の形 M の値）
    constexpr float kSunShadowDistance = 300.0f;
    constexpr float kSunVegetationShadowDistance = 40.0f;
    /// @brief 出口の曲線（S 字）、露出、彩度（s0-2、s0-9）。
    constexpr float kExposure = 1.1f;
    constexpr float kSaturation = 0.9f;
    /// @brief ブルーム（明るい所だけ少し。s0-6）。
    constexpr float kBloomThreshold = 2.0f;
    constexpr float kBloomIntensity = 0.15f;
    /// @brief AO の半径（m。s0-4）。
    constexpr float kAmbientOcclusionRadius = 1.5f;
    /// @brief 知らせの字の、画面の真ん中からの位置、四角の大きさ、字の大きさ（基準の解像度 1280 × 720 の画素）。
    constexpr Engine::Vector2 kNoticePosition(0.0f, 20.0f);
    constexpr Engine::Vector2 kNoticeSize(1000.0f, 44.0f);
    constexpr float kNoticeFontSize = 30.0f;
    /// @brief 撮る視点の番号を渡す環境変数（景色の段の s0-7。撮りの道具 shot_river.sh だけが渡す）。
    /// @brief たき火の音の、減り始める距離と聞こえなくなる距離（m）と音量（d7）。
    constexpr float kFireSoundMinDistance = 1.5f;
    constexpr float kFireSoundMaxDistance = 22.0f;
    constexpr float kFireSoundVolume = 0.35f; // 約 -5 dB（plan_sound_levels.md。ユーザーの言葉「BGMもそうだし全体的に音がでかい」。前は 0.6）
    /// @brief 滝の音の、減り始める距離と、聞こえなくなる距離（m）と音量（plan_sounds.md の 15）。
    constexpr float kWaterfallMinDistance = 4.0f;
    constexpr float kBigWaterfallMaxDistance = 70.0f;
    constexpr float kSmallWaterfallMaxDistance = 40.0f;
    constexpr float kBigWaterfallVolume = 0.5f;   // 約 -5 dB（plan_sound_levels.md。ユーザーの言葉「BGMもそうだし全体的に音がでかい」。前は 大 0.9・小 0.7）
    constexpr float kSmallWaterfallVolume = 0.4f;
    /// @brief 持ち物のリングの絵（LT の make_item_ring.py で作った自作の絵。d3r）。
    constexpr std::string_view kItemRingBasePath = "Textures/Ui/ItemRing_Base.png";
    constexpr std::string_view kItemRingHighlightPath = "Textures/Ui/ItemRing_Highlight.png";
    /// @brief 雨の筋の絵（LT の make_weather_assets.py で作った自作の絵。w3）。
    constexpr std::string_view kRainStreakPath = "Textures/Weather/RainStreak.png";
    /// @brief 釣りの案内の字の位置と大きさ（画面の真ん中から。下の方）。
    constexpr Engine::Vector2 kFishingGuidePosition(0.0f, -290.0f);
    constexpr Engine::Vector2 kFishingGuideSize(1240.0f, 40.0f);
    constexpr float kFishingGuideFontSize = 26.0f;

    constexpr const char* kShotViewVariable = "G01_SHOT_VIEW";
    /// @brief 撮りの道具が渡す始めの時刻（時。例 "18.5"。無ければ DayCycle::kStartHour。計画 plan_day.md の d6）。
    constexpr const char* kShotTimeVariable = "G01_SHOT_TIME";

    /// @brief 環境変数 G01_SHOT_TIME の時刻（0〜24。無いか、読めなければ std::nullopt）。
    [[nodiscard]] std::optional<float> ReadShotTime() {
        char* value = nullptr;
        std::size_t length = 0;
        if (_dupenv_s(&value, &length, kShotTimeVariable) != 0 || value == nullptr) {
            return std::nullopt;
        }
        char* end = nullptr;
        const float hour = std::strtof(value, &end);
        const bool isValid = end != value && hour >= 0.0f && hour < 24.0f;
        std::free(value);
        return isValid ? std::optional<float>(hour) : std::nullopt;
    }

    /// @brief 撮りの道具が渡す天気（0 晴れ、1 曇り、2 雨。無ければ日の天気。計画 plan_weather.md の w1）。
    constexpr const char* kShotWeatherVariable = "G01_SHOT_WEATHER";

    /// @brief 環境変数 G01_SHOT_WEATHER の天気（無いか、ほかの値なら std::nullopt）。
    [[nodiscard]] std::optional<WeatherKind> ReadShotWeather() {
        char* value = nullptr;
        std::size_t length = 0;
        if (_dupenv_s(&value, &length, kShotWeatherVariable) != 0 || value == nullptr) {
            return std::nullopt;
        }
        const std::string_view text(value);
        const std::optional<WeatherKind> kind = text == "0" ? std::optional<WeatherKind>(WeatherKind::Clear)
            : text == "1" ? std::optional<WeatherKind>(WeatherKind::Cloudy)
            : text == "2" ? std::optional<WeatherKind>(WeatherKind::Rain) : std::nullopt;
        std::free(value);
        return kind;
    }

    /// @brief 撮りの道具が渡す、竿を持って投げる溜め（0〜1。例 "0.6"。ポートフォリオの写真 S09 のため。2026-11-28）。
    constexpr const char* kShotFishingVariable = "G01_SHOT_FISHING";

    /// @brief 環境変数 G01_SHOT_FISHING の溜め（0〜1。無いか、読めなければ std::nullopt）。
    [[nodiscard]] std::optional<float> ReadShotFishingCharge() {
        char* value = nullptr;
        std::size_t length = 0;
        if (_dupenv_s(&value, &length, kShotFishingVariable) != 0 || value == nullptr) {
            return std::nullopt;
        }
        char* end = nullptr;
        const float charge = std::strtof(value, &end);
        const bool isValid = end != value && charge >= 0.0f && charge <= 1.0f;
        std::free(value);
        return isValid ? std::optional<float>(charge) : std::nullopt;
    }

    /// @brief 環境変数 G01_SHOT_VIEW の番号（1〜4。無いか、ほかの値なら std::nullopt）。
    [[nodiscard]] std::optional<int> ReadShotViewIndex() {
        char* value = nullptr;
        std::size_t length = 0;
        if (_dupenv_s(&value, &length, kShotViewVariable) != 0 || value == nullptr) {
            return std::nullopt;
        }
        const std::optional<int> index = ShotViews::ParseIndex(value);
        std::free(value);
        return index;
    }
    /// @brief 川の水面の見た目（ws2。今までの Game01 の水面（緑がかった澄んだ渓流）に近づけた値。問 ws2-4 の A）。色は見た目の色。
    constexpr Engine::Vector3 kRiverShallowColor(0.78f, 0.86f, 0.76f); ///< 浅い所の色（川床の色に掛ける。薄い緑）
    constexpr Engine::Vector3 kRiverDeepColor(0.01f, 0.15f, 0.11f);    ///< 深い所の色（今までと同じ深い緑）
    constexpr float kRiverClarity = 2.5f;                               ///< 透けて見える深さ（m。今までの一番深い色になる水深）
    constexpr float kRiverWaveStrength = 0.30f;                         ///< さざ波の強さ
    constexpr float kRiverWaveScale = 1.8f;                             ///< さざ波の模様の大きさ（m。今までのさざ波の絵 1 枚の大きさ）
    constexpr float kRiverFoamStrength = 1.0f;                          ///< 泡の強さ（ws3。計算が運ぶ泡と、岸の浅い所の細い泡。plan_ws3.md の問 3 の A）

    /// @brief 川の水面を置く（格子は浅い水の計算と同じ。点のバッファは、計算が OnStart で作って渡す。濡れの仕組みには、読み戻した今の水の高さを渡す）。
    /// @return 水面の GameObject（置けなければ空の持ち手）
    Engine::GameObjectHandle PlaceRiverWater(Engine::Scene& scene, const RiverWaterSimulation& simulation, Engine::GameObjectHandle simulationObject) {
        const RiverShallowWater& grid = simulation.GetGrid();
        Engine::WaterGridDesc desc;
        desc.m_origin = Engine::Vector3(grid.GetOriginX(), 0.0f, grid.GetOriginZ());
        desc.m_cellSize = grid.GetCellSize();
        desc.m_width = grid.GetCellsX();
        desc.m_height = grid.GetCellsZ();
        Engine::GameObject& waterObject = scene.CreateObject("RiverWaterSurface");
        Engine::WaterSurface& water = waterObject.AddComponent<Engine::WaterSurface>();
        if (!water.SetGrid(desc)) {
            return {}; // アサートは SetGrid が出す
        }
        water.SetHeightQuery([&scene, simulationObject](const Engine::Vector3& point) -> std::optional<float> {
            const Engine::GameObject* const object = scene.Resolve(simulationObject);
            const RiverWaterSimulation* const component = object != nullptr ? object->FindComponent<RiverWaterSimulation>() : nullptr;
            const RiverShallowWater* const live = component != nullptr ? component->GetLiveWater() : nullptr;
            if (live == nullptr || live->SampleDepth(point.x, point.z) <= RiverShallowWater::kDryDepth) {
                return std::nullopt;
            }
            return live->SampleSurface(point.x, point.z);
        });
        Engine::WaterLook look = water.GetLook();
        look.m_shallowColor = kRiverShallowColor;
        look.m_deepColor = kRiverDeepColor;
        look.m_clarity = kRiverClarity;
        look.m_waveStrength = kRiverWaveStrength;
        look.m_waveScale = kRiverWaveScale;
        look.m_foamStrength = kRiverFoamStrength;
        water.SetLook(look);
        return waterObject.GetHandle();
    }

    /// @brief 水しぶき（f1）: 滝の幕が、描く地形より上のまま滝つぼに着く横の範囲を、落ち口ごとに見る。着く範囲の当たる線と、その下の段の線を外す範囲を返す。
    /// @note  横の位置を 21 か所、落ちる時間の割合を 20 か所で、幕の上の点の真下の地形の高さと比べる（0.01 m は網の丸めの分）。
    [[nodiscard]] std::vector<RiverSpray::CurtainRegion> ComputeCurtainRegions(const std::vector<WaterfallLip>& lips, const Engine::TerrainHeightField& field,
        const RiverShallowWater& water) {
        constexpr int kAcrossSamples = 21;
        constexpr int kFallSamples = 20;
        constexpr float kGroundTolerance = 0.01f;
        std::vector<RiverSpray::CurtainRegion> regions;
        for (const WaterfallLip& lip : lips) {
            Engine::WaterfallDesc desc;
            desc.m_lipStart = lip.m_start;
            desc.m_lipEnd = lip.m_end;
            desc.m_direction = lip.m_direction;
            desc.m_poolHeight = lip.m_poolHeight;
            desc.m_amount = RiverWaterfalls::ComputeAmount(lip.m_drop);
            const std::optional<Engine::WaterfallShape> shape = Engine::TryComputeWaterfallShape(desc);
            if (!shape.has_value()) {
                continue;
            }
            float low = 2.0f;
            float high = -2.0f;
            for (int a = 0; a < kAcrossSamples; ++a) {
                const float across = -1.0f + 2.0f * static_cast<float>(a) / static_cast<float>(kAcrossSamples - 1);
                bool isReaching = true;
                for (int f = 1; f <= kFallSamples && isReaching; ++f) {
                    const Engine::Vector3 point = Engine::EvaluateWaterfallPoint(*shape, across, static_cast<float>(f) / static_cast<float>(kFallSamples));
                    const std::optional<float> ground = field.TryGetHeight(point.x, point.z);
                    isReaching = !ground.has_value() || *ground <= point.y + kGroundTolerance;
                }
                if (isReaching) {
                    low = std::min(low, across);
                    high = std::max(high, across);
                }
            }
            if (low > high) {
                continue; // 幕は斜面に当たる。段の線のまま
            }
            RiverSpray::CurtainShapeValues values;
            values.m_lipCenter = shape->m_lipCenter;
            values.m_across = shape->m_across;
            values.m_forward = shape->m_forward;
            values.m_impact = Engine::GetWaterfallImpactCenter(*shape);
            values.m_impactHalfWidth = Engine::GetWaterfallImpactHalfWidth(*shape);
            values.m_drop = shape->m_drop;
            values.m_amount = shape->m_amount;
            regions.push_back(RiverSpray::MakeCurtainRegion(values, low, high, water, &field));
        }
        return regions;
    }
} // namespace

/// @brief 水しぶきの出どころを、読み戻した今の水で 0.25 秒ごとに直す（しぶきの f1。WaterSprayComponent と同じ GameObject に付ける）。
class RiverSprayUpdater final : public Engine::Component {
public:
    /// @brief 置き方を受け取り、初めの水の値で出どころを渡す（AddComponent の直後に呼ぶ）。
    void Setup(RiverSpray::SprayLayout layout, const RiverShallowWater& initial, Engine::GameObjectHandle simulation) {
        m_layout = std::move(layout);
        m_simulation = simulation;
        for (const RiverSpray::SpraySegment& segment : m_layout.m_segments) {
            const RiverSpray::SprayAmount amount = RiverSpray::Measure(segment, initial);
            m_drop.push_back(amount.m_drop);
            m_intensity.push_back(RiverSpray::ComputeIntensity(amount) * RiverSpray::kNoLiveScale); // 読み戻しがまだ無い間は控えめに
        }
        Apply();
    }

private:
    void Update(float deltaTime) override {
        m_timer += deltaTime;
        if (m_timer < RiverSpray::kUpdateInterval) {
            return;
        }
        const float elapsed = m_timer;
        m_timer = 0.0f;
        const Engine::GameObject* const object = GetScene().Resolve(m_simulation);
        const RiverWaterSimulation* const simulation = object != nullptr ? object->FindComponent<RiverWaterSimulation>() : nullptr;
        const RiverShallowWater* const live = simulation != nullptr ? simulation->GetLiveWater() : nullptr;
        if (live == nullptr) {
            return; // 読み戻しがまだ無い。初めの値のまま
        }
        const float blend = 1.0f - std::exp(-elapsed / RiverSpray::kSmoothSeconds); // 2 秒ほどで今の値に近づける
        for (std::size_t i = 0; i < m_layout.m_segments.size(); ++i) {
            const RiverSpray::SprayAmount amount = RiverSpray::Measure(m_layout.m_segments[i], *live);
            m_drop[i] += (amount.m_drop - m_drop[i]) * blend;
            m_intensity[i] += (RiverSpray::ComputeIntensity(amount) - m_intensity[i]) * blend;
        }
        Apply();
    }

    /// @brief 今の値で出どころを作り、WaterSprayComponent に渡す（落差の値は FW12 の ComputeFallSprayScale）。
    void Apply() {
        Engine::WaterSprayComponent* const spray = GetGameObject().FindComponent<Engine::WaterSprayComponent>();
        if (spray == nullptr) {
            return;
        }
        std::vector<Engine::WaterSpraySource> sources;
        sources.reserve(m_layout.m_segments.size() + m_layout.m_curtains.size());
        for (std::size_t i = 0; i < m_layout.m_segments.size(); ++i) {
            sources.push_back(RiverSpray::MakeSource(m_layout.m_segments[i], Engine::ComputeFallSprayScale(m_drop[i]), m_intensity[i]));
        }
        for (const RiverSpray::CurtainSpray& curtain : m_layout.m_curtains) {
            sources.push_back(RiverSpray::MakeCurtainSource(curtain, Engine::ComputeFallSprayScale(curtain.m_drop)));
        }
        spray->SetSources(sources);
    }

    RiverSpray::SprayLayout m_layout;
    Engine::GameObjectHandle m_simulation;
    std::vector<float> m_drop;      ///< 線ごとの、ならした落差
    std::vector<float> m_intensity; ///< 線ごとの、ならした強さ
    float m_timer = 0.0f;
};

std::vector<Engine::AssetRequest> RiverScene::CollectPreloadRequests() {
    std::vector<Engine::AssetRequest> requests = CampSite::CollectPreloadRequests();
    const std::vector<Engine::AssetRequest> sounds = GameSounds::CollectPreloadRequests();
    requests.insert(requests.end(), sounds.begin(), sounds.end());
    const std::vector<Engine::AssetRequest> ground = ValleyGroundTextures::CollectPreloadRequests();
    requests.insert(requests.end(), ground.begin(), ground.end());
    const std::vector<Engine::AssetRequest> forest = ValleyForestScene::CollectPreloadRequests();
    requests.insert(requests.end(), forest.begin(), forest.end());
    for (std::size_t i = 0; i < FishSpecies::kCount; ++i) {
        requests.push_back({ .m_kind = Engine::AssetRequestKind::Model, .m_path = std::filesystem::path(FishSpecies::Get(static_cast<FishKind>(i)).m_modelPath) });
    }
    for (const std::string_view path : { kItemRingBasePath, kItemRingHighlightPath, kRainStreakPath }) {
        requests.push_back({ .m_kind = Engine::AssetRequestKind::Texture, .m_path = std::filesystem::path(path) });
    }
    return requests;
}

RiverScene::RiverScene(const SceneFlow& flow, bool shouldFadeIn) : m_flow(&flow), m_shouldFadeIn(shouldFadeIn) {}

#if ENGINE_DEBUG_TOOLS
std::unique_ptr<Engine::Scene> RiverScene::CreateFreshCopy() const { return m_flow->CreateRiver(false); }
#endif

void RiverScene::OnLoad() {
    // セーブを読む（無いか読めなければ、拠点の朝から。d5）
    m_save = GameSaveData{};
    if (std::optional<Engine::SaveDocument> document = GetServices().GetSaveStore().TryLoad(GameSave::kName, GameSave::kFormat); document.has_value()) {
        if (std::optional<GameSaveData> data = GameSave::FromJson(document->m_data); data.has_value()) {
            m_save = *data;
        }
    }
    // 操作の持ち手（GameInput::RegisterActions が登録した名前で引く。名前は GameActions.h。FW12-INP-001）
    m_backToTitleAction = GameActions::Find(GetServices().GetInputActions(), GameActions::kBackToTitle);

    // 仮の音（段 f。読めなかった音は鳴らないだけ）
    m_sounds = GameSounds::Load(GetServices().GetAssetManager());
    const SceneryTuning* const tuning = &m_flow->GetTuning();

    // カメラと空（光の向きにそろった太陽のある手続きの空。空のなだらかな所の 8 ビットの縞を消すように、ディザも掛ける）。音の聞き手もカメラに付ける
    Engine::GameObject& camera = CreateObject("MainCamera");
    camera.AddComponent<Engine::AudioListener>();
    // 谷の地形（読めなかったときは置かず、知らせの字を出す）。カメラは拠点の地面の上に立てる
    const ValleyTerrain* const valley = m_flow->FindValley();
    std::vector<CampSeat> campSeats; // 椅子の座る所（下の CampRest に渡す）
    Engine::GameObjectHandle waterSimulationHandle; // 浅い水の計算（下の水しぶきが、初めの水と読み戻した水を読む）
    if (valley != nullptr) {
        Engine::GameObject& terrain = CreateObject("Valley");
        // 地面の層の写真の絵（景色の段 s1。読めなかった絵の層は色だけ）
        ApplyValleyTerrain(terrain.AddComponent<Engine::TerrainComponent>(), *valley, ValleyGroundTextures::Load(GetServices().GetAssetManager()));
        // キャンプの道具はテントの真ん中を拠点に置き、始まりはテントの入口を出た所にする（道具には当たりを付ける）
        const WalkPosition campCenter{ kCampPrototypeX, ToEngineValleyZ(kCampPrototypeZ) };
        CampSite::Place(*this, m_flow->GetModelShader(), ValleyWalkRules(*valley->m_data), campCenter);
        // たき火（FW12 の体積の火。椅子はたき火を囲み、料理の物は火から離す。計画 plan_campfire.md）
        if (valley->m_campFire.has_value()) {
            CampFire::Place(*this, m_flow->GetModelShader(), *valley->m_campFire, ValleyWalkRules(*valley->m_data), campCenter);
            // たき火のパチパチ（3D のループ。d7 の問 11）
            if (Engine::GameObject* const fire = FindByName("CampFireVolume"); fire != nullptr && m_sounds.m_fireCrackle != nullptr) {
                Engine::AudioSource& crackle = fire->AddComponent<Engine::AudioSource>();
                crackle.SetClip(m_sounds.m_fireCrackle);
                crackle.SetSpatial(true);
                crackle.SetLooping(true);
                crackle.SetDistanceRange(kFireSoundMinDistance, kFireSoundMaxDistance);
                crackle.SetVolume(kFireSoundVolume);
                crackle.SetPlayOnStart(true);
                // 雨がたき火に当たる「じゅっ」（3D のループ。音量は WeatherEffects が雨の強さで決める。plan_sounds.md の 28）
                if (m_sounds.m_fireSizzle != nullptr) {
                    Engine::GameObject& sizzle = CreateObject("CampFireSizzle");
                    sizzle.GetTransform().SetLocalPosition(fire->GetTransform().GetWorldPosition());
                    Engine::AudioSource& sizzleSource = sizzle.AddComponent<Engine::AudioSource>();
                    sizzleSource.SetClip(m_sounds.m_fireSizzle);
                    sizzleSource.SetSpatial(true);
                    sizzleSource.SetLooping(true);
                    sizzleSource.SetDistanceRange(kFireSoundMinDistance, kFireSoundMaxDistance);
                    sizzleSource.SetVolume(0.0f);
                    sizzleSource.SetPlayOnStart(true);
                }
            }
        }
        // 森（森の段 h2。木・若木・低木・シダ・苔・倒木）
        ValleyForestScene::Place(*this, *valley, m_flow->GetModelShader());
        // 歩きの当たり: キャンプの道具と、森の大岩（s2e。岩の Mesh が来る前の、今の焼いた岩にも効く）と、木の幹と倒木（h2-9）
        std::vector<WalkObstacle> obstacles = CampLayout::ComputeObstacles(campCenter);
        const std::vector<WalkObstacle> boulderObstacles = valley->m_rocks.ComputeObstacles();
        obstacles.insert(obstacles.end(), boulderObstacles.begin(), boulderObstacles.end());
        const std::vector<WalkObstacle> forestObstacles = ValleyForestScene::ComputeObstacles(*valley);
        obstacles.insert(obstacles.end(), forestObstacles.begin(), forestObstacles.end());
        ValleyWalkRules obstacleRules(*valley->m_data);
        obstacleRules.SetObstacles(obstacles);
        // 椅子の座る所と、前に立つ所（当たりを全部見て決める）。立つ所が無い椅子には座れない
        campSeats = CampLayout::ComputeSeats(obstacleRules, campCenter);
        for (const CampSeat& seat : campSeats) {
            if (!seat.m_hasStand) {
                ENGINE_LOG_WARN(std::format("RiverScene found no place to stand in front of the seat at ({:.2f}, {:.2f}). The seat cannot be used.", seat.m_x, seat.m_z));
            }
        }
        // 始まりの視点（撮りの道具が G01_SHOT_VIEW を渡したときだけ、前と後を同じ所で撮る視点に替える。景色の段の s0-7）
        ShotView start{ CampLayout::ComputeStart(campCenter), kStartYaw, kStartPitch };
        // セーブの立つ所から続ける（地形と水と物の当たりを見て、立てない所なら拠点から。d5）
        if (m_save.m_hasPosition && obstacleRules.CanStandAt(WalkPosition{ m_save.m_x, m_save.m_z })) {
            start = ShotView{ WalkPosition{ m_save.m_x, m_save.m_z }, m_save.m_yaw, kStartPitch };
        }
        if (const std::optional<int> shotIndex = ReadShotViewIndex(); shotIndex.has_value()) {
            start = ShotViews::Compute(*shotIndex, start.m_position, start.m_yaw, start.m_pitch).value_or(start);
        }
        FirstPersonWalker& walker = camera.AddComponent<FirstPersonWalker>();
        walker.Setup(*valley->m_data, start.m_position, start.m_yaw, start.m_pitch, std::move(obstacles));
        walker.SetFootsteps(&m_sounds, tuning);
        // 浅い水の計算（水の作り方の見直しの ws1。水面に映すのは ws2）
        Engine::GameObject& waterSimulation = CreateObject("RiverWaterSimulation");
        RiverWaterSimulation& simulation = waterSimulation.AddComponent<RiverWaterSimulation>();
        simulation.Setup(*valley->m_data, GetServices().GetAssetManager().GetProjectAssetRoot() / "Valley" / "valley_water_settled.bin"); // ② 落ち着いた水から始める
        waterSimulationHandle = waterSimulation.GetHandle();
        // 川の水面（ws2）: FW12 の WaterSurface に、浅い水の計算が毎歩書く水面の点を GPU のまま渡す（自作の水面のシェーダーは使わない。問 ws2-1・3 の A）
        if (simulation.GetGrid().GetCellsX() > 0) {
            simulation.SetWaterSurface(PlaceRiverWater(*this, simulation, waterSimulation.GetHandle()));
        }
        // 釣り（釣りを戻す段。浮きは浅い水の計算の流れで流す。問 1）
        if (const FishingVisuals* const visuals = m_flow->FindFishingVisuals(); visuals != nullptr && visuals->m_cylinder != nullptr && visuals->m_sphere != nullptr) {
            std::array<Engine::Model, FishSpecies::kCount> fishes;
            for (std::size_t i = 0; i < fishes.size(); ++i) {
                fishes[i] = GetServices().GetAssetManager().LoadModel(std::filesystem::path(FishSpecies::Get(static_cast<FishKind>(i)).m_modelPath), m_flow->GetModelShader());
            }
            camera.AddComponent<FishingRod>().Setup(*valley->m_data, *visuals, std::move(fishes), &m_sounds, nullptr, waterSimulation.GetHandle());
            m_camera = camera.GetHandle();
        }
        // 持ち物のリング（手・釣り竿・懐中電灯。始めは手。d3r の問 15）。撮りの道具が G01_SHOT_FISHING を渡した時は、竿を持たせて投げる
        const std::optional<float> shotFishingCharge = ReadShotFishingCharge();
        Engine::AssetManager& assets = GetServices().GetAssetManager();
        camera.AddComponent<HandItems>().Setup(assets.LoadTexture(std::filesystem::path(kItemRingBasePath), Engine::TextureColorSpace::Color),
            assets.LoadTexture(std::filesystem::path(kItemRingHighlightPath), Engine::TextureColorSpace::Color), shotFishingCharge.has_value() ? HeldItem::Rod : m_save.m_item);
        if (FishingRod* const shotRod = camera.FindComponent<FishingRod>(); shotRod != nullptr && shotFishingCharge.has_value()) {
            shotRod->CastForShot(*shotFishingCharge); // 撮りの道具 G01_SHOT_FISHING: 竿を持たせて投げる
        }
        camera.FindComponent<HandItems>()->SetSounds(&m_sounds);
        m_camera = camera.GetHandle();
        // 川のざわめき（流れの速い所ほど多く置いた 3D の音。f3）
        Engine::GameObject& riverSounds = CreateObject("RiverSounds");
        riverSounds.AddComponent<RiverAmbience>().Setup(RiverSoundSpots::Compute(*valley->m_data), m_sounds.m_riverLoop, tuning);
        // 滝の音（段差の下の水面から。大きい滝と小さな滝で音を替える。plan_sounds.md の 15）
        for (const WaterfallSoundSpot& spot : RiverSoundSpots::ComputeWaterfalls(*valley->m_data)) {
            const bool isBig = spot.m_height >= RiverSoundSpots::kBigWaterfallHeight;
            const std::shared_ptr<const Engine::SoundClip>& clip = isBig ? m_sounds.m_waterfallBig : m_sounds.m_waterfallSmall;
            if (clip == nullptr) {
                continue;
            }
            Engine::GameObject& waterfall = CreateObject("WaterfallSound");
            waterfall.GetTransform().SetLocalPosition(Engine::Vector3(spot.m_x, spot.m_y + 0.5f, spot.m_z));
            Engine::AudioSource& source = waterfall.AddComponent<Engine::AudioSource>();
            source.SetClip(clip);
            source.SetSpatial(true);
            source.SetLooping(true);
            source.SetDistanceRange(kWaterfallMinDistance, isBig ? kBigWaterfallMaxDistance : kSmallWaterfallMaxDistance);
            source.SetVolume(isBig ? kBigWaterfallVolume : kSmallWaterfallVolume);
            source.SetPlayOnStart(true);
        }
    }
    else {
        camera.GetTransform().SetLocalPosition(Engine::Vector3(kCampPrototypeX, kFallbackEyeHeight, ToEngineValleyZ(kCampPrototypeZ)));
    }
    // 光と色の土台（景色の段の s0。final_scenery.md の「s0 の細部」）: S 字の出口の曲線、露出、彩度、弱いブルーム、DXR の AO（RayQuery の無い GPU では効かない）
    Engine::CameraComponent& cameraComponent = camera.AddComponent<Engine::CameraComponent>();
    cameraComponent.SetDitherEnabled(true);
    cameraComponent.SetToneMappingMode(Engine::ToneMappingMode::Filmic);
    cameraComponent.SetExposure(kExposure);
    cameraComponent.SetSaturation(kSaturation);
    cameraComponent.SetBloomEnabled(true);
    cameraComponent.SetBloomThreshold(kBloomThreshold);
    cameraComponent.SetBloomIntensity(kBloomIntensity);
    cameraComponent.SetAmbientOcclusionEnabled(true);
    cameraComponent.SetAmbientOcclusionRadius(kAmbientOcclusionRadius);
    // 空: やや白っぽい空と、深い緑の地面の色。空から作る環境の光（IBL）を on にして、光の主にする
    Engine::SkyComponent& sky = camera.AddComponent<Engine::SkyComponent>();
    sky.SetGroundColor(kSkyGroundColor);
    sky.SetAtmosphereThickness(kSkyAtmosphereThickness);
    sky.SetEnvironmentLightingEnabled(true);
    sky.SetEnvironmentIntensity(kSkyEnvironmentIntensity);
    // 雲（FW12 の 9e2w-b。量は DayClock が日ごとに当てる。計画 plan_day.md の d1）
    sky.SetCloudHeight(kCloudHeight);
    sky.SetCloudShadowStrength(kCloudShadowStrength);

    // 日の光（平行光源。抑えた強さで、影は RayQuery（無い GPU ではシャドウマップ））
    Engine::GameObject& sun = CreateObject("Sun");
    sun.GetTransform().SetLocalRotation(Engine::Quaternion::LookRotation(kSunDirection, Engine::Vector3::Up()));
    Engine::LightComponent& sunLight = sun.AddComponent<Engine::LightComponent>();
    sunLight.SetIntensity(kSunIntensity);
    sunLight.SetColor(kSunColor);
    sunLight.SetShadowTechnique(Engine::ShadowTechnique::RayTraced);
    sunLight.SetShadowDistance(kSunShadowDistance);
    sunLight.SetVegetationShadowDistance(kSunVegetationShadowDistance);
    // 1 日の流れ（計画 plan_day.md の d2。太陽・月・露出・たき火の明るさを時刻に合わせる。日はセーブの d5 まで 1 日目から）
    Engine::GameObject& dayClock = CreateObject("DayClock");
    DayClock& clock = dayClock.AddComponent<DayClock>();
    clock.Setup(sun.GetHandle(), camera.GetHandle(), ReadShotTime().value_or(m_save.m_hour), m_save.m_day);
    clock.SetWeatherOverride(ReadShotWeather());
    m_dayClock = dayClock.GetHandle();
    // 雨の筋と雨の音（w3・w4）
    {
        Engine::GameObject& weather = CreateObject("WeatherEffects");
        WeatherEffects& effects = weather.AddComponent<WeatherEffects>();
        effects.Setup(dayClock.GetHandle(), camera.GetHandle(),
            GetServices().GetAssetManager().LoadTexture(std::filesystem::path(kRainStreakPath), Engine::TextureColorSpace::Color), m_sounds.m_rain, m_sounds.m_rainOnTarp);
        // タープ（テーブルと棚の上。下は濡れず、雨の音は屋根を打つ音にする。問 7 の A）
        if (const ValleyTerrain* const tarpValley = m_flow->FindValley(); tarpValley != nullptr && tarpValley->m_campTarp.has_value()) {
            effects.SetShelter(CampTarp::Place(*this, m_flow->GetModelShader(), *tarpValley->m_campTarp));
        }
        // 森を抜ける風と、雨がたき火に当たる音（16・28）
        const Engine::GameObject* const sizzle = FindByName("CampFireSizzle");
        effects.SetAmbience(m_sounds.m_wind, sizzle != nullptr ? sizzle->GetHandle() : Engine::GameObjectHandle{});
    }
    // 釣りは天気で当たりの間隔が替わる（w6）
    if (FishingRod* const rod = camera.FindComponent<FishingRod>()) {
        rod->SetDayClock(dayClock.GetHandle());
    }
    // 滝の幕（ws5。plan_ws5.md の W1・W2）: 谷の水位から見つけた落ち口ごとに、FW12 の Waterfall を置く（幕・滝つぼの泡・しぶきと霧の粒は Waterfall が出す）
    if (const ValleyTerrain* const fallValley = m_flow->FindValley(); fallValley != nullptr) {
        const std::vector<WaterfallLip> lips = RiverWaterfalls::ComputeLips(*fallValley->m_data);
        for (std::size_t i = 0; i < lips.size(); ++i) {
            Engine::WaterfallDesc desc;
            desc.m_lipStart = lips[i].m_start;
            desc.m_lipEnd = lips[i].m_end;
            desc.m_direction = lips[i].m_direction;
            desc.m_poolHeight = lips[i].m_poolHeight;
            desc.m_amount = RiverWaterfalls::ComputeAmount(lips[i].m_drop);
            Engine::Waterfall& fall = CreateObject("Waterfall" + std::to_string(i)).AddComponent<Engine::Waterfall>();
            fall.SetDesc(desc);
            // 幕の見た目（plan_curtain_fix.md の A）: 低い滝ほど筋を細かく、白い水を少し暗くする（18 m の滝は FW12 の既定のまま）
            Engine::WaterfallLook look = fall.GetLook();
            look.m_streakScale = RiverWaterfalls::ComputeStreakScale(lips[i].m_drop);
            look.m_color = look.m_color * RiverWaterfalls::ComputeColorScale(lips[i].m_drop);
            fall.SetLook(look);
        }
        // 低い段の薄い幕（③）: 量を少なく、泡と霧を弱く、しぶきの粒は出さない（しぶきは下の RiverSpray の線が出す）
        const std::vector<WaterfallLip> thinLips = RiverWaterfalls::ComputeThinLips(*fallValley->m_data);
        for (std::size_t i = 0; i < thinLips.size(); ++i) {
            Engine::WaterfallDesc desc;
            desc.m_lipStart = thinLips[i].m_start;
            desc.m_lipEnd = thinLips[i].m_end;
            desc.m_direction = thinLips[i].m_direction;
            desc.m_poolHeight = thinLips[i].m_poolHeight;
            desc.m_amount = RiverWaterfalls::ComputeThinAmount(thinLips[i].m_drop);
            Engine::Waterfall& fall = CreateObject("ThinWaterfall" + std::to_string(i)).AddComponent<Engine::Waterfall>();
            fall.SetDesc(desc);
            Engine::WaterfallLook look = fall.GetLook();
            look.m_streakScale = RiverWaterfalls::ComputeStreakScale(thinLips[i].m_drop);
            look.m_color = look.m_color * RiverWaterfalls::ComputeColorScale(thinLips[i].m_drop);
            look.m_foamStrength = RiverWaterfalls::kThinFoamStrength;
            look.m_mistStrength = RiverWaterfalls::kThinMistStrength;
            look.m_sprayStrength = 0.0f;
            look.m_density = RiverWaterfalls::kThinDensity;
            fall.SetLook(look);
        }
    }
    // 水しぶき（しぶきの f1。plan_spray_f1f2.md）: 水が段を落ちて当たる線を、浅い水の計算の初めの水から見つけ、FW12 の WaterSprayComponent の線と奥行きのある
    // 出どころにする。落差と量は、読み戻した今の水で RiverSprayUpdater が 0.25 秒ごとに直す。幕が滝つぼまで届く滝は、その範囲だけ密なしぶきを足す
    const Engine::GameObject* const sprayWaterObject = Resolve(waterSimulationHandle);
    const RiverWaterSimulation* const sprayWater = sprayWaterObject != nullptr ? sprayWaterObject->FindComponent<RiverWaterSimulation>() : nullptr;
    if (const ValleyTerrain* const sprayValley = m_flow->FindValley(); sprayValley != nullptr && sprayWater != nullptr && sprayWater->GetGrid().GetCellsX() > 0) {
        const std::vector<RiverSpray::CurtainRegion> curtains =
            sprayValley->m_field != nullptr ? ComputeCurtainRegions(RiverWaterfalls::ComputeLips(*sprayValley->m_data), *sprayValley->m_field, sprayWater->GetGrid())
                                         : std::vector<RiverSpray::CurtainRegion>{};
        RiverSpray::SprayLayout layout = RiverSpray::ComputeLayout(sprayWater->GetGrid(), sprayValley->m_field.get(), curtains);
        ENGINE_LOG_INFO(std::format("River spray: {} edges, {} bands, {} lines, {} curtains ({} edges under curtains), {} lifted above the ground.", layout.m_edgeCount,
            layout.m_bandCount, layout.m_segments.size(), layout.m_curtains.size(), layout.m_curtainEdgeCount, layout.m_liftedCount));
        Engine::GameObject& sprayObject = CreateObject("RiverSprays");
        sprayObject.AddComponent<Engine::WaterSprayComponent>().SetMaxDistance(RiverSpray::kMaxDistance);
        sprayObject.AddComponent<RiverSprayUpdater>().Setup(std::move(layout), sprayWater->GetGrid(), waterSimulationHandle);
    }
    // 朝の川霧（plan_mist.md）: 川沿いの霧の箱と、谷の低い所の高さの霧。濃さは時刻と天気で決める
    if (const ValleyTerrain* const mistValley = m_flow->FindValley(); mistValley != nullptr) {
        CreateObject("MorningMist").AddComponent<MorningMist>().Setup(*mistValley->m_data, camera.GetHandle(), dayClock.GetHandle());
    }
    // 時刻で替わる生き物の声（l3）: 鳥と虫は拠点の周りの森に、蛙は拠点に近い川の淵に置く
    if (const ValleyTerrain* const lifeValley = m_flow->FindValley(); lifeValley != nullptr) {
        const ValleyWalkRules rules(*lifeValley->m_data);
        const WalkPosition center{ kCampPrototypeX, ToEngineValleyZ(kCampPrototypeZ) };
        std::vector<LifeAmbience::Spot> spots;
        for (int i = 0; i < 6; ++i) {
            const float angle = 1.1f * static_cast<float>(i) + 0.4f;
            const float radius = 14.0f + 4.0f * static_cast<float>(i % 3);
            const WalkPosition at{ center.m_x + std::sin(angle) * radius, center.m_z + std::cos(angle) * radius };
            spots.push_back({ LifeVoice::Birds, Engine::Vector3(at.m_x, rules.SampleHeight(at) + 4.0f, at.m_z) });
            const WalkPosition low{ center.m_x + std::sin(angle + 0.5f) * (radius - 3.0f), center.m_z + std::cos(angle + 0.5f) * (radius - 3.0f) };
            spots.push_back({ LifeVoice::Insects, Engine::Vector3(low.m_x, rules.SampleHeight(low) + 0.3f, low.m_z) });
        }
        std::vector<RiverSoundSpot> pools = RiverSoundSpots::Compute(*lifeValley->m_data);
        std::sort(pools.begin(), pools.end(), [&center](const RiverSoundSpot& a, const RiverSoundSpot& b) {
            return std::hypot(a.m_x - center.m_x, a.m_z - center.m_z) < std::hypot(b.m_x - center.m_x, b.m_z - center.m_z);
        });
        for (std::size_t i = 0; i < std::min<std::size_t>(pools.size(), 4); ++i) {
            spots.push_back({ LifeVoice::Frogs, Engine::Vector3(pools[i].m_x, pools[i].m_y + 0.2f, pools[i].m_z) });
        }
        Engine::GameObject& life = CreateObject("LifeVoices");
        LifeAmbience& lifeAmbience = life.AddComponent<LifeAmbience>();
        lifeAmbience.Setup(spots, { m_sounds.m_birds, m_sounds.m_insects, m_sounds.m_frogs }, dayClock.GetHandle());
        lifeAmbience.SetListener(camera.GetHandle());
        // 時々鳴く声: 夜のフクロウ、昼の鳥、朝から昼のキツツキ（plan_sounds.md の 26・27）。
        // 鳴く時（回・間）と黙る時（短い方の割合・幅、長い方の幅）を交互にし、遠い版の音を 60〜100 m で鳴らす（plan_bird_calls.md の B1・B3）。
        // 音量は前の半分（距離が倍で、距離の曲線でさらに半分。合わせて約 4 分の 1）
        lifeAmbience.AddOccasionalCall({ { m_sounds.m_owl }, 20.0f, 4.0f, CallPattern{ 2, 3, 3.0f, 6.0f, 1.0f, 90.0f, 300.0f, 90.0f, 300.0f }, 0.25f });
        lifeAmbience.AddOccasionalCall({ { m_sounds.m_dayBirds[0], m_sounds.m_dayBirds[1] }, 8.0f, 16.0f,
            CallPattern{ 1, 4, 2.0f, 8.0f, 0.6f, 40.0f, 120.0f, 150.0f, 360.0f }, 0.225f });
        lifeAmbience.AddOccasionalCall({ { m_sounds.m_woodpecker[0], m_sounds.m_woodpecker[1] }, 7.0f, 15.0f,
            CallPattern{ 1, 2, 4.0f, 10.0f, 1.0f, 120.0f, 300.0f, 120.0f, 300.0f }, 0.2f });
    }
    // 確かめの道具: G01_FRAME_LOG に書く先のパスがあれば、フレームの時間を CSV に書く（描画のかくかくの調べ）
    if (char* value = nullptr; _dupenv_s(&value, nullptr, "G01_FRAME_LOG") == 0 && value != nullptr) {
        CreateObject("FrameTimeLog").AddComponent<FrameTimeLog>().Setup(value);
        std::free(value);
    }
    // 釣りの手帳（J。セーブの中身から。l2）
    if (!(m_camera == Engine::GameObjectHandle{})) {
        JournalScreen& journal = camera.AddComponent<JournalScreen>();
        journal.Setup(m_flow->GetUiFont(), m_save.m_journal, dayClock.GetHandle());
        journal.SetSounds(&m_sounds);
        // たき火で魚を焼く（持ち帰った魚のかごと、たき火の串。plan_cook.md）
        const ValleyTerrain* const cookValley = m_flow->FindValley();
        const FishingVisuals* const cookVisuals = m_flow->FindFishingVisuals();
        if (cookValley != nullptr && cookValley->m_campFire.has_value() && cookVisuals != nullptr) {
            const WalkPosition cookCamp{ kCampPrototypeX, ToEngineValleyZ(kCampPrototypeZ) };
            const WalkPosition fire = CampLayout::ComputeFire(cookCamp);
            const float fireY = CampLayout::ComputeFireHeight(ValleyWalkRules(*cookValley->m_data), cookCamp);
            std::array<Engine::Model, FishSpecies::kCount> cookFish;
            for (std::size_t i = 0; i < cookFish.size(); ++i) {
                cookFish[i] = GetServices().GetAssetManager().LoadModel(std::filesystem::path(FishSpecies::Get(static_cast<FishKind>(i)).m_modelPath), m_flow->GetModelShader());
            }
            FishCooking& cooking = camera.AddComponent<FishCooking>();
            cooking.Setup(Engine::Vector3(fire.m_x, fireY, fire.m_z), std::move(cookFish), cookVisuals->m_sharpStick, m_flow->GetModelShader(), m_save.m_basket);
            cooking.SetSounds(&m_sounds);
            // 撮りの道具が G01_SHOT_COOK を渡した時だけ、焼き加減の違う串を 3 本立てておく（見え方を撮るため）
            if (char* value = nullptr; _dupenv_s(&value, nullptr, "G01_SHOT_COOK") == 0 && value != nullptr) {
                std::free(value);
                cooking.PlaceForShot({ FishKind::Yamame, 22.0f }, 0.0f);
                cooking.PlaceForShot({ FishKind::Iwana, 26.0f }, FishCookingRule::kCookSeconds * 0.5f);
                cooking.PlaceForShot({ FishKind::Kawamutsu, 15.0f }, FishCookingRule::kCookSeconds);
            }
        }
    }
    // テントで眠って朝へ（d4）
    if (const ValleyTerrain* const restValley = m_flow->FindValley(); restValley != nullptr) {
        const WalkPosition campCenter{ kCampPrototypeX, ToEngineValleyZ(kCampPrototypeZ) };
        // 拠点へ戻る（「拠点へ戻る」の R1。戻る所は、谷を開いた後に毎フレーム少しずつ調べる。メニューは R2）
        if (camera.FindComponent<FirstPersonWalker>() != nullptr) {
            camera.AddComponent<CampReturn>().Setup(campCenter, campSeats, &restValley->m_trails);
        }
        CampRest& rest = camera.AddComponent<CampRest>();
        rest.Setup(campCenter, dayClock.GetHandle(), std::move(campSeats));
        rest.SetOnSlept([this] { WriteSave(); }); // 寝た所でセーブ（d4・d5）
        rest.SetSounds(&m_sounds);
    }
    // Esc でオプション（G01a ②。開いている間は時を止め、マウスの固定を外す。眠っている間は開かないので、CampRest と同じ物に付ける）
    if (OptionsPause* const pause = m_flow->FindOptionsPause(); pause != nullptr && !(m_camera == Engine::GameObjectHandle{})) {
        pause->SetBlocked(false);
        camera.AddComponent<OptionsMenu>().Setup(m_flow->GetUiFont(), pause, false, m_flow->FindKeyBindings());
    }

    // 谷を読めなかったときの知らせと、戻り方の案内（字体は SceneFlow が持つ物。案内のキーとボタンは GameInput::RegisterActions の割り当てに合わせる）
    if (valley == nullptr) {
        Engine::GameObject& notice = CreateObject("NoticeText");
        GameUi::AddCenteredText(notice, m_flow->GetUiFont(), kNoticePosition, kNoticeSize, kNoticeFontSize).SetText(L"谷のデータを読めなかった（ログを見る）");
    }
    // いつも出していた操作の一覧（WASD: 歩く など）は出さない（ユーザーの頼み「Game01の画面の文字は消してほしい」。2026-11-28）
    // 釣りの案内（今の状態で次にできる 1 手だけ。毎フレーム OnUpdate で入れ替える。釣りを戻す段の「変える所 7」）
    if (!(m_camera == Engine::GameObjectHandle{})) {
        Engine::GameObject& fishingGuide = CreateObject("FishingGuideText");
        m_fishingGuide = &GameUi::AddCenteredText(fishingGuide, m_flow->GetUiFont(), kFishingGuidePosition, kFishingGuideSize, kFishingGuideFontSize);
        // 持ち物と早送りの案内は、画面の左下の端に小さく、左寄せで 2 行まで（見た目の計画の S5a。ユーザーの言葉「持ち物系はどっか端っこ…に書いといてください」）
        Engine::GameObject& itemGuide = CreateObject("ItemGuideText");
        Engine::UiText& itemText = itemGuide.AddComponent<Engine::UiText>();
        itemText.SetAnchors(Engine::Vector2(0.0f, 0.0f), Engine::Vector2(0.0f, 0.0f));
        itemText.SetPivot(Engine::Vector2(0.0f, 0.0f));
        itemText.SetAnchoredPosition(GuideRouting::kEdgeMargin);
        itemText.SetSizeDelta(GuideRouting::kEdgeSize);
        itemText.SetHorizontalAlignment(Engine::UiTextHorizontalAlignment::Left);
        itemText.SetVerticalAlignment(Engine::UiTextVerticalAlignment::Bottom);
        itemText.SetWrapEnabled(true);
        itemText.SetFont(m_flow->GetUiFont());
        itemText.SetFontSize(GuideRouting::kEdgeFontSize);
        m_itemGuide = &itemText;
        // 椅子・テント・たき火の案内は、物の所に 3D の字で出す（S5b。画面で一定の大きさ、薄い背景、物に隠れる。字は点の上に乗る）
        Engine::GameObject& objectGuide = CreateObject("ObjectGuideText");
        Engine::WorldText& worldText = objectGuide.AddComponent<Engine::WorldText>();
        worldText.SetFont(m_flow->GetUiFont());
        worldText.SetFontSize(GuideRouting::kWorldFontSize);
        worldText.SetPivot(Engine::Vector2(0.5f, 1.0f));
        worldText.SetBackgroundColor(GuideRouting::kWorldBackground);
        m_objectGuide = objectGuide.GetHandle();
    }

    // LoadingScene から来たときだけ、黒から明るくする（明るくし始めるのは次のフレームから）
    if (m_shouldFadeIn) {
        m_transition.StartFadeIn();
    }
}

void RiverScene::OnUnload() { WriteSave(); }

void RiverScene::WriteSave() {
    GameSaveData data = m_save;
    if (const Engine::GameObject* const clockObject = Resolve(m_dayClock)) {
        if (const DayClock* const clock = clockObject->FindComponent<DayClock>()) {
            data.m_day = clock->GetDay();
            data.m_hour = clock->GetHour();
        }
    }
    if (const Engine::GameObject* const camera = Resolve(m_camera)) {
        if (const FirstPersonWalker* const walker = camera->FindComponent<FirstPersonWalker>()) {
            data.m_hasPosition = true;
            data.m_x = walker->GetPosition().m_x;
            data.m_z = walker->GetPosition().m_z;
            data.m_yaw = walker->GetYaw();
        }
        if (const HandItems* const items = camera->FindComponent<HandItems>()) {
            data.m_item = items->GetItem();
        }
        if (const JournalScreen* const journal = camera->FindComponent<JournalScreen>()) {
            data.m_journal = journal->GetJournal();
        }
        if (const FishCooking* const cooking = camera->FindComponent<FishCooking>()) {
            data.m_basket = cooking->GetBasketForSave();
        }
    }
    // 撮りの道具の起動（時刻か視点を渡した時）は、手元のセーブを替えない（撮りは空の利用者のフォルダで走るので、ふだんは何もしない）
    if (ReadShotTime().has_value() || ReadShotViewIndex().has_value() || ReadShotWeather().has_value()) {
        return;
    }
    if (!GetServices().GetSaveStore().TrySave(GameSave::kName, GameSave::kFormat, GameSave::kVersion, GameSave::ToJson(data))) {
        return; // 書けなければ SaveStore が Error を出してある
    }
    m_save = data;
}

void RiverScene::OnUpdate([[maybe_unused]] float deltaTime) {
    if (m_fishingGuide != nullptr && m_itemGuide != nullptr) {
        // 案内の字を集め、物の所の案内（下の真ん中）と、持ち物と早送りの案内（左下の端）に振り分ける（S5a。順は GuideRouting::Decide）
        Engine::GameObject* const camera = Resolve(m_camera);
        HandItems* const items = camera != nullptr ? camera->FindComponent<HandItems>() : nullptr;
        const CampRest* const rest = camera != nullptr ? camera->FindComponent<CampRest>() : nullptr;
        const FishCooking* const cooking = camera != nullptr ? camera->FindComponent<FishCooking>() : nullptr;
        const JournalScreen* const journal = camera != nullptr ? camera->FindComponent<JournalScreen>() : nullptr;
        const FirstPersonWalker* const walker = camera != nullptr ? camera->FindComponent<FirstPersonWalker>() : nullptr;
        GuideInputs inputs;
        if (rest != nullptr) {
            inputs.m_rest = rest->GetGuideText(); // テントの前では、眠る案内を先に出す（d4）
            inputs.m_isSleeping = rest->IsSleeping();
            inputs.m_restAnchor = rest->GetGuideAnchor(); // 椅子の上・テントの入口の前（S5b）
        }
        inputs.m_isSeated = walker != nullptr && walker->IsSeated();
        if (cooking != nullptr) {
            inputs.m_cooking = cooking->GetGuideText(); // たき火で焼く・食べる（plan_cook.md）
            inputs.m_cookingAnchor = cooking->GetGuideAnchor(); // たき火の上（S5b）
        }
        inputs.m_isJournalOpen = journal != nullptr && journal->IsOpen();
        if (items != nullptr) {
            inputs.m_items = items->GetGuideText(); // 持ち物ごとの次の 1 手（竿なら釣りの案内。いつも出していた「J: 手帳」は出さない）
        }
        const GuideTexts texts = GuideRouting::Decide(inputs);
        m_fishingGuide->SetText(std::wstring(texts.m_center));
        m_itemGuide->SetText(std::wstring(texts.m_edge));
        if (Engine::GameObject* const objectGuide = Resolve(m_objectGuide); objectGuide != nullptr) {
            if (Engine::WorldText* const worldText = objectGuide->FindComponent<Engine::WorldText>(); worldText != nullptr) {
                if (!texts.m_world.empty()) {
                    objectGuide->GetTransform().SetWorldPosition(texts.m_worldAnchor);
                }
                if (worldText->GetText() != texts.m_world) {
                    worldText->SetText(std::wstring(texts.m_world)); // 変わった時だけ（字をアトラスに入れ直すので）
                }
            }
        }
    }
    // BackToTitle（Backspace、パッドの Back）か、オプションの「タイトルへ」（G01a ③）: 暗くしてから TitleScene へ（暗くし始めた後は、もう受けない）。
    // 切り替えの手順の Update は、切り替えの操作を読んだ後に毎フレーム呼ぶ（明るくし始める時を待ち、暗くなったら切り替えを頼む）
    OptionsPause* const pause = m_flow->FindOptionsPause();
    const bool isMenuRequest = pause != nullptr && pause->ConsumeBackToTitleRequest();
    if (!m_transition.IsStarted() && (isMenuRequest || GetServices().GetInputActions().IsPressed(m_backToTitleAction))) {
        m_transition.Start(m_flow->CreateTitle());
        if (pause != nullptr) {
            pause->SetBlocked(true); // 暗くし始めた後は、オプションを開かない（G01a ②）
        }
    }
    m_transition.Update();
}
