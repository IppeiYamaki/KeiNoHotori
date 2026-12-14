#pragma once

#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class Component;
    class Scene;

    /// @brief 固定ステップの剛体の物理。Rigidbody を重力と速度で動かし、角速度で回し、Collider の重なりを接点ごとに解いて
    ///        （押し戻し、摩擦、跳ね返り、転がりの抵抗）、衝突と Trigger のコールバックを呼ぶ。
    /// @note  World が持ち、固定ステップごとに Scene::FixedUpdate の直後に Step を呼ぶ（Update より前なので、Update で結果を読める）。
    ///        持つのは設定だけで、Scene をまたぐ状態は持たない（前の固定ステップで接触していた組、温めた始めの衝撃、前に見た重力は、Scene の ContactTable が持つ）。
    ///        Scene を走査せず、型ごとの登録簿（Scene::GetComponents）を読む。
    ///        組は、Rigidbody のある Collider × すべての Collider を調べる（静的な Collider が多くても、静的どうしの組は調べない）。
    class PhysicsSystem final {
    public:
        /// @brief 1 固定ステップ進める。
        /// @param scene          今の Scene
        /// @param fixedDeltaTime 固定ステップの間隔（秒。0 より大きい）
        /// @note  流れ:
        ///        1. 物理で動かす Rigidbody（Kinematic でなく、位置を設定できる物）の重心と慣性を、同じ GameObject の Trigger でない Collider の形から作り、
        ///           起きている物に重力と減衰をかける（速度は重心の速度）。Kinematic の物は、前の固定ステップからの位置と回転の変わりから速さを出す。
        ///        2. 起きている物の形を、その速度と角速度で 1 固定ステップ進めた形にして、重なりを調べる（その形で重なる組は、この固定ステップで当たる。
        ///           眠っている物のうち重力を受ける物は、重力で 1 固定ステップ落とした形で調べる）。
        ///           少なくとも一方が物理で動かす物で、どちらも Trigger でない組は、接点の組（TryGetContactManifold）を求めて解く。
        ///        3. 接点ごとの衝撃で速度を解き（逐次の衝撃。前の固定ステップの衝撃から温めて始める。離れていた接点は触れるまで近づき、
        ///           触れていた接点は近づかない）、その速度で位置と回転を進めてから、残っためり込みが SetAllowedPenetration の量を超える分を、
        ///           位置と回転で押し戻す（押し戻しで速度は増えない）。
        ///           静的な Collider と Kinematic の物は動かさず、相手だけを動かす。静的な Collider との接触を後に解く（床や壁を優先する）。
        ///        4. 止まった物を眠らせ（接触でつながった物ごと）、Transform と速度へ書き戻してから、コールバックを呼ぶ。
        ///        物理の対象は、OnStart が済んで動いている Rigidbody と Collider のうち、取り除く予約も、自分の GameObject と祖先の破棄の予約も
        ///        されていないもの（予約した時点で外す）。親か祖先の大きさが 0 の軸を持ち、ワールドの位置からローカルの位置を逆算できない物体は、
        ///        その固定ステップでは動かさない（速度も変えない）。
        ///        調べるのは、少なくとも一方の GameObject に物理の対象の Rigidbody がある Collider の組のうち、同じ GameObject どうしでも、
        ///        祖先と子孫の関係でもないもの。
        ///        コールバック:
        ///        - 渡す接触の情報（接触点、法線、めり込み）は、2. で進めた形で調べたもの（TryGetContact と同じ 1 点。押し戻す前の値）。
        ///          衝撃（CollisionInfo::m_impulse）は、3. で解いた法線の衝撃の合計（解かなかった組は 0）。
        ///        - どちらかが Trigger の組には OnTriggerEnter / Exit、そうでない組には OnCollisionEnter / Stay / Exit を、
        ///          両方の GameObject の、この固定ステップより前から OnStart が済んで動いている Component に呼ぶ（この固定ステップの
        ///          コールバックの中で動き始めたものには、次の固定ステップから呼ぶ）。呼ぶ直前に確かめ直し、自分の GameObject の破棄の予約、
        ///          Component の取り除く予約をされたもの（前の Component のコールバックの中でされたものも含む）には呼ばない。
        ///          祖先だけが破棄の予約をされた GameObject には呼ぶ（その Collider は予約した時点で物理から外れるので、その後の固定ステップで Exit が来る。
        ///          それより前に親を付け替えて残れば、接触はそのまま続き、Exit の後に残ったときは、また Enter から始まる）。
        ///        - どの Component にも、Enter の後に Stay と Exit が来る。接触が続いている途中で動き始めた Component（追加された、有効に戻った）には、
        ///          次の固定ステップで Enter を呼ぶ（Trigger の組にも呼ぶ）。Enter を受けていない接触の Exit は呼ばない。
        ///        - 相手が破棄・無効になって接触が終わったときも、残った側に Exit を呼ぶ。自分の側が動いていなければ、自分には Exit を呼ばない。
        ///        - 重なっている間に Trigger かどうかが変わったら、前の種類の Exit と新しい種類の Enter を呼ぶ。
        ///        - 眠った物の接触も、重なっている間は Stay が続く。
        ///        - Exit をまとめて先に呼んでから、Enter と Stay を呼ぶ。組の順は、組の 2 つの Collider が初めて物理の対象になった順で決まり、
        ///          接触が続く間は変わらない。組ごとに、先に物理の対象になった Collider の GameObject、もう一方の GameObject の順に呼ぶ。
        ///        跳ね返りは、近づく速さが 1 m/s より速い接触だけ（遅い接触で弾み続けないように）。速く近づく物は、1 固定ステップ分の手前で跳ね返ることがある。
        void Step(Scene& scene, float fixedDeltaTime) const;

        /// @brief 重力の加速度（メートル毎秒毎秒。既定は下向きに 9.81）。有限でない値は受け付けない。変えると、次の固定ステップで眠った物を全部起こす。
        void SetGravity(const Vector3& gravity);
        [[nodiscard]] const Vector3& GetGravity() const { return m_gravity; }

        /// @brief 速さの上限（メートル毎秒。0 より大きい有限の値）。
        /// @note  固定ステップごとに、物理で動かす Rigidbody の速さ（コードで決めた速度も含む）を、向きを保ったままこれ以下にする。
        void SetMaxSpeed(float maxSpeed);
        [[nodiscard]] float GetMaxSpeed() const { return m_maxSpeed; }

        /// @brief 角速度の上限（ラジアン毎秒。0 より大きい有限の値。既定は 50）。SetMaxSpeed と同じく、軸を保ったままこれ以下にする。
        void SetMaxAngularSpeed(float maxAngularSpeed);
        [[nodiscard]] float GetMaxAngularSpeed() const { return m_maxAngularSpeed; }

        /// @brief 速度の解きと押し戻しを、接触の全体に繰り返す回数（1 以上。既定は 8）。
        /// @note  接点を 1 つずつ順に解くので、1 つを解くと隣の接点がまたずれる。回数が多いほど、積み重ねが沈みにくく、震えにくい
        ///        （前の固定ステップの衝撃から温めて始めるので、止まった積み重ねは、既定の回数で沈まない）。
        void SetSolverIterations(int solverIterations);
        [[nodiscard]] int GetSolverIterations() const { return m_solverIterations; }

        /// @brief 位置で押し戻さずに残してよいめり込み（メートル。0 より大きい有限の値。既定は 0.005）。これより深い分だけを、位置と回転で押し戻す。
        /// @note  止まった物は、ほぼ 0 から、この量までのめり込みで止まる（接触が続いているかは、重力で 1 固定ステップ進めた形で調べるので、
        ///        めり込みが 0 でも、載っている間は接触が続く）。物体がとても小さいゲームでは小さくする。ただし、座標の丸めの誤差（座標の大きさの
        ///        約 1000 万分の 1）より十分に大きくする。
        void SetAllowedPenetration(float allowedPenetration);
        [[nodiscard]] float GetAllowedPenetration() const { return m_allowedPenetration; }

        /// @brief component が物理の対象か（OnStart が済んで動いていて、取り除く予約も、自分の GameObject と祖先の破棄の予約もされていない）。
        /// @note  物理（この型）と問い合わせ（PhysicsQuery の TryRaycast と Overlap*）が、同じ条件で相手を選ぶための口。ほかの所からは使わない。
        [[nodiscard]] static bool IsInPhysics(const Component& component);

    private:
        Vector3 m_gravity = { 0.0f, -9.81f, 0.0f };
        float m_maxSpeed = 50.0f;
        float m_maxAngularSpeed = 50.0f;
        int m_solverIterations = 8;
        float m_allowedPenetration = 0.005f;
    };
} // namespace Engine
