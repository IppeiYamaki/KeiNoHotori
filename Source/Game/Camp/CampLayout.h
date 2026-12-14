#pragma once

#include <array>
#include <span>
#include <string_view>
#include <vector>

#include "Game/Player/ValleyWalkRules.h"
#include "Game/River/ValleyData.h"

/// @brief キャンプの道具の 1 つの置き方（拠点のテントの真ん中から、テントの入口の向きで測る）。
struct CampItem final {
    std::string_view m_path; ///< モデル（Assets からの相対パス）
    float m_right = 0.0f;    ///< テントから入口の外を向いて右へ（m。絵（テントの前から見た並び）では左）
    float m_forward = 0.0f;  ///< 入口の向きへ（m）
    float m_yawDegrees = 0.0f; ///< 入口の向きからの回り（度。正が右回り）
    float m_radius = 0.0f;   ///< 歩きの当たりの半径（m。0 なら当たり無し）
    int m_parent = -1;       ///< 上に載せる台の番号（-1 なら地面）
    float m_topHeight = 0.0f; ///< 上に物を載せる面の高さ（m。台にする物だけ）
};

/// @brief キャンプの道具の、谷の上の置き場所（Engine の座標）。
struct CampPlacement final {
    std::string_view m_path; ///< モデル（Assets からの相対パス）
    float m_x = 0.0f;
    float m_y = 0.0f;        ///< 置く高さ（モデルの底の高さ）
    float m_z = 0.0f;
    float m_yaw = 0.0f;      ///< 左右の向き（ラジアン。0 が北（+Z）、正が東）
};

/// @brief 椅子 1 つの座る所（d7）。
struct CampSeat final {
    float m_x = 0.0f;           ///< 椅子の真ん中（Engine の座標）
    float m_z = 0.0f;
    float m_groundY = 0.0f;     ///< 椅子を置いた地面の高さ（m）
    float m_seatHeight = 0.0f;  ///< 座面の、地面からの高さ（m）
    float m_yaw = 0.0f;         ///< 座った時に向く向き（ラジアン。椅子の向き。たき火の方）
    bool m_hasStand = false;    ///< 前に立つ所があるか（無ければ座れない）
    float m_standX = 0.0f;      ///< 立った時の所（椅子の前。ほかの物から kSeatStandClearance より離れた所）
    float m_standZ = 0.0f;
};

/// @brief タープの並び（CampLayout::ComputeTarp が返す。Engine の座標。計画 plan_weather.md の問 7）。
struct CampTarpLayout final {
    WalkPosition m_center;                 ///< 真ん中
    float m_yaw = 0.0f;                    ///< 長い辺の向き（ラジアン。0 が北（+Z）、正が東。Quaternion::FromEuler(0, yaw, 0) の +Z）
    float m_halfLength = 0.0f;             ///< 長い辺の半分（m）
    float m_halfWidth = 0.0f;              ///< 短い辺の半分（m）
    std::array<WalkPosition, 4> m_poles{}; ///< 柱の所（長い辺の向きの −・+ と、短い辺の向きの −・+ の組。順は (−,−)、(−,+)、(+,−)、(+,+)）
};

/// @brief 拠点のキャンプの道具の並び（ユーザーが用意した絵 CampingSet_Preview.png と同じ並びで、テントの入口を南西へ向ける。計画 final_camp.md の c1）。
/// @note  D3D12 にも Scene にも触れない CPU の値（TestsG01 で試す）。置く物は CampSite。
class CampLayout final {
public:
    /// @brief テントの入口の向き（ラジアン。南西。川と夕日の方）。
    static constexpr float kFacingYaw = -2.356f;
    /// @brief 谷の拠点の位置（試作の x と z。試作の z は南が正）。
    static constexpr float kValleyPrototypeX = 135.0f;
    static constexpr float kValleyPrototypeZ = 151.0f;
    /// @brief たき火の位置（テントの真ん中から、入口の外を向いて右へ・前へ m。テントの縁から約 3.9 m。計画 plan_campfire.md）。
    static constexpr float kFireRight = -1.5f;
    static constexpr float kFireForward = 5.5f;
    /// @brief たき火の石の輪の半径（m）と、歩きの当たりの半径（m。TestsG01 が石の形から測って、石の一番外側の点が中に入るかを確かめる）。
    ///        たき火を全部 6 割にした S4 で、0.62・0.79 m から下げた（椅子の輪 kChairRingRadius は動かさない）。
    static constexpr float kStoneRingRadius = 0.40f;
    static constexpr float kFireObstacleRadius = 0.54f;
    /// @brief 椅子を置く、たき火からの距離（m）。
    static constexpr float kChairRingRadius = 1.8f;

    /// @brief 谷の拠点の真ん中（Engine の座標）。
    [[nodiscard]] static WalkPosition GetValleyCenter() { return { kValleyPrototypeX, ToEngineValleyZ(kValleyPrototypeZ) }; }

    /// @brief 置く物の表。
    [[nodiscard]] static std::span<const CampItem> GetItems();

    /// @brief 置き場所を決める（地面の物は、当たりの円の 5 点の一番低い地面に置き、台の上の物は台の面に置く）。
    /// @param rules  歩きの決まり（地面の高さを読む）
    /// @param center テントの真ん中
    [[nodiscard]] static std::vector<CampPlacement> ComputePlacements(const ValleyWalkRules& rules, const WalkPosition& center);

    /// @brief 座った時の、座面から目までの高さ（m）。
    static constexpr float kSeatEyeHeight = 0.75f;
    /// @brief 立つ所を探す範囲: 椅子の正面からの角度（度。左右へ、刻みごと）と、椅子の真ん中からの距離（cm。1 cm おき）と、物からの余りの最小（m）。
    static constexpr int kSeatStandMaxDegrees = 60;
    static constexpr int kSeatStandDegreeStep = 5;
    static constexpr int kSeatStandMinCentimeters = 50;
    static constexpr int kSeatStandMaxCentimeters = 130;
    static constexpr float kSeatStandClearance = 0.02f;
    /// @brief 座れる、椅子の真ん中からの距離（m）と、椅子の前にいるとみなす向き・椅子の方を見ているとみなす向きの内積（どちらも左右 60°。d7）。
    static constexpr float kSeatReach = 1.3f;
    static constexpr float kSeatFront = 0.5f;
    static constexpr float kSeatFacing = 0.5f;

    /// @brief 椅子の座る所（椅子の置き方の順。d7）。立つ所は、椅子の前の、一番正面に近い角度の、物から一番離れた所（後ろと横は選ばない）。
    /// @param rules  歩きの決まり（地面の高さを読む。立つ所を探すので、物の当たりも全部入れて渡す）
    /// @param center テントの真ん中
    [[nodiscard]] static std::vector<CampSeat> ComputeSeats(const ValleyWalkRules& rules, const WalkPosition& center);

    /// @brief 椅子に座れるか（立つ所があり、近くで、椅子の前にいて、椅子の方を見ている）。
    /// @param seat     椅子
    /// @param position 人の位置
    /// @param forwardX 見ている向きの x（水平。長さは問わない）
    /// @param forwardZ 見ている向きの z
    [[nodiscard]] static bool CanSitFrom(const CampSeat& seat, const WalkPosition& position, float forwardX, float forwardZ);

    /// @brief テントの入口の前の点（眠る所と、起きて立つ所。テントの真ん中から入口の向きへ 2.3 m。d4）。
    /// @param center テントの真ん中
    [[nodiscard]] static WalkPosition ComputeTentEntrance(const WalkPosition& center);

    /// @brief たき火の真ん中（谷の上の位置）。
    /// @param center テントの真ん中
    [[nodiscard]] static WalkPosition ComputeFire(const WalkPosition& center);

    /// @brief たき火を置く高さ（真ん中と石の輪の 4 点の、一番低い地面）。
    /// @param rules  歩きの決まり（地面の高さを読む）
    /// @param center テントの真ん中
    [[nodiscard]] static float ComputeFireHeight(const ValleyWalkRules& rules, const WalkPosition& center);

    /// @brief 歩きの当たり（たき火と、当たりの半径のある物と、タープの柱）。
    /// @param center テントの真ん中
    [[nodiscard]] static std::vector<WalkObstacle> ComputeObstacles(const WalkPosition& center);

    /// @brief タープの真ん中（テントの真ん中から右へ・前へ m）、長い辺の向き（入口の向きからの回り。度）、辺の半分（m）、柱の当たりの半径（m）。
    /// @note  テーブル・棚・横の台・クーラー・かご・箱の上に張り、柱はたき火から 2.2 m、テントから 2.3 m より離す（問 7 の A。並びは LT で探した値）。
    static constexpr float kTarpRight = 2.9f;
    static constexpr float kTarpForward = 3.4f;
    static constexpr float kTarpAxisDegrees = 120.0f;
    static constexpr float kTarpHalfLength = 3.0f;
    static constexpr float kTarpHalfWidth = 1.8f;
    static constexpr float kTarpPoleRadius = 0.12f;

    /// @brief タープの並び。
    /// @param center テントの真ん中
    [[nodiscard]] static CampTarpLayout ComputeTarp(const WalkPosition& center);

    /// @brief 始まりの位置（テントの入口を出た所。たき火を囲む椅子の手前）。
    /// @param center テントの真ん中
    [[nodiscard]] static WalkPosition ComputeStart(const WalkPosition& center);
};
