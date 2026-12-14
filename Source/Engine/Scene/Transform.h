#pragma once

#include <cstddef>
#include <span>
#include <vector>

#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class GameObject;

    /// @brief 位置・回転・大きさと、親子関係。GameObject の固定メンバで、Component ではない（FW12-ARC-003）。
    /// @note  親子関係を知るのは Transform だけ。ワールド行列は、読まれたときに変更があれば計算し直す。
    ///        ワールドの値は「自分の変換の後に親の変換」を重ねたもの（world = local * parentWorld）。
    class Transform final {
    public:
        /// @param gameObject 自分を持つ GameObject（借用）
        explicit Transform(GameObject& gameObject);

        /// @brief 親から外れ、子は親のない状態にする（Scene の中では子も一緒に破棄されるので、子が残ることはない）。
        ~Transform();

        Transform(const Transform&) = delete;
        Transform& operator=(const Transform&) = delete;

        //============================================================
        // ローカル（親から見た値）
        //============================================================

        [[nodiscard]] const Vector3& GetLocalPosition() const { return m_localPosition; }
        [[nodiscard]] const Quaternion& GetLocalRotation() const { return m_localRotation; }
        [[nodiscard]] const Vector3& GetLocalScale() const { return m_localScale; }

        void SetLocalPosition(const Vector3& position);
        void SetLocalRotation(const Quaternion& rotation);
        void SetLocalScale(const Vector3& scale);

        //============================================================
        // ワールド
        //============================================================

        /// @brief ワールド行列。親を辿って、変更があったときだけ計算し直す。
        [[nodiscard]] const Matrix& GetWorldMatrix() const;

        /// @brief ワールドの位置。
        [[nodiscard]] Vector3 GetWorldPosition() const;

        /// @brief ワールドの回転（自分と祖先の回転を重ねたもの。大きさの影響を受けない）。
        [[nodiscard]] Quaternion GetWorldRotation() const;

        /// @brief ワールドの大きさ（ワールド行列の各軸の長さ。符号は付かない）。
        /// @note  回転した親が軸ごとに違う大きさを持つと、変換はゆがみを含むので、この値は近似になる。
        [[nodiscard]] Vector3 GetWorldScale() const;

        /// @brief ワールドの位置が position になるように、ローカルの位置を設定する。
        /// @note  親の大きさが 0 の軸があって逆算できないときは、何も変えない。
        void SetWorldPosition(const Vector3& position);

        /// @brief ワールドの位置を設定できるか（親の大きさが 0 の軸を持つと、ローカルの位置を逆算できない）。
        /// @note  SetWorldPosition と同じ逆行列を使う。祖先の大きさに 0 の軸があると、掛け合わせた行列は丸めの誤差だけの軸を持ち、
        ///        逆行列を求められるとされることがあるので、祖先の大きさも調べる。とても小さい大きさで逆行列が有限でなくなるときも、逆算できないとする。
        ///        PhysicsSystem（積分と押し戻しで動かす物体）とギズモ（移動）が、位置を書く前に見る。
        [[nodiscard]] bool CanSetWorldPosition() const;

        /// @brief SetWorldPosition で書き、書いた後のローカルの位置が有限でなければ、元に戻す。
        /// @return 書いた後のローカルの位置が有限でなければ、元に戻して false。親の逆行列が無くて何も変えなかったときも true を返す
        /// @note  祖先の大きさに 0 の軸があると、何も変えずに true になるか、とても大きな有限の位置を書いて true になる。
        ///        書けるかは、先に CanSetWorldPosition で見る。
        bool TrySetWorldPosition(const Vector3& position);

        /// @brief ワールドの回転が rotation になるように、ローカルの回転を設定する。
        void SetWorldRotation(const Quaternion& rotation);

        /// @brief ワールドでの前（ローカルの +Z をワールドの回転で回した向き）。長さは 1。
        /// @note  3 つの向き（Forward、Right、Up）はワールドの回転から作るので、親の大きさに関係なく直交する。
        [[nodiscard]] Vector3 Forward() const;

        /// @brief ワールドでの右（ローカルの +X をワールドの回転で回した向き）。長さは 1。
        [[nodiscard]] Vector3 Right() const;

        /// @brief ワールドでの上（ローカルの +Y をワールドの回転で回した向き）。長さは 1。
        [[nodiscard]] Vector3 Up() const;

        /// @brief 前（+Z）が target を向くように、ワールドの回転を設定する。
        /// @param target ワールドでの向ける先。自分の位置と同じなら何も変えない
        /// @param up     上にしたい向き（前と平行なときは別の向きを選ぶ）
        void LookAt(const Vector3& target, const Vector3& up = Vector3::Up());

        //============================================================
        // 親子関係
        //============================================================

        /// @brief 親を変える。
        /// @param parent          新しい親。nullptr なら親から外す
        /// @param shouldKeepWorld true なら、ワールド行列（位置・回転・大きさ）を保つようにローカルの値を変える。
        ///                        false なら、ローカルの値をそのまま新しい親の下で使う
        /// @note  shouldKeepWorld が true のときの細かい決まり:
        ///        - 新しい親が大きさ 0 の軸を持つときは、位置と大きさを戻せないので、回転だけを合わせる。
        ///        - 回転した子を軸ごとに違う大きさの親に付けると、ゆがみを表せないので、位置は保ち、回転と大きさは一番近い値にする。
        ///        - 反転（負の大きさ）が絡むときは、反転をローカルの大きさに移す。GetWorldRotation は回転の連なりなので
        ///          反転を表せず、GetWorldRotation と Forward / Right / Up は変わることがある（見た目のワールド行列は保つ）。
        /// @note  自分か自分の子孫、または別の Scene の Transform を親にしようとしたら、アサートで止め、何も変えない。
        ///        親を変えたことで、自分と子孫の GameObject の階層の中での有効・無効が変わったら、OnEnable / OnDisable を呼ぶ。
        void SetParent(Transform* parent, bool shouldKeepWorld);

        /// @brief 親。親がなければ nullptr。
        [[nodiscard]] Transform* FindParent() const { return m_parent; }

        /// @brief 子の一覧。span は親子関係を変えるまでの間だけ有効。
        [[nodiscard]] std::span<Transform* const> GetChildren() const { return m_children; }

        /// @brief 親の子の一覧の中の、自分の番号（親が無ければ、Scene の根の並び（Scene::GetRootObjects）の中の番号）。
        [[nodiscard]] std::size_t GetSiblingIndex() const;

        /// @brief 親の子の一覧の中で、自分を index 番目に動かす（エディターの元に戻すと並び替え。エンジン化の E3）。index が子の数以上なら最後。
        ///        親が無ければ、Scene の根の並びの中で動かす。
        /// @note  Scene のファイルの子と根の順と、階層の窓の並びが変わる。ワールドの値と、作られた順（更新の順）は変わらない。
        void SetSiblingIndex(std::size_t index);

        /// @brief 自分を持つ GameObject。
        [[nodiscard]] GameObject& GetGameObject() const { return *m_gameObject; }

    private:
        friend class Scene;

        /// @brief 親を付け替える。SetParent の中身から、検査と Component の状態の合わせを除いたもの（コールバックを呼ばない）。
        void ChangeParent(Transform* parent, bool shouldKeepWorld);

        /// @brief 自分と子孫のワールド行列を、次に読まれたときに計算し直すようにする。
        void MarkWorldDirty();

        /// @brief 子の一覧から child を取り除く。
        void RemoveChild(const Transform* child);

        /// @brief 親を変える前のワールドの値を保つように、ローカルの位置・回転・大きさを設定する（親を変えた後に使う）。
        /// @param worldMatrix   親を変える前のワールド行列
        /// @param worldRotation 親を変える前のワールドの回転
        /// @param hasReflection 自分か、前と新しい親の連なりのどこかに負の大きさ（反転）があるか
        void KeepWorld(const Matrix& worldMatrix, const Quaternion& worldRotation, bool hasReflection);

        GameObject* m_gameObject = nullptr; ///< 借用。自分を持つ GameObject
        Transform* m_parent = nullptr;      ///< 借用。親子の寿命は Scene が保つ
        std::vector<Transform*> m_children; ///< 借用
        Vector3 m_localPosition;
        Quaternion m_localRotation;
        Vector3 m_localScale = Vector3::One();
        mutable Matrix m_worldMatrix;       ///< GetWorldMatrix のキャッシュ（CPP-CON-002）
        mutable bool m_isWorldDirty = true; ///< m_worldMatrix を計算し直す必要があるか（CPP-CON-002）
    };
} // namespace Engine
