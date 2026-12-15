#include "Engine/Core/EngineSettings.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <string>
#include <string_view>

#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief 窓の幅か高さを範囲に収める（外れていれば Warn）。
        [[nodiscard]] int ClampWindowSize(std::string_view key, int value) {
            const int clamped = std::clamp(value, EngineSettings::kMinWindowSize, EngineSettings::kMaxWindowSize);
            if (clamped != value) {
                ENGINE_LOG_WARN(std::format("settings: {} {} is out of range ({} to {}) and is clamped to {}.", key, value, EngineSettings::kMinWindowSize, EngineSettings::kMaxWindowSize, clamped));
            }
            return clamped;
        }

        /// @brief 音量を 0〜1 に収める（外れているか有限でなければ Warn。有限でなければ fallback）。
        [[nodiscard]] float ClampVolume(std::string_view key, double value, float fallback) {
            if (!std::isfinite(value)) {
                ENGINE_LOG_WARN(std::format("settings: {} is not a finite number and the default {} is used.", key, fallback));
                return fallback;
            }
            const double clamped = std::clamp(value, 0.0, 1.0);
            if (clamped != value) {
                ENGINE_LOG_WARN(std::format("settings: {} {} is out of range (0 to 1) and is clamped to {}.", key, value, clamped));
            }
            return static_cast<float>(clamped);
        }

        /// @brief LOD の品質の偏りを QualitySettings::kMinLodBias〜kMaxLodBias に収める（外れているか有限でなければ Warn。有限でなければ fallback）。
        [[nodiscard]] float ClampLodBias(double value, float fallback) {
            if (!std::isfinite(value)) {
                ENGINE_LOG_WARN(std::format("settings: graphics.lodBias is not a finite number and the default {} is used.", fallback));
                return fallback;
            }
            const double clamped = std::clamp(value, static_cast<double>(QualitySettings::kMinLodBias), static_cast<double>(QualitySettings::kMaxLodBias));
            if (clamped != value) {
                ENGINE_LOG_WARN(std::format("settings: graphics.lodBias {} is out of range ({} to {}) and is clamped to {}.", value, QualitySettings::kMinLodBias,
                    QualitySettings::kMaxLodBias, clamped));
            }
            return static_cast<float>(clamped);
        }
    } // namespace

    JsonValue EngineSettings::ToJson() const {
        JsonValue window = JsonValue::MakeObject();
        window.Set("width", m_windowWidth).Set("height", m_windowHeight).Set("fullscreen", m_isFullscreen).Set("maximized", m_isMaximized);
        JsonValue graphics = JsonValue::MakeObject();
        graphics.Set("msaa", m_msaaSampleCount).Set("lodBias", m_lodBias).Set("frameLatencyWaitable", m_isFrameLatencyWaitable).Set("maxFrameLatency", m_maxFrameLatency).Set("gpuUploadHeap", m_isGpuUploadHeapEnabled).Set("renderGraph", m_isRenderGraphEnabled).Set("presentInterval", m_presentInterval).Set("meshShaderPath", std::string(ToSettingName(m_meshShaderPath)));
        JsonValue audio = JsonValue::MakeObject();
        audio.Set("master", m_masterVolume).Set("music", m_musicVolume).Set("effects", m_effectsVolume);
        JsonValue debug = JsonValue::MakeObject();
        debug.Set("language", m_debugLanguage).Set("codeEditor", m_debugCodeEditor);
        JsonValue recentScenes = JsonValue::MakeArray();
        for (const std::string& path : m_debugRecentScenes) {
            recentScenes.Add(JsonValue(path));
        }
        debug.Set("recentScenes", std::move(recentScenes));
        JsonValue data = JsonValue::MakeObject();
        data.Set("window", std::move(window));
        data.Set("vsync", m_isVSyncEnabled);
        data.Set("graphics", std::move(graphics));
        data.Set("audio", std::move(audio));
        data.Set("debug", std::move(debug));
        return data;
    }

    EngineSettings EngineSettings::FromJson(const JsonValue& data, const EngineSettings& defaults) {
        EngineSettings settings = defaults;
        if (!data.IsObject()) {
            ENGINE_LOG_WARN("settings: the data is not an object and the defaults are used.");
            return settings;
        }
        if (const JsonValue* window = data.Find("window")) {
            settings.m_windowWidth = ClampWindowSize("window.width", window->GetMemberInt("width", defaults.m_windowWidth));
            settings.m_windowHeight = ClampWindowSize("window.height", window->GetMemberInt("height", defaults.m_windowHeight));
            settings.m_isFullscreen = window->GetMemberBool("fullscreen", defaults.m_isFullscreen);
            settings.m_isMaximized = window->GetMemberBool("maximized", defaults.m_isMaximized); // 8d（無い settings.json は既定）
        }
        settings.m_isVSyncEnabled = data.GetMemberBool("vsync", defaults.m_isVSyncEnabled);
        if (const JsonValue* graphics = data.Find("graphics")) {
            // 1、2、4、8 に収める（GPU が扱えるかは、起動のときに RenderSystem が見る）
            const int sampleCount = graphics->GetMemberInt("msaa", defaults.m_msaaSampleCount);
            settings.m_msaaSampleCount = ClampMsaaSampleCount(sampleCount);
            if (settings.m_msaaSampleCount != sampleCount) {
                ENGINE_LOG_WARN(std::format("settings: graphics.msaa {} is not 1, 2, 4 or 8 and {} is used.", sampleCount, settings.m_msaaSampleCount));
            }
            // LOD の品質の偏り（DOD-2a の ③。無い項目と型の違う値は既定。範囲の外は収める）
            settings.m_lodBias = ClampLodBias(graphics->GetMemberNumber("lodBias", defaults.m_lodBias), defaults.m_lodBias);
            // DXGI のフレーム待機（Backlog 14。無い項目と型の違う値は既定。先行フレーム数は 1〜3 に収める）
            settings.m_isFrameLatencyWaitable = graphics->GetMemberBool("frameLatencyWaitable", defaults.m_isFrameLatencyWaitable);
            // 物の表を GPU Upload Heap に置くか（Backlog 15。無い項目と型の違う値は既定）
            settings.m_isGpuUploadHeapEnabled = graphics->GetMemberBool("gpuUploadHeap", defaults.m_isGpuUploadHeapEnabled);
            // 後処理を Render Graph の道で描くか（Backlog 16。無い項目と型の違う値は既定）
            settings.m_isRenderGraphEnabled = graphics->GetMemberBool("renderGraph", defaults.m_isRenderGraphEnabled);
            // メッシュシェーダーの道（DOD-2 の ⑩。無い項目と型の違う値は既定。知らない文字は既定にして Warn）
            const std::string_view meshShaderPath = graphics->GetMemberString("meshShaderPath", ToSettingName(defaults.m_meshShaderPath));
            if (const std::optional<MeshShaderPathMode> mode = ParseMeshShaderPathMode(meshShaderPath)) {
                settings.m_meshShaderPath = *mode;
            }
            else {
                ENGINE_LOG_WARN(std::format("settings: graphics.meshShaderPath '{}' is unknown (auto, on or off) and '{}' is used.", meshShaderPath, ToSettingName(defaults.m_meshShaderPath)));
                settings.m_meshShaderPath = defaults.m_meshShaderPath;
            }
            const int maxFrameLatency = graphics->GetMemberInt("maxFrameLatency", defaults.m_maxFrameLatency);
            settings.m_maxFrameLatency = std::clamp(maxFrameLatency, kMinMaxFrameLatency, kMaxMaxFrameLatency);
            if (settings.m_maxFrameLatency != maxFrameLatency) {
                ENGINE_LOG_WARN(std::format("settings: graphics.maxFrameLatency {} is out of range ({} to {}) and is clamped to {}.", maxFrameLatency, kMinMaxFrameLatency,
                    kMaxMaxFrameLatency, settings.m_maxFrameLatency));
            }
            // 画面の書き換えの何回に 1 回出すか（0 が自動。無い項目と型の違う値は既定。範囲の外は自動にする）
            const int presentInterval = graphics->GetMemberInt("presentInterval", defaults.m_presentInterval);
            settings.m_presentInterval = presentInterval >= kPresentIntervalAuto && presentInterval <= kMaxPresentInterval ? presentInterval : kPresentIntervalAuto;
            if (settings.m_presentInterval != presentInterval) {
                ENGINE_LOG_WARN(std::format("settings: graphics.presentInterval {} is out of range (0 for auto, 1 or 2) and auto is used.", presentInterval));
            }
        }
        if (const JsonValue* audio = data.Find("audio")) {
            settings.m_masterVolume = ClampVolume("audio.master", audio->GetMemberNumber("master", defaults.m_masterVolume), defaults.m_masterVolume);
            settings.m_musicVolume = ClampVolume("audio.music", audio->GetMemberNumber("music", defaults.m_musicVolume), defaults.m_musicVolume);
            settings.m_effectsVolume = ClampVolume("audio.effects", audio->GetMemberNumber("effects", defaults.m_effectsVolume), defaults.m_effectsVolume);
        }
        if (const JsonValue* debug = data.Find("debug")) {
            const std::string_view language = debug->GetMemberString("language", defaults.m_debugLanguage);
            if (language == kLanguageJapanese || language == kLanguageEnglish) {
                settings.m_debugLanguage = std::string(language);
            }
            else {
                ENGINE_LOG_WARN(std::format("settings: debug.language '{}' is unknown (japanese or english) and '{}' is used.", language, defaults.m_debugLanguage));
                settings.m_debugLanguage = defaults.m_debugLanguage;
            }
            // 既定のエディターの名前（レーン J）。空の文字は既定に戻す（正しい名前かは、Debug の窓が見つけたエディターと比べる）
            const std::string_view codeEditor = debug->GetMemberString("codeEditor", defaults.m_debugCodeEditor);
            settings.m_debugCodeEditor = codeEditor.empty() ? defaults.m_debugCodeEditor : std::string(codeEditor);
            // 最近の Scene（エンジン化の E2 ⑤）。文字でない物と空の文字は飛ばし、上限で切る（ファイルがあるかは、メニューが出すときに見る）
            settings.m_debugRecentScenes.clear();
            if (const JsonValue* recentScenes = debug->Find("recentScenes"); recentScenes != nullptr && recentScenes->IsArray()) {
                for (std::size_t i = 0; i < recentScenes->GetSize() && settings.m_debugRecentScenes.size() < kMaxRecentScenes; ++i) {
                    const JsonValue& path = *recentScenes->At(i);
                    if (path.IsString() && !path.GetString().empty()) {
                        settings.m_debugRecentScenes.emplace_back(path.GetString());
                    }
                }
            }
        }
        return settings;
    }
} // namespace Engine
