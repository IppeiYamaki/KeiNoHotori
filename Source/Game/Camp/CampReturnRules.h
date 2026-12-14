#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "Game/Camp/CampLayout.h"
#include "Game/Player/ValleyWalkRules.h"
#include "Game/River/ValleyTrails.h"

/// @brief 「拠点へ戻る」を今できない訳（R1。計画 plan_return_camp2.md。None なら戻れる）。
enum class CampReturnRefusal {
    None,       ///< 戻れる
    Busy,       ///< もう戻っている途中か、場面を切り替えている途中
    Sleeping,   ///< テントで眠っている間（暗くしてから明るくなるまで）
    FishHooked, ///< 魚を巻く・眺める・放す間
    Searching,  ///< 谷を開いた後の、戻る所の調べがまだ終わっていない
    NoPlace,    ///< 戻れる所が 1 つも無かった
};

/// @brief 戻れるかを決める時に見る、今の状態。
struct CampReturnState final {
    bool m_isBusy = false;       ///< もう戻っている途中か、場面を切り替えている途中か
    bool m_isSleeping = false;   ///< 眠っている間か（CampRest::IsSleeping）
    bool m_isFishHooked = false; ///< 魚が掛かっているか（FishingRod::IsBlockingWalk）
    bool m_isSearching = false;  ///< 戻る所の調べがまだ終わっていないか
    bool m_hasPlace = false;     ///< 戻れる所が 1 つ以上あるか（調べが終わった後）
};

/// @brief 獣道の目印 1 つ（道の線の上で、拠点の真ん中から初めて kMarkDistance 以上離れる点）。
struct CampReturnMark final {
    WalkPosition m_position; ///< 目印の位置
    std::size_t m_path = 0;  ///< どの道の線か（ValleyTrails::m_paths の番号）
    std::size_t m_index = 0; ///< その線の何番目の点か
};

/// @brief 候補から 1 つの目印へ歩いた結果。
struct CampReturnWalk final {
    bool m_isReached = false; ///< 目印から kReachDistance の中に着いたか
    int m_frames = 0;         ///< 使ったコマの数（1/60 秒）
};

/// @brief 候補 1 つの調べの結果。
struct CampReturnCandidate final {
    WalkPosition m_position;                 ///< 立つ所
    bool m_canStand = false;                 ///< 地形の高さの足で立てて、どこか 1 つの向きへ 1 歩動けたか
    std::optional<std::size_t> m_reachedMark; ///< 歩いて着いた目印の番号（着かなければ無し）
    int m_frames = 0;                        ///< 歩きの調べに使ったコマの数の合計
    [[nodiscard]] bool IsUsable() const { return m_canStand && m_reachedMark.has_value(); }
};

/// @brief 「拠点へ戻る」の決まり（R1。Engine にも Scene にも触れない CPU の値なので、TestsG01 で試す）。
/// @note  立つ所の候補は、拠点の始まり → テントの入口 → 椅子の前に立つ所（立つ所のある椅子だけ）の順。
///        候補ごとに、地形の高さの足で立てるか・1 歩動けるか・獣道の目印のどれかへ普段の歩きで出られるかを見る。
///        着かなかった時は、その歩き方では出られなかっただけで、「出られない」とは決めない。着いても、どこへでも行けるとは言わない。
namespace CampReturnRules {
    /// @brief 目印にする、拠点の真ん中からの距離（m。テント・たき火・椅子・タープの外になる値。推測の値で、試しで外にあるのを確かめる）。
    inline constexpr float kMarkDistance = 8.0f;
    /// @brief 同じ所とみなして 1 つにまとめる、目印どうしの距離（m。道は根元を共有するので、同じ点が何本にも出る）。
    inline constexpr float kMarkMergeDistance = 0.5f;
    /// @brief 着いたとみなす、目印からの距離（m）。
    inline constexpr float kReachDistance = 0.3f;
    /// @brief 歩きの調べの 1 コマ（秒）。
    inline constexpr float kFrameSeconds = 1.0f / 60.0f;
    /// @brief 1 つの目印に使うコマの上限（20 秒）。
    inline constexpr int kMaxFrames = 1200;
    /// @brief 進まなければやめるコマの数（1 秒）と、進んだとみなす長さ（m）。
    inline constexpr int kStallFrames = 60;
    inline constexpr float kStallProgress = 0.01f;
    /// @brief 1 歩動けたとみなす長さ（m）。
    inline constexpr float kMinStep = 1.0e-3f;
    /// @brief 落ちたとみなす、1 コマの足元の下がり（m。FirstPersonWalker が落ち始める値と同じ）。
    inline constexpr float kFallHeight = 0.15f;
    /// @brief 戻った時の見下ろす角度（ラジアン。始まりと同じ。向きは CampLayout::kFacingYaw）。
    inline constexpr float kPitch = 0.1f;

    /// @brief 戻れるかを決める（訳が重なる時は、Busy → Sleeping → FishHooked → Searching → NoPlace の順に 1 つ）。
    [[nodiscard]] CampReturnRefusal Decide(const CampReturnState& state);

    /// @brief 戻れない訳の字（オプションの灰色のボタンの下に出す。None なら空）。
    [[nodiscard]] std::wstring RefusalText(CampReturnRefusal refusal);

    /// @brief 立つ所の候補を、使う順に並べる（始まり → テントの入口 → 立つ所のある椅子の前）。
    /// @param center 拠点の真ん中（テントの真ん中）
    /// @param seats  椅子（CampLayout::ComputeSeats）
    [[nodiscard]] std::vector<WalkPosition> MakeCandidates(const WalkPosition& center, std::span<const CampSeat> seats);

    /// @brief 獣道の目印を作る（道ごとに、拠点の真ん中から初めて kMarkDistance 以上離れる点。近い物は 1 つにまとめる）。
    /// @return 道の線が無ければ空
    [[nodiscard]] std::vector<CampReturnMark> MakeMarks(const ValleyTrails& trails, const WalkPosition& center);

    /// @brief 地形の高さの足で立てて、8 方向のどれかへ 1 コマ歩いて kMinStep 以上動けるか。
    [[nodiscard]] bool CanStandAndStep(const ValleyWalkRules& rules, const WalkPosition& position);

    /// @brief 候補から目印へ、普段の歩き（Step、速さ 1、跳ばない、1/60 秒のコマ）で歩く。
    /// @note  初めに、目印のある道の線の上で、目印より根元の側の一番近い点へ向かい、そこから線の点を順に目印まで向かう。
    ///        足は地形の高さから始め、コマごとに足元を決め直す。乗れる物の上に乗ったか、kFallHeight より下がったら、着かなかったとする。
    ///        kMaxFrames を超えるか、kStallFrames の間に向かう点へ kStallProgress 近づかなければ、やめる。
    [[nodiscard]] CampReturnWalk WalkToMark(const ValleyWalkRules& rules, const WalkPosition& start, const ValleyTrails& trails, const CampReturnMark& mark);

    /// @brief 候補 1 つを調べる（立てるか・1 歩、近い目印から順に歩いて、初めに着いた所で止める）。
    [[nodiscard]] CampReturnCandidate CheckCandidate(const ValleyWalkRules& rules, const WalkPosition& position, const ValleyTrails& trails, std::span<const CampReturnMark> marks);
} // namespace CampReturnRules

/// @brief 戻る所の調べを、1 回に「候補の立てるかの見方」か「候補から目印 1 つへの歩き」を 1 つずつ進める（谷を開いた後、毎フレーム少しずつ。計画の Q1 の A）。
class CampReturnSearch final {
public:
    /// @brief 調べる物を決め、初めからにする。
    /// @param candidates 立つ所の候補（使う順）
    /// @param marks      獣道の目印
    void Reset(std::vector<WalkPosition> candidates, std::vector<CampReturnMark> marks);
    /// @brief 調べを 1 つ進める（全部終わっていれば何もしない）。結果は CampReturnRules::CheckCandidate と同じになる。
    /// @return この呼び出しで全部終わったら true
    bool StepOne(const ValleyWalkRules& rules, const ValleyTrails& trails);
    /// @brief 全部の候補を調べ終えたか。
    [[nodiscard]] bool IsDone() const { return m_next >= m_candidates.size(); }
    /// @brief 調べた結果（調べた所まで。使う順）。
    [[nodiscard]] std::span<const CampReturnCandidate> GetResults() const { return m_results; }
    /// @brief 使える候補が 1 つ以上あるか（調べた所まで）。
    [[nodiscard]] bool HasUsable() const;
    /// @brief 戻る時の立つ所を選ぶ（使える候補のうち、今の当たりで立てて 1 歩動ける初めの物。調べが終わっていなければ無し）。
    [[nodiscard]] std::optional<WalkPosition> ChoosePlace(const ValleyWalkRules& rules) const;

private:
    std::vector<WalkPosition> m_candidates;
    std::vector<CampReturnMark> m_marks;
    std::vector<CampReturnCandidate> m_results;
    std::size_t m_next = 0;            ///< 次に調べる候補の番号
    bool m_isStarted = false;          ///< 今の候補の、立てるかの見方を終えたか
    CampReturnCandidate m_current;     ///< 今の候補の途中の結果
    std::vector<std::size_t> m_order;  ///< 今の候補から歩く目印の順（近い順）
    std::size_t m_orderIndex = 0;      ///< 次に歩く m_order の番号
};

/// @brief 戻る時の暗くする手順で、このフレームに行う事（R2）。
enum class CampReturnFadeEvent {
    None,        ///< 何もしない
    Relocate,    ///< 真っ黒になった（今移す）
    StartFadeIn, ///< 暗いまま待ち終えた（明るくし始める）
    Finish,      ///< 明るくなり終えた（オプションを閉じ、時を戻す）
};

/// @brief 戻る時の暗くする手順の段と時間（R2。Engine に触れないので、TestsG01 で試す）。
/// @note  0.3 秒で暗く → 真っ黒で移す → 0.2 秒暗いまま → 0.5 秒で明るく。時は止めたままなので、時の倍率を掛けない秒（Time::GetUnscaledDeltaTime）で進める。
///        1 回の Advance で進む段は 1 つだけ（0.1 秒のコマでも、移すのと明るくし始めるのが同じフレームにならない）。
class CampReturnFade final {
public:
    static constexpr float kFadeOutSeconds = 0.3f;
    static constexpr float kDarkSeconds = 0.2f;
    static constexpr float kFadeInSeconds = 0.5f;

    /// @brief 暗くし始める（もう始めていれば何もしない）。
    /// @return 始めたか
    bool Begin();
    /// @brief 秒を進め、このフレームに行う事を返す（始めていなければ None）。
    /// @param seconds 時の倍率を掛けない秒（負や有限でなければ 0 とみなす）
    [[nodiscard]] CampReturnFadeEvent Advance(float seconds);
    /// @brief 途中でやめ、始める前に戻す（場面が下りる時）。
    void Cancel() { m_phase = Phase::Idle; m_time = 0.0f; }

    /// @brief 始めてから、明るくなり終えるまでか。
    [[nodiscard]] bool IsActive() const { return m_phase != Phase::Idle; }
    /// @brief 暗くしている段か（真っ黒になるまで）。
    [[nodiscard]] bool IsFadingOut() const { return m_phase == Phase::FadingOut; }

private:
    enum class Phase { Idle, FadingOut, Dark, FadingIn };
    Phase m_phase = Phase::Idle;
    float m_time = 0.0f; ///< 今の段に入ってからの秒
};
