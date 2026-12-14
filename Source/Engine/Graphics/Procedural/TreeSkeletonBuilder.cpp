// 木の骨組み（節の木）と、太さ・鎖・折れ・年齢・風・葉と花の板を作る（試作 tree_proto.html の生成器の前半を C++ に移した物）。
// 乱数を引く順は試作と同じにする（C++ の関数の引数の評価の順は決まっていないので、乱数は 1 つずつ名前のある値に受けてから使う）。
#include "Engine/Graphics/Procedural/TreeBuild.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "Engine/Graphics/Procedural/ProceduralRandom.h"

namespace Engine {
    namespace {
        /// @brief 空間の植民: 節の向きから、この角（110 度）より後ろの点は見ない。
        const double kPerceptionCos = std::cos(110.0 * kTreeDegree);

        /// @brief 乱数の列を作る。
        [[nodiscard]] ProceduralRandom MakeRandom(std::uint32_t seed, TreeStream stream) { return ProceduralRandom(seed, static_cast<std::uint32_t>(stream)); }

        /// @brief 球面の上の一様な向き（試作の Rng.unit。sym → f01 の順に引く）。
        [[nodiscard]] TreeVec RandomUnit(ProceduralRandom& random) {
            const double z = random.NextSigned();
            const double angle = random.NextUnit() * kTreeTau;
            const double r = std::sqrt(std::max(0.0, 1.0 - z * z));
            return { r * std::cos(angle), z, r * std::sin(angle) };
        }

        /// @brief 半径 1 の球の中の一様な点（外れたら引き直す。試作の Rng.inBall）。
        [[nodiscard]] TreeVec RandomInBall(ProceduralRandom& random) {
            for (;;) {
                const double x = random.NextSigned();
                const double y = random.NextSigned();
                const double z = random.NextSigned();
                if (x * x + y * y + z * z <= 1.0) {
                    return { x, y, z };
                }
            }
        }

        /// @brief 空間の格子（近くの点と節を探す。試作の Grid）。升の中は足した順。格子を回して結果を作らない（升を探す順は x, y, z の決まった順）。
        class TreeGrid final {
        public:
            explicit TreeGrid(double cell) : m_inverse(1.0 / cell) {}

            void Insert(std::int32_t index, double x, double y, double z) {
                m_cells[MakeKey(Floor(x), Floor(y), Floor(z))].push_back(index);
            }

            /// @brief (x, y, z) から半径 r の升の中の全部の番号を、決まった順に回す。
            template <class Function> void ForEachNear(double x, double y, double z, double r, const Function& function) const {
                const auto n = static_cast<std::int64_t>(std::ceil(r * m_inverse));
                const std::int64_t cx = Floor(x);
                const std::int64_t cy = Floor(y);
                const std::int64_t cz = Floor(z);
                for (std::int64_t ix = cx - n; ix <= cx + n; ++ix) {
                    for (std::int64_t iy = cy - n; iy <= cy + n; ++iy) {
                        for (std::int64_t iz = cz - n; iz <= cz + n; ++iz) {
                            const auto found = m_cells.find(MakeKey(ix, iy, iz));
                            if (found == m_cells.end()) {
                                continue;
                            }
                            for (const std::int32_t index : found->second) {
                                function(index);
                            }
                        }
                    }
                }
            }

            /// @brief (x, y, z) から距離 r より近い節があるか（試作の Grid.any）。
            [[nodiscard]] bool AnyNodeWithin(double x, double y, double z, double r, const TreeSkeleton& skeleton) const {
                const double r2 = r * r;
                bool isFound = false;
                ForEachNear(x, y, z, r, [&](std::int32_t j) {
                    if (isFound) {
                        return;
                    }
                    const double dx = skeleton.m_x[j] - x;
                    const double dy = skeleton.m_y[j] - y;
                    const double dz = skeleton.m_z[j] - z;
                    if (dx * dx + dy * dy + dz * dz < r2) {
                        isFound = true;
                    }
                });
                return isFound;
            }

        private:
            [[nodiscard]] std::int64_t Floor(double value) const { return static_cast<std::int64_t>(std::floor(value * m_inverse)); }
            [[nodiscard]] static std::int64_t MakeKey(std::int64_t ix, std::int64_t iy, std::int64_t iz) { return ((ix + 4096) * 8192 + (iy + 4096)) * 8192 + (iz + 4096); }

            double m_inverse = 1.0;
            std::unordered_map<std::int64_t, std::vector<std::int32_t>> m_cells;
        };

        /// @brief 枝を伸ばすときの値（試作の growBranch の o）。
        struct BranchShape {
            double m_drop = 0.0;        ///< 先ほど下がる角（rad）
            double m_up = 0.0;          ///< 先ほど上がる角（rad）
            double m_wobble = 0.0;
            int m_levels = 0;
            double m_subPerMeter = 0.0;
            double m_subLength = 0.0;
            double m_subAngle = 0.0;    ///< rad
        };

        /// @brief 若木の下枝の枯れる年齢（付け根の高さ h と冠の下端 cb から）。
        [[nodiscard]] double JuvenileDeath(double h, double crownBase) { return TreeClamp(std::sqrt(std::max(0.0, h) / std::max(1e-6, crownBase)), 0.05, kTreeLatestDeath); }

        /// @brief 枝を 1 本伸ばす（段の決まりの枝、若木の下枝、その小枝）。start の節から向き dir で長さ length。伸ばした節を返す。
        std::vector<std::int32_t> GrowBranch(TreeSkeleton& skeleton, std::int32_t start, const TreeVec& direction, double length, double segment, ProceduralRandom& random,
            const BranchShape& shape, int level, std::uint8_t flag, double juvenileHeight) {
            const int n = std::max(2, static_cast<int>(std::ceil(length / segment)));
            const double dl = length / n;
            double hx = direction.x;
            double hz = direction.z;
            const double hl = std::sqrt(hx * hx + hz * hz);
            if (hl < 1e-6) {
                const double a = random.NextUnit() * kTreeTau;
                hx = std::cos(a);
                hz = std::sin(a);
            }
            else {
                hx /= hl;
                hz /= hl;
            }
            const double elevation0 = std::asin(TreeClamp(direction.y, -1.0, 1.0));
            double x = skeleton.m_x[start];
            double y = skeleton.m_y[start];
            double z = skeleton.m_z[start];
            std::int32_t previous = start;
            std::vector<std::int32_t> nodes;
            std::vector<TreeVec> directions;
            nodes.reserve(static_cast<std::size_t>(n));
            directions.reserve(static_cast<std::size_t>(n));
            for (int i = 1; i <= n; ++i) {
                const double f = static_cast<double>(i) / n;
                const double wobble = random.NextSigned() * shape.m_wobble * 0.5;
                const double c = std::cos(wobble);
                const double s = std::sin(wobble);
                const double nhx = hx * c - hz * s;
                const double nhz = hx * s + hz * c;
                hx = nhx;
                hz = nhz;
                const double jitter = random.NextSigned() * shape.m_wobble * 0.15;
                const double elevation = TreeClamp(elevation0 - shape.m_drop * f + shape.m_up * f * f + jitter, -1.45, 1.45);
                const double ce = std::cos(elevation);
                const TreeVec step{ ce * hx, std::sin(elevation), ce * hz };
                x += step.x * dl;
                y += step.y * dl;
                z += step.z * dl;
                if (y < 0.03) {
                    y = 0.03; // 地面の下へは入れない
                }
                previous = skeleton.Add(x, y, z, previous, flag, step, juvenileHeight);
                nodes.push_back(previous);
                directions.push_back(step);
            }
            if (level < shape.m_levels && shape.m_subPerMeter > 0.0) {
                const int count = static_cast<int>(std::floor(length * shape.m_subPerMeter * (level == 0 ? 1.0 : 0.8) + random.NextUnit()));
                for (int k = 0; k < count; ++k) {
                    const double spread = random.NextSigned();
                    const double u = 0.12 + 0.83 * (k + 0.5 + spread * 0.35) / count;
                    const double lengthRatio = 0.65 + 0.5 * random.NextUnit();
                    const double tilt = random.NextSigned() * 0.25;
                    const int index = static_cast<int>(TreeClamp(std::floor(u * n) - 1.0, 0.0, n - 1.0));
                    const double remain = length * (1.0 - static_cast<double>(index + 1) / n);
                    const double subLength = shape.m_subLength * remain * lengthRatio;
                    if (subLength < segment * 0.9 || skeleton.GetCount() >= kTreeMaxNodes) {
                        continue;
                    }
                    const TreeVec& d = directions[static_cast<std::size_t>(index)];
                    // 親の枝に垂直な「上」の周りに、左右へ交互に回す（平たい枝の面）
                    const TreeVec upAxis = TreeNormalize(-d.y * d.x, 1.0 - d.y * d.y, -d.y * d.z);
                    const double side = (k % 2 == 0) ? 1.0 : -1.0;
                    TreeVec subDirection = TreeRotateAround(d, upAxis, side * shape.m_subAngle);
                    subDirection = TreeNormalize(subDirection.x, subDirection.y + tilt, subDirection.z);
                    BranchShape subShape = shape;
                    subShape.m_drop = shape.m_drop * 0.6;
                    subShape.m_up = shape.m_up * 0.6;
                    GrowBranch(skeleton, nodes[static_cast<std::size_t>(index)], subDirection, subLength, segment * 0.85, random, subShape, level + 1, flag, juvenileHeight);
                }
            }
            return nodes;
        }

        /// @brief 空間の植民（space colonization）。点ごとに「いちばん近い、見える節」を覚え、新しい節ができたときだけ直す（試作の colonize）。
        void Colonize(TreeSkeleton& skeleton, const TreeType& type, const TreeContext& context, std::uint32_t seed, const std::vector<std::int32_t>& leaders) {
            ProceduralRandom random = MakeRandom(seed, TreeStream::Crown);
            const double height = context.m_height;
            const double crownBase = context.m_crownBase;
            const double crownRadius = context.m_crownRadius;
            const double kill = type.Get(TreeParam::CrownKill);
            const double influence = std::max(type.Get(TreeParam::CrownInfluence), kill * 1.05);
            const double step = type.Get(TreeParam::CrownStep);
            const double hollow = type.Get(TreeParam::CrownHollow);
            const auto wanted = static_cast<int>(std::round(type.Get(TreeParam::CrownPoints)));
            const double light = type.Get(TreeParam::BranchLight);
            const double gravity = type.Get(TreeParam::BranchGravity);
            const double lead = type.Get(TreeParam::BranchLeader);
            const double wobble = type.Get(TreeParam::BranchWobble);
            // 1) 冠の形の中に点をまく（芯の近くは空ける）。高さと円板の中を一様に選び、形の外は捨てる
            const double maxRadius = crownRadius * (1.0 + context.m_lumpAmount * 1.6);
            std::vector<double> px;
            std::vector<double> py;
            std::vector<double> pz;
            px.reserve(static_cast<std::size_t>(wanted));
            py.reserve(static_cast<std::size_t>(wanted));
            pz.reserve(static_cast<std::size_t>(wanted));
            for (int guard = 0; static_cast<int>(px.size()) < wanted && guard < wanted * 80; ++guard) {
                const double y = crownBase + (height - crownBase) * random.NextUnit();
                const double angle = random.NextUnit() * kTreeTau;
                const double d = maxRadius * std::sqrt(random.NextUnit());
                const double envelope = context.EnvelopeRadius(y, angle);
                if (d > envelope || d < hollow * envelope) {
                    continue;
                }
                const std::array<double, 2> axis = context.Axis(y);
                px.push_back(axis[0] + d * std::cos(angle));
                py.push_back(y);
                pz.push_back(axis[1] + d * std::sin(angle));
            }
            const auto pointCount = static_cast<std::int32_t>(px.size());
            TreeGrid pointGrid(influence);
            for (std::int32_t i = 0; i < pointCount; ++i) {
                pointGrid.Insert(i, px[i], py[i], pz[i]);
            }
            std::vector<std::uint8_t> alive(static_cast<std::size_t>(pointCount), 1);
            std::vector<std::int32_t> closest(static_cast<std::size_t>(pointCount), -1);
            std::vector<double> closestDistance2(static_cast<std::size_t>(pointCount), std::numeric_limits<double>::infinity());
            TreeGrid nodeGrid(std::max(step * 0.5, 0.02));
            const double influence2 = influence * influence;
            const double kill2 = kill * kill;
            // 節 j ができた: 届いた点を消し、届く範囲の点の「いちばん近い節」を j に替える
            const auto visit = [&](std::int32_t j) {
                const double x = skeleton.m_x[j];
                const double y = skeleton.m_y[j];
                const double z = skeleton.m_z[j];
                const double tx = skeleton.m_dx[j];
                const double ty = skeleton.m_dy[j];
                const double tz = skeleton.m_dz[j];
                pointGrid.ForEachNear(x, y, z, influence, [&](std::int32_t i) {
                    if (!alive[i]) {
                        return;
                    }
                    const double vx = px[i] - x;
                    const double vy = py[i] - y;
                    const double vz = pz[i] - z;
                    const double d2 = vx * vx + vy * vy + vz * vz;
                    if (d2 < kill2) {
                        alive[i] = 0;
                        return;
                    }
                    if (d2 >= influence2 || d2 >= closestDistance2[i]) {
                        return;
                    }
                    if (vx * tx + vy * ty + vz * tz < kPerceptionCos * std::sqrt(d2)) {
                        return;
                    }
                    closestDistance2[i] = d2;
                    closest[i] = j;
                });
            };
            // 幹がまだ点に届かないとき: 範囲を広げて探す（最初の伸びの前だけ）
            const auto expandSearch = [&](double r) {
                const double r2 = r * r;
                for (std::int32_t i = 0; i < pointCount; ++i) {
                    if (!alive[i] || closest[i] >= 0) {
                        continue;
                    }
                    for (std::int32_t j = 0; j < skeleton.GetCount(); ++j) {
                        const double vx = px[i] - skeleton.m_x[j];
                        const double vy = py[i] - skeleton.m_y[j];
                        const double vz = pz[i] - skeleton.m_z[j];
                        const double d2 = vx * vx + vy * vy + vz * vz;
                        if (d2 >= r2 || d2 >= closestDistance2[i]) {
                            continue;
                        }
                        if (vx * skeleton.m_dx[j] + vy * skeleton.m_dy[j] + vz * skeleton.m_dz[j] < kPerceptionCos * std::sqrt(d2)) {
                            continue;
                        }
                        closestDistance2[i] = d2;
                        closest[i] = j;
                    }
                }
            };
            for (std::int32_t j = 0; j < skeleton.GetCount(); ++j) {
                nodeGrid.Insert(j, skeleton.m_x[j], skeleton.m_y[j], skeleton.m_z[j]);
                visit(j);
            }
            std::unordered_set<std::int32_t> leaderSet(leaders.begin(), leaders.end());
            bool hasGrown = false;
            int expand = 0;
            std::vector<double> ax;
            std::vector<double> ay;
            std::vector<double> az;
            std::vector<std::int32_t> counts;
            std::vector<std::int32_t> born;
            for (int iteration = 0; iteration < kTreeMaxIterations && skeleton.GetCount() < kTreeMaxNodes; ++iteration) {
                const std::int32_t n = skeleton.GetCount();
                ax.assign(static_cast<std::size_t>(n), 0.0);
                ay.assign(static_cast<std::size_t>(n), 0.0);
                az.assign(static_cast<std::size_t>(n), 0.0);
                counts.assign(static_cast<std::size_t>(n), 0);
                int aliveCount = 0;
                for (std::int32_t i = 0; i < pointCount; ++i) {
                    if (!alive[i]) {
                        continue;
                    }
                    ++aliveCount;
                    const std::int32_t j = closest[i];
                    if (j < 0) {
                        continue;
                    }
                    const double inverse = 1.0 / std::sqrt(closestDistance2[i]);
                    ax[j] += (px[i] - skeleton.m_x[j]) * inverse;
                    ay[j] += (py[i] - skeleton.m_y[j]) * inverse;
                    az[j] += (pz[i] - skeleton.m_z[j]) * inverse;
                    ++counts[j];
                }
                if (aliveCount == 0) {
                    break;
                }
                born.clear();
                for (std::int32_t j = 0; j < n; ++j) {
                    if (counts[j] == 0 || skeleton.m_childCount[j] >= 4) {
                        continue;
                    }
                    TreeVec g = TreeNormalize(ax[j], ay[j], az[j]);
                    const std::array<double, 2> axis = context.Axis(std::min(skeleton.m_y[j], height));
                    const double hx = skeleton.m_x[j] - axis[0];
                    const double hz = skeleton.m_z[j] - axis[1];
                    g.y += light - gravity * std::min(1.5, std::sqrt(hx * hx + hz * hz) / crownRadius); // 光（上）と重力（幹から離れるほど下）
                    const bool isLeader = leaderSet.contains(j);
                    if (isLeader) {
                        g.y += lead * 1.5;
                        g.x -= hx / crownRadius * lead;
                        g.z -= hz / crownRadius * lead;
                    }
                    if (wobble > 0.0) {
                        const TreeVec u = RandomUnit(random);
                        g = g + u * wobble;
                    }
                    g = TreeNormalize(g);
                    const double nx = skeleton.m_x[j] + g.x * step;
                    const double ny = skeleton.m_y[j] + g.y * step;
                    const double nz = skeleton.m_z[j] + g.z * step;
                    if (ny < 0.05) {
                        continue;
                    }
                    if (nodeGrid.AnyNodeWithin(nx, ny, nz, step * 0.35, skeleton)) {
                        continue; // すぐ近くに節があれば作らない（重なりと行き止まりの繰り返しを防ぐ）
                    }
                    const std::int32_t k = skeleton.Add(nx, ny, nz, j, isLeader ? static_cast<std::uint8_t>(TreeNodeFlag::Leader) : 0, g);
                    if (isLeader) {
                        leaderSet.erase(j);
                        leaderSet.insert(k);
                    }
                    nodeGrid.Insert(k, nx, ny, nz);
                    born.push_back(k);
                }
                for (const std::int32_t k : born) {
                    visit(k);
                }
                if (born.empty()) {
                    if (!hasGrown && expand < 6) {
                        ++expand;
                        expandSearch(influence * (1 + expand));
                        continue;
                    }
                    break;
                }
                hasGrown = true;
            }
        }

        /// @brief 先の小枝: 空間の植民で伸びた枝の先ごとに、短い小枝を斜め前へ足す（2 節。少し上を向く。試作の addTwigs）。
        void AddTwigs(TreeSkeleton& skeleton, const TreeType& type, std::uint32_t seed) {
            const double wanted = type.Get(TreeParam::BranchTwigs);
            if (wanted <= 0.0) {
                return;
            }
            ProceduralRandom random = MakeRandom(seed, TreeStream::Twig);
            const double length = type.Get(TreeParam::BranchTwigLength);
            const std::int32_t last = skeleton.GetCount();
            for (std::int32_t j = 1; j < last; ++j) {
                if (skeleton.m_childCount[j] != 0 || skeleton.HasFlag(j, TreeNodeFlag::Trunk)) {
                    continue;
                }
                const double whole = std::floor(wanted);
                const int count = static_cast<int>(whole) + (random.NextUnit() < wanted - whole ? 1 : 0);
                const TreeVec d = skeleton.GetDirection(j);
                const double a0 = random.NextUnit() * kTreeTau;
                for (int k = 0; k < count && skeleton.GetCount() < kTreeMaxNodes; ++k) {
                    // d に垂直な軸（d の周りに等しく回す）で 25〜55 度開く
                    const TreeVec reference = std::fabs(d.y) < 0.9 ? TreeVec{ 0.0, 1.0, 0.0 } : TreeVec{ 1.0, 0.0, 0.0 };
                    const TreeVec axis0 = TreeNormalize(d.Cross(reference));
                    const double turn = random.NextSigned();
                    const TreeVec axis = TreeRotateAround(axis0, d, a0 + k * kTreeTau / std::max(1, count) + turn * 0.5);
                    const double open = random.NextUnit();
                    TreeVec twigDirection = TreeRotateAround(d, axis, (25.0 + 30.0 * open) * kTreeDegree);
                    twigDirection = TreeNormalize(twigDirection.x, twigDirection.y + 0.2, twigDirection.z);
                    const double twigLength = length * (0.6 + 0.6 * random.NextUnit());
                    const double bend = random.NextSigned() * 0.25;
                    double x = skeleton.m_x[j];
                    double y = skeleton.m_y[j];
                    double z = skeleton.m_z[j];
                    std::int32_t previous = j;
                    for (int s = 1; s <= 2; ++s) {
                        const TreeVec dd = TreeNormalize(twigDirection + axis * (bend * (s - 1)));
                        x += dd.x * twigLength / 2.0;
                        y += dd.y * twigLength / 2.0;
                        z += dd.z * twigLength / 2.0;
                        previous = skeleton.Add(x, std::max(0.03, y), z, previous, 0, dd);
                    }
                }
            }
        }

        /// @brief 若木の下枝（広葉樹）: 冠の下端より下の幹に、育つうちに枯れて落ちる短い枝を付ける（試作の addJuveniles）。
        void AddJuveniles(TreeSkeleton& skeleton, const TreeType& type, const TreeContext& context, std::uint32_t seed) {
            const double amount = type.Get(TreeParam::BranchJuvenile);
            if (amount <= 0.0 || context.m_crownBase < 0.6) {
                return;
            }
            ProceduralRandom random = MakeRandom(seed, TreeStream::Juvenile);
            const double crownBase = context.m_crownBase;
            const double step = type.Get(TreeParam::CrownStep);
            const double spacing = 0.5 / amount;
            BranchShape shape;
            shape.m_drop = type.Get(TreeParam::BranchGravity) * 0.6 + 0.15;
            shape.m_up = 0.1;
            shape.m_wobble = 0.25;
            shape.m_levels = 1;
            shape.m_subPerMeter = 3.0;
            shape.m_subLength = 0.5;
            shape.m_subAngle = 50.0 * kTreeDegree;
            const double lengthBase = std::min(context.m_crownRadius * 0.45, 0.5 + 0.1 * context.m_height);
            const std::int32_t last = skeleton.GetCount();
            double nextY = 0.35 + random.NextUnit() * spacing;
            double lastY = -1.0;
            double azimuth = random.NextUnit() * kTreeTau;
            for (std::int32_t j = 1; j < last; ++j) {
                if (!skeleton.HasFlag(j, TreeNodeFlag::Trunk)) {
                    continue;
                }
                const double y = skeleton.m_y[j];
                if (y < lastY) {
                    nextY = 0.35 + random.NextUnit() * spacing; // 次の幹（株立ち）
                }
                lastY = y;
                if (y < nextY || y >= crownBase - step * 0.5) {
                    continue;
                }
                nextY = y + spacing * (0.7 + 0.6 * random.NextUnit());
                azimuth += 137.5 * kTreeDegree + random.NextSigned() * 25.0 * kTreeDegree;
                const double elevation = (28.0 + 30.0 * random.NextUnit()) * kTreeDegree;
                const double branchLength = lengthBase * (0.55 + 0.6 * random.NextUnit()) * (0.5 + 0.5 * y / crownBase);
                const TreeVec direction{ std::cos(elevation) * std::cos(azimuth), std::sin(elevation), std::cos(elevation) * std::sin(azimuth) };
                GrowBranch(skeleton, j, direction, branchLength, step * 0.8, random, shape, 0, static_cast<std::uint8_t>(TreeNodeFlag::Juvenile), y);
            }
        }

        /// @brief 広葉樹と低木: 幹を先に伸ばし、空間の植民で冠を埋め、若木の下枝を足す（試作の buildColonize）。
        void BuildColonize(TreeSkeleton& skeleton, const TreeType& type, const TreeContext& context, std::uint32_t seed) {
            ProceduralRandom random = MakeRandom(seed, TreeStream::Stems);
            const double height = context.m_height;
            const double crownBase = context.m_crownBase;
            const double step = type.Get(TreeParam::CrownStep);
            const bool isShrub = type.GetMethod() == TreeMethod::Shrub;
            const auto trunkFlag = static_cast<std::uint8_t>(TreeNodeFlag::Trunk);
            skeleton.Add(0.0, 0.0, 0.0, -1, trunkFlag, TreeVec{ 0.0, 1.0, 0.0 }); // 根（0 番）
            const int stems = std::max(1, static_cast<int>(std::round(type.Get(TreeParam::TrunkStems))));
            const double topY = isShrub ? std::max(step, crownBase)
                                        : TreeClamp(crownBase + type.Get(TreeParam::TrunkInCrown) * (height - crownBase), step, std::max(step, height - step * 0.5));
            std::vector<std::int32_t> leaders;
            if (stems == 1) {
                const int n = std::max(2, static_cast<int>(std::ceil(topY / step)));
                std::int32_t previous = 0;
                for (int i = 1; i <= n; ++i) {
                    const double y = topY * i / n;
                    const std::array<double, 2> axis = context.Axis(y);
                    previous = skeleton.Add(axis[0], y, axis[1], previous, trunkFlag);
                }
                leaders.push_back(previous);
            }
            else {
                const double azimuth0 = random.NextUnit() * kTreeTau;
                const double spread = type.Get(TreeParam::TrunkStemSpread) * kTreeDegree;
                for (int s = 0; s < stems; ++s) {
                    const double azimuth = azimuth0 + (s + 0.35 * random.NextSigned()) * kTreeTau / stems;
                    const double stemSpread = spread * (0.45 + 0.55 * random.NextUnit());
                    const double length = topY / std::max(0.2, std::cos(stemSpread)) * (0.8 + 0.35 * random.NextUnit());
                    const int n = std::max(2, static_cast<int>(std::ceil(length / step)));
                    double x = 0.0;
                    double y = 0.0;
                    double z = 0.0;
                    std::int32_t previous = 0;
                    for (int i = 1; i <= n; ++i) {
                        const double e = stemSpread * (1.0 - 0.45 * i / n); // 先ほど立ち上がる
                        const TreeVec direction{ std::sin(e) * std::cos(azimuth), std::cos(e), std::sin(e) * std::sin(azimuth) };
                        x += direction.x * length / n;
                        y += direction.y * length / n;
                        z += direction.z * length / n;
                        previous = skeleton.Add(x, y, z, previous, trunkFlag, direction);
                    }
                    leaders.push_back(previous);
                }
            }
            for (const std::int32_t leader : leaders) {
                skeleton.AddFlag(leader, TreeNodeFlag::Leader);
            }
            Colonize(skeleton, type, context, seed, leaders);
            AddTwigs(skeleton, type, seed);
            if (!isShrub) {
                AddJuveniles(skeleton, type, context, seed);
            }
        }

        /// @brief 針葉樹: 真っすぐな芯から、段ごとに輪のように枝を出す（高いほど短く、下ほど垂れる。試作の buildWhorl）。
        void BuildWhorl(TreeSkeleton& skeleton, const TreeType& type, const TreeContext& context, std::uint32_t seed) {
            ProceduralRandom random = MakeRandom(seed, TreeStream::Whorl);
            const double height = context.m_height;
            const double crownBase = context.m_crownBase;
            const double step = type.Get(TreeParam::CrownStep);
            const double spacing = type.Get(TreeParam::WhorlSpacing);
            std::vector<double> whorls;
            double h = std::min(0.35, spacing * 0.6) + spacing * 0.5 * random.NextUnit();
            while (h < height - std::max(0.2, spacing * 0.4)) {
                whorls.push_back(h);
                h += spacing * (0.85 + 0.3 * random.NextUnit());
            }
            // 幹の節: 段の高さに必ず節を置き、間は 1 歩以下に刻む
            const auto trunkFlag = static_cast<std::uint8_t>(TreeNodeFlag::Trunk);
            skeleton.Add(0.0, 0.0, 0.0, -1, trunkFlag, TreeVec{ 0.0, 1.0, 0.0 });
            std::vector<double> marks = whorls;
            marks.push_back(height);
            std::vector<std::int32_t> atWhorl;
            double previousY = 0.0;
            std::int32_t previous = 0;
            for (std::size_t k = 0; k < marks.size(); ++k) {
                const double wy = marks[k];
                const int n = std::max(1, static_cast<int>(std::ceil((wy - previousY) / step)));
                for (int i = 1; i <= n; ++i) {
                    const double y = i == n ? wy : previousY + (wy - previousY) * i / n;
                    const std::array<double, 2> axis = context.Axis(y);
                    previous = skeleton.Add(axis[0], y, axis[1], previous, trunkFlag);
                }
                if (k < whorls.size()) {
                    atWhorl.push_back(previous);
                }
                previousY = wy;
            }
            skeleton.AddFlag(previous, TreeNodeFlag::Leader);
            BranchShape shape;
            shape.m_drop = type.Get(TreeParam::BranchGravity) * 0.9;
            shape.m_up = type.Get(TreeParam::WhorlTipUp) * 1.2;
            shape.m_wobble = type.Get(TreeParam::BranchWobble);
            shape.m_levels = static_cast<int>(std::round(type.Get(TreeParam::WhorlLevels)));
            shape.m_subPerMeter = type.Get(TreeParam::WhorlSubPerMeter);
            shape.m_subLength = type.Get(TreeParam::WhorlSubLength);
            shape.m_subAngle = type.Get(TreeParam::WhorlSubAngle) * kTreeDegree;
            const double jitter = type.Get(TreeParam::WhorlJitter) * kTreeDegree;
            for (std::size_t k = 0; k < whorls.size(); ++k) {
                const double y = whorls[k];
                const std::int32_t node = atWhorl[k];
                const double t = (y - crownBase) / std::max(1e-6, height - crownBase);
                const double tc = TreeClamp01(t);
                const bool isJuvenile = y < crownBase;
                int count = static_cast<int>(std::round(type.Get(TreeParam::WhorlCount)));
                const double rc = random.NextUnit();
                const double rs = random.NextUnit();
                if (rc < 0.3) {
                    count += rs < 0.5 ? -1 : 1;
                }
                count = std::max(1, count);
                const bool keepJuvenile = random.NextUnit() < type.Get(TreeParam::BranchJuvenile);
                const double rotation = static_cast<double>(k) * type.Get(TreeParam::WhorlTwist) * kTreeDegree + random.NextSigned() * jitter;
                for (int j = 0; j < count; ++j) {
                    const bool skip = random.NextUnit() < type.Get(TreeParam::WhorlSkip);
                    const double azimuth = rotation + j * kTreeTau / count + random.NextSigned() * jitter;
                    const double lengthRatio = 0.85 + 0.3 * random.NextUnit();
                    const double angleRandom = random.NextSigned();
                    if (skip || (isJuvenile && !keepJuvenile) || skeleton.GetCount() >= kTreeMaxNodes) {
                        continue;
                    }
                    // 若木の下枝は、生きている間の木の大きさに合わせて短くする（枯れる年齢を掛ける）
                    const double envelope = isJuvenile ? context.m_crownRadius * std::max(0.3, TreeCrownProfile(context.m_shape, 0.15)) *
                                                             TreeClamp(JuvenileDeath(y, crownBase), 0.25, 1.0)
                                                       : context.EnvelopeRadius(y, azimuth);
                    double length = envelope * lengthRatio;
                    if (length < step * 1.2) {
                        if (t > 0.85) {
                            length = step * 1.2;
                        }
                        else {
                            continue;
                        }
                    }
                    const double angle = (type.Get(TreeParam::WhorlAngle) * kTreeDegree +
                                             type.Get(TreeParam::WhorlDroop) * kTreeDegree * std::pow(1.0 - tc, 1.5) * (isJuvenile ? 0.5 : 1.0)) +
                                         angleRandom * jitter * 0.5;
                    const double elevation = 3.141592653589793 / 2.0 - angle;
                    const TreeVec direction{ std::cos(elevation) * std::cos(azimuth), std::sin(elevation), std::cos(elevation) * std::sin(azimuth) };
                    GrowBranch(skeleton, node, direction, length, step, random, shape, 0,
                        isJuvenile ? static_cast<std::uint8_t>(TreeNodeFlag::Juvenile) : static_cast<std::uint8_t>(0), isJuvenile ? y : -1.0);
                }
            }
        }

        /// @brief 子の一覧（親より後ろの番号なので、親の一覧に足した順）。
        [[nodiscard]] std::vector<std::vector<std::int32_t>> BuildChildren(const TreeSkeleton& skeleton) {
            std::vector<std::vector<std::int32_t>> children(static_cast<std::size_t>(skeleton.GetCount()));
            for (std::int32_t i = 1; i < skeleton.GetCount(); ++i) {
                children[static_cast<std::size_t>(skeleton.m_parent[i])].push_back(i);
            }
            return children;
        }

        /// @brief 太さ（管の決まり）。先は 1、分かれ目は r^n = Σ r_c^n（子は親より後ろの番号なので、後ろから回す）。若木の下枝は年齢 1 の親の和に入れない。
        [[nodiscard]] std::vector<double> PipeRadii(const TreeSkeleton& skeleton, const std::vector<std::vector<std::int32_t>>& children, double exponent) {
            const std::int32_t count = skeleton.GetCount();
            std::vector<double> radius(static_cast<std::size_t>(count), 0.0);
            for (std::int32_t i = count - 1; i >= 0; --i) {
                double sum = 0.0;
                bool hasAny = false;
                for (const std::int32_t c : children[static_cast<std::size_t>(i)]) {
                    if (!TreeCountsForParent(skeleton, i, c)) {
                        continue;
                    }
                    sum += std::pow(radius[static_cast<std::size_t>(c)], exponent);
                    hasAny = true;
                }
                radius[static_cast<std::size_t>(i)] = hasAny ? std::pow(sum, 1.0 / exponent) : 1.0;
            }
            return radius;
        }

        /// @brief 鎖（枝）: 分かれ目ごとに、いちばん長い道を続きにし、ほかの子から新しい鎖を始める（試作の buildChains）。
        [[nodiscard]] TreeStructure BuildChains(const TreeSkeleton& skeleton, const std::vector<std::vector<std::int32_t>>& children) {
            const std::int32_t count = skeleton.GetCount();
            const auto size = static_cast<std::size_t>(count);
            TreeStructure structure;
            structure.m_segment.assign(size, 0.0);
            for (std::int32_t i = 1; i < count; ++i) {
                const std::int32_t p = skeleton.m_parent[i];
                structure.m_segment[static_cast<std::size_t>(i)] = std::hypot(skeleton.m_x[i] - skeleton.m_x[p], skeleton.m_y[i] - skeleton.m_y[p], skeleton.m_z[i] - skeleton.m_z[p]);
            }
            structure.m_lengthToTip.assign(size, 0.0);
            structure.m_continue.assign(size, -1);
            for (std::int32_t i = count - 1; i >= 0; --i) {
                std::int32_t best = -1;
                double bestLength = -1.0;
                for (const std::int32_t c : children[static_cast<std::size_t>(i)]) {
                    if (!TreeCountsForParent(skeleton, i, c)) {
                        continue;
                    }
                    const double length = structure.m_segment[static_cast<std::size_t>(c)] + structure.m_lengthToTip[static_cast<std::size_t>(c)];
                    if (length > bestLength) {
                        bestLength = length;
                        best = c;
                    }
                }
                structure.m_lengthToTip[static_cast<std::size_t>(i)] = best >= 0 ? bestLength : 0.0;
                structure.m_continue[static_cast<std::size_t>(i)] = best;
            }
            structure.m_chainOf.assign(size, -1);
            structure.m_along.assign(size, 0.0);
            const auto make = [&](std::int32_t start, std::int32_t first, std::int32_t order, std::int32_t parentChain) {
                TreeChain chain;
                chain.m_id = static_cast<std::int32_t>(structure.m_chains.size());
                chain.m_start = start;
                chain.m_order = order;
                chain.m_parent = parentChain;
                chain.m_isJuvenile = skeleton.IsJuvenile(first);
                double s = 0.0;
                for (std::int32_t v = first; v >= 0; v = structure.m_continue[static_cast<std::size_t>(v)]) {
                    chain.m_nodes.push_back(v);
                    s += structure.m_segment[static_cast<std::size_t>(v)];
                    structure.m_along[static_cast<std::size_t>(v)] = s;
                    structure.m_chainOf[static_cast<std::size_t>(v)] = chain.m_id;
                }
                chain.m_length = s;
                structure.m_chains.push_back(std::move(chain));
            };
            for (const std::int32_t c : children[0]) {
                if (!skeleton.HasFlag(c, TreeNodeFlag::Root)) {
                    make(0, c, 0, -1);
                }
            }
            bool hasMadeRoots = false;
            for (std::size_t k = 0; k < structure.m_chains.size(); ++k) {
                // make が m_chains を伸ばすので、節の並びは写してから回す
                const std::vector<std::int32_t> nodes = structure.m_chains[k].m_nodes;
                const std::int32_t order = structure.m_chains[k].m_order;
                for (const std::int32_t v : nodes) {
                    for (const std::int32_t q : children[static_cast<std::size_t>(v)]) {
                        if (q != structure.m_continue[static_cast<std::size_t>(v)]) {
                            make(v, q, order + 1, static_cast<std::int32_t>(k));
                        }
                    }
                }
                if (k + 1 == structure.m_chains.size() && !hasMadeRoots) {
                    // 根（N5）: 幹と枝の鎖を全部作った後ろに、幹（鎖 0）から出た次数 1 の鎖として並べる（根元の広がりは掛けない。根の無い木では前と同じ並び）
                    hasMadeRoots = true;
                    for (const std::int32_t c : children[0]) {
                        if (skeleton.HasFlag(c, TreeNodeFlag::Root)) {
                            make(0, c, 1, 0);
                        }
                    }
                }
            }
            return structure;
        }

        /// @brief 折れ（枯れ木）: 太さを決めた後に折る（折れた所は太いまま）。切る節の印を返す（何も切らなければ空）。
        [[nodiscard]] std::vector<std::uint8_t> BreakTree(TreeSkeleton& skeleton, const std::vector<std::vector<std::int32_t>>& children, const TreeStructure& structure,
            const std::vector<double>& radius, const TreeType& type, std::uint32_t seed) {
            ProceduralRandom random = MakeRandom(seed, TreeStream::Break);
            std::vector<std::uint8_t> removed(static_cast<std::size_t>(skeleton.GetCount()), 0);
            bool hasAny = false;
            const auto cutFrom = [&](std::int32_t v) {
                std::vector<std::int32_t> stack{ v };
                while (!stack.empty()) {
                    const std::int32_t q = stack.back();
                    stack.pop_back();
                    if (removed[static_cast<std::size_t>(q)]) {
                        continue;
                    }
                    removed[static_cast<std::size_t>(q)] = 1;
                    for (const std::int32_t c : children[static_cast<std::size_t>(q)]) {
                        stack.push_back(c);
                    }
                }
                hasAny = true;
            };
            const double topBreak = type.Get(TreeParam::BranchTopBreak);
            if (topBreak > 0.0 && !structure.m_chains.empty()) {
                const TreeChain& trunk = structure.m_chains[0];
                const double topY = skeleton.m_y[trunk.m_nodes.back()];
                const double cutY = topY * (1.0 - topBreak);
                for (std::size_t k = 1; k < trunk.m_nodes.size(); ++k) {
                    const std::int32_t v = trunk.m_nodes[k];
                    if (skeleton.m_y[v] > cutY) {
                        cutFrom(v);
                        skeleton.AddFlag(trunk.m_nodes[k - 1], TreeNodeFlag::Broken);
                        break;
                    }
                }
            }
            const double breakage = type.Get(TreeParam::BranchBreakage);
            const double trunkRadius = type.Get(TreeParam::TrunkRadius);
            if (breakage > 0.0) {
                for (const TreeChain& chain : structure.m_chains) {
                    if (chain.m_order == 0) {
                        continue;
                    }
                    const double u = random.NextUnit();
                    const double f = random.NextRange(0.25, 0.75);
                    const std::int32_t first = chain.m_nodes.front();
                    if (u >= breakage || removed[static_cast<std::size_t>(first)] || radius[static_cast<std::size_t>(first)] < trunkRadius * 0.04) {
                        continue;
                    }
                    const double cutAlong = f * chain.m_length;
                    for (std::size_t k = 1; k < chain.m_nodes.size(); ++k) {
                        const std::int32_t v = chain.m_nodes[k];
                        if (structure.m_along[static_cast<std::size_t>(v)] > cutAlong) {
                            if (!removed[static_cast<std::size_t>(v)]) {
                                cutFrom(v);
                                skeleton.AddFlag(chain.m_nodes[k - 1], TreeNodeFlag::Broken);
                            }
                            break;
                        }
                    }
                }
            }
            return hasAny ? removed : std::vector<std::uint8_t>{};
        }

        /// @brief 切った節を除いて、番号を詰め直す（太さも一緒に）。
        void Compact(TreeSkeleton& skeleton, std::vector<double>& radius, const std::vector<std::uint8_t>& removed) {
            std::vector<std::int32_t> map(static_cast<std::size_t>(skeleton.GetCount()), -1);
            TreeSkeleton compacted;
            std::vector<double> compactedRadius;
            for (std::int32_t i = 0; i < skeleton.GetCount(); ++i) {
                if (removed[static_cast<std::size_t>(i)]) {
                    continue;
                }
                const std::int32_t p = skeleton.m_parent[i];
                map[static_cast<std::size_t>(i)] = compacted.Add(skeleton.m_x[i], skeleton.m_y[i], skeleton.m_z[i], p >= 0 ? map[static_cast<std::size_t>(p)] : -1,
                    skeleton.m_flag[i], skeleton.GetDirection(i), skeleton.m_juvenileHeight[i]);
                compactedRadius.push_back(radius[static_cast<std::size_t>(i)]);
            }
            skeleton = std::move(compacted);
            radius = std::move(compactedRadius);
        }

        /// @brief 育ち: 節ごとの「生まれる年齢」（試作の buildTimeline）。鎖は付け根の節が生まれた年齢 Ts から、伸び終わる年齢 Tc まで、長さに比例して伸びる。
        [[nodiscard]] TreeTimeline BuildTimeline(const TreeSkeleton& skeleton, TreeStructure& structure, const TreeContext& context) {
            const auto size = static_cast<std::size_t>(skeleton.GetCount());
            TreeTimeline timeline;
            timeline.m_time.assign(size, 0.0);
            timeline.m_start.assign(size, 0.0);
            timeline.m_end.assign(size, 0.0);
            timeline.m_death.assign(size, kTreeNever);
            for (std::int32_t i = 0; i < skeleton.GetCount(); ++i) {
                if (skeleton.IsJuvenile(i)) {
                    timeline.m_death[static_cast<std::size_t>(i)] = JuvenileDeath(skeleton.m_juvenileHeight[i], context.m_crownBase);
                }
            }
            for (TreeChain& chain : structure.m_chains) { // 親の鎖は子の鎖より前に並ぶ
                const double ts = timeline.m_time[static_cast<std::size_t>(chain.m_start)];
                double tc = 1.0;
                if (chain.m_isJuvenile) {
                    tc = ts + std::max(0.01, (timeline.m_death[static_cast<std::size_t>(chain.m_nodes.front())] - ts) * 0.6);
                }
                chain.m_ts = ts;
                chain.m_tc = tc;
                for (const std::int32_t v : chain.m_nodes) {
                    const auto index = static_cast<std::size_t>(v);
                    timeline.m_time[index] = std::min(tc, ts + (tc - ts) * structure.m_along[index] / std::max(1e-9, chain.m_length));
                    timeline.m_start[index] = timeline.m_time[static_cast<std::size_t>(skeleton.m_parent[v])];
                    timeline.m_end[index] = timeline.m_time[index];
                }
            }
            return timeline;
        }

        /// @brief 葉の枯れる年齢: 鎖の伸びる先が、葉の節を「葉の付く長さ」だけ過ぎたとき（試作の zoneDeath）。
        [[nodiscard]] double ZoneDeath(const TreeChain& chain, double along, double zone) {
            if (along + zone >= chain.m_length) {
                return kTreeNever;
            }
            const double death = chain.m_ts + (chain.m_tc - chain.m_ts) * (along + zone) / chain.m_length;
            return (!chain.m_isJuvenile && death > kTreeLatestDeath) ? kTreeNever : death;
        }

        /// @brief 風の欄: 枝の揺れの重み（付け根 0 → 先へ大きく。子の枝は親の重みに足す）と位相（試作の buildWind）。
        [[nodiscard]] TreeWind BuildWind(const TreeSkeleton& skeleton, TreeStructure& structure, std::uint32_t seed) {
            ProceduralRandom random = MakeRandom(seed, TreeStream::Wind);
            const auto size = static_cast<std::size_t>(skeleton.GetCount());
            TreeWind wind;
            wind.m_branchWeight.assign(size, 0.0);
            wind.m_phase.assign(size, 0.0);
            for (TreeChain& chain : structure.m_chains) {
                if (chain.m_order == 0 || skeleton.HasFlag(chain.m_nodes.front(), TreeNodeFlag::Root)) { // 幹と根（N5）は揺らさない
                    chain.m_phase = 0.0;
                    continue;
                }
                if (chain.m_order == 1) {
                    chain.m_phase = random.NextUnit();
                }
                else {
                    const double jitter = random.NextSigned();
                    chain.m_phase = TreeFract(structure.m_chains[static_cast<std::size_t>(chain.m_parent)].m_phase + jitter * 0.08);
                }
                const double flex = chain.m_order == 1 ? 1.0 : (chain.m_order == 2 ? 0.75 : 0.55);
                const double w0 = wind.m_branchWeight[static_cast<std::size_t>(chain.m_start)];
                const double length = std::max(chain.m_length, 0.3);
                const double scale = std::min(1.0, chain.m_length / 2.5);
                for (const std::int32_t v : chain.m_nodes) {
                    const auto index = static_cast<std::size_t>(v);
                    wind.m_branchWeight[index] = std::min(2.5, w0 + flex * scale * std::pow(structure.m_along[index] / length, 1.5));
                    wind.m_phase[index] = chain.m_phase;
                }
            }
            return wind;
        }

        /// @brief 葉と花の板を置く（試作の placeCards）。
        [[nodiscard]] std::vector<TreeCard> PlaceCards(const TreeBuildState& state, bool isFlower) {
            const TreeType& type = state.m_type;
            const TreeSkeleton& skeleton = state.m_skeleton;
            const TreeStructure& structure = state.m_structure;
            const TreeContext& context = state.m_context;
            std::vector<TreeCard> cards;
            const double perNode = isFlower ? type.Get(TreeParam::FlowerDensity) : type.Get(TreeParam::LeafPerNode);
            const double tipCount = isFlower ? std::min(1.0, perNode) : type.Get(TreeParam::LeafTipCluster);
            if (!isFlower && type.GetLeafType() == TreeLeafType::None) {
                return cards;
            }
            if (perNode <= 0.0 && tipCount <= 0.0) {
                return cards;
            }
            ProceduralRandom random = MakeRandom(state.m_seed, isFlower ? TreeStream::Flower : TreeStream::Leaf);
            const double size = isFlower ? type.Get(TreeParam::FlowerSize) : type.Get(TreeParam::LeafSize);
            const double zone = type.Get(TreeParam::LeafZone);
            const double spread = type.Get(TreeParam::LeafSpread) * (isFlower ? 0.6 : 1.0);
            const double upFacing = type.Get(TreeParam::LeafUpFacing);
            const bool isNeedle = !isFlower && type.GetLeafType() == TreeLeafType::Needle;
            const double midY = (context.m_crownBase + context.m_height) * 0.5;
            const double halfHeight = std::max(0.5, (context.m_height - context.m_crownBase) * 0.5);
            for (std::int32_t v = 1; v < skeleton.GetCount(); ++v) {
                if (skeleton.HasFlag(v, TreeNodeFlag::Broken) || skeleton.HasFlag(v, TreeNodeFlag::Root)) { // 根（N5）には付けない
                    continue;
                }
                const auto index = static_cast<std::size_t>(v);
                const TreeChain& chain = structure.m_chains[static_cast<std::size_t>(structure.m_chainOf[index])];
                const bool isTip = structure.m_continue[index] < 0;
                const double want = perNode + (isTip ? tipCount : 0.0);
                const double whole = std::floor(want);
                const int count = static_cast<int>(whole) + (random.NextUnit() < want - whole ? 1 : 0);
                if (count == 0) {
                    continue;
                }
                const double death = std::min(state.m_timeline.m_death[index], ZoneDeath(chain, structure.m_along[index], zone));
                if (death <= state.m_timeline.m_end[index] + 0.005) {
                    continue;
                }
                const TreeVec position = skeleton.GetPosition(v);
                const TreeVec tangent = skeleton.GetDirection(v);
                const std::array<double, 2> axis = context.Axis(std::min(position.y, context.m_height));
                const TreeVec outward = TreeNormalize(position.x - axis[0], (position.y - midY) / halfHeight * 0.6 * std::max(1.0, context.m_crownRadius), position.z - axis[1]);
                for (int k = 0; k < count; ++k) {
                    TreeCard card;
                    card.m_node = v;
                    card.m_random = random.NextUnit();
                    card.m_random2 = random.NextUnit();
                    card.m_colorValue = random.NextSigned();
                    const double cardSize = size * (0.75 + 0.5 * random.NextUnit());
                    const TreeVec offset = RandomInBall(random);
                    const TreeVec randomUnit = RandomUnit(random);
                    const TreeVec normal = TreeNormalize(outward.x * (1.0 - upFacing) + randomUnit.x * 0.45, outward.y * (1.0 - upFacing) + upFacing + randomUnit.y * 0.45,
                        outward.z * (1.0 - upFacing) + randomUnit.z * 0.45);
                    TreeVec up = tangent - normal * tangent.Dot(normal);
                    if (std::hypot(up.x, up.y, up.z) < 0.25) {
                        up = TreeVec{ -normal.y * normal.x, 1.0 - normal.y * normal.y, -normal.y * normal.z };
                    }
                    up = TreeNormalize(up);
                    const TreeVec right = TreeNormalize(up.Cross(normal));
                    card.m_width = isNeedle ? cardSize * 0.5 : cardSize;
                    card.m_height = cardSize;
                    const double push = isFlower ? 0.15 : 0.38;
                    card.m_center = position + offset * spread + up * (card.m_height * push);
                    card.m_normal = normal;
                    card.m_up = up;
                    card.m_right = right;
                    card.m_death = death;
                    cards.push_back(card);
                }
            }
            return cards;
        }
        /// @brief 根（N5）: 幹の根元から地面を這う太い根を、骨組みの終わりに足す（太さを決めて折った後に足すので、幹と枝の太さと形は変わらない）。
        ///        1 本ずつ、等しい間の向き（広がりのばらつきでずらす）へ、うねりながら伸び、先へ細くなって地面へ潜る。途中で 1 段だけ枝分かれする。
        ///        節の高さは地面の高さ（m_groundHeight。空なら 0）から、根の太さと沈みで決める。乱数は根だけの列。本数 0 なら何も足さず false。
        [[nodiscard]] bool AddRoots(TreeBuildState& state) {
            const TreeType& type = state.m_type;
            const int count = static_cast<int>(std::lround(type.Get(TreeParam::RootCount)));
            if (count <= 0) {
                return false;
            }
            ProceduralRandom random = MakeRandom(state.m_seed, TreeStream::Root);
            TreeSkeleton& skeleton = state.m_skeleton;
            const double trunkRadius = type.Get(TreeParam::TrunkRadius);
            const double sink = type.Get(TreeParam::RootSink);
            const double wander = type.Get(TreeParam::RootWander);
            const int forks = static_cast<int>(std::lround(type.Get(TreeParam::RootForks)));
            const double minRadius = std::max(0.004, state.m_tipRadius);
            const auto groundAt = [&state](double x, double z) { return state.m_groundHeight ? state.m_groundHeight(x, z) : 0.0; };
            constexpr std::uint8_t kRootFlag = static_cast<std::uint8_t>(TreeNodeFlag::Root);
            // 1 本を伸ばす（from は付け根の節、(x, z) は付け根の位置、heading は横の向き（ラジアン）、rise は幹の際で地面から持ち上げる高さ）
            const auto grow = [&](const auto& self, std::int32_t from, double x, double z, double heading, double baseRadius, double length, int forkCount,
                                  double rise) -> void {
                const int segments = std::clamp(static_cast<int>(std::ceil(length / std::max(0.05, baseRadius * 1.2))), 4, 24);
                const double step = length / segments;
                const double wavePhase = random.NextUnit() * kTreeTau;
                const double waveCount = 0.6 + 0.9 * random.NextUnit();
                std::vector<double> forkAt;
                for (int f = 0; f < forkCount; ++f) {
                    forkAt.push_back(random.NextRange(0.25, 0.7));
                }
                std::sort(forkAt.begin(), forkAt.end());
                std::size_t nextFork = 0;
                std::int32_t parent = from;
                for (int s = 1; s <= segments; ++s) {
                    if (skeleton.GetCount() >= kTreeMaxNodes) {
                        return;
                    }
                    const double t = static_cast<double>(s) / segments;
                    heading += wander * 4.0 / segments * (0.35 * std::cos(kTreeTau * waveCount * t + wavePhase) + 0.25 * random.NextSigned());
                    x += std::cos(heading) * step;
                    z += std::sin(heading) * step;
                    const double radius = std::max(minRadius, baseRadius * std::pow(1.0 - 0.85 * t, 1.3));
                    double y = groundAt(x, z) + radius * (1.0 - 2.0 * sink) + rise * std::pow(1.0 - t, 3.0);
                    if (t > 0.8) {
                        y -= (t - 0.8) / 0.2 * radius * 3.0; // 先は地面へ潜る
                    }
                    parent = skeleton.Add(x, y, z, parent, kRootFlag);
                    state.m_radius.push_back(radius);
                    while (nextFork < forkAt.size() && forkAt[nextFork] <= t) {
                        // 枝分かれ（1 段だけ。細く短く、横へ開く）
                        ++nextFork;
                        const double side = random.NextUnit() < 0.5 ? -1.0 : 1.0;
                        const double angle = side * random.NextRange(0.4, 0.9);
                        self(self, parent, x, z, heading + angle, radius * 0.65, length * (1.0 - t) * random.NextRange(0.55, 0.85), 0, 0.0);
                    }
                }
            };
            const double phase = random.NextUnit() * kTreeTau;
            const double spread = type.Get(TreeParam::RootSpread);
            for (int r = 0; r < count; ++r) {
                const double heading = phase + kTreeTau * (static_cast<double>(r) + 0.5 * spread * random.NextSigned()) / count;
                const double baseRadius = std::clamp(type.Get(TreeParam::RootThickness) * trunkRadius * (0.65 + 0.7 * random.NextUnit()), minRadius, trunkRadius);
                const double length = type.Get(TreeParam::RootLength) * trunkRadius * (0.7 + 0.6 * random.NextUnit());
                // 幹の中（半径の半分）から出す（付け根の輪は幹の筒に隠れる）
                grow(grow, 0, std::cos(heading) * trunkRadius * 0.5, std::sin(heading) * trunkRadius * 0.5, heading, baseRadius, length, forks, trunkRadius * 0.6);
            }
            return true;
        }
    } // namespace

    TreeVec TreeRotateAround(const TreeVec& v, const TreeVec& axis, double angle) {
        const double c = std::cos(angle);
        const double s = std::sin(angle);
        const double d = axis.Dot(v);
        const double cx = axis.y * v.z - axis.z * v.y;
        const double cy = axis.z * v.x - axis.x * v.z;
        const double cz = axis.x * v.y - axis.y * v.x;
        return { v.x * c + cx * s + axis.x * d * (1.0 - c), v.y * c + cy * s + axis.y * d * (1.0 - c), v.z * c + cz * s + axis.z * d * (1.0 - c) };
    }

    double TreeCrownProfile(TreeCrownShape shape, double t) {
        t = TreeClamp01(t);
        switch (shape) {
        case TreeCrownShape::Sphere: {
            const double u = 2.0 * t - 1.0;
            return std::sqrt(std::max(0.0, 1.0 - u * u));
        }
        case TreeCrownShape::Cone:
            return std::min(1.0, (1.0 - t) * 1.05) * std::min(1.0, 0.55 + 3.0 * t);
        case TreeCrownShape::Vase: {
            constexpr double kTurn = 0.72;
            if (t < kTurn) {
                return 0.18 + 0.82 * std::pow(t / kTurn, 0.75);
            }
            const double u = (t - kTurn) / (1.0 - kTurn);
            return std::sqrt(std::max(0.0, 1.0 - u * u));
        }
        case TreeCrownShape::Flat: {
            const double u = std::fabs(2.0 * t - 1.0);
            return std::pow(std::max(0.0, 1.0 - u * u * u), 1.0 / 3.0);
        }
        case TreeCrownShape::Ellipsoid:
            break;
        }
        const double u = 2.0 * std::pow(t, 0.8) - 1.0; // 卵形
        return std::sqrt(std::max(0.0, 1.0 - u * u));
    }

    TreeContext::TreeContext(const TreeType& type, std::uint32_t seed)
        : m_type(type), m_seed(seed), m_height(type.Get(TreeParam::TrunkHeight)), m_crownBase(type.Get(TreeParam::TrunkHeight) * type.Get(TreeParam::CrownBase)),
          m_crownRadius(type.Get(TreeParam::CrownRadius)), m_shape(type.GetCrownShape()), m_lumpAmount(type.Get(TreeParam::CrownLumps)) {
        // 幹の芯（試作の makeAxis。列 Trunk）
        ProceduralRandom trunkRandom = MakeRandom(seed, TreeStream::Trunk);
        const double leanAzimuth = trunkRandom.NextUnit() * kTreeTau;
        const double lean = type.Get(TreeParam::TrunkLean) * kTreeDegree * (0.75 + 0.5 * trunkRandom.NextUnit());
        m_bend = type.Get(TreeParam::TrunkBend);
        m_bendWaves = type.Get(TreeParam::TrunkBendWaves);
        m_phase1 = trunkRandom.NextUnit() * kTreeTau;
        m_phase2 = trunkRandom.NextUnit() * kTreeTau;
        m_axisDirectionX = std::cos(leanAzimuth);
        m_axisDirectionZ = std::sin(leanAzimuth);
        m_tanLean = std::tan(lean);
        // 冠の凸凹（試作の makeLumps。列 Lumps）
        ProceduralRandom lumpRandom = MakeRandom(seed, TreeStream::Lumps);
        for (std::size_t k = 0; k < m_lumpWaves.size(); ++k) {
            LumpWave& wave = m_lumpWaves[k];
            wave.m_m = 1.0 + static_cast<double>(k) + lumpRandom.NextInt(2);
            wave.m_n = lumpRandom.NextRange(0.5, 2.5);
            wave.m_p = lumpRandom.NextUnit() * kTreeTau;
            wave.m_q = lumpRandom.NextUnit() * kTreeTau;
            wave.m_a = 1.0 / (1.0 + static_cast<double>(k) * 0.6);
            m_lumpSum += wave.m_a;
        }
    }

    std::array<double, 2> TreeContext::Axis(double y) const {
        const double u = y / m_height;
        const double ramp = std::min(1.0, u * 4.0);
        const double s1 = m_bend * (std::sin(kTreeTau * m_bendWaves * u + m_phase1) - std::sin(m_phase1)) * ramp;
        const double s2 = m_bend * 0.6 * (std::sin(kTreeTau * m_bendWaves * 0.7 * u + m_phase2) - std::sin(m_phase2)) * ramp;
        const double a = m_tanLean * y + s1;
        return { m_axisDirectionX * a - m_axisDirectionZ * s2, m_axisDirectionZ * a + m_axisDirectionX * s2 };
    }

    double TreeContext::Lumps(double az, double t) const {
        double value = 0.0;
        for (const LumpWave& wave : m_lumpWaves) {
            value += wave.m_a * std::sin(wave.m_m * az + wave.m_p) * std::cos(wave.m_n * 3.141592653589793 * t + wave.m_q);
        }
        return value / m_lumpSum * 1.6;
    }

    double TreeContext::EnvelopeRadius(double y, double az) const {
        const double t = (y - m_crownBase) / std::max(1e-6, m_height - m_crownBase);
        if (t < 0.0 || t > 1.0) {
            return 0.0;
        }
        return m_crownRadius * TreeCrownProfile(m_shape, t) * std::max(0.2, 1.0 + m_lumpAmount * Lumps(az, t));
    }

    double TreeContext::ShadeAt(double x, double y, double z) const {
        const std::array<double, 2> axis = Axis(TreeClamp(y, 0.0, m_height));
        const double dx = x - axis[0];
        const double dz = z - axis[1];
        const double d = std::sqrt(dx * dx + dz * dz);
        const double t = (y - m_crownBase) / std::max(1e-6, m_height - m_crownBase);
        if (t < 0.0) {
            return TreeClamp(0.66 + 0.26 * std::min(1.0, d / std::max(0.3, m_crownRadius)), 0.0, 1.0);
        }
        const double envelope = std::max(0.15 * m_crownRadius, TreeCrownProfile(m_shape, std::min(t, 1.0)) * m_crownRadius);
        const double inner = TreeClamp01(1.0 - d / envelope);
        return TreeClamp01(1.0 - 0.5 * std::pow(inner, 1.2) * (0.6 + 0.4 * (1.0 - TreeClamp01(t))));
    }

    std::int32_t TreeSkeleton::Add(double x, double y, double z, std::int32_t parent, std::uint8_t flag) {
        TreeVec direction{ 0.0, 1.0, 0.0 };
        if (parent >= 0) {
            direction = TreeNormalize(x - m_x[parent], y - m_y[parent], z - m_z[parent]);
        }
        return Add(x, y, z, parent, flag, direction, -1.0);
    }

    std::int32_t TreeSkeleton::Add(double x, double y, double z, std::int32_t parent, std::uint8_t flag, const TreeVec& direction, double juvenileHeight) {
        const auto index = static_cast<std::int32_t>(m_x.size());
        m_x.push_back(x);
        m_y.push_back(y);
        m_z.push_back(z);
        m_dx.push_back(direction.x);
        m_dy.push_back(direction.y);
        m_dz.push_back(direction.z);
        m_parent.push_back(parent);
        m_flag.push_back(flag);
        m_juvenileHeight.push_back(juvenileHeight);
        m_childCount.push_back(0);
        if (parent >= 0) {
            ++m_childCount[static_cast<std::size_t>(parent)];
        }
        return index;
    }

    void BuildTreeStructure(TreeBuildState& state) {
        const TreeType& type = state.m_type;
        if (type.GetMethod() == TreeMethod::Whorl) {
            BuildWhorl(state.m_skeleton, type, state.m_context, state.m_seed);
        }
        else {
            BuildColonize(state.m_skeleton, type, state.m_context, state.m_seed);
        }
        state.m_children = BuildChildren(state.m_skeleton);
        // 太さ: 管の決まりで決め、幹の根元（若木でない根の子のいちばん太い物）が型の根元の太さになるように拡大縮小する。先は 1 × 倍率
        state.m_radius = PipeRadii(state.m_skeleton, state.m_children, type.Get(TreeParam::ThickPipeExponent));
        double reference = 0.0;
        for (const std::int32_t c : state.m_children[0]) {
            if (!state.m_skeleton.IsJuvenile(c)) {
                reference = std::max(reference, state.m_radius[static_cast<std::size_t>(c)]);
            }
        }
        const double scale = type.Get(TreeParam::TrunkRadius) / std::max(1e-12, reference);
        for (double& radius : state.m_radius) {
            radius *= scale;
        }
        state.m_tipRadius = scale;
        state.m_structure = BuildChains(state.m_skeleton, state.m_children);
        if (type.Get(TreeParam::BranchTopBreak) > 0.0 || type.Get(TreeParam::BranchBreakage) > 0.0) {
            const std::vector<std::uint8_t> removed = BreakTree(state.m_skeleton, state.m_children, state.m_structure, state.m_radius, type, state.m_seed);
            if (!removed.empty()) {
                for (const std::uint8_t mark : removed) {
                    state.m_removedNodeCount += mark;
                }
                Compact(state.m_skeleton, state.m_radius, removed);
                state.m_children = BuildChildren(state.m_skeleton);
                state.m_structure = BuildChains(state.m_skeleton, state.m_children);
            }
        }
        // 根（N5）: 太さと折れの後に、骨組みの終わりへ足す（幹と枝の節・太さ・鎖は変わらない）。足したら、子と鎖を作り直す
        if (AddRoots(state)) {
            state.m_children = BuildChildren(state.m_skeleton);
            state.m_structure = BuildChains(state.m_skeleton, state.m_children);
        }
        state.m_timeline = BuildTimeline(state.m_skeleton, state.m_structure, state.m_context);
        state.m_wind = BuildWind(state.m_skeleton, state.m_structure, state.m_seed);
        state.m_leaves = PlaceCards(state, false);
        state.m_flowers = PlaceCards(state, true);
    }
} // namespace Engine
