#pragma once

#if ENGINE_DEBUG_TOOLS

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <utility>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "Engine/DebugTools/EditorObjectState.h"
#include "Engine/DebugTools/FieldInspector.h"
#include "Engine/DebugTools/MaterialEditRecorder.h"
#include "Engine/DebugTools/SceneEditOperations.h"
#include "Engine/DebugTools/TransformGizmo.h"
#include "Engine/Scene/GameObjectHandle.h"
#include "Engine/Scene/Serialization/SceneFieldReferences.h"
#include "Engine/Utility/DebugLanguage.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class Component;
    class DebugDraw;
    class DebugImGuiSystem;
    class EditorIcons;
    class EditorPicking;
    class GameViewPanel;
    class GameObject;
    struct RenderView;
    class Scene;
    class SceneViewPanel;
    struct SceneEditTools;

    /// @brief Scene の中身を見て直すデバッグの窓（階層とインスペクター）。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。値は保存しない（窓の配置だけが imgui.ini に残る）。
    ///        毎フレーム、ゲームの更新の前（入力の段。DebugImGuiSystem::NewFrame の直後）に Application が HandleGizmoInput を呼び、
    ///        描画の入力を集めた後、IGame::OnDebugGui の前に Show を呼ぶ。
    ///        インスペクターの欄で直した Transform の値は、次のフレームの描画から見える（このフレームの描画の入力は、もう集めてある）。
    ///        ギズモ（TransformGizmo）で動かした値は、入力の段で書くので、同じフレームの描画から見える。
    ///        有効のチェックボックス（GameObject::SetActive、Component::SetEnabled）の OnEnable / OnDisable は、その場で呼ばれる。
    ///        各 Component は、有効のチェックボックスと開閉できる見出しの 1 行にし、見出しの中に Component::OnDebugGui の値の欄を出す
    ///        （ImGui を含まない口 IDebugGui を ImGuiDebugGui で渡す）。見出しの開閉は、型と「同じ型の何番目か」で覚える。
    ///        Component の間には線と余白を入れ、Transform と各 Component の見出しの色を既定より明るくし、開いた中身を少し字下げする
    ///        （別の Component だと見分けられるように。8c-2）。
    ///        Component の欄で直した値は、Material の色と描き方はそのフレームの描画から（アルファとアルファの使い方で決まる、
    ///        描くかとどのパスで描くかは次のフレームから。RenderQueue::Submit で決める）、カメラとライトは次のフレームから、
    ///        Rigidbody と Collider は次の固定ステップから、Game の Component は次にその値を使うときから効く。
    ///        既定の配置（DebugImGuiSystem::RegisterDefaultDock。8c-1）では、階層を左、インスペクターを右の上に置く。
    ///        「コードとしてコピー」は、上のボタンで選んだ GameObject 全体（Transform と全部の Component）を、Transform と各 Component の
    ///        見出しの右クリックのメニューでその部分だけを、クリップボードに入れる。貼る場所は、Scene の OnLoad で、その GameObject を
    ///        組み立てたコードの後ろ（組み立てた後で値を上書きする呼び出しの形）。Component の行は Component::TryBuildDebugCode で作り、
    ///        空の束を返す Component は、窓に出さない IDebugGui（CodeCommentDebugGui）で OnDebugGui をもう一度呼んで、欄の値をコメントにする。
    ///        選んだ物へ寄る: F（ImGui がキーボードを使っていない間。入力欄と欄のドラッグの間は効かない）と、階層の項目のダブルクリック
    ///        （その物を選んでから寄る。木の開閉は矢印だけ）で、Scene の窓の編集用のカメラを寄せる（SceneViewPanel::FrameSphere。球は
    ///        SceneViewCameraController::TryComputeFrameSphere。窓が隠れていても姿勢は変わる。ゲームのカメラは動かさない。8c-2、8c-2b）。
    ///        寄るのは木を出し終えてからで、次のフレームの描画から見える。
    ///        窓を出さない間（SetEnabled(false)）は、F も効かない（道具のキー Q / W / E / R / X は効く。8c-2c）。
    ///        ギズモ: 選んだ物の位置に、取っ手（移動は 3 軸の矢印と 3 つの面の四角、回転は 3 つの輪、大きさは 3 軸の先の丸と中心の丸）を
    ///        ギズモの画面（Scene の窓の絵が見えていれば Scene の窓、見えていなければ Game の窓。8c-2。画面が替わったら、ドラッグを終える）の描画リストに、絵の左上を原点にして描き（絵の外と、上に重なった窓の下には出ない。8c-1）、左ドラッグで動かす・回す・大きさを変える。掴む判定とドラッグは、前のフレームに
    ///        描いた絵のカメラで、入力の段（HandleGizmoInput）で行う。掴んでいる間は F が効かない。
    ///        道具（手・移動・回転・拡大）と、移動と回転の軸の向き（ワールド・ローカル）は、Scene の窓の帯と共有する値（SceneEditTools。8c-2c）で、Scene の窓の帯と、
    ///        インスペクターの「コードとしてコピー」の下の 1 行と、Q / W / E / R と X のキーで切り替える（X は拡大のときは効かない。手の間はギズモを出さない。キーは、
    ///        選んだ物が無くても、この窓を出していない間も、ImGui がキーボードを使っておらず、Ctrl・Shift・Alt と右ボタン（右ボタン + Q / W / E はカメラの飛ぶ操作）を押しておらず、ドラッグの間でなく、
    ///        再生の間は Scene の窓にフォーカスがあるときだけ効く。キーは Input にも届く）。保存しない（起動時は移動・ワールド）。
    ///        階層の行は、名前の前に物の種類の印を出す（部品で決める。カメラ、光、粒、音、UI、形、ふつうの物の順に、先に当たった物。8c-2c）。
    ///        Scene の窓のクリックで選ぶ（レーン E）: Show の頭で、Scene の窓のこのフレームのクリック（SceneViewPanel::TakeClickedPixel）を EditorPicking に頼み、
    ///        済んだ結果（数フレーム後）で選ぶ。当たった物（形を持つ GameObject）をそのまま選び（問 S2）、何も無い所なら選びを外し（問 S3）、選んだら階層の
    ///        親の木を開いて、その行まで巻き取る（問 S8）。選んだ物が替わっても、結果を待つ間に階層やインスペクターで選び直したら、その結果は捨てる。
    ///        Scene を切り替えたら、頼みを捨てる。ギズモで掴んでいる間に来た結果も捨てる（掴んだ物を替えない）。
    ///        選んだ物の縁（レーン E）: 毎フレーム、選んだ物とその子孫の持ち主を EditorPicking::SetHighlightOwners に入れる（窓を出さない間と、選んでいない間は空）。
    /// @brief 階層・インスペクター・キーからの、場面の物の操作の頼み（Application が SceneEditOperations で行い、元に戻すの列に積む。エンジン化の E3 ①）。
    struct SceneEditRequest final {
        /// @brief 頼みの種類。
        enum class Kind : std::uint8_t {
            Create,    ///< 作る（m_target は親。空なら根に、Scene の窓の注視点に置く）
            Delete,    ///< 消す（Delete キー、右クリック）
            Duplicate, ///< 複製（Ctrl+D、右クリック）
            Rename,    ///< 名前を変える（m_name。F2 か右クリックの名前の欄、インスペクターの名前の欄）
            Unpack,    ///< プレハブを外す（右クリック）
            Undo,      ///< 元に戻す（Ctrl+Z）
            Redo,      ///< やり直す（Ctrl+Y、Ctrl+Shift+Z）
            AddComponent,    ///< Component を足す（m_name は型の名前。E3 ③）
            RemoveComponent, ///< Component を外す（m_componentIndex は GetComponents の順の番号）
            MoveComponent,   ///< Component を動かす（m_componentIndex から m_componentDestination へ）
            Reparent,        ///< 親を替える（m_newParent の子に。空なら根。m_siblingIndex があれば、その番号に。E3 ④）
            Copy,            ///< 選んだ物を写す（Ctrl+C。E3 ⑤）
            Paste,           ///< 写した物を貼る（Ctrl+V。選んだ物の後に。選んでいなければ根に）
        };
        Kind m_kind = Kind::Create;
        GameObjectHandle m_target;                            ///< 対象の物（作るなら親）
        CreateObjectKind m_create = CreateObjectKind::Empty;  ///< 作る物
        std::string m_name;                                   ///< 新しい名前（Rename）か、足す型の名前（AddComponent）
        std::size_t m_componentIndex = 0;                     ///< Component の番号（RemoveComponent・MoveComponent）
        std::size_t m_componentDestination = 0;               ///< 動かす先の番号（MoveComponent）
        GameObjectHandle m_newParent;                         ///< 新しい親（Reparent。空なら根）
        std::optional<std::size_t> m_siblingIndex;            ///< 新しい親の子の中の番号（Reparent。無ければ最後）
    };

    /// @brief 「作る ▸」の中身（空の物、基本形 ▸、光 ▸、カメラ）を出し、選んだ物を返す（階層の右クリックとメニューの帯の「GameObject」が使う。エンジン化の E3 ①）。
    [[nodiscard]] std::optional<CreateObjectKind> ShowCreateObjectMenuItems(DebugLanguage language);

    class SceneDebugPanel final {
    public:
        /// @param imGuiSystem 言語を読み、2 つの窓の既定の場所を登録し、マウスとキーを ImGui が使っているかを聞く（借用。自分より長く生きる）
        /// @param debugDraw   選んだ GameObject の軸の線を積む（借用。自分より長く生きる）
        /// @param gameView    ギズモの画面（Scene の窓の絵が見えていなければ、Game の窓の絵の左上と大きさ。8c-1）を読む（借用。自分より長く生きる）
        /// @param sceneView   F と階層のダブルクリックで編集用のカメラを寄せ（8c-2b からは絵が見えていなくても）、絵が見えていればギズモの画面（絵の左上と大きさ、前の Show で描いた視点。FindGizmoScreen）も読む（8c-2。借用。自分より長く生きる）
        /// @param tools       道具の値（Scene の窓の帯と共有。キーとインスペクターで書き、毎フレームギズモに写す。借用。自分より長く生きる。8c-2c）
        /// @param icons       階層の行の印の絵（借用。自分より長く生きる。8c-2c）
        /// @param picking     Scene の窓のクリックで選ぶ頼みと結果、選んだ物の縁を付ける物（借用。自分より長く生きる。レーン E）
        SceneDebugPanel(DebugImGuiSystem& imGuiSystem, DebugDraw& debugDraw, const GameViewPanel& gameView, SceneViewPanel& sceneView, SceneEditTools& tools,
            const EditorIcons& icons, EditorPicking& picking);
        SceneDebugPanel(const SceneDebugPanel&) = delete;
        SceneDebugPanel& operator=(const SceneDebugPanel&) = delete;

        /// @brief 階層とインスペクターの窓を出し、選んだ物のギズモを描く（毎フレーム 1 回。DebugImGuiSystem::NewFrame で始めた ImGui のフレームの中で呼ぶ）。
        /// @param scene 今の Scene（無ければ nullptr。窓に「Scene がありません」と出す）
        /// @param view  このフレームの Game の窓の絵のカメラ（RenderFrame::m_mainView。m_hasCamera が false ならギズモを描かない。Scene の窓の絵のカメラは SceneViewPanel から読む。8c-2）
        /// @param isGameRunning 再生の間（動いている間）か（8c-2c。再生の間の Q / W / E / R / X は、Scene の窓にフォーカスがあるときだけ効く。停止と一時停止の間は、どの窓が前でも効く）
        /// @param isInputBlocked 場面の物の操作のキー（元に戻す・やり直す・写す・貼り付け・複製・削除・名前を変える）を受けないか（再生か一時停止の間の、閉じる前の確かめの間）
        void Show(Scene* scene, const RenderView& view, bool isGameRunning, bool isInputBlocked);

        /// @brief 階層で選んでいる GameObject（選んでいなければ空の Handle。破棄された物の古い Handle のこともあるので、Scene::Resolve で確かめる）。
        ///        プロジェクトの窓の「選んだ物に付ける」が、付ける物を知るのに使う（9m7）。
        [[nodiscard]] GameObjectHandle GetSelected() const { return m_selected; }

        /// @brief GameObject を選ぶ（空の Handle なら、選ぶのをやめる。複数選びもやめる）。プロジェクトの窓の「場面に置く」が、置いた物を選ぶのに使う（9m7）。
        /// @note  インスペクターが Material の資産を出していれば、物に戻す（後に選んだ方を出す。M1）。
        void Select(GameObjectHandle handle) {
            ClearInspectedAsset();
            m_selected = handle;
            m_selection.clear();
            if (handle != GameObjectHandle{}) {
                m_selection.push_back(handle);
            }
        }

        /// @brief プロジェクトの窓で選んだ Material の資産を、インスペクターに出す（後に選んだ方を出す。Unity と同じ。Material の資産をインスペクターで直す M1）。
        ///        階層の選びはやめる（消す・複製などのキーが、見えていない物に効かないように）。階層の行・Scene の窓で物を選ぶ（同じ物を押し直しても）と、物に戻る。
        ///        場面を切り替えても出したまま。
        /// @param path     Game の Assets からの相対パス
        /// @param material 読んだ物（AssetManager::LoadMaterial。読めなければ nullptr で、インスペクターに読めないと出す）。出している間は持つので、
        ///                 生きている Material の資産になり、閉じる時と場面の切り替えの確かめ・▷ □ の戻しがそのまま効く
        void InspectMaterialAsset(std::filesystem::path path, std::shared_ptr<Material> material);

        /// @brief Material の資産を出すのをやめる（持っていた Material を手放す。出していなければ何もしない）。
        void ClearInspectedAsset() {
            m_inspectedMaterialPath.reset();
            m_inspectedMaterial.reset();
            m_isInspectedMaterialEditing = false;
        }

        /// @brief インスペクターに出している Material の資産（出していないか、読めなければ nullptr）。
        [[nodiscard]] const std::shared_ptr<Material>& GetInspectedMaterial() const { return m_inspectedMaterial; }

        /// @brief 出している Material の資産の様子（Application が Show の前に置く。M2・M3）。
        struct InspectedMaterialState final {
            bool m_isUnsaved = false; ///< ファイルと違う（頭の *）
            bool m_canSave = false;   ///< 「保存」を押せる（停止の間で、書ける）
            bool m_isPlaying = false; ///< 再生か一時停止の間（「再生中に直した値は □ で戻る」を出す。計画の問 3 の A）
            bool m_isBlocked = false; ///< □ で戻せなかった Material（E2 の R5。「Material の確かめを開く」を出す）
        };
        void SetInspectedMaterialState(const InspectedMaterialState& state) {
            m_isInspectedMaterialUnsaved = state.m_isUnsaved;
            m_canSaveInspectedMaterial = state.m_canSave;
            m_isInspectedMaterialPlaying = state.m_isPlaying;
            m_isInspectedMaterialBlocked = state.m_isBlocked;
        }

        /// @brief インスペクターの欄で、出している Material の資産を直し終えたか・値を置いたか（読むと消える。Application が保存していない印を比べ直す。M2）。
        [[nodiscard]] bool ConsumeInspectedMaterialEdited() { return std::exchange(m_isInspectedMaterialEdited, false); }

        /// @brief インスペクターの「保存」が押されたか（読むと消える。Application が SceneFileCommands::SaveMaterialAsset で書く。M2）。
        [[nodiscard]] bool ConsumeMaterialSaveRequest() { return std::exchange(m_isMaterialSaveRequested, false); }

        /// @brief インスペクターの「Material の確かめを開く」が押されたか（読むと消える。Application が SceneFileCommands::OpenKeptEditsWindow を呼ぶ。M3）。
        [[nodiscard]] bool ConsumeMaterialCheckRequest() { return std::exchange(m_isMaterialCheckRequested, false); }

        /// @brief インスペクターの「ファイルから読み直す」が押されたか（保存していない値があれば確かめた後。読むと消える。Application が
        ///        SceneFileCommands::ReloadMaterialAsset で読み直し、元に戻す命令を積む。M4）。
        [[nodiscard]] bool ConsumeMaterialReloadRequest() { return std::exchange(m_isMaterialReloadRequested, false); }

        /// @brief インスペクターが Material の資産を出しているか。
        [[nodiscard]] bool IsInspectingAsset() const { return m_inspectedMaterialPath.has_value(); }

        /// @brief 階層で選んでいる物の全部（Ctrl と Shift のクリックで複数。主の物 GetSelected を含む。古い Handle も入りうる。エンジン化の E3 ⑤）。
        [[nodiscard]] const std::vector<GameObjectHandle>& GetSelection() const { return m_selection; }

        /// @brief ギズモの入力の段（毎フレーム 1 回。DebugImGuiSystem::NewFrame の後、ゲームの更新の前に呼ぶ）。掴む・動かす・離す。
        /// @param scene     今の Scene（無ければ nullptr）
        /// @param shownView 前のフレームに描いた Game の窓の絵のカメラ（Scene の窓の物は SceneViewPanel::FindShownView。8c-2）（RenderFrame::m_mainView。描画の入力を集める前なので、前のフレームの値が残っている。
        ///                  掴む判定に使い、ドラッグの間は掴んだフレームの値で解く）
        /// @return このフレームのマウスをギズモが使うか（true なら Application が Input のマウスを取る）。窓を出さない間は、ドラッグを終えて false
        /// @param isInputBlocked ギズモの入力を受けないか（Game の窓の最大表示の間と、再生か一時停止の間の、閉じる前の確かめの間）。掴んでいれば終え、それまでの動きを元に戻せる命令にする
        [[nodiscard]] bool HandleGizmoInput(Scene* scene, const RenderView& shownView, bool isInputBlocked);

        /// @brief ギズモを掴んでいるか（閉じる頼みの 2 段目が見る）。
        [[nodiscard]] bool IsDraggingGizmo() const { return m_gizmo.IsDragging(); }

        /// @brief インスペクターに置いた値が、次の ApplyPendingFieldDrop を待っているか（閉じる頼みの 2 段目が見る）。
        [[nodiscard]] bool HasPendingFieldDrop() const { return m_fieldInspector.HasPendingReference(); }

        /// @brief 前のフレームにインスペクターの資産と物の欄へ引っ張って置いた値を入れる（毎フレーム、ゲームの更新の前に呼ぶ。エンジン化の E2 ②）。
        /// @param scene 今の Scene（無ければ nullptr。持ち主が消えていれば捨てる）
        void ApplyPendingFieldDrop(Scene* scene);

        /// @brief 階層の行の右クリック「プレハブとして保存」で選んだ物（取ると下ろす。エンジン化の E2 ⑥）。
        [[nodiscard]] std::optional<GameObjectHandle> TakePrefabSaveRequest() { return std::exchange(m_prefabSaveRequest, std::nullopt); }

        /// @brief 階層の右クリック・名前の欄・キー（Delete、F2 の後の名前、Ctrl+D、Ctrl+Z、Ctrl+Y）からの頼み（取ると下ろす。1 フレームに 1 つ。エンジン化の E3 ①）。
        ///        キーは、文字の欄を使っていない間だけ効く。Delete・Ctrl+D は、階層・インスペクター・Scene の窓が前のときだけ（問 7 の A）。
        [[nodiscard]] std::optional<SceneEditRequest> TakeEditRequest() { return std::exchange(m_editRequest, std::nullopt); }

        /// @brief 欄の値の変更（インスペクター、ギズモ、置いた値）を積む、元に戻すの列（Application が持つ。nullptr なら積まない。エンジン化の E3 ②）。
        void SetCommandHistory(EditorCommandHistory* history) { m_commands = history; }

        /// @brief 階層の行を、名前の欄にする（F2 と、メニューの帯の「編集 > 名前を変える」。エンジン化の E3 ①）。
        void BeginRename(GameObjectHandle handle) {
            m_renameTarget = handle;
            m_isRenameFocusPending = true;
            m_revealTarget = handle;
        }

        /// @brief 作った直後の物の行を、名前の欄にする（作る 3 つの道の後に Application が呼ぶ。複製・貼る・場面に置くでは呼ばない。C1 の問 1 の A）。
        ///        階層の窓がタブの裏にあれば前に出し（数フレームだけ頼む）、窓が見えたフレームに、閉じた親を開いて行まで巻き取る（問 3 の A）。
        void BeginRenameAfterCreate(GameObjectHandle handle) {
            m_renameTarget = handle;
            m_isRenameFocusPending = true;
            m_createdRenameTarget = handle;
            m_createdRenameFocusFrames = kCreatedRenameFocusFrames;
        }

        /// @brief 階層に引っ張って置いたプレハブのパス（Assets からの相対パスの UTF-8。取ると下ろす。根に置く。エンジン化の E2 ⑥）。
        [[nodiscard]] std::optional<std::string> TakeDroppedPrefab() { return std::exchange(m_droppedPrefab, std::nullopt); }

        /// @brief 前に呼んでから、インスペクターの欄で今の場面を直したか（直した値を入れた、置いた値を入れた）。呼ぶと下ろす（エンジン化の E2 ⑤。Application が
        ///        場面を変えた印を立てる）。
        [[nodiscard]] bool ConsumeSceneEdited() { return std::exchange(m_isSceneEdited, false); }

        /// @brief 今の場面に保存していない変更があるか（ギズモを描く窓の題名に * を付ける。Application が毎フレーム渡す）。
        void SetSceneDirty(bool isDirty) { m_isSceneDirty = isDirty; }

        /// @brief Scene の中の Material の欄の右クリック「Material を資産として保存」の口（FieldInspector に渡す。エンジン化の E2 ⑤）。
        void SetSaveMaterialAsAsset(std::function<void(std::shared_ptr<Material>)> saveMaterialAsAsset) { m_fieldInspector.SetSaveMaterialAsAsset(std::move(saveMaterialAsAsset)); }

        /// @brief 窓を出すかを切り替える（無効の間は Show が何もしない。保存しない）。
        /// @param isEnabled 出すなら true
        void SetEnabled(bool isEnabled) { m_isEnabled = isEnabled; }

        /// @brief 窓を出すか（起動時は true）。
        /// @return 出すなら true
        [[nodiscard]] bool IsEnabled() const { return m_isEnabled; }

    private:
        /// @brief 階層の木で押された項目（ShowHierarchyRow が返す）。
        struct HierarchyClick {
            GameObjectHandle m_handle;    ///< 押された GameObject
            bool m_isDoubleClick = false; ///< ダブルクリックか（選んでから寄る）
        };

        /// @brief 階層の木の、見えている 1 行（開いた親の下の子も並べた、平らな並び。DOD-1 の ⑥）。
        struct HierarchyRow final {
            const GameObject* m_object = nullptr; ///< 行の GameObject（借用。そのフレームの中だけ）
            int m_depth = 0;                      ///< 根からの深さ（字下げ）
            bool m_hasChildren = false;           ///< 子があるか（無ければ矢印の無い葉）
        };

        /// @brief 階層の窓（親の無い GameObject から、Transform の親子の木を出す）。押された GameObject は、木を出し終えてから選ぶ。
        /// @return 項目がダブルクリックされたら true（その GameObject を選んである。寄るのは呼び出し側）
        /// @note  木は、開いている行を平らに並べてから（HierarchyRow）、窓に見えている行だけを作る（ImGuiListClipper。DOD-1 の ⑥。前は物の数だけ
        ///        毎フレーム木の項目を作り、7,000 個で Debug の 1 フレームに 12 ms かかった）。
        [[nodiscard]] bool ShowHierarchyWindow(Scene* scene, DebugLanguage language);

        /// @brief object と、開いている子孫を、m_hierarchyRows の終わりに並べる（開いているかは ImGui の覚えから読む。既定は開いている。
        ///        m_revealAncestors の物は、覚えを開いた形に書き替えてから並べる。レーン E）。
        /// @param object 並べる GameObject
        /// @param depth  object の根からの深さ
        void CollectHierarchyRows(const GameObject& object, int depth);

        /// @brief 木の 1 行を出す（子に進まない。字下げは呼ぶ側）。
        /// @param row      出す行
        /// @param language 字の言語
        /// @return 押された項目（押されなければ std::nullopt。矢印で開閉しただけのときも、矢印のダブルクリックも std::nullopt）
        [[nodiscard]] std::optional<HierarchyClick> ShowHierarchyRow(const HierarchyRow& row, DebugLanguage language) const;

        /// @brief Scene の窓のクリックを頼み、済んだ結果で選ぶ（レーン E。Show の頭で、木を出す前に呼ぶ）。
        void HandleScenePick(Scene* scene);

        /// @brief Scene の窓で選んだ物を、次に出す階層の木で見せる（親を全部開き、その行まで巻き取る。レーン E）。
        void RevealInHierarchy(const GameObject& object);

        /// @brief 選んだ物とその子孫の持ち主を、縁を付ける物として EditorPicking に入れる（選んでいなければ空。レーン E）。
        void UpdateHighlightOwners(const GameObject* selected);

        /// @brief object へ、Scene の窓の編集用のカメラを寄せる（窓が隠れていても姿勢は変わる。ゲームのカメラは動かさない。8c-2b）。
        void FrameSelected(const GameObject& object);

        /// @brief インスペクターの窓（選んだ GameObject の有効、Transform、Component の一覧）。
        void ShowInspectorWindow(const Scene* scene, GameObject* selected, DebugLanguage language);

        /// @brief インスペクターに、出している Material の資産の頭（名前と保存していない印、パス、保存のボタン、使っている物の数）と値の欄を出す（M1・M2）。
        void ShowMaterialAssetInspector(const Scene* scene, DebugLanguage language);

        /// @brief ギズモの切り替えの 1 行（移動・回転・大きさのラジオボタンと、ローカルの軸のチェック。大きさのときはチェックを灰色にする。値は道具の値に書く。8c-2c）。
        void ShowGizmoToolbar(DebugLanguage language);

        /// @brief 道具の値（SceneEditTools）を、ギズモに写す（操作、軸の向き、置く所、刻み。刻みはギズモが収めた値を道具の値に戻す。毎フレーム。8c-2c）。
        void SyncGizmoWithTools();

        /// @brief Q / W / E / R（手・移動・回転・拡大）と X（ワールドとローカルの切り替え。拡大のときは効かない）のキーで、道具の値を切り替える（呼ぶ側がキーの条件を見る。8c-2c で Q を足した）。
        void SwitchToolsByKeys();

        /// @brief ギズモを出す画面（8c-2）。
        struct GizmoScreen {
            const RenderView* m_view = nullptr; ///< 絵を描いた視点（借用）
            Vector2 m_origin;                   ///< 絵の左上（ImGui の座標）
            Vector2 m_size;                     ///< 絵の大きさ（画素）
            bool m_isSceneView = false;         ///< Scene の窓か（false は Game の窓）
            bool m_isVisible = false;           ///< 絵が見えているか（見えないときは、ギズモを描かない）
        };

        /// @brief ギズモを出す画面（Scene の窓の絵が見えていれば Scene の窓、見えていなければ Game の窓。Game の窓が見えないときも、最後に出した絵の場所）。
        /// @param mainView Game の窓の絵の視点（RenderFrame::m_mainView。借用して返す）
        [[nodiscard]] GizmoScreen FindGizmoScreen(const RenderView& mainView) const;

        /// @brief ギズモに渡す「ImGui の上か」（Game の窓は DebugImGuiSystem::IsCapturingMouse、Scene の窓は IsMouseOverImGuiOutsideSceneView。どちらも、その窓の絵の上を除く）。
        [[nodiscard]] bool IsPointerOverImGui(const GizmoScreen& screen) const;

        /// @brief Transform の位置・回転（度）・大きさの欄。見出しの右クリックのメニューで、Transform をコードとしてコピーする。
        void ShowTransform(GameObject& object, DebugLanguage language);

        /// @brief Component の一覧。それぞれ、有効のチェックボックスと、開閉できる見出しの中の値（Component::OnDebugGui）。
        ///        見出しの右クリックのメニューで、その Component をコードとしてコピーする。
        void ShowComponentList(GameObject& object, DebugLanguage language);

        /// @brief インスペクターの一番下の「Component を足す」のボタンと、分類ごとの一覧・文字で探す欄（エンジン化の E3 ③。Unity の Add Component）。
        void ShowAddComponentButton(const GameObject& object, DebugLanguage language);

        /// @brief 表示する回転（度）を、object の今の回転から作り直すかを決めて、作り直す。
        /// @note  別の物を選んだときは Quaternion::ToEuler の度。同じ物の回転が変わったとき（ギズモ、Game のコード）は、出していた度に最も近い度
        ///        （ToEulerNearest。度は ±180 を越えて続き、回り続ける物は増え続ける）。回転の欄を操作している間は作り直さない。
        void RefreshRotationCache(const GameObject& object);

        /// @brief object 全体（Transform と全部の Component）をコードにする（上のボタン）。
        [[nodiscard]] std::string BuildGameObjectCode(GameObject& object) const;

        /// @brief object の Transform を、SetLocalPosition などの呼び出しの形のコードにする（Transform の見出しの右クリック。
        ///        1 行目は名前のコメント。回転は表示している度）。
        [[nodiscard]] std::string BuildTransformCode(const GameObject& object) const;

        /// @brief code をクリップボードに入れ、「コピーした」を itemId の部品の横に出すように覚える。
        /// @param code   入れる文字（null 終端のまま ImGui::SetClipboardText に渡すので、std::string_view ではなく
        ///               const std::string& で受ける。CPP-CON-007 から外れる理由）
        /// @param itemId コピーを起こした部品の ImGuiID（ボタンか見出し）
        void CopyToClipboard(const std::string& code, std::uint32_t itemId);

        /// @brief itemId の部品でコピーしてから 2 秒の間、その横に「コピーした」を出す（部品の直後に呼ぶ）。
        void ShowCopiedMessage(std::uint32_t itemId, DebugLanguage language) const;

        const DebugImGuiSystem* m_imGuiSystem = nullptr; ///< 借用
        DebugDraw* m_debugDraw = nullptr;                ///< 借用
        const GameViewPanel* m_gameView = nullptr;       ///< 借用（ギズモの画面。Scene の窓の絵が見えていないとき。8c-1）
        SceneViewPanel* m_sceneView = nullptr;           ///< 借用（F と階層のダブルクリックで編集用のカメラを寄せ、絵が見えていればギズモの画面を読む。8c-2、8c-2b）
        SceneEditTools* m_tools = nullptr;               ///< 借用（道具の値。8c-2c）
        const EditorIcons* m_icons = nullptr;            ///< 借用（階層の行の印の絵。8c-2c）
        EditorPicking* m_picking = nullptr;              ///< 借用（Scene の窓のクリックで選ぶ口と、選んだ物の縁。レーン E）
        std::uint64_t m_pickRequestId = 0;               ///< 結果を待っている頼みの番号（0 は無し。レーン E）
        GameObjectHandle m_selectedAtPickRequest;        ///< 頼んだときに選んでいた物（結果を待つ間に選び直したら、結果を捨てる。レーン E）
        const Scene* m_pickScene = nullptr;              ///< 頼んだときの Scene（比べるだけで触らない。切り替えたら、頼みを捨てる。レーン E）
        std::vector<GameObjectHandle> m_revealAncestors; ///< 次に出す階層の木で開く、選んだ物の親（レーン E。空なら開かない）
        GameObjectHandle m_revealTarget;                 ///< 次に出す階層の木で、行まで巻き取る物（レーン E。空なら巻き取らない）
        /// @brief 階層の窓を前に出す頼みを続けるフレームの数（窓が畳まれていて見えない時に、ほかの窓の前を取り続けないため。C1）。
        static constexpr int kCreatedRenameFocusFrames = 3;
        GameObjectHandle m_createdRenameTarget;          ///< 作った直後に名前の欄にする物（階層の窓が見えたフレームに、親を開いて巻き取る。空なら無し。C1）
        int m_createdRenameFocusFrames = 0;              ///< 階層の窓を前に出す頼みの残りのフレーム（C1）
        std::vector<EditorPickOwner> m_highlightOwners;  ///< 縁を付ける物の持ち主（毎フレーム作り直す。確保を使い回す。レーン E）
        TransformGizmo m_gizmo;                          ///< 選んだ物を動かす・回す・大きさを変えるギズモ
        FieldInspector m_fieldInspector;                 ///< Component の欄の表（Describe）を並べる（エンジン化の E1 ③）
        /// @brief インスペクターの欄の参照の口（そのフレームの全部の Component で 1 つ。次のフレームの頭の ApplyPendingFieldDrop で使ってから手放す。
        ///        Scene の中の Material の "#m<番号>" の表を、置いた値を入れるときまで保ち、表が Material を持つので、そのフレームに外した Material も
        ///        描画の要求が借りている間は手放されない。エンジン化の E2 ③）
        std::unique_ptr<SceneFieldReferences> m_inspectorReferences;
        const Scene* m_inspectorReferencesScene = nullptr; ///< m_inspectorReferences の Scene（比べるだけ）
        std::optional<std::filesystem::path> m_inspectedMaterialPath; ///< インスペクターに出している Material の資産の、Assets からの相対パス（無ければ物を出す。M1）
        std::shared_ptr<Material> m_inspectedMaterial;                ///< その物（出している間は持つ。読めなければ nullptr）
        std::size_t m_inspectedMaterialUsers = 0;                     ///< 今の場面の中の、使っている物の数（CountMaterialAssetUsers）
        double m_inspectedMaterialCountTime = -1.0;                   ///< 数えた時（ImGui::GetTime。負なら次に数える）
        const Scene* m_inspectedMaterialCountScene = nullptr;         ///< 数えた場面（替わったら数え直す。比べるだけ）
        bool m_isInspectedMaterialUnsaved = false;                    ///< 出している Material が、ファイルと違うか（SetInspectedMaterialState。M2）
        bool m_canSaveInspectedMaterial = false;                      ///< 「保存」を押せるか（停止の間で、書ける。M2）
        bool m_isMaterialSaveRequested = false;                       ///< 「保存」が押された（ConsumeMaterialSaveRequest）
        bool m_isInspectedMaterialPlaying = false;                    ///< 再生の間か（SetInspectedMaterialState。M3）
        bool m_isInspectedMaterialBlocked = false;                    ///< □ で戻せなかった Material か（SetInspectedMaterialState。M3）
        bool m_isMaterialCheckRequested = false;                      ///< 「Material の確かめを開く」が押された（ConsumeMaterialCheckRequest。M3）
        bool m_isMaterialReloadRequested = false;                     ///< 「ファイルから読み直す」が押された（ConsumeMaterialReloadRequest。M4）
        bool m_shouldOpenMaterialReloadConfirm = false;               ///< 次のフレームに、読み直しの確かめを開く（M4）
        MaterialEditRecorder m_materialEdits;                         ///< 資産の Material の値の、直す前の写し（元に戻す命令にする。M3）
        AssetManager* m_materialEditAssets = nullptr;                 ///< 写しに使う AssetManager（借用。インスペクターを出すフレームに置く）
        bool m_isInspectedMaterialEditing = false;                    ///< 出している Material の欄を直している途中か（離したら直し終えた印にする）
        bool m_isInspectedMaterialEdited = false;                     ///< 直し終えたか・置いたか（ConsumeInspectedMaterialEdited）
        bool m_isPendingDropOnMaterial = false;                       ///< 引っ張って置いた値の持ち主が、出している Material か（M2）
        std::weak_ptr<Material> m_pendingDropMaterial;                ///< その Material（入れる時に、まだ出している物かを比べる）
        bool m_isSceneEdited = false; ///< インスペクターの欄で直したか（ConsumeSceneEdited）
        mutable std::optional<GameObjectHandle> m_prefabSaveRequest; ///< 「プレハブとして保存」を選んだ物（TakePrefabSaveRequest）
        mutable std::optional<SceneEditRequest> m_editRequest; ///< 場面の物の操作の頼み（TakeEditRequest。エンジン化の E3 ①）
        mutable GameObjectHandle m_renameTarget;               ///< 階層で名前の欄にしている行の物（空なら無し）
        mutable bool m_isRenameFocusPending = false;           ///< 次に名前の欄を出すとき、文字を入れ直して打てる形にする
        mutable std::array<char, 256> m_renameBuffer{};        ///< 階層の名前の欄の文字
        std::array<char, 256> m_inspectorNameBuffer{};         ///< インスペクターの名前の欄の文字
        GameObjectHandle m_inspectorNameOwner;                 ///< m_inspectorNameBuffer がどの物の名前か
        bool m_isInspectorNameActive = false;                  ///< 前のフレームに、インスペクターの名前の欄を打っていたか（その間は入れ直さない）
        bool m_isHierarchyFocused = false;                     ///< 前の Show で、階層の窓が前だったか（キーの頼み）
        EditorCommandHistory* m_commands = nullptr;            ///< 借用（欄の値の変更を積む。エンジン化の E3 ②）
        std::optional<EditorObjectState> m_inspectorBefore;    ///< インスペクターで直し始める前の値（直していない間は毎フレーム写し直す）
        bool m_isInspectorEditing = false;                     ///< インスペクターの欄を直している途中か（欄を離したら、1 つの命令にして積む）
        std::optional<EditorObjectState> m_gizmoBefore;        ///< ギズモで掴む前の値（離したら、1 つの命令にして積む）
        std::array<char, 64> m_addComponentFilter{};           ///< 「Component を足す」の一覧の、文字で探す欄（E3 ③）
        bool m_isInspectorFocused = false;                     ///< 前の Show で、インスペクターの窓が前だったか（キーの頼み）
        std::optional<std::string> m_droppedPrefab;          ///< 階層に置いたプレハブ（TakeDroppedPrefab）
        bool m_isSceneDirty = false;  ///< 保存していない変更があるか（SetSceneDirty）
        GameObjectHandle m_pendingDropObject;            ///< 欄に引っ張って置いた値の持ち主の物（エンジン化の E2 ②）
        const Component* m_pendingDropComponent = nullptr; ///< その Component（比べるだけ。読まない）
        GameObjectHandle m_selected;                     ///< 選んでいる GameObject（主の物。インスペクターとギズモ。毎フレーム Resolve する）
        std::vector<GameObjectHandle> m_selection;       ///< 選んでいる物の全部（主の物を含む。Ctrl と Shift のクリック。エンジン化の E3 ⑤）
        std::optional<GameObjectHandle> m_pendingSingleSelect; ///< 複数選びの 1 つを押した物（離すまで引っ張らなければ、それだけを選ぶ）
        std::vector<HierarchyRow> m_hierarchyRows;       ///< 階層の木の見えている行（毎フレーム並べ直す。確保を使い回す。DOD-1 の ⑥）
        GameObjectHandle m_rotationTarget;               ///< m_rotationDegrees がどの GameObject の値か
        Quaternion m_lastRotation;                       ///< m_rotationDegrees を作った、または最後に書いた回転
        Vector3 m_rotationDegrees;                       ///< 表示している回転（度。pitch、yaw、roll。回転が変わったら、この値に最も近い度で作り直す）
        double m_lastCopyTime = -1.0;                    ///< 最後にコピーした時刻（ImGui::GetTime。「コピーした」を出す間に使う）
        std::uint32_t m_lastCopyItemId = 0;              ///< 最後にコピーを起こした部品の ImGuiID（「コピーした」を出す場所。0 は無し）
        bool m_isEnabled = true;
        bool m_isGizmoOnSceneView = false; ///< 前の入力の段で、ギズモの画面が Scene の窓だったか（替わったら、ドラッグを終える。8c-2）
        bool m_isEditingRotation = false;  ///< 前のフレームで回転の欄を操作していたか（その間は読み直さない）
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
