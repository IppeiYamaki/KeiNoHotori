#pragma once

#include <optional>

#include "Engine/Scene/Component.h"
#include "Engine/Scene/Reflection/TypeBuilderFwd.h"
#include "Engine/Scene/SceneViewCameraMotion.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class GameObject;
    class Scene;

    /// @brief 自分の GameObject（カメラ）の Transform を、マウスとキーボードで動かす（MainCamera に付ける）。
    /// @note  操作（注視点は、カメラの前の、注視点の距離（SetPivotDistance）の所の点）:
    ///        - 右ドラッグ: 見回す（左右はワールドの上の軸、上下はカメラの右の軸の周りに回す。カメラの位置で回り、注視点はカメラの前で振れる）。
    ///          右ボタンを押している間は、W / S / A / D で前 / 後ろ / 左 / 右、Q / E でカメラの下 / 上に進み（斜めでも同じ速さ。注視点も一緒に動く）、
    ///          Shift で速くする倍率を掛け、ホイールで移動の速さを変える（奥へ 1 ノッチで 1.2 倍、手前へ 1 ノッチで 1/1.2 倍。0.01〜100 m/s。寄らない）
    ///        - ホイール: 注視点へ寄る・離れる（奥へ 1 ノッチで距離に (1 - ホイールの寄りの割合) を掛け、手前へ回すとその値で割る。
    ///          注視点は動かさず、0.05 m で止まる。注視点を越えて前へ進むのは右ボタン + W）
    ///        - 中ドラッグ（Alt を問わない）: 平行移動（注視点の深さの点がカーソルに付いてくる。Shift で 4 倍。注視点も一緒に動く）
    ///        - Alt + 左ドラッグ: 注視点の周りを回る（感度は見回しと同じ。距離は保つ）
    ///        - Alt + 右ドラッグ: 寄る・離れる（右か下へ動かすと寄る。縦と横の大きい方の軸の符号 × 動きの長さで、1 ピクセルで距離の 0.3%。
    ///          0.05 m で止まり、注視点を越えない）
    ///        ドラッグの型は、ボタンを押したフレームに決め、そのボタンを離すまで変えない（ドラッグの間に押したほかのボタンは使わない。
    ///        押したフレームの動きは使わない。同じフレームに 2 つ以上押したら、右、中、左の順で 1 つを選ぶ）。左を押したフレームに Alt が
    ///        見えなければ、Alt を待ち（動かさない）、左を押している間に Alt が見えたら回り込みに移る（移ったフレームの動きは使わない。
    ///        ImGui の入力欄を使っている間は、押したフレームのキーが見えないため。その左クリックで入力欄が外れ、次のフレームから見える）。
    ///        マウスとキーは Input の取られている印に従う（ImGui の窓の上で押したドラッグとホイールと、ギズモで掴んでいる間のマウスは届かない。Debug の Game の窓の絵の上で押したドラッグと、絵の上のホイールは届く（8c-1）。入力欄を使っている間は、
    ///        キーも、Game の窓の絵の上のマウスも届かない。8c-1 の前は、見回しとホイールは効いた）。
    ///        入力の無いフレームは、Transform に何も書かない（OnStart でも書かない。Game とインスペクターが書いた値を潰さない）。動かすのは
    ///        LateUpdate で、入力のあるフレームだけ、Game が Update で書いた値を上書きする。位置と回転はワールドの値で書く（親の下に付けてもよい）。
    ///        見回しと回り込みは、今の前の向きから yaw と pitch を出し直して回すので、roll は 0 になり、pitch は ±89 度で止まる（±89 度の外から
    ///        始めると、最初の見回しで止まりの値に跳ぶ。真上と真下を向いていても、yaw は跳ばない）。平行移動、飛ぶ、寄るは位置だけを書くので、roll を残す。
    ///        平行移動の量は、同じ GameObject の CameraComponent の縦の画角を、その都度読んで決める（無ければ 60 度）。
    ///        簡易にしている所: 加速とイージングが無い（いつも同じ速さ）。pitch を ±89 度で止める。画面の端でカーソルが止まると、見回しも止まる。
    ///        ホイールの寄りは 1 ノッチで 10% で、0.05 m で止まる。Alt + 右の寄りは注視点を越えず、Shift の 3 倍が無い。
    ///        矢印キーでは動かない。
    ///        時間: 飛ぶ速さには、LateUpdate の引数の deltaTime（Time の倍率を掛けた値）を使う（ほかの操作はピクセルとノッチの量なので、時間によらない）。
    ///        時間の倍率（スローモーション）を使うなら、倍率を掛けない時間にするかを決め直す（Component が Time を直に読むのは、FW12-ARC-005 との
    ///        関係を決めてから）。
    ///        ほかのカメラの操作（追従など）と一緒に付けるときは、片方を無効にする（入力のあるフレームは、後に動いた方が勝つ）。Game のキー
    ///        （WASD で動く主人公など）と右ボタン + WASD が重なるときは、Game の側で Input::IsMouseDown(MouseButton::Right) の間はキーを読まない。
    ///        選んだ物へ寄る: Frame で、物の大きさの球が画面に収まる距離の所へ、向きを変えずにすぐ移す（Release にもある普通の関数で、Game から
    ///        も呼べる）。Debug 構成の F と階層のダブルクリックは、Scene の窓の編集用のカメラを寄せ（SceneViewPanel::FrameSphere。球は TryComputeFrameSphere。
    ///        8c-2b）、この Component は動かさない。FindActive は、Scene の中で動いている最初のものを返す（Game が自分で寄せるときに使う）。
    ///        見本の DemoScene は、8c-2b から MainCamera にこの Component を付けない（Game の窓のカメラは動かさない）。
    ///        操作の中身（ドラッグの型の決め方と、型ごとの姿勢の動かし方）は SceneViewCameraMotion にある（8c-2。GameObject を知らない部品）。この Component は、
    ///        Input から 1 フレームの入力を詰め、Transform のワールドの位置と回転を姿勢として渡し、書かれた物だけを Transform に写す。
    class SceneViewCameraController final : public Component {
    public:
        SceneViewCameraController();
        ~SceneViewCameraController() override;

        /// @brief 欄の表（移動の速さ、速くする倍率、見回しの感度、ホイールの寄り、注視点の距離（その瞬間の値なので保存しない）。インスペクター、
        ///        コードとしてコピー、保存に使う。エンジン化の E1）。
        static void Describe(TypeBuilder<SceneViewCameraController>& t);

        /// @brief 移動の速さ（右ボタン + W / S / A / D / Q / E で進む速さ。メートル毎秒。0 より大きい有限の値。既定は 3）。
        /// @note  有限でない値と 0 以下の値は、アサートで止まり、何もしない。右ボタン + ホイールでも変わる。
        void SetMoveSpeed(float moveSpeed) { m_motion.SetMoveSpeed(moveSpeed); }
        [[nodiscard]] float GetMoveSpeed() const { return m_motion.GetMoveSpeed(); }

        /// @brief 速くする倍率（右ボタン + Shift の間に、移動の速さに掛ける。1 以上の有限の値。既定は 5）。
        /// @note  有限でない値と 1 より小さい値は、アサートで止まり、何もしない。
        void SetFastMultiplier(float fastMultiplier) { m_motion.SetFastMultiplier(fastMultiplier); }
        [[nodiscard]] float GetFastMultiplier() const { return m_motion.GetFastMultiplier(); }

        /// @brief 見回しの感度（1 ピクセルの動きで回す角度。ラジアン。0 より大きい有限の値。既定は 0.003（約 0.17 度））。回り込みにも使う。
        /// @note  有限でない値と 0 以下の値は、アサートで止まり、何もしない。
        void SetLookSensitivity(float radiansPerPixel) { m_motion.SetLookSensitivity(radiansPerPixel); }
        [[nodiscard]] float GetLookSensitivity() const { return m_motion.GetLookSensitivity(); }

        /// @brief ホイールの寄りの割合（奥へ 1 ノッチで、注視点の距離を縮める割合。0 より大きく 1 より小さい値。既定は 0.1）。
        /// @note  範囲の外の値と有限でない値は、アサートで止まり、何もしない。
        void SetZoomStep(float zoomStep) { m_motion.SetZoomStep(zoomStep); }
        [[nodiscard]] float GetZoomStep() const { return m_motion.GetZoomStep(); }

        /// @brief 注視点の距離（カメラから、回り込みと寄るの中心にする前の点までの距離。メートル。0 より大きい有限の値。既定は 5）。
        /// @note  カメラは動かさない（次の操作から、カメラの前のこの距離の点を注視点にする）。有限でない値と 0 以下の値は、
        ///        アサートで止まり、何もしない。ホイール、Alt + 右ドラッグでも変わる。
        void SetPivotDistance(float pivotDistance) { m_motion.SetPivotDistance(pivotDistance); }
        [[nodiscard]] float GetPivotDistance() const { return m_motion.GetPivotDistance(); }

        /// @brief target へ寄る（target を囲む球を TryComputeFrameSphere で求めて FrameSphere に渡す。自分の GameObject なら何もしない）。
        /// @param target 寄る先の GameObject（同じ Scene の物）
        /// @note  球の求め方は TryComputeFrameSphere の説明のとおり。求めた球が有限でないときは、Warn を出して何もしない。
        void Frame(const GameObject& target);

        /// @brief 中心 center、半径 radius の球が画面に収まる所へ、向きを変えずにすぐ移す（注視点を center にする）。
        /// @param center 球の中心（ワールド。有限の値）
        /// @param radius 球の半径（0 以上の有限の値。0.01 より小さければ 0.01 にする）
        /// @note  距離 = 半径 / sin(縦と横の画角の小さい方 / 2)（横の画角は、同じ GameObject の CameraComponent の縦の画角（無ければ 60 度）と
        ///        画面の縦横比から出す。画面の大きさが 0 なら縦横比 1）。近い面で切れないように、距離は 半径 + 近い面 × 2 以上にする（近い面も
        ///        CameraComponent から読む。無ければ 0.1）。
        ///        位置 = center - 前 × 距離、注視点の距離 = 距離（インスペクターの欄の上限 1000 m を超えてもよい）。なめらかには移らない。
        ///        引数が範囲の外か有限でなければ、アサートで止まり、何もしない。距離か位置が有限にならない（半径が大きすぎる）ときも何もしない。
        void FrameSphere(const Vector3& center, float radius);

        /// @brief target を囲む球を求める（Frame が使う。Debug の Scene の窓が、編集用のカメラを寄せるのにも使う。8c-2）。
        /// @param target 囲む GameObject
        /// @return 球。求めた球が有限でなければ、Warn を出して std::nullopt
        /// @note  球は、次の順で最初に見つかったものから作る（target が無効なら、その MeshRenderer は動いていないので 2 か 3 になる）:
        ///        1. target と子孫の、動いている MeshRenderer の Mesh のローカルの境界の箱（Mesh::GetLocalBoundsMin / Max）の 8 隅を、
        ///           それぞれのワールド行列で写して合わせた箱。中心は箱の中心、半径は箱の対角線の長さの半分。
        ///           箱は休みの姿勢の値なので、骨とモーフで動く物は少し外れる
        ///        2. target の Collider（1 つ目）のワールドでの形（BuildWorldShape）を囲む球（GetBoundingSphere）
        ///        3. target のワールドの位置を中心に、ワールドの大きさの最大 × 0.5 を半径にした球
        ///        使う物のワールドの位置・回転・大きさ（1 は箱に入れる物の、2 と 3 は target の）に有限でない値があるときは、球が有限でなくなる。
        ///        状態を持たない static な関数（FW12-ARC-006 の「static な状態」には当たらない）。
        [[nodiscard]] static std::optional<SceneViewCameraSphere> TryComputeFrameSphere(const GameObject& target);

        /// @brief scene の中で動いている（IsActiveAndEnabled）最初の SceneViewCameraController（Scene の型ごとの登録簿の順。付けたフレームの
        ///        区切りの前のものは入らない）。
        /// @return 無ければ nullptr
        /// @note  状態を持たない static な関数（FW12-ARC-006 の「static な状態」には当たらない）。Game が自分で寄せるコントローラーを選ぶのに使う
        ///        （8c-2b から、Debug の F と階層のダブルクリックはこれを使わず、Scene の窓の編集用のカメラを寄せる。SceneViewPanel::FrameSphere）。
        [[nodiscard]] static SceneViewCameraController* FindActive(Scene& scene);

    private:
        /// @brief Input から 1 フレームの入力を詰めて SceneViewCameraMotion を進め、書かれた物だけを Transform に写す（入力が無ければ何も書かない）。
        void LateUpdate(float deltaTime) override;

        /// @brief 止まったら、ドラッグを終える（動き始めたときに押したままのボタンでは動かさない。もう一度押すと始まる）。
        void OnDisable() override;

        /// @brief 同じ GameObject の CameraComponent の縦の画角と近い面と、画面の大きさ（EngineServices::GetViewport）を読む（覚えない）。
        /// @return レンズの値。CameraComponent が無ければ 60 度と 0.1（必ず値を返す）
        [[nodiscard]] SceneViewCameraLens ComputeLens() const;

#if ENGINE_DEBUG_TOOLS
        /// @brief 操作の説明を 1 行で出す（値の欄は欄の表 Describe が出す。エンジン化の E1）。
        void OnDebugGui(IDebugGui& gui) override;
#endif

        SceneViewCameraMotion m_motion; ///< 操作の値（速さ、感度、寄り、注視点の距離）と、今のドラッグの型
    };
} // namespace Engine
