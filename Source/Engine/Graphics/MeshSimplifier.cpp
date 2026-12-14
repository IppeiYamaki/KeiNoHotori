#include "Engine/Graphics/MeshSimplifier.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <limits>
#include <tuple>

namespace Engine {
    namespace {
        /// @brief 「無い」を表す番号。
        constexpr std::uint32_t kNone = 0xFFFFFFFFu;

        /// @brief 穴の縁の辺に足す、辺に沿った面の重み（辺の長さの 2 乗に掛ける。縁が内へ縮むのを強く止める）。
        constexpr double kBorderWeight = 10.0;

        /// @brief 継ぎ目の辺に足す、辺に沿った面の重み（継ぎ目の線が横へずれるのを止める）。
        constexpr double kSeamWeight = 1.0;

        /// @brief 縮めた後の面の大きさが、前の大きさのこの割合以下なら、つぶれたとみなして縮めない。
        constexpr double kMinAreaRatio = 1.0e-6;

        /// @brief 1 つの位置の組の頂点（ウェッジ）の数の上限（縮めの見積もりで写す組の数。超える組は動かさない）。
        constexpr std::size_t kMaxWedges = 16;

        /// @brief 縮めた先に UV の島の頂点を足す代わりに、島の違う先の頂点を使い回してよい UV のずれの差（UV の単位の 2 乗の平均。RMS で 1/10000。
        ///        値がほぼ同じ頂点（丸めの差）のため。同じ島の頂点は、島の番号で見分けて、値によらず使い回す）。
        constexpr double kReuseUvTolerance = 1.0e-8;

        /// @brief 縮めた先の頂点を、写す元の u の頂点と「同じ側」と見る法線の角度の余弦（60°。薄い板の表と裏や、はっきりした角の別の面の頂点へは
        ///        写さない）。
        constexpr double kSameSideCos = 0.5;

        /// @brief 2 つの頂点の法線を「同じ滑らかな面」と見る余弦（約 1°。同じ位置の頂点が UV だけ違う継ぎ目は、法線がほぼ同じ）。
        constexpr double kSmoothNormalCos = 0.9998;

        /// @brief 継ぎ目と縁の辺の、UV の上の島の縁の線から外れる距離の 2 乗に掛ける重み（辺の長さの 2 乗に掛ける。三角形の面積の重みと同じ単位）。
        constexpr double kBoundaryUvWeight = 1.0;

        /// @brief 足す頂点の UV が、島の範囲から出たと見ない、丸めの幅（UV の単位。2048 の絵の 1/500 画素）。
        constexpr double kUvStarTolerance = 1.0e-6;

        /// @brief UV の上の三角形 (a, b, c) の符号付きの面積の 2 倍（向きで符号が変わる）。
        [[nodiscard]] double GetSignedUvArea2(const std::array<double, 2>& a, const std::array<double, 2>& b, const std::array<double, 2>& c) {
            return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
        }

        /// @brief UV の点 p に一番近い、線分 ab の上の点。
        [[nodiscard]] std::array<double, 2> FindNearestUvSegmentPoint(const std::array<double, 2>& p, const std::array<double, 2>& a, const std::array<double, 2>& b) {
            const double abU = b[0] - a[0];
            const double abV = b[1] - a[1];
            const double lengthSquared = abU * abU + abV * abV;
            const double s = lengthSquared > 0.0 ? std::clamp(((p[0] - a[0]) * abU + (p[1] - a[1]) * abV) / lengthSquared, 0.0, 1.0) : 0.0;
            return { a[0] + s * abU, a[1] + s * abV };
        }

        /// @brief UV の 2 点の距離。
        [[nodiscard]] double GetUvDistance(const std::array<double, 2>& a, const std::array<double, 2>& b) {
            const double du = a[0] - b[0];
            const double dv = a[1] - b[1];
            return std::sqrt(du * du + dv * dv);
        }

        /// @brief UV の点 p に一番近い、三角形 (a, b, c) の上の点（三角形の中か縁の上なら p。向きによらない。つぶれた三角形は縁の線分の上の点）。
        [[nodiscard]] std::array<double, 2> FindNearestUvTrianglePoint(const std::array<double, 2>& p, const std::array<double, 2>& a, const std::array<double, 2>& b,
            const std::array<double, 2>& c) {
            const double area = GetSignedUvArea2(a, b, c);
            if (area != 0.0) {
                const double wa = GetSignedUvArea2(p, b, c) / area;
                const double wb = GetSignedUvArea2(a, p, c) / area;
                const double wc = GetSignedUvArea2(a, b, p) / area;
                if (wa >= 0.0 && wb >= 0.0 && wc >= 0.0) {
                    return p;
                }
            }
            std::array<double, 2> nearest = FindNearestUvSegmentPoint(p, a, b);
            for (const std::array<double, 2>& candidate : { FindNearestUvSegmentPoint(p, b, c), FindNearestUvSegmentPoint(p, c, a) }) {
                if (GetUvDistance(p, candidate) < GetUvDistance(p, nearest)) {
                    nearest = candidate;
                }
            }
            return nearest;
        }

        /// @brief UV の島の、u のまわりの範囲の一番近い点と距離（Simplifier::FindNearestUvStarPoint）。
        struct UvStarPoint final {
            std::array<double, 2> m_point{}; ///< 一番近い点（範囲の中なら、元の点）
            double m_distance = 0.0;         ///< 元の点からの距離（範囲の中なら 0。範囲が無ければ +inf）
        };

        /// @brief 位置（倍精度。境界の箱の対角線で割った空間）。
        struct Position final {
            double x = 0.0;
            double y = 0.0;
            double z = 0.0;
        };

        [[nodiscard]] Position Subtract(const Position& lhs, const Position& rhs) { return { lhs.x - rhs.x, lhs.y - rhs.y, lhs.z - rhs.z }; }
        [[nodiscard]] Position Cross(const Position& lhs, const Position& rhs) {
            return { lhs.y * rhs.z - lhs.z * rhs.y, lhs.z * rhs.x - lhs.x * rhs.z, lhs.x * rhs.y - lhs.y * rhs.x };
        }
        [[nodiscard]] double Dot(const Position& lhs, const Position& rhs) { return lhs.x * rhs.x + lhs.y * rhs.y + lhs.z * rhs.z; }

        /// @brief 二次誤差（点から面への距離の 2 乗の、重み付きの和。対称な 4×4 の 10 個の値と、重みの和）。
        struct Quadric final {
            double m_a2 = 0.0;
            double m_ab = 0.0;
            double m_ac = 0.0;
            double m_ad = 0.0;
            double m_b2 = 0.0;
            double m_bc = 0.0;
            double m_bd = 0.0;
            double m_c2 = 0.0;
            double m_cd = 0.0;
            double m_d2 = 0.0;
            double m_weight = 0.0;

            /// @brief 面 a·x + b·y + c·z + d = 0（(a, b, c) は長さ 1）を、重み weight で足す。
            void AddPlane(const Position& normal, double d, double weight) {
                m_a2 += weight * normal.x * normal.x;
                m_ab += weight * normal.x * normal.y;
                m_ac += weight * normal.x * normal.z;
                m_ad += weight * normal.x * d;
                m_b2 += weight * normal.y * normal.y;
                m_bc += weight * normal.y * normal.z;
                m_bd += weight * normal.y * d;
                m_c2 += weight * normal.z * normal.z;
                m_cd += weight * normal.z * d;
                m_d2 += weight * d * d;
                m_weight += weight;
            }

            void Add(const Quadric& other) {
                m_a2 += other.m_a2;
                m_ab += other.m_ab;
                m_ac += other.m_ac;
                m_ad += other.m_ad;
                m_b2 += other.m_b2;
                m_bc += other.m_bc;
                m_bd += other.m_bd;
                m_c2 += other.m_c2;
                m_cd += other.m_cd;
                m_d2 += other.m_d2;
                m_weight += other.m_weight;
            }

            /// @brief 点 p での値（重みの和で割った、面への距離の 2 乗の平均。0 以上）。
            [[nodiscard]] double EvaluateMean(const Position& p) const {
                const double value = p.x * p.x * m_a2 + 2.0 * p.x * p.y * m_ab + 2.0 * p.x * p.z * m_ac + 2.0 * p.x * m_ad + p.y * p.y * m_b2 + 2.0 * p.y * p.z * m_bc +
                    2.0 * p.y * m_bd + p.z * p.z * m_c2 + 2.0 * p.z * m_cd + m_d2;
                return m_weight > 0.0 ? std::max(value, 0.0) / m_weight : 0.0;
            }
        };

        /// @brief UV のずれの二次誤差（頂点（ウェッジ）ごと。DOD-2a の（イ））。三角形ごとに、面の上の位置から UV を決める一次の式 g · p + d（u と v の
        ///        2 つ）を作り、点 p で UV a を使うときの (a − g · p − d)² を、面積の重みで足した物。一次の式は、三角形の 3 つの角の UV を通り、
        ///        面に垂直な向きには変わらない（傾き g は面の中）。
        struct UvQuadric final {
            /// @brief u か v の 1 つ分（Σ w g gᵀ の 6 個、Σ w g d の 3 個、Σ w d²、Σ w g の 3 個、Σ w d）。
            struct Channel final {
                double m_xx = 0.0;
                double m_xy = 0.0;
                double m_xz = 0.0;
                double m_yy = 0.0;
                double m_yz = 0.0;
                double m_zz = 0.0;
                double m_bx = 0.0;
                double m_by = 0.0;
                double m_bz = 0.0;
                double m_c = 0.0;
                double m_gx = 0.0;
                double m_gy = 0.0;
                double m_gz = 0.0;
                double m_d = 0.0;

                void AddLinear(const Position& g, double d, double weight) {
                    m_xx += weight * g.x * g.x;
                    m_xy += weight * g.x * g.y;
                    m_xz += weight * g.x * g.z;
                    m_yy += weight * g.y * g.y;
                    m_yz += weight * g.y * g.z;
                    m_zz += weight * g.z * g.z;
                    m_bx += weight * g.x * d;
                    m_by += weight * g.y * d;
                    m_bz += weight * g.z * d;
                    m_c += weight * d * d;
                    m_gx += weight * g.x;
                    m_gy += weight * g.y;
                    m_gz += weight * g.z;
                    m_d += weight * d;
                }

                void Add(const Channel& other) {
                    m_xx += other.m_xx;
                    m_xy += other.m_xy;
                    m_xz += other.m_xz;
                    m_yy += other.m_yy;
                    m_yz += other.m_yz;
                    m_zz += other.m_zz;
                    m_bx += other.m_bx;
                    m_by += other.m_by;
                    m_bz += other.m_bz;
                    m_c += other.m_c;
                    m_gx += other.m_gx;
                    m_gy += other.m_gy;
                    m_gz += other.m_gz;
                    m_d += other.m_d;
                }

                /// @brief 点 p での一次の式の値の和（Σ w (g · p + d)）。
                [[nodiscard]] double SumPredicted(const Position& p) const { return m_gx * p.x + m_gy * p.y + m_gz * p.z + m_d; }

                /// @brief 点 p で値 a を使うときの (a − g · p − d)² の重み付きの和（weight は重みの和）。
                [[nodiscard]] double Evaluate(const Position& p, double a, double weight) const {
                    const double quadratic = p.x * p.x * m_xx + 2.0 * p.x * p.y * m_xy + 2.0 * p.x * p.z * m_xz + p.y * p.y * m_yy + 2.0 * p.y * p.z * m_yz + p.z * p.z * m_zz +
                        2.0 * (p.x * m_bx + p.y * m_by + p.z * m_bz) + m_c;
                    return a * a * weight - 2.0 * a * SumPredicted(p) + quadratic;
                }
            };

            std::array<Channel, 2> m_channels{};
            double m_weight = 0.0;
            // 島の縁の線（UV の上の直線 m · a = c。継ぎ目と縁の辺）から外れる距離の 2 乗の重み付きの和: Σ w m mᵀ、Σ w m c、Σ w c²
            double m_boundaryUu = 0.0;
            double m_boundaryUv = 0.0;
            double m_boundaryVv = 0.0;
            double m_boundaryU = 0.0;
            double m_boundaryV = 0.0;
            double m_boundaryC = 0.0;

            void Add(const UvQuadric& other) {
                m_channels[0].Add(other.m_channels[0]);
                m_channels[1].Add(other.m_channels[1]);
                m_weight += other.m_weight;
                m_boundaryUu += other.m_boundaryUu;
                m_boundaryUv += other.m_boundaryUv;
                m_boundaryVv += other.m_boundaryVv;
                m_boundaryU += other.m_boundaryU;
                m_boundaryV += other.m_boundaryV;
                m_boundaryC += other.m_boundaryC;
            }

            /// @brief 島の縁の線 (mu, mv) · a = c（(mu, mv) は長さ 1）を、重み weight で足す。
            void AddBoundary(double mu, double mv, double c, double weight) {
                m_boundaryUu += weight * mu * mu;
                m_boundaryUv += weight * mu * mv;
                m_boundaryVv += weight * mv * mv;
                m_boundaryU += weight * mu * c;
                m_boundaryV += weight * mv * c;
                m_boundaryC += weight * c * c;
            }

            /// @brief 点 p で UV (u, v) を使うときの、ずれの 2 乗の重み付きの和（三角形の一次の式からのずれと、島の縁の線から外れる距離。平均ではない。0 以上）。
            [[nodiscard]] double Evaluate(const Position& p, double u, double v) const {
                const double boundary = u * u * m_boundaryUu + 2.0 * u * v * m_boundaryUv + v * v * m_boundaryVv - 2.0 * (u * m_boundaryU + v * m_boundaryV) + m_boundaryC;
                return std::max(m_channels[0].Evaluate(p, u, m_weight) + m_channels[1].Evaluate(p, v, m_weight) + boundary, 0.0);
            }

            /// @brief 点 p での、三角形の一次の式の値の重み付きの平均（面の項のずれを一番小さくする UV）。島の縁の項は入れない（縁の項は重さにだけ入れる。
            ///        UV を縁の線へ引くと、縮めのたびに値が変わり、同じ島の同じ位置に UV の違う頂点ができて、島の中に裂け目ができる）。
            ///        重みが 0 なら fallback。
            [[nodiscard]] std::array<double, 2> ComputePredictedUv(const Position& p, const std::array<double, 2>& fallback) const {
                if (!(m_weight > 0.0) || !std::isfinite(m_weight)) {
                    return fallback;
                }
                return { m_channels[0].SumPredicted(p) / m_weight, m_channels[1].SumPredicted(p) / m_weight };
            }
        };

        /// @brief 位置の組の種類（どの向きに縮めてよいか）。
        enum class VertexKind : std::uint8_t {
            Manifold,     ///< 内側（縁も継ぎ目も無い。どの隣へも縮めてよい）
            Border,       ///< 穴の縁（縁の辺に沿ってだけ）
            Seam,         ///< 継ぎ目（継ぎ目の辺に沿ってだけ。両側の頂点をそろえて。継ぎ目を動かさないとき）
            Wedged,       ///< 継ぎ目の上（UV と法線の継ぎ目。端と分かれ目と行き止まりも）と、扇が分かれた点。内の辺と継ぎ目の辺に沿って、UV のずれを数えて縮める（継ぎ目を動かすときだけ）
            BorderWedged, ///< 穴の縁と継ぎ目（UV か法線）の会う所。縁の辺に沿ってだけ、UV のずれを数えて縮める（継ぎ目を動かすときだけ）
            Locked,       ///< 動かさない
        };

        /// @brief 辺の種類。
        enum class EdgeKind : std::uint8_t {
            Inner,   ///< 2 つの三角形が同じ頂点で共有する辺
            Border,  ///< 1 つの三角形だけの辺（穴の縁）
            Seam,    ///< 2 つの三角形が、違う頂点（UV か法線が違う）で共有する辺
            Complex, ///< 3 つ以上の三角形か、向きのそろわない 2 つか、サブメッシュの境
        };

        /// @brief 半辺（三角形の 1 つの辺）。位置の組の番号の小さい方と大きい方で並べて、同じ辺をまとめる。
        struct HalfEdge final {
            std::uint32_t m_low = 0;        ///< 小さい方の位置の組
            std::uint32_t m_high = 0;       ///< 大きい方の位置の組
            std::uint32_t m_triangle = 0;   ///< 三角形
            std::uint32_t m_lowVertex = 0;  ///< 小さい方の端の頂点（ウェッジ）
            std::uint32_t m_highVertex = 0; ///< 大きい方の端の頂点
            bool m_isForward = false;       ///< 三角形の中で、小さい方 → 大きい方の向きか
        };

        /// @brief 縮める候補（位置の組 u を v へ）。
        struct Candidate final {
            double m_cost = 0.0;
            std::uint32_t m_from = 0;
            std::uint32_t m_to = 0;
            std::uint32_t m_edge = 0;
        };

        /// @brief 縮めで u の頂点（ウェッジ）1 つを写す先（v の頂点か、v の位置に足す頂点）。
        struct WedgeTarget final {
            std::uint32_t m_from = kNone;         ///< u の頂点
            std::uint32_t m_to = kNone;           ///< v の頂点（kNone なら、v の位置に m_uv の頂点を足す）
            std::uint32_t m_source = kNone;       ///< 足す頂点の位置（とスキンの重み・輪郭線の倍率）を写す v の頂点（m_to が kNone のときだけ使う）
            std::uint32_t m_normalSource = kNone; ///< 足す頂点の法線を写す頂点（同じ滑らかな面の写す先の v の頂点か、硬い辺の側なら u の頂点）
            std::array<double, 2> m_uv{};         ///< 足す頂点の UV（m_to が kNone のときだけ使う）
            double m_extrapolation = 0.0;         ///< 足す頂点の UV が、元の島の範囲から出た距離の合計（m_to が kNone のときだけ使う）
        };

        /// @brief 縮めの見積もり（u の頂点ごとに写す先と、重さ）。
        struct CollapsePlan final {
            double m_cost = 0.0;
            std::array<WedgeTarget, kMaxWedges> m_targets{};
            std::size_t m_targetCount = 0;
        };

        /// @brief float のビット（-0 は +0 にそろえる）。
        [[nodiscard]] std::uint32_t ToBits(float value) { return std::bit_cast<std::uint32_t>(value == 0.0f ? 0.0f : value); }

        /// @brief 2 つの法線の向きの余弦（長さで割る。どちらかの長さが 0 なら 1 = 向きを問わない）。
        [[nodiscard]] double NormalCos(const Vector3& lhs, const Vector3& rhs) {
            const double lengths = std::sqrt((static_cast<double>(lhs.x) * lhs.x + static_cast<double>(lhs.y) * lhs.y + static_cast<double>(lhs.z) * lhs.z) *
                (static_cast<double>(rhs.x) * rhs.x + static_cast<double>(rhs.y) * rhs.y + static_cast<double>(rhs.z) * rhs.z));
            if (!(lengths > 0.0)) {
                return 1.0;
            }
            return (static_cast<double>(lhs.x) * rhs.x + static_cast<double>(lhs.y) * rhs.y + static_cast<double>(lhs.z) * rhs.z) / lengths;
        }

        /// @brief 入力を確かめる。
        [[nodiscard]] bool IsValidInput(std::span<const VertexPositionNormalTexture> vertices, std::span<const std::uint32_t> indices, std::span<const SubMesh> subMeshes) {
            if (indices.size() % 3 != 0) {
                return false;
            }
            for (const std::uint32_t index : indices) {
                if (index >= vertices.size()) {
                    return false;
                }
            }
            for (const SubMesh& subMesh : subMeshes) {
                if (subMesh.m_startIndex % 3 != 0 || subMesh.m_indexCount % 3 != 0 || static_cast<std::size_t>(subMesh.m_startIndex) + subMesh.m_indexCount > indices.size()) {
                    return false;
                }
            }
            for (const std::uint32_t index : indices) {
                const Vector3& position = vertices[index].m_position;
                if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z)) {
                    return false;
                }
            }
            return true;
        }

        /// @brief 継ぎ目を動かすときの UV の設定（ToUvSettings）。
        struct UvSettings final {
            double m_weight = 1.0;           ///< UV のずれの重み（0〜kMaxMeshSimplifyUvErrorWeight）
            double m_maxExtrapolation = 0.0; ///< 足す頂点の UV が、島の範囲から出てよい距離（UV の単位。0 以上。+inf は限り無く）
            bool m_shouldClamp = false;      ///< 出てよい距離を超えるとき、縮めをやめる代わりに、UV を島の範囲の側へ寄せるか
        };

        /// @brief 継ぎ目を動かすときの UV の設定（動かさないなら std::nullopt）。重みは NaN が 1、負が 0、上限より大きい値（無限大も）が上限。出てよい距離は
        ///        NaN と負が 0。
        [[nodiscard]] std::optional<UvSettings> ToUvSettings(const MeshSimplifyOptions& options) {
            if (!options.m_canMoveSeams) {
                return std::nullopt;
            }
            UvSettings settings;
            settings.m_weight = std::isnan(options.m_uvErrorWeight) ? 1.0
                                                                    : std::clamp(static_cast<double>(options.m_uvErrorWeight), 0.0, static_cast<double>(kMaxMeshSimplifyUvErrorWeight));
            const double extrapolation = static_cast<double>(options.m_maxUvExtrapolation);
            settings.m_maxExtrapolation = extrapolation > 0.0 ? extrapolation : 0.0; // NaN は比べが偽なので 0
            settings.m_shouldClamp = options.m_shouldClampUvToIsland;
            return settings;
        }

        /// @brief 縮める作業の状態（1 回の SimplifyMeshIndices の中だけ）。
        class Simplifier final {
        public:
            Simplifier(std::span<const VertexPositionNormalTexture> vertices, std::span<const std::uint32_t> indices, std::span<const SubMesh> subMeshes,
                std::optional<UvSettings> uvSettings)
                : m_vertices(vertices), m_subMeshCount(subMeshes.size()) {
                // 継ぎ目を動かし、UV のずれを数えるのは、使う頂点の UV が全部有限のときだけ（有限でない UV の一次の式は作れない。初めの形で縮める）
                if (uvSettings.has_value() && HasOnlyFiniteTexCoords(indices)) {
                    m_isUvMode = true;
                    m_uvWeightSquared = uvSettings->m_weight * uvSettings->m_weight;
                    m_maxUvExtrapolation = uvSettings->m_maxExtrapolation;
                    m_shouldClampUvToIsland = uvSettings->m_shouldClamp;
                }
                BuildVertexClasses(indices);
                BuildTriangles(indices, subMeshes);
                BuildPositions();
                BuildTriangleQuadrics();
                if (m_isUvMode) {
                    BuildVertexIslands();
                }
            }

            [[nodiscard]] std::size_t GetAliveTriangleCount() const { return m_aliveTriangleCount; }

            /// @brief 目標の数まで縮める（縮められる辺が無くなるか、誤差の上限に当たったら止める）。
            void Run(std::size_t targetTriangleCount, double maxError) {
                bool isFirstPass = true;
                while (m_aliveTriangleCount > targetTriangleCount) {
                    BuildTopology(isFirstPass);
                    isFirstPass = false;
                    const std::size_t applied = RunPass(targetTriangleCount, maxError);
                    if (applied == 0) {
                        break;
                    }
                }
            }

            [[nodiscard]] MeshSimplifyResult BuildResult(std::span<const SubMesh> subMeshes) const {
                MeshSimplifyResult result;
                result.m_error = static_cast<float>(m_maxAppliedError);
                result.m_subMeshes.reserve(subMeshes.size());
                result.m_indices.reserve(m_aliveTriangleCount * 3);
                // 足した頂点は、残った三角形が使う物だけを、残った三角形をサブメッシュと三角形の順に並べたときに初めて使われた順に詰める
                const std::size_t originalCount = m_vertices.size();
                std::vector<std::uint32_t> addedRemap(m_addedVertices.size(), kNone);
                for (std::size_t subMesh = 0; subMesh < subMeshes.size(); ++subMesh) {
                    SubMesh range;
                    range.m_name = subMeshes[subMesh].m_name;
                    range.m_startIndex = static_cast<std::uint32_t>(result.m_indices.size());
                    for (std::size_t triangle = m_subMeshFirstTriangle[subMesh]; triangle < m_subMeshFirstTriangle[subMesh + 1]; ++triangle) {
                        if (!m_isTriangleAlive[triangle]) {
                            continue;
                        }
                        for (const std::uint32_t vertex : m_triangles[triangle]) {
                            if (vertex < originalCount) {
                                result.m_indices.push_back(vertex);
                                continue;
                            }
                            std::uint32_t& added = addedRemap[vertex - originalCount];
                            if (added == kNone) {
                                added = static_cast<std::uint32_t>(result.m_addedVertices.size());
                                result.m_addedVertices.push_back(m_addedVertices[vertex - originalCount]);
                                result.m_addedVertexSources.push_back(m_addedSources[vertex - originalCount]);
                            }
                            result.m_indices.push_back(static_cast<std::uint32_t>(originalCount) + added);
                        }
                    }
                    range.m_indexCount = static_cast<std::uint32_t>(result.m_indices.size()) - range.m_startIndex;
                    result.m_subMeshes.push_back(std::move(range));
                }
                return result;
            }

        private:
            /// @brief indices が使う頂点の UV が全部有限か。
            [[nodiscard]] bool HasOnlyFiniteTexCoords(std::span<const std::uint32_t> indices) const {
                for (const std::uint32_t index : indices) {
                    const Vector2& uv = m_vertices[index].m_texCoord;
                    if (!std::isfinite(uv.x) || !std::isfinite(uv.y)) {
                        return false;
                    }
                }
                return true;
            }

            /// @brief 頂点（元の頂点か、縮めで足した頂点）。
            [[nodiscard]] const VertexPositionNormalTexture& GetVertex(std::uint32_t vertex) const {
                return vertex < m_vertices.size() ? m_vertices[vertex] : m_addedVertices[vertex - m_vertices.size()];
            }

            [[nodiscard]] std::array<double, 2> GetUv(std::uint32_t vertex) const {
                const Vector2& uv = GetVertex(vertex).m_texCoord;
                return { uv.x, uv.y };
            }

            /// @brief 同じ値（位置・法線・UV）の頂点を 1 つ（番号の小さい方）にまとめ、位置の同じ頂点を 1 つの位置の組にする。
            void BuildVertexClasses(std::span<const std::uint32_t> indices) {
                // 使われる頂点だけを見る（使われない頂点は組を持たない）
                std::vector<std::uint32_t> used(indices.begin(), indices.end());
                std::sort(used.begin(), used.end());
                used.erase(std::unique(used.begin(), used.end()), used.end());
                const auto valueKey = [this](std::uint32_t vertex) {
                    const VertexPositionNormalTexture& v = m_vertices[vertex];
                    return std::array<std::uint32_t, 8>{ ToBits(v.m_position.x), ToBits(v.m_position.y), ToBits(v.m_position.z), ToBits(v.m_normal.x), ToBits(v.m_normal.y),
                        ToBits(v.m_normal.z), ToBits(v.m_texCoord.x), ToBits(v.m_texCoord.y) };
                };
                m_canonical.assign(m_vertices.size(), kNone);
                std::vector<std::uint32_t> order = used;
                std::stable_sort(order.begin(), order.end(), [&](std::uint32_t lhs, std::uint32_t rhs) { return valueKey(lhs) < valueKey(rhs); });
                for (std::size_t index = 0; index < order.size();) {
                    std::size_t end = index + 1;
                    while (end < order.size() && valueKey(order[end]) == valueKey(order[index])) {
                        ++end;
                    }
                    // 同じ値の中で一番小さい番号（order は番号の順の stable_sort なので、頭が一番小さい）
                    for (std::size_t member = index; member < end; ++member) {
                        m_canonical[order[member]] = order[index];
                    }
                    index = end;
                }
                // 位置の組
                const auto positionKey = [this](std::uint32_t vertex) {
                    const Vector3& p = m_vertices[vertex].m_position;
                    return std::array<std::uint32_t, 3>{ ToBits(p.x), ToBits(p.y), ToBits(p.z) };
                };
                std::stable_sort(order.begin(), order.end(), [&](std::uint32_t lhs, std::uint32_t rhs) { return positionKey(lhs) < positionKey(rhs); });
                m_positionOf.assign(m_vertices.size(), kNone);
                m_positionVertex.clear();
                for (std::size_t index = 0; index < order.size();) {
                    std::size_t end = index + 1;
                    while (end < order.size() && positionKey(order[end]) == positionKey(order[index])) {
                        ++end;
                    }
                    const auto position = static_cast<std::uint32_t>(m_positionVertex.size());
                    m_positionVertex.push_back(order[index]);
                    for (std::size_t member = index; member < end; ++member) {
                        m_positionOf[order[member]] = position;
                    }
                    index = end;
                }
            }

            /// @brief サブメッシュの順に三角形を並べる（つぶれた三角形は最初から外す）。
            void BuildTriangles(std::span<const std::uint32_t> indices, std::span<const SubMesh> subMeshes) {
                m_subMeshFirstTriangle.assign(subMeshes.size() + 1, 0);
                for (std::size_t subMesh = 0; subMesh < subMeshes.size(); ++subMesh) {
                    m_subMeshFirstTriangle[subMesh] = m_triangles.size();
                    const SubMesh& range = subMeshes[subMesh];
                    for (std::uint32_t corner = range.m_startIndex; corner < range.m_startIndex + range.m_indexCount; corner += 3) {
                        const std::array<std::uint32_t, 3> triangle = { m_canonical[indices[corner]], m_canonical[indices[corner + 1]], m_canonical[indices[corner + 2]] };
                        m_triangles.push_back(triangle);
                        m_triangleSubMesh.push_back(static_cast<std::uint32_t>(subMesh));
                        const bool isDegenerate = m_positionOf[triangle[0]] == m_positionOf[triangle[1]] || m_positionOf[triangle[1]] == m_positionOf[triangle[2]] ||
                            m_positionOf[triangle[0]] == m_positionOf[triangle[2]];
                        m_isTriangleAlive.push_back(!isDegenerate);
                        m_aliveTriangleCount += isDegenerate ? 0 : 1;
                    }
                }
                m_subMeshFirstTriangle[subMeshes.size()] = m_triangles.size();
            }

            /// @brief 位置の組の位置を、境界の箱の対角線で割った空間に置く（誤差を物の大きさに対する割合にするため）。
            void BuildPositions() {
                std::array<double, 3> low = { 0.0, 0.0, 0.0 };
                std::array<double, 3> high = { 0.0, 0.0, 0.0 };
                for (std::size_t position = 0; position < m_positionVertex.size(); ++position) {
                    const Vector3& p = m_vertices[m_positionVertex[position]].m_position;
                    const std::array<double, 3> value = { p.x, p.y, p.z };
                    for (std::size_t axis = 0; axis < 3; ++axis) {
                        low[axis] = position == 0 ? value[axis] : std::min(low[axis], value[axis]);
                        high[axis] = position == 0 ? value[axis] : std::max(high[axis], value[axis]);
                    }
                }
                const double diagonal = std::sqrt((high[0] - low[0]) * (high[0] - low[0]) + (high[1] - low[1]) * (high[1] - low[1]) + (high[2] - low[2]) * (high[2] - low[2]));
                const double scale = diagonal > 0.0 ? 1.0 / diagonal : 1.0;
                m_positions.resize(m_positionVertex.size());
                for (std::size_t position = 0; position < m_positionVertex.size(); ++position) {
                    const Vector3& p = m_vertices[m_positionVertex[position]].m_position;
                    m_positions[position] = { (p.x - low[0]) * scale, (p.y - low[1]) * scale, (p.z - low[2]) * scale };
                }
                m_isPositionAlive.assign(m_positionVertex.size(), true);
            }

            /// @brief 頂点（ウェッジ）ごとの島の番号を作る（三角形の角でつながる頂点の組の、番号の一番小さい頂点。UV の島を、法線の継ぎ目でさらに分けた、
            ///        滑らかな面の組になる）。縮めた先に同じ島の頂点があれば、UV の値の近さによらず使い回すため（曲がった面では、一次の式で見積もった UV と
            ///        同じ島の頂点の UV が少し違い、別の頂点を足すと島の中に裂け目ができる）。
            void BuildVertexIslands() {
                m_vertexIslands.resize(m_vertices.size());
                m_vertexExtrapolations.assign(m_vertices.size(), 0.0);
                for (std::uint32_t vertex = 0; vertex < m_vertexIslands.size(); ++vertex) {
                    m_vertexIslands[vertex] = vertex;
                }
                const auto findRoot = [this](std::uint32_t vertex) {
                    while (m_vertexIslands[vertex] != vertex) {
                        m_vertexIslands[vertex] = m_vertexIslands[m_vertexIslands[vertex]];
                        vertex = m_vertexIslands[vertex];
                    }
                    return vertex;
                };
                for (std::size_t triangle = 0; triangle < m_triangles.size(); ++triangle) {
                    if (!m_isTriangleAlive[triangle]) {
                        continue;
                    }
                    std::uint32_t root = findRoot(m_triangles[triangle][0]);
                    for (std::size_t corner = 1; corner < 3; ++corner) {
                        const std::uint32_t other = findRoot(m_triangles[triangle][corner]);
                        if (other == root) {
                            continue;
                        }
                        // 番号の小さい方を根にする（同じ入力に同じ番号）
                        m_vertexIslands[std::max(root, other)] = std::min(root, other);
                        root = std::min(root, other);
                    }
                }
                for (std::uint32_t vertex = 0; vertex < m_vertexIslands.size(); ++vertex) {
                    m_vertexIslands[vertex] = findRoot(vertex);
                }
            }

            /// @brief 三角形の面を、面積の重みで、角の位置の組の二次誤差に足す。UV のずれを数えるときは、三角形の UV の一次の式も、角の頂点の UV の
            ///        二次誤差に足す。
            void BuildTriangleQuadrics() {
                m_quadrics.assign(m_positionVertex.size(), Quadric{});
                if (m_isUvMode) {
                    m_uvQuadrics.assign(m_vertices.size(), UvQuadric{});
                }
                for (std::size_t triangle = 0; triangle < m_triangles.size(); ++triangle) {
                    if (!m_isTriangleAlive[triangle]) {
                        continue;
                    }
                    const Position& p0 = GetCornerPosition(triangle, 0);
                    const Position edge1 = Subtract(GetCornerPosition(triangle, 1), p0);
                    const Position edge2 = Subtract(GetCornerPosition(triangle, 2), p0);
                    const Position normal = Cross(edge1, edge2);
                    const double lengthSquared = Dot(normal, normal);
                    const double length = std::sqrt(lengthSquared);
                    if (!(length > 0.0)) {
                        continue;
                    }
                    const Position unit = { normal.x / length, normal.y / length, normal.z / length };
                    const double d = -Dot(unit, p0);
                    const double area = length * 0.5;
                    for (const std::uint32_t vertex : m_triangles[triangle]) {
                        m_quadrics[m_positionOf[vertex]].AddPlane(unit, d, area);
                    }
                    if (!m_isUvMode) {
                        continue;
                    }
                    // UV の一次の式: 傾き g は面の中で、g · edge1 = Δ1、g · edge2 = Δ2 を満たす（g = (Δ1 (edge2 × n) + Δ2 (n × edge1)) / |n|²）
                    const Position across1 = Cross(edge2, normal);
                    const Position across2 = Cross(normal, edge1);
                    const std::array<std::array<double, 2>, 3> uv = { GetUv(m_triangles[triangle][0]), GetUv(m_triangles[triangle][1]), GetUv(m_triangles[triangle][2]) };
                    std::array<Position, 2> gradients{};
                    std::array<double, 2> offsets{};
                    for (std::size_t channel = 0; channel < 2; ++channel) {
                        const double delta1 = uv[1][channel] - uv[0][channel];
                        const double delta2 = uv[2][channel] - uv[0][channel];
                        const Position g = { (delta1 * across1.x + delta2 * across2.x) / lengthSquared, (delta1 * across1.y + delta2 * across2.y) / lengthSquared,
                            (delta1 * across1.z + delta2 * across2.z) / lengthSquared };
                        gradients[channel] = g;
                        offsets[channel] = uv[0][channel] - Dot(g, p0);
                    }
                    for (const std::uint32_t vertex : m_triangles[triangle]) {
                        UvQuadric& quadric = m_uvQuadrics[vertex];
                        quadric.m_channels[0].AddLinear(gradients[0], offsets[0], area);
                        quadric.m_channels[1].AddLinear(gradients[1], offsets[1], area);
                        quadric.m_weight += area;
                    }
                }
            }

            [[nodiscard]] const Position& GetCornerPosition(std::size_t triangle, std::size_t corner) const { return m_positions[m_positionOf[m_triangles[triangle][corner]]]; }

            /// @brief 生きている三角形から、辺の種類、位置の組の種類、隣の組、組のまわりの三角形を作り直す（1 回の回しの頭）。
            /// @param shouldAddEdgeQuadrics 縁と継ぎ目の辺に沿った面を二次誤差に足すか（最初の回しだけ）
            void BuildTopology(bool shouldAddEdgeQuadrics) {
                // 半辺を作り、同じ辺をまとめる
                m_halfEdges.clear();
                for (std::size_t triangle = 0; triangle < m_triangles.size(); ++triangle) {
                    if (!m_isTriangleAlive[triangle]) {
                        continue;
                    }
                    for (std::size_t corner = 0; corner < 3; ++corner) {
                        const std::uint32_t a = m_triangles[triangle][corner];
                        const std::uint32_t b = m_triangles[triangle][(corner + 1) % 3];
                        const std::uint32_t pa = m_positionOf[a];
                        const std::uint32_t pb = m_positionOf[b];
                        const bool isForward = pa < pb;
                        m_halfEdges.push_back(HalfEdge{ std::min(pa, pb), std::max(pa, pb), static_cast<std::uint32_t>(triangle), isForward ? a : b, isForward ? b : a, isForward });
                    }
                }
                std::sort(m_halfEdges.begin(), m_halfEdges.end(), [](const HalfEdge& lhs, const HalfEdge& rhs) {
                    return std::tie(lhs.m_low, lhs.m_high, lhs.m_triangle) < std::tie(rhs.m_low, rhs.m_high, rhs.m_triangle);
                });
                m_edges.clear();
                m_edgeKinds.clear();
                for (std::size_t index = 0; index < m_halfEdges.size();) {
                    std::size_t end = index + 1;
                    while (end < m_halfEdges.size() && m_halfEdges[end].m_low == m_halfEdges[index].m_low && m_halfEdges[end].m_high == m_halfEdges[index].m_high) {
                        ++end;
                    }
                    m_edges.push_back({ static_cast<std::uint32_t>(index), static_cast<std::uint32_t>(end) });
                    m_edgeKinds.push_back(ClassifyEdge(index, end));
                    index = end;
                }
                if (shouldAddEdgeQuadrics) {
                    AddEdgeQuadrics();
                }
                ClassifyPositions();
                BuildNeighbors();
                BuildTrianglesAroundPositions();
            }

            [[nodiscard]] EdgeKind ClassifyEdge(std::size_t first, std::size_t end) const {
                const std::size_t count = end - first;
                if (count == 1) {
                    return EdgeKind::Border;
                }
                if (count != 2) {
                    return EdgeKind::Complex;
                }
                const HalfEdge& lhs = m_halfEdges[first];
                const HalfEdge& rhs = m_halfEdges[first + 1];
                // 向きがそろわない（同じ向きに辿る）2 つと、サブメッシュの境は動かさない
                if (lhs.m_isForward == rhs.m_isForward || m_triangleSubMesh[lhs.m_triangle] != m_triangleSubMesh[rhs.m_triangle]) {
                    return EdgeKind::Complex;
                }
                return lhs.m_lowVertex == rhs.m_lowVertex && lhs.m_highVertex == rhs.m_highVertex ? EdgeKind::Inner : EdgeKind::Seam;
            }

            /// @brief 継ぎ目の辺の両側の頂点の UV が同じか（法線だけの継ぎ目。UV の島の縁ではない）。
            [[nodiscard]] bool HasSameUvOnBothSides(std::size_t edge) const {
                const HalfEdge& lhs = m_halfEdges[m_edges[edge][0]];
                const HalfEdge& rhs = m_halfEdges[m_edges[edge][0] + 1];
                return GetUv(lhs.m_lowVertex) == GetUv(rhs.m_lowVertex) && GetUv(lhs.m_highVertex) == GetUv(rhs.m_highVertex);
            }

            /// @brief 縁と継ぎ目の辺に、辺を通り三角形に垂直な面を足す（縁が縮むのと、継ぎ目の線がずれるのを止める）。継ぎ目を動かすときは、UV の島の縁
            ///        （縁の辺と、両側の UV が違う継ぎ目の辺）の、UV の上の線も足す（AddBoundaryUv）。
            void AddEdgeQuadrics() {
                for (std::size_t edge = 0; edge < m_edges.size(); ++edge) {
                    const EdgeKind kind = m_edgeKinds[edge];
                    if (kind != EdgeKind::Border && kind != EdgeKind::Seam) {
                        continue;
                    }
                    const double weight = kind == EdgeKind::Border ? kBorderWeight : kSeamWeight;
                    // 法線だけの継ぎ目（両側の UV が同じ）は UV の島の縁ではない（線を足すと、継ぎ目を越えて足す頂点の UV が線へ引かれて、続いていた UV が裂ける）
                    const bool isUvBoundary = kind == EdgeKind::Border || !HasSameUvOnBothSides(edge);
                    for (std::uint32_t index = m_edges[edge][0]; index < m_edges[edge][1]; ++index) {
                        const HalfEdge& halfEdge = m_halfEdges[index];
                        const std::size_t triangle = halfEdge.m_triangle;
                        const Position& p0 = GetCornerPosition(triangle, 0);
                        const Position triangleNormal = Cross(Subtract(GetCornerPosition(triangle, 1), p0), Subtract(GetCornerPosition(triangle, 2), p0));
                        const Position& a = m_positions[halfEdge.m_low];
                        const Position direction = Subtract(m_positions[halfEdge.m_high], a);
                        if (m_isUvMode && isUvBoundary) {
                            AddBoundaryUv(halfEdge, Dot(direction, direction));
                        }
                        const Position normal = Cross(direction, triangleNormal);
                        const double length = std::sqrt(Dot(normal, normal));
                        if (!(length > 0.0)) {
                            continue;
                        }
                        const Position unit = { normal.x / length, normal.y / length, normal.z / length };
                        const double edgeLengthSquared = Dot(direction, direction);
                        m_quadrics[halfEdge.m_low].AddPlane(unit, -Dot(unit, a), weight * edgeLengthSquared);
                        m_quadrics[halfEdge.m_high].AddPlane(unit, -Dot(unit, a), weight * edgeLengthSquared);
                    }
                }
            }

            /// @brief 継ぎ目の辺（両側の UV が違う物）か縁の辺の 1 つの側（半辺の三角形）の、UV の上の島の縁の線（その側の 2 つの端の頂点の UV を通る
            ///        直線）を、2 つの端の頂点の UV の二次誤差に足す（縮めで、この側の頂点の UV が島の縁の線から外れると重くする。外へ出ると隣の島や隙間の絵を
            ///        指し、内へ入ると島の形が崩れる）。
            /// @param edgeLengthSquared 辺の長さの 2 乗（境界の箱の対角線で割った空間。重みに掛ける）
            /// @note  2 つの端の UV が同じなら、線が決まらないので足さない。
            void AddBoundaryUv(const HalfEdge& halfEdge, double edgeLengthSquared) {
                const std::array<double, 2> uvA = GetUv(halfEdge.m_lowVertex);
                const std::array<double, 2> uvB = GetUv(halfEdge.m_highVertex);
                const double du = uvB[0] - uvA[0];
                const double dv = uvB[1] - uvA[1];
                const double uvLength = std::sqrt(du * du + dv * dv);
                if (!(uvLength > 0.0)) {
                    return;
                }
                const double mu = -dv / uvLength;
                const double mv = du / uvLength;
                const double c = mu * uvA[0] + mv * uvA[1];
                const double boundaryWeight = kBoundaryUvWeight * edgeLengthSquared;
                m_uvQuadrics[halfEdge.m_lowVertex].AddBoundary(mu, mv, c, boundaryWeight);
                m_uvQuadrics[halfEdge.m_highVertex].AddBoundary(mu, mv, c, boundaryWeight);
            }

            /// @brief 位置の組の種類（縁・継ぎ目・複雑な辺の数と、頂点（ウェッジ）の数とサブメッシュから）。
            void ClassifyPositions() {
                const std::size_t count = m_positionVertex.size();
                std::vector<std::uint8_t> borderCount(count, 0);
                std::vector<std::uint8_t> seamCount(count, 0);
                std::vector<std::uint8_t> complexCount(count, 0);
                const auto increment = [](std::vector<std::uint8_t>& counts, std::uint32_t position) { counts[position] = static_cast<std::uint8_t>(std::min(counts[position] + 1, 255)); };
                for (std::size_t edge = 0; edge < m_edges.size(); ++edge) {
                    const HalfEdge& first = m_halfEdges[m_edges[edge][0]];
                    switch (m_edgeKinds[edge]) {
                    case EdgeKind::Border:
                        increment(borderCount, first.m_low);
                        increment(borderCount, first.m_high);
                        break;
                    case EdgeKind::Seam:
                        increment(seamCount, first.m_low);
                        increment(seamCount, first.m_high);
                        break;
                    case EdgeKind::Complex:
                        increment(complexCount, first.m_low);
                        increment(complexCount, first.m_high);
                        break;
                    case EdgeKind::Inner:
                        break;
                    }
                }
                // 位置の組ごとの頂点（ウェッジ）の数（3 で止める）と、サブメッシュが 1 つか
                std::vector<std::uint32_t> firstVertex(count, kNone);
                std::vector<std::uint32_t> secondVertex(count, kNone);
                std::vector<std::uint8_t> wedgeCount(count, 0);
                std::vector<std::uint32_t> subMeshOf(count, kNone);
                std::vector<bool> hasManySubMeshes(count, false);
                for (std::size_t triangle = 0; triangle < m_triangles.size(); ++triangle) {
                    if (!m_isTriangleAlive[triangle]) {
                        continue;
                    }
                    for (const std::uint32_t vertex : m_triangles[triangle]) {
                        const std::uint32_t position = m_positionOf[vertex];
                        if (firstVertex[position] == kNone) {
                            firstVertex[position] = vertex;
                            wedgeCount[position] = 1;
                        }
                        else if (vertex != firstVertex[position] && secondVertex[position] == kNone) {
                            secondVertex[position] = vertex;
                            wedgeCount[position] = 2;
                        }
                        else if (vertex != firstVertex[position] && vertex != secondVertex[position]) {
                            wedgeCount[position] = 3;
                        }
                        if (subMeshOf[position] == kNone) {
                            subMeshOf[position] = m_triangleSubMesh[triangle];
                        }
                        else if (subMeshOf[position] != m_triangleSubMesh[triangle]) {
                            hasManySubMeshes[position] = true;
                        }
                    }
                }
                m_kinds.assign(count, VertexKind::Locked);
                for (std::size_t position = 0; position < count; ++position) {
                    if (complexCount[position] != 0 || hasManySubMeshes[position] || wedgeCount[position] == 0) {
                        continue;
                    }
                    const std::uint8_t borders = borderCount[position];
                    const std::uint8_t seams = seamCount[position];
                    const std::uint8_t wedges = wedgeCount[position];
                    if (borders == 0 && seams == 0 && wedges == 1) {
                        m_kinds[position] = VertexKind::Manifold;
                    }
                    else if (borders == 2 && seams == 0 && wedges == 1) {
                        m_kinds[position] = VertexKind::Border;
                    }
                    else if (m_isUvMode && borders == 0) {
                        // 継ぎ目の上（値が 2 つ以上）と、継ぎ目の行き止まり（値は 1 つで、継ぎ目の辺がある）。法線の違う頂点は、縮めの見積もりで同じ側へだけ写す
                        m_kinds[position] = VertexKind::Wedged;
                    }
                    else if (m_isUvMode && borders == 2) {
                        m_kinds[position] = VertexKind::BorderWedged;
                    }
                    else if (borders == 0 && seams == 2 && wedges == 2) {
                        m_kinds[position] = VertexKind::Seam;
                    }
                }
            }

            /// @brief 位置の組ごとの隣の組（番号の順に並べた列）。
            void BuildNeighbors() {
                const std::size_t count = m_positionVertex.size();
                m_neighborOffsets.assign(count + 1, 0);
                for (const std::array<std::uint32_t, 2>& edge : m_edges) {
                    const HalfEdge& first = m_halfEdges[edge[0]];
                    ++m_neighborOffsets[first.m_low + 1];
                    ++m_neighborOffsets[first.m_high + 1];
                }
                for (std::size_t position = 0; position < count; ++position) {
                    m_neighborOffsets[position + 1] += m_neighborOffsets[position];
                }
                m_neighbors.assign(m_neighborOffsets[count], 0);
                std::vector<std::uint32_t> fill(m_neighborOffsets.begin(), m_neighborOffsets.end() - 1);
                for (const std::array<std::uint32_t, 2>& edge : m_edges) {
                    const HalfEdge& first = m_halfEdges[edge[0]];
                    m_neighbors[fill[first.m_low]++] = first.m_high;
                    m_neighbors[fill[first.m_high]++] = first.m_low;
                }
                for (std::size_t position = 0; position < count; ++position) {
                    std::sort(m_neighbors.begin() + m_neighborOffsets[position], m_neighbors.begin() + m_neighborOffsets[position + 1]);
                }
            }

            /// @brief 位置の組ごとの、まわりの生きている三角形の列。
            void BuildTrianglesAroundPositions() {
                const std::size_t count = m_positionVertex.size();
                m_triangleOffsets.assign(count + 1, 0);
                for (std::size_t triangle = 0; triangle < m_triangles.size(); ++triangle) {
                    if (m_isTriangleAlive[triangle]) {
                        for (const std::uint32_t vertex : m_triangles[triangle]) {
                            ++m_triangleOffsets[m_positionOf[vertex] + 1];
                        }
                    }
                }
                for (std::size_t position = 0; position < count; ++position) {
                    m_triangleOffsets[position + 1] += m_triangleOffsets[position];
                }
                m_trianglesAround.assign(m_triangleOffsets[count], 0);
                std::vector<std::uint32_t> fill(m_triangleOffsets.begin(), m_triangleOffsets.end() - 1);
                for (std::size_t triangle = 0; triangle < m_triangles.size(); ++triangle) {
                    if (m_isTriangleAlive[triangle]) {
                        for (const std::uint32_t vertex : m_triangles[triangle]) {
                            m_trianglesAround[fill[m_positionOf[vertex]]++] = static_cast<std::uint32_t>(triangle);
                        }
                    }
                }
            }

            /// @brief u を v へ縮めてよい種類か（u の種類と辺の種類の組み合わせ）。
            [[nodiscard]] bool IsAllowedDirection(std::uint32_t from, EdgeKind edgeKind) const {
                switch (m_kinds[from]) {
                case VertexKind::Manifold:
                    return edgeKind == EdgeKind::Inner;
                case VertexKind::Border:
                case VertexKind::BorderWedged:
                    return edgeKind == EdgeKind::Border;
                case VertexKind::Seam:
                    return edgeKind == EdgeKind::Seam;
                case VertexKind::Wedged:
                    return edgeKind == EdgeKind::Inner || edgeKind == EdgeKind::Seam;
                case VertexKind::Locked:
                    return false;
                }
                return false;
            }

            /// @brief u を v へ縮めるとき、辺を共有する三角形のうち、u の角の UV が fromVertex と同じ物（法線だけの継ぎ目の向こうの、UV の続く側）の、v の角の
            ///        UV。無ければ std::nullopt（fromVertex の島は、v の側へ続いていない）。
            [[nodiscard]] std::optional<std::array<double, 2>> FindContinuousUv(std::uint32_t from, std::uint32_t to, std::uint32_t fromVertex) const {
                const std::array<double, 2> fromUv = GetUv(fromVertex);
                for (std::uint32_t index = m_triangleOffsets[from]; index < m_triangleOffsets[from + 1]; ++index) {
                    const std::uint32_t triangle = m_trianglesAround[index];
                    const std::uint32_t toVertex = FindCornerVertex(triangle, to);
                    if (toVertex != kNone && GetUv(FindCornerVertex(triangle, from)) == fromUv) {
                        return GetUv(toVertex);
                    }
                }
                return std::nullopt;
            }

            /// @brief UV の点 uv に一番近い、u のまわりの三角形のうち u の角の UV が fromVertex と同じ物（fromVertex の UV の島の、u のまわりの範囲。法線だけの継ぎ目の
            ///        向こうも入る）を UV の上に並べた所の点と、その距離（どれかの三角形の中なら uv と 0。そういう三角形が無ければ uv と +inf）。
            [[nodiscard]] UvStarPoint FindNearestUvStarPoint(std::uint32_t from, std::uint32_t fromVertex, const std::array<double, 2>& uv) const {
                const std::array<double, 2> fromUv = GetUv(fromVertex);
                UvStarPoint nearest{ uv, std::numeric_limits<double>::infinity() };
                for (std::uint32_t index = m_triangleOffsets[from]; index < m_triangleOffsets[from + 1]; ++index) {
                    const std::uint32_t triangle = m_trianglesAround[index];
                    if (!m_isTriangleAlive[triangle] || GetUv(FindCornerVertex(triangle, from)) != fromUv) {
                        continue;
                    }
                    const std::array<double, 2> point = FindNearestUvTrianglePoint(uv, GetUv(m_triangles[triangle][0]), GetUv(m_triangles[triangle][1]), GetUv(m_triangles[triangle][2]));
                    const double distance = GetUvDistance(uv, point);
                    if (distance < nearest.m_distance) {
                        nearest = UvStarPoint{ point, distance };
                        if (distance == 0.0) {
                            break;
                        }
                    }
                }
                return nearest;
            }

            /// @brief 三角形の中の、位置の組 position の角の頂点（無ければ kNone）。
            [[nodiscard]] std::uint32_t FindCornerVertex(std::uint32_t triangle, std::uint32_t position) const {
                for (const std::uint32_t vertex : m_triangles[triangle]) {
                    if (m_positionOf[vertex] == position) {
                        return vertex;
                    }
                }
                return kNone;
            }

            /// @brief 縮めの見積もり plan で、u の頂点 vertex を写す先の UV（v の頂点の UV か、足す頂点の UV。plan に無い頂点は、元の UV のまま）。
            [[nodiscard]] std::array<double, 2> GetPlannedUv(const CollapsePlan& plan, std::uint32_t vertex) const {
                for (std::size_t entry = 0; entry < plan.m_targetCount; ++entry) {
                    const WedgeTarget& wedge = plan.m_targets[entry];
                    if (wedge.m_from == vertex) {
                        return wedge.m_to != kNone ? GetUv(wedge.m_to) : wedge.m_uv;
                    }
                }
                return GetUv(vertex);
            }

            /// @brief u を v へ縮めるときの位置の重さ（2 つの位置の組の二次誤差を合わせ、v の位置で求めた平均。DOD-2 の ⑥ の初めの形の候補の重さ）。
            [[nodiscard]] double GetPositionCost(std::uint32_t from, std::uint32_t to) const {
                Quadric merged = m_quadrics[from];
                merged.Add(m_quadrics[to]);
                return merged.EvaluateMean(m_positions[to]);
            }

            /// @brief u を v へ縮めるときの、u の頂点（ウェッジ）ごとの写す先と重さを見積もる（outPlan に書く）。
            /// @return 写せないとき（同じ u の頂点が、辺を共有する三角形の中で違う v の頂点に並ぶ。写す先の無い u の頂点がある（UV のずれを数えない
            ///         とき）。頂点の数が kMaxWedges を超える。辺を共有しない u の頂点に、法線が同じ側（kSameSideCos）の v の頂点が無い）は false
            /// @note  辺を共有しない u の頂点に足す頂点の法線は、同じ滑らかな面の写す先の法線か、法線の継ぎ目の側なら u の頂点の法線（陰がにじまない）。
            [[nodiscard]] bool TryPlanCollapse(std::uint32_t from, std::uint32_t to, CollapsePlan& outPlan) const {
                outPlan.m_targetCount = 0;
                const auto findTarget = [&outPlan](std::uint32_t vertex) -> WedgeTarget* {
                    for (std::size_t entry = 0; entry < outPlan.m_targetCount; ++entry) {
                        if (outPlan.m_targets[entry].m_from == vertex) {
                            return &outPlan.m_targets[entry];
                        }
                    }
                    return nullptr;
                };
                // 1. 辺を共有する三角形の中で並ぶ、u の頂点と v の頂点（矛盾したら縮めない）
                for (std::uint32_t index = m_triangleOffsets[from]; index < m_triangleOffsets[from + 1]; ++index) {
                    const std::uint32_t triangle = m_trianglesAround[index];
                    const std::uint32_t toVertex = FindCornerVertex(triangle, to);
                    if (toVertex == kNone) {
                        continue;
                    }
                    const std::uint32_t fromVertex = FindCornerVertex(triangle, from);
                    if (const WedgeTarget* known = findTarget(fromVertex)) {
                        if (known->m_to != toVertex) {
                            return false;
                        }
                        continue;
                    }
                    if (outPlan.m_targetCount == kMaxWedges) {
                        return false;
                    }
                    outPlan.m_targets[outPlan.m_targetCount++] = WedgeTarget{ fromVertex, toVertex, kNone, kNone, {} };
                }
                const std::size_t sharedCount = outPlan.m_targetCount;
                // 2. 辺を共有する三角形に無い u の頂点（継ぎ目の上の、縮める辺の無い側の頂点。継ぎ目の端と分かれ目も）: 継ぎ目を動かすときだけ、v の頂点か、
                //    v の位置に足す頂点へ写す
                const Position& target = m_positions[to];
                for (std::uint32_t index = m_triangleOffsets[from]; index < m_triangleOffsets[from + 1]; ++index) {
                    const std::uint32_t fromVertex = FindCornerVertex(m_trianglesAround[index], from);
                    if (findTarget(fromVertex) != nullptr) {
                        continue;
                    }
                    if (!m_isUvMode || outPlan.m_targetCount == kMaxWedges) {
                        return false;
                    }
                    const UvQuadric& quadric = m_uvQuadrics[fromVertex];
                    const Vector3& fromNormal = GetVertex(fromVertex).m_normal;
                    // この頂点の UV の島の一次の式の、v の位置での値（足す頂点の UV。重さには、島の縁の線から外れる距離も入る）
                    const std::array<double, 2> predictedUv = quadric.ComputePredictedUv(target, GetUv(fromVertex));
                    const double predictedError = quadric.Evaluate(target, predictedUv[0], predictedUv[1]);
                    // 足す頂点の法線: u の頂点のうち、この頂点と同じ滑らかな面（法線がほぼ同じ。UV だけ違う継ぎ目）の頂点が辺を共有する三角形で写るなら、
                    // その写す先の法線。無ければ（法線の継ぎ目の硬い辺の側）、この頂点の法線を残す（ほかの面の法線を借りると、陰がにじむ）
                    std::uint32_t normalSource = fromVertex;
                    for (std::size_t entry = 0; entry < sharedCount; ++entry) {
                        if (NormalCos(fromNormal, GetVertex(outPlan.m_targets[entry].m_from).m_normal) >= kSmoothNormalCos) {
                            normalSource = outPlan.m_targets[entry].m_to;
                            break;
                        }
                    }
                    const Vector3& targetNormal = GetVertex(normalSource).m_normal;
                    // v の頂点のうち: 法線が同じ側（60° 以内）の物があること（はっきりした角の別の面へは写さない）、同じ島で同じ側の頂点（あれば UV の値に
                    // よらず使い回す。いくつかあれば UV のずれが一番小さい物）、法線が足す頂点とほぼ同じで UV のずれが一番小さい物（値がほぼ同じなら使い回す）、位置を
                    // 写す物（どれでもよい。番号の一番小さい物）
                    bool hasSameSide = false;
                    const std::uint32_t island = m_vertexIslands[fromVertex];
                    std::uint32_t sameIsland = kNone;
                    double sameIslandError = std::numeric_limits<double>::infinity();
                    std::uint32_t reuse = kNone;
                    double reuseError = std::numeric_limits<double>::infinity();
                    std::uint32_t source = kNone;
                    for (std::uint32_t around = m_triangleOffsets[to]; around < m_triangleOffsets[to + 1]; ++around) {
                        const std::uint32_t toVertex = FindCornerVertex(m_trianglesAround[around], to);
                        const Vector3& toNormal = GetVertex(toVertex).m_normal;
                        const bool isSameSide = NormalCos(fromNormal, toNormal) >= kSameSideCos;
                        hasSameSide = hasSameSide || isSameSide;
                        source = source == kNone ? toVertex : std::min(source, toVertex);
                        // 同じ島でも、島の中で終わる硬い折れ目の向こう側（法線が 60° より違う）は使い回さない（法線が混ざる）
                        const bool isSameIsland = isSameSide && m_vertexIslands[toVertex] == island;
                        const bool isSmooth = NormalCos(targetNormal, toNormal) >= kSmoothNormalCos;
                        if (!isSameIsland && !isSmooth) {
                            continue;
                        }
                        const std::array<double, 2> uv = GetUv(toVertex);
                        const double error = quadric.Evaluate(target, uv[0], uv[1]);
                        if (isSameIsland && (error < sameIslandError || (error == sameIslandError && toVertex < sameIsland))) {
                            sameIsland = toVertex;
                            sameIslandError = error;
                        }
                        if (isSmooth && (error < reuseError || (error == reuseError && toVertex < reuse))) {
                            reuse = toVertex;
                            reuseError = error;
                        }
                    }
                    if (!hasSameSide) {
                        return false;
                    }
                    if (sameIsland != kNone) {
                        outPlan.m_targets[outPlan.m_targetCount++] = WedgeTarget{ fromVertex, sameIsland, kNone, kNone, {} };
                        continue;
                    }
                    if (reuse != kNone && reuseError <= predictedError + kReuseUvTolerance * quadric.m_weight) {
                        outPlan.m_targets[outPlan.m_targetCount++] = WedgeTarget{ fromVertex, reuse, kNone, kNone, {} };
                        continue;
                    }
                    // 足す頂点の UV: 法線だけの継ぎ目の向こうに UV の続く側があれば、その v の UV（UV は続いたまま）。無ければ島の一次の式の値。どちらでも、
                    // u のまわりの同じ UV の三角形（島の、u のまわりの範囲）から、許す距離より遠くへ出るなら縮めない（隣の島や隙間の色を読まない。F の黒い点）
                    // 出た距離は、足した頂点から重ねて延ばした分も足して、元の島からの合計で比べる（足した頂点の三角形も島の範囲に入るため）
                    std::array<double, 2> addedUv = FindContinuousUv(from, to, fromVertex).value_or(predictedUv);
                    const UvStarPoint nearest = FindNearestUvStarPoint(from, fromVertex, addedUv);
                    const double inherited = m_vertexExtrapolations[fromVertex];
                    double extrapolation = inherited + nearest.m_distance;
                    if (extrapolation > m_maxUvExtrapolation + kUvStarTolerance) {
                        // 寄せない形（既定）は縮めない。寄せる形は、島の範囲の一番近い点から、出てよい距離の残りの所まで寄せる（残りが無ければ、島の範囲の上。
                        // 継ぎ目のそばでテクスチャが少し伸びるが、島の外は読まない。寄せた三角形が UV の上で裏返るかつぶれれば、当てるときに断る）
                        if (!m_shouldClampUvToIsland || !std::isfinite(nearest.m_distance)) {
                            return false;
                        }
                        const double remaining = std::max(m_maxUvExtrapolation - inherited, 0.0);
                        const double scale = remaining / nearest.m_distance; // ここでは nearest.m_distance > 出てよい距離の残り ≥ 0
                        addedUv = { nearest.m_point[0] + (addedUv[0] - nearest.m_point[0]) * scale, nearest.m_point[1] + (addedUv[1] - nearest.m_point[1]) * scale };
                        extrapolation = inherited + remaining;
                    }
                    outPlan.m_targets[outPlan.m_targetCount++] = WedgeTarget{ fromVertex, kNone, source, normalSource, addedUv, extrapolation };
                }
                // 3. 重さ: 位置の二次誤差の平均と、UV のずれの平均（重みの 2 乗を掛ける）
                outPlan.m_cost = GetPositionCost(from, to);
                if (m_isUvMode) {
                    double sumError = 0.0;
                    double sumWeight = 0.0;
                    for (std::size_t entry = 0; entry < outPlan.m_targetCount; ++entry) {
                        const WedgeTarget& wedge = outPlan.m_targets[entry];
                        const UvQuadric& quadric = m_uvQuadrics[wedge.m_from];
                        const std::array<double, 2> uv = wedge.m_to != kNone ? GetUv(wedge.m_to) : wedge.m_uv;
                        sumError += quadric.Evaluate(target, uv[0], uv[1]);
                        sumWeight += quadric.m_weight;
                    }
                    if (sumWeight > 0.0) {
                        outPlan.m_cost += m_uvWeightSquared * (sumError / sumWeight);
                    }
                }
                return true;
            }

            /// @brief 1 回の回し（候補を誤差の順に並べ、まわりの重ならない縮めを当てる）。
            /// @return 当てた縮めの数
            std::size_t RunPass(std::size_t targetTriangleCount, double maxError) {
                std::vector<Candidate> candidates;
                candidates.reserve(m_edges.size());
                constexpr double noCost = std::numeric_limits<double>::infinity();
                CollapsePlan plan;
                for (std::size_t edge = 0; edge < m_edges.size(); ++edge) {
                    const EdgeKind kind = m_edgeKinds[edge];
                    if (kind == EdgeKind::Complex) {
                        continue;
                    }
                    const HalfEdge& first = m_halfEdges[m_edges[edge][0]];
                    const bool canLowToHigh = IsAllowedDirection(first.m_low, kind);
                    const bool canHighToLow = IsAllowedDirection(first.m_high, kind);
                    if (!canLowToHigh && !canHighToLow) {
                        continue;
                    }
                    double lowToHighCost = noCost;
                    double highToLowCost = noCost;
                    if (m_isUvMode) {
                        // 継ぎ目を動かすとき: 写す先が決まる向きだけ（重さに UV のずれが入るので、見積もりが要る）
                        if (canLowToHigh && TryPlanCollapse(first.m_low, first.m_high, plan)) {
                            lowToHighCost = plan.m_cost;
                        }
                        if (canHighToLow && TryPlanCollapse(first.m_high, first.m_low, plan)) {
                            highToLowCost = plan.m_cost;
                        }
                    }
                    else {
                        // 初めの形（DOD-2 の ⑥）: 位置の重さだけ。写せるかは当てるときに見る（候補の列も結果も前と同じ）
                        lowToHighCost = canLowToHigh ? GetPositionCost(first.m_low, first.m_high) : noCost;
                        highToLowCost = canHighToLow ? GetPositionCost(first.m_high, first.m_low) : noCost;
                    }
                    // 許された向きで、重さが有限な物だけ（NaN の重さの向きと、許されない向きを候補に入れない）
                    const bool isLowToHighValid = canLowToHigh && std::isfinite(lowToHighCost);
                    const bool isHighToLowValid = canHighToLow && std::isfinite(highToLowCost);
                    if (!isLowToHighValid && !isHighToLowValid) {
                        continue;
                    }
                    const bool useLowToHigh = isLowToHighValid && (!isHighToLowValid || lowToHighCost <= highToLowCost);
                    candidates.push_back(useLowToHigh ? Candidate{ lowToHighCost, first.m_low, first.m_high, static_cast<std::uint32_t>(edge) }
                                                      : Candidate{ highToLowCost, first.m_high, first.m_low, static_cast<std::uint32_t>(edge) });
                }
                std::sort(candidates.begin(), candidates.end(), [](const Candidate& lhs, const Candidate& rhs) {
                    return std::tie(lhs.m_cost, lhs.m_from, lhs.m_to) < std::tie(rhs.m_cost, rhs.m_from, rhs.m_to);
                });
                if (candidates.empty()) {
                    return 0;
                }
                // 1 回の回しで当てる数は、残りの 4 分の 1 ほど（1 つで三角形がおよそ 2 つ減る）。誤差の小さい順を保つため、この回しで当てる誤差は、
                // 並べた候補の passLimit 番目の誤差までにする（安い候補がまわりの縮めで塞がれても、ずっと高い候補へ飛ばない）
                const std::size_t excess = m_aliveTriangleCount - targetTriangleCount;
                const std::size_t passLimit = std::max<std::size_t>(1, excess / 4 + 1);
                const double passThreshold = candidates[std::min(candidates.size(), passLimit) - 1].m_cost;
                std::size_t applied = ApplyCandidates(candidates, targetTriangleCount, maxError, passLimit, passThreshold);
                // 上限までの候補がどれも当たらなかった（つながりや裏返りで断られた）ときは、上限を外してもう 1 回だけ見る
                if (applied == 0) {
                    applied = ApplyCandidates(candidates, targetTriangleCount, maxError, passLimit, std::numeric_limits<double>::infinity());
                }
                return applied;
            }

            /// @brief 並べた候補を、誤差が passThreshold と maxError 以下の間、まわりの重ならない縮めとして当てる。
            /// @return 当てた縮めの数
            std::size_t ApplyCandidates(const std::vector<Candidate>& candidates, std::size_t targetTriangleCount, double maxError, std::size_t passLimit, double passThreshold) {
                std::vector<bool> isTouched(m_positionVertex.size(), false);
                std::size_t applied = 0;
                for (const Candidate& candidate : candidates) {
                    if (applied >= passLimit || m_aliveTriangleCount <= targetTriangleCount || candidate.m_cost > passThreshold) {
                        break;
                    }
                    const double error = std::sqrt(candidate.m_cost);
                    if (error > maxError) {
                        break; // 並べた順なので、この先はもっと大きい
                    }
                    if (isTouched[candidate.m_from] || isTouched[candidate.m_to]) {
                        continue;
                    }
                    if (!TryCollapse(candidate, isTouched)) {
                        continue;
                    }
                    m_maxAppliedError = std::max(m_maxAppliedError, error);
                    ++applied;
                }
                return applied;
            }

            /// @brief 位置の組 a と b の両方を含む、生きている三角形の数（辺を共有する三角形）。
            [[nodiscard]] std::size_t CountSharedTriangles(std::uint32_t from, std::uint32_t to) const {
                std::size_t count = 0;
                for (std::uint32_t index = m_triangleOffsets[from]; index < m_triangleOffsets[from + 1]; ++index) {
                    if (TriangleContainsPosition(m_trianglesAround[index], to)) {
                        ++count;
                    }
                }
                return count;
            }

            [[nodiscard]] bool TriangleContainsPosition(std::uint32_t triangle, std::uint32_t position) const {
                const std::array<std::uint32_t, 3>& corners = m_triangles[triangle];
                return m_positionOf[corners[0]] == position || m_positionOf[corners[1]] == position || m_positionOf[corners[2]] == position;
            }

            /// @brief u と v の共通の隣の数（つながりの条件: 辺を共有する三角形の数と同じでなければ、縮めると同じ 2 頂点を 3 つ以上が共有する）。
            [[nodiscard]] std::size_t CountCommonNeighbors(std::uint32_t from, std::uint32_t to) const {
                std::size_t count = 0;
                std::uint32_t a = m_neighborOffsets[from];
                std::uint32_t b = m_neighborOffsets[to];
                while (a < m_neighborOffsets[from + 1] && b < m_neighborOffsets[to + 1]) {
                    if (m_neighbors[a] < m_neighbors[b]) {
                        ++a;
                    }
                    else if (m_neighbors[b] < m_neighbors[a]) {
                        ++b;
                    }
                    else {
                        ++count;
                        ++a;
                        ++b;
                    }
                }
                return count;
            }

            /// @brief v の位置に頂点を足す（位置は v の頂点 source の物、法線は normalSource の物、UV は uv）。足した頂点の UV の二次誤差と島の番号は、写した
            ///        u の頂点の物を引き継ぐ。島から出た距離の合計は extrapolation（WedgeTarget::m_extrapolation）。
            /// @return 足した頂点の番号（元の頂点の数から続く）
            std::uint32_t AddVertex(std::uint32_t source, std::uint32_t normalSource, const std::array<double, 2>& uv, std::uint32_t fromVertex, double extrapolation) {
                VertexPositionNormalTexture vertex = GetVertex(source);
                vertex.m_normal = GetVertex(normalSource).m_normal;
                vertex.m_texCoord = Vector2(static_cast<float>(uv[0]), static_cast<float>(uv[1]));
                const auto added = static_cast<std::uint32_t>(m_vertices.size() + m_addedVertices.size());
                m_addedVertices.push_back(vertex);
                m_addedSources.push_back(source < m_vertices.size() ? source : m_addedSources[source - m_vertices.size()]);
                m_positionOf.push_back(m_positionOf[source]);
                const UvQuadric inherited = m_uvQuadrics[fromVertex];
                m_uvQuadrics.push_back(inherited);
                const std::uint32_t island = m_vertexIslands[fromVertex];
                m_vertexIslands.push_back(island);
                m_vertexExtrapolations.push_back(extrapolation);
                return added;
            }

            /// @brief 縮めを確かめて、よければ当てる。
            bool TryCollapse(const Candidate& candidate, std::vector<bool>& isTouched) {
                const std::uint32_t from = candidate.m_from;
                const std::uint32_t to = candidate.m_to;
                if (!IsAllowedDirection(from, m_edgeKinds[candidate.m_edge])) {
                    return false;
                }
                const std::size_t shared = CountSharedTriangles(from, to);
                if (shared == 0 || CountCommonNeighbors(from, to) != shared) {
                    return false;
                }
                // u の頂点（ウェッジ）ごとの写す先（継ぎ目を動かす形では、候補を作ったときと同じ見積もり。この回しで u と v のまわりは変わっていない。
                // 初めの形では、ここで初めて写せるかを見る）
                CollapsePlan plan;
                if (!TryPlanCollapse(from, to, plan)) {
                    return false;
                }
                // v を含まない三角形が裏返ったりつぶれたりしないこと
                const Position& target = m_positions[to];
                for (std::uint32_t index = m_triangleOffsets[from]; index < m_triangleOffsets[from + 1]; ++index) {
                    const std::uint32_t triangle = m_trianglesAround[index];
                    if (TriangleContainsPosition(triangle, to)) {
                        continue;
                    }
                    std::array<Position, 3> before{};
                    std::array<Position, 3> after{};
                    for (std::size_t corner = 0; corner < 3; ++corner) {
                        const std::uint32_t position = m_positionOf[m_triangles[triangle][corner]];
                        before[corner] = m_positions[position];
                        after[corner] = position == from ? target : before[corner];
                    }
                    const Position normalBefore = Cross(Subtract(before[1], before[0]), Subtract(before[2], before[0]));
                    const Position normalAfter = Cross(Subtract(after[1], after[0]), Subtract(after[2], after[0]));
                    const double areaBefore = Dot(normalBefore, normalBefore);
                    const double areaAfter = Dot(normalAfter, normalAfter);
                    if (Dot(normalBefore, normalAfter) <= 0.0 || areaAfter <= areaBefore * kMinAreaRatio * kMinAreaRatio) {
                        return false;
                    }
                    // 継ぎ目を動かすときは、UV の上でも裏返らずつぶれないこと（裏返ると、テクスチャが折り返して筋になる）。前からつぶれている UV の三角形は見ない
                    if (m_isUvMode) {
                        std::array<std::array<double, 2>, 3> uvBefore{};
                        std::array<std::array<double, 2>, 3> uvAfter{};
                        for (std::size_t corner = 0; corner < 3; ++corner) {
                            const std::uint32_t vertex = m_triangles[triangle][corner];
                            uvBefore[corner] = GetUv(vertex);
                            uvAfter[corner] = m_positionOf[vertex] == from ? GetPlannedUv(plan, vertex) : uvBefore[corner];
                        }
                        const double uvAreaBefore = GetSignedUvArea2(uvBefore[0], uvBefore[1], uvBefore[2]);
                        const double uvAreaAfter = GetSignedUvArea2(uvAfter[0], uvAfter[1], uvAfter[2]);
                        if (uvAreaBefore != 0.0 && ((uvAreaBefore > 0.0) != (uvAreaAfter > 0.0) || std::fabs(uvAreaAfter) <= std::fabs(uvAreaBefore) * kMinAreaRatio)) {
                            return false;
                        }
                    }
                }
                // 写す先の頂点を決める（足す頂点は、ここで作る）。UV の二次誤差は、写す先の頂点に足す
                for (std::size_t entry = 0; entry < plan.m_targetCount; ++entry) {
                    WedgeTarget& wedge = plan.m_targets[entry];
                    if (wedge.m_to == kNone) {
                        wedge.m_to = AddVertex(wedge.m_source, wedge.m_normalSource, wedge.m_uv, wedge.m_from, wedge.m_extrapolation);
                    }
                    else if (m_isUvMode) {
                        const UvQuadric inherited = m_uvQuadrics[wedge.m_from];
                        m_uvQuadrics[wedge.m_to].Add(inherited);
                    }
                }
                // 当てる: u の頂点を写す先の頂点に替え、辺を共有する三角形を消す
                for (std::uint32_t index = m_triangleOffsets[from]; index < m_triangleOffsets[from + 1]; ++index) {
                    const std::uint32_t triangle = m_trianglesAround[index];
                    if (TriangleContainsPosition(triangle, to)) {
                        m_isTriangleAlive[triangle] = false;
                        --m_aliveTriangleCount;
                        continue;
                    }
                    for (std::uint32_t& vertex : m_triangles[triangle]) {
                        if (m_positionOf[vertex] != from) {
                            continue;
                        }
                        for (std::size_t entry = 0; entry < plan.m_targetCount; ++entry) {
                            if (plan.m_targets[entry].m_from == vertex) {
                                vertex = plan.m_targets[entry].m_to;
                                break;
                            }
                        }
                    }
                }
                m_quadrics[to].Add(m_quadrics[from]);
                m_isPositionAlive[from] = false;
                // この回しでは、u と v と u の隣を、もう縮めない（まわりの三角形と誤差が変わったため）
                isTouched[from] = true;
                isTouched[to] = true;
                for (std::uint32_t index = m_neighborOffsets[from]; index < m_neighborOffsets[from + 1]; ++index) {
                    isTouched[m_neighbors[index]] = true;
                }
                return true;
            }

            std::span<const VertexPositionNormalTexture> m_vertices;
            std::size_t m_subMeshCount = 0;
            bool m_isUvMode = false;                     ///< 継ぎ目を動かし、UV のずれを数えるか（MeshSimplifyOptions::m_canMoveSeams で、使う頂点の UV が全部有限）
            double m_uvWeightSquared = 0.0;              ///< UV の重みの 2 乗（UV のずれの 2 乗の平均に掛ける）
            double m_maxUvExtrapolation = 0.0;           ///< 足す頂点の UV が、島の範囲から出てよい距離（UV の単位。MeshSimplifyOptions::m_maxUvExtrapolation）
            bool m_shouldClampUvToIsland = false;        ///< 出てよい距離を超えるとき、UV を島の範囲の側へ寄せるか（MeshSimplifyOptions::m_shouldClampUvToIsland）
            std::vector<std::uint32_t> m_canonical;      ///< 頂点 → 同じ値の頂点のうち番号の一番小さい頂点
            std::vector<std::uint32_t> m_positionOf;     ///< 頂点（足した頂点も）→ 位置の組
            std::vector<std::uint32_t> m_positionVertex; ///< 位置の組 → 代表の頂点
            std::vector<Position> m_positions;           ///< 位置の組の位置（境界の箱の対角線で割った空間）
            std::vector<bool> m_isPositionAlive;
            std::vector<Quadric> m_quadrics;
            std::vector<std::uint32_t> m_vertexIslands;               ///< 頂点（足した頂点も）→ 島の番号（BuildVertexIslands。継ぎ目を動かすときだけ）
            std::vector<double> m_vertexExtrapolations;               ///< 頂点（足した頂点も）→ UV が元の島の範囲から出た距離の合計（元の頂点は 0。継ぎ目を動かすときだけ）
            std::vector<UvQuadric> m_uvQuadrics;                      ///< 頂点（足した頂点も）→ UV のずれの二次誤差（UV のずれを数えるときだけ）
            std::vector<VertexPositionNormalTexture> m_addedVertices; ///< 縮めで足した頂点（番号は元の頂点の数から続く）
            std::vector<std::uint32_t> m_addedSources;                ///< 足した頂点 → 位置（とスキンの重み・輪郭線の倍率）を写した元の頂点
            std::vector<std::array<std::uint32_t, 3>> m_triangles;    ///< 三角形（頂点の番号。同じ値の頂点はまとめた番号）
            std::vector<std::uint32_t> m_triangleSubMesh;
            std::vector<bool> m_isTriangleAlive;
            std::vector<std::size_t> m_subMeshFirstTriangle; ///< サブメッシュ → 最初の三角形（数 + 1）
            std::size_t m_aliveTriangleCount = 0;
            double m_maxAppliedError = 0.0;
            // 回しごとに作り直す物
            std::vector<HalfEdge> m_halfEdges;
            std::vector<std::array<std::uint32_t, 2>> m_edges; ///< 辺 → 半辺の範囲 [最初, 終わり)
            std::vector<EdgeKind> m_edgeKinds;
            std::vector<VertexKind> m_kinds;
            std::vector<std::uint32_t> m_neighborOffsets;
            std::vector<std::uint32_t> m_neighbors;
            std::vector<std::uint32_t> m_triangleOffsets;
            std::vector<std::uint32_t> m_trianglesAround;
        };
    } // namespace

    std::optional<MeshSimplifyResult> SimplifyMeshIndices(std::span<const VertexPositionNormalTexture> vertices, std::span<const std::uint32_t> indices,
        std::span<const SubMesh> subMeshes, const MeshSimplifyOptions& options) {
        if (!IsValidInput(vertices, indices, subMeshes)) {
            return std::nullopt;
        }
        Simplifier simplifier(vertices, indices, subMeshes, ToUvSettings(options));
        const std::size_t triangleCount = simplifier.GetAliveTriangleCount();
        const double ratio = std::isfinite(options.m_targetRatio) ? std::clamp(static_cast<double>(options.m_targetRatio), 0.0, 1.0) : 1.0;
        const std::size_t target = options.m_targetTriangleCount > 0 ? std::min<std::size_t>(options.m_targetTriangleCount, triangleCount)
                                                                     : static_cast<std::size_t>(std::floor(static_cast<double>(triangleCount) * ratio));
        const double maxError = std::isnan(options.m_maxError) ? 0.0 : static_cast<double>(options.m_maxError);
        simplifier.Run(target, maxError);
        return simplifier.BuildResult(subMeshes);
    }

    std::optional<MeshSourceData> TrySimplifyMesh(const MeshSourceData& source, const MeshSimplifyOptions& options) {
        if (source.m_morphs != nullptr) {
            return std::nullopt;
        }
        const std::optional<MeshSimplifyResult> simplified = SimplifyMeshIndices(source.m_vertices, source.m_indices, source.m_subMeshes, options);
        if (!simplified.has_value()) {
            return std::nullopt;
        }
        // 残った頂点を元の順に詰め、足した頂点を後ろに続ける（足した頂点の輪郭線の倍率とスキンの重みは、位置を写した元の頂点の物）
        const std::size_t originalCount = source.m_vertices.size();
        std::vector<std::uint32_t> remap(originalCount + simplified->m_addedVertices.size(), kNone);
        for (const std::uint32_t index : simplified->m_indices) {
            remap[index] = 0;
        }
        MeshSourceData result;
        std::uint32_t next = 0;
        for (std::size_t vertex = 0; vertex < remap.size(); ++vertex) {
            if (remap[vertex] == kNone) {
                continue;
            }
            remap[vertex] = next++;
            const bool isAdded = vertex >= originalCount;
            const std::size_t attributeSource = isAdded ? simplified->m_addedVertexSources[vertex - originalCount] : vertex;
            result.m_vertices.push_back(isAdded ? simplified->m_addedVertices[vertex - originalCount] : source.m_vertices[vertex]);
            if (!source.m_outlineScales.empty()) {
                result.m_outlineScales.push_back(source.m_outlineScales[attributeSource]);
            }
            if (!source.m_skinWeights.empty()) {
                result.m_skinWeights.push_back(source.m_skinWeights[attributeSource]);
            }
        }
        result.m_indices.reserve(simplified->m_indices.size());
        for (const std::uint32_t index : simplified->m_indices) {
            result.m_indices.push_back(remap[index]);
        }
        result.m_subMeshes = simplified->m_subMeshes;
        result.m_skeleton = source.m_skeleton;
        result.m_physics = source.m_physics;
        return result;
    }
} // namespace Engine
