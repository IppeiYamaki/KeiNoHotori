#include "Engine/DebugTools/SceneDebugPanel.h"

#if ENGINE_DEBUG_TOOLS

#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <format>
#include <cstdint>
#include <algorithm>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "Engine/DebugTools/CodeCommentDebugGui.h"
#include "Engine/DebugTools/DebugImGuiSystem.h"
#include "Engine/DebugTools/EditorCommands.h"
#include "Engine/DebugTools/EditorDragDrop.h"
#include "Engine/DebugTools/EditorIconWidgets.h"
#include "Engine/DebugTools/EditorIcons.h"
#include "Engine/DebugTools/FieldCode.h"
#include "Engine/DebugTools/GameViewPanel.h"
#include "Engine/DebugTools/ImGuiDebugGui.h"
#include "Engine/DebugTools/MaterialAssetInspect.h"
#include "Engine/DebugTools/SceneEditTools.h"
#include "Engine/DebugTools/SceneViewPanel.h"
#include "Engine/Render/DebugDraw.h"
#include "Engine/Render/EditorPicking.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Scene/Component.h"
#include "Engine/Scene/Components/AudioSource.h"
#include "Engine/Scene/Components/CameraComponent.h"
#include "Engine/Scene/Components/LightComponent.h"
#include "Engine/Scene/Components/MeshRenderer.h"
#include "Engine/Scene/Components/ParticleEmitter.h"
#include "Engine/Scene/Components/SceneViewCameraController.h"
#include "Engine/Scene/Components/UiImage.h"
#include "Engine/Scene/Components/UiText.h"
#include "Engine/Scene/DebugCode.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/IDebugGui.h"
#include "Engine/Scene/Reflection/MaterialFields.h"
#include "Engine/Scene/Reflection/TypeRegistry.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/Serialization/SceneFieldReferences.h"
#include "Engine/Scene/Serialization/SceneFile.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/CodeLiteral.h"
#include "Engine/Utility/Math/EulerAngles.h"
#include "Engine/Utility/Math/MathConstants.h"
#include "Engine/Utility/StringConvert.h"
#include "ThirdParty/imgui/imgui.h"
// 見出しの開閉を覚える鍵（ImHashStr）に使う内部の API（最初の配置は 8c-1 から DebugImGuiSystem の既定の配置）。
// ImGui の版は固定している（FW12-LIB-001）
#include "ThirdParty/imgui/imgui_internal.h"

static_assert(sizeof(ImGuiID) == sizeof(std::uint32_t), "SceneDebugPanel keeps ImGuiID as std::uint32_t.");

namespace Engine {
    namespace {
        /// @brief 名前を、名前の欄の文字に写す（長い名前は欄の大きさで切る）。
        void CopyNameToBuffer(const std::string& name, std::array<char, 256>& buffer) {
            const std::size_t length = std::min(name.size(), buffer.size() - 1);
            std::memcpy(buffer.data(), name.data(), length);
            buffer[length] = '\0';
        }

        constexpr const char* kHierarchyWindowId = "Hierarchy"; ///< 階層の窓の ID（題名の ### の後ろ。imgui.ini の名前になる）
        constexpr const char* kInspectorWindowId = "Inspector"; ///< インスペクターの窓の ID
        constexpr float kAxisLength = 1.0f;                     ///< 選んだ GameObject の軸の線の長さ
        constexpr double kCopiedMessageSeconds = 2.0;           ///< 「コピーした」を出す秒数
        constexpr std::string_view kScopeSeparator = "::";      ///< 型の名前の、名前空間とクラスの区切り
        constexpr float kComponentSpacing = 4.0f;               ///< インスペクターの Component の間の線の、上と下の余白（ピクセル。8c-2）
        constexpr float kInspectorIndent = 8.0f;                ///< インスペクターの、開いた見出し（Transform と各 Component）の中身の字下げ（ピクセル。8c-2）

        /// @brief 階層の行の印（物の種類。部品で決め、カメラ > 光 > 粒 > 音 > UI > 形 > ふつうの物 の順に、先に当たった物。8c-2c）。
        [[nodiscard]] EditorIcon FindHierarchyIcon(const GameObject& object) {
            if (object.HasComponent<CameraComponent>()) {
                return EditorIcon::Camera;
            }
            if (object.HasComponent<LightComponent>()) {
                return EditorIcon::Light;
            }
            if (object.HasComponent<ParticleEmitter>()) {
                return EditorIcon::Particles;
            }
            if (object.HasComponent<AudioSource>()) {
                return EditorIcon::SoundOn;
            }
            if (object.HasComponent<UiImage>() || object.HasComponent<UiText>()) {
                return EditorIcon::Ui;
            }
            if (object.HasComponent<MeshRenderer>()) {
                return EditorIcon::Mesh;
            }
            return EditorIcon::Object;
        }

        /// @brief インスペクターの見出し（Transform と各 Component）の色（8c-2）。
        /// @note  既定の見出しの色は半透明で、値の欄の地の色とほとんど同じ暗い青に見える。それより明るい不透明な色にして、見出しを区切りとして目立たせる。
        constexpr ImVec4 kInspectorHeaderColor(0.22f, 0.33f, 0.49f, 1.0f);
        constexpr ImVec4 kInspectorHeaderHoveredColor(0.28f, 0.42f, 0.62f, 1.0f); ///< マウスが上にある間
        constexpr ImVec4 kInspectorHeaderActiveColor(0.32f, 0.48f, 0.70f, 1.0f);  ///< 押している間

        /// @brief 生きている間、見出しの色（ImGuiCol_Header と、マウスが上にある間と押している間の色）を、インスペクターの見出しの色にする RAII の部品。
        /// @note  見出しを描く間だけ作る（値の欄の木や選べる行も ImGuiCol_Header を使うので、中身まで色を替えない）。
        class InspectorHeaderColorScope final {
        public:
            InspectorHeaderColorScope() {
                ImGui::PushStyleColor(ImGuiCol_Header, kInspectorHeaderColor);
                ImGui::PushStyleColor(ImGuiCol_HeaderHovered, kInspectorHeaderHoveredColor);
                ImGui::PushStyleColor(ImGuiCol_HeaderActive, kInspectorHeaderActiveColor);
            }
            ~InspectorHeaderColorScope() { ImGui::PopStyleColor(3); }
            InspectorHeaderColorScope(const InspectorHeaderColorScope&) = delete;
            InspectorHeaderColorScope& operator=(const InspectorHeaderColorScope&) = delete;
        };

        /// @brief 3 つとも有限の値か（Ctrl + クリックで打った inf や nan を捨てるため）。
        [[nodiscard]] bool IsFinite(std::span<const float, 3> values) { return std::isfinite(values[0]) && std::isfinite(values[1]) && std::isfinite(values[2]); }

        /// @brief 階層とインスペクターに出す名前（空なら「(名前なし)」）。
        [[nodiscard]] const char* GetDisplayName(const GameObject& object, DebugLanguage language) {
            return object.GetName().empty() ? SelectDebugText(language, "(名前なし)", "(no name)") : object.GetName().c_str();
        }

        /// @brief コピーのコメントの行に入れる文字（改行などの制御文字と \ は空白にする。行の終わりの \ は次の行をコメントにつなぐため）。
        [[nodiscard]] std::string ToCommentText(std::string_view source) {
            std::string text(source);
            for (char& c : text) {
                const unsigned char code = static_cast<unsigned char>(c);
                if (code < 0x20 || code == 0x7F || c == '\\') {
                    c = ' ';
                }
            }
            return text;
        }

        /// @brief コピーのコメントの 1 行（頭に // 、終わりに改行を付ける。中の文字は ToCommentText で整える）。
        [[nodiscard]] std::string ToCommentLine(std::string_view text) { return "// " + ToCommentText(text) + "\n"; }

        /// @brief C++ の識別子の形か（ASCII の英字・数字・_ だけで、数字で始まらない。キーワードかは見ない）。
        [[nodiscard]] bool IsIdentifier(std::string_view text) {
            const auto isIdentifierChar = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; };
            bool isIdentifier = !text.empty() && !(text[0] >= '0' && text[0] <= '9');
            for (const char c : text) {
                isIdentifier = isIdentifier && isIdentifierChar(c);
            }
            return isIdentifier;
        }

        /// @brief コピーの受け手の変数名。名前の先頭の A-Z を小文字にしたもの（名前が識別子にならなければ gameObject）。
        /// @note  Transform と Component の行で同じ名前にする（貼った後に、1 つの名前を置き換えれば直せる）。
        [[nodiscard]] std::string MakeVariableName(std::string_view name) {
            if (!IsIdentifier(name)) {
                return "gameObject";
            }
            std::string variable(name);
            if (variable[0] >= 'A' && variable[0] <= 'Z') {
                variable[0] = static_cast<char>(variable[0] - 'A' + 'a');
            }
            return variable;
        }

        /// @brief コピーの 1 行目の、名前のコメント（名前が空なら空の文字）。
        [[nodiscard]] std::string BuildNameComment(const GameObject& object) { return object.GetName().empty() ? std::string() : ToCommentLine(object.GetName()); }

        /// @brief 型の名前を、そのままコードに書けるか（識別子を :: でつないだ形だけ。無名の名前空間とテンプレートの型は書けないとする）。
        [[nodiscard]] bool IsCodeTypeName(std::string_view typeName) {
            std::size_t start = 0;
            std::size_t separator = typeName.find(kScopeSeparator);
            while (separator != std::string_view::npos) {
                if (!IsIdentifier(typeName.substr(start, separator - start))) {
                    return false;
                }
                start = separator + kScopeSeparator.size();
                separator = typeName.find(kScopeSeparator, start);
            }
            return IsIdentifier(typeName.substr(start));
        }

        /// @brief components の index より前にある、同じ型の Component の数（取り除く予約をしたものも数える。GetComponent<T>() もそれを返すため）。
        /// @note  見出しの開閉を覚える鍵と、コピーの「同じ型の 2 つ目から先」の両方で使う（数え方を 1 つにする）。
        [[nodiscard]] std::size_t CountSameTypeBefore(std::span<Component* const> components, std::size_t index) {
            std::size_t count = 0;
            for (std::size_t i = 0; i < index; ++i) {
                count += components[i]->GetTypeId() == components[index]->GetTypeId() ? 1 : 0;
            }
            return count;
        }

        /// @brief Transform の 3 行（受け手は <variable>.GetTransform().。回転は rotationDegrees の度）。
        [[nodiscard]] std::string BuildTransformLines(const Transform& transform, std::string_view variable, const Vector3& rotationDegrees) {
            const std::string receiver = std::string(variable) + ".GetTransform().";
            std::string code;
            code += receiver + "SetLocalPosition(" + ToCodeLiteral(transform.GetLocalPosition()) + ");\n";
            code += receiver + "SetLocalRotation(Engine::Quaternion::FromEuler(" + ToDegreeCodeLiteral(rotationDegrees.x) + ", " + ToDegreeCodeLiteral(rotationDegrees.y) + ", " +
                ToDegreeCodeLiteral(rotationDegrees.z) + "));\n";
            code += receiver + "SetLocalScale(" + ToCodeLiteral(transform.GetLocalScale()) + ");\n";
            return code;
        }

        /// @brief 1 つの Component の行（受け手は <variable>.GetComponent<型>().）。説明のコメントは日本語に固定する（UI の言語でコピーを変えない）。
        /// @param component     書く Component（束が空なら OnDebugGui をもう一度呼ぶので、const にしない）
        /// @param variable      GameObject の変数名
        /// @param sameTypeIndex GameObject の中で同じ型の何番目か（0 から。CountSameTypeBefore の値）
        /// @return 行（どれも改行で終わる）
        [[nodiscard]] std::string BuildComponentLines(Component& component, std::string_view variable, std::size_t sameTypeIndex) {
            const std::string typeName = component.GetTypeId().GetDebugName();
            // 黙って落とさずに、理由を 1 行で書く
            if (component.IsPendingDestroy()) {
                return ToCommentLine(typeName + ": 取り除く予約が済んでいるので、コピーしない");
            }
            // 欄の表（Describe）のある型は、表から作った行を先に並べ、型の BuildDebugCode の残り（表で書けない物）を後に足す（エンジン化の E1 ④）
            DebugCode code;
            if (!TryBuildComponentDebugCode(component, code)) {
                return ToCommentLine(typeName + ": OnStart の前なので、値を出していない");
            }
            const ComponentTypeRegistration* registration = TypeRegistry::FindComponent(component.GetTypeId());
            const bool hasFieldTable = registration != nullptr && registration->m_fields != nullptr && !registration->m_fields->m_fields.empty();
            // 表が無く、空の束なら、窓に出さない IDebugGui で OnDebugGui をもう一度呼び、欄の値をコメントにする
            // （欄の関数はいつも false を返すので、値は変わらない。FW12-DBG-003）
            if (!hasFieldTable && code.m_calls.empty() && code.m_snapshotCalls.empty() && code.m_comments.empty()) {
                CodeCommentDebugGui commentGui;
                if (component.TryShowDebugGui(commentGui)) {
                    code.m_comments = commentGui.GetComments();
                }
            }

            // GetComponent<T>() は同じ型の 1 つ目しか返さず、型の名前を書けない型は GetComponent<T>() と書けない。
            // そのときは、違う Component に書くコードや通らないコードを作らないように、受け手を使う行をコメントにし、理由を前に書く
            const bool isCodeTypeName = IsCodeTypeName(typeName);
            const bool isReceiverWritable = isCodeTypeName && sameTypeIndex == 0;
            const bool hasReceiverLines = !code.m_calls.empty() || !code.m_snapshotCalls.empty() || !component.IsEnabled();
            const std::string receiver = std::string(variable) + ".GetComponent<" + typeName + ">().";
            std::string lines;
            if (!isReceiverWritable && hasReceiverLines) {
                if (!isCodeTypeName) {
                    lines += ToCommentLine(typeName + ": 型の名前をコードに書けないので、呼び出しをコメントにした");
                }
                else {
                    lines += ToCommentLine(typeName + "（同じ型の " + std::to_string(sameTypeIndex + 1) + " つ目）: GetComponent では 1 つ目しか指せないので、呼び出しをコメントにした");
                }
            }
            // 無効はデバッグのための切り替えなので、貼っただけで変わらないように、コメントにした呼び出しで出す
            if (!component.IsEnabled()) {
                lines += ToCommentLine(receiver + "SetEnabled(false); 無効");
            }
            if (code.m_calls.empty() && code.m_snapshotCalls.empty() && code.m_comments.empty()) {
                lines += ToCommentLine(typeName + ": コードにする値が無い");
                return lines;
            }
            for (const std::string& call : code.m_calls) {
                lines += isReceiverWritable ? receiver + call + ";\n" : ToCommentLine(receiver + call + ";");
            }
            for (const std::string& call : code.m_snapshotCalls) {
                lines += ToCommentLine(receiver + call + "; その瞬間の値");
            }
            for (const std::string& comment : code.m_comments) {
                lines += ToCommentLine(typeName + ": " + comment);
            }
            return lines;
        }

        /// @brief 直前の項目（見出し）の右クリックのメニュー（項目は「コードとしてコピー」）。直前の項目の直後に呼ぶ。
        /// @return 項目が押されたら true（押すとメニューが閉じる）
        [[nodiscard]] bool ShowCopyMenu(DebugLanguage language) {
            bool isPressed = false;
            // str_id を渡さないので、ID は見出しの ID になる（言語で変わらない。FW12-DBG-002）
            if (ImGui::BeginPopupContextItem()) {
                // メニューの項目は、押すと「変えた」の印（MarkItemEdited）を付ける。コピーは場面を変えないので付けない（インスペクターの欄をまとめて見る、
                // 場面を変えた印に入れない。9 の段のレーン J）
                ImGui::PushItemFlag(ImGuiItemFlags_NoMarkEdited, true);
                isPressed = ImGui::MenuItem(SelectDebugText(language, "コードとしてコピー###Copy as code", "Copy as code"));
                ImGui::PopItemFlag();
                ImGui::EndPopup();
            }
            return isPressed;
        }
    } // namespace

    SceneDebugPanel::SceneDebugPanel(DebugImGuiSystem& imGuiSystem, DebugDraw& debugDraw, const GameViewPanel& gameView, SceneViewPanel& sceneView, SceneEditTools& tools,
        const EditorIcons& icons, EditorPicking& picking)
        : m_imGuiSystem(&imGuiSystem)
        , m_debugDraw(&debugDraw)
        , m_gameView(&gameView)
        , m_sceneView(&sceneView)
        , m_tools(&tools)
        , m_icons(&icons)
        , m_picking(&picking) {
        // 既定の配置（8c-1）では、階層を左、インスペクターを右の上に置く
        imGuiSystem.RegisterDefaultDock(kHierarchyWindowId, DebugDockArea::Left);
        imGuiSystem.RegisterDefaultDock(kInspectorWindowId, DebugDockArea::RightTop);
        // 物の欄の下の「Material の値」の木を開いた資産の Material は、直す前の値を覚える（元に戻す命令にする。M3）
        m_fieldInspector.SetMaterialShown([this](const std::shared_ptr<Material>& material) {
            if (m_commands != nullptr && m_materialEditAssets != nullptr) {
                m_materialEdits.Track(*m_materialEditAssets, material);
            }
        });
    }

    void SceneDebugPanel::Show(Scene* scene, const RenderView& view, bool isGameRunning, bool isInputBlocked) {
        // 道具の切り替えのキー（Q / W / E / R と X）は、ImGui がキーボードを使っておらず（入力欄と欄のドラッグの間は効かない。Input のキーの印と同じ条件）、
        // 右ボタン（右ボタン + Q / W / E は飛ぶ操作）と修飾キーを押しておらず、ギズモのドラッグの間でないときだけ効かせる。再生の間（動いている間）は、Scene の窓に
        // フォーカスがあるときだけ（W などはゲームの物）。選んだ物が無くても、この窓（階層とインスペクター）を出していない間も効く（道具は Scene の窓の物。
        // 窓を出していない間は、HandleGizmoInput がドラッグを終えている。8c-2c）
        const ImGuiIO& io = ImGui::GetIO();
        const bool isKeyboardFree = !m_imGuiSystem->IsCapturingKeyboard();
        const bool canSwitchTools = isKeyboardFree && !io.KeyCtrl && !io.KeyShift && !io.KeyAlt && !io.MouseDown[ImGuiMouseButton_Right] && !m_gizmo.IsDragging() &&
            (!isGameRunning || m_sceneView->IsWindowFocused());
        if (canSwitchTools) {
            SwitchToolsByKeys();
        }
        SyncGizmoWithTools();
        if (!m_isEnabled) {
            // 窓を出さない間は、クリックで選ばず、縁も付けない（レーン E）
            m_picking->CancelPick();
            m_pickRequestId = 0;
            UpdateHighlightOwners(nullptr);
            return;
        }
        const DebugLanguage language = m_imGuiSystem->GetLanguage();

        // Scene の窓のクリックで選ぶ（レーン E。木を出す前に選び、同じフレームの木で開いて見せる）
        HandleScenePick(scene);
        const bool isDoubleClicked = ShowHierarchyWindow(scene, language);
        // F は、ImGui がキーボードを使っていない間だけ効かせる（入力欄と欄のドラッグの間は効かない。Input のキーの印と同じ条件。Game の窓の絵の上で押したボタンを
        // 持っている間は効く。8c-1）。押し続けの繰り返しでは寄り直さない
        const bool isFramePressed = isKeyboardFree && ImGui::IsKeyPressed(ImGuiKey_F, false);

        // 破棄された、Scene を切り替えた、同じ Scene を読み直したときは nullptr になるので、選択を空に戻す（ENG-OBJ-002）
        GameObject* selected = scene != nullptr ? scene->Resolve(m_selected) : nullptr;
        // 選んだ物の縁（レーン E。このフレームの Draw が、編集用の視点に描く）
        UpdateHighlightOwners(selected);
        // 消えた物は、複数選びからも外す（エンジン化の E3 ⑤）
        std::erase_if(m_selection, [scene](GameObjectHandle handle) { return scene == nullptr || scene->Resolve(handle) == nullptr; });
        if (selected != nullptr && std::find(m_selection.begin(), m_selection.end(), m_selected) == m_selection.end()) {
            m_selection.push_back(m_selected);
        }
        if (selected == nullptr) {
            m_selected = {};
        }
        else {
            // 木を出し終えてから寄る（ダブルクリックした物は、ShowHierarchyWindow で選んである）。カメラが動くのは次のフレームの描画から。
            // ギズモで掴んでいる間は寄らない（次のフレームでカメラが動くと、掴んだ物が跳ぶ）
            if ((isDoubleClicked || isFramePressed) && !m_gizmo.IsDragging()) {
                FrameSelected(*selected);
            }
            // 選んだ GameObject が画面のどこにあるかを、軸の線で示す（M で積んだ線も、このフレームに描かれる）
            m_debugDraw->Axis(selected->GetTransform().GetWorldMatrix(), kAxisLength);
            // ギズモの取っ手を、ギズモの画面（Scene の窓の絵が見えていれば Scene の窓、見えていなければ Game の窓。8c-2）の描画リストに、絵の左上を原点にして描く
            // （8c-1。同じ窓をもう一度 Begin して、絵の上に足す。窓が見えないときは描かない。「手」の道具の間は出さない。8c-2c）
            const GizmoScreen screen = FindGizmoScreen(view);
            if (screen.m_isVisible && IsGizmoTool(m_tools->m_tool)) {
                if (ImGui::Begin(screen.m_isSceneView ? SceneViewPanel::GetWindowTitle(language, m_isSceneDirty) : GameViewPanel::GetWindowTitle(language, m_isSceneDirty))) {
                    m_gizmo.Show(*selected, *screen.m_view, screen.m_size, screen.m_origin, TransformGizmo::ReadPointerFromImGui(screen.m_origin, IsPointerOverImGui(screen)));
                }
                ImGui::End();
            }
        }
        ShowInspectorWindow(scene, selected, language);
        // 場面の物の操作のキー（エンジン化の E3 ①。問 7 の A）: 文字の欄・欄のドラッグ・ギズモのドラッグの間は効かない。Ctrl+Z / Ctrl+Y（Ctrl+Shift+Z）はどの窓が前でも、
        // Delete・Ctrl+D・F2 は、階層・インスペクター・Scene の窓が前で、選んだ物があるときだけ（Game の窓で遊んでいる間に、うっかり消さない）
        const bool canUseEditKeys = !isInputBlocked && scene != nullptr && !io.WantTextInput && !ImGui::IsAnyItemActive() && !m_gizmo.IsDragging() && !m_editRequest.has_value();
        if (canUseEditKeys) {
            const bool isEditWindowFocused = m_isHierarchyFocused || m_isInspectorFocused || m_sceneView->IsWindowFocused();
            if (io.KeyCtrl && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_Z, true)) {
                m_editRequest = SceneEditRequest{ io.KeyShift ? SceneEditRequest::Kind::Redo : SceneEditRequest::Kind::Undo, {}, CreateObjectKind::Empty, {} };
            }
            else if (io.KeyCtrl && !io.KeyShift && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_Y, true)) {
                m_editRequest = SceneEditRequest{ SceneEditRequest::Kind::Redo, {}, CreateObjectKind::Empty, {} };
            }
            else if (isEditWindowFocused && io.KeyCtrl && !io.KeyShift && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_V, false)) {
                m_editRequest = SceneEditRequest{ SceneEditRequest::Kind::Paste, m_selected, CreateObjectKind::Empty, {} };
            }
            else if (isEditWindowFocused && m_selected != GameObjectHandle{} && io.KeyCtrl && !io.KeyShift && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_C, false)) {
                m_editRequest = SceneEditRequest{ SceneEditRequest::Kind::Copy, m_selected, CreateObjectKind::Empty, {} };
            }
            else if (isEditWindowFocused && m_selected != GameObjectHandle{}) {
                if (io.KeyCtrl && !io.KeyShift && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_D, false)) {
                    m_editRequest = SceneEditRequest{ SceneEditRequest::Kind::Duplicate, m_selected, CreateObjectKind::Empty, {} };
                }
                else if (!io.KeyCtrl && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
                    m_editRequest = SceneEditRequest{ SceneEditRequest::Kind::Delete, m_selected, CreateObjectKind::Empty, {} };
                }
                else if (!io.KeyCtrl && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_F2, false)) {
                    BeginRename(m_selected);
                }
            }
        }
    }

    void SceneDebugPanel::ApplyPendingFieldDrop(Scene* scene) {
        // 前のフレームの口は、置いた値を入れた後に手放す（下の return の全部の道で手放す）
        const std::unique_ptr<SceneFieldReferences> previousReferences = std::move(m_inspectorReferences);
        const Scene* const previousScene = m_inspectorReferencesScene;
        m_inspectorReferencesScene = nullptr;
        if (!m_fieldInspector.HasPendingReference()) {
            m_isPendingDropOnMaterial = false;
            return;
        }
        // インスペクターに出している Material の資産の欄に置いた値（M2）: まだ同じ物を出している間だけ入れる
        if (std::exchange(m_isPendingDropOnMaterial, false)) {
            const std::shared_ptr<Material> material = std::exchange(m_pendingDropMaterial, {}).lock();
            if (material != nullptr && material == m_inspectedMaterial && scene != nullptr) {
                bool isApplied = false;
                if (previousReferences != nullptr && previousScene == scene) {
                    isApplied = m_fieldInspector.ApplyPendingReference(*previousReferences);
                }
                else {
                    SceneFieldReferences references(*scene, &scene->GetServices().GetAssetManager());
                    isApplied = m_fieldInspector.ApplyPendingReference(references);
                }
                m_isInspectedMaterialEdited = isApplied || m_isInspectedMaterialEdited;
                // 前のフレームの Show で覚えた値（置く前の値）と比べて、元に戻す命令にする（M3）
                if (isApplied && m_commands != nullptr) {
                    static_cast<void>(m_materialEdits.Commit(*m_commands));
                }
            }
            else {
                m_fieldInspector.DiscardPendingReference();
            }
            m_pendingDropComponent = nullptr;
            return;
        }
        // 持ち主が消えていれば捨てる（Component のアドレスは比べるだけ）
        GameObject* object = scene != nullptr ? scene->Resolve(m_pendingDropObject) : nullptr;
        bool isAlive = false;
        if (object != nullptr) {
            for (const Component* component : std::as_const(*object).GetComponents()) {
                isAlive = isAlive || (component == m_pendingDropComponent && !component->IsPendingDestroy());
            }
        }
        if (isAlive) {
            // 前のフレームの口（"#m<番号>" の表を持つ）で入れる。Scene が替わっていれば新しい口
            // 置いた値も、元に戻せる命令にする（エンジン化の E3 ②）
            std::optional<EditorObjectState> before = m_commands != nullptr ? std::optional(CaptureObjectState(*object)) : std::nullopt;
            bool isApplied = false;
            if (previousReferences != nullptr && previousScene == scene) {
                isApplied = m_fieldInspector.ApplyPendingReference(*previousReferences);
            }
            else {
                SceneFieldReferences references(*scene, &scene->GetServices().GetAssetManager());
                isApplied = m_fieldInspector.ApplyPendingReference(references);
            }
            m_isSceneEdited = isApplied || m_isSceneEdited;
            if (isApplied && before) {
                EditorObjectState after = CaptureObjectState(*object);
                const std::size_t objectCount = IsSameObjectState(*before, after) ? 0 : 1;
                PushObjectStateChange(*m_commands, std::move(*before), std::move(after), std::format("値を置く（{}）", object->GetName()),
                    std::format("Set {}", object->GetName()));
                // 「Material の値」の木の中に置いた時は、資産の Material の値が変わる（物の値は同じ）。前のフレームに覚えた値と比べて積み、物の命令とまとめる（M3）
                const std::size_t count = objectCount + m_materialEdits.Commit(*m_commands);
                if (count >= 2) {
                    m_commands->MergeLast(count, std::format("値を置く（{}）", object->GetName()), std::format("Set {}", object->GetName()));
                }
            }
        }
        else {
            m_fieldInspector.DiscardPendingReference();
        }
        m_pendingDropComponent = nullptr;
    }

    bool SceneDebugPanel::HandleGizmoInput(Scene* scene, const RenderView& shownView, bool isInputBlocked) {
        // 「手」の道具の間は、ギズモを掴まない（左ドラッグは Scene の窓の平行移動。8c-2c）
        // ギズモで動かした値の元に戻す（エンジン化の E3 ②）: 掴んだら前の値を覚え、離したら（ドラッグが終わったら）前と後の値を 1 つの命令にして積む
        const auto commitGizmoChange = [this, scene] {
            if (!m_gizmoBefore || m_commands == nullptr || scene == nullptr) {
                m_gizmoBefore.reset();
                return;
            }
            if (GameObject* moved = scene->FindById(m_gizmoBefore->m_objectId)) {
                PushObjectStateChange(*m_commands, std::move(*m_gizmoBefore), CaptureObjectState(*moved), std::format("動かす（{}）", moved->GetName()),
                    std::format("Transform {}", moved->GetName()));
            }
            m_gizmoBefore.reset();
        };
        if (isInputBlocked || !m_isEnabled || !IsGizmoTool(m_tools->m_tool)) {
            m_gizmo.CancelDrag();
            commitGizmoChange();
            return false;
        }
        SyncGizmoWithTools();
        // 選んだ物は毎フレーム Resolve する（破棄と Scene の切り替えで nullptr になり、ギズモのドラッグも終わる。ENG-OBJ-002）
        GameObject* selected = scene != nullptr ? scene->Resolve(m_selected) : nullptr;
        const bool wasDragging = m_gizmo.IsDragging();
        std::optional<EditorObjectState> beforeDrag;
        if (!wasDragging && selected != nullptr && m_commands != nullptr && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            beforeDrag = CaptureObjectState(*selected); // 掴むのは押したフレームだけ
        }
        // 画面は、前のフレームに絵を出した窓（Scene の窓の絵が見えていれば Scene の窓、見えていなければ Game の窓。8c-2）。画面が替わったら、ドラッグを終える
        // （前の画面のカメラで掴んだ物を、別の画面のカメラで動かさない）。ImGui の上か（その窓の絵の上を除く）は DebugImGuiSystem が決める
        const GizmoScreen screen = FindGizmoScreen(shownView);
        if (screen.m_isSceneView != m_isGizmoOnSceneView) {
            m_gizmo.CancelDrag();
            m_isGizmoOnSceneView = screen.m_isSceneView;
        }
        const bool isUsingMouse =
            m_gizmo.HandlePointer(selected, *screen.m_view, screen.m_size, TransformGizmo::ReadPointerFromImGui(screen.m_origin, IsPointerOverImGui(screen)));
        if (!wasDragging && m_gizmo.IsDragging() && beforeDrag) {
            m_gizmoBefore = std::move(beforeDrag);
        }
        if (!m_gizmo.IsDragging() && m_gizmoBefore) {
            commitGizmoChange();
        }
        return isUsingMouse;
    }

    SceneDebugPanel::GizmoScreen SceneDebugPanel::FindGizmoScreen(const RenderView& mainView) const {
        GizmoScreen screen;
        if (const RenderView* const sceneView = m_sceneView->IsImageVisible() ? m_sceneView->FindShownView() : nullptr) {
            screen.m_view = sceneView;
            screen.m_origin = m_sceneView->GetImageOrigin();
            screen.m_size = m_sceneView->GetImageSize();
            screen.m_isSceneView = true;
            screen.m_isVisible = true;
            return screen;
        }
        // Game の窓（見えないときも、最後に出した絵の場所。掴み始めは、ImGui の上かで断る。8c-1 と同じ）
        screen.m_view = &mainView;
        screen.m_origin = m_gameView->GetImageOrigin();
        screen.m_size = m_gameView->GetImageSize();
        screen.m_isVisible = m_gameView->IsImageVisible();
        return screen;
    }

    bool SceneDebugPanel::IsPointerOverImGui(const GizmoScreen& screen) const {
        // Game の窓の絵の上は、ボタンを押していない間はゲームの物（IsCapturingMouse が false）。Scene の窓は ImGui の窓なので、絵の外の ImGui の上かを別に聞く（8c-2）
        return screen.m_isSceneView ? m_imGuiSystem->IsMouseOverImGuiOutsideSceneView() : m_imGuiSystem->IsCapturingMouse();
    }

    void SceneDebugPanel::SwitchToolsByKeys() {
        SceneEditTools& tools = *m_tools;
        if (ImGui::IsKeyPressed(ImGuiKey_Q, false)) {
            tools.m_tool = SceneEditTool::Hand;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_W, false)) {
            tools.m_tool = SceneEditTool::Move;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_E, false)) {
            tools.m_tool = SceneEditTool::Rotate;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_R, false)) {
            tools.m_tool = SceneEditTool::Scale;
        }
        // 拡大はいつもローカルの軸なので、X は効かせない（Scene の窓の上の帯とインスペクターの印を灰色にしているのと同じ）
        if (ImGui::IsKeyPressed(ImGuiKey_X, false) && tools.m_tool != SceneEditTool::Scale) {
            tools.m_space = tools.m_space == GizmoSpace::World ? GizmoSpace::Local : GizmoSpace::World;
        }
    }

    void SceneDebugPanel::SyncGizmoWithTools() {
        // 道具の値が正（Scene の窓の帯、キー、インスペクターが書く）。ギズモの値は、次に掴むときから効く（ドラッグの間は掴んだときのまま）
        SceneEditTools& tools = *m_tools;
        if (IsGizmoTool(tools.m_tool)) {
            m_gizmo.SetOperation(ToGizmoOperation(tools.m_tool));
        }
        m_gizmo.SetSpace(tools.m_space);
        m_gizmo.SetPivotMode(tools.m_pivotMode);
        // 刻みは、ギズモが範囲に収めた値を戻す（小さな窓に、収めた値が出る）
        m_gizmo.SetSnapValues(tools.m_snap);
        tools.m_snap = m_gizmo.GetSnapValues();
    }

    void SceneDebugPanel::ShowGizmoToolbar(DebugLanguage language) {
        // ドラッグの間は左を押しているので、ボタンは押せない（押せても、ドラッグは掴んだときの操作と軸の向きのまま）
        // 値は道具の値（Scene の窓の帯と共有。8c-2c）に書き、ギズモには毎フレーム SyncGizmoWithTools が写す。「手」の道具の間は、どれも選んでいない形
        const SceneEditTool tool = m_tools->m_tool;
        const auto showOperation = [&](const char* label, SceneEditTool value) {
            if (ImGui::RadioButton(label, tool == value)) {
                m_tools->m_tool = value;
            }
        };
        // ID は英語の見出しにそろえる（言語で変えない。FW12-DBG-002）
        showOperation(SelectDebugText(language, "移動 (W)###Move (W)", "Move (W)"), SceneEditTool::Move);
        ImGui::SameLine();
        showOperation(SelectDebugText(language, "回転 (E)###Rotate (E)", "Rotate (E)"), SceneEditTool::Rotate);
        ImGui::SameLine();
        showOperation(SelectDebugText(language, "大きさ (R)###Scale (R)", "Scale (R)"), SceneEditTool::Scale);
        ImGui::SameLine();
        // 大きさはいつもローカルの軸なので、チェックを入れた形で灰色にする
        const bool isScale = tool == SceneEditTool::Scale;
        bool isLocal = isScale || m_tools->m_space == GizmoSpace::Local;
        ImGui::BeginDisabled(isScale);
        if (ImGui::Checkbox(SelectDebugText(language, "ローカルの軸 (X)###Local axes (X)", "Local axes (X)"), &isLocal)) {
            m_tools->m_space = isLocal ? GizmoSpace::Local : GizmoSpace::World;
        }
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("%s", isScale ? SelectDebugText(language, "大きさはいつもローカルの軸", "Scale always uses the local axes") : SelectDebugText(language, "移動と回転の軸を、物の向きにする", "Move and rotate along the object's own axes"));
    }

    bool SceneDebugPanel::ShowHierarchyWindow(Scene* scene, DebugLanguage language) {
        bool isDoubleClicked = false;
        m_isHierarchyFocused = false;
        if (m_pendingSingleSelect) {
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                m_pendingSingleSelect.reset();
            }
            else if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                m_selection = { *m_pendingSingleSelect };
                m_pendingSingleSelect.reset();
            }
        }
        // 作った直後の名前の欄（C1）: 階層の窓がタブの裏にあれば前に出す（見えるまで、数フレームだけ頼む）
        if (m_createdRenameFocusFrames > 0) {
            ImGui::SetNextWindowFocus();
            --m_createdRenameFocusFrames;
        }
        if (ImGui::Begin(SelectDebugText(language, "階層###Hierarchy", "Hierarchy"))) {
            m_isHierarchyFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
            // 作った直後の物は、窓が見えたこのフレームに、閉じた親を開いて行まで巻き取る（木を並べる前に。消えていれば、名前の欄もやめる。C1）
            if (m_createdRenameTarget != GameObjectHandle{}) {
                const GameObject* const created = scene != nullptr ? std::as_const(*scene).Resolve(m_createdRenameTarget) : nullptr;
                if (created != nullptr) {
                    RevealInHierarchy(*created);
                }
                else if (m_renameTarget == m_createdRenameTarget) {
                    m_renameTarget = {};
                }
                m_createdRenameTarget = {};
                m_createdRenameFocusFrames = 0;
            }
            if (scene == nullptr) {
                ImGui::TextDisabled("%s", SelectDebugText(language, "Scene がありません", "No scene"));
            }
            else {
                // 開いている行を平らに並べる（根の順は Scene の根の並び。子は Transform の子の順。DOD-1 の ⑥）
                m_hierarchyRows.clear();
                for (const GameObject* object : std::as_const(*scene).GetRootObjects()) {
                    CollectHierarchyRows(*object, 0);
                }
                // 窓に見えている行だけを作る（行の高さは、ImGuiListClipper が最初の行で測る）。字下げは深さで付ける（行は木の項目を入れ子にしないので、
                // 開いた子の字下げを自分で足す）。木を出している間は何も変えない（押された GameObject は覚えておき、出し終えてから選ぶ）
                std::optional<HierarchyClick> clicked;
                const float indentSpacing = ImGui::GetStyle().IndentSpacing;
                ImGuiListClipper clipper;
                clipper.Begin(static_cast<int>(m_hierarchyRows.size()));
                // Scene の窓で選んだ物の行は、窓に見えていなくても作る（レーン E。ShowHierarchyRow が、その行まで巻き取る。Step の前に頼む）
                if (m_revealTarget != GameObjectHandle{}) {
                    const auto revealed = std::ranges::find_if(m_hierarchyRows, [this](const HierarchyRow& row) { return row.m_object->GetHandle() == m_revealTarget; });
                    if (revealed != m_hierarchyRows.end()) {
                        clipper.IncludeItemByIndex(static_cast<int>(revealed - m_hierarchyRows.begin()));
                    }
                }
                while (clipper.Step()) {
                    for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                        const HierarchyRow& row = m_hierarchyRows[static_cast<std::size_t>(i)];
                        const float indent = indentSpacing * static_cast<float>(row.m_depth);
                        if (indent > 0.0f) {
                            ImGui::Indent(indent);
                        }
                        if (const std::optional<HierarchyClick> rowClicked = ShowHierarchyRow(row, language)) {
                            clicked = rowClicked;
                        }
                        if (indent > 0.0f) {
                            ImGui::Unindent(indent);
                        }
                    }
                }
                if (clicked.has_value()) {
                    // 行を押したら、インスペクターは物に戻る（Material の資産を出していても。M1）
                    ClearInspectedAsset();
                    // Ctrl のクリックは足す・外す、Shift のクリックは主の物からの範囲（見えている行の並び）、ほかは 1 つだけ（エンジン化の E3 ⑤。Unity と同じ）
                    const ImGuiIO& clickIo = ImGui::GetIO();
                    const GameObjectHandle handle = clicked->m_handle;
                    const auto found = std::find(m_selection.begin(), m_selection.end(), handle);
                    if (clickIo.KeyCtrl && !clicked->m_isDoubleClick) {
                        if (found != m_selection.end()) {
                            m_selection.erase(found);
                            m_selected = m_selection.empty() ? GameObjectHandle{} : m_selection.back();
                        }
                        else {
                            m_selection.push_back(handle);
                            m_selected = handle;
                        }
                    }
                    else if (clickIo.KeyShift && m_selected != GameObjectHandle{} && !clicked->m_isDoubleClick) {
                        const auto rowOf = [this](GameObjectHandle target) {
                            return std::find_if(m_hierarchyRows.begin(), m_hierarchyRows.end(), [target](const HierarchyRow& row) { return row.m_object->GetHandle() == target; });
                        };
                        const auto anchor = rowOf(m_selected);
                        const auto end = rowOf(handle);
                        if (anchor != m_hierarchyRows.end() && end != m_hierarchyRows.end()) {
                            m_selection.clear();
                            const auto [first, last] = std::minmax(anchor, end);
                            for (auto row = first; row <= last; ++row) {
                                m_selection.push_back(row->m_object->GetHandle());
                            }
                        }
                        else {
                            m_selection = { handle };
                        }
                        m_selected = handle;
                    }
                    else if (found != m_selection.end() && m_selection.size() > 1 && !clicked->m_isDoubleClick) {
                        // 選んだ物の 1 つを押した: 引っ張れば全部を動かすので、離すまで（引っ張らなかったときだけ）1 つにしない
                        m_selected = handle;
                        m_pendingSingleSelect = handle;
                    }
                    else {
                        m_selected = handle;
                        m_selection = { handle };
                    }
                    isDoubleClicked = clicked->m_isDoubleClick;
                }
            }
        }
        // 行の下の空いた所にプレハブを引っ張って置くと、根に置く（エンジン化の E2 ⑥）
        if (scene != nullptr) {
            const ImVec2 available = ImGui::GetContentRegionAvail();
            ImGui::Dummy(ImVec2(std::max(available.x, 1.0f), std::max(available.y, ImGui::GetFrameHeight())));
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(kEditorPrefabPayload)) {
                    m_droppedPrefab = std::string(static_cast<const char*>(payload->Data), static_cast<std::size_t>(payload->DataSize));
                }
                // 階層の行を落とすと、根にする（エンジン化の E3 ④）
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(kEditorObjectPayload)) {
                    const std::optional<ObjectId> draggedId = ParseObjectId(std::string_view(static_cast<const char*>(payload->Data), static_cast<std::size_t>(payload->DataSize)));
                    if (const GameObject* dragged = draggedId ? std::as_const(*scene).FindById(*draggedId) : nullptr) {
                        m_editRequest = SceneEditRequest{ SceneEditRequest::Kind::Reparent, dragged->GetHandle(), CreateObjectKind::Empty, {}, 0, 0, {}, std::nullopt };
                    }
                }
                ImGui::EndDragDropTarget();
            }
            // 行の無い所の右クリック: 作る（根に、Scene の窓の注視点。エンジン化の E3 ①）
            if (ImGui::BeginPopupContextWindow("##HierarchyBackground", ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
                if (const std::optional<CreateObjectKind> kind = ShowCreateObjectMenuItems(language)) {
                    m_editRequest = SceneEditRequest{ SceneEditRequest::Kind::Create, {}, *kind, {} };
                }
                ImGui::EndPopup();
            }
        }
        ImGui::End();
        // 開くのと巻き取るのは、1 回の木で済ませる（窓が隠れていたフレームも、頼みは捨てる。次に見たときは、開いた木が残っている）
        m_revealAncestors.clear();
        m_revealTarget = {};
        return isDoubleClicked;
    }

    void SceneDebugPanel::HandleScenePick(Scene* scene) {
        // Scene を切り替えたら（読み直しも、同じアドレスでも Handle が古くなるので、結果は Resolve で外れる）、前の Scene の頼みを捨てる
        if (scene != m_pickScene) {
            m_picking->CancelPick();
            m_pickRequestId = 0;
            m_pickScene = scene;
        }
        // 前のフレームの頼みが描かれずに残っていたら（編集用の視点を描かなかったフレーム）、捨てる（後のフレームの絵の、同じ画素の物を選ばない）
        m_picking->DropUndrawnRequest();
        // このフレームのクリックを頼む（前の頼みは EditorPicking が捨てる）。このフレームの Draw が、編集用の視点を描くときに番号の的に描く
        if (const std::optional<Vector2> pixel = m_sceneView->TakeClickedPixel(); pixel && scene != nullptr) {
            m_pickRequestId = m_picking->RequestPick(static_cast<std::uint32_t>(pixel->x), static_cast<std::uint32_t>(pixel->y));
            m_selectedAtPickRequest = m_selected;
        }
        const std::optional<EditorPickResult> result = m_picking->PollResult();
        if (!result || result->m_requestId != m_pickRequestId || scene == nullptr) {
            return;
        }
        m_pickRequestId = 0;
        // 結果を待つ間に、階層やインスペクターで選び直したか、ギズモで掴んでいれば、その結果は捨てる（後の操作を上書きしない）
        if (m_selected != m_selectedAtPickRequest || m_gizmo.IsDragging()) {
            return;
        }
        // 当たった物をそのまま選ぶ（問 S2）。何も無い所（と、その間に消えた物）なら、選びを外す（問 S3）
        GameObject* const picked = scene->Resolve(GameObjectHandle::FromEditorPickOwner(result->m_owner));
        Select(picked != nullptr ? picked->GetHandle() : GameObjectHandle{});
        if (picked != nullptr) {
            RevealInHierarchy(*picked);
        }
    }

    void SceneDebugPanel::RevealInHierarchy(const GameObject& object) {
        // 親を下から上へ覚える（木を出すときに、この中の物を開く）
        m_revealAncestors.clear();
        for (const Transform* parent = object.GetTransform().FindParent(); parent != nullptr; parent = parent->FindParent()) {
            m_revealAncestors.push_back(parent->GetGameObject().GetHandle());
        }
        m_revealTarget = object.GetHandle();
    }

    void SceneDebugPanel::UpdateHighlightOwners(const GameObject* selected) {
        m_highlightOwners.clear();
        if (selected != nullptr) {
            // 選んだ物と、その子孫（Unity と同じく、子の形にも縁を付ける）。木を深さ優先でたどる
            std::vector<const Transform*> stack{ &selected->GetTransform() };
            while (!stack.empty()) {
                const Transform* const transform = stack.back();
                stack.pop_back();
                m_highlightOwners.push_back(transform->GetGameObject().GetHandle().ToEditorPickOwner());
                for (const Transform* child : transform->GetChildren()) {
                    stack.push_back(child);
                }
            }
        }
        m_picking->SetHighlightOwners(m_highlightOwners);
    }

    void SceneDebugPanel::CollectHierarchyRows(const GameObject& object, int depth) {
        const std::span<Transform* const> children = object.GetTransform().GetChildren();
        m_hierarchyRows.push_back(HierarchyRow{ &object, depth, !children.empty() });
        if (children.empty()) {
            return;
        }
        // 開いているか（ShowHierarchyRow の木の項目と同じ ID の覚え。覚えが無ければ、既定の開いた形（ImGuiTreeNodeFlags_DefaultOpen）と同じく開いている）。
        // Scene の窓で選んだ物の親は、覚えを開いた形に書き替える（レーン E。閉じた木の中の物も行が見えるように。行を並べる前に開くので、同じフレームの木に出る）
        const ImGuiID id = ImGui::GetID(static_cast<const void*>(&object));
        ImGuiStorage* const storage = ImGui::GetStateStorage();
        if (std::ranges::find(m_revealAncestors, object.GetHandle()) != m_revealAncestors.end()) {
            storage->SetInt(id, 1);
        }
        if (storage->GetInt(id, 1) == 0) {
            return;
        }
        for (const Transform* child : children) {
            CollectHierarchyRows(child->GetGameObject(), depth + 1);
        }
    }

    std::optional<SceneDebugPanel::HierarchyClick> SceneDebugPanel::ShowHierarchyRow(const HierarchyRow& row, DebugLanguage language) const {
        const GameObject& object = *row.m_object;
        // ダブルクリックは選んだ物へ寄るのに使うので、開閉は矢印だけにする。子は平らな行の並びで出すので、どの行も木の項目を入れ子にしない
        // （NoTreePushOnOpen。開いているかの覚えは、CollectHierarchyRows が同じ ID で読む）
        ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_NoTreePushOnOpen;
        if (!row.m_hasChildren) {
            flags |= ImGuiTreeNodeFlags_Leaf;
        }
        if (object.GetHandle() == m_selected || std::find(m_selection.begin(), m_selection.end(), object.GetHandle()) != m_selection.end()) {
            flags |= ImGuiTreeNodeFlags_Selected;
        }

        // 階層の中で止まっているものは灰色にする（色は自分の行だけに付ける）
        const bool isInactive = !object.IsActiveInHierarchy();
        if (isInactive) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        }
        const char* marker = object.IsPendingDestroy() ? SelectDebugText(language, " (破棄の予約)", " (pending destroy)") : "";
        // ID は GameObject のアドレスにする（同じ名前の GameObject があってもよく、名前に ## や % が入ってもよい）。ノードの文字は空にし、矢印の後ろに
        // 物の種類の印と名前を並べる（8c-2c。印と名前は押しを受けない部品なので、行のどこを押しても、行の幅いっぱいのノードの物）
        ImGui::TreeNodeEx(static_cast<const void*>(&object), flags, "%s", "");
        // 矢印で開閉しただけのときは選ばない（矢印のダブルクリックも、2 回目の押しで開閉するので寄らない）。
        // ダブルクリックの 2 回目の押しも IsItemClicked が true なので、IsItemHovered && IsMouseDoubleClicked と同じ条件になる。
        // 押しは、印と名前を出す前に読む（IsItemClicked と IsItemToggledOpen は、直前の部品（ノード）を見る）
        // Scene の窓で選んだ物の行まで巻き取る（レーン E。行を窓の真ん中に）
        if (object.GetHandle() == m_revealTarget) {
            ImGui::SetScrollHereY(0.5f);
        }
        std::optional<HierarchyClick> clicked;
        if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
            clicked = HierarchyClick{ object.GetHandle(), ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) };
        }
        // 右クリック「プレハブとして保存」（エンジン化の E2 ⑥。名前を打つ窓は Application の Scene のファイルの操作が出す）。窓の ID は、直前の行のノードの ID
        // （物のアドレス）にする（文字の ID にすると、行どうしで同じ ID になり、全部の行の窓が一緒に開く）
        // 右クリック: 作る ▸（この行の子）、複製、名前を変える、消す、プレハブとして保存、プレハブを外す（エンジン化の E3 ①。プレハブの中の物は、消す・複製・子を作るが
        // できない。問 6 の A）。窓を開いたら、その行を選ぶ（Unity と同じ。メニューの帯の「編集」も、選んだ物に効く）
        if (ImGui::BeginPopupContextItem()) {
            if (ImGui::IsWindowAppearing()) {
                clicked = HierarchyClick{ object.GetHandle(), false };
            }
            const bool isAlive = !object.IsPendingDestroy();
            const bool canEditTree = isAlive && !IsInsidePrefabInstance(object);
            const bool canAddChild = canEditTree && !IsPrefabInstanceRoot(object);
            if (ImGui::BeginMenu(SelectDebugText(language, "作る（子）###Create child", "Create child"), canAddChild)) {
                if (const std::optional<CreateObjectKind> kind = ShowCreateObjectMenuItems(language)) {
                    m_editRequest = SceneEditRequest{ SceneEditRequest::Kind::Create, object.GetHandle(), *kind, {} };
                }
                ImGui::EndMenu();
            }
            ImGui::Separator();
            if (ImGui::MenuItem(SelectDebugText(language, "複製###Duplicate", "Duplicate"), "Ctrl+D", false, canEditTree)) {
                m_editRequest = SceneEditRequest{ SceneEditRequest::Kind::Duplicate, object.GetHandle(), CreateObjectKind::Empty, {} };
            }
            if (ImGui::MenuItem(SelectDebugText(language, "名前を変える###Rename", "Rename"), "F2", false, isAlive)) {
                m_renameTarget = object.GetHandle();
                m_isRenameFocusPending = true;
            }
            if (ImGui::MenuItem(SelectDebugText(language, "消す###Delete", "Delete"), "Delete", false, canEditTree)) {
                m_editRequest = SceneEditRequest{ SceneEditRequest::Kind::Delete, object.GetHandle(), CreateObjectKind::Empty, {} };
            }
            ImGui::Separator();
            if (ImGui::MenuItem(SelectDebugText(language, "プレハブとして保存###Save as prefab", "Save as prefab"), nullptr, false, isAlive)) {
                m_prefabSaveRequest = object.GetHandle();
            }
            if (IsPrefabInstanceRoot(object) && ImGui::MenuItem(SelectDebugText(language, "プレハブを外す###Unpack prefab", "Unpack prefab"), nullptr, false, isAlive)) {
                m_editRequest = SceneEditRequest{ SceneEditRequest::Kind::Unpack, object.GetHandle(), CreateObjectKind::Empty, {} };
            }
            ImGui::EndPopup();
        }
        // 行を引っ張ると、インスペクターの物の欄に置ける（中身は物の ID の文字。エンジン化の E2 ②）
        if (ImGui::BeginDragDropSource()) {
            const std::string idText = FormatObjectId(object.GetId());
            ImGui::SetDragDropPayload(kEditorObjectPayload, idText.data(), idText.size());
            ImGui::TextUnformatted(object.GetName().c_str());
            ImGui::EndDragDropSource();
        }
        // 行に落とすと、親と並びを替える（エンジン化の E3 ④）: 行の上の 4 分の 1 は前に、下の 4 分の 1 は後に（同じ親の兄弟）、真ん中は子にする（最後の子）。
        // 根の行の前後に落とすと根にする（根の並びは作った順のまま）
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(kEditorObjectPayload, ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect)) {
                const ImVec2 rowMin = ImGui::GetItemRectMin();
                const ImVec2 rowMax = ImGui::GetItemRectMax();
                const float edge = (rowMax.y - rowMin.y) * 0.25f;
                const float mouseY = ImGui::GetIO().MousePos.y;
                enum class DropZone { Before, Child, After };
                const DropZone zone = mouseY < rowMin.y + edge ? DropZone::Before : (mouseY > rowMax.y - edge ? DropZone::After : DropZone::Child);
                ImDrawList* const drawList = ImGui::GetWindowDrawList();
                const ImU32 color = ImGui::GetColorU32(ImGuiCol_DragDropTarget);
                if (zone == DropZone::Child) {
                    drawList->AddRect(rowMin, rowMax, color, 0.0f, 2.0f);
                }
                else {
                    const float y = zone == DropZone::Before ? rowMin.y : rowMax.y;
                    drawList->AddLine(ImVec2(rowMin.x, y), ImVec2(rowMax.x, y), color, 2.0f);
                }
                const std::optional<ObjectId> draggedId = ParseObjectId(std::string_view(static_cast<const char*>(payload->Data), static_cast<std::size_t>(payload->DataSize)));
                const GameObject* dragged = draggedId ? object.GetScene().FindById(*draggedId) : nullptr;
                if (payload->IsDelivery() && dragged != nullptr && dragged != &object) {
                    SceneEditRequest request{ SceneEditRequest::Kind::Reparent, dragged->GetHandle(), CreateObjectKind::Empty, {}, 0, 0, {}, std::nullopt };
                    const Transform* rowParent = object.GetTransform().FindParent();
                    if (zone == DropZone::Child) {
                        request.m_newParent = object.GetHandle();
                    }
                    else if (rowParent != nullptr) {
                        // 同じ親の中で下へ動かすときは、自分が抜けた分だけ番号が 1 つ前になる
                        std::size_t index = object.GetTransform().GetSiblingIndex() + (zone == DropZone::After ? 1 : 0);
                        if (dragged->GetTransform().FindParent() == rowParent && dragged->GetTransform().GetSiblingIndex() < index) {
                            --index;
                        }
                        request.m_newParent = rowParent->GetGameObject().GetHandle();
                        request.m_siblingIndex = index;
                    }
                    m_editRequest = request;
                }
            }
            ImGui::EndDragDropTarget();
        }
        // 印は字の色で出す（止まっている物は、字と同じく灰色になる）。印が読めていなければ、名前だけ
        ImGui::SameLine();
        const ImVec4 iconColor = ImGui::GetStyleColorVec4(ImGuiCol_Text);
        if (EditorIconImage(*m_icons, FindHierarchyIcon(object), iconColor.x, iconColor.y, iconColor.z, iconColor.w)) {
            ImGui::SameLine();
        }
        if (object.GetHandle() == m_renameTarget) {
            // 名前の欄（F2、右クリック「名前を変える」）。Enter か、ほかを押して外れたら変え、Esc でやめる（エンジン化の E3 ①）
            if (m_isRenameFocusPending) {
                CopyNameToBuffer(object.GetName(), m_renameBuffer);
                ImGui::SetKeyboardFocusHere();
                m_isRenameFocusPending = false;
            }
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::InputText("##Rename", m_renameBuffer.data(), m_renameBuffer.size(), ImGuiInputTextFlags_AutoSelectAll);
            if (ImGui::IsItemDeactivated()) {
                if (!ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                    m_editRequest = SceneEditRequest{ SceneEditRequest::Kind::Rename, object.GetHandle(), CreateObjectKind::Empty, std::string(m_renameBuffer.data()) };
                }
                m_renameTarget = {};
            }
        }
        else {
            ImGui::Text("%s%s", GetDisplayName(object, language), marker);
        }
        if (isInactive) {
            ImGui::PopStyleColor();
        }
        return clicked;
    }

    std::optional<CreateObjectKind> ShowCreateObjectMenuItems(DebugLanguage language) {
        std::optional<CreateObjectKind> chosen;
        const auto showItems = [&](int group) {
            for (const CreateObjectKind kind : kCreateObjectKinds) {
                if (GetCreateObjectGroup(kind) == group && ImGui::MenuItem(GetCreateObjectLabel(kind, language))) {
                    chosen = kind;
                }
            }
        };
        if (ImGui::MenuItem(GetCreateObjectLabel(CreateObjectKind::Empty, language))) {
            chosen = CreateObjectKind::Empty;
        }
        if (ImGui::BeginMenu(SelectDebugText(language, "基本形###3D Object", "3D Object"))) {
            showItems(1);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu(SelectDebugText(language, "光###Light", "Light"))) {
            showItems(2);
            ImGui::EndMenu();
        }
        if (ImGui::MenuItem(GetCreateObjectLabel(CreateObjectKind::Camera, language))) {
            chosen = CreateObjectKind::Camera;
        }
        return chosen;
    }

    void SceneDebugPanel::FrameSelected(const GameObject& object) {
        // Scene の窓の編集用のカメラを寄せる（窓が隠れていても姿勢は変わる。ゲームのカメラは動かさない。球を求められない物（Transform が有限でない）は、
        // Warn を出して寄らない。8c-2b から、Scene の窓の絵が見えていなくても、ゲームのカメラへは向けない）
        if (const std::optional<SceneViewCameraSphere> sphere = SceneViewCameraController::TryComputeFrameSphere(object)) {
            m_sceneView->FrameSphere(*sphere);
        }
    }

    void SceneDebugPanel::ShowInspectorWindow(const Scene* scene, GameObject* selected, DebugLanguage language) {
        m_isInspectorFocused = false;
        if (ImGui::Begin(SelectDebugText(language, "インスペクター###Inspector", "Inspector"))) {
            m_isInspectorFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
            if (IsInspectingAsset()) {
                ShowMaterialAssetInspector(scene, language);
            }
            else if (scene == nullptr) {
                ImGui::TextDisabled("%s", SelectDebugText(language, "Scene がありません", "No scene"));
            }
            else if (selected == nullptr) {
                ImGui::TextDisabled("%s", SelectDebugText(language, "階層で GameObject を選んでください", "Select a GameObject in the Hierarchy"));
            }
            else if (m_selection.size() > 1) {
                // 複数選び（エンジン化の E3 ⑤）: 同じ欄をまとめて変えるのは後の段。消す・複製・写す・親を替えるは、選んだ全部に効く
                ImGui::Text(SelectDebugText(language, "%zu 個を選んでいる", "%zu objects selected"), m_selection.size());
                ImGui::TextDisabled("%s", SelectDebugText(language, "値を見るときは、1 つだけを選ぶ（消す・複製・写す・親を替えるは全部に効く）",
                                              "Select one object to see its values (Delete, Duplicate, Copy and Reparent apply to all)"));
            }
            else {
                ImGui::PushID(selected);
                // 名前の欄（打ち終えたら変える。元に戻すの列に積む。エンジン化の E3 ①）。打っている間は、欄の文字を入れ直さない
                if (m_inspectorNameOwner != selected->GetHandle() || !m_isInspectorNameActive) {
                    CopyNameToBuffer(selected->GetName(), m_inspectorNameBuffer);
                    m_inspectorNameOwner = selected->GetHandle();
                }
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::InputText("##Name", m_inspectorNameBuffer.data(), m_inspectorNameBuffer.size());
                m_isInspectorNameActive = ImGui::IsItemActive();
                if (ImGui::IsItemDeactivatedAfterEdit()) {
                    m_editRequest = SceneEditRequest{ SceneEditRequest::Kind::Rename, selected->GetHandle(), CreateObjectKind::Empty, std::string(m_inspectorNameBuffer.data()) };
                }

                bool isActive = selected->IsActive();
                if (ImGui::Checkbox(SelectDebugText(language, "有効###Active", "Active"), &isActive)) {
                    std::optional<EditorObjectState> before = m_commands != nullptr ? std::optional(CaptureObjectState(*selected)) : std::nullopt;
                    selected->SetActive(isActive);
                    if (before) {
                        PushObjectStateChange(*m_commands, std::move(*before), CaptureObjectState(*selected),
                            std::format("{}（{}）", isActive ? "有効にする" : "無効にする", selected->GetName()), std::format("{} {}", isActive ? "Activate" : "Deactivate", selected->GetName()));
                    }
                    m_tools->m_hasUnsavedSceneEdits = true; // 場面を変えた印（レーン J）
                }
                if (selected->IsActive() && !selected->IsActiveInHierarchy()) {
                    ImGui::TextDisabled("%s", SelectDebugText(language, "親が無効なので止まっている", "Inactive because a parent is inactive"));
                }
                if (selected->IsPendingDestroy()) {
                    ImGui::TextDisabled("%s", SelectDebugText(language, "破棄の予約が済んでいる", "Pending destroy"));
                }

                RefreshRotationCache(*selected);
                // 上のボタンは GameObject 全体をコピーする（Transform か Component 1 つだけなら、見出しの右クリックのメニュー）
                const bool isCopyPressed = ImGui::Button(SelectDebugText(language, "コードとしてコピー###Copy as code", "Copy as code"));
                const ImGuiID copyButtonId = ImGui::GetItemID();
                ImGui::SetItemTooltip("%s", SelectDebugText(language, "GameObject 全体（Transform と Component）。見出しを右クリックすると、その部分だけ", "The whole GameObject (Transform and components). Right-click a header to copy only that part"));
                if (isCopyPressed) {
                    CopyToClipboard(BuildGameObjectCode(*selected), copyButtonId);
                }
                ShowCopiedMessage(copyButtonId, language);

                ShowGizmoToolbar(language);
                // 有効の欄・Transform・Component の欄のどれかを変えたら、場面を変えた印を立てる（プロジェクトの窓が、場面を切り替える前に確かめる。EndGroup は、
                // 中の項目が変えられた印を、まとめの項目に写す。9 の段のレーン J）
                // 欄の値の元に戻す（エンジン化の E3 ②。問 2 の A）: 直していない間は毎フレーム値を写し、直し始めたら写しを止め、まとまりの中の欄を離したら
                // （ドラッグを離す、文字の欄を出る、チェックを押した後）、前と後の値を 1 つの命令にして積む
                if (m_commands != nullptr && (!m_isInspectorEditing || !m_inspectorBefore || m_inspectorBefore->m_objectId != selected->GetId())) {
                    m_isInspectorEditing = false;
                    m_inspectorBefore = CaptureObjectState(*selected);
                    m_materialEdits.Reset(); // 「Material の値」の木の Material は、欄を出す時に覚え直す（M3）
                }
                m_materialEditAssets = &scene->GetServices().GetAssetManager();
                ImGui::BeginGroup();
                ShowTransform(*selected, language);
                ShowComponentList(*selected, language);
                ImGui::EndGroup();
                if (ImGui::IsItemEdited()) {
                    m_tools->m_hasUnsavedSceneEdits = true;
                    m_isInspectorEditing = m_commands != nullptr;
                }
                if (m_isInspectorEditing && !ImGui::IsItemActive() && m_inspectorBefore) {
                    EditorObjectState after = CaptureObjectState(*selected);
                    const std::size_t objectCount = IsSameObjectState(*m_inspectorBefore, after) ? 0 : 1;
                    PushObjectStateChange(*m_commands, std::move(*m_inspectorBefore), std::move(after), std::format("値を変える（{}）", selected->GetName()),
                        std::format("Change {}", selected->GetName()));
                    // 「Material の値」の木で資産の Material を直した分も積み、物の命令とまとめる（M3。物の値は参照だけなので、多くは Material の命令だけになる）
                    const std::size_t count = objectCount + m_materialEdits.Commit(*m_commands);
                    if (count >= 2) {
                        m_commands->MergeLast(count, std::format("値を変える（{}）", selected->GetName()), std::format("Change {}", selected->GetName()));
                    }
                    m_inspectorBefore.reset();
                    m_isInspectorEditing = false;
                }
                ShowAddComponentButton(*selected, language);
                ImGui::PopID();
            }
        }
        ImGui::End();
    }

    void SceneDebugPanel::InspectMaterialAsset(std::filesystem::path path, std::shared_ptr<Material> material) {
        // 階層の選びはやめる（後に選んだ方を出す。消す・複製などのキーが、見えていない物に効かないように）
        m_selected = {};
        m_selection.clear();
        m_pendingSingleSelect.reset();
        m_inspectedMaterialPath = std::move(path);
        m_inspectedMaterial = std::move(material);
        m_inspectedMaterialCountTime = -1.0; // 次に出すときに数える
        m_isInspectedMaterialUnsaved = false; // Application が、選んだ直後に比べて置く
        m_isInspectedMaterialEditing = false;
    }

    void SceneDebugPanel::ShowMaterialAssetInspector(const Scene* scene, DebugLanguage language) {
        ImGui::PushID("MaterialAsset");
        // 頭: 名前（ファイルの名前から .material.json を除いた物）とパス
        const std::filesystem::path& path = *m_inspectedMaterialPath;
        std::string name = PathToUtf8(path.filename());
        constexpr std::string_view kSuffix = ".material.json";
        if (name.size() > kSuffix.size()) {
            name.resize(name.size() - kSuffix.size());
        }
        // 保存していない印（*）は、書く JSON がファイルと違う時（Application が 0.5 秒ごとと、直した時と保存の後に比べる。M2）
        const bool isUnsaved = m_inspectedMaterial != nullptr && m_isInspectedMaterialUnsaved;
        ImGui::Text("Material: %s%s", name.c_str(), isUnsaved ? " *" : "");
        if (isUnsaved) {
            ImGui::SetItemTooltip("%s", SelectDebugText(language, "保存していない変更がある", "Has unsaved changes"));
        }
        ImGui::TextDisabled("%s", WideToUtf8(path.generic_wstring()).c_str());
        if (m_inspectedMaterial == nullptr) {
            ImGui::TextDisabled("%s", SelectDebugText(language, "読めない（理由はログの窓）", "Cannot be read (see the Log window)"));
            ImGui::PopID();
            return;
        }
        // 「保存」: この Material だけを書く（停止の間で、変えた時だけ押せる。Ctrl+S でも書く。M2）
        ImGui::BeginDisabled(!m_canSaveInspectedMaterial || !isUnsaved);
        if (ImGui::Button(SelectDebugText(language, "保存###SaveMaterialAsset", "Save###SaveMaterialAsset"))) {
            m_isMaterialSaveRequested = true;
        }
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("%s", SelectDebugText(language, "この Material だけをファイルに書く（停止の間だけ。Ctrl+S でも書く）",
            "Write only this material to its file (while stopped. Ctrl+S also writes it)"));
        // 「ファイルから読み直す」: 外（メモ帳など）で書き替えたファイルの値を入れ直す（見張りはしない。停止の間だけ。保存していない値があれば確かめる。M4。計画の問 7 の A）
        ImGui::SameLine();
        ImGui::BeginDisabled(m_isInspectedMaterialPlaying || m_isInspectedMaterialBlocked);
        if (ImGui::Button(SelectDebugText(language, "ファイルから読み直す###ReloadMaterialAsset", "Reload from file###ReloadMaterialAsset"))) {
            if (isUnsaved) {
                m_shouldOpenMaterialReloadConfirm = true;
            }
            else {
                m_isMaterialReloadRequested = true;
            }
        }
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("%s", SelectDebugText(language, "ファイルの値を、この Material に入れ直す（停止の間だけ。元に戻せる）",
            "Put the values in the file into this material again (while stopped; can be undone)"));
        if (std::exchange(m_shouldOpenMaterialReloadConfirm, false)) {
            ImGui::OpenPopup("###MaterialReloadConfirm");
        }
        if (ImGui::BeginPopupModal(SelectDebugText(language, "ファイルから読み直す###MaterialReloadConfirm", "Reload from file###MaterialReloadConfirm"), nullptr,
                ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted(SelectDebugText(language, "保存していない値を捨てて、ファイルから読み直しますか（元に戻すで戻せる）。",
                "Discard the unsaved values and reload from the file? (Undo brings them back.)"));
            if (ImGui::Button(SelectDebugText(language, "読み直す###Reload", "Reload###Reload"))) {
                m_isMaterialReloadRequested = true;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button(SelectDebugText(language, "やめる（Esc）###Cancel", "Cancel (Esc)###Cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        // □ で戻せなかった Material は、値を選ぶまで保存できない（E2 の R5）。再生の間に直した値は □ で戻る（計画の問 3 の A。M3）
        if (m_isInspectedMaterialBlocked) {
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f), "%s", SelectDebugText(language, "□ で戻せなかった。値を選ぶまで保存できない",
                "Could not be restored on Stop. Choose its values before saving"));
            ImGui::PopTextWrapPos();
            if (ImGui::Button(SelectDebugText(language, "Material の確かめを開く###OpenMaterialCheck", "Open material check###OpenMaterialCheck"))) {
                m_isMaterialCheckRequested = true;
            }
        }
        else if (m_isInspectedMaterialPlaying) {
            ImGui::TextDisabled("%s", SelectDebugText(language, "再生中に直した値は □ で戻る", "Values changed while playing return on Stop"));
        }
        // 使っている物の数（欄の値を読むので、選んだ時と 0.5 秒ごとと場面が替わった時だけ数える）
        if (scene == nullptr) {
            ImGui::TextDisabled("%s", SelectDebugText(language, "Scene がありません", "No scene"));
        }
        else {
            constexpr double kCountInterval = 0.5;
            const double now = ImGui::GetTime();
            if (m_inspectedMaterialCountTime < 0.0 || now - m_inspectedMaterialCountTime >= kCountInterval || m_inspectedMaterialCountScene != scene) {
                m_inspectedMaterialUsers = CountMaterialAssetUsers(*scene, *m_inspectedMaterial);
                m_inspectedMaterialCountTime = now;
                m_inspectedMaterialCountScene = scene;
            }
            ImGui::Text(SelectDebugText(language, "使っている物 %zu", "Used by %zu"), m_inspectedMaterialUsers);
            ImGui::SetItemTooltip("%s", SelectDebugText(language, "今の場面の中で、この Material を指している物の数", "Objects in the current scene that use this material"));
        }
        ImGui::Separator();
        // 値の欄（場面の物の Material の欄の下の「Material の値」と同じ表）。テクスチャなどの参照の文字は、今の場面の口で作る
        IFieldReferenceResolver* resolver = nullptr;
        if (scene != nullptr) {
            if (m_inspectorReferences == nullptr || m_inspectorReferencesScene != scene) {
                m_inspectorReferences = std::make_unique<SceneFieldReferences>(*scene, &scene->GetServices().GetAssetManager());
                m_inspectorReferencesScene = scene;
            }
            resolver = m_inspectorReferences.get();
        }
        // 直すと、同じ資産を使う全部の物の描画に出る（場面の物の「Material の値」と同じ）。欄を離したら直し終えた印にする（保存していない印を比べ直す。M2）。
        // 場面を変えた印は立てない（場面のファイルは変わらない）
        const bool hadPendingDrop = m_fieldInspector.HasPendingReference();
        // 直していない間は、毎フレーム直す前の値を覚え直す（元に戻す命令にする。M3）
        if (!m_isInspectedMaterialEditing) {
            m_materialEdits.Reset();
        }
        if (scene != nullptr && m_commands != nullptr) {
            m_materialEditAssets = &scene->GetServices().GetAssetManager();
            m_materialEdits.Track(*m_materialEditAssets, m_inspectedMaterial);
        }
        ImGui::BeginGroup();
        const bool isChanged = m_fieldInspector.Show(GetMaterialFields(), m_inspectedMaterial.get(), language, resolver);
        ImGui::EndGroup();
        if (isChanged || ImGui::IsItemEdited()) {
            m_isInspectedMaterialEditing = true;
        }
        if (m_isInspectedMaterialEditing && !ImGui::IsItemActive()) {
            m_isInspectedMaterialEditing = false;
            m_isInspectedMaterialEdited = true;
            if (m_commands != nullptr) {
                static_cast<void>(m_materialEdits.Commit(*m_commands));
            }
        }
        // 引っ張って置いた値は、次のフレームの頭で入れる（ApplyPendingFieldDrop。その時もまだ同じ物を出していれば）
        if (!hadPendingDrop && m_fieldInspector.HasPendingReference()) {
            m_isPendingDropOnMaterial = true;
            m_pendingDropMaterial = m_inspectedMaterial;
        }
        ImGui::PopID();
    }

    void SceneDebugPanel::ShowTransform(GameObject& object, DebugLanguage language) {
        // 見出しの文字はコードの型の名前なので訳さない。開閉は、Component の見出しと同じく型で覚える（どの GameObject を選んでも同じ）
        ImGui::SetNextItemStorageID(ImHashStr("Transform"));
        bool isOpen = false;
        {
            // 見出しの色を明るくする（Component の見出しと同じ色。8c-2）
            const InspectorHeaderColorScope headerColor;
            isOpen = ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen);
        }
        const ImGuiID headerId = ImGui::GetItemID();
        // メニューは見出しの直後に置く（直前の項目の ID を使うため）。右クリックしても見出しは開閉しない
        if (ShowCopyMenu(language)) {
            CopyToClipboard(BuildTransformCode(object), headerId);
        }
        ShowCopiedMessage(headerId, language);
        if (!isOpen) {
            m_isEditingRotation = false;
            return;
        }
        Transform& transform = object.GetTransform();
        // 中身は少し字下げする（見出しの下の塊だと分かるように。Component の中身と同じ。8c-2）
        ImGui::Indent(kInspectorIndent);

        // 欄にはローカルの値を写して渡し、変わって有限なら書き戻す（大きさの 0 と負の値は、Transform が受け付けるので止めない）
        const Vector3& position = transform.GetLocalPosition();
        float positionValues[3] = { position.x, position.y, position.z };
        if (ImGui::DragFloat3(SelectDebugText(language, "位置###Position", "Position"), positionValues, 0.01f, 0.0f, 0.0f, "%.3f") && IsFinite(positionValues)) {
            transform.SetLocalPosition(Vector3(positionValues[0], positionValues[1], positionValues[2]));
        }

        // 回転は覚えている度で出す（毎フレーム四元数から読み直すと、(100, 20, 0) が (80, -160, 180) に飛ぶ）
        float rotationValues[3] = { m_rotationDegrees.x, m_rotationDegrees.y, m_rotationDegrees.z };
        if (ImGui::DragFloat3(SelectDebugText(language, "回転（度）###Rotation (deg)", "Rotation (deg)"), rotationValues, 0.5f, 0.0f, 0.0f, "%.2f") && IsFinite(rotationValues)) {
            m_rotationDegrees = Vector3(rotationValues[0], rotationValues[1], rotationValues[2]);
            transform.SetLocalRotation(Quaternion::FromEuler(Math::ToRadians(m_rotationDegrees.x), Math::ToRadians(m_rotationDegrees.y), Math::ToRadians(m_rotationDegrees.z)));
            m_lastRotation = transform.GetLocalRotation();
        }
        m_isEditingRotation = ImGui::IsItemActive();

        const Vector3& scale = transform.GetLocalScale();
        float scaleValues[3] = { scale.x, scale.y, scale.z };
        if (ImGui::DragFloat3(SelectDebugText(language, "大きさ###Scale", "Scale"), scaleValues, 0.01f, 0.0f, 0.0f, "%.3f") && IsFinite(scaleValues)) {
            transform.SetLocalScale(Vector3(scaleValues[0], scaleValues[1], scaleValues[2]));
        }

        const Vector3 worldPosition = transform.GetWorldPosition();
        ImGui::TextDisabled("%s: %.3f, %.3f, %.3f", SelectDebugText(language, "ワールドの位置", "World position"), worldPosition.x, worldPosition.y, worldPosition.z);
        ImGui::Unindent(kInspectorIndent);
    }

    void SceneDebugPanel::ShowComponentList(GameObject& object, DebugLanguage language) {
        // 見出しの文字はコードの型の名前なので訳さない
        ImGui::SeparatorText("Component");
        const std::vector<Component*> components = object.GetComponents();
        if (components.empty()) {
            ImGui::TextDisabled("%s", SelectDebugText(language, "(無し)", "(none)"));
        }
        // 値の欄は、各 Component の OnDebugGui が、ImGui を含まない口（IDebugGui）を通して出す
        ImGuiDebugGui imGuiDebugGui(language);
        IDebugGui& gui = imGuiDebugGui;
        for (std::size_t i = 0; i < components.size(); ++i) {
            Component& component = *components[i];
            // 2 つ目から後は、前の Component との間に余白と線を入れる（別の Component だと見分けられるように。1 つ目の上は、区切りの文字「Component」の線。8c-2）
            if (i > 0) {
                ImGui::Dummy(ImVec2(0.0f, kComponentSpacing));
                ImGui::Separator();
                ImGui::Dummy(ImVec2(0.0f, kComponentSpacing));
            }
            // 同じ型の Component が 2 つあっても ID が重ならないように、Component のアドレスで囲む
            ImGui::PushID(&component);
            // 有効のチェックボックスは、見出しを閉じていても切り替えられるように、見出しの前に置く
            bool isEnabled = component.IsEnabled();
            if (ImGui::Checkbox("##Enabled", &isEnabled)) {
                component.SetEnabled(isEnabled);
            }
            ImGui::SameLine();

            // 開閉は「型」と「この GameObject の中で同じ型の何番目か」で覚える（別の GameObject を選んでも、Scene を読み直しても、
            // 同じ型の見出しは同じ開閉になる。同じ型が 2 つあっても別々に開閉できる）。型の名前を鍵に使うだけで、型の判定ではない
            const char* typeName = component.GetTypeId().GetDebugName();
            const std::size_t sameTypeIndex = CountSameTypeBefore(components, i);
            ImGui::SetNextItemStorageID(ImHashStr(typeName, 0, static_cast<ImGuiID>(sameTypeIndex)));
            const char* marker = "";
            if (component.IsPendingDestroy()) {
                marker = SelectDebugText(language, " (取り除く予約)", " (pending remove)");
            }
            else if (component.IsEnabled() && !component.IsActiveAndEnabled()) {
                marker = SelectDebugText(language, " (止まっている)", " (not running)");
            }
            // ID は "Header" に固定し、見える文字（型の名前と印）とは分ける（印や言語が変わっても同じ見出しのまま。FW12-DBG-002）
            bool isOpen = false;
            {
                // 見出しの色を明るくする（Transform の見出しと同じ色。8c-2）
                const InspectorHeaderColorScope headerColor;
                isOpen = ImGui::TreeNodeEx("Header", ImGuiTreeNodeFlags_CollapsingHeader | ImGuiTreeNodeFlags_DefaultOpen, "%s%s", typeName, marker);
            }
            const ImGuiID headerId = ImGui::GetItemID();
            // メニューは見出しの直後、欄より前に置く（直前の項目の ID を使うため。取り除く予約をしたものにも付け、理由の 1 行をコピーする）。
            // コードとしてコピー、上へ、下へ、外す（エンジン化の E3 ③。プレハブを置いた物の根と中の物は、「プレハブを外す」の後）
            bool isCopyPressed = false;
            if (ImGui::BeginPopupContextItem()) {
                ImGui::PushItemFlag(ImGuiItemFlags_NoMarkEdited, true);
                isCopyPressed = ImGui::MenuItem(SelectDebugText(language, "コードとしてコピー###Copy as code", "Copy as code"));
                const bool canEdit = !component.IsPendingDestroy() && CanEditComponents(object);
                ImGui::Separator();
                if (ImGui::MenuItem(SelectDebugText(language, "上へ###Move up", "Move up"), nullptr, false, canEdit && i > 0)) {
                    m_editRequest = SceneEditRequest{ SceneEditRequest::Kind::MoveComponent, object.GetHandle(), CreateObjectKind::Empty, {}, i, i - 1 };
                }
                if (ImGui::MenuItem(SelectDebugText(language, "下へ###Move down", "Move down"), nullptr, false, canEdit && i + 1 < components.size())) {
                    m_editRequest = SceneEditRequest{ SceneEditRequest::Kind::MoveComponent, object.GetHandle(), CreateObjectKind::Empty, {}, i, i + 1 };
                }
                if (ImGui::MenuItem(SelectDebugText(language, "外す###Remove component", "Remove component"), nullptr, false, canEdit)) {
                    m_editRequest = SceneEditRequest{ SceneEditRequest::Kind::RemoveComponent, object.GetHandle(), CreateObjectKind::Empty, {}, i, 0 };
                }
                ImGui::PopItemFlag();
                ImGui::EndPopup();
            }
            if (isCopyPressed) {
                // 1 行目は名前のコメント。何番目かは見出しの開閉の鍵と同じ数え方
                CopyToClipboard(BuildNameComment(object) + BuildComponentLines(component, MakeVariableName(object.GetName()), sameTypeIndex), headerId);
            }
            ShowCopiedMessage(headerId, language);
            if (isOpen) {
                // 中身は少し字下げする（見出しの下の塊だと分かるように）。取り除く予約をしたものは、フレームの区切りで消えるので値を出さない
                ImGui::Indent(kInspectorIndent);
                if (!component.IsPendingDestroy()) {
                    if (!component.HasStarted()) {
                        ImGui::TextDisabled("%s", SelectDebugText(language, "(まだ OnStart の前)", "(not started yet)"));
                    }
                    else {
                        // 欄の表（Describe）の欄を先に、OnDebugGui（表に無い物: 読むだけの文、押したときの動き、数の変わる一覧など）を後に出す（エンジン化の E1 ③）
                        const ComponentTypeRegistration* registration = TypeRegistry::FindComponent(component.GetTypeId());
                        if (registration == nullptr) {
                            ImGui::TextDisabled("%s", SelectDebugText(language, "(欄の表なし。保存できない)", "(no field table; cannot be saved)"));
                        }
                        else if (registration->m_fields != nullptr) {
                            // 資産と物の欄は、この Scene と AssetManager の口で参照の文字にする（エンジン化の E2 ②）
                            if (m_inspectorReferences == nullptr || m_inspectorReferencesScene != &component.GetScene()) {
                                m_inspectorReferences = std::make_unique<SceneFieldReferences>(component.GetScene(), &component.GetScene().GetServices().GetAssetManager());
                                m_inspectorReferencesScene = &component.GetScene();
                            }
                            const bool hadPendingDrop = m_fieldInspector.HasPendingReference();
                            // プレハブを置いた物の中の Component は、プレハブの値と違う欄の色を変え、右クリックで戻せる（エンジン化の E2 ⑥）
                            m_fieldInspector.SetOverriddenFields(FindPrefabOverrideFields(component), [&component](const std::string& fieldName) {
                                static_cast<void>(RevertPrefabOverride(component, fieldName));
                            });
                            m_isSceneEdited = m_fieldInspector.Show(*registration->m_fields, registration->m_toObject(component), language, m_inspectorReferences.get()) || m_isSceneEdited;
                            if (!hadPendingDrop && m_fieldInspector.HasPendingReference()) {
                                m_pendingDropObject = component.GetGameObject().GetHandle();
                                m_pendingDropComponent = &component;
                            }
                        }
                        static_cast<void>(component.TryShowDebugGui(gui));
                    }
                }
                ImGui::Unindent(kInspectorIndent);
            }
            ImGui::PopID();
        }
    }

    void SceneDebugPanel::ShowAddComponentButton(const GameObject& object, DebugLanguage language) {
        ImGui::Dummy(ImVec2(0.0f, kComponentSpacing));
        ImGui::Separator();
        const bool canEdit = CanEditComponents(object);
        ImGui::BeginDisabled(!canEdit);
        const float width = ImGui::GetContentRegionAvail().x;
        if (ImGui::Button(SelectDebugText(language, "Component を足す###Add component", "Add component"), ImVec2(width, 0.0f))) {
            m_addComponentFilter[0] = '\0';
            ImGui::OpenPopup("##AddComponentPopup");
        }
        ImGui::EndDisabled();
        if (!canEdit) {
            ImGui::SetItemTooltip("%s", SelectDebugText(language, "プレハブを置いた物は、階層の右クリック「プレハブを外す」の後に足せる", "Unpack the prefab (right-click in the Hierarchy) to add components"));
        }
        if (!ImGui::BeginPopup("##AddComponentPopup")) {
            return;
        }
        // 文字で探す欄（型の名前の一部。大文字と小文字は区別しない）と、分類ごとの一覧（登録の表の分類。分類の中は名前の順）
        if (ImGui::IsWindowAppearing()) {
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::SetNextItemWidth(std::max(ImGui::GetFontSize() * 16.0f, 1.0f));
        ImGui::InputTextWithHint("##Filter", SelectDebugText(language, "探す", "Search"), m_addComponentFilter.data(), m_addComponentFilter.size());
        const std::string filter = [this] {
            std::string lowered(m_addComponentFilter.data());
            std::ranges::transform(lowered, lowered.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return lowered;
        }();
        std::vector<const ComponentTypeRegistration*> registrations = TypeRegistry::GetComponents();
        std::erase_if(registrations, [&filter](const ComponentTypeRegistration* registration) {
            const std::string name = registration->m_typeId.GetName();
            if (name == "Engine::PrefabInstance") {
                return true; // 印は足さない（プレハブを置くと付く）
            }
            std::string lowered = name;
            std::ranges::transform(lowered, lowered.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return !filter.empty() && lowered.find(filter) == std::string::npos;
        });
        std::ranges::stable_sort(registrations, [](const ComponentTypeRegistration* lhs, const ComponentTypeRegistration* rhs) {
            return std::string_view(lhs->m_category) < std::string_view(rhs->m_category);
        });
        const auto choose = [this, &object](const ComponentTypeRegistration* registration) {
            m_editRequest = SceneEditRequest{ SceneEditRequest::Kind::AddComponent, object.GetHandle(), CreateObjectKind::Empty, registration->m_typeId.GetName(), 0, 0 };
            ImGui::CloseCurrentPopup();
        };
        if (registrations.empty()) {
            ImGui::TextDisabled("%s", SelectDebugText(language, "当たる型が無い", "No matching type"));
        }
        // 探す文字がある間は平らに、無い間は分類ごとの下の一覧にする
        std::string_view currentCategory;
        bool isCategoryOpen = false;
        for (std::size_t i = 0; i < registrations.size(); ++i) {
            const ComponentTypeRegistration* registration = registrations[i];
            const std::string name = registration->m_typeId.GetName();
            const std::string shown = name.starts_with("Engine::") ? name.substr(8) : name;
            if (!filter.empty()) {
                if (ImGui::Selectable(shown.c_str())) {
                    choose(registration);
                }
                continue;
            }
            const std::string_view category = registration->m_category[0] != '\0' ? std::string_view(registration->m_category) : std::string_view("Other");
            if (i == 0 || category != currentCategory) {
                if (isCategoryOpen) {
                    ImGui::EndMenu();
                }
                currentCategory = category;
                isCategoryOpen = ImGui::BeginMenu(std::string(category).c_str());
            }
            if (isCategoryOpen && ImGui::MenuItem(shown.c_str())) {
                choose(registration);
            }
        }
        if (isCategoryOpen) {
            ImGui::EndMenu();
        }
        ImGui::EndPopup();
    }

    void SceneDebugPanel::RefreshRotationCache(const GameObject& object) {
        const Quaternion& current = object.GetTransform().GetLocalRotation();
        const bool isNewTarget = !(object.GetHandle() == m_rotationTarget);
        // 同じ GameObject で、回転の欄を操作している間か、回転が変わっていなければ、覚えている度のままにする
        if (!isNewTarget && (m_isEditingRotation || current == m_lastRotation)) {
            return;
        }
        // 同じ GameObject の回転が変わったとき（ギズモ、Game のコード）は、出していた度に最も近い度にする（2 通りの解と 360 度の倍数から選ぶので、
        // (100, 20, 0) が (80, -160, 180) に飛ばず、179 度の次は 181 度になる）。別の物を選んだときは ToEuler の値
        const Vector3 radians = isNewTarget
            ? current.ToEuler()
            : ToEulerNearest(current, Vector3(Math::ToRadians(m_rotationDegrees.x), Math::ToRadians(m_rotationDegrees.y), Math::ToRadians(m_rotationDegrees.z)));
        m_rotationDegrees = Vector3(Math::ToDegrees(radians.x), Math::ToDegrees(radians.y), Math::ToDegrees(radians.z));
        m_lastRotation = current;
        m_rotationTarget = object.GetHandle();
        m_isEditingRotation = false;
    }

    std::string SceneDebugPanel::BuildGameObjectCode(GameObject& object) const {
        const std::string variable = MakeVariableName(object.GetName());
        std::string code = BuildNameComment(object);
        // 有効のチェックボックスはデバッグのための切り替えなので、貼っただけで変わらないように、コメントにした呼び出しで出す
        if (!object.IsActive()) {
            code += ToCommentLine(variable + ".SetActive(false); 無効");
        }
        code += BuildTransformLines(object.GetTransform(), variable, m_rotationDegrees);
        // Component は付けた順に出す。何番目かは見出しの開閉の鍵と同じ数え方
        const std::vector<Component*> components = object.GetComponents();
        for (std::size_t i = 0; i < components.size(); ++i) {
            code += BuildComponentLines(*components[i], variable, CountSameTypeBefore(components, i));
        }
        return code;
    }

    std::string SceneDebugPanel::BuildTransformCode(const GameObject& object) const {
        return BuildNameComment(object) + BuildTransformLines(object.GetTransform(), MakeVariableName(object.GetName()), m_rotationDegrees);
    }

    void SceneDebugPanel::CopyToClipboard(const std::string& code, std::uint32_t itemId) {
        // クリップボードは ImGui の Win32 の既定の関数が受け持つ
        ImGui::SetClipboardText(code.c_str());
        m_lastCopyTime = ImGui::GetTime();
        m_lastCopyItemId = itemId;
    }

    void SceneDebugPanel::ShowCopiedMessage(std::uint32_t itemId, DebugLanguage language) const {
        // コピーを起こした部品の行にだけ出す（ID に選んだ GameObject が入るので、別の GameObject を選ぶと出なくなる）
        if (m_lastCopyItemId == itemId && m_lastCopyTime >= 0.0 && ImGui::GetTime() - m_lastCopyTime < kCopiedMessageSeconds) {
            ImGui::SameLine();
            ImGui::TextDisabled("%s", SelectDebugText(language, "コピーした", "Copied"));
        }
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
