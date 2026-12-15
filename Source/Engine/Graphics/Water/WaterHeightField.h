#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class RiverPath;

    /// @brief 水の高さ場の 1 点（9 の段の 9e2w の c②）。GPU の StructuredBuffer の並びと同じ（WaterSurface.hlsli の WaterSample。20 バイト）。
    /// @note  水の深さが 0 以下の点は「水が無い」で、水面の高さには川床（地面）の高さを入れる。水の面は、4 隅のどれかに水がある枡に張り、乾いた隅は、
    ///        水のある隅の平均の高さと、その点の川床の高さの低い方に置く（WaterVS。9e2w の w1）。
    struct WaterSample final {
        float m_surfaceHeight = 0.0f; ///< 水面の高さ（ワールドの y。メートル。水の無い点では川床の高さ）
        float m_depth = 0.0f;         ///< 水の深さ（水面から底まで。メートル。0 以下は水が無い）
        float m_flowX = 0.0f;         ///< 流れの速さ（ワールドの x。m/s）
        float m_flowZ = 0.0f;         ///< 流れの速さ（ワールドの z。m/s）
        float m_foam = 0.0f;          ///< 泡の多さ（0〜1）
    };
    static_assert(sizeof(WaterSample) == 20);

    /// @brief 水の高さ場の格子の置き方（点の数と間隔。点 (i, j) はワールドの (origin.x + i × 間隔, origin.z + j × 間隔)）。
    struct WaterGridDesc final {
        Vector3 m_origin;           ///< 点 (0, 0) のワールドの位置（x と z。y は使わない）
        float m_cellSize = 1.0f;    ///< 点の間隔（メートル。0 より大きい）
        std::uint32_t m_width = 0;  ///< x の向きの点の数（2〜kWaterGridMaxSize）
        std::uint32_t m_height = 0; ///< z の向きの点の数（2〜kWaterGridMaxSize）
    };

    /// @brief 格子の 1 辺の点の数の最大（Game00 の 256 × 256 を受ける。大きすぎる格子は GPU の頂点の数が増えるので断る）。
    inline constexpr std::uint32_t kWaterGridMaxSize = 1024;

    /// @brief 格子の置き方が使えるか（間隔と位置が有限で、間隔が 0 より大きく、点の数が 2〜kWaterGridMaxSize）。
    [[nodiscard]] bool IsValidWaterGridDesc(const WaterGridDesc& desc);

    /// @brief ワールドの (x, z) の水面の高さ（周りの 4 点を双線形に混ぜる。4 点のどれかに水が無いか、格子の外なら std::nullopt）。
    ///        濡れの仕組みの水面の口（WetnessSystem::AddWaterSurface）と、ゲームの問い合わせに使う。
    /// @param samples desc の点の数（幅 × 高さ。行は z の順）の点。数が合わなければ std::nullopt
    [[nodiscard]] std::optional<float> SampleWaterSurfaceHeight(const WaterGridDesc& desc, std::span<const WaterSample> samples, float x, float z);

    /// @brief 川の線から、格子の水の点を作る（9e2w の c②。問 c-1 の A）。各点で一番近い川の線の点を探し、水際（中心線から幅の半分）の内側なら、
    ///        水位を水面の高さ、水位 − 地面の高さを深さ（0 以下なら水なし）、線の流れの向き × flowSpeed を流れにする。滝の点の上流 foamDistance メートルと、
    ///        滝の区間（落ちた先）の落ち口から foamDistance メートルは、落ち口に近いほど泡を増やす（落ち口で 1）。何本かの線があれば、深い方を採る。
    ///        水の無い点は、深さ 0、高さ groundHeight にする（9e2w の w1。WaterSample の決まり）。
    /// @param groundHeight ワールドの (x, z) の地面（川床）の高さ（彫った後の地形の高さ）
    /// @param flowSpeed    流れの速さ（m/s。0 以上）
    /// @param foamDistance 滝の前の泡の距離（メートル。0 以上）
    /// @return 点（幅 × 高さ）。desc が使えなければ空
    [[nodiscard]] std::vector<WaterSample> MakeWaterSamplesFromRivers(const WaterGridDesc& desc, std::span<const RiverPath> rivers,
        const std::function<float(float x, float z)>& groundHeight, float flowSpeed = 0.8f, float foamDistance = 3.0f);
} // namespace Engine
