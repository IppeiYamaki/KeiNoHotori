#pragma once

#include <array>
#include <cstddef>
#include <optional>

#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief 囲む球（中心と半径）。視錐台のカリングで、物を外すかを見るのに使う（DOD-2 の ①）。
    struct BoundingSphere final {
        Vector3 m_center;      ///< 中心（ワールドの空間）
        float m_radius = 0.0f; ///< 半径（0 以上）
    };

    /// @brief 視錐台の面 1 つ（法線 · 点 + m_distance が 0 以上の側が内側）。
    struct FrustumPlane final {
        Vector3 m_normal;        ///< 内側を向く、長さ 1 の法線
        float m_distance = 0.0f; ///< 原点からの符号付きの距離（法線の向きで測る）
    };

    /// @brief 視錐台（左・右・下・上・近い・遠いの 6 面）。視点（メインと編集用）と影の段ごとに、見えない物を外すのに使う（DOD-2 の ①）。
    /// @note  FW のコード（Hub の engine-math には入れていない。HUB-MOD-006）。面は、ビューと射影を掛けた行列の列から作る（行ベクトルに右から掛ける形
    ///        なので、クリップの成分 j は「点 × 列 j」。左手系で深度 0〜1 なので、近い面は z ≥ 0、遠い面は w − z ≥ 0）。透視投影でも平行投影でも同じ式。
    class Frustum final {
    public:
        static constexpr std::size_t kLeftPlane = 0;   ///< 左の面（w + x ≥ 0）
        static constexpr std::size_t kRightPlane = 1;  ///< 右の面（w − x ≥ 0）
        static constexpr std::size_t kBottomPlane = 2; ///< 下の面（w + y ≥ 0）
        static constexpr std::size_t kTopPlane = 3;    ///< 上の面（w − y ≥ 0）
        static constexpr std::size_t kNearPlane = 4;   ///< 近い面（z ≥ 0）
        static constexpr std::size_t kFarPlane = 5;    ///< 遠い面（w − z ≥ 0）
        static constexpr std::size_t kPlaneCount = 6;

        /// @brief ビューと射影を掛けた行列から作る。
        /// @param viewProjection ビューの行列 × 射影の行列（行ベクトルに右から掛ける形。左手系で深度 0〜1。CameraComponent::BuildView の
        ///                       m_view × m_projection や、影の段の光の行列）
        /// @return 要素に有限でない値がある、か、どれかの面の法線の長さが Math::kEpsilon 以下（行列がつぶれている）ときは std::nullopt
        [[nodiscard]] static std::optional<Frustum> TryFromViewProjection(const Matrix& viewProjection);

        /// @brief 球が視錐台と重なるか（どの面の外にも丸ごと出ていないか）。
        /// @param sphere 囲む球
        /// @return 外に丸ごと出ている面があれば false。中心か半径が有限でない、半径が負の球は、間違って消さないように true（見えている扱い）
        /// @note  6 面を 1 つずつ見るだけなので、角の外の球を「重なる」と答えることがある（消し損ねるだけで、見える物を消すことは無い）。
        [[nodiscard]] bool Intersects(const BoundingSphere& sphere) const;

        /// @brief 近い面を見ないで、球が視錐台と重なるか（影の段で使う。光の側の近い面の手前にある物も、段の中へ影を落とすため）。
        /// @param sphere 囲む球
        /// @return Intersects と同じ（近い面だけを見ない）
        [[nodiscard]] bool IntersectsIgnoringNearPlane(const BoundingSphere& sphere) const;

        /// @brief 面 index（kLeftPlane〜kFarPlane）。範囲の外はアサートで止め、近い面を返す。
        [[nodiscard]] const FrustumPlane& GetPlane(std::size_t index) const;

    private:
        /// @brief 球が、skipped でない面のどれかの外に丸ごと出ているか（skipped が kPlaneCount なら全部の面を見る）。
        [[nodiscard]] bool IsOutside(const BoundingSphere& sphere, std::size_t skipped) const;

        std::array<FrustumPlane, kPlaneCount> m_planes{};
    };

    /// @brief ローカルの境界の箱（Mesh::GetLocalBoundsMin/Max）と物の行列から、ワールドの囲む球を作る。
    /// @param localMin 箱の小さい隅（ローカルの空間）
    /// @param localMax 箱の大きい隅（ローカルの空間。localMin の成分以上）
    /// @param world    物のワールド行列（行ベクトルに右から掛ける形。行 0〜2 が軸、行 3 が位置）
    /// @return 中心は箱の中心をワールドへ写した点、半径は写した箱の中心から 8 隅までの距離の最大（親の拡大が軸にそろわない、ゆがんだ行列でも
    ///         隅を必ず包む）。値が有限でない、か、箱の隅が逆（min の成分が max より大きい）ときは、半径を +inf にする（カリングで消さない）
    /// @note  行列の 4 列目（射影の成分）は見ない（物の行列はアフィン）。
    [[nodiscard]] BoundingSphere MakeWorldBoundingSphere(const Vector3& localMin, const Vector3& localMax, const Matrix& world);
} // namespace Engine
