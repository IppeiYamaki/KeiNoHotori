#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class ModelPose;
    class ModelSkeleton;
    class ModelSpringBones;

    /// @brief 揺れものの調整の倍率（Animator の欄。作者の値に掛ける。9 の段の 9m3 の ③）。
    struct SpringBoneTuning final {
        float m_stiffnessScale = 1.0f; ///< 硬さの倍率（0 以上）
        float m_gravityScale = 1.0f;   ///< 重力の倍率（0 以上）
        float m_dragScale = 1.0f;      ///< 抵抗の倍率（0 以上。掛けた値は 0〜1 に収める）
    };

    /// @brief 揺れもの（VRM の SpringBone）の、物ごとの状態と計算（9 の段の 9m3 の ③。d3d12 を含まず、ログを出さない）。
    /// @note  VRM 0.x の揺れものの手順: 尾の位置を、前のフレームからの惰性（1 − 抵抗）、元の向きへ戻す力（硬さ × 時間）、重力（向き × 強さ × 時間）で進め、
    ///        骨の長さに戻し、当たり（球と、VRM 1.0 のカプセル。カプセルは線分の最も近い点から。9m8b）から押し出して、骨を尾へ向ける。ワールドで計算するので、物を動かすと揺れる。center の骨のある鎖は、尾をその骨の空間で
    ///        持つ（center と一緒に動く分は揺れない）。1 フレームを 1/60 秒以下の刻みに分ける（推測: 60 Hz と 144 Hz で揺れ方を近くする。刻みは 8 まで）。
    ///        関節の頭が 1 フレームで 1 m より大きく動いたら、置き直す（揺れを捨てる）。結果は ModelPose::SetModelMatrix で関節の骨の行列に置く
    ///        （ポーズ（GetLocal）には書かない。次の Evaluate で計算し直される）。関節の回転の元は、骨の休みのローカルの回転（関節の骨に当たる
    ///        モーションのトラックは使わない）。物の大きさは 1 の前提（推測: 大きさのある物は、長さと当たりが合わない）。
    ///        関節でない骨のうち、関節の骨を祖先に持つ物（VRM 1.0 の尾のノードと、間のノードと、その子孫。9m8b）は、いちばん近い関節の祖先に、
    ///        Evaluate の後の相対の姿勢のまま付いて行く（その骨の行列もポーズに置く。0.x は関節の子孫が全部関節なので、置く物は変わらない）。
    class SpringBoneSolver final {
    public:
        SpringBoneSolver() = default;
        SpringBoneSolver(const SpringBoneSolver&) = delete; ///< 揺れものの表を指す印（m_springs）を持つので、写さない
        SpringBoneSolver& operator=(const SpringBoneSolver&) = delete;
        SpringBoneSolver(SpringBoneSolver&&) noexcept = default;
        SpringBoneSolver& operator=(SpringBoneSolver&&) noexcept = default;
        ~SpringBoneSolver() = default;

        /// @brief 状態を捨てる（次の Update で、今の姿勢から置き直す）。
        void Reset() { m_isInitialized = false; }

        /// @brief 揺れものを進めて、関節の骨の行列をポーズに置く（ポーズは Evaluate の後。スキンの行を書く前に呼ぶ）。
        /// @param skeleton     骨の表（一般の骨の表。表を作った骨の表と同じ骨の数）
        /// @param springs      揺れものの表
        /// @param pose         骨のポーズ（Evaluate の後の行列を読み、関節の骨の行列を置く）
        /// @param objectWorld  物のワールドの行列（行ベクトル）
        /// @param deltaSeconds 経った時間（秒。0 以下なら進めずに、今の尾へ向けるだけ）
        /// @param tuning       調整の倍率
        void Update(const ModelSkeleton& skeleton, const ModelSpringBones& springs, ModelPose& pose, const Matrix& objectWorld, float deltaSeconds, const SpringBoneTuning& tuning);

        /// @brief 状態があるか（最初の Update と、Reset の後は false）。
        [[nodiscard]] bool IsInitialized() const { return m_isInitialized; }

        /// @brief 関節ごとの頭と尾のワールドの位置（前の Update の結果。デバッグの線用。関節の表の順）。
        [[nodiscard]] std::span<const Vector3> GetHeadPositions() const { return m_worldHeads; }
        [[nodiscard]] std::span<const Vector3> GetTailPositions() const { return m_worldTails; }

    private:
        struct JointState final {
            Vector3 m_currentTail;  ///< 今の尾（ワールドか、center の骨の空間）
            Vector3 m_previousTail; ///< 前の尾（同じ空間）
            float m_length = 0.0f;  ///< 頭から尾の長さ（m。置き直すときに決める）
        };

        std::vector<JointState> m_joints;
        std::vector<Vector3> m_worldHeads;
        std::vector<Vector3> m_worldTails;
        /// @brief 1 つの関節が当たりを見るときの、当たりのワールドの形（作業用。9m8b）。
        struct ColliderShape final {
            Vector3 m_start;          ///< 球の中心か、カプセルの始めの端
            Vector3 m_end;            ///< カプセルの終わりの端（球は m_start と同じ）
            float m_radius = 0.0f;    ///< 半径（m）
            bool m_isCapsule = false; ///< カプセルか
        };

        std::vector<Matrix> m_updatedModels;         ///< 骨ごとの、このフレームに置いた行列（作業用）
        std::vector<bool> m_isUpdated;               ///< 骨ごとの、このフレームに置いたか（作業用）
        std::vector<std::int32_t> m_jointAncestors;  ///< 骨ごとの、関節でない骨の、いちばん近い関節の骨の祖先（-1 は無し。関節の骨も -1。表が変わった時に作る。9m8b）
        std::vector<ColliderShape> m_colliderShapes; ///< 今の関節が見る当たりの形（作業用）
        const ModelSpringBones* m_springs = nullptr;
        bool m_isInitialized = false;
    };
} // namespace Engine
