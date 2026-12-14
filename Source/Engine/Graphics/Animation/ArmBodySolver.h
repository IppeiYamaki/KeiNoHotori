#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "Engine/Graphics/Animation/ModelBodyColliders.h"
#include "Engine/Utility/Math/Quaternion.h"

namespace Engine {
    class ModelPose;
    class ModelSkeleton;

    /// @brief 腕を体から出す押し出しの効く時（Animator の欄）。
    enum class ArmBodyPushMode : std::uint8_t {
        Auto,   ///< 今のモーションに、人型の骨で移したトラックがあるときだけ（既定。体の形の違う元から移した動きにだけ効く）
        Always, ///< いつも（体の当たりの表があれば）
        Off,    ///< しない
    };

    /// @brief 腕を体の当たりから外へ逃がす押し出しの、物ごとの状態と計算（d3d12 を含まず、ログを出さない）。
    /// @note  手順: 腕の線分（上腕は付け根から 3 割を除く、前腕、手）と体の当たり（胴のカプセルと出っ張りの球）の、いちばん深い食い込みを求め、
    ///        肩（上腕の根）を中心に、その点を当たりから離れる向きへ食い込みの分だけ動かす回転を、上腕に掛ける（最大 3 回くり返す。肘と手首はそのまま）。
    ///        補正は、上腕のポーズの回転の後ろに掛ける回転として覚える。増える向きはすぐ当て、減る向きは時定数 0.025 秒で緩める（約 0.1 秒で 0 に近づき、
    ///        0.05 度より小さくなれば 0）。補正の角度は 45 度まで。動かしたポーズは、呼ぶ側が Evaluate し直す。
    ///        モーションが上腕のポーズを書き直さなかったフレーム（止めている間など）は、前のフレームに書いた補正を重ねない（覚えた元の回転に掛け直す）。
    class ArmBodySolver final {
    public:
        /// @brief 状態を捨てる（補正を 0 にする。ポーズは戻さない）。
        void Reset();

        /// @brief 腕を体から出す（ポーズは Evaluate の後。上腕のポーズの回転を書き直す）。
        /// @param skeleton     骨の表（体の当たりの表を作った骨の表）
        /// @param colliders    体の当たりの表
        /// @param pose         骨のポーズ（Evaluate の後の行列を読み、上腕のポーズを書く）
        /// @param deltaSeconds 経った時間（秒。0 以下か有限でなければ、補正を緩めない）
        /// @param margin       腕と体の間に空ける幅（m。0 以上）
        /// @return 上腕のポーズを書き直したか（書き直したら、呼ぶ側が Evaluate し直す）
        bool Update(const ModelSkeleton& skeleton, const ModelBodyColliders& colliders, ModelPose& pose, float deltaSeconds, float margin);

        /// @brief 前のフレームに書いた補正をポーズから外し、状態を捨てる（押し出しが効かなくなったとき。ポーズがまだ書いた回転のままの腕だけ、
        ///        覚えた元の回転に戻す。モーションが書き直した腕には触らない）。
        /// @param skeleton 骨の表（Update に渡した物と同じ骨の表）
        /// @param pose     骨のポーズ
        /// @return 上腕のポーズを書き直したか（書き直したら、呼ぶ側が Evaluate し直す）
        bool Restore(const ModelSkeleton& skeleton, ModelPose& pose);

        /// @brief 今の補正の角度（度。インスペクターの読むだけの欄）。
        [[nodiscard]] float GetCorrectionDegrees(BodyArmSide side) const;

        /// @brief 補正の残っている腕があるか（止めている間も、緩める間は毎フレーム呼ぶため）。
        [[nodiscard]] bool HasCorrection() const;

    private:
        struct ArmState final {
            Quaternion m_correction = Quaternion::Identity();      ///< 上腕のポーズの回転の後ろに掛ける補正
            Quaternion m_baseRotation = Quaternion::Identity();    ///< 補正を掛ける前のポーズの回転（前のフレームに覚えた物）
            Quaternion m_writtenRotation = Quaternion::Identity(); ///< 前のフレームにポーズに書いた回転
            std::uint32_t m_upperArm = 0;                          ///< 書いた上腕の骨の番号
            bool m_hasWritten = false;                             ///< 前のフレームに書いたか
        };

        std::array<ArmState, static_cast<std::size_t>(BodyArmSide::Count)> m_arms;
    };
} // namespace Engine
