#pragma once

#include <cstdint>
#include <optional>

#include "Engine/Utility/Math/Vector2.h"

/// @brief 手に持つ物（持ち物のリングで選ぶ。計画 plan_day.md の d3r）。
enum class HeldItem : std::uint8_t {
    Hand,       ///< 何も持たない（リングの上）
    Rod,        ///< 釣り竿（右下）
    Flashlight, ///< 懐中電灯（左下）
};

/// @brief 持ち物のリングの選び方の決まり（D3D12 にも Scene にも触れない CPU の値。d3r）。
/// @note  リングが出ている間のマウスの動きを足し合わせた向きで選ぶ。真ん中の丸より外に出た時点で、その向きの区切りに決まる（問 12）。
class ItemRing final {
public:
    /// @brief 選び始める、動きの足し合わせの長さ（画素）と、足し合わせの長さの上限（画素）。
    static constexpr float kSelectRadius = 40.0f;
    static constexpr float kMaxRadius = 120.0f;

    /// @brief マウスの動き（画素。x は右、y は下が正）を足す。長さは kMaxRadius までにする。
    void AddMotion(const Engine::Vector2& motion);
    /// @brief 足し合わせを 0 に戻す（リングを開いた時）。
    void Reset() { m_offset = Engine::Vector2(0.0f, 0.0f); }
    [[nodiscard]] const Engine::Vector2& GetOffset() const { return m_offset; }

    /// @brief 今の向きの物（真ん中の丸の中なら std::nullopt）。
    [[nodiscard]] std::optional<HeldItem> GetSelection() const { return Select(m_offset); }

    /// @brief 向き（画素。x は右、y は下が正）の物。上（真上から ±60°）が手、右下が竿、左下が懐中電灯。長さが kSelectRadius より短ければ std::nullopt。
    [[nodiscard]] static std::optional<HeldItem> Select(const Engine::Vector2& offset);
    /// @brief 物の区切りの真ん中の、真上から右回りの角度（度。手 0、竿 120、懐中電灯 240）。
    [[nodiscard]] static float GetSectorAngleDegrees(HeldItem item);

private:
    Engine::Vector2 m_offset;
};
