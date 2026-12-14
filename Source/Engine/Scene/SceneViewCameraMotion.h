#pragma once

#include <cstdint>
#include <optional>

#include "Engine/Utility/Math/MathConstants.h"
#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief カメラの姿勢（ワールドの位置と回転）。SceneViewCameraMotion が動かす。
    struct SceneViewCameraPose {
        Vector3 m_position;    ///< ワールドの位置
        Quaternion m_rotation; ///< ワールドの回転（前は +Z、右は +X、上は +Y を、この回転で回した向き）
    };

    /// @brief カメラのレンズと画面の大きさ（平行移動の量と、寄る距離を決めるのに使う）。
    struct SceneViewCameraLens {
        float m_fieldOfView = Math::ToRadians(60.0f); ///< 縦の画角（ラジアン）
        float m_nearZ = 0.1f;                         ///< 近い面の距離
        int m_viewportWidth = 0;                      ///< 画面の幅（画素。幅か高さが 0 以下なら、寄るときの縦横比は 1）
        int m_viewportHeight = 0;                     ///< 画面の高さ（画素。0 以下なら、平行移動しない）
    };

    /// @brief マウスのボタン 1 つの、このフレームの状態。
    struct SceneViewCameraButton {
        bool m_isPressed = false; ///< このフレームに押したか
        bool m_isDown = false;    ///< 押しているか
    };

    /// @brief 1 フレームの入力。使う側が、自分の入力の元（Input か、デバッグの窓）から詰める。
    struct SceneViewCameraInput {
        SceneViewCameraButton m_left;   ///< 左ボタン
        SceneViewCameraButton m_right;  ///< 右ボタン
        SceneViewCameraButton m_middle; ///< 中ボタン
        bool m_isAltDown = false;       ///< Alt を押しているか
        bool m_isShiftDown = false;     ///< Shift を押しているか
        bool m_isWDown = false;         ///< W（前へ）
        bool m_isSDown = false;         ///< S（後ろへ）
        bool m_isADown = false;         ///< A（左へ）
        bool m_isDDown = false;         ///< D（右へ）
        bool m_isQDown = false;         ///< Q（下へ）
        bool m_isEDown = false;         ///< E（上へ）
        Vector2 m_mouseDelta;           ///< マウスの動き（ピクセル。y は下向き）
        float m_mouseWheel = 0.0f;      ///< ホイールの量（ノッチの数。奥へ回すと正）
        bool m_isLeftPan = false;       ///< 左ドラッグ（Alt の無い物）を平行移動にするか（Debug の Scene の窓の「手」の道具。8c-2c。既定は Alt を待つ）
    };

    /// @brief SceneViewCameraMotion::Update が、姿勢のどれを書いたか。
    struct SceneViewCameraChange {
        bool m_isPositionChanged = false; ///< 位置を書いたか
        bool m_isRotationChanged = false; ///< 回転を書いたか
    };

    /// @brief 物を囲む球（寄る先）。
    struct SceneViewCameraSphere {
        Vector3 m_center;      ///< 中心（ワールド）
        float m_radius = 0.0f; ///< 半径
    };

    /// @brief 操作の値の、Debug の欄の範囲と刻み（SceneViewCameraController のインスペクターと、Debug の Scene の窓の上の帯が、同じ値を使う。8c-2）。
    /// @note  注視点の距離の上は、CameraComponent の既定の遠い面（SceneViewCameraMotion::kMaxPivotDistance も同じ値で、ホイールと Alt + 右ドラッグもここで止まる）。
    ///        移動の速さと注視点の距離の下は、SceneViewCameraMotion の値。
    struct SceneViewCameraFieldRanges {
        static constexpr float kMoveSpeedDragSpeed = 0.05f;
        static constexpr float kMinFastMultiplier = 1.0f;
        static constexpr float kMaxFastMultiplier = 20.0f;
        static constexpr float kFastMultiplierDragSpeed = 0.05f;
        static constexpr float kMinLookSensitivityDegrees = 0.01f;
        static constexpr float kMaxLookSensitivityDegrees = 1.0f;
        static constexpr float kLookSensitivityDragSpeedDegrees = 0.001f;
        static constexpr float kMinZoomStep = 0.01f;
        static constexpr float kMaxZoomStep = 0.5f;
        static constexpr float kZoomStepDragSpeed = 0.005f;
        static constexpr float kMaxPivotDistance = 1000.0f;
        static constexpr float kPivotDistanceDragSpeed = 0.05f;
    };

    /// @brief カメラの操作の中身（マウスとキーボードの 1 フレームの入力から、カメラの姿勢を動かす）。GameObject も Transform も入力の元も知らない（8c-2）。
    /// @note  Component の SceneViewCameraController（自分の GameObject の Transform を動かす）と、Debug の Scene の窓（編集用のカメラを動かす）が、同じ操作を使うための部品。
    ///        操作の決まり（ドラッグの型、量、止まり）は、SceneViewCameraController の説明のとおり。
    ///        持つ物は、操作の値（移動の速さ、速くする倍率、見回しの感度、ホイールの寄り、注視点の距離）と、今のドラッグの型。姿勢は持たず、Update と FrameSphere の
    ///        引数で受けて書き換える（入力と出力を兼ねる）。書いたかは、Update は SceneViewCameraChange、FrameSphere は戻り値で返す
    ///        （使う側は、書いた物だけを自分の Transform に写す。入力の無いフレームは、どちらも false）。
    ///        平行移動・飛ぶ・寄るは位置だけを書き、見回しと回り込みは、今の前の向きから yaw と pitch を出し直して回転を書く（roll は 0 になり、pitch は ±89 度で止まる）。
    class SceneViewCameraMotion final {
    public:
        /// @brief 移動の速さの範囲（右ボタン + ホイールで収める範囲。メートル毎秒。セッターはこの外の値も受ける）。
        static constexpr float kMinMoveSpeed = 0.01f;
        static constexpr float kMaxMoveSpeed = 100.0f;

        /// @brief 注視点の距離の下限（ホイールと Alt + 右ドラッグで、これより寄らない。メートル。セッターはこれより小さい値も受ける）。
        static constexpr float kMinPivotDistance = 0.05f;

        /// @brief 注視点の距離の上限（ホイールと Alt + 右ドラッグで、これより離れない。メートル。セッターと FrameSphere はこれより大きい値も受け、そこからは
        ///        離れる向きに動かない）。CameraComponent の既定の遠い面で、欄の範囲（SceneViewCameraFieldRanges::kMaxPivotDistance）と同じ値。
        /// @note  8 の段の書き残しで足した（無いと、ホイールで離れ続けて距離が 1e38 を超え、有限のまま場面が見えなくなった）。
        static constexpr float kMaxPivotDistance = SceneViewCameraFieldRanges::kMaxPivotDistance;

        /// @brief 移動の速さ（右ボタン + W / S / A / D / Q / E で進む速さ。メートル毎秒。0 より大きい有限の値。既定は 3）。
        /// @note  有限でない値と 0 以下の値は、アサートで止まり、何もしない。右ボタン + ホイールでも変わる。
        void SetMoveSpeed(float moveSpeed);
        [[nodiscard]] float GetMoveSpeed() const { return m_moveSpeed; }

        /// @brief 速くする倍率（右ボタン + Shift の間に、移動の速さに掛ける。1 以上の有限の値。既定は 5）。
        /// @note  有限でない値と 1 より小さい値は、アサートで止まり、何もしない。
        void SetFastMultiplier(float fastMultiplier);
        [[nodiscard]] float GetFastMultiplier() const { return m_fastMultiplier; }

        /// @brief 見回しの感度（1 ピクセルの動きで回す角度。ラジアン。0 より大きい有限の値。既定は 0.003（約 0.17 度））。回り込みにも使う。
        /// @note  有限でない値と 0 以下の値は、アサートで止まり、何もしない。
        void SetLookSensitivity(float radiansPerPixel);
        [[nodiscard]] float GetLookSensitivity() const { return m_lookSensitivity; }

        /// @brief ホイールの寄りの割合（奥へ 1 ノッチで、注視点の距離を縮める割合。0 より大きく 1 より小さい値。既定は 0.1）。
        /// @note  範囲の外の値と有限でない値は、アサートで止まり、何もしない。
        void SetZoomStep(float zoomStep);
        [[nodiscard]] float GetZoomStep() const { return m_zoomStep; }

        /// @brief 注視点の距離（カメラから、回り込みと寄るの中心にする前の点までの距離。メートル。0 より大きい有限の値。既定は 5）。
        /// @note  姿勢は動かさない（次の操作から、カメラの前のこの距離の点を注視点にする）。有限でない値と 0 以下の値は、アサートで止まり、何もしない。
        ///        ホイール、Alt + 右ドラッグ（kMinPivotDistance〜kMaxPivotDistance の中で止まる）、FrameSphere でも変わる。
        void SetPivotDistance(float pivotDistance);
        [[nodiscard]] float GetPivotDistance() const { return m_pivotDistance; }

        /// @brief 1 フレーム分の操作（押したボタンでドラッグを始め、型ごとに姿勢を動かす）。
        /// @param input     このフレームの入力
        /// @param lens      レンズと画面の大きさ（平行移動の量に使う）
        /// @param deltaTime 経過時間（秒。飛ぶ速さにだけ使う）
        /// @param pose      動かす姿勢（入力と出力を兼ねる）
        /// @return 姿勢のどれを書いたか（入力が無ければ、どちらも false で、pose は変えない。新しい位置か回転が有限にならないときも、pose と注視点の距離を変えずに、
        ///         どちらも false。注視点の距離がとても大きいときの平行移動など）
        [[nodiscard]] SceneViewCameraChange Update(const SceneViewCameraInput& input, const SceneViewCameraLens& lens, float deltaTime, SceneViewCameraPose& pose);

        /// @brief 中心 center、半径 radius の球が画面に収まる所へ、向きを変えずにすぐ移す（注視点を center にする）。
        /// @param center 球の中心（ワールド。有限の値）
        /// @param radius 球の半径（0 以上の有限の値。0.01 より小さければ 0.01 にする）
        /// @param lens   レンズと画面の大きさ（画角と縦横比と近い面から、距離を決める）
        /// @param pose   動かす姿勢（入力と出力を兼ねる。書くのは位置だけ）
        /// @return 位置を書いたら true（引数が範囲の外か有限でなければ、アサートで止まり、何もせずに false。距離か位置が有限にならないときも false）
        /// @note  距離の決め方は SceneViewCameraController::FrameSphere の説明のとおり。注視点の距離も、その距離にする。
        [[nodiscard]] bool FrameSphere(const Vector3& center, float radius, const SceneViewCameraLens& lens, SceneViewCameraPose& pose);

        /// @brief ドラッグを終える（押したままのボタンでは動かさない。もう一度押すと始まる）。
        void CancelDrag() { m_dragMode = DragMode::None; }

        /// @brief ドラッグの間か（Alt を待っている左も含む）。
        [[nodiscard]] bool IsDragging() const { return m_dragMode != DragMode::None; }

    private:
        /// @brief 今のドラッグの型。
        enum class DragMode : std::uint8_t {
            None,         ///< ドラッグしていない（ホイールで寄る）
            PendingOrbit, ///< Alt の見えない左。Alt が見えたら Orbit に移る（それまでは動かさない）
            Look,         ///< 右: 見回す（右ボタン + キーで飛び、ホイールで移動の速さを変える）
            Pan,          ///< 中: 平行移動
            Orbit,        ///< Alt + 左: 注視点の周りを回る
            Dolly,        ///< Alt + 右: 寄る・離れる
        };

        /// @brief ドラッグを始めたボタン。
        enum class DragButton : std::uint8_t {
            Left,
            Right,
            Middle,
        };

        /// @brief このフレームに押したボタンがあれば、その型でドラッグを始める（始めたら true。そのフレームは動きを使わない）。
        [[nodiscard]] bool TryStartDrag(const SceneViewCameraInput& input);

        /// @brief カメラの位置で向きを変える（delta が 0 なら何もしない）。
        void Look(const Vector2& delta, SceneViewCameraPose& pose, SceneViewCameraChange& change) const;

        /// @brief 注視点の周りを回る（注視点と距離を保つ。delta が 0 なら何もしない）。
        void Orbit(const Vector2& delta, SceneViewCameraPose& pose, SceneViewCameraChange& change) const;

        /// @brief W / S / A / D / Q / E で、カメラの前・右・上の向きに進む（どのキーも押していなければ何もしない）。
        void Fly(const SceneViewCameraInput& input, float deltaTime, SceneViewCameraPose& pose, SceneViewCameraChange& change) const;

        /// @brief カメラの右と上の向きに平行移動する（注視点の深さの点がカーソルに付いてくる量。delta が 0 か、画面の高さが 0 以下なら何もしない）。
        void Pan(const Vector2& delta, bool isFast, const SceneViewCameraLens& lens, SceneViewCameraPose& pose, SceneViewCameraChange& change) const;

        /// @brief ホイールで注視点へ寄る・離れる（notches が 0 なら何もしない）。
        void Zoom(float notches, SceneViewCameraPose& pose, SceneViewCameraChange& change);

        /// @brief Alt + 右ドラッグで注視点へ寄る・離れる（delta が 0 なら何もしない）。
        void Dolly(const Vector2& delta, SceneViewCameraPose& pose, SceneViewCameraChange& change);

        /// @brief 右ボタン + ホイールで移動の速さを変える（notches が 0 なら何もしない）。
        void ChangeMoveSpeed(float notches);

        /// @brief 注視点を動かさずに、注視点の距離を pivotDistance にする（カメラを前後に動かす。今と同じ値か、有限でない値なら何もしない）。
        void MoveToPivotDistance(float pivotDistance, SceneViewCameraPose& pose, SceneViewCameraChange& change);

        float m_moveSpeed = 3.0f;                   ///< 移動の速さ（メートル毎秒）
        float m_fastMultiplier = 5.0f;              ///< Shift の間に、移動の速さに掛ける倍率
        float m_lookSensitivity = 0.003f;           ///< 1 ピクセルで回す角度（ラジアン）
        float m_zoomStep = 0.1f;                    ///< ホイールの 1 ノッチで、注視点の距離を縮める割合
        float m_pivotDistance = 5.0f;               ///< カメラから注視点までの距離（メートル）
        DragMode m_dragMode = DragMode::None;       ///< 今のドラッグの型（押したフレームに決め、そのボタンを離すまで変えない。PendingOrbit からは Orbit に移る）
        DragButton m_dragButton = DragButton::Left; ///< ドラッグを始めたボタン（m_dragMode が None でない間だけ使う）
    };

    /// @brief 姿勢から、カメラの view の行列を作る（CameraComponent::BuildView と同じ作り方。位置と、前と上の向きから）。
    [[nodiscard]] Matrix MakeSceneViewCameraView(const SceneViewCameraPose& pose);

    /// @brief カメラの view の行列から、姿勢を作る（MakeSceneViewCameraView の逆）。
    /// @return 姿勢。逆行列を作れないか、向きが有限でなければ std::nullopt
    [[nodiscard]] std::optional<SceneViewCameraPose> TryMakeSceneViewCameraPose(const Matrix& view);

    /// @brief 透視の射影の行列の、縦横比だけを替えた行列を作る（縦の画角・近い面・遠い面は変えない。縦横比に依るのは (0, 0) の要素だけ）。
    /// @param projection 透視の射影（Matrix::Perspective で作った物）
    /// @param aspect     新しい縦横比（幅 ÷ 高さ。0 より大きい有限の値。そうでなければ projection をそのまま返す）
    [[nodiscard]] Matrix ChangeProjectionAspect(const Matrix& projection, float aspect);

    /// @brief 透視の射影の行列（Matrix::Perspective で作った物）から、縦の画角と近い面を読む（Debug の Scene の窓が、メインのビューの射影から、
    ///        編集用のカメラのレンズを作るのに使う。8c-2）。
    /// @param projection 透視の射影
    /// @param lens       読めたら、m_fieldOfView と m_nearZ を書く（読めなければ変えない。画面の大きさは変えない）
    /// @return 画角（0 より大きく π より小さい値）と近い面（0 より大きい値）を、どちらも有限の値で読めたら true
    [[nodiscard]] bool TryReadPerspectiveLens(const Matrix& projection, SceneViewCameraLens& lens);
} // namespace Engine
