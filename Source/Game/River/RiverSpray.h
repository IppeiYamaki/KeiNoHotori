#pragma once

#include <cstddef>
#include <vector>

#include "Engine/Scene/Components/WaterSprayComponent.h"
#include "Engine/Utility/Math/Vector3.h"

class RiverShallowWater;
namespace Engine {
    class TerrainHeightField;
} // namespace Engine

/// @brief 川幅いっぱいの水しぶき（しぶきの f1。計画 plan_spray_width.md・plan_spray_f1f2.md）。水が段を落ちて当たる線を、浅い水の計算の格子から見つけ、
///        FW12 の WaterSprayComponent の線と奥行きのある出どころにする（D3D12 にも Scene にも触れない CPU の値。RiverSprayUpdater だけが Component）。
/// @note  場所は読み込みの時に 1 回、初めの水（RiverWaterSimulation::GetGrid）で決める。落差と量は、読み戻した今の水で 0.25 秒ごとに直す（RiverScene の
///        RiverSprayUpdater）。幕が滝つぼまで届く滝は、その範囲だけ FW12 の当たる線から密なしぶきだけを出し、下の段の線は出さない（同じ層を二重に出さない）。
///        幕の範囲（FW12 の WaterfallShape で決める）と、落差から決める数の掛ける値（FW12 の ComputeFallSprayScale）は、呼ぶ側が渡す（この CPU の値は Engine の
///        関数を呼ばない。テストが Engine の一部だけで作れるように）。
namespace RiverSpray {
    /// @brief 当たる線とみなす、隣の枡の水面の差の最小（m）と、同じ段とみなす低い側の水面の差（m）。
    inline constexpr float kMinStep = 0.3f;
    inline constexpr float kSameStep = 0.3f;
    /// @brief 水があるとみなす深さ（m。線の両側の少なくとも一方。低い側がこれより浅い線は乾いたとみなし、量を 0 にする）。
    inline constexpr float kWetDepth = 0.05f;
    /// @brief 切れ端をつなぐ距離（境の真ん中どうし。m）と、帯にまとめる距離（m）。
    inline constexpr float kJoinGap = 1.0f;
    inline constexpr float kBandGap = 1.5f;
    /// @brief 1 つの出どころの線の長さの上限（m）。
    inline constexpr float kSegmentLength = 2.0f;
    /// @brief 出どころの奥行きの半分（m。低い枡の半分）。
    inline constexpr float kHalfDepth = 0.25f;
    /// @brief 描く地形が水面より上の所で、出どころを地形から上げる高さ（m。主の答えの A）。
    inline constexpr float kLiftAboveGround = 0.05f;
    /// @brief 強さが 1 になる、幅 1 m あたりの流量（m²/s。仮の値。f0 の落ち着いた水の帯で、半分の値 0.42、75% 0.51）。
    inline constexpr float kFullFlow = 0.5f;
    /// @brief 1 m あたりの毎秒の数（落差 0.5 m の値。ComputeFallSprayScale の層ごとの値を掛ける）。泡の輪はやめる（0）。
    inline constexpr float kDropletPerMeter = 20.0f;
    inline constexpr float kCloudPerMeter = 10.0f;
    inline constexpr float kMistPerMeter = 0.5f;
    /// @brief 高い滝の上乗せ（幕の出どころだけ）: E = clamp((落差 − kTallDropStart) ÷ kTallDropStep, 0, kTallExtraMax)。FW12 の落差の値（H）は 2 m で
    ///        頭打ちになるので、それより高い滝の差を、この値で出す。4.5 m 以下の滝は 0（数は変わらない）。撮り直しの絵を見て決めた値。
    inline constexpr float kTallDropStart = 4.5f;
    inline constexpr float kTallDropStep = 4.5f;
    inline constexpr float kTallExtraMax = 3.0f;
    /// @brief 下流へ飛ばす横の速さ（m/秒）と、飛ばす向きの広がり（度）。
    inline constexpr float kSideSpeed = 1.5f;
    inline constexpr float kSpreadDegrees = 40.0f;
    /// @brief WaterSprayComponent の出す距離（m）。
    inline constexpr float kMaxDistance = 60.0f;
    /// @brief 量を直す間（秒。RiverWaterSimulation の読み戻しと同じ）と、ならす時間（秒）。読み戻しがまだ無い時の強さの割合。
    inline constexpr float kUpdateInterval = 0.25f;
    inline constexpr float kSmoothSeconds = 2.0f;
    inline constexpr float kNoLiveScale = 0.5f;

    /// @brief 当たる線の境 1 つ（高い枡から低い枡へ。枡の番号は z × 幅 + x）。
    struct SprayEdge final {
        std::size_t m_high = 0;
        std::size_t m_low = 0;
        int m_dx = 0; ///< 高い枡から低い枡への向き（−1・0・1）
        int m_dz = 0;
    };

    /// @brief 出どころ 1 つ分の線（2 m まで）。
    struct SpraySegment final {
        std::vector<SprayEdge> m_edges;
        Engine::Vector3 m_center;     ///< 低い枡の真ん中の平均（y は水面。描く地形が上なら地形 + kLiftAboveGround）
        Engine::Vector3 m_halfLine;   ///< 線の半分（水平）
        Engine::Vector3 m_downstream; ///< 下流の向き（水平。長さ 1）
        bool m_isLifted = false;      ///< 地形から上げた
    };

    /// @brief 幕が滝つぼまで届く滝の、当たる線（密なしぶきだけを出す）。
    struct CurtainSpray final {
        Engine::Vector3 m_center;
        Engine::Vector3 m_halfLine;
        Engine::Vector3 m_forward; ///< 落ちる向き（水平）
        float m_drop = 0.0f;
        float m_amount = 0.0f;     ///< 幕の量（0〜1）
    };

    /// @brief 幕が滝つぼまで届く範囲（呼ぶ側が FW12 の WaterfallShape から決める）。この範囲の下の境は、段の線から外す。
    struct CurtainRegion final {
        CurtainSpray m_spray;
        Engine::Vector3 m_lipCenter;   ///< 落ち口の線の真ん中
        Engine::Vector3 m_across;      ///< 線の向き（水平。長さ 1）
        Engine::Vector3 m_forward;     ///< 落ちる向き（水平。長さ 1）
        float m_low = 0.0f;            ///< 届く横の範囲（落ち口の真ん中からの m。当たる線の上の値）
        float m_high = 0.0f;
        float m_impactForward = 0.0f;  ///< 落ち口から当たる線までの、落ちる向きの距離（m）
    };

    /// @brief 幕の形から取った値（呼ぶ側が FW12 の WaterfallShape で埋める。この CPU の値は Engine の関数を呼ばないため）。
    struct CurtainShapeValues final {
        Engine::Vector3 m_lipCenter;   ///< 落ち口の線の真ん中
        Engine::Vector3 m_across;      ///< 線の向き（水平。長さ 1）
        Engine::Vector3 m_forward;     ///< 落ちる向き（水平。長さ 1）
        Engine::Vector3 m_impact;      ///< 当たる所の真ん中（GetWaterfallImpactCenter）
        float m_impactHalfWidth = 0.0f; ///< 当たる所の半分の幅（m。GetWaterfallImpactHalfWidth）
        float m_drop = 0.0f;
        float m_amount = 0.0f;
    };

    /// @brief 読み込みの時に決める置き方と、その数（テストと Info に出す）。
    struct SprayLayout final {
        std::vector<SpraySegment> m_segments;
        std::vector<CurtainSpray> m_curtains;
        std::size_t m_edgeCount = 0;          ///< 見つけた境の数（幕で外す前）
        std::size_t m_bandCount = 0;          ///< 帯の数
        std::size_t m_curtainEdgeCount = 0;   ///< 幕の範囲で外した境の数
        std::size_t m_liftedCount = 0;        ///< 地形から上げた出どころの数
    };

    /// @brief 線 1 本の今の値。
    struct SprayAmount final {
        float m_drop = 0.0f; ///< 上と下の水面の差の平均（m）
        float m_flow = 0.0f; ///< 幅 1 m あたりの、線を横切る流量の平均（m²/s）
        bool m_isDry = true; ///< 低い側が全部 kWetDepth より浅い
    };

    /// @brief 当たる線を見つけ、帯にまとめ、2 m までに分ける。幕が滝つぼまで届く範囲の線を外し、その当たる線を足す。
    /// @param water    水（読み込みの時は初めの水）
    /// @param field    描く地形の高さ（nullptr なら、地形と比べない）
    /// @param curtains 幕が滝つぼまで届く範囲（呼ぶ側が決める。無ければ空）
    [[nodiscard]] SprayLayout ComputeLayout(const RiverShallowWater& water, const Engine::TerrainHeightField* field, const std::vector<CurtainRegion>& curtains);
    /// @brief 出どころの高さ（段の線と同じ決め方）: (x, z) に一番近い枡の水面。その枡が乾いていれば、1 m 以内で一番近い水のある枡の水面。
    ///        描く地形がその水面より上なら、地形 + kLiftAboveGround。1 m 以内に水が無ければ fallback（地形が上なら同じく上げる）。
    /// @param water    水（読み込みの時は焼いた落ち着いた水）
    /// @param field    描く地形の高さ（nullptr なら、地形と比べない）
    [[nodiscard]] float ComputeSourceHeight(const RiverShallowWater& water, const Engine::TerrainHeightField* field, float x, float z, float fallback);
    /// @brief 幕が滝つぼまで届く範囲と、その当たる線の出どころ（高さは ComputeSourceHeight で、焼いた水の水面にする）。
    /// @param shape 幕の形から取った値
    /// @param low   届く横の範囲の端（−1〜1。落ち口の半分の幅に対する割合。low ≤ high）
    /// @param high  同じく反対の端
    /// @param water 水（読み込みの時は焼いた落ち着いた水）
    /// @param field 描く地形の高さ（nullptr なら、地形と比べない）
    [[nodiscard]] CurtainRegion MakeCurtainRegion(const CurtainShapeValues& shape, float low, float high, const RiverShallowWater& water,
        const Engine::TerrainHeightField* field);
    /// @brief 線 1 本の、今の水での落差・流量・乾き。
    [[nodiscard]] SprayAmount Measure(const SpraySegment& segment, const RiverShallowWater& water);
    /// @brief 流量から強さ（0〜1。乾いていれば 0）。
    [[nodiscard]] float ComputeIntensity(const SprayAmount& amount);
    /// @brief 線 1 本の出どころ（数は 1 m あたりの値 × 線の長さ × 落差の層ごとの値。泡の輪は 0）。
    /// @param scale 落差から決める値（呼ぶ側が FW12 の ComputeFallSprayScale で出す）
    [[nodiscard]] Engine::WaterSpraySource MakeSource(const SpraySegment& segment, const Engine::FallSprayScale& scale, float intensity);
    /// @brief 高い滝の上乗せ E（0〜kTallExtraMax。落差が数でなければ 0）。
    [[nodiscard]] float ComputeTallExtra(float drop);
    /// @brief 幕の当たる線の出どころ。密なしぶきは 1 m あたりの値 × 線の長さ × 落差の層の値 × √(1 + E)。しずくと霧は、高い滝の上乗せ E の分だけ足す
    ///        （しずく kDropletPerMeter × 長さ × 層の値 × E、霧 kMistPerMeter × 長さ × 層の値 × E）。E が 0 の滝は、密なしぶきだけ（FW12 の Waterfall が
    ///        当たる所から出すしずくと霧に任せる）。
    [[nodiscard]] Engine::WaterSpraySource MakeCurtainSource(const CurtainSpray& curtain, const Engine::FallSprayScale& scale);
} // namespace RiverSpray
