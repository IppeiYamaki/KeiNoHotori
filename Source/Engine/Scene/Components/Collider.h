#pragma once

#include <cstdint>

#include "Engine/Scene/Component.h"
#include "Engine/Scene/Physics/CollisionShape.h"
#include "Engine/Scene/Reflection/TypeBuilderFwd.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief 当たり判定の形（球・箱・カプセル）。PhysicsSystem が固定ステップごとに重なりを調べて押し戻し、
    ///        衝突と Trigger のコールバック（Component::OnCollisionEnter など）を、両方の GameObject の動いている Component に呼ぶ。
    /// @note  既定は大きさ 1 の箱（標準の立方体のメッシュと同じ大きさ）。形の向きと大きさは、GameObject のワールド行列（Transform）に合わせる。
    ///        同じ GameObject に物理の対象の Rigidbody（有効で OnStart が済んだもの。Kinematic も含む）が無ければ、静的なものとして扱う。
    ///        どちらも静的な組は調べない。同じ GameObject どうしと、祖先と子孫の関係にある GameObject どうしの Collider も調べない。
    ///        親や祖先にしか Rigidbody が無い子の GameObject の Collider も静的として扱う（親と一緒に動いても、静的な Collider や Trigger との組は調べない）。
    ///        Rigidbody で動かす物体の形をずらすときは SetCenter を使い、形を組み合わせるときは、同じ GameObject に Collider を複数付ける。
    ///        どちらも Trigger でない組が重なったら、物理で動く（Kinematic でない Rigidbody がある）側を押し戻す。静的な Collider は押し戻されない。
    ///        箱の Collider を隙間なく並べた床では、滑る箱の物体が継ぎ目で止まることがある（重なりの浅い、隣の箱の横の面から押し戻すため）。
    ///        床は 1 つの箱にするか、滑らせる物体は球かカプセルにする。
    ///        ENGINE_DEBUG_TOOLS のときは、ワールドでの形（BuildWorldShape）を毎フレーム線で描く（OnDebugDraw）。色は種類で分ける:
    ///        Trigger は赤紫、静的は灰、物理で動くものは緑（眠っている間は暗い緑）、Kinematic は水色（Trigger を優先する）。
    class Collider final : public Component {
    public:
        Collider();
        ~Collider() override;

        /// @brief 欄の表（形、半径・大きさ・高さ（今の形の物だけを出す）、中心、Trigger。インスペクター、コードとしてコピー、保存に使う。エンジン化の E1）。
        static void Describe(TypeBuilder<Collider>& t);

        /// @brief 球にする。
        /// @param radius 半径（0 より大きい。ワールド行列の軸の長さの最大のものを掛ける）
        void SetSphere(float radius);

        /// @brief 箱にする。
        /// @param size 全体の大きさ（各成分が 0 より大きい。ワールド行列の軸の長さを成分ごとに掛ける）
        void SetBox(const Vector3& size);

        /// @brief カプセルにする（ローカルの Y 軸の向き）。
        /// @param radius 半径（0 より大きい。ワールド行列の X 軸と Z 軸の長さの大きいほうを掛ける）
        /// @param height 両端の半球を含む高さ（0 以上。ワールド行列の Y 軸の長さを掛ける）。
        ///               掛けた後の高さが、掛けた後の半径の 2 倍以下なら、球と同じ形になる
        void SetCapsule(float radius, float height);

        /// @brief 形の種類。
        [[nodiscard]] CollisionShapeType GetShapeType() const { return m_shapeType; }

        /// @brief 球とカプセルの半径（形を決めたときの値。Transform の大きさを掛ける前）。
        [[nodiscard]] float GetRadius() const { return m_radius; }

        /// @brief 箱の全体の大きさ（Transform の大きさを掛ける前）。
        [[nodiscard]] const Vector3& GetSize() const { return m_size; }

        /// @brief カプセルの高さ（両端の半球を含む。Transform の大きさを掛ける前）。
        [[nodiscard]] float GetHeight() const { return m_height; }

        /// @brief 形の中心（GameObject のローカルの位置。ワールド行列で変換する）。
        void SetCenter(const Vector3& center);
        [[nodiscard]] const Vector3& GetCenter() const { return m_center; }

        /// @brief 摩擦の係数（0 以上の有限の値。既定は 0.5）。組の係数は、2 つの係数の積の平方根（どちらかが 0 なら滑る）。
        /// @note  坂の角度 θ で tan θ が係数より小さければ、物は滑らずに止まる（転がる形なら転がる）。
        void SetFriction(float friction);
        [[nodiscard]] float GetFriction() const { return m_friction; }

        /// @brief 跳ね返りの係数（0 以上 1 以下。既定は 0）。組の係数は、2 つの大きいほう。近づく速さが 1 m/s より遅い接触では跳ね返らない。
        void SetBounciness(float bounciness);
        [[nodiscard]] float GetBounciness() const { return m_bounciness; }

        /// @brief 転がりの抵抗の係数（0 以上の有限の値。既定は 0.01）。組の係数は、2 つの係数の積の平方根。
        /// @note  接触している間、法線のまわり以外の回りを遅くする（平らな床を転がる球が、いつか止まる）。強さは 係数 × 押す力 × 物理で動かす側の重心から接点までの長さ。
        void SetRollingFriction(float rollingFriction);
        [[nodiscard]] float GetRollingFriction() const { return m_rollingFriction; }

        /// @brief Trigger にするか。どちらかが Trigger の組は、押し戻さず、OnCollision の代わりに OnTriggerEnter / Exit を呼ぶ。
        /// @note  重なっている間に切り替えて、組が Trigger の組かどうかが変わったとき（相手が Trigger でないとき）は、
        ///        次の固定ステップで、前の種類の Exit と新しい種類の Enter を呼ぶ。相手も Trigger なら、何も呼ばない。
        void SetTrigger(bool isTrigger);
        [[nodiscard]] bool IsTrigger() const { return m_isTrigger; }

        /// @brief 今の Transform のワールド行列から、ワールドでの形を作る（PhysicsSystem が固定ステップごとに呼ぶ）。
        /// @return ワールドでの形
        /// @note  向きはワールド行列の軸から作るので、親の反転（負の大きさ）も見た目どおりになる。
        ///        親の回転と、軸ごとに違う大きさが重なって、行列がゆがんでいるとき:
        ///        - 箱は、見た目の形を囲む箱に大きくする
        ///        - 球とカプセルの半径は、軸の長さから決めるので近似になる
        [[nodiscard]] CollisionShape BuildWorldShape() const;

    private:
        friend class PhysicsSystem;

        /// @brief 同じ GameObject の Rigidbody が眠っていれば起こし、値が変わった印を付ける（形や値が変わったとき。静的な Collider なら、
        ///        次の固定ステップで、触れている物を PhysicsSystem が起こす）。
        void WakeAttachedBody();

#if ENGINE_DEBUG_TOOLS
        /// @brief 今の形と寸法を、今の形のセッターの 1 行にする（形で呼ぶセッターが変わるので、欄の表では書けない。中心、摩擦、跳ね返り、転がりの抵抗、
        ///        Trigger の行は欄の表が出す。今の形で使わない寸法は行にしない。エンジン化の E1）。
        [[nodiscard]] DebugCode BuildDebugCode() const override;

        /// @brief ワールドでの形（BuildWorldShape）を、種類ごとの色の線で積む。
        void OnDebugDraw(DebugDraw& draw) const override;
#endif

        CollisionShapeType m_shapeType = CollisionShapeType::Box;
        Vector3 m_size = Vector3::One();
        Vector3 m_center;
        float m_radius = 0.5f;
        float m_height = 1.0f;
        float m_friction = 0.5f;
        float m_bounciness = 0.0f;
        float m_rollingFriction = 0.01f;
        std::uint32_t m_contactId = 0; ///< 接触の組の表で使う番号（0 はまだ付けていない）。PhysicsSystem が付ける
        bool m_isTrigger = false;
        bool m_hasChangedValues = false; ///< 前の固定ステップから、形や値が変わったか（PhysicsSystem が読んで戻す）
    };
} // namespace Engine
