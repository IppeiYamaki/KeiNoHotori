#pragma once

#include <array>
#include <cstdint>
#include <string_view>

/// @brief 釣れる魚の種（計画 plan_life.md の l1。手元の ffish.asia の CC0 のモデルを軽くした物）。
enum class FishKind : std::uint8_t {
    Iwana,     ///< ニッコウイワナ（上流の淵と落ち込み）
    Yamame,    ///< ヤマメ（流れのある淵と瀬の脇）
    Kawamutsu, ///< カワムツ（下流の緩い淵と岸の近く）
    Takahaya,  ///< タカハヤ（浅い所と岩の陰）
    Count,
};

/// @brief 魚の種ごとの決まり。
struct FishSpeciesInfo final {
    std::wstring_view m_name;      ///< 名前（手帳と知らせに出す）
    std::string_view m_modelPath;  ///< モデル（Assets からの相対パス）
    float m_modelLength = 0.18f;   ///< モデルの長さ（m。軽くした形の箱の長い辺の実測）
    float m_minSizeCm = 10.0f;     ///< 大きさの幅（cm）
    float m_maxSizeCm = 20.0f;
};

/// @brief 浮きの所の水（どの魚が掛かるかを決める元）。
struct FishSpot final {
    float m_depth = 0.0f;       ///< 深さ（m）
    float m_flowSpeed = 0.0f;   ///< 流れの速さ（m/s）
    float m_upstream = 0.5f;    ///< 上流の度合い（0 が谷の下流の端、1 が上流の端）
};

/// @brief 釣れる魚の決まり（D3D12 にも Scene にも触れない CPU の値。l1）。
/// @note  棲み分けは、渓流の魚の大まかな好みに寄せた推測の重み。
class FishSpecies final {
public:
    static constexpr std::size_t kCount = static_cast<std::size_t>(FishKind::Count);

    [[nodiscard]] static const FishSpeciesInfo& Get(FishKind kind);
    /// @brief 所ごとの、種の掛かりやすさの重み（0 以上）。
    [[nodiscard]] static std::array<float, kCount> ComputeWeights(const FishSpot& spot);
    /// @brief 所と乱数（0〜1）から掛かる種を選ぶ。
    [[nodiscard]] static FishKind Choose(const FishSpot& spot, float random);
    /// @brief 種と乱数（0〜1）から大きさ（cm。小さい方が多い）を決める。
    [[nodiscard]] static float ChooseSizeCm(FishKind kind, float random);
};
