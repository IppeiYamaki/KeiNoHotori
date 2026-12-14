#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "Engine/Utility/Json.h"
#include "Game/Fishing/FishSpecies.h"

/// @brief 釣った魚 1 匹の記録（計画 plan_life.md の l2）。
struct FishCatch final {
    std::uint32_t m_day = 1;          ///< 何日目
    float m_hour = 0.0f;              ///< 時刻（時）
    FishKind m_kind = FishKind::Iwana;
    float m_sizeCm = 0.0f;            ///< 大きさ（cm）
    std::uint8_t m_area = 0;          ///< 場所の区画（FishingJournal::kAreaNames の番号）
    std::uint8_t m_water = 0;         ///< 水の様子（0 淵、1 瀬、2 浅瀬）
    std::uint8_t m_weather = 255;     ///< 天気（Weather::kNames の番号。255 は残していない前の記録。w6）
};

/// @brief 釣りの手帳の中身（釣った魚の記録と、種ごとの一番大きい魚と数。D3D12 にも Scene にも触れない CPU の値。l2）。
class FishingJournal final {
public:
    /// @brief 残す記録の数の上限（古い物から捨てる）。
    static constexpr std::size_t kMaxCatches = 200;
    /// @brief 場所の区画の名前（谷の z の帯。下流から上流へ。拠点と撮る視点の位置から決めた推測の区切り）と、区切りの z（m）。
    static constexpr std::array<const wchar_t*, 6> kAreaNames = { L"下流の段々", L"段の続く所", L"拠点の前", L"小さな滝の上", L"二股の滝つぼ", L"上流" };
    static constexpr std::array<float, 5> kAreaBorders = { 140.0f, 175.0f, 215.0f, 250.0f, 300.0f };
    /// @brief 水の様子の名前。
    static constexpr std::array<const wchar_t*, 3> kWaterNames = { L"淵", L"瀬", L"浅瀬" };

    /// @brief 場所の区画の番号（z から）。
    [[nodiscard]] static std::uint8_t FindArea(float z);
    /// @brief 水の様子の番号（深さと流れの速さから。深く遅ければ淵、速ければ瀬、ほかは浅瀬）。
    [[nodiscard]] static std::uint8_t ClassifyWater(float depth, float flowSpeed);
    /// @brief 場所の名前（例「拠点の前の淵」）。
    [[nodiscard]] static std::wstring FormatPlace(std::uint8_t area, std::uint8_t water);

    /// @brief 記録を足す。
    /// @return その種をはじめて釣ったか
    bool Add(const FishCatch& fishCatch);
    [[nodiscard]] const std::vector<FishCatch>& GetCatches() const { return m_catches; }
    /// @brief 種ごとの釣った数（捨てた古い記録も数える）。
    [[nodiscard]] std::uint32_t GetCount(FishKind kind) const { return m_counts[static_cast<std::size_t>(kind)]; }
    /// @brief 種ごとの一番大きい魚（まだ釣っていなければ std::nullopt）。
    [[nodiscard]] std::optional<FishCatch> GetBest(FishKind kind) const;
    /// @brief 焼いて食べた数を足す・読む（たき火で魚を焼く段の c4）。
    void AddEaten(FishKind kind) { ++m_eaten[static_cast<std::size_t>(kind)]; }
    [[nodiscard]] std::uint32_t GetEaten(FishKind kind) const { return m_eaten[static_cast<std::size_t>(kind)]; }

    /// @brief JSON にする（セーブに入れる）。
    [[nodiscard]] Engine::JsonValue ToJson() const;
    /// @brief JSON から読む（読めない記録は飛ばす）。
    [[nodiscard]] static FishingJournal FromJson(const Engine::JsonValue& json);

private:
    std::vector<FishCatch> m_catches;
    std::array<std::uint32_t, FishSpecies::kCount> m_counts{};
    std::array<std::optional<FishCatch>, FishSpecies::kCount> m_best{};
    std::array<std::uint32_t, FishSpecies::kCount> m_eaten{}; ///< 種ごとの、焼いて食べた数
};
