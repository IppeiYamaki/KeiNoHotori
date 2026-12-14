#include "Engine/Platform/Audio/SpatialAudio.h"

#include <cmath>
#include <format>

#include <Windows.h>

#include <x3daudio.h>

#include "Engine/Utility/Logger.h"

// X3DAudio の関数は xaudio2.lib（xaudio2_9.dll）にある（AudioSystem.cpp と同じライブラリ）
#pragma comment(lib, "xaudio2.lib")

namespace Engine {
    namespace {
        static_assert(sizeof(X3DAUDIO_HANDLE) == 20, "X3DAUDIO_HANDLE size changed; update SpatialAudioCalculator::kHandleSize.");

        constexpr std::uint32_t kMaxOutputChannels = 8;      ///< 7.1 まで
        constexpr std::size_t kDistanceCurvePointCount = 16; ///< 距離の曲線の点の数（近い距離から遠い距離まで）

        /// @brief 長さ 1 にする。短すぎれば fallback を返す。
        [[nodiscard]] Vector3 NormalizeOr(const Vector3& value, const Vector3& fallback) {
            const float length = value.Length();
            return std::isfinite(length) && length > 1e-6f ? value / length : fallback;
        }

        [[nodiscard]] X3DAUDIO_VECTOR ToX3DAudio(const Vector3& value) { return { value.x, value.y, value.z }; }
    } // namespace

    bool SpatialAudioCalculator::Initialize(std::uint32_t speakerChannelMask, std::uint32_t outputChannelCount) {
        m_outputChannelCount = 0;
        if (outputChannelCount < 1 || outputChannelCount > kMaxOutputChannels) {
            ENGINE_LOG_ERROR(std::format("failed: {} output channels are not supported for 3D audio (1 to {}).", outputChannelCount, kMaxOutputChannels));
            return false;
        }
        const UINT32 mask = speakerChannelMask != 0 ? speakerChannelMask : static_cast<UINT32>(SPEAKER_STEREO);
        const HRESULT result = X3DAudioInitialize(mask, X3DAUDIO_SPEED_OF_SOUND, reinterpret_cast<BYTE*>(m_handle.data()));
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: X3DAudioInitialize (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            return false;
        }
        m_outputChannelCount = outputChannelCount;
        return true;
    }

    bool SpatialAudioCalculator::Calculate(const AudioListenerPose& listener, const AudioEmitterSettings& emitter, std::uint32_t sourceChannelCount, std::span<float> matrix) const {
        if (!IsInitialized() || sourceChannelCount < 1 || sourceChannelCount > 2 || matrix.size() < static_cast<std::size_t>(sourceChannelCount) * m_outputChannelCount) {
            return false;
        }
        // 距離の曲線は 0 < 近い距離 < 遠い距離 のときだけ作れる（AudioEmitterSettings は誰でも書けるので、ここでも確かめる）
        const bool isValidRange = std::isfinite(emitter.m_minDistance) && std::isfinite(emitter.m_maxDistance) && emitter.m_minDistance > 0.0f &&
            emitter.m_maxDistance > emitter.m_minDistance;
        if (!isValidRange) {
            return false;
        }

        // X3DAudio は前と上が直交した長さ 1 の向きを求めるので、ここで直す（上は前に直交する成分だけ使う）
        const Vector3 forward = NormalizeOr(listener.m_forward, Vector3::Forward());
        const Vector3 fallbackUp = std::abs(forward.y) < 0.99f ? Vector3::Up() : Vector3::Forward();
        Vector3 up = NormalizeOr(listener.m_up - forward * listener.m_up.Dot(forward), Vector3::Zero());
        if (up == Vector3::Zero()) {
            up = NormalizeOr(fallbackUp - forward * fallbackUp.Dot(forward), Vector3::Up());
        }
        X3DAUDIO_LISTENER x3dListener = {};
        x3dListener.OrientFront = ToX3DAudio(forward);
        x3dListener.OrientTop = ToX3DAudio(up);
        x3dListener.Position = ToX3DAudio(listener.m_position);

        // 距離の曲線: 距離は遠い距離を 1 にした割合。近い距離までは 1、そこから 近い距離 ÷ 距離 で減り、最後の点（遠い距離）で 0
        const float minDistance = emitter.m_minDistance;
        const float maxDistance = emitter.m_maxDistance;
        X3DAUDIO_DISTANCE_CURVE_POINT points[kDistanceCurvePointCount + 1] = {};
        points[0] = { 0.0f, 1.0f };
        for (std::size_t i = 1; i <= kDistanceCurvePointCount; ++i) {
            // 近い距離から遠い距離まで、等比に並べる（近い所ほど細かく）
            const float t = static_cast<float>(i - 1) / static_cast<float>(kDistanceCurvePointCount - 1);
            const float distance = minDistance * std::pow(maxDistance / minDistance, t);
            const float gain = i == kDistanceCurvePointCount ? 0.0f : minDistance / distance;
            points[i] = { i == kDistanceCurvePointCount ? 1.0f : distance / maxDistance, gain };
        }
        X3DAUDIO_DISTANCE_CURVE curve = { points, static_cast<UINT32>(kDistanceCurvePointCount + 1) };

        // ステレオの 2 つのチャンネルも、出どころの位置に重ねる（半径 0、向き 0）
        FLOAT32 azimuths[2] = { 0.0f, 0.0f };
        X3DAUDIO_EMITTER x3dEmitter = {};
        x3dEmitter.OrientFront = { 0.0f, 0.0f, 1.0f };
        x3dEmitter.OrientTop = { 0.0f, 1.0f, 0.0f };
        x3dEmitter.Position = ToX3DAudio(emitter.m_position);
        x3dEmitter.ChannelCount = sourceChannelCount;
        x3dEmitter.ChannelRadius = 0.0f;
        x3dEmitter.pChannelAzimuths = azimuths;
        x3dEmitter.pVolumeCurve = &curve;
        x3dEmitter.CurveDistanceScaler = maxDistance;
        x3dEmitter.DopplerScaler = 1.0f;

        FLOAT32 coefficients[2 * kMaxOutputChannels] = {};
        X3DAUDIO_DSP_SETTINGS dsp = {};
        dsp.SrcChannelCount = sourceChannelCount;
        dsp.DstChannelCount = m_outputChannelCount;
        dsp.pMatrixCoefficients = coefficients;
        X3DAudioCalculate(reinterpret_cast<const BYTE*>(m_handle.data()), &x3dListener, &x3dEmitter, X3DAUDIO_CALCULATE_MATRIX, &dsp);

        // ステレオの 2 つのチャンネルは同じ所に重ねるので、そのままでは出力で足されて約 2 倍（+6 dB）になる。元のチャンネルの数で割り、
        // モノラルの音と同じ大きさにそろえる
        const float channelScale = 1.0f / static_cast<float>(sourceChannelCount);
        const std::size_t count = static_cast<std::size_t>(sourceChannelCount) * m_outputChannelCount;
        for (std::size_t i = 0; i < count; ++i) {
            matrix[i] = coefficients[i] * channelScale;
        }
        return true;
    }
} // namespace Engine
