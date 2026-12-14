#pragma once

#if ENGINE_DEBUG_TOOLS

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "Engine/Scene/GameObjectHandle.h"
#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class GameObject;
    struct RenderView;
    class Transform;

    /// @brief 回転の輪 1 つを画面に写す点の数（全周。軸の長さと同じ 100 px の半径で、辺の長さは約 10 px）。
    inline constexpr std::size_t kGizmoRingPointCount = 64;

    /// @brief ギズモの操作（移動、回転、大きさ）。
    enum class GizmoOperation : std::uint8_t {
        Move,
        Rotate,
        Scale,
    };

    /// @brief 移動と回転の軸の向き（大きさはいつも Local）。
    enum class GizmoSpace : std::uint8_t {
        World, ///< ワールドの X・Y・Z
        Local, ///< 物のワールドの回転（Transform::GetWorldRotation）で回した X・Y・Z（Transform::Right / Up / Forward と同じ向き）
    };

    /// @brief ギズモを置く所（8c-2c）。
    enum class GizmoPivotMode : std::uint8_t {
        Pivot,  ///< 物の原点（Transform のワールドの位置。既定）
        Center, ///< 物と子孫の、動いている MeshRenderer の Mesh の境界の箱の中心（TryComputeMeshWorldCenter。無ければ物の原点）。回転は、物の位置も中心の周りに回す
    };

    /// @brief Ctrl で吸い付く量（刻み。8c-2c で、定数から値にした）。
    struct GizmoSnapValues {
        static constexpr float kMinMoveMeters = 0.001f;    ///< 移動の刻みの下限（m）
        static constexpr float kMaxMoveMeters = 100.0f;    ///< 移動の刻みの上限（m）
        static constexpr float kMinRotateDegrees = 0.1f;   ///< 回転の刻みの下限（度）
        static constexpr float kMaxRotateDegrees = 180.0f; ///< 回転の刻みの上限（度）
        static constexpr float kMinScaleFactor = 0.001f;   ///< 大きさの倍率の刻みの下限
        static constexpr float kMaxScaleFactor = 10.0f;    ///< 大きさの倍率の刻みの上限

        float m_moveMeters = 0.25f;    ///< 移動（m）
        float m_rotateDegrees = 15.0f; ///< 回転（度）
        float m_scaleFactor = 0.1f;    ///< 大きさの倍率
    };

    /// @brief ギズモの取っ手。面の名前は面の 2 軸（YZ の面の法線は X 軸）。輪の名前は回す軸。
    /// @note  取っ手を Handle と呼ばない（用語集の Handle は GameObjectHandle などの間接の参照）。
    enum class GizmoPart : std::uint8_t {
        None,
        AxisX, ///< 移動の軸（矢印）
        AxisY,
        AxisZ,
        PlaneYZ, ///< 移動の面（四角）
        PlaneZX,
        PlaneXY,
        RingX, ///< 回転の輪（その軸の周りに回す）
        RingY,
        RingZ,
        ScaleX, ///< 大きさの軸（先の丸）
        ScaleY,
        ScaleZ,
        ScaleUniform, ///< 大きさの中心（3 つの成分を同じ倍率で変える）
    };

    /// @brief ギズモに渡すマウスの状態（TransformGizmo::ReadPointerFromImGui が ImGui の io から作る。ヘッダに ImGui の型を出さないため値で渡す）。
    struct GizmoPointer final {
        Vector2 m_position;               ///< マウスの位置（画素。画面（ギズモを出す窓の絵。Scene の窓の絵が見えていれば Scene の窓、見えていなければ Game の窓）の左上が原点。8c-1、8c-2）
        bool m_isPositionValid = false;   ///< 位置があるか（窓の外は false）
        bool m_isLeftPressed = false;     ///< このフレームに左を押したか（ImGui がその押しを処理したフレーム）
        bool m_isLeftDown = false;        ///< 左を押しているか
        bool m_isOtherButtonDown = false; ///< 左のほかのボタン（右・中など）を押しているか（カメラのドラッグの途中の左では掴まない）
        bool m_isAltDown = false;         ///< Alt を押しているか（ImGui の io の値。入力欄を使っている間も正しい）
        bool m_isOverImGui = false;       ///< マウスが ImGui の上か（ギズモを出す窓の絵の上は含まない。呼ぶ側が決める。Game の窓は DebugImGuiSystem::IsCapturingMouse、Scene の窓は IsMouseOverImGuiOutsideSceneView。8c-1、8c-2）
        bool m_isCtrlDown = false;        ///< Ctrl を押しているか（ドラッグの間、掴んだときからの差を刻む。ImGui の io の値）
    };

    /// @brief 画面に写した取っ手の形（判定と描画の両方に使う。ImGui を含まない）。
    struct GizmoLayout final {
        Vector2 m_center;                                                           ///< 中心（画面の点）
        float m_depth = 0.0f;                                                       ///< 中心のクリップの w
        float m_nearDepth = 0.0f;                                                   ///< 近い面の深さ（射影から求めた値）
        float m_farDepth = 0.0f;                                                    ///< 遠い面の深さ（同じ）
        float m_worldLength = 0.0f;                                                 ///< 軸の全長（ワールドの m。画面で 100 px）。輪の半径も同じ
        std::array<Vector2, 3> m_axisStarts{};                                      ///< 軸の線の始まり（全長の 0.1 の所。軸の X、Y、Z の順）
        std::array<Vector2, 3> m_axisEnds{};                                        ///< 軸の先
        std::array<bool, 3> m_hasAxisPoints{};                                      ///< 軸の始まりと先を画面に写せたか（近い面より奥にあるか）
        std::array<bool, 3> m_isAxisVisible{};                                      ///< 軸を出して掴ませるか（写せて、画面の長さが全長の 20% より長い）
        std::array<std::array<Vector2, 4>, 3> m_planeCorners{};                     ///< 面 i（法線が軸 i。YZ、ZX、XY の順）の四角の 4 隅（2 軸の 0.5〜0.8）
        std::array<bool, 3> m_hasPlaneCorners{};                                    ///< 面の 4 隅を画面に写せたか
        std::array<bool, 3> m_isPlaneVisible{};                                     ///< 面を出して掴ませるか（写せて、2 軸の平行四辺形の面積が最大の 25% より大きい）
        std::array<float, 3> m_planeDepths{};                                       ///< 面の四角の中心のクリップの w（奥の面から描き、重なった所では手前の面に当てる）
        std::array<Vector3, 3> m_axes{};                                            ///< 取っ手の 3 本の軸（ワールドの向き。長さ 1。TryBuildLayout の axesRotation で回した X、Y、Z）
        std::array<std::array<Vector2, kGizmoRingPointCount>, 3> m_ringPoints{};    ///< 輪 i（軸 i の周り。半径は全長）の点（画面）。点 j は、軸 i+1 から軸 i+2 の向きへ 2π·j/N 回した所
        std::array<std::array<bool, kGizmoRingPointCount>, 3> m_isRingPointFront{}; ///< その点がカメラに向いた側か（描いて掴むのは、両端が向いた側の辺だけ）
        std::array<bool, 3> m_hasRingPoints{};                                      ///< 輪の点を全部写せたか（近い面より奥か）
    };

    /// @brief 選んだ物を、画面の取っ手を掴んで動かす・回す・大きさを変えるギズモ。SceneDebugPanel が持つ。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。判定とドラッグ（HandlePointer）は ImGui を呼ばず、ImGui を呼ぶのは
    ///        描く口（Show）と io を読む口（ReadPointerFromImGui）だけ。
    ///        掴む判定は、Application がゲームの更新の前（入力の段）に、前のフレームに描いた絵のカメラで行う。ドラッグの間は、掴んだフレームのカメラの
    ///        行列と画面の大きさで解く（カメラが物の子や物を追うカメラでも、物が飛ばない。カメラが動けば、掴んだ所はカーソルの下から離れる）。
    ///        描くのは、このフレームの絵のカメラ。
    ///        取っ手の上にいるだけでは何も取らない。左で掴んだフレームから離すまで、HandlePointer が true を返し、Application が Input のマウスを全部取る。
    ///        Alt を押している間（回り込み）と、右か中を押している間（カメラのドラッグ）の左では掴まない。
    ///        操作（SetOperation）と軸の向き（SetSpace）は、次に掴むときから効く（ドラッグの間は、掴んだときの操作と軸の向きのまま）。大きさの軸はいつもローカル。
    ///        移動: 軸はレイと軸の直線の最も近い点で、面はレイと平面の交わりで動かし、掴んだ所と物の位置のずれを保つ。ワールドの位置を
    ///        Transform::SetWorldPosition で書く。消失点と地平線の近く（レイと軸・面の角の sin が 0.05 未満）、交わりが後ろ、新しい位置の深さが
    ///        近い面以下か遠い面以上のフレームは動かさない。祖先のローカルの大きさに 0 の軸がある物は掴ませない。
    ///        回転: 輪のカメラに向いた側を掴む。掴んだときに輪がカメラに向いていれば（レイと軸の角の |cos| が 0.2 以上）、輪の平面とレイの交わりの
    ///        向きの角を毎フレーム積み上げ（掴んだ点がカーソルの下に残り、1 周を越えて回せる）、真横に近ければ、掴んだ点の輪の画面の接線の向きの
    ///        カーソルの動き（100 px で 1 ラジアン）で回す。ワールドの回転を、掴んだときの回転の後に軸の周りの回転を足した値にする（Transform::SetWorldRotation）。
    ///        大きさ: 軸は、軸の直線の上のレイに最も近い点の中心からの距離が、掴んだときの同じ距離の何倍になったかを倍率にする。中心は、画面の右へ
    ///        100 px で 2 倍。掴んだときのローカルの大きさに倍率を掛ける（倍率は 0.001 より小さくしない。0 の成分は 0 のまま）。
    ///        Ctrl を押している間は、掴んだときからの差を刻む（既定は移動 0.25 m、回転 15 度、大きさの倍率 0.1。SetSnapValues で変える。8c-2c）。
    ///        ギズモを置く所（SetPivotMode。8c-2c）: Pivot は物の原点、Center は物と子孫の Mesh の境界の箱の中心。掴んだときの中心をドラッグの間は固め、
    ///        移動は中心と物の差を保ち（物の位置 = 掴んだときの物の位置 + 動いた差）、回転は物の位置も中心の周りに回す（位置を書けない物は向きだけ）。
    ///        大きさはどちらでも物の原点の周り（簡易）。
    ///        Kinematic でない Rigidbody は、掴んでいる間、毎フレーム速度と角速度を 0 にする。
    ///        左を離したときに、ローカルの位置を 0.001 m、回転を度（Quaternion::ToEuler）で 0.01、大きさを 0.001 刻みに丸める（インスペクターの欄と同じ桁。
    ///        「コードとしてコピー」の数を短くする）。回転は、丸めると 0.02 度より変わる所（pitch が ±90 度のごく近く）では丸めない。
    class TransformGizmo final {
    public:
        /// @brief 入力の段（Application が、ゲームの更新の前に呼ぶ）。掴む・動かす・離す。
        /// @param target     動かす物（無ければ nullptr。ドラッグ中なら終える）
        /// @param shownView  前のフレームに描いた絵のカメラ（掴む判定に使う。ドラッグの間は、掴んだフレームの値を使う）。m_hasCamera が false なら、
        ///                   ドラッグ中なら終え、false を返す
        /// @param screenSize 画面の大きさ（画素。ギズモを出す窓の絵の大きさ。8c-1、8c-2。ドラッグの間は、掴んだフレームの値を使う）
        /// @param pointer    マウスの状態
        /// @return このフレームのマウスをギズモが使うか（true なら Application が Input のマウスを取る）。左を離したフレームは false
        [[nodiscard]] bool HandlePointer(GameObject* target, const RenderView& shownView, const Vector2& screenSize, const GizmoPointer& pointer);

        /// @brief 取っ手を、呼ぶ側が Begin した窓（ギズモを出す窓。Scene の窓か Game の窓。8c-2）の描画リストに積む（SceneDebugPanel::Show の中で、ImGui のフレームの中で呼ぶ。8c-1）。
        /// @param target       描く物
        /// @param view         このフレームの絵のカメラ（m_hasCamera が false なら何も描かない）
        /// @param screenSize   画面の大きさ（画素。ギズモを出す窓の絵の大きさ）
        /// @param screenOrigin 画面の左上（ImGui の座標。ギズモを出す窓の絵の左上）。取っ手の形は画面の画素で作り、積んだ頂点をここへずらす。画面の外へは出さない
        /// @param pointer      マウスの状態（当たっている取っ手の色を変える）
        void Show(const GameObject& target, const RenderView& view, const Vector2& screenSize, const Vector2& screenOrigin, const GizmoPointer& pointer) const;

        /// @brief ドラッグの途中か。
        /// @return 取っ手を掴んでいるなら true
        [[nodiscard]] bool IsDragging() const { return m_dragPart != GizmoPart::None; }

        /// @brief ドラッグを終える（丸めない）。
        void CancelDrag();

        /// @brief 次に掴むときの操作を変える（ドラッグの間に呼んでも、そのドラッグは掴んだときの操作のまま）。
        /// @param operation 操作（起動時は Move）
        void SetOperation(GizmoOperation operation) { m_operation = operation; }

        /// @brief 次に掴むときの操作。
        /// @return 操作
        [[nodiscard]] GizmoOperation GetOperation() const { return m_operation; }

        /// @brief 次に掴むときの、移動と回転の軸の向きを変える（ドラッグの間に呼んでも、そのドラッグは掴んだときの向きのまま。大きさはいつもローカル）。
        /// @param space 軸の向き（起動時は World）
        void SetSpace(GizmoSpace space) { m_space = space; }

        /// @brief 移動と回転の軸の向き。
        /// @return 軸の向き
        [[nodiscard]] GizmoSpace GetSpace() const { return m_space; }

        /// @brief 次に掴むときの、ギズモを置く所を変える（ドラッグの間に呼んでも、そのドラッグは掴んだときのまま。8c-2c）。
        void SetPivotMode(GizmoPivotMode mode) { m_pivotMode = mode; }
        [[nodiscard]] GizmoPivotMode GetPivotMode() const { return m_pivotMode; }

        /// @brief Ctrl の刻みを変える（範囲の外は範囲に収め、有限でない値はその量だけ前のまま。8c-2c）。
        void SetSnapValues(const GizmoSnapValues& values);
        [[nodiscard]] const GizmoSnapValues& GetSnapValues() const { return m_snap; }

        /// @brief target のギズモを置く所（Pivot は物のワールドの位置、Center は Mesh の境界の箱の中心で、無ければ物の位置）。
        [[nodiscard]] static Vector3 FindGizmoOrigin(const GameObject& target, GizmoPivotMode mode);

        /// @brief Center（8c-2c）で回すときの物の位置。点 position を、中心 pivot の周りに、ワールドの軸 axis（正規化した向き）で angle（ラジアン）だけ回した所
        ///        （回す向きは Quaternion::FromAxisAngle と同じ。中心の上の点は動かない）。
        [[nodiscard]] static Vector3 RotateAroundPivot(const Vector3& position, const Vector3& pivot, const Vector3& axis, float angle);

        /// @brief 回転のドラッグで、最後に書いた角（扇に描く値。テストからも使う）。
        /// @return 掴んだときからの角（ラジアン。Ctrl の刻みの後。1 周を越えても折り返さずに積み上がる）。回転のドラッグの間だけ意味がある
        [[nodiscard]] float GetDragAngle() const { return m_dragAppliedAngle; }

        /// @brief ImGui の io から GizmoPointer を作る（ImGui のフレームの中で呼ぶ）。
        /// @param screenOrigin 画面の左上（ImGui の座標。ギズモを出す窓の絵の左上。位置はここからの画素にする。8c-1、8c-2）
        /// @param isOverImGui  マウスが ImGui の上か（ギズモを出す窓の絵の上を除く。io.WantCaptureMouse は絵を出す窓の上でも true なので、呼ぶ側が決める。Game の窓は DebugImGuiSystem::IsCapturingMouse、Scene の窓は IsMouseOverImGuiOutsideSceneView。8c-1、8c-2）
        /// @return このフレームの io のマウスの状態
        [[nodiscard]] static GizmoPointer ReadPointerFromImGui(const Vector2& screenOrigin, bool isOverImGui);

        /// @brief 取っ手の形を作る（テストからも使う）。
        /// @param origin       物のワールドの位置（ギズモの中心）
        /// @param view         カメラ
        /// @param screenSize   画面の大きさ（画素）
        /// @param axesRotation 取っ手の軸の向き（ワールドの回転。既定は回転なし = ワールドの軸）
        /// @return 取っ手の形。中心を写せないか、中心の深さが近い面以下のときは std::nullopt
        [[nodiscard]] static std::optional<GizmoLayout> TryBuildLayout(const Vector3& origin, const RenderView& view, const Vector2& screenSize,
            const Quaternion& axesRotation = Quaternion::Identity());

        /// @brief 画面の点に当たる取っ手。
        /// @param layout    取っ手の形（TryBuildLayout の結果）
        /// @param point     画面の点（画素）
        /// @param operation どの操作の取っ手に当てるか（既定は移動）
        /// @return 当たった取っ手（当たらなければ GizmoPart::None）。
        ///         移動: 軸を先に、線に近い物から。面は上に描く物（四角の中心が手前の物）から。出していない取っ手と、中心の近く（軸の 0.1 より内側）は当たらない。
        ///         回転: 輪のカメラに向いた側の辺から 8 px 未満の、最も近い輪。
        ///         大きさ: 中心から 10 px 未満は一様。その外は、移動の軸と同じ当たりの、最も近い軸。
        [[nodiscard]] static GizmoPart PickPart(const GizmoLayout& layout, const Vector2& point, GizmoOperation operation = GizmoOperation::Move);

    private:
        /// @brief 掴んだフレームのカメラで、今のカーソルのレイから、掴んでいる取っ手を動かした先のワールドの位置を求める（移動）。
        /// @param pointer マウスの状態
        /// @return 動かした先（動かさないフレームは std::nullopt）
        [[nodiscard]] std::optional<Vector3> TryGetDraggedPosition(const GizmoPointer& pointer) const;

        /// @brief 今のカーソルで、積み上げた回転の角を進める（回転。動かさないフレームは変えない）。
        /// @param pointer マウスの状態
        void UpdateDragAngle(const GizmoPointer& pointer);

        /// @brief 積み上げた角（刻むなら 15 度の倍数）で、掴んだときのワールドの回転を回して書く（回転）。
        /// @param transform  掴んでいる物の Transform
        /// @param shouldSnap Ctrl の刻みを使うか
        void ApplyDragRotation(Transform& transform, bool shouldSnap);

        /// @brief 掴んだフレームのカメラで、今のカーソルから大きさの倍率を求める（大きさ。刻みと下限の前の値）。
        /// @param pointer マウスの状態
        /// @return 倍率（動かさないフレームは std::nullopt）
        [[nodiscard]] std::optional<float> TryGetDraggedScaleFactor(const GizmoPointer& pointer) const;

        /// @brief 最後に求めた倍率（刻むなら 0.1 の倍数。下限 0.001）を、掴んだときのローカルの大きさに掛けて書く（大きさ）。
        /// @param transform  掴んでいる物の Transform
        /// @param shouldSnap Ctrl の刻みを使うか
        void ApplyDragScale(Transform& transform, bool shouldSnap);

        /// @brief 移動を掴み始める（軸は直線の上の位置、面は交わりの点を覚える）。
        /// @return 掴めたら true（消失点と地平線の近くでは掴まない）
        [[nodiscard]] bool TryStartMove(const GizmoLayout& layout, GizmoPart part, const RenderView& shownView, const Vector2& screenSize, const GizmoPointer& pointer);

        /// @brief 回転を掴み始める（輪の上の掴んだ所と、平面の角で回すか接線で回すかを決める）。
        /// @return 掴めたら true
        [[nodiscard]] bool TryStartRotation(const GizmoLayout& layout, GizmoPart part, const RenderView& shownView, const Vector2& screenSize, const GizmoPointer& pointer);

        /// @brief 大きさを掴み始める。
        /// @return 掴めたら true（軸は、消失点の近くと、掴んだ点の直線の上の位置が全長の 0.05 より小さい所では掴まない）
        [[nodiscard]] bool TryStartScale(const GizmoLayout& layout, GizmoPart part, const RenderView& shownView, const Vector2& screenSize, const GizmoPointer& pointer);

        /// @brief Show の回転の分（輪と、ドラッグの間の扇）。
        void ShowRotation(const GizmoLayout& layout, const Vector3& origin, const RenderView& view, const Vector2& screenSize, GizmoPart active) const;

        /// @brief Show の大きさの分（軸の線と先の丸、中心の丸。ドラッグの間は元の長さの灰色の線を残し、倍率の長さで描く）。
        void ShowScale(const GizmoLayout& layout, const Vector3& origin, const RenderView& view, const Vector2& screenSize, GizmoPart active) const;

        GizmoOperation m_operation = GizmoOperation::Move;      ///< 次に掴むときの操作
        GizmoSpace m_space = GizmoSpace::World;                 ///< 次に掴むときの、移動と回転の軸の向き
        GizmoPivotMode m_pivotMode = GizmoPivotMode::Pivot;     ///< 次に掴むときの、ギズモを置く所（8c-2c）
        GizmoSnapValues m_snap;                                 ///< Ctrl の刻み（8c-2c）
        GameObjectHandle m_target;                              ///< 掴んでいる物（ENG-OBJ-002）
        GizmoPivotMode m_dragPivotMode = GizmoPivotMode::Pivot; ///< 掴んだときの、ギズモを置く所
        Vector3 m_dragOrigin;                                   ///< 掴んだときのギズモの中心（軸の直線、面、輪の中心。Pivot なら m_dragStartPosition と同じ）
        bool m_hasDragWrittenPosition = false;                  ///< このドラッグで、回転と一緒に位置を書いたか（Center の回転。離したときに位置も丸める。8c-2c）
        GizmoPart m_dragPart = GizmoPart::None;                 ///< 掴んでいる取っ手
        GizmoOperation m_dragOperation = GizmoOperation::Move;  ///< 掴んだときの操作
        Quaternion m_dragAxesRotation;                          ///< 掴んだときの取っ手の軸の向き（ワールドの回転。ドラッグの間は、この向きの軸で解いて描く）
        Vector3 m_dragStartPosition;                            ///< 掴んだときの物のワールドの位置
        float m_dragStartLineParameter = 0.0f;                  ///< 移動の軸と大きさの軸: 掴んだときの直線の上の位置（m_dragOrigin から軸の向きへの距離）
        Vector3 m_dragStartPlanePoint;                          ///< 移動の面: 掴んだときの交わりの点
        Quaternion m_dragStartRotation;                         ///< 回転: 掴んだときのワールドの回転
        float m_dragRingStartAngle = 0.0f;                      ///< 回転: 輪の上の掴んだ所の角（軸 i+1 から軸 i+2 の向きへ。扇の始まり）
        float m_dragAngle = 0.0f;                               ///< 回転: 積み上げた角（ラジアン。刻む前）
        float m_dragAppliedAngle = 0.0f;                        ///< 回転: 最後に書いた角（刻んだ後。扇を描くのに使う）
        Vector3 m_dragPreviousDirection;                        ///< 回転（平面）: 前に使ったフレームの、中心から交わりへの向き
        bool m_isTangentDrag = false;                           ///< 回転: 画面の接線の向きの動きで回すか（掴んだときに輪が真横に近かった）
        Vector2 m_dragTangent;                                  ///< 回転（接線）: 掴んだ所の、輪の画面の接線（回す向き。長さ 1）
        Vector2 m_dragStartPointer;                             ///< 回転（接線）と大きさの中心: 掴んだときのカーソルの位置
        Vector3 m_dragStartScale;                               ///< 大きさ: 掴んだときのローカルの大きさ
        float m_dragRawScaleFactor = 1.0f;                      ///< 大きさ: 最後に求めた倍率（刻みと下限の前。動かさないフレームも、Ctrl を変えたらこの値で書き直す）
        float m_dragScaleFactor = 1.0f;                         ///< 大きさ: 最後に書いた倍率（刻みと下限の後。描くのに使う）
        Matrix m_dragView;                                      ///< 掴んだフレームのビューの行列（ドラッグの間のレイと深さの判定に使う）
        Matrix m_dragProjection;                                ///< 掴んだフレームの射影の行列
        Vector2 m_dragScreenSize;                               ///< 掴んだフレームの画面の大きさ（画素）
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
