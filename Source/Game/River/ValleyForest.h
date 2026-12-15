#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "Game/Player/ValleyWalkRules.h"
#include "Game/River/RiverCrossings.h"
#include "Game/River/ValleyData.h"
#include "Game/River/ValleyRocks.h"
#include "Game/River/ValleyTrails.h"

/// @brief 森に置く物の種類（森の段 h2。木は手続きの木、シダと苔は写真のモデルを軽くした物）。
enum class ValleyPlantKind : std::uint8_t {
    kBroadleaf = 0, ///< 広葉樹（コナラの型の葉を細かくした物。変種は巨木・大木・中くらいの木・細い木の順に並ぶ。h2-1 と h2b-11）
    kSugi,          ///< 杉（h2-1）
    kSapling,       ///< 若木（コナラの型を小さくした物。h2-5）
    kShrub,         ///< 低木（ツツジの型。花は付けない。h2-5）
    kAutumnFern,    ///< ベニシダ（h2-6）
    kForkedFern,    ///< コシダ（h2-6）
    kRoyalFern,     ///< ゼンマイ（h2-6）
    kMoss,          ///< 苔の塊（手続きの低い丸い塊。h2-7 を h2b-1 で替えた）
    kSeedling,      ///< 針葉樹の幼木（ほかの AI が作った 5 種のモデル。林床に群れで置く。h2b-5、モデルの見直し 6 回目）
    kStump,         ///< 切り株（手続きの短い円柱。上は折れ口。h2b-3）
    kSnag,          ///< 立ち枯れ（枯れ木の型。h2b-3）
    kBranch,        ///< 落ちた枝と小枝（手続きの細い枝。h2b-2・h2b-3）
    kLitter,        ///< 落ち葉の散らばり（1 枚ずつの葉を積んだ手続きの網。地面に沿わせる。手の確かめの指摘 5〜7 の L1・L2）
    kRock,          ///< 林床と斜面の岩、乾いた小石（N の手続きの岩 R1・岩肌 R2。h2b-6・g5-3）
    kBigRock,       ///< 試作の森の大岩にかぶせる岩と、崖の前の岩棚（g5-1・g5-4）
    kBigRockReddish, ///< 赤紫の大岩（g5-5）
    kWetRock,       ///< 川の中の大岩と、水の中の小石（濡れた岩。g5-2・g5-3）
    kWetRockReddish, ///< 赤紫の濡れた岩（g5-5）
    kUnderstory,    ///< 目線の高さの葉の木（中低木 3 変種と、低い枝の中くらいの木・細い木の 2 変種。h2b-12）
    kExposedRoot,   ///< 巨木と大木の根元の張り根（ほかの AI が作った 4 種のモデル。地面に沿わせる。モデルの見直し 6 回目）
    kMushroom,      ///< 林床のキノコの群れ（写真のモデル 2 種を軽くした物。森の彩り）
    kBracketFungus, ///< 倒木の上のカワラタケ（写真のモデルを軽くした物。森の彩り）
    kNut,           ///< 大きな広葉樹の根元に落ちた栗の実（写真のモデルを軽くした物。森の彩り）
    kShrubModel,    ///< 低木のモデル（ほかの AI の第四弾 Shrub_01〜04。手続きの低木の半分を替える。plan_wave04_models.md の m2）
    kFernModel,     ///< シダのモデル（第四弾 FernClump_04（ゼンマイ風）・05（枯れ葉混じり）。今のシダの一部を替える。m1）
    kRiparian,      ///< 水辺の草（第四弾 RiparianPlant_01・02・05。水際から 2 m までの岸に群れで置く。m3）
    kTrunkClimber,  ///< 幹のつる（第四弾 TrunkClimber_01。大木と巨木の広葉樹の幹の北側。m4）
    kHangingMoss,   ///< 幹から垂れる苔（第四弾 TrunkClimber_04。大木と巨木の広葉樹の幹の 2〜4 m。m4）
    kCount,
};

/// @brief 森に置く物 1 つ（Engine の座標）。
struct ValleyPlant final {
    float m_x = 0.0f;
    float m_y = 0.0f;              ///< 根元の高さ（m）
    float m_z = 0.0f;
    float m_yaw = 0.0f;            ///< 左右の回り（ラジアン）
    float m_scale = 1.0f;          ///< 大きさの倍率
    float m_leanX = 0.0f;          ///< 傾ける向き（水平の単位の向き。傾けないなら 0, 0）
    float m_leanZ = 0.0f;
    float m_leanAngle = 0.0f;      ///< 傾き（ラジアン。h2-4）
    float m_colorVariation = 0.0f; ///< 色のむら（0〜1）
    std::uint8_t m_variant = 0;    ///< 形の変種の番号
};

/// @brief 倒木 1 本（ほかの AI が作った倒木のモデルの変種を、大きさを変えて置く。Engine の座標。h2-8 と、モデルの見直し 2 回目）。
struct ValleyLog final {
    float m_x = 0.0f;      ///< 真ん中
    float m_y = 0.0f;      ///< 根元の高さ（m。モデルの底 y = 0 を置く高さ。少し埋める）
    float m_z = 0.0f;
    float m_yaw = 0.0f;    ///< 軸の向き（ラジアン。0 で +Z、正で +X の側）
    float m_pitch = 0.0f;  ///< 軸の上り下り（ラジアン。正で +向きの端が上がる）
    float m_length = 0.0f; ///< 長さ（m）
    float m_radius = 0.0f; ///< 太い所の半径（m）
    float m_scale = 1.0f;      ///< モデルの大きさの倍率
    std::uint8_t m_variant = 0; ///< モデルの変種の番号（ValleyForest::kLogModelLengths の順）
    bool m_isBridge = false;    ///< 渡る所の倒木の橋か（R5。当たりを WalkObstacle::m_isBridge にする）
};

/// @brief 谷の森の置き方（森の段 h2。D3D12 にも Scene にも触れない CPU の値）。
/// @note  決まった乱数で置くので、同じ谷と種からは同じ森になる。描き方（Mesh と Material）は場面の側が持つ。
struct ValleyForest final {
    /// @brief 川から近い森の幅（m。h2-3）。
    static constexpr float kRiverZoneWidth = 15.0f;
    /// @brief 広葉樹の大きさの種類（h2b-11。変種の番号の並びの順）。
    enum class TreeClass : std::uint8_t { kGiant = 0, kBig, kMedium, kThin, kCount };
    /// @brief 種類ごとの変種の数と、最初の変種の番号。
    static constexpr std::uint8_t kGiantVariantCount = 2;
    static constexpr std::uint8_t kBigVariantCount = 4;
    static constexpr std::uint8_t kMediumVariantCount = 2;
    static constexpr std::uint8_t kThinVariantCount = 2;
    static constexpr std::uint8_t kBroadleafVariantCount = kGiantVariantCount + kBigVariantCount + kMediumVariantCount + kThinVariantCount;
    /// @brief 密度（本/m²。巨木・大木・中くらいの木・細い木・杉の順。h2-3 を、木の直しと h2b-11 で替えた）: 川から 15 m の中、その外の歩ける森、
    ///        歩ける範囲の外の山の斜面。
    static constexpr float kRiverDensities[5] = { 0.0015f, 0.010f, 0.012f, 0.012f, 0.003f };
    static constexpr float kForestDensities[5] = { 0.0015f, 0.005f, 0.005f, 0.006f, 0.004f };
    static constexpr float kSlopeDensities[5] = { 0.001f, 0.007f, 0.007f, 0.006f, 0.006f };
    /// @brief 獣道の真ん中の線から、木を置かない距離と、床の物（若木・低木・シダ・苔・枝・落ち葉）を置かない距離（m。h2b-7）。
    static constexpr float kTrailTreeClearance = 1.8f;
    static constexpr float kTrailFloorClearance = 0.8f;
    /// @brief 木を置かない傾き（度。h2-3）。
    static constexpr float kMaxTreeSlopeDegrees = 45.0f;
    /// @brief 木を置かない、拠点の真ん中からの半径（m。h2-3）。
    static constexpr float kCampClearRadius = 14.0f;
    /// @brief 木ごとの間の半径（m。2 本の木は、半径の和より近くに置かない。木の直しと h2b-11）。
    static constexpr float kGiantSpacingRadius = 5.0f;
    static constexpr float kBigSpacingRadius = 3.5f;
    static constexpr float kMediumSpacingRadius = 2.2f;
    static constexpr float kThinSpacingRadius = 1.3f;
    static constexpr float kSugiSpacingRadius = 2.5f;
    /// @brief 木を置かない、水からの距離（m。幹が水に浸からないように）。
    static constexpr float kTreeMinShoreDistance = 2.5f; // 滝と川の前に幹が立たないよう、h2b で 1 から広げた
    /// @brief 川の方へ傾ける広葉樹の、水からの距離（m）と傾き（度。h2-4）。
    /// @note  景色の段 s4a（川の上を覆う枝）で、6 m・8〜18° から 9 m・12〜26° に広げた（枝先が水面の上に出る。値は絵で決める仮の値）。
    ///        当たりは根元の円のままにする（傾きの大きい木でも、目の高さ 1.6 m での幹のずれは 0.8 m ほど）。
    static constexpr float kLeanShoreWidth = 9.0f;
    static constexpr float kLeanMinDegrees = 12.0f;
    static constexpr float kLeanMaxDegrees = 26.0f;
    /// @brief 若木と低木の密度（本/m²）と、若木の大きさ（h2-5）。
    static constexpr float kSaplingDensity = 0.005f;
    static constexpr float kShrubDensity = 0.02f; // h2b-5 で 2 倍にした
    /// @brief 針葉樹の幼木の密度（本/m²。群れの中）と、大きさの倍率（モデルは実寸で 0.2〜1.2 m の 5 種。h2b-5、モデルの見直し 6 回目）。
    static constexpr float kSeedlingDensity = 0.12f;
    static constexpr float kSeedlingMinScale = 0.85f;
    static constexpr float kSeedlingMaxScale = 1.2f;
    static constexpr std::uint8_t kSeedlingVariantCount = 5;
    /// @brief 張り根のモデルの変種の数と、変種ごとの真ん中の穴の半径と、外の端までの半径（m。モデルの実測。モデルの見直し 6 回目）。
    static constexpr std::uint8_t kRootVariantCount = 4;
    static constexpr float kRootHoleRadii[kRootVariantCount] = { 0.3f, 0.45f, 0.6f, 0.25f };
    static constexpr float kRootOuterRadii[kRootVariantCount] = { 1.2f, 1.45f, 1.8f, 1.1f };
    /// @brief 張り根の穴を、幹の地面の近く（高さ 0.2 m）の半径の何倍にするか（幹で穴を隠す）と、大きさの倍率の幅と、置く一番急な傾き（度）と、沈める深さ（大きさ 1 あたり m）。
    static constexpr float kRootHoleToTrunk = 0.85f;
    static constexpr float kRootMinScale = 1.2f;
    static constexpr float kRootMaxScale = 3.4f;
    static constexpr float kRootMaxSlopeDegrees = 28.0f;
    static constexpr float kRootSink = 0.04f;
    /// @brief キノコの群れ（森の彩り）: 変種の数、群れの密度（群れ/m²）、群れの 1 本あたりの数の幅、群れの半径（m）、大きさの倍率の幅（モデルは高さ 0.1〜0.12 m）。
    static constexpr std::uint8_t kMushroomVariantCount = 3; // 2 は第四弾の Mushroom_02（群れの 3 割。m5）
    /// @brief 第四弾のモデル（plan_wave04_models.md。問 1〜4 は A）: 変種の数、替える割合、水辺の草の群れ、幹のつると苔。
    static constexpr std::uint8_t kShrubModelVariantCount = 4;     ///< Shrub_01〜04（0.5・0.9・1.4・2.0 m）
    static constexpr float kShrubModelShare = 0.5f;                ///< 手続きの低木のうち、モデルに替える割合（問 1）
    static constexpr std::uint8_t kFernModelVariantCount = 2;      ///< 0 は FernClump_04（ゼンマイ風）、1 は FernClump_05（枯れ葉混じり）
    static constexpr float kRoyalFernModelShare = 0.3f;            ///< ゼンマイのうち FernClump_04 に替える割合（問 4）
    static constexpr float kOtherFernModelShare = 0.2f;            ///< ベニシダとコシダのうち FernClump_05 に替える割合（問 4）
    static constexpr float kMushroomModelShare = 0.3f;             ///< キノコの群れのうち Mushroom_02 に替える割合（問 4）
    static constexpr std::uint8_t kRiparianVariantCount = 3;       ///< RiparianPlant_01・02・05
    static constexpr float kRiparianRockMargin = 0.1f;             ///< 水辺の草を、岩の足元の円から離す距離（m。レビューの指摘 4）
    static constexpr float kRiparianShoreMin = 0.3f;               ///< 水辺の草を置く、水際からの距離（m。問 2）
    static constexpr float kRiparianShoreMax = 2.0f;
    static constexpr float kRiparianClusterDensity = 0.22f;        ///< 群れの真ん中の 1 m² あたりの数（群れは 2〜5 株。景色の段 s4b で 0.17 から増やした仮の値）
    static constexpr float kRiparianClusterRadius = 0.6f;          ///< 群れの広がり（m）
    static constexpr float kTrunkClimberShare = 0.15f;             ///< 大木と巨木の広葉樹のうち、つるを付ける割合（問 3）
    static constexpr float kHangingMossShare = 0.10f;              ///< 垂れる苔を付ける割合（問 3。つるとは別の木）
    static constexpr float kClimberModelTrunkRadius = 0.3f;        ///< つるのモデルが合わせた幹の半径（m。直径 0.6 m の幹）
    static constexpr float kMushroomClusterDensity = 0.012f;
    static constexpr std::uint32_t kMushroomMinCount = 3;
    static constexpr std::uint32_t kMushroomMaxCount = 7;
    static constexpr float kMushroomClusterRadius = 0.35f;
    static constexpr float kMushroomMinScale = 0.6f;
    static constexpr float kMushroomMaxScale = 1.3f;
    /// @brief 倒木のカワラタケ（森の彩り）: 付ける倒木の割合と、大きさの倍率の幅（モデルは幅 0.4 m）と、倒木の太い所の半径に対する、置く高さの倍率。
    static constexpr float kBracketLogRatio = 0.6f;
    static constexpr float kBracketMinScale = 0.55f;
    static constexpr float kBracketMaxScale = 0.85f;
    static constexpr float kBracketHeightToRadius = 1.75f;
    /// @brief 栗の実（森の彩り）: 実を落とす巨木と大木の割合、1 本の木の下の数の幅、幹からの距離の幅（m）、大きさの倍率の幅（モデルは高さ 0.1 m。実は 2.5〜3.5 cm）。
    static constexpr float kNutTreeRatio = 0.5f;
    static constexpr std::uint32_t kNutMinCount = 4;
    static constexpr std::uint32_t kNutMaxCount = 10;
    static constexpr float kNutMinDistance = 0.8f;
    static constexpr float kNutMaxDistance = 3.0f;
    static constexpr float kNutMinScale = 0.25f;
    static constexpr float kNutMaxScale = 0.35f;
    static constexpr float kSaplingMinScale = 0.15f;
    static constexpr float kSaplingMaxScale = 0.35f;
    /// @brief 低木を置く、岸の水からの距離（m）と、森の縁の歩ける範囲の端からの距離（m。h2-5）。
    static constexpr float kShrubShoreMin = 1.5f;
    static constexpr float kShrubShoreMax = 8.0f;
    static constexpr float kShrubEdgeWidth = 6.0f;
    /// @brief シダの密度（本/m²）: 川から 10 m の中と岩の周り、ほかの森の床（h2-6）。
    static constexpr float kNearFernDensity = 0.3f;
    static constexpr float kFloorFernDensity = 0.12f;
    static constexpr float kNearFernShoreWidth = 10.0f;
    /// @brief 岸の帯のシダ（景色の段 s4b）: 水から kShoreFernShoreWidth までの床（床の物は水から kFloorMinShoreDistance より外）を、川の近くより濃くする（仮の値）。
    static constexpr float kShoreFernShoreWidth = 2.0f;
    static constexpr float kShoreFernDensity = 0.6f;
    /// @brief シダを置く、岩の縁からの幅（m）。
    static constexpr float kRockFernWidth = 2.0f;
    /// @brief 苔の株の密度（本/m²。h2-7）と、苔を置く水際の岩の、水からの距離（m）と岩の縁からの幅（m）。
    static constexpr float kMossDensity = 0.8f; // h2b-1 で倍にした
    /// @brief 苔の塊の大きさ（塊の形の半径 1 m に掛ける。h2b-1）。
    static constexpr float kMossMinScale = 0.8f; // 苔の塊のモデルは実寸（0.3〜1.5 m）なので、倍率は 1 の前後
    static constexpr float kMossMaxScale = 1.3f;
    /// @brief 苔の塊のモデルの変種の数（石付きの ④ を除いた 5 つ）。
    static constexpr std::uint8_t kMossVariantCount = 6;
    static constexpr float kMossRockShoreWidth = 6.0f;
    /// @brief 苔の塊を置く所（M1）: 岩の縁からの幅、倒木の周りの幅、窪みとみなす、周り（kMossHollowSpan 離れた 4 点）の平均からの深さ（m）と、根元を埋める深さ（大きさ 1 あたり m）。
    /// @brief 岩と倒木の上に乗った時の足の高さを、形の高さの何割にするか（上は丸いので、てっぺんより少し低くする。跳んで乗る J1）。
    static constexpr float kClimbTopShare = 0.85f;
    static constexpr float kMossRockEdgeWidth = 0.4f;
    static constexpr float kMossLogWidth = 0.6f;
    static constexpr float kMossHollowSpan = 1.5f;
    static constexpr float kMossHollowDepth = 0.08f;
    static constexpr float kMossSink = 0.06f;
    /// @brief 床の物（シダと苔）を置く、一番急な傾き（度）と、水からの最小の距離（m）。
    static constexpr float kMaxFloorSlopeDegrees = 40.0f;
    static constexpr float kFloorMinShoreDistance = 0.6f;
    /// @brief 倒木の数と大きさ（h2-8）。
    static constexpr std::uint32_t kLogCount = 60; // h2b-3 で 25 から増やした
    /// @brief 倒木のモデルの変種ごとの長さと半径（m。モデルの実測。長さは X の向き）と、大きさの倍率の幅。
    static constexpr std::uint8_t kLogVariantCount = 5;
    static constexpr float kLogModelLengths[kLogVariantCount] = { 8.0f, 10.0f, 6.0f, 7.0f, 4.0f };
    static constexpr float kLogModelRadii[kLogVariantCount] = { 0.44f, 0.42f, 0.3f, 0.27f, 0.21f };
    static constexpr float kLogMinScale = 0.85f;
    static constexpr float kLogMaxScale = 1.2f;
    /// @brief 切り株・立ち枯れ・落ちた枝・落ち葉の固まりの密度（本/m²。h2b-2・h2b-3）。
    static constexpr float kStumpDensity = 0.004f;
    static constexpr float kSnagDensity = 0.0015f;
    static constexpr float kBranchDensity = 0.08f;
    static constexpr float kLitterDensity = 1.2f;
    /// @brief 切り株と立ち枯れと落ちた枝の変種の数。
    static constexpr std::uint8_t kStumpVariantCount = 3;
    static constexpr std::uint8_t kSnagVariantCount = 3;
    static constexpr std::uint8_t kBranchVariantCount = 6;
    static constexpr std::uint8_t kLitterVariantCount = 4;
    /// @brief 落ち葉の散らばりを幹の近くほど多くする（L2）: 広葉樹と杉の幹から kLitterNearTrunk まで一番多く、kLitterFarTrunk で一番少ない。倍率は幹の近くと遠く。
    static constexpr float kLitterNearTrunk = 1.5f;
    static constexpr float kLitterFarTrunk = 7.0f;
    static constexpr float kLitterNearScale = 2.0f;
    static constexpr float kLitterFarScale = 0.5f;
    /// @brief 林床の岩（h2b-6）: 変種の数、密度（本/m²。歩ける森の床と、その外の斜面）、置く一番急な傾き（度）、岩どうしの間の半径（m）。
    static constexpr std::uint8_t kRockVariantCount = 6;
    static constexpr float kFloorRockDensity = 0.008f;
    static constexpr float kSlopeRockDensity = 0.012f;
    static constexpr float kMaxRockSlopeDegrees = 45.0f;
    static constexpr float kRockSpacingRadius = 1.2f;
    /// @brief 林床の岩の変種ごとの大きさ（軸ごとの半径。m。最後の 2 つは平たい岩棚）。当たりと埋め方に使う。
    /// @brief 岩の変種ごとの、底（y = 0）から頂までの高さの、y の半径に対する倍率（底を 0.35 平らにした形は 1.65。上も 0.45 平らにした岩棚は 1.2。推測の値で、置く所で 1 割の余裕を見る）。
    static constexpr float kRockHeightRatio[kRockVariantCount] = { 1.65f, 1.65f, 1.65f, 1.65f, 1.2f, 1.2f };
    /// @brief 崖の前の岩棚（g5-4）: 数の上限、岩棚どうしの最小の間（m）、崖とみなす傾き（度）、崖から岩棚を置く歩ける所までの最大の距離（m）。
    static constexpr std::uint32_t kLedgeCount = 36;
    static constexpr float kLedgeSpacing = 8.0f;
    static constexpr float kLedgeCliffDegrees = 45.0f;
    static constexpr float kLedgeMaxWalkDistance = 4.0f;
    /// @brief 目線の高さの葉の木（h2b-12）: 中低木の変種の数、低い枝の中くらいの木と細い木の変種の番号、密度（本/m²。歩ける森の床、川から 15 m の中）、
    ///        間の半径（m）、獣道からの距離（m）、低い枝にする割合。
    static constexpr std::uint8_t kUnderstoryVariantCount = 3;
    static constexpr std::uint8_t kLowMediumVariant = 3;
    static constexpr std::uint8_t kLowThinVariant = 4;
    static constexpr float kUnderstoryForestDensity = 0.012f;
    static constexpr float kUnderstoryRiverDensity = 0.018f;
    static constexpr float kUnderstorySpacingRadius = 1.2f;
    static constexpr float kUnderstoryTrailClearance = 1.5f;
    static constexpr float kLowBranchRatio = 0.3f;
    /// @brief 大きい低木の割合と大きさ（h2b-12d）。
    static constexpr float kTallShrubRatio = 0.3f;
    static constexpr float kTallShrubMinScale = 1.2f;
    static constexpr float kTallShrubMaxScale = 1.8f;
    /// @brief 赤紫にする割合（g5-5。滝つぼの周りと峡谷の岩のうち）。
    static constexpr float kReddishRatio = 0.3f;
    static constexpr float kRockRadii[kRockVariantCount][3] = { { 0.35f, 0.25f, 0.3f }, { 0.5f, 0.38f, 0.42f }, { 0.75f, 0.5f, 0.6f }, { 1.0f, 0.7f, 0.85f },
        { 1.4f, 0.55f, 1.1f }, { 1.8f, 0.6f, 1.3f } };
    static constexpr float kLogMinLength = 3.4f; // モデルの長さ × 倍率の幅
    static constexpr float kLogMaxLength = 12.0f;
    static constexpr float kLogMinRadius = 0.17f;
    static constexpr float kLogMaxRadius = 0.53f;
    /// @brief 倒木を置く一番急な傾き（度）と、水からの最小の距離（m）。
    static constexpr float kLogMaxSlopeDegrees = 22.0f;
    static constexpr float kLogMinShoreDistance = 3.0f;
    /// @brief 倒木の当たりの円の間（m。h2-9）。
    static constexpr float kLogObstacleStep = 1.5f;
    /// @brief 幹の当たりの半径の下と上（m。h2-9）。
    static constexpr float kTrunkMinRadius = 0.3f;
    static constexpr float kTrunkMaxRadius = 1.0f;
    /// @brief 広葉樹の大木と中くらいの木、杉、低木の形の変種の数（広葉樹は大木の後に中くらいの木を並べる）。
    static constexpr std::uint8_t kSugiVariantCount = 2;
    static constexpr std::uint8_t kShrubVariantCount = 2;

    std::vector<ValleyPlant> m_plants[static_cast<std::size_t>(ValleyPlantKind::kCount)]; ///< 種類ごとの置いた物
    std::vector<ValleyLog> m_logs;                                                         ///< 倒木（渡る所の倒木の橋を含む）
    std::vector<RiverCrossingStone> m_crossingStones;                                      ///< 渡る所の飛び石の当たり（見た目は kWetRock に入れる。R5）

    /// @brief 渡る所の飛び石の岩の変種（丸い頭の中くらいの岩）と、大きさの倍率の下と上（足元の半径 0.45〜0.9 m）。
    static constexpr std::uint8_t kCrossingStoneVariant = 2;
    static constexpr float kCrossingStoneMinScale = 0.6f;
    static constexpr float kCrossingStoneMaxScale = 1.2f;
    /// @brief 渡る所の倒木の橋の、岸の点から外へ伸ばす長さ（m）と、端の上の、岸の地面からの高さ（m。跳んで乗れる高さ。R5）。
    static constexpr float kBridgeOverhang = 1.2f;
    static constexpr float kBridgeTopAboveBank = 0.25f;

    /// @brief 谷の格子と岩から森を置く。
    /// @param data  谷の格子の値
    /// @param rocks 岩の場所（岩の中に木を置かず、岩の周りにシダと苔を置く）
    /// @param camp   拠点の真ん中（Engine の座標）
    /// @param trails 獣道（道の上に物を置かない。h2b-7）
    /// @param seed   決まった乱数の種
    /// @return 格子の大きさが合わなければ、何も無い森
    [[nodiscard]] static ValleyForest Compute(const ValleyData& data, const ValleyRocks& rocks, const WalkPosition& camp, const ValleyTrails& trails, std::uint32_t seed = 1);

    /// @brief 種類の置いた物。
    [[nodiscard]] const std::vector<ValleyPlant>& Get(ValleyPlantKind kind) const { return m_plants[static_cast<std::size_t>(kind)]; }

    /// @brief 歩きの当たり（歩ける範囲の広葉樹と杉の幹、倒木。若木・低木・シダ・苔には付けない。h2-9）。
    [[nodiscard]] std::vector<WalkObstacle> ComputeObstacles(const ValleyData& data) const;

    /// @brief 広葉樹の変種の大きさの種類。
    [[nodiscard]] static TreeClass GetTreeClass(std::uint8_t variant) {
        return variant < kGiantVariantCount ? TreeClass::kGiant
            : variant < kGiantVariantCount + kBigVariantCount ? TreeClass::kBig
            : variant < kGiantVariantCount + kBigVariantCount + kMediumVariantCount ? TreeClass::kMedium
            : TreeClass::kThin;
    }

    /// @brief 大きさの種類の最初の変種の番号。
    [[nodiscard]] static std::uint8_t GetFirstVariant(TreeClass treeClass) {
        constexpr std::uint8_t kFirst[4] = { 0, kGiantVariantCount, kGiantVariantCount + kBigVariantCount, kGiantVariantCount + kBigVariantCount + kMediumVariantCount };
        return kFirst[static_cast<std::size_t>(treeClass)];
    }

    /// @brief 大きさの種類の変種の数。
    [[nodiscard]] static std::uint8_t GetVariantCount(TreeClass treeClass) {
        constexpr std::uint8_t kCounts[4] = { kGiantVariantCount, kBigVariantCount, kMediumVariantCount, kThinVariantCount };
        return kCounts[static_cast<std::size_t>(treeClass)];
    }

    /// @brief 広葉樹が巨木か大木か。
    [[nodiscard]] static bool IsBigTree(ValleyPlantKind kind, std::uint8_t variant) {
        return kind == ValleyPlantKind::kBroadleaf && (GetTreeClass(variant) == TreeClass::kGiant || GetTreeClass(variant) == TreeClass::kBig);
    }

    /// @brief 広葉樹と杉の幹の当たりの半径（m）。
    [[nodiscard]] static float ComputeTrunkRadius(ValleyPlantKind kind, std::uint8_t variant, float scale);

    /// @brief 広葉樹の紅葉の色づき（0 緑、1 黄、2 橙、3 赤。初秋の色づき始めで、およそ 85・6・5・4 %。木の位置から決まる。plan_life.md の l4）。
    [[nodiscard]] static std::uint8_t ComputeAutumnTint(const ValleyPlant& plant);
    /// @brief 色づく木の割合（黄・橙・赤の累計の境。0〜1）。
    static constexpr float kAutumnYellowFrom = 0.85f;
    static constexpr float kAutumnOrangeFrom = 0.91f;
    static constexpr float kAutumnRedFrom = 0.96f;

    /// @brief 広葉樹と杉の間の半径（m）。
    [[nodiscard]] static float ComputeSpacingRadius(ValleyPlantKind kind, std::uint8_t variant);
};
