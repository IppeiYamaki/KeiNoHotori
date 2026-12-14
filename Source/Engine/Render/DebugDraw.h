#pragma once

#if ENGINE_DEBUG_TOOLS

#include <array>
#include <cstddef>
#include <span>
#include <vector>

#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    /// @brief デバッグの線 1 本（ワールドの位置と色）。
    struct DebugLine final {
        Vector3 m_start;
        Vector3 m_end;
        Vector4 m_color; ///< RGBA（0〜1）。アルファは使わない（不透明で描く）
    };

    /// @brief デバッグの線を積む即時モードの API。積んだ線は、そのフレームに DebugLinePass が描き、描いた後に Application が消す。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。使う側も #if ENGINE_DEBUG_TOOLS で囲む。
    ///        Scene の中からは、Component::OnDebugDraw の引数か GetServices().GetDebugDraw() で使う。
    ///        線は OnDebugDraw か Update / LateUpdate で積む（FixedUpdate と物理のコールバックで積むと、
    ///        固定ステップが 0 回のフレームには出ず、2 回以上のフレームでは少しずつ違う位置で重なって出る）。
    ///        線は深度を見ずに、いつも手前に描く。何秒か残す機能はない（残したいときは、値を覚えておいて毎フレーム積む）。
    ///        1 フレームに積めるのは kMaxLineCount 本まで（超えた分は捨てる。警告は、最初に超えたときに 1 回だけ出す）。
    ///        描画の命令は出さない（D3D を知らない。描くのは DebugLinePass）。
    class DebugDraw final {
    public:
        /// @brief 1 フレームに積める線の数。
        static constexpr std::size_t kMaxLineCount = 65536;

        /// @brief 円 1 つを分ける数（Sphere と Capsule の円）。
        static constexpr int kCircleSegmentCount = 32;

        /// @brief 半円 1 つを分ける数（Capsule の両端）。
        static constexpr int kHalfCircleSegmentCount = kCircleSegmentCount / 2;

        DebugDraw() = default;
        DebugDraw(const DebugDraw&) = delete;
        DebugDraw& operator=(const DebugDraw&) = delete;

        /// @brief 線分を積む（1 本）。
        /// @param start 始点（ワールド）
        /// @param end   終点（ワールド）
        /// @param color 色（RGBA、0〜1。アルファは使わない）
        void Line(const Vector3& start, const Vector3& end, const Vector4& color);

        /// @brief origin から origin + direction までの線分を積む（1 本）。
        /// @param origin    始点（ワールド）
        /// @param direction 向きと長さ（正規化しない。長さがそのまま線の長さ）
        /// @param color     色（RGBA、0〜1。アルファは使わない）
        void Ray(const Vector3& origin, const Vector3& direction, const Vector4& color);

        /// @brief 軸にそろった箱を積む（12 本）。
        /// @param center      中心
        /// @param halfExtents 中心から各面までの距離（X / Y / Z ごと）
        /// @param color       色（RGBA、0〜1。アルファは使わない）
        void Box(const Vector3& center, const Vector3& halfExtents, const Vector4& color);

        /// @brief 1 辺が 1 で中心が原点の立方体（標準の立方体のメッシュと同じ）を、transform で変換した箱を積む（12 本）。
        /// @param transform 立方体を置く行列（向きと大きさを含んでよい。ワールド行列をそのまま渡せば、そのメッシュと重なる）
        /// @param color     色（RGBA、0〜1。アルファは使わない）
        void Box(const Matrix& transform, const Vector4& color);

        /// @brief 球を、ワールドの XY・YZ・ZX 面の 3 つの円で積む（各 kCircleSegmentCount 本）。
        /// @param center 中心（ワールド）
        /// @param radius 半径
        /// @param color  色（RGBA、0〜1。アルファは使わない）
        void Sphere(const Vector3& center, float radius, const Vector4& color);

        /// @brief カプセル（線分 [segmentStart, segmentEnd] を半径 radius で太らせた形）を積む。
        ///        両端の円 2 つ、側面の線 4 本、両端の半円 4 つ（CollisionShape::FromCapsule と同じ引数の並び）。
        /// @param segmentStart 線分の一方の端（ワールド）
        /// @param segmentEnd   線分のもう一方の端（ワールド）
        /// @param radius       半径
        /// @param color        色（RGBA、0〜1。アルファは使わない）
        /// @note  線分の長さがほぼ 0 なら、Sphere と同じ線を積む。
        void Capsule(const Vector3& segmentStart, const Vector3& segmentEnd, float radius, const Vector4& color);

        /// @brief transform の位置から、transform の X / Y / Z 軸の向きに長さ length の線を積む（3 本。X 赤、Y 緑、Z 青）。
        /// @param transform 位置と軸の向きを取る行列（ワールド行列など）
        /// @param length    線の長さ（行列の大きさによらない）
        /// @note  軸の向きは、行列の軸の長さを 1 にしたもの。長さが 0 の軸は積まない。
        void Axis(const Matrix& transform, float length);

        /// @brief XZ 面の正方形の格子を積む（2 × (divisionCount + 1) 本）。
        /// @param center        格子の中心
        /// @param size          格子の全体の幅（0 より大きい）
        /// @param divisionCount 1 辺を分ける数（1 以上）
        /// @param color         色（RGBA、0〜1。アルファは使わない）
        void Grid(const Vector3& center, float size, int divisionCount, const Vector4& color);

        /// @brief 線を積むかを切り替える。無効にすると、積んだ線も消す（無効の間は、線を積む関数が何もしない）。
        /// @param isEnabled 積むなら true
        void SetEnabled(bool isEnabled);

        /// @brief 線を積むか（既定は true）。
        /// @return 有効なら true
        [[nodiscard]] bool IsEnabled() const { return m_isEnabled; }

        /// @brief 積んだ線をすべて消す（容量は残す）。Application が描いた後に呼ぶ。
        void Clear();

        /// @brief 今のフレームに積んだ線（DebugLinePass が読む）。
        /// @return 積んだ順の線（次に線を積むか Clear するまで有効）
        [[nodiscard]] std::span<const DebugLine> GetLines() const { return m_lines; }

    private:
        /// @brief 長さ 1 で互いに直交する axisA と axisB が張る面に、center を中心とする半径 radius の円を積む。
        void AddCircle(const Vector3& center, const Vector3& axisA, const Vector3& axisB, float radius, const Vector4& color);

        /// @brief axisA の向きから axisB の向きへ回る半円（center + (axisA cos t + axisB sin t) radius、t は 0〜π）を積む。
        void AddHalfCircle(const Vector3& center, const Vector3& axisA, const Vector3& axisB, float radius, const Vector4& color);

        /// @brief 箱の 8 つの角（添字の bit 0 / 1 / 2 が X / Y / Z の正の側）から、12 本の辺を積む。
        void AddBoxEdges(const std::array<Vector3, 8>& corners, const Vector4& color);

        std::vector<DebugLine> m_lines;
        bool m_isEnabled = true;
        bool m_hasWarnedOverflow = false;
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
