#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string_view>
#include <vector>

#include "Game/Player/ValleyWalkRules.h"
#include "Game/River/ValleyData.h"

/// @brief 森の大岩 1 つ（試作が高さの絵に焼いた円錐の岩。Engine の座標）。
struct ValleyBoulder final {
    float m_x = 0.0f;
    float m_z = 0.0f;
    float m_radius = 0.0f;     ///< 長い向きの半径（m）
    float m_stretch = 1.0f;    ///< 細長さ（短い向きの半径は m_radius ÷ m_stretch）
    float m_angle = 0.0f;      ///< 長い向きの回り（ラジアン。+X から +Z への回り）
    float m_top = 0.0f;        ///< 根元からの高さ（m）
    float m_base = 0.0f;       ///< 真ん中の地面の高さ（m。岩を焼く前）
    bool m_isReddish = false;  ///< 赤紫の色にするか（景色の段の s2d）
};

/// @brief 川の中の大岩 1 つ（試作の渓流が高さの絵に焼いた岩。Engine の座標。渓流への作り直しの g2-8）。
struct ValleyChannelRock final {
    float m_x = 0.0f;
    float m_z = 0.0f;
    float m_radius = 0.0f;  ///< 半径（m）
    float m_top = 0.0f;     ///< 水面からの高さ（m）
    float m_surface = 0.0f; ///< 置いた所の水面の高さ（m）
};

/// @brief 川の中と水際の小石 1 つ（Engine の座標。景色の段の s2c）。
struct ValleyStone final {
    float m_x = 0.0f;
    float m_y = 0.0f;     ///< 真ん中の高さ（半分ほど沈めた所）
    float m_z = 0.0f;
    float m_size = 0.0f;  ///< 大きさ（m。0.3〜1.2）
    float m_yaw = 0.0f;   ///< 左右の回り（ラジアン）
    bool m_isInWater = false;
};

/// @brief 谷の岩の場所（試作の書き出し valley_rocks.json と、決まりで散らす小石。D3D12 にも Scene にも触れない CPU の値）。
/// @note  岩の形と岩肌はレーン N が FW12 に作る（景色の段の s2 の分け方）。ここは置く場所と色の選びと当たりだけを持つ。
struct ValleyRocks final {
    static constexpr std::uint32_t kMinStoneCount = 150;    ///< 小石の数の下（s2c）
    static constexpr std::uint32_t kMaxStoneCount = 250;    ///< 小石の数の上
    static constexpr std::uint32_t kTargetStoneCount = 200; ///< 小石の数のねらい
    static constexpr float kStoneMinSize = 0.3f;            ///< 小石の大きさ（m）
    static constexpr float kStoneMaxSize = 1.2f;
    static constexpr float kStoneSpacing = 1.5f;            ///< 小石どうしの最小の間（m）
    static constexpr float kStoneShoreWidth = 2.0f;         ///< 水際の小石を置く、水からの距離（m）
    static constexpr float kStoneMaxDepth = 1.1f;           ///< 小石を置く一番深い水深（m。川を深くした R2 で 0.8 から上げた。瀬と平瀬が 0.15〜0.3 m 深くなった分）
    static constexpr float kStoneSinkRatio = 0.4f;          ///< 大きさのうち、地面に沈める割合
    static constexpr float kObstacleRadiusScale = 0.9f;     ///< 大岩の当たりの半径（長い向きの半径に掛ける。s2e）
    static constexpr float kReddishRatio = 0.3f;            ///< 赤紫にする割合（s2d）
    static constexpr float kReddishPlungeDistance = 40.0f;  ///< 滝つぼの真ん中から、赤紫の候補にする距離（m）
    static constexpr float kPlungePrototypeX = 92.0f;       ///< 滝つぼの真ん中（試作の座標。valley_core.js の plunge）
    static constexpr float kPlungePrototypeZ = 46.0f;
    static constexpr float kGorgeMinPrototypeZ = 280.0f;    ///< 峡谷（南西の下流）にする、試作の z の下限（推測。拠点から南西に見える峡谷の辺り）

    std::vector<ValleyBoulder> m_boulders;
    std::vector<ValleyChannelRock> m_channelRocks; ///< 川の中の大岩（書き出しに channelRocks が無ければ空。水の中なので歩きの当たりは付けない）
    std::vector<ValleyStone> m_stones;

    /// @brief valley_rocks.json の中身を読む（試作の座標を Engine の座標に直す）。赤紫の選びもここで行う。
    /// @return 形が違えば std::nullopt
    [[nodiscard]] static std::optional<ValleyRocks> TryParse(std::string_view text);
    /// @brief フォルダの valley_rocks.json を読む（無いか読めなければ Error を出して std::nullopt）。
    [[nodiscard]] static std::optional<ValleyRocks> TryLoad(const std::filesystem::path& directory);

    /// @brief 川の中と水際の小石の場所を、決まった乱数で決める（流れが速く浅い所ほど多い。s2c）。
    [[nodiscard]] static std::vector<ValleyStone> ComputeStones(const ValleyData& data, std::uint32_t seed = 1);

    /// @brief 大岩の歩きの当たり（s2e）。
    [[nodiscard]] std::vector<WalkObstacle> ComputeObstacles() const;
};
