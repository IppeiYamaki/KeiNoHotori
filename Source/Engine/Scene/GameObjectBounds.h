#pragma once

#include <limits>
#include <optional>

#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class GameObject;

    /// @brief ワールドの軸にそろった箱（TryAddMeshWorldBounds が広げる。何も入れていない間は、最小が最大より大きい）。
    struct MeshWorldBounds {
        Vector3 m_min = Vector3(std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max());          ///< 成分ごとの最小
        Vector3 m_max = Vector3(std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest()); ///< 成分ごとの最大
        /// @brief 写した隅がどれも有限だったか（NaN の隅は std::min と std::max が落とすので、箱とは別に覚える）。
        bool m_isFinite = true;
    };

    /// @brief object と子孫の、動いている MeshRenderer の Mesh のローカルの境界の箱の 8 隅を、それぞれのワールド行列で写して bounds に合わせる
    ///        （8c-2c で SceneViewCameraController の中から外へ出した。選んだ物へ寄る球と、Debug のギズモの中心が使う）。
    /// @param object 見る GameObject（子孫も辿る）
    /// @param bounds 広げる箱（入力と出力を兼ねる）
    /// @return 1 つでも合わせたら true
    /// @note  止まっている MeshRenderer、Mesh の無い物、作る前の Mesh は入れない（描かれないため）。回した物も囲めるように 8 隅を写すので、
    ///        写した箱は元の形より大きくなることがある。Mesh の境界の箱は休みの姿勢の頂点の値（骨とモーフで動く物は少しずれる）。
    [[nodiscard]] bool TryAddMeshWorldBounds(const GameObject& object, MeshWorldBounds& bounds);

    /// @brief object と子孫の Mesh の境界の箱（TryAddMeshWorldBounds）の中心。
    /// @return 箱が無いか、有限でない隅があれば std::nullopt（知らせは出さない。毎フレーム呼んでよい）
    [[nodiscard]] std::optional<Vector3> TryComputeMeshWorldCenter(const GameObject& object);
} // namespace Engine
