#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <memory>
#include <random>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <vector>

#include "Engine/Scene/Component.h"
#include "Engine/Scene/ComponentTypeId.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/GameObjectHandle.h"
#include "Engine/Scene/ObjectId.h"
#include "Engine/Scene/Physics/ContactTable.h"
#include "Engine/Scene/UiLayout.h"
#include "Engine/Scene/WeatherSystem.h"
#include "Engine/Scene/WetnessSystem.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class CameraComponent;
    class EngineServices;
    class LightComponent;
    class PreloadHandle; // RequestScene の宣言の値の引数だけ（呼ぶ側と Scene.cpp は AssetPreload.h を include する。8e のレビュー C5）
    struct RenderFrame;
    struct RenderView;
    class World;

    /// @brief LOD の段を選ぶ視点（Scene::CollectRender が、描く要求を積む前に、メインの視点（描くカメラ）から作る。MeshRenderer::Submit が、同じ物の LodGroup の段を
    ///        選ぶのに使う。DOD-2a の ③）。
    struct LodSelectionView final {
        bool m_hasCamera = false;        ///< 描くカメラがあるか（無いフレームは、どの LodGroup も段 0）
        Vector3 m_cameraPosition;        ///< 描くカメラの位置（ワールド）
        float m_projectionYScale = 1.0f; ///< 描くカメラの射影の行列の (1,1)
        float m_bias = 1.0f;             ///< 品質の偏り（画面の大きさに掛ける。EngineServices::GetQualitySettings の m_lodBias。settings.json の graphics.lodBias）
    };

    /// @brief GameObject の器。生成、破棄、検索、型ごとの Component の登録簿、Handle の解決、更新の分配を行う。
    /// @note  Game 側はこれを継承し、OnLoad で GameObject を組む。空の Scene もそのまま作れる（抽象クラスにしない）。
    ///        生成と Component の追加は、その場で作るが、更新の一覧と登録簿に入れるのはフレームの区切り（FlushPending）にする。
    ///        破棄は予約だけで、フレームの区切りで子孫と一緒に行う（ENG-OBJ-003、ENG-OBJ-004）。
    ///        破棄では、破棄するすべての Component の OnDestroy を先に呼び、その後で登録簿から外してメモリを解放する。
    class Scene {
    public:
        Scene();

        /// @brief 残っている GameObject を破棄する（OnUnload は呼ばない。Unload は SceneManager が先に呼ぶ）。
        virtual ~Scene();

        Scene(const Scene&) = delete;
        Scene& operator=(const Scene&) = delete;

        /// @brief GameObject を作る。更新と描画の対象になるのは、次のフレームから（OnLoad の中で作ったものは最初のフレームから）。
        /// @return 作った GameObject（Scene が持つ。参照はそのフレームの中だけ使い、覚えるときは GetHandle() を持つ）
        /// @note  読み込まれている間（OnLoad から）だけ使える。
        ///        下ろすときに全 GameObject の OnDestroy を呼んでいる間に作ったものは、OnDestroy を呼ばずに破棄する
        ///        （OnUnload の中で作ったものは、ほかと同じく OnDestroy を呼んでから破棄する）。
        GameObject& CreateObject(std::string name);

        /// @brief プレハブ（Assets/Prefabs/<名前>.prefab.json）を置く（エンジン化の E2 ⑥。物を作り、Component を足し（その場で OnAwake）、プレハブの値を入れる）。
        /// @param prefabPath Assets からの相対パス（読んだプレハブは PrefabLibrary が覚え、2 回目からはファイルを読まない）
        /// @param parent     根の親（nullptr なら根に置く）。根の Transform はプレハブの根の値（親からの値）
        /// @return 置いた根の物（根に PrefabInstance が付く）。プレハブが読めなければ Error を出して nullptr
        /// @note  読み込まれている間（OnLoad から）だけ使える。作った物が動くのは CreateObject と同じく次のフレームから。
        GameObject* Instantiate(const std::filesystem::path& prefabPath, Transform* parent = nullptr);

        /// @brief GameObject の破棄を予約する。フレームの区切りで、子孫と一緒に OnDestroy を呼んで破棄する。
        /// @note  Handle が古いか空なら何もしない。予約した後も、区切りまでは Resolve で取り出せる。
        void Destroy(GameObjectHandle handle);

        /// @brief GameObject の破棄を予約する（Destroy(gameObject.GetHandle()) と同じ）。
        void Destroy(GameObject& gameObject);

        /// @brief Handle が指す GameObject。破棄済みか、空か、別の Scene の Handle なら nullptr。
        [[nodiscard]] GameObject* Resolve(GameObjectHandle handle);
        [[nodiscard]] const GameObject* Resolve(GameObjectHandle handle) const;

        /// @brief ID が id の GameObject（エンジン化の E2 ①）。無ければ nullptr。生成待ちのものと、破棄の予約が済んで区切りの前のものも探す。
        [[nodiscard]] GameObject* FindById(ObjectId id);
        [[nodiscard]] const GameObject* FindById(ObjectId id) const;

        /// @brief GameObject の ID を id に入れ直す（ファイルから作った物に、ファイルの ID を入れる。エンジン化の E2 ①）。
        /// @return id が無しか、この Scene のほかの GameObject が使っていれば false（ID は変えない）。同じ ID なら true
        [[nodiscard]] bool TrySetObjectId(GameObject& gameObject, ObjectId id);

        /// @brief GameObject に新しい ID を入れ直す（エディターが消す物の ID を空け、元に戻すときに同じ ID で作り直せるようにする。エンジン化の E3）。
        /// @note  ほかの物の欄は物を Handle で持つので、ID を変えても指す先は変わらない。
        void ReassignNewObjectId(GameObject& gameObject);

        /// @brief 名前が name の GameObject を 1 つ（作った順で最初のもの）。無ければ nullptr。生成待ちのものも探す。
        [[nodiscard]] GameObject* FindByName(std::string_view name);
        [[nodiscard]] const GameObject* FindByName(std::string_view name) const;

        /// @brief タグ tag を持つ GameObject を 1 つ（作った順で最初のもの）。無ければ nullptr。生成待ちのものも探す。
        template <class TTag>
            requires std::is_enum_v<TTag>
        [[nodiscard]] GameObject* FindByTag(TTag tag);
        template <class TTag>
            requires std::is_enum_v<TTag>
        [[nodiscard]] const GameObject* FindByTag(TTag tag) const;

        /// @brief GameObject の一覧の写し（作った順。生成待ちは後ろに入る）。破棄の予約をしたものも入る。
        /// @return 中のポインタは、次のフレームの区切り（FlushPending）まで使える。写しなので、回している間に CreateObject しても壊れない
        /// @note  FindByName / FindByTag と同じく、生成待ちも入る。親子の木は、親の無いものから Transform::GetChildren() で辿る。
        [[nodiscard]] std::vector<GameObject*> GetObjects();
        [[nodiscard]] std::vector<const GameObject*> GetObjects() const;

        /// @brief 親の無い GameObject の一覧の写し（根の並び。階層の窓と Scene のファイルの並び）。破棄の予約をしたものも入る。
        /// @return 作った物と、親から外した物は後ろに入る。Transform::SetSiblingIndex で並べ替える。作られた順（GetObjects・更新の順）とは別。
        /// @note  中のポインタは、次のフレームの区切り（FlushPending）まで使える。
        [[nodiscard]] std::vector<GameObject*> GetRootObjects();
        [[nodiscard]] std::vector<const GameObject*> GetRootObjects() const;

        /// @brief 型 T の Component の一覧（登録簿）。無効なものも入っているので、使う側で IsActiveAndEnabled を確かめる。
        /// @return T* の並びの範囲。範囲 for と size() と [] で使える。そのフレームの中でだけ有効（ENG-OBJ-004）
        /// @note  フレームの区切りの前の追加待ちの Component は入っていない。型が完全に一致するものだけが入る。
        template <class T>
        [[nodiscard]] auto GetComponents();
        template <class T>
        [[nodiscard]] auto GetComponents() const;

        /// @brief Engine の機能の束（Scene が読み込まれている間だけ使える）。
        [[nodiscard]] const EngineServices& GetServices() const;

        /// @brief 描くカメラ（OnStart が済んで動いている CameraComponent のうち、優先度が最大の物。同じなら先に登録された物）。無ければ nullptr（CPP-VOC-015 の Find）。
        /// @note  CollectRender のメインの視点と、LOD の段の選び（LodGroup。DOD-2a の ③）が使う（カメラの選び方を 1 か所にする）。そのフレームの中でだけ有効。
        [[nodiscard]] const CameraComponent* FindRenderCamera() const;

        /// @brief このフレームの LOD の段を選ぶ視点（CollectRender が、描く要求を積む前に、メインの視点から作る。MeshRenderer::Submit が使う。DOD-2a の ③）。
        /// @note  CollectRender の中（Submit の間）でだけ、そのフレームの値。ほかの時は、前の CollectRender の値。
        [[nodiscard]] const LodSelectionView& GetLodSelectionView() const { return m_lodSelectionView; }

        /// @brief この Scene の全体の濡れの値（雨の強さ。天気か Game が書き、Wetness の Component が LateUpdate で読む。Scene を読み直すと既定に戻る。濡れの仕組みの wt0）。
        [[nodiscard]] WetnessSystem& GetWetness() { return m_wetness; }
        [[nodiscard]] const WetnessSystem& GetWetness() const { return m_wetness; }

        /// @brief この Scene の天気の値（雨・雪の強さ、高さの霧、風、降る場所。Game が書き、LateUpdate の頭で雨を濡れの仕組みへ渡す。Scene を読み直すと晴れに戻る。天気の見た目の w1）。
        [[nodiscard]] WeatherSystem& GetWeather() { return m_weather; }
        [[nodiscard]] const WeatherSystem& GetWeather() const { return m_weather; }

        /// @brief 画面の 2D の UI（UiImage など）の、基準の解像度と合わせ方を置く（この Scene の UI だけに効く。次の Submit から使う）。
        /// @note  使えない値（IsValidUiCanvasSettings が false）はアサートし、置かない。
        void SetUiCanvasSettings(const UiCanvasSettings& settings);

        /// @brief 画面の 2D の UI の、基準の解像度と合わせ方（既定は UiCanvasSettings の既定。基準 1280 × 720、合わせ 0.5）。
        [[nodiscard]] const UiCanvasSettings& GetUiCanvasSettings() const { return m_uiCanvasSettings; }

        /// @brief 下ろしている途中か（OnUnload と、その後の全 GameObject の OnDestroy の間は true）。
        /// @note  OnDestroy で「壊されたら作り直す」ような処理は、これが true の間は行わない。
        [[nodiscard]] bool IsUnloading() const { return m_isUnloading; }

        /// @brief 次のフレームの先頭で、この Scene から scene に切り替える予約をする。
        void RequestScene(std::unique_ptr<Scene> scene);

        /// @brief 裏読み（AssetManager::RequestPreload）が済んだフレームの先頭で、この Scene から scene に切り替える予約をする（8e の ③。SceneManager::Request の 2 つ目。
        ///        切り替えをやめるには別の予約で置き換える。持ち手の Cancel では止まらない）。
        /// @param scene   次の Scene
        /// @param preload 次の Scene の資産の裏読みの持ち手（済むまで、この Scene は動いて描かれる。次の Scene の OnLoad の後に手放す）
        void RequestScene(std::unique_ptr<Scene> scene, PreloadHandle preload);

#if ENGINE_DEBUG_TOOLS
        /// @brief この Scene を、コードから作り直すための新しい物を返す（Debug の □（停止）で、▷（再生）を押した時の Scene に戻すため。8c-2b）。
        /// @return まだ OnLoad を呼んでいない、同じ Scene の新しい物（Application が ▷ のフレームに作って取っておき、□ のフレームに切り替えを予約する）。
        ///         既定は nullptr（作り直せない Scene は、□ で止めるだけ。再生の間に頼んだ切り替えは残る）。Game の Scene は、自分を作った時と同じ引数で作り直す
        [[nodiscard]] virtual std::unique_ptr<Scene> CreateFreshCopy() const { return nullptr; }
#endif

    protected:
        /// @brief 読み込まれたときに 1 回呼ばれる。GameObject を組む。
        virtual void OnLoad() {}

        /// @brief 下ろされる直前に 1 回呼ばれる（この後で全 GameObject が破棄される）。
        virtual void OnUnload() {}

        /// @brief 毎フレーム、GameObject の Update の前に呼ばれる（Scene 全体の進行用）。
        /// @param deltaTime 前のフレームからの経過時間（秒）
        virtual void OnUpdate([[maybe_unused]] float deltaTime) {}

    private:
        friend class Component;
        friend class GameObject;
        friend class PhysicsSystem;
        friend class SceneManager;
        friend class Transform;
        friend class World;

        /// @brief 1 回の区切りで反映を繰り返す最大の回数（OnDestroy の中で作って壊すことを繰り返しても止まるように）。
        static constexpr int kMaxFlushPassCount = 8;

        /// @brief GameObject の置き場所。破棄すると generation を進めて使い回す。
        struct Slot final {
            std::unique_ptr<GameObject> m_object;
            std::uint32_t m_generation = 0;
        };

        //============================================================
        // World と SceneManager だけが呼ぶもの
        //============================================================

        /// @brief 借用するものを受け取り、OnLoad を呼ぶ。
        /// @param sceneId この読み込みの番号（Handle に入れる。0 以外で、読み込むたびに違う値）
        void Load(World& world, const EngineServices& services, std::uint32_t sceneId);

        /// @brief OnUnload を呼び、全 GameObject をその場で破棄する。何度呼んでもよい。
        void Unload();

        /// @brief フレームの番号を 1 進める（World::NewFrame から、フレームの頭で 1 回。コルーチンが、待ち始めたフレームの再開の段で動かないように使う）。
        void NewFrame() { ++m_frameIndex; }

        /// @brief まだ OnStart を呼んでいない Component の OnStart を呼ぶ（FixedUpdate の前）。
        void StartIfNeeded();

        void FixedUpdate(float fixedDeltaTime);

        /// @brief OnUpdate を呼んでから、Update を上書きした型の Component に Update を分配する（GameObject の作られた順 → 付けた順。DOD-1 の ④）。
        void Update(float deltaTime);

        void LateUpdate(float deltaTime);

        /// @brief 再開の段。動いている Component のコルーチンを、GameObject の作られた順 → Component の付けた順 → 始めた順に進める（Update の後、LateUpdate の前）。
        /// @param deltaTime         前のフレームからの経過時間（秒。時間の倍率を掛けた値）
        /// @param unscaledDeltaTime 前のフレームからの経過時間（秒。時間の倍率を掛けない値。WaitForSecondsRealtime が使う）
        void ResumeCoroutines(float deltaTime, float unscaledDeltaTime);

        /// @brief フレームの区切り。生成待ちを一覧に入れ、Component の追加と削除を反映し、破棄の予約を実行する。
        /// @note  反映の中（OnDestroy や、親から外したときの OnEnable / OnDisable）で新しく予約されたものも、予約がなくなるまで
        ///        同じ区切りで繰り返して反映する（作られたもの・付けられたものは次のフレームから動く）。
        ///        kMaxFlushPassCount 回で終わらなければ、警告を出して残りを次のフレームの区切りに回す。
        void FlushPending();

        /// @brief カメラ、ライト、描画の要求を frame に詰める（描画の入力はここで詰める。デバッグの線は、Update などからも DebugDraw に積める）。
        /// @note  OnStart が済んで動いている Component だけを使う（付けたフレームには描かない。ENG-OBJ-004）。
        ///        描画の要求を積む前に、LOD の段を選ぶ視点（GetLodSelectionView）をメインの視点（描くカメラ）から作る（MeshRenderer::Submit が、同じ物の LodGroup の段を
        ///        選ぶ。DOD-2a の ③）。
        ///        ENGINE_DEBUG_TOOLS のときは、最後に、同じ条件の Component の OnDebugDraw を呼ぶ（DebugDraw が有効なときだけ）。
        void CollectRender(RenderFrame& frame);

        //============================================================
        // GameObject だけが呼ぶもの
        //============================================================

        /// @brief 型ごとの登録簿（と、IRenderable なら描画の一覧）と、呼ぶ列（OnStart の待ち、型が上書きした毎フレームの関数、コルーチンを持つ物）に入れる。
        void RegisterComponent(Component& component);

        /// @brief 登録簿（と描画の一覧）と呼ぶ列から外す（覚えた位置を跡にするだけで、列を探さない。DOD-1 の ⑤）。
        void UnregisterComponent(Component& component);

        /// @brief object に Component の追加か削除の予約ができたことを知らせる（次のフレームの区切りで、予約のある GameObject だけを反映する。DOD-1 の ⑤）。
        /// @param object 予約のできた GameObject（もう待ちにいれば何もしない）
        void QueueFlush(GameObject& object);

        //============================================================
        // Component だけが呼ぶもの
        //============================================================

        /// @brief 登録した Component が、初めてコルーチンを持った（StartCoroutine）ことを知らせる（次のコルーチンの再開の段の頭で、呼ぶ列に入れる。
        ///        段の途中で列を変えないため。登録の前に持った物は、登録のときに入れる。DOD-1 の ④）。
        /// @param component 初めてコルーチンを持った Component
        void QueueCoroutineOwner(Component& component);

        //============================================================
        // 内部
        //============================================================

        /// @brief 生成待ちを一覧に入れ、Component の追加か削除の予約がある GameObject（m_flushQueue）だけを作られた順に反映し、区切りの終わりに登録簿の跡を
        ///        詰める。前回から変化がなければ何もしない（DOD-1 の ⑤）。
        void FlushCreatedObjectsAndComponents();

        /// @brief 破棄の予約をした GameObject とその子孫の OnDestroy をすべて呼んでから、登録簿から外して破棄する。
        /// @note  OnDestroy の中で、破棄する GameObject の子にされた（破棄しない）GameObject は、ワールドの値を保って親から外して残す。
        ///        外すときはコールバックを呼ばず、破棄した GameObject のメモリを解放した後で OnEnable / OnDisable を合わせる。
        void DestroyPendingObjects();

        /// @brief 全 GameObject をその場で破棄する（Unload とデストラクタから）。OnDestroy をすべて呼んでから解放する。
        void DestroyAllObjects();

        /// @brief objects のスロットを空けてから、GameObject のメモリを解放する（何も呼ばない）。
        void FreeObjects(const std::vector<GameObject*>& objects);

        //============================================================
        // 根の並び（Transform だけが呼ぶ）
        //============================================================

        /// @brief 根の並びの最後に足す（作ったときと、親から外したとき。親から外すときは、Transform の親を替える前に呼ぶ）。
        void AddRootTransform(Transform& transform);
        /// @brief 根の物が親を持った印を付ける（並びの行は、次に並びを読むときに詰める）。
        void MarkRootTransformRemoved();
        /// @brief 親を持った物の行を、根の並びから詰める。
        void CompactRootTransforms() const;
        /// @brief 根の並びの中の番号（並びに無ければ 0）。
        [[nodiscard]] std::size_t GetRootIndex(const Transform& transform) const;
        /// @brief 根の並びの中で index 番目に動かす（index が根の数以上なら最後）。
        void SetRootIndex(Transform& transform, std::size_t index);

        /// @brief 条件に合う GameObject を、一覧 → 生成待ちの順に探す。
        template <class TPredicate>
        [[nodiscard]] GameObject* FindObjectIf(TPredicate predicate) const;

        /// @brief Handle が指す GameObject（Resolve の中身）。
        [[nodiscard]] GameObject* FindObject(GameObjectHandle handle) const;

        /// @brief 型の ID が typeId の Component の登録簿。無ければ空。
        /// @note  フレームの区切りの途中（OnDestroy の中）で外した跡があれば、読む前に詰める（GetComponents の口（範囲 for、size()、[]）を前と同じに保つ。
        ///        跡ができるのは区切りの中の UnregisterComponent だけで、利用者のコードが登録簿を回している間には増えないので、詰めても回しは壊れない。DOD-1 の ⑤）。
        [[nodiscard]] std::span<Component* const> GetComponentList(ComponentTypeId typeId) const;

        /// @brief Component の列（呼ぶ列と登録簿。DOD-1 の ④⑤）。外した跡は nullptr にしておき（Component が覚えた位置で外すので、列を探さない）、
        ///        呼ぶ列は回す前に、登録簿はフレームの区切りの終わりに詰める。
        struct ComponentList final {
            std::vector<Component*> m_items;           ///< 呼ぶ列は呼ぶ順（GameObject の作られた順 → Scene に登録した順）、登録簿は登録の順。nullptr は外した跡
            bool m_hasHoles = false;                   ///< 外した跡があるか
            bool m_isUnsorted = false;                 ///< 呼ぶ列に、呼ぶ順に並んでいない物を足したか（前に作られた GameObject に、後から付けた物など。登録簿は立てない）
            std::uint64_t m_lastSequence = 0;          ///< 呼ぶ列に最後に足した物の鍵の前半分（GameObject::m_sequence。終わりが跡でも比べられるように覚える）
            std::uint64_t m_lastRegistrationOrder = 0; ///< 同じく後ろ半分（Component::m_registrationOrder）
        };

        /// @brief 呼ぶ列の数（ComponentListKind の Type より前）。
        static constexpr std::size_t kComponentCallListCount = static_cast<std::size_t>(ComponentListKind::Type);

        /// @brief component を list（種類 kind）の終わりに足す（呼ぶ列で、呼ぶ順の鍵が前の物より小さければ、回す前に並べ直す印を立てる）。
        static void AddToComponentList(ComponentList& list, ComponentListKind kind, Component& component);

        /// @brief component を list（種類 kind）から外す（覚えた位置を nullptr にする。入っていなければ何もしない）。
        static void RemoveFromComponentList(ComponentList& list, ComponentListKind kind, Component& component);

        /// @brief list（種類 kind）の外した跡を詰め、呼ぶ列なら呼ぶ順に並べ直す（どちらも、要るときだけ）。Component が覚えた位置を書き直す。
        static void CompactComponentList(ComponentList& list, ComponentListKind kind);

        /// @brief kind の呼ぶ列を、回せる形にする（CompactComponentList）。
        void PrepareComponentList(ComponentListKind kind);

        /// @brief 型ごとの登録簿と描く物の登録簿の、外した跡を詰める（フレームの区切りの終わり。DOD-1 の ⑤）。
        void CompactRegistries();

        /// @brief kind の列の、OnStart が済んで動いている Component に、call(Component&) を呼ぶ順に呼ぶ（呼ぶ間に列は変わらない。足すのも外すのもフレームの区切り）。
        template <class TCall>
        void CallComponents(ComponentListKind kind, TCall call);

        World* m_world = nullptr;                   ///< 借用。読み込まれている間だけ有効
        const EngineServices* m_services = nullptr; ///< 借用。読み込まれている間だけ有効
        std::uint32_t m_sceneId = 0;                ///< 読み込みの番号。0 は読み込まれていない
        std::uint64_t m_frameIndex = 0;             ///< World::NewFrame で進めたフレームの番号（読み込んだ直後は 0。コルーチンが止まったフレームと比べる）
        std::uint64_t m_lastCoroutineId = 0;        ///< 最後に始めたコルーチンの番号（Scene の中で重ならない CoroutineHandle を作る）
        std::vector<Slot> m_slots;
        std::vector<std::uint32_t> m_freeSlots;
        std::vector<GameObject*> m_objects;                                  ///< 生成待ちでない GameObject の一覧（作られた順。GetObjects・OnDebugDraw の配り・破棄が読む。更新は呼ぶ列で回す。FlushPending でだけ変える）
        std::vector<GameObject*> m_pendingObjects;                           ///< 生成待ち
        mutable std::vector<Transform*> m_rootTransforms;                    ///< 親の無い物の並び（階層の窓と保存の並び。作られた順とは別。生成待ちと破棄の予約の物も入る。メモリを放すときに外す。
                                                                             ///< 親を持った物の行は、読むときに詰めるので mutable（CPP-CON-002））
        mutable std::size_t m_removedRootCount = 0;                          ///< 親を持って、まだ詰めていない根の行の数
        std::vector<GameObject*> m_pendingDestroyObjects;                    ///< 破棄の予約
        std::unordered_map<ObjectId, GameObject*> m_objectsById;             ///< ID から GameObject（生成待ちと破棄の予約の物も入る。メモリを放すときに外す。エンジン化の E2 ①）
        std::mt19937_64 m_objectIdRandom;                                    ///< 物の ID の乱数の列（作るときに std::random_device の 2 回分を種にする。static に置かない。FW12-ARC-006）
        mutable std::vector<ComponentList> m_componentTable;                ///< 型ごとの登録簿（添字は ComponentTypeId::GetValue()。登録の順。外した跡は読むときにも詰めるので mutable（CPP-CON-002）。DOD-1 の ⑤）
        ComponentList m_renderables;                                         ///< IRenderable も継承している Component の登録簿（登録の順。DOD-1 の ⑤）
        std::array<ComponentList, kComponentCallListCount> m_componentLists; ///< 呼ぶ列（添字は ComponentListKind。DOD-1 の ④）
        std::vector<GameObject*> m_flushQueue;                               ///< Component の追加か削除の予約がある GameObject（作られた順の小さい物が頭のヒープ。DOD-1 の ⑤）
        std::vector<Component*> m_pendingCoroutineOwners;                    ///< 登録した後に初めてコルーチンを持った物（次の再開の段の頭で、コルーチンの列に入れる）
        std::uint64_t m_lastObjectSequence = 0;                              ///< 最後に作った GameObject の作られた順の番号（GameObject::m_sequence）
        std::uint64_t m_lastRegistrationOrder = 0;                           ///< 最後に登録した Component の登録の順の番号（Component::m_registrationOrder）
        ContactTable m_contacts;                                             ///< 前の固定ステップで接触していた Collider の組（PhysicsSystem が読み書きする）
        UiCanvasSettings m_uiCanvasSettings;                                 ///< 画面の 2D の UI の基準の解像度と合わせ方
        LodSelectionView m_lodSelectionView;                                 ///< LOD の段を選ぶ視点（CollectRender が作る。DOD-2a の ③）
        WetnessSystem m_wetness;                                             ///< 全体の濡れの値（雨の強さ。濡れの仕組みの wt0）
        WeatherSystem m_weather;                                             ///< 天気の値（天気の見た目の w1）
        bool m_isLoaded = false;
        bool m_isUnloading = false;
        bool m_hasPendingChanges = false; ///< 前の FlushCreatedObjectsAndComponents の後に、生成・Component の追加・削除の予約があったか
        bool m_hasWarnedNoCamera = false;
    };

    template <class TTag>
        requires std::is_enum_v<TTag>
    GameObject* Scene::FindByTag(TTag tag) {
        return FindObjectIf([tag](const GameObject& object) { return object.HasTag(tag); });
    }

    template <class TTag>
        requires std::is_enum_v<TTag>
    const GameObject* Scene::FindByTag(TTag tag) const {
        return FindObjectIf([tag](const GameObject& object) { return object.HasTag(tag); });
    }

    template <class T>
    auto Scene::GetComponents() {
        static_assert(std::is_base_of_v<Component, T>, "T must derive from Engine::Component.");
        return GetComponentList(ComponentTypeId::Get<T>()) | std::views::transform([](Component* component) { return static_cast<T*>(component); });
    }

    template <class T>
    auto Scene::GetComponents() const {
        static_assert(std::is_base_of_v<Component, T>, "T must derive from Engine::Component.");
        return GetComponentList(ComponentTypeId::Get<T>()) | std::views::transform([](const Component* component) { return static_cast<const T*>(component); });
    }

    template <class TCall>
    void Scene::CallComponents(ComponentListKind kind, TCall call) {
        PrepareComponentList(kind);
        // 添字で回す（呼ぶ間に列は変わらない: 足すのも外すのもフレームの区切りで、外した跡は回す前に詰めてある。途中で無効にされた物は IsReadyToUpdate で飛ばす）
        const std::vector<Component*>& items = m_componentLists[static_cast<std::size_t>(kind)].m_items;
        for (std::size_t i = 0; i < items.size(); ++i) {
            Component* const component = items[i];
            if (component != nullptr && component->IsReadyToUpdate()) {
                call(*component);
            }
        }
    }

    template <class TPredicate>
    GameObject* Scene::FindObjectIf(TPredicate predicate) const {
        for (const std::vector<GameObject*>* objects : { &m_objects, &m_pendingObjects }) {
            for (GameObject* object : *objects) {
                if (predicate(*object)) {
                    return object;
                }
            }
        }
        return nullptr;
    }
} // namespace Engine
