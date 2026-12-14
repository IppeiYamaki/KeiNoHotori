#pragma once

#include <optional>
#include <span>
#include <vector>

#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class RiverPath;

    /// @brief 滝 1 本の置き方（9 の段の 9e2w の c⑤。問 c5-1 の A: ゲームが落ち口の線・向き・滝つぼの高さ・量を渡す）。値はどれもワールド。
    struct WaterfallDesc final {
        Vector3 m_lipStart;        ///< 落ち口の線の始まり（y は落ち口の水面の高さ。両端の y の平均を使う）
        Vector3 m_lipEnd;          ///< 落ち口の線の終わり
        Vector3 m_direction;       ///< 落ちる向き（水平に直して使う。0 なら、線の始まり → 終わりを右としたときの前。WaterfallShape の説明）
        float m_poolHeight = 0.0f; ///< 滝つぼの水面の高さ（落ち口より kWaterfallMinDrop 以上低い）
        float m_amount = 1.0f;     ///< 量（0〜1。0 で消える。幕の厚み・飛び出す速さ・広がり・粒の数が追う。問 c5-4 の A）
    };

    /// @brief 落ち口と滝つぼの高さの差の最小（m。これより低い段は滝にしない）。
    inline constexpr float kWaterfallMinDrop = 0.2f;
    /// @brief 落ち口の線の長さの最小（m）。
    inline constexpr float kWaterfallMinWidth = 0.1f;
    /// @brief 落ち口から飛び出す速さ（m/秒。量 0 と量 1 の値。間は量で線形）。
    inline constexpr float kWaterfallMinLaunchSpeed = 0.4f;
    inline constexpr float kWaterfallMaxLaunchSpeed = 2.4f;
    /// @brief 落ちるほど横へ広がる幅（落差 1 m あたりの、片側の m。量 1 の値。量 0 で半分）。
    inline constexpr float kWaterfallSpreadPerMeter = 0.08f;
    /// @brief 重力（m/秒²。幕の道と粒で同じ値）。
    inline constexpr float kWaterfallGravity = 9.8f;

    /// @brief 滝 1 本の形（WaterfallDesc から作る。幕の道・滝つぼの泡の当たる線・粒の生む所が、同じ値を使う。式は Waterfall.hlsli の EvaluateWaterfallPoint と同じ）。
    /// @note  道: 落ち口の線の上の点から、前（m_forward）へ m_launchSpeed で飛び出し、重力で放物線に落ちる。時間 t の点は
    ///        中心 + 横 × (半分の幅 + 広がり × (t / 落ちる時間)²) × 横の位置 + 前 × 速さ × t − 上 × 重力 × t² / 2。滝つぼの水面に着く時間が m_fallTime。
    ///        向き: m_across は線の始まり → 終わり（水平。長さ 1）。既定の落ちる向きは m_across.Cross(上)（左手系で、m_across を右としたときの前）。
    struct WaterfallShape final {
        Vector3 m_lipCenter;         ///< 落ち口の線の真ん中（y は落ち口の水面）
        Vector3 m_across;            ///< 線の向き（水平。長さ 1）
        Vector3 m_forward;           ///< 落ちる向き（水平。長さ 1）
        float m_halfWidth = 0.0f;    ///< 落ち口の半分の幅（m）
        float m_drop = 0.0f;         ///< 落差（m）
        float m_amount = 0.0f;       ///< 量（0〜1）
        float m_launchSpeed = 0.0f;  ///< 飛び出す速さ（m/秒）
        float m_fallTime = 0.0f;     ///< 滝つぼに着くまでの秒
        float m_bottomSpread = 0.0f; ///< 滝つぼで広がった片側の幅（m）
        float m_impactSpeed = 0.0f;  ///< 滝つぼに着く時の下への速さ（m/秒）
    };

    /// @brief 置き方から形を作る。
    /// @return 有限でない値、線の水平の長さが kWaterfallMinWidth より短い、落差が kWaterfallMinDrop より小さい、渡した向きが水平に 0 に近いときは std::nullopt。
    ///         量は 0〜1 に収める（NaN は 0）
    [[nodiscard]] std::optional<WaterfallShape> TryComputeWaterfallShape(const WaterfallDesc& desc);

    /// @brief 幕の上の点（ワールド）。
    /// @param across   横の位置（−1 = 線の始まりの側、1 = 終わりの側）
    /// @param fraction 落ちる時間の割合（0 = 落ち口、1 = 滝つぼの水面）
    [[nodiscard]] Vector3 EvaluateWaterfallPoint(const WaterfallShape& shape, float across, float fraction);

    /// @brief 滝つぼで幕が水面に当たる線の真ん中（ワールド。y は滝つぼの水面）と、その片側の幅（m）。
    [[nodiscard]] Vector3 GetWaterfallImpactCenter(const WaterfallShape& shape);
    [[nodiscard]] float GetWaterfallImpactHalfWidth(const WaterfallShape& shape);

    /// @brief 川の線の滝の印（RiverPathPoint::m_isWaterfall）から、滝の置き方を作る（FW12 の見本の小川が使う。値は川の線と同じ空間）。
    /// @note  印の点 k の水位と幅が落ち口、点 k から点 k + 1 への水平の向きが落ちる向き、点 k + 1 の水位が滝つぼ。落差が kWaterfallMinDrop より小さい印は飛ばす。
    [[nodiscard]] std::vector<WaterfallDesc> MakeWaterfallsFromRivers(std::span<const RiverPath> rivers, float amount = 1.0f);
} // namespace Engine
