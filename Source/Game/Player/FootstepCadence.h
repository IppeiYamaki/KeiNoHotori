#pragma once

#include <cstdint>

/// @brief 足音の地面（計画 plan_sounds.md）。
enum class FootstepSurface : std::uint8_t {
    Soil,   ///< 土
    Leaves, ///< 落ち葉
    Stone,  ///< 川原の石
    Water,  ///< 浅瀬
};

/// @brief 足音を鳴らす時を決める（F2 の段 f の f4。D3D12 にも Scene にも触れない CPU の値）。
/// @note  歩いている間は kWalkInterval 秒、走る間は kRunInterval 秒に 1 歩。歩き始めは半分の間で 1 歩目を鳴らす。
///        止まっている間と座っている間は鳴らさず、次の歩き始めに戻す。音は地面（ChooseSurface）で選ぶ。
class FootstepCadence final {
public:
    static constexpr float kWalkInterval = 0.35f;  ///< 歩きの 1 歩の間（秒。歩き 2.5 m/s で 1 歩 0.88 m。仮の値）
    static constexpr float kRunInterval = 0.28f;  ///< 走る間の 1 歩の間（秒。走り 5.0 m/s で 1 歩 1.4 m。仮の値）
    static constexpr float kMaxStepSeconds = 0.1f; ///< 1 回の更新に使う時間の上限（秒）

    /// @brief 進める。
    /// @param deltaTime 経過時間（秒）
    /// @param isMoving  このフレームに歩いて位置が変わったか（座っている間は false を渡す）
    /// @param isRunning 走っているか（Shift か、パッドの左スティックの押し込み）
    /// @return このフレームに 1 歩を鳴らすなら true
    [[nodiscard]] bool Update(float deltaTime, bool isMoving, bool isRunning);

    /// @brief 今鳴らした 1 歩が石の音か（Update が true を返した後に読む。土と石を交互。地面で選ぶ前の古い決まりで、テストが読む）。
    [[nodiscard]] bool IsStoneStep() const { return m_isStone; }
    /// @brief 鳴らした歩の数（Update が true を返すたびに増える）。
    [[nodiscard]] std::uint32_t GetStepCount() const { return m_stepCount; }

    /// @brief 浅瀬とみなす水深（m）と、川原の石の音にする水際からの距離（m）。
    static constexpr float kWaterStepDepth = 0.02f;
    static constexpr float kStoneShoreDistance = 2.5f;
    /// @brief 地面の種類ごとの音の数。
    static constexpr std::uint32_t kVariantCount = 4;

    /// @brief 足元の水深と水際までの距離から、地面を決める（森の土の上では、歩ごとに土と落ち葉を混ぜる）。
    [[nodiscard]] static FootstepSurface ChooseSurface(float waterDepth, float shoreDistance, std::uint32_t stepCount);
    /// @brief 歩の数から、鳴らす音の番号（0〜kVariantCount-1。続けて同じ番号にしない）。
    [[nodiscard]] static std::uint32_t ChooseVariant(std::uint32_t stepCount);

private:
    float m_timeToStep = 0.0f; ///< 次の 1 歩までの残り（秒）
    bool m_wasMoving = false;
    bool m_isStone = true;     ///< 最初の 1 歩を土にするため、鳴らすときに反転する
    std::uint32_t m_stepCount = 0; ///< 鳴らした歩の数
};
