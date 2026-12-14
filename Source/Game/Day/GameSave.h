#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

#include "Engine/Utility/Json.h"
#include "Game/Day/DayCycle.h"
#include "Game/Camp/FishBasket.h"
#include "Game/Fishing/FishingJournal.h"
#include "Game/Items/ItemRing.h"

/// @brief ゲームのセーブの中身（計画 plan_day.md の d5）。
struct GameSaveData final {
    std::uint32_t m_day = 1;               ///< 何日目（1 から）
    float m_hour = DayCycle::kStartHour;   ///< 時刻（時）
    bool m_hasPosition = false;            ///< 立っていた所を残したか（無ければ拠点の始まりから）
    float m_x = 0.0f;                      ///< 立っていた所（Engine の座標）
    float m_z = 0.0f;
    float m_yaw = 0.0f;                    ///< 向き（ラジアン）
    HeldItem m_item = HeldItem::Hand;      ///< 持っていた物
    FishingJournal m_journal;              ///< 釣りの手帳（l2）
    FishBasket m_basket;                   ///< 持ち帰った魚のかご（たき火で魚を焼く段の c5）
};

/// @brief ゲームのセーブ（FW12 の SaveStore で、利用者のフォルダの game01_save.json に書く。D3D12 にも Scene にも触れない CPU の値。d5）。
/// @note  書く時: テントで眠った時と、川辺の Scene を下ろす時（終える・タイトルへ戻る）。読む時: 川辺の Scene を開く時。
namespace GameSave {
    /// @brief ファイルの名前と形式と版。
    inline constexpr std::string_view kName = "game01_save";
    inline constexpr std::string_view kFormat = "game01_save";
    inline constexpr int kVersion = 1;

    /// @brief 中身を JSON にする。
    [[nodiscard]] Engine::JsonValue ToJson(const GameSaveData& data);
    /// @brief JSON から中身を読む（読めない値は既定の値にする。日・時刻・位置が有限でなければ std::nullopt）。
    [[nodiscard]] std::optional<GameSaveData> FromJson(const Engine::JsonValue& json);
} // namespace GameSave
