#include "Engine/Core/RegressionRun.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

#include "Engine/Utility/Json.h"

namespace Engine {
    namespace {
        /// @brief 組のファイルで使える名前。
        constexpr std::string_view kCaseKeys[] = { "scene", "width", "height", "msaa", "vsync", "fixed_step", "seed", "warmup_frames", "measure_frames", "shots",
            "load_timeout_frames", "note" };

        /// @brief 0 以上の整数の項目を読む（無ければ fallback のまま true。整数でなければ誤り）。
        bool TryReadCount(const JsonValue& root, std::string_view key, std::uint32_t minimum, std::uint32_t& inOutValue, std::string* outError) {
            const JsonValue* value = root.Find(key);
            if (value == nullptr) {
                return true;
            }
            const double number = value->GetNumber(-1.0);
            if (!value->IsNumber() || number < static_cast<double>(minimum) || number > 1.0e9 || std::floor(number) != number) {
                if (outError != nullptr) {
                    *outError = std::format("\"{}\" must be an integer of {} or more.", key, minimum);
                }
                return false;
            }
            inOutValue = static_cast<std::uint32_t>(number);
            return true;
        }

        /// @brief CSV の 1 つの値（負なら空）。
        void AppendCsvValue(std::string& text, double value) {
            text += ',';
            if (value >= 0.0) {
                text += std::format("{:.4f}", value);
            }
        }
    } // namespace

    std::optional<RegressionCase> TryParseRegressionCase(std::string_view text, std::string* outError) {
        JsonParseError parseError;
        const std::optional<JsonValue> root = TryParseJson(text, &parseError);
        if (!root.has_value()) {
            if (outError != nullptr) {
                *outError = "the case file is not JSON (" + DescribeJsonParseError(parseError) + ").";
            }
            return std::nullopt;
        }
        const JsonObject* members = root->FindObject();
        if (members == nullptr) {
            if (outError != nullptr) {
                *outError = "the case file must be a JSON object.";
            }
            return std::nullopt;
        }
        for (const JsonMember& member : *members) {
            if (std::find(std::begin(kCaseKeys), std::end(kCaseKeys), member.m_key) == std::end(kCaseKeys)) {
                if (outError != nullptr) {
                    *outError = std::format("unknown key \"{}\" in the case file.", member.m_key);
                }
                return std::nullopt;
            }
        }
        RegressionCase result;
        result.m_sourceText = std::string(text);
        const JsonValue* scene = root->Find("scene");
        if (scene == nullptr || !scene->IsString() || scene->GetString().empty()) {
            if (outError != nullptr) {
                *outError = "\"scene\" (the scene name) is required.";
            }
            return std::nullopt;
        }
        result.m_scene = std::string(scene->GetString());
        std::uint32_t width = static_cast<std::uint32_t>(result.m_width);
        std::uint32_t height = static_cast<std::uint32_t>(result.m_height);
        if (!TryReadCount(*root, "width", 64, width, outError) || !TryReadCount(*root, "height", 64, height, outError) ||
            !TryReadCount(*root, "msaa", 1, result.m_msaaSampleCount, outError) || !TryReadCount(*root, "seed", 0, result.m_seed, outError) ||
            !TryReadCount(*root, "warmup_frames", 0, result.m_warmUpFrames, outError) || !TryReadCount(*root, "measure_frames", 1, result.m_measureFrames, outError) ||
            !TryReadCount(*root, "load_timeout_frames", 1, result.m_loadTimeoutFrames, outError)) {
            return std::nullopt;
        }
        if (width > 16384 || height > 16384) {
            if (outError != nullptr) {
                *outError = "\"width\" and \"height\" must be 16384 or less.";
            }
            return std::nullopt;
        }
        result.m_width = static_cast<int>(width);
        result.m_height = static_cast<int>(height);
        if (const JsonValue* vsync = root->Find("vsync")) {
            if (!vsync->IsBool()) {
                if (outError != nullptr) {
                    *outError = "\"vsync\" must be true or false.";
                }
                return std::nullopt;
            }
            result.m_isVSyncEnabled = vsync->GetBool();
        }
        if (const JsonValue* step = root->Find("fixed_step")) {
            const double seconds = step->GetNumber(-1.0);
            if (!step->IsNumber() || !(seconds > 0.0) || seconds > 1.0) {
                if (outError != nullptr) {
                    *outError = "\"fixed_step\" must be seconds greater than 0 and up to 1.";
                }
                return std::nullopt;
            }
            result.m_fixedStepSeconds = seconds;
        }
        if (const JsonValue* shots = root->Find("shots")) {
            const JsonArray* items = shots->FindArray();
            if (items == nullptr) {
                if (outError != nullptr) {
                    *outError = "\"shots\" must be an array of frame numbers.";
                }
                return std::nullopt;
            }
            const std::uint64_t firstAllowed = static_cast<std::uint64_t>(result.m_warmUpFrames) + result.m_measureFrames;
            for (const JsonValue& item : *items) {
                const double number = item.GetNumber(-1.0);
                if (!item.IsNumber() || number < 0.0 || number > 1.0e9 || std::floor(number) != number) {
                    if (outError != nullptr) {
                        *outError = "\"shots\" must hold integer frame numbers.";
                    }
                    return std::nullopt;
                }
                const auto frame = static_cast<std::uint32_t>(number);
                if (frame < firstAllowed) {
                    if (outError != nullptr) {
                        *outError = std::format("shot frame {} is inside the warm-up or measured frames (shots must be {} or later).", frame, firstAllowed);
                    }
                    return std::nullopt;
                }
                if (!result.m_shots.empty() && frame <= result.m_shots.back()) {
                    if (outError != nullptr) {
                        *outError = "\"shots\" must be in increasing order without duplicates.";
                    }
                    return std::nullopt;
                }
                result.m_shots.push_back(frame);
            }
        }
        return result;
    }

    std::string_view GetRegressionPhaseName(RegressionPhase phase) {
        switch (phase) {
        case RegressionPhase::Loading:
            return "loading";
        case RegressionPhase::WarmUp:
            return "warmup";
        case RegressionPhase::Measure:
            return "measure";
        case RegressionPhase::Shots:
            return "shots";
        case RegressionPhase::Done:
            return "completed";
        case RegressionPhase::Failed:
            return "failed";
        }
        return "unknown";
    }

    RegressionRun::RegressionRun(RegressionCase regressionCase) : m_case(std::move(regressionCase)) {}

    RegressionFrameAction RegressionRun::BeginFrame(bool isSceneReady, std::optional<std::size_t> pendingLoads) {
        RegressionFrameAction action;
        if (m_phase == RegressionPhase::Done || m_phase == RegressionPhase::Failed) {
            action.m_phase = m_phase;
            action.m_shouldQuit = true;
            return action;
        }
        if (!m_hasSceneStarted) {
            if (!isSceneReady) {
                ++m_loadingFrames;
                if (m_loadingFrames > m_case.m_loadTimeoutFrames) {
                    Fail(std::format("the scene \"{}\" did not start within {} frames.", m_case.m_scene, m_case.m_loadTimeoutFrames));
                    action.m_phase = m_phase;
                    action.m_shouldQuit = true;
                    return action;
                }
                action.m_phase = RegressionPhase::Loading;
                return action;
            }
            m_hasSceneStarted = true;
            m_sceneFrame = 0;
        }
        else {
            ++m_sceneFrame;
        }
        const std::uint32_t measureStart = m_case.m_warmUpFrames;
        const std::uint64_t measureEnd = static_cast<std::uint64_t>(m_case.m_warmUpFrames) + m_case.m_measureFrames;
        if (m_sceneFrame < measureStart) {
            m_phase = RegressionPhase::WarmUp;
        }
        else if (m_sceneFrame < measureEnd) {
            if (m_phase != RegressionPhase::Measure) {
                m_pendingLoadsAtMeasureStart = pendingLoads;
            }
            m_phase = RegressionPhase::Measure;
        }
        else {
            m_phase = RegressionPhase::Shots;
        }
        action.m_phase = m_phase;
        if (m_phase == RegressionPhase::Shots) {
            if (m_nextShot < m_case.m_shots.size() && m_case.m_shots[m_nextShot] == m_sceneFrame) {
                action.m_shotFrame = m_sceneFrame;
                ++m_nextShot;
            }
            // 最後の撮影のフレーム（撮る物が無ければ、計測の後の最初のフレーム）で終える。このフレームは描いて撮ってから終わる
            if (m_nextShot >= m_case.m_shots.size()) {
                m_phase = RegressionPhase::Done;
                action.m_shouldQuit = true;
            }
        }
        return action;
    }

    void RegressionRun::RecordFrame(double frameMilliseconds, std::span<const RegressionSectionSample> sections) {
        if (m_phase != RegressionPhase::Measure) {
            return;
        }
        Row row;
        row.m_sceneFrame = m_sceneFrame;
        row.m_frameMilliseconds = frameMilliseconds;
        row.m_cpu.assign(m_sectionNames.size(), -1.0);
        row.m_gpu.assign(m_sectionNames.size(), -1.0);
        for (const RegressionSectionSample& sample : sections) {
            const std::size_t index = FindOrAddSection(sample.m_name);
            if (index >= row.m_cpu.size()) {
                row.m_cpu.resize(index + 1, -1.0);
                row.m_gpu.resize(index + 1, -1.0);
            }
            row.m_cpu[index] = sample.m_cpuMilliseconds;
            row.m_gpu[index] = sample.m_gpuMilliseconds;
        }
        m_rows.push_back(std::move(row));
    }

    void RegressionRun::RecordStartupFrame(double frameMilliseconds) {
        // 起動の間 = 読み込みの段と、場面のフレーム 0 からウォームアップの終わりまで（ウォームアップが 0 の組も、場面のフレーム 0 は入れる。初描画を測る組のため）
        const std::uint32_t startupSceneFrames = std::max<std::uint32_t>(m_case.m_warmUpFrames, 1);
        if (!m_hasSceneStarted || m_sceneFrame < startupSceneFrames) {
            m_maxStartupFrameMilliseconds = std::max(m_maxStartupFrameMilliseconds, frameMilliseconds);
            if (m_hasSceneStarted && m_sceneFrame == 0 && m_firstSceneFrameMilliseconds < 0.0) {
                m_firstSceneFrameMilliseconds = frameMilliseconds;
            }
        }
    }

    void RegressionRun::Fail(std::string reason) {
        if (m_phase == RegressionPhase::Done || m_phase == RegressionPhase::Failed) {
            return;
        }
        m_failureReason = std::move(reason);
        m_phase = RegressionPhase::Failed;
    }

    std::size_t RegressionRun::FindOrAddSection(std::string_view name) {
        for (std::size_t index = 0; index < m_sectionNames.size(); ++index) {
            if (m_sectionNames[index] == name) {
                return index;
            }
        }
        m_sectionNames.emplace_back(name);
        return m_sectionNames.size() - 1;
    }

    std::string RegressionRun::BuildFramesCsv(std::string_view gpuFrameSectionName) const {
        std::optional<std::size_t> gpuFrameIndex;
        for (std::size_t index = 0; index < m_sectionNames.size(); ++index) {
            if (m_sectionNames[index] == gpuFrameSectionName) {
                gpuFrameIndex = index;
            }
        }
        std::string text = "frame,frame_ms,gpu_frame_ms";
        for (const std::string& name : m_sectionNames) {
            text += std::format(",{}_cpu_ms,{}_gpu_ms", name, name);
        }
        text += '\n';
        for (const Row& row : m_rows) {
            text += std::format("{},{:.4f}", row.m_sceneFrame, row.m_frameMilliseconds);
            AppendCsvValue(text, gpuFrameIndex.has_value() && *gpuFrameIndex < row.m_gpu.size() ? row.m_gpu[*gpuFrameIndex] : -1.0);
            for (std::size_t index = 0; index < m_sectionNames.size(); ++index) {
                AppendCsvValue(text, index < row.m_cpu.size() ? row.m_cpu[index] : -1.0);
                AppendCsvValue(text, index < row.m_gpu.size() ? row.m_gpu[index] : -1.0);
            }
            text += '\n';
        }
        return text;
    }

    std::string RegressionRun::BuildRunJson(const RegressionEnvironment& environment) const {
        JsonValue root = JsonValue::MakeObject();
        root.Set("format", "fw12_regression_run");
        root.Set("version", 1);
        root.Set("result", GetRegressionPhaseName(m_phase));
        if (m_phase == RegressionPhase::Failed) {
            root.Set("failure", m_failureReason);
        }
        JsonValue adapter = JsonValue::MakeObject();
        adapter.Set("name", environment.m_adapterName);
        adapter.Set("vendor_id", environment.m_vendorId);
        adapter.Set("device_id", environment.m_deviceId);
        adapter.Set("driver", environment.m_driverVersion);
        root.Set("adapter", std::move(adapter));
        JsonValue build = JsonValue::MakeObject();
        build.Set("configuration", environment.m_buildConfiguration);
        build.Set("commit", environment.m_buildCommit);
        root.Set("build", std::move(build));
        JsonValue output = JsonValue::MakeObject();
        output.Set("width", environment.m_outputWidth);
        output.Set("height", environment.m_outputHeight);
        output.Set("msaa", environment.m_msaaSampleCount);
        output.Set("vsync", environment.m_isVSyncEnabled);
        root.Set("output", std::move(output));
        JsonValue startup = JsonValue::MakeObject();
        startup.Set("initialize_ms", environment.m_initializeMilliseconds);
        startup.Set("process_to_first_frame_ms", environment.m_processToFirstFrameMilliseconds);
        startup.Set("loading_frames", m_loadingFrames);
        startup.Set("first_scene_frame_ms", m_firstSceneFrameMilliseconds);
        startup.Set("max_startup_frame_ms", m_maxStartupFrameMilliseconds);
        if (m_pendingLoadsAtMeasureStart.has_value()) {
            startup.Set("pending_loads_at_measure_start", static_cast<std::uint64_t>(*m_pendingLoadsAtMeasureStart));
        }
        root.Set("startup", std::move(startup));
        JsonValue pipelines = JsonValue::MakeObject();
        pipelines.Set("disk_cache", environment.m_isPipelineCacheEnabled);
        pipelines.Set("loaded", environment.m_pipelinesLoaded);
        pipelines.Set("compiled", environment.m_pipelinesCompiled);
        pipelines.Set("create_ms", environment.m_pipelineCreateMilliseconds);
        root.Set("pipelines", std::move(pipelines));
        JsonValue textures = JsonValue::MakeObject();
        textures.Set("disk_cache", environment.m_isTextureCacheEnabled);
        textures.Set("loaded", environment.m_texturesLoaded);
        textures.Set("converted", environment.m_texturesConverted);
        textures.Set("load_ms", environment.m_textureLoadMilliseconds);
        textures.Set("convert_ms", environment.m_textureConvertMilliseconds);
        root.Set("textures", std::move(textures));
        root.Set("measured_frames", static_cast<std::uint64_t>(m_rows.size()));
        JsonValue shots = JsonValue::MakeArray();
        for (std::size_t index = 0; index < m_nextShot && index < m_case.m_shots.size(); ++index) {
            shots.Add(m_case.m_shots[index]);
        }
        root.Set("shots_taken", std::move(shots));
        if (std::optional<JsonValue> caseValue = TryParseJson(m_case.m_sourceText)) {
            root.Set("case", std::move(*caseValue));
        }
        return WriteJson(root);
    }
} // namespace Engine
