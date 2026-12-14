#pragma once

#include "Engine/Platform/Window.h"
#include "Engine/Utility/Assert.h"

namespace Engine {
    class AssetManager;
    class AudioSystem;
#if ENGINE_DEBUG_TOOLS
    class DebugDraw;
#endif
    class GpuCompute;
    class Input;
    class InputActions;
    class ModelPhysicsRuntime;
    class PrefabLibrary;
    class SaveStore;
    struct QualitySettings;
    struct ViewportInfo;

    /// @brief EngineServices を作るときに渡す、借用の束（項目は名前で埋める。指定初期化子で作る）。
    /// @note  どの項目も nullptr にしない（EngineServices のコンストラクタがアサートで確かめる）。
    ///        口を足すときは、ここに 1 項目足す。ENGINE_DEBUG_TOOLS のときだけの項目は最後に置く。
    struct EngineServicesDesc {
        const Input* m_input = nullptr;                             ///< 入力（借用）
        Window* m_window = nullptr;                                 ///< ウィンドウ（借用）
        AssetManager* m_assetManager = nullptr;                     ///< 資産の読み込み（借用）
        const ModelPhysicsRuntime* m_modelPhysicsRuntime = nullptr; ///< 揺れものの物理の準備（借用。Initialize に失敗した物も渡す）
        AudioSystem* m_audioSystem = nullptr;                       ///< 音（借用。Initialize に失敗した物も渡す）
        SaveStore* m_saveStore = nullptr;                           ///< 設定とセーブ（借用。8b）
        const InputActions* m_inputActions = nullptr;               ///< 名前付きの操作（借用。読むだけ）
        const ViewportInfo* m_viewport = nullptr;                   ///< 画面の大きさ（借用。Application が毎フレーム書き換える。8c-1）
        GpuCompute* m_gpuCompute = nullptr;                         ///< Game の計算の口（借用。9e4）
        const QualitySettings* m_qualitySettings = nullptr;         ///< 描画の品質の設定（借用。Application が持ち、Debug の窓のつまみで変わる。DOD-2a の ③）
        PrefabLibrary* m_prefabs = nullptr;                         ///< 読んだプレハブ（借用。Application が持つ。エンジン化の E2 ⑥）
        bool m_isRayQuerySupported = false;                         ///< GPU が RayQuery を使えるか（起動時に調べた GraphicsDevice の印の写し。値なので nullptr の確かめは無い。T1）
#if ENGINE_DEBUG_TOOLS
        DebugDraw* m_debugDraw = nullptr; ///< デバッグの線（借用。ENGINE_DEBUG_TOOLS のときだけある）
#endif
    };

    /// @brief Scene 層から Engine の機能に触るための借用の束。Component は GetServices() でこれだけを見る（OnDebugDraw の中では引数の DebugDraw& を、OnDebugGui の中では引数の IDebugGui& を使ってよい。FW12-ARC-005）。
    /// @note  所有しない。中身は Application が持ち、World が値で持って Scene に貸す。
    ///        ここに何でも足さない。足したくなったら、Component か Game 側のサービスにする。
    ///        揺れものの物理の準備（ModelPhysicsRuntime）は、その例外として足した。Application が持つ Engine の機能で、Engine の Animator が使い、
    ///        プロセスに 1 つなので Component にできず、Engine が使うので Game のサービスにもできない（読むだけ）。
    ///        音（AudioSystem）は、入力やアセットの管理と同じく、Component（AudioSource、AudioListener）が使う Engine の機能として渡す（FW12-ARC-005）。
    ///        設定とセーブ（SaveStore。8b）も、音と同じく、Scene と Component が使う Engine の機能として渡す（保存する Scene ごとに Game のサービスを引き回さないため）。
    ///        名前付きの操作（InputActions。8a）は、Input と同じく FW12-ARC-005 の「入力」として渡す（Application が持つ、プロセスに 1 つの物）。
    ///        Component は操作の名前で読むだけで、登録と割り当ての変更は Application::GetInputActions() から行う。
    ///        画面の大きさ（ViewportInfo。8c-1）も、Application が持つプロセスに 1 つの値で、Engine の Component（UiImage、UiText、SceneViewCameraController）が
    ///        読むだけなので渡す（FW12-ARC-005 の例外の条件。Debug では Game の窓の的の大きさで、窓の大きさと違う。Scene 層と Game は窓でなくこれを読む。FW12-ARC-007）。
    ///        Game の計算シェーダーの口（GpuCompute。9e4）は、音や設定とセーブと同じく、Component が使う Engine の機能として渡す（Component がバッファを作り、
    ///        計算の頼みを積む。読むだけの物ではないので、例外の条件ではなく、FW12-ARC-005 の渡す機能の一覧に足す）。
    ///        描画の品質の設定（QualitySettings。LOD の品質の偏り。DOD-2a の ③）も、画面の大きさと同じく、Application が持つプロセスに 1 つの値で、Engine の Scene
    ///        （LodGroup の段を選ぶ視点。Scene::CollectRender）が読むだけなので渡す（FW12-ARC-005 の例外の条件。値は settings.json の graphics.lodBias と、Debug の窓の
    ///        「描画」のつまみ。地形の段の距離などのほかの LOD も、この値を読んで掛ける）。
    ///        読んだプレハブ（PrefabLibrary。エンジン化の E2 ⑥）は、アセットの管理（AssetManager）と同じく Scene と Component が使う Engine の機能として渡す
    ///        （プレハブの読み込みは欄の表を使うので Scene の層に置き、Graphics の層の AssetManager に入れられない。Scene::Instantiate が使う）。
    ///        GPU が RayQuery を使えるか（IsRayQuerySupported。T1）は、画面の大きさと同じく、Application が起動時に決めるプロセスに 1 つの値で、Game が
    ///        レイの影の時だけ要る重さ（草木の影の印など）を選ぶのに読むだけなので渡す（FW12-ARC-005 の例外の条件。値は GraphicsDevice の印。FW12-GPU-008）。
    ///        デバッグの線の描画（DebugDraw）は ENGINE_DEBUG_TOOLS のときだけある。
    ///        作るときは EngineServicesDesc に名前で埋めて渡す（口を足すときは、EngineServicesDesc に 1 項目と、ここにメンバーと Get の口を足す）。
    class EngineServices final {
    public:
        /// @param desc 借用の束（どの項目も nullptr にしない。渡し忘れは、アサートの有効な構成で止まる）
        explicit EngineServices(const EngineServicesDesc& desc)
            : m_input(desc.m_input), m_window(desc.m_window), m_assetManager(desc.m_assetManager), m_modelPhysicsRuntime(desc.m_modelPhysicsRuntime), m_audioSystem(desc.m_audioSystem), m_saveStore(desc.m_saveStore), m_inputActions(desc.m_inputActions), m_viewport(desc.m_viewport), m_gpuCompute(desc.m_gpuCompute), m_qualitySettings(desc.m_qualitySettings), m_prefabs(desc.m_prefabs), m_isRayQuerySupported(desc.m_isRayQuerySupported) {
#if ENGINE_DEBUG_TOOLS
            m_debugDraw = desc.m_debugDraw;
#endif
            ENGINE_ASSERT(m_input != nullptr, "EngineServicesDesc::m_input is null.");
            ENGINE_ASSERT(m_window != nullptr, "EngineServicesDesc::m_window is null.");
            ENGINE_ASSERT(m_assetManager != nullptr, "EngineServicesDesc::m_assetManager is null.");
            ENGINE_ASSERT(m_modelPhysicsRuntime != nullptr, "EngineServicesDesc::m_modelPhysicsRuntime is null.");
            ENGINE_ASSERT(m_audioSystem != nullptr, "EngineServicesDesc::m_audioSystem is null.");
            ENGINE_ASSERT(m_saveStore != nullptr, "EngineServicesDesc::m_saveStore is null.");
            ENGINE_ASSERT(m_inputActions != nullptr, "EngineServicesDesc::m_inputActions is null.");
            ENGINE_ASSERT(m_viewport != nullptr, "EngineServicesDesc::m_viewport is null.");
            ENGINE_ASSERT(m_gpuCompute != nullptr, "EngineServicesDesc::m_gpuCompute is null.");
            ENGINE_ASSERT(m_qualitySettings != nullptr, "EngineServicesDesc::m_qualitySettings is null.");
            ENGINE_ASSERT(m_prefabs != nullptr, "EngineServicesDesc::m_prefabs is null.");
#if ENGINE_DEBUG_TOOLS
            ENGINE_ASSERT(m_debugDraw != nullptr, "EngineServicesDesc::m_debugDraw is null.");
#endif
        }

        /// @brief 入力（読むだけ）。
        [[nodiscard]] const Input& GetInput() const { return *m_input; }

        /// @brief ウィンドウ（窓そのものの状態。画面の大きさは GetViewport から読む。8c-1）。
        [[nodiscard]] const Window& GetWindow() const { return *m_window; }

        /// @brief 一人称の視点のために、マウスを固定するかを頼む（決まりは Window::SetMouseLocked。Scene を離れるときに false にする）。
        /// @param isLocked 固定するなら true
        void SetMouseLocked(bool isLocked) const { m_window->SetMouseLocked(isLocked); }

        /// @brief 画面の大きさ（アスペクト、UI の置き場所、マウスの位置からのレイ。Release は窓のクライアント領域、Debug は Game の窓の的の大きさ。8c-1）。
        /// @note  Scene 層と Game は、画面の大きさを窓（GetWindow）のクライアント領域でなく、これから読む（FW12-ARC-007）。値は Application が
        ///        毎フレーム、Scene の更新の前に決める（同じフレームの中では変わらない）。
        [[nodiscard]] const ViewportInfo& GetViewport() const { return *m_viewport; }

        /// @brief 資産の読み込み（Game の Assets からの相対パスで読む）。
        [[nodiscard]] AssetManager& GetAssetManager() const { return *m_assetManager; }

        /// @brief 揺れもの（PMX の剛体とジョイント）の物理エンジンの、プロセスに 1 回の準備（読むだけ。Animator が物理の世界を作るときに使う）。
        /// @note  Application は、Initialize に失敗した物も渡す（使う側が IsInitialized で準備の有無を見る）。
        [[nodiscard]] const ModelPhysicsRuntime& GetModelPhysicsRuntime() const { return *m_modelPhysicsRuntime; }

        /// @brief 音（効果音の PlayOneShot、バスの音量。AudioSource と AudioListener もこれを使う）。
        /// @note  Application は、Initialize に失敗した物（音の機器が無い）も渡す（そのときは全部の口が何もしない）。
        [[nodiscard]] AudioSystem& GetAudioSystem() const { return *m_audioSystem; }

        /// @brief 設定とセーブ（利用者のフォルダに JSON で書く・読む。8b。FW12-SAV-001）。
        [[nodiscard]] SaveStore& GetSaveStore() const { return *m_saveStore; }

        /// @brief 名前付きの操作（読むだけ。Game の操作は、キーとボタンを直に見ずにこれの操作の名前で読む。登録と割り当ての変更は Application::GetInputActions()）。
        [[nodiscard]] const InputActions& GetInputActions() const { return *m_inputActions; }

        /// @brief Game の計算シェーダーの口（9e4。バッファを作り、写す・流す・読み戻すの頼みを Update で積む。RenderSystem が次に描くフレームの前の束で記録する）。
        /// @note  Game は D3D12 の型を見ない（FW12-ARC-002）。計算シェーダーは GetAssetManager().LoadComputeShader で読む。
        [[nodiscard]] GpuCompute& GetGpuCompute() const { return *m_gpuCompute; }

        /// @brief 描画の品質の設定（LOD の品質の偏り m_lodBias。settings.json の graphics。Application が持ち、Debug の窓の「描画」のつまみで変わる。DOD-2a の ③）。
        /// @note  読むだけ（値を変えるのは Application::SetLodBias。Scene の外）。LodGroup の段は Scene::CollectRender がこの偏りで選ぶ。
        [[nodiscard]] const QualitySettings& GetQualitySettings() const { return *m_qualitySettings; }

        /// @brief 読んだプレハブ（Scene::Instantiate と、Scene のファイルの置いた物が使う。エンジン化の E2 ⑥）。
        [[nodiscard]] PrefabLibrary& GetPrefabs() const { return *m_prefabs; }

        /// @brief GPU が RayQuery を使えるか（起動時に調べた GraphicsDevice::IsRayQuerySupported の値。プロセスの間は変わらない。T1）。
        /// @note  レイの影（ShadowTechnique::RayTraced）と遮蔽（AO）は、false の GPU では Engine が影の絵の道と AO なしで描く（FW12-GPU-008）。Game は、
        ///        レイの影のフレームの時だけ軽い物（草木の影の絵など）を、これを見て選ぶ（false の GPU で草木に影を落とさせると、影の絵の道で影の距離まで描く）。
        [[nodiscard]] bool IsRayQuerySupported() const { return m_isRayQuerySupported; }

#if ENGINE_DEBUG_TOOLS
        /// @brief デバッグの線を積む口（ENGINE_DEBUG_TOOLS のときだけ。使う側も #if ENGINE_DEBUG_TOOLS で囲む）。
        [[nodiscard]] DebugDraw& GetDebugDraw() const { return *m_debugDraw; }
#endif

    private:
        const Input* m_input = nullptr;                             ///< 借用
        Window* m_window = nullptr;                                 ///< 借用
        AssetManager* m_assetManager = nullptr;                     ///< 借用
        const ModelPhysicsRuntime* m_modelPhysicsRuntime = nullptr; ///< 借用
        AudioSystem* m_audioSystem = nullptr;                       ///< 借用
        SaveStore* m_saveStore = nullptr;                           ///< 借用
        const InputActions* m_inputActions = nullptr;               ///< 借用
        const ViewportInfo* m_viewport = nullptr;                   ///< 借用（8c-1）
        GpuCompute* m_gpuCompute = nullptr;                         ///< 借用（9e4）
        const QualitySettings* m_qualitySettings = nullptr;         ///< 借用（DOD-2a の ③）
        PrefabLibrary* m_prefabs = nullptr;                         ///< 借用（エンジン化の E2 ⑥）
        bool m_isRayQuerySupported = false;                         ///< GPU が RayQuery を使えるか（T1）
#if ENGINE_DEBUG_TOOLS
        DebugDraw* m_debugDraw = nullptr; ///< 借用
#endif
    };
} // namespace Engine
