#include "Game/Camp/CampReturnRules.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <utility>

namespace {
    /// @brief 2 つの水平の位置の距離（m）。
    [[nodiscard]] float Distance(const WalkPosition& a, const WalkPosition& b) { return std::hypot(a.m_x - b.m_x, a.m_z - b.m_z); }

    /// @brief 道の線の点を WalkPosition にする。
    [[nodiscard]] WalkPosition ToPosition(const std::array<float, 2>& point) { return WalkPosition{ point[0], point[1] }; }

    /// @brief 乗れる物の上にいるとみなす、足元と地形の差（m）。
    constexpr float kOnObjectHeight = 1.0e-3f;

    /// @brief 目印の番号を、位置から近い順に並べる（同じ距離なら番号の順）。
    [[nodiscard]] std::vector<std::size_t> OrderMarks(const WalkPosition& position, std::span<const CampReturnMark> marks) {
        std::vector<std::size_t> order(marks.size());
        std::iota(order.begin(), order.end(), std::size_t{ 0 });
        std::stable_sort(order.begin(), order.end(),
            [&](std::size_t a, std::size_t b) { return Distance(position, marks[a].m_position) < Distance(position, marks[b].m_position); });
        return order;
    }
} // namespace

namespace CampReturnRules {
    CampReturnRefusal Decide(const CampReturnState& state) {
        if (state.m_isBusy) {
            return CampReturnRefusal::Busy;
        }
        if (state.m_isSleeping) {
            return CampReturnRefusal::Sleeping;
        }
        if (state.m_isFishHooked) {
            return CampReturnRefusal::FishHooked;
        }
        if (state.m_isSearching) {
            return CampReturnRefusal::Searching;
        }
        if (!state.m_hasPlace) {
            return CampReturnRefusal::NoPlace;
        }
        return CampReturnRefusal::None;
    }

    std::wstring RefusalText(CampReturnRefusal refusal) {
        switch (refusal) {
        case CampReturnRefusal::None:
            return {};
        case CampReturnRefusal::Busy:
            return L"今は拠点へ戻れない（ほかの動きの途中）";
        case CampReturnRefusal::Sleeping:
            return L"眠っている間は拠点へ戻れない";
        case CampReturnRefusal::FishHooked:
            return L"魚を持ち帰るか、放してから戻れます";
        case CampReturnRefusal::Searching:
            return L"拠点へ戻る道を調べている…";
        case CampReturnRefusal::NoPlace:
            return L"今は拠点へ戻れない";
        }
        return {};
    }

    std::vector<WalkPosition> MakeCandidates(const WalkPosition& center, std::span<const CampSeat> seats) {
        std::vector<WalkPosition> candidates{ CampLayout::ComputeStart(center), CampLayout::ComputeTentEntrance(center) };
        for (const CampSeat& seat : seats) {
            if (seat.m_hasStand) {
                candidates.push_back(WalkPosition{ seat.m_standX, seat.m_standZ });
            }
        }
        return candidates;
    }

    std::vector<CampReturnMark> MakeMarks(const ValleyTrails& trails, const WalkPosition& center) {
        std::vector<CampReturnMark> marks;
        for (std::size_t path = 0; path < trails.m_paths.size(); ++path) {
            const std::vector<std::array<float, 2>>& line = trails.m_paths[path];
            for (std::size_t index = 0; index < line.size(); ++index) {
                const WalkPosition point = ToPosition(line[index]);
                if (Distance(point, center) < kMarkDistance) {
                    continue;
                }
                const bool isNew = std::none_of(marks.begin(), marks.end(), [&point](const CampReturnMark& mark) { return Distance(mark.m_position, point) <= kMarkMergeDistance; });
                if (isNew) {
                    marks.push_back(CampReturnMark{ point, path, index });
                }
                break; // 道ごとに、初めて離れた点だけ
            }
        }
        return marks;
    }

    bool CanStandAndStep(const ValleyWalkRules& rules, const WalkPosition& position) {
        const float foot = rules.SampleHeight(position);
        if (!rules.CanStandAt(position, foot) || rules.SampleSupportHeight(position, foot) > foot + kOnObjectHeight) {
            return false; // 地面の上に立てない（乗れる物の上も、戻る所には使わない）
        }
        constexpr float kDiagonal = 0.70710678f;
        constexpr std::array<std::array<float, 2>, 8> kDirections{ { { 1.0f, 0.0f }, { -1.0f, 0.0f }, { 0.0f, 1.0f }, { 0.0f, -1.0f }, { kDiagonal, kDiagonal },
            { kDiagonal, -kDiagonal }, { -kDiagonal, kDiagonal }, { -kDiagonal, -kDiagonal } } };
        return std::any_of(kDirections.begin(), kDirections.end(), [&](const std::array<float, 2>& direction) {
            const WalkPosition moved = rules.Step(position, direction[0], direction[1], kFrameSeconds, 1.0f, foot);
            return Distance(moved, position) >= kMinStep;
        });
    }

    CampReturnWalk WalkToMark(const ValleyWalkRules& rules, const WalkPosition& start, const ValleyTrails& trails, const CampReturnMark& mark) {
        if (mark.m_path >= trails.m_paths.size() || mark.m_index >= trails.m_paths[mark.m_path].size()) {
            return {};
        }
        const std::vector<std::array<float, 2>>& line = trails.m_paths[mark.m_path];
        // 目印より根元の側で、一番近い点から歩き始める
        std::size_t target = 0;
        for (std::size_t index = 1; index <= mark.m_index; ++index) {
            if (Distance(start, ToPosition(line[index])) < Distance(start, ToPosition(line[target]))) {
                target = index;
            }
        }
        WalkPosition position = start;
        float foot = rules.SampleHeight(start);
        float best = Distance(position, ToPosition(line[target]));
        int stall = 0;
        for (int frame = 0; frame < kMaxFrames; ++frame) {
            // 向かう点に着いたか、次の点の方が近ければ、次の点へ
            while (target < mark.m_index) {
                const float toTarget = Distance(position, ToPosition(line[target]));
                if (toTarget > kReachDistance && Distance(position, ToPosition(line[target + 1])) > toTarget) {
                    break;
                }
                ++target;
                best = Distance(position, ToPosition(line[target]));
                stall = 0;
            }
            const WalkPosition goal = ToPosition(line[target]);
            const float distance = Distance(position, goal);
            if (target == mark.m_index && distance <= kReachDistance) {
                return CampReturnWalk{ true, frame };
            }
            const WalkPosition next = rules.Step(position, (goal.m_x - position.m_x) / distance, (goal.m_z - position.m_z) / distance, kFrameSeconds, 1.0f, foot);
            const float support = rules.SampleSupportHeight(next, foot);
            if (support > rules.SampleHeight(next) + kOnObjectHeight || support < foot - kFallHeight) {
                return CampReturnWalk{ false, frame + 1 }; // 物に乗ったか、落ちた（この目印は使わない）
            }
            foot = support;
            position = next;
            const float after = Distance(position, goal);
            if (after < best - kStallProgress) {
                best = after;
                stall = 0;
            }
            else if (++stall >= kStallFrames) {
                return CampReturnWalk{ false, frame + 1 }; // 1 秒進まない
            }
        }
        return CampReturnWalk{ false, kMaxFrames };
    }

    CampReturnCandidate CheckCandidate(const ValleyWalkRules& rules, const WalkPosition& position, const ValleyTrails& trails, std::span<const CampReturnMark> marks) {
        CampReturnCandidate result;
        result.m_position = position;
        result.m_canStand = CanStandAndStep(rules, position);
        if (!result.m_canStand) {
            return result;
        }
        // 近い目印から順に歩き、初めに着いた所で止める
        for (const std::size_t index : OrderMarks(position, marks)) {
            const CampReturnWalk walk = WalkToMark(rules, position, trails, marks[index]);
            result.m_frames += walk.m_frames;
            if (walk.m_isReached) {
                result.m_reachedMark = index;
                break;
            }
        }
        return result;
    }
} // namespace CampReturnRules

void CampReturnSearch::Reset(std::vector<WalkPosition> candidates, std::vector<CampReturnMark> marks) {
    m_candidates = std::move(candidates);
    m_marks = std::move(marks);
    m_results.clear();
    m_next = 0;
    m_isStarted = false;
}

bool CampReturnSearch::StepOne(const ValleyWalkRules& rules, const ValleyTrails& trails) {
    if (IsDone()) {
        return false;
    }
    bool isCandidateDone = false;
    if (!m_isStarted) {
        // 立てるか・1 歩（軽いので、このまま 1 回で）
        m_current = CampReturnCandidate{};
        m_current.m_position = m_candidates[m_next];
        m_current.m_canStand = CampReturnRules::CanStandAndStep(rules, m_current.m_position);
        m_order = OrderMarks(m_current.m_position, m_marks);
        m_orderIndex = 0;
        m_isStarted = true;
        isCandidateDone = !m_current.m_canStand || m_order.empty();
    }
    else {
        // 目印 1 つへ歩く（重いので、1 回に 1 つ）
        const std::size_t index = m_order[m_orderIndex++];
        const CampReturnWalk walk = CampReturnRules::WalkToMark(rules, m_current.m_position, trails, m_marks[index]);
        m_current.m_frames += walk.m_frames;
        if (walk.m_isReached) {
            m_current.m_reachedMark = index;
        }
        isCandidateDone = walk.m_isReached || m_orderIndex >= m_order.size();
    }
    if (isCandidateDone) {
        m_results.push_back(m_current);
        ++m_next;
        m_isStarted = false;
    }
    return IsDone();
}

bool CampReturnSearch::HasUsable() const {
    return std::any_of(m_results.begin(), m_results.end(), [](const CampReturnCandidate& candidate) { return candidate.IsUsable(); });
}

std::optional<WalkPosition> CampReturnSearch::ChoosePlace(const ValleyWalkRules& rules) const {
    if (!IsDone()) {
        return std::nullopt;
    }
    for (const CampReturnCandidate& candidate : m_results) {
        if (candidate.IsUsable() && CampReturnRules::CanStandAndStep(rules, candidate.m_position)) {
            return candidate.m_position;
        }
    }
    return std::nullopt;
}

bool CampReturnFade::Begin() {
    if (m_phase != Phase::Idle) {
        return false;
    }
    m_phase = Phase::FadingOut;
    m_time = 0.0f;
    return true;
}

CampReturnFadeEvent CampReturnFade::Advance(float seconds) {
    if (m_phase == Phase::Idle) {
        return CampReturnFadeEvent::None;
    }
    m_time += std::isfinite(seconds) && seconds > 0.0f ? seconds : 0.0f;
    switch (m_phase) {
    case Phase::FadingOut:
        if (m_time >= kFadeOutSeconds) {
            m_phase = Phase::Dark;
            m_time = 0.0f;
            return CampReturnFadeEvent::Relocate;
        }
        break;
    case Phase::Dark:
        if (m_time >= kDarkSeconds) {
            m_phase = Phase::FadingIn;
            m_time = 0.0f;
            return CampReturnFadeEvent::StartFadeIn;
        }
        break;
    case Phase::FadingIn:
        if (m_time >= kFadeInSeconds) {
            m_phase = Phase::Idle;
            m_time = 0.0f;
            return CampReturnFadeEvent::Finish;
        }
        break;
    case Phase::Idle:
        break;
    }
    return CampReturnFadeEvent::None;
}
