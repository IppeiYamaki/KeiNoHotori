#include "Engine/Graphics/OutlineNormals.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <unordered_map>

#include "Engine/Utility/Math/FiniteChecks.h"

namespace Engine {
    namespace {
        /// @brief 2 つの法線を同じ向きとみなす内積（約 0.8 度。継ぎ目の写しや UV の分かれで重なった法線を、平均で 1 つと数えるため）。
        constexpr float kSameDirectionDot = 0.9999f;

        /// @brief 太さの倍率を作るときの、内積の下限（倍率の上限 2 倍。とがった縁で殻を遠くへ押し出しすぎないため）。
        constexpr float kMinWidthScaleDot = 0.5f;

        /// @brief 格子のますの大きさ（束ねる幅の 4 倍。隣のますは、ますの中の位置が境目から幅の内にある向きだけを見るので、1 頂点あたり
        ///        平均で約 3.4 ます（27 ますの全部ではなく）を引く）。
        constexpr double kCellSize = 4.0 * static_cast<double>(kOutlineNormalWeldDistance);

        /// @brief 隣のますを見る、ますの中の位置の範囲（幅 ÷ ますの大きさ = 0.25 に、丸めの余裕を足した物。多めに見ても、束ねるかは最後に元の座標の差で
        ///        決めるので、決まりは変わらない）。成分の絶対値が 128 m 以下なら、double の丸めは 1e-9 ほどで余裕に収まる。128 m より大きい所では、
        ///        float の隣り合う値の差（2^-16 以上）が幅を超えるので、その成分は同じ値どうしだけが束になり、同じ値はいつも同じますに入る
        ///        （丸めが粗くても見落とさない）。
        constexpr double kNeighborReach = 0.25 + 1e-3;

        /// @brief 格子の番号の範囲（成分 ÷ ますの大きさを、この範囲に収めてから整数にする。隣のますを見る ±1 もあふれない）。
        constexpr double kMaxCellIndex = 4611686018427387904.0; // 2^62

        /// @brief 鎖の終わり（そのますの、ほかの頂点が無い）。
        constexpr std::uint32_t kNoVertex = 0xFFFFFFFFu;

        /// @brief 格子の 1 つのます（3 つの成分の番号）。
        struct CellKey {
            std::int64_t m_x = 0;
            std::int64_t m_y = 0;
            std::int64_t m_z = 0;

            [[nodiscard]] bool operator==(const CellKey& rhs) const noexcept = default;
        };

        /// @brief CellKey のハッシュ（3 つの番号を混ぜる）。
        struct CellKeyHash {
            [[nodiscard]] std::size_t operator()(const CellKey& key) const noexcept {
                std::uint64_t hash = static_cast<std::uint64_t>(key.m_x) * 0x9E3779B97F4A7C15ull;
                hash ^= static_cast<std::uint64_t>(key.m_y) + 0x9E3779B97F4A7C15ull + (hash << 6) + (hash >> 2);
                hash ^= static_cast<std::uint64_t>(key.m_z) + 0x9E3779B97F4A7C15ull + (hash << 6) + (hash >> 2);
                return static_cast<std::size_t>(hash);
            }
        };

        /// @brief 1 つの成分の、ますの番号と、隣のますを見る向き（-1 と 0、0 だけ、0 と 1、-1 から 1 のどれか）。
        struct CellAxis {
            std::int64_t m_index = 0;
            std::int64_t m_first = 0; ///< 見る隣の番号の差の最初（-1 か 0）
            std::int64_t m_last = 0;  ///< 見る隣の番号の差の最後（0 か 1）
        };

        /// @brief 1 つの成分のますの番号（double で割って floor し、範囲に収めてから整数にする。とても大きい有限の値は端のますに寄るが、
        ///        束ねるかは最後に元の座標の差で決めるので、決まりは変わらない）と、隣のますを見る向き。
        [[nodiscard]] CellAxis ToCellAxis(float coordinate) {
            const double scaled = static_cast<double>(coordinate) / kCellSize;
            const double cell = std::floor(scaled);
            const double local = scaled - cell; // ますの中の位置（0 以上 1 以下）
            return { static_cast<std::int64_t>(std::clamp(cell, -kMaxCellIndex, kMaxCellIndex)), local <= kNeighborReach ? -1 : 0, local >= 1.0 - kNeighborReach ? 1 : 0 };
        }

        /// @brief 2 つの位置を同じ束にするか（3 つの成分の差がどれも幅以下）。
        [[nodiscard]] bool IsWithinWeldDistance(const Vector3& a, const Vector3& b) {
            return std::fabs(a.x - b.x) <= kOutlineNormalWeldDistance && std::fabs(a.y - b.y) <= kOutlineNormalWeldDistance &&
                std::fabs(a.z - b.z) <= kOutlineNormalWeldDistance;
        }

        /// @brief 和集合（束の代表をたどる。たどった道を短くする）。
        [[nodiscard]] std::uint32_t FindRoot(std::vector<std::uint32_t>& parents, std::uint32_t index) {
            while (parents[index] != index) {
                parents[index] = parents[parents[index]];
                index = parents[index];
            }
            return index;
        }
    } // namespace

    std::vector<VertexOutlineNormal> BuildOutlineNormals(std::span<const VertexPositionNormalTexture> vertices) {
        // 既定は、どの頂点も元の法線（ビットまで同じ）と倍率 1。平均した向きを入れる束の頂点だけを、後で書き換える
        std::vector<VertexOutlineNormal> result(vertices.size());
        for (std::size_t i = 0; i < vertices.size(); ++i) {
            result[i] = { vertices[i].m_normal, 1.0f };
        }

        // 束ねてよい頂点（位置と法線が有限で、法線の長さが 0 でない）の、長さ 1 の法線
        const std::uint32_t vertexCount = static_cast<std::uint32_t>(vertices.size());
        std::vector<Vector3> unitNormals(vertexCount);
        std::vector<bool> isUsable(vertexCount, false);
        for (std::uint32_t i = 0; i < vertexCount; ++i) {
            const VertexPositionNormalTexture& vertex = vertices[i];
            const float length = IsFinite(vertex.m_normal) ? vertex.m_normal.Length() : 0.0f;
            if (IsFinite(vertex.m_position) && std::isfinite(length) && length > 0.0f) {
                unitNormals[i] = vertex.m_normal / length;
                isUsable[i] = true;
            }
        }

        // 格子の表に入れ（ますごとの頂点は、next でつないだ鎖）、自分のますと、境目から幅の内にある向きの隣のますの頂点と、元の座標の差で比べて束ねる
        std::vector<std::array<CellAxis, 3>> axes(vertexCount);
        std::unordered_map<CellKey, std::uint32_t, CellKeyHash> heads; // ますの鎖の先頭の頂点
        heads.reserve(vertexCount);
        std::vector<std::uint32_t> next(vertexCount, kNoVertex);
        for (std::uint32_t i = 0; i < vertexCount; ++i) {
            if (!isUsable[i]) {
                continue;
            }
            const Vector3& position = vertices[i].m_position;
            axes[i] = { ToCellAxis(position.x), ToCellAxis(position.y), ToCellAxis(position.z) };
            const auto [head, isInserted] = heads.try_emplace(CellKey{ axes[i][0].m_index, axes[i][1].m_index, axes[i][2].m_index }, i);
            if (!isInserted) {
                next[i] = head->second;
                head->second = i;
            }
        }
        std::vector<std::uint32_t> parents(vertexCount);
        std::iota(parents.begin(), parents.end(), 0u);
        for (std::uint32_t i = 0; i < vertexCount; ++i) {
            if (!isUsable[i]) {
                continue;
            }
            const std::array<CellAxis, 3>& axis = axes[i];
            for (std::int64_t dx = axis[0].m_first; dx <= axis[0].m_last; ++dx) {
                for (std::int64_t dy = axis[1].m_first; dy <= axis[1].m_last; ++dy) {
                    for (std::int64_t dz = axis[2].m_first; dz <= axis[2].m_last; ++dz) {
                        const auto found = heads.find(CellKey{ axis[0].m_index + dx, axis[1].m_index + dy, axis[2].m_index + dz });
                        if (found == heads.end()) {
                            continue;
                        }
                        // 組は番号の小さい方の頂点の番で比べる（幅の内にある 2 頂点のますが違えば、どちらの頂点も相手のますの向きの隣を見るので、小さい方の番で見つかる）
                        for (std::uint32_t j = found->second; j != kNoVertex; j = next[j]) {
                            if (j > i && IsWithinWeldDistance(vertices[i].m_position, vertices[j].m_position)) {
                                const std::uint32_t rootI = FindRoot(parents, i);
                                const std::uint32_t rootJ = FindRoot(parents, j);
                                if (rootI != rootJ) {
                                    parents[rootJ] = rootI;
                                }
                            }
                        }
                    }
                }
            }
        }

        // 束ごとに頂点を集める（代表の番号で数え分け、束の中は頂点の番号の順）。2 頂点以上の束だけを見る
        std::vector<std::uint32_t> roots(vertexCount, kNoVertex);
        std::vector<std::uint32_t> groupStarts(static_cast<std::size_t>(vertexCount) + 1, 0u);
        for (std::uint32_t i = 0; i < vertexCount; ++i) {
            if (isUsable[i]) {
                roots[i] = FindRoot(parents, i);
                ++groupStarts[static_cast<std::size_t>(roots[i]) + 1];
            }
        }
        for (std::size_t k = 0; k < vertexCount; ++k) {
            groupStarts[k + 1] += groupStarts[k];
        }
        std::vector<std::uint32_t> ordered(groupStarts[vertexCount]);
        std::vector<std::uint32_t> cursors(groupStarts.begin(), groupStarts.end() - 1);
        for (std::uint32_t i = 0; i < vertexCount; ++i) {
            if (roots[i] != kNoVertex) {
                ordered[cursors[roots[i]]++] = i;
            }
        }
        std::vector<Vector3> directions;
        for (std::uint32_t root = 0; root < vertexCount; ++root) {
            const std::span<const std::uint32_t> members(ordered.data() + groupStarts[root], groupStarts[root + 1] - groupStarts[root]);
            if (members.size() < 2) {
                continue;
            }
            // 向きの違う法線だけを 1 つずつ足す（同じ向きの重なりで、平均が片寄らないように）
            directions.clear();
            for (const std::uint32_t member : members) {
                const Vector3& normal = unitNormals[member];
                const bool isNew = std::none_of(directions.begin(), directions.end(), [&normal](const Vector3& direction) { return direction.Dot(normal) >= kSameDirectionDot; });
                if (isNew) {
                    directions.push_back(normal);
                }
            }
            // 向きが 1 つだけの束（なめらかな所）は、元の法線のまま
            if (directions.size() < 2) {
                continue;
            }
            Vector3 sum;
            for (const Vector3& direction : directions) {
                sum += direction;
            }
            const float sumLength = sum.Length();
            if (!(sumLength > 0.0f)) {
                continue;
            }
            const Vector3 average = sum / sumLength;
            // 束の頂点の、平均との内積の最小が小さい束（打ち消し合う束）は、元の法線のまま
            float minDot = 1.0f;
            for (const std::uint32_t member : members) {
                minDot = std::min(minDot, average.Dot(unitNormals[member]));
            }
            if (minDot < kOutlineNormalMinDot) {
                continue;
            }
            // 平均した向きと、殻の自分の面の平面からの距離を太さのままにする倍率（内積が 0.5 未満の頂点は 2 で止まる）
            for (const std::uint32_t member : members) {
                const float dot = std::max(average.Dot(unitNormals[member]), kMinWidthScaleDot);
                result[member] = { average, 1.0f / dot };
            }
        }
        return result;
    }
} // namespace Engine
