#pragma once

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "Game/River/ValleyData.h"

/// @brief 谷の上の水平の位置（m。Engine の座標）。
struct WalkPosition final {
    float m_x = 0.0f;
    float m_z = 0.0f;
};

/// @brief 歩きを止める円（置いた物の当たり。水平の位置と半径、m）。
/// @note  m_isClimbable の物（岩・倒木）は、足の高さが m_top − kStepUp 以上なら止めず、上に乗れる（低い物は歩いて、高い物は跳んで乗る。J1・J2）。
struct WalkObstacle final {
    float m_x = 0.0f;
    float m_z = 0.0f;
    float m_radius = 0.0f;
    bool m_isClimbable = false; ///< 上に乗れるか
    float m_top = 0.0f;         ///< 乗った時の足の高さ（ワールド。m）
    bool m_isBridge = false;    ///< 渡る所の飛び石と倒木の橋か（上に乗っている間は、深い水と歩ける範囲の外の上でも立て、地形の傾きで止めない。R5）
};

/// @brief 一人称の歩きの決まり（高さの格子と歩ける範囲で動かす。D3D12 にも Scene にも触れない CPU の値。F2 の問 5）。
/// @note  登れない傾き・深い水・歩ける範囲の外・置いた物の円の中へは進まない。置いた物には円の縁に沿って滑り、岸や崖には止められた向きの成分を捨てて滑る。
class ValleyWalkRules final {
public:
    /// @brief 歩く速さ（m/s。企画書の 1.5 から上げた仮の値。ユーザーが触って決める）。
    static constexpr float kWalkSpeed = 2.5f;
    /// @brief 上りも下りもできない傾き（度。これより急な所は崖。歩ける所の見直しの w-2 で 35 から上げた）。
    static constexpr float kMaxSlopeDegrees = 45.0f;
    /// @brief 遅くなり始める傾き（度。w-3）。
    static constexpr float kSlowSlopeDegrees = 30.0f;
    /// @brief 一番急な下りの速さの倍率（w-3）。
    static constexpr float kSteepDownSpeedScale = 0.7f;
    /// @brief 歩ける所の端（w-4）: 試作の歩ける範囲からの最大の距離（m）と、地形の端からの最小の距離（m）。
    static constexpr float kMaxDistanceFromOriginalWalk = 30.0f;
    static constexpr float kMinDistanceFromEdge = 10.0f;
    /// @brief 入れない水深（m）。
    static constexpr float kMaxWadeDepth = 0.2f;
    /// @brief 水の中の速さの倍率。
    static constexpr float kWaterSpeedScale = 0.7f;
    /// @brief 一番急な登りの速さの倍率。
    static constexpr float kSteepSpeedScale = 0.5f;
    /// @brief 1 回の歩きに使う時間の上限（秒。フレームが長く止まった後に、壁を飛び越えないように）。
    static constexpr float kMaxStepSeconds = 0.1f;
    /// @brief 体の半径（m。置いた物の円にこの分を足して当てる）。
    static constexpr float kBodyRadius = 0.25f;
    /// @brief 乗れる物の上に入れる、足の高さの余り（m。上の高さより これだけ低くても乗れる。J2）。
    static constexpr float kStepUp = 0.1f;
    /// @brief 円の縁に沿って滑る時の、1 回に動く長さの上限（m。速い移動や長いフレームで、物を飛び越えないように分ける）と、縁からの余り（m）。
    static constexpr float kSlideStep = 0.05f;
    static constexpr float kSlideMargin = 1.0e-4f;
    /// @brief 1 回の歩きの途中を見る間隔（m。行き先だけでなく、この長さごとの点も立てるか・急すぎないかを見る。速い移動や長いコマで、物や深い水を飛び越えないように）。
    static constexpr float kCheckStep = 0.1f;
    /// @brief 足の高さを渡さない時の値（どの乗れる物にも届かない）。
    static constexpr float kNoFoot = -1.0e9f;

    /// @param data 谷の格子の値（借用。この物より長く生きる）
    explicit ValleyWalkRules(const ValleyData& data) : m_data(&data) {}

    /// @brief 歩ける所の層を決め直す（歩ける所の見直しの w-1・w-2・w-4）。
    /// @param data 谷の格子の値（m_walkable は試作の歩ける範囲として読み、端の決めに使う）
    /// @param camp 拠点の真ん中（ここから歩いてたどれる所だけを歩ける所にする）
    /// @return 歩ける所の層（0 か 255。並びは m_walkable と同じ）。格子の大きさが合わないか、拠点が立てない所なら、元の層
    /// @note  立てる所: 傾き 45° 以下、水深 0.2 m 以下、試作の歩ける範囲から 30 m の中、地形の端から 10 m の外。
    ///        拠点から 8 方向に、隣との段差が 45° 以下でたどれる立てる所が、歩ける所。
    [[nodiscard]] static std::vector<std::uint8_t> ComputeWalkableLayer(const ValleyData& data, const WalkPosition& camp);

    /// @brief 地面の高さ（m。谷の外は一番近い縁の値）。
    [[nodiscard]] float SampleHeight(const WalkPosition& position) const;
    /// @brief 水深（m。水が無い所は 0）。
    [[nodiscard]] float SampleWaterDepth(const WalkPosition& position) const;
    /// @brief 置いた物の当たりを置き換える（キャンプの道具など。既定は無し）。
    void SetObstacles(std::vector<WalkObstacle> obstacles) { m_obstacles = std::move(obstacles); }

    /// @brief 立てるか（谷の中で、歩ける範囲で、深い水でなく、置いた物の円（体の半径を足す）の外。乗れる物は、足の高さが届いていれば中でもよい）。
    [[nodiscard]] bool CanStandAt(const WalkPosition& position, float footHeight = kNoFoot) const;
    /// @brief 置いた物の円（体の半径を足す）の縁までの、一番短い水平の距離（m。負なら中。乗れる物も止める物として数える。物が無ければとても大きい値）。
    [[nodiscard]] float ComputeObstacleClearance(const WalkPosition& position) const;
    /// @brief 足元の高さ（地形と、足の下にある乗れる物の上（足の高さ + kStepUp より低い物だけ）の高い方。J3）。
    /// @note  乗れる物の円は、止める円と同じ「半径 + 体の半径」。縁に立った時も上に立つ。
    [[nodiscard]] float SampleSupportHeight(const WalkPosition& position, float footHeight) const;
    /// @brief 渡る所の飛び石か倒木の橋の上に乗っているか（足の高さが上に届き、円（体の半径を足す）の中。R5）。
    [[nodiscard]] bool IsOnBridge(const WalkPosition& position, float footHeight) const;

    /// @brief 1 回歩く。
    /// @param position  今の位置
    /// @param directionX 進む向きの x（長さは 1 まで。長ければ 1 に収める）
    /// @param directionZ 進む向きの z
    /// @param deltaTime 経過時間（秒）
    /// @param speedScale 歩く速さの倍率（既定 1。走る間は 2。崖や深い水の決まりは同じに効く）
    /// @return 歩いた後の位置（進めなければ今の位置）
    /// @param footHeight 足の高さ（ワールド。乗れる物に入れるかを決める。既定は届かない）
    [[nodiscard]] WalkPosition Step(const WalkPosition& position, float directionX, float directionZ, float deltaTime, float speedScale = 1.0f, float footHeight = kNoFoot) const;

private:
    /// @brief from から to へ動いてよいか（立てる所で、登りが急すぎない）。
    [[nodiscard]] bool CanMove(const WalkPosition& from, const WalkPosition& to, float footHeight) const;
    /// @brief from から to へ、kCheckStep ごとの途中の点を順に CanMove で見て、全部動いてよいか（kCheckStep 以下なら CanMove と同じ）。
    [[nodiscard]] bool CanMoveAlong(const WalkPosition& from, const WalkPosition& to, float footHeight) const;
    /// @brief 1 回の動き（stepX, stepZ）を決める。まっすぐ → 縁に沿って滑る → x だけ・z だけ、の順に、途中の点まで通れる物を使う。
    /// @param stepX 1 回の動きの x（m）
    /// @param stepZ 1 回の動きの z（m）
    [[nodiscard]] WalkPosition ResolveStep(const WalkPosition& position, float stepX, float stepZ, float footHeight) const;
    /// @brief 置いた物の円の縁に沿って滑る（まっすぐ進めない時に呼ぶ）。
    /// @param stepX 1 回の動きの x（m）
    /// @param stepZ 1 回の動きの z（m）
    /// @return 滑った後の位置（長さは 1 回の動きまで）。止めたのが円でないか、今の位置が円の中か、どちらへも滑れなければ std::nullopt
    [[nodiscard]] std::optional<WalkPosition> SlideAlongObstacles(const WalkPosition& position, float stepX, float stepZ, float footHeight) const;
    /// @brief from から to へ動くときの速さの倍率。
    /// @param footHeight 足の高さ（渡る所の上では、地形の傾きと水で遅くしない。R5）
    [[nodiscard]] float ComputeSpeedScale(const WalkPosition& from, const WalkPosition& to, float footHeight) const;

    const ValleyData* m_data = nullptr;
    std::vector<WalkObstacle> m_obstacles; ///< 置いた物の当たり
};
