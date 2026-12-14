#pragma once

#include <cstddef>
#include <cstdint>

namespace Engine {
    /// @brief 音を流すバス（音量をまとめて変える単位）。どのバスも主の音量の前にある（音量 = 再生の音量 × バスの音量 × 主の音量）。
    /// @note  声（ボイス）などのバスが要るゲームでは、ここに足す（kAudioBusCount も一緒に直す）。
    enum class AudioBus : std::uint8_t {
        Music,   ///< BGM
        Effects, ///< 効果音
    };

    /// @brief AudioBus の数。
    inline constexpr std::size_t kAudioBusCount = 2;
} // namespace Engine
