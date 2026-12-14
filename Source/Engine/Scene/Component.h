#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <type_traits>

#include "Engine/Scene/ComponentTypeId.h"
#include "Engine/Scene/Coroutine.h"
#include "Engine/Utility/Assert.h"

namespace Engine {
    struct CollisionInfo;
    class CoroutineRunner;
#if ENGINE_DEBUG_TOOLS
    struct DebugCode;
    class DebugDraw;
    class IDebugGui;
#endif
    class EngineServices;
    class GameObject;
    class Input;
    class InputActions;
    class IRenderable;
    class Scene;
    class Transform;

    /// @brief Scene が Component を並べて持つ列の種類（DOD-1 の ④。Component が列の中の自分の位置を覚え、外すときに列を探さない）。
    enum class ComponentListKind : std::uint8_t {
        Start,       ///< まだ OnStart を呼んでいない物（Scene::StartIfNeeded がこの列だけを回す）
        FixedUpdate, ///< FixedUpdate を上書きした型の物
        Update,      ///< Update を上書きした型の物
        LateUpdate,  ///< LateUpdate を上書きした型の物
        Coroutines,  ///< コルーチンを持つ物（最初の StartCoroutine から）
        Type,        ///< 型ごとの登録簿（Scene::GetComponents。登録の順のまま。呼ぶ列ではない。DOD-1 の ⑤）
        Renderable,  ///< IRenderable も継承している物の登録簿（登録の順のまま。呼ぶ列ではない。DOD-1 の ⑤）
        Count,
    };

    /// @brief 呼ぶ列（GameObject の作られた順 → 登録の順に並べ直す列）か。Type と Renderable は、登録の順のままの登録簿。
    [[nodiscard]] constexpr bool IsComponentCallList(ComponentListKind kind) { return kind < ComponentListKind::Type; }

    /// @brief ComponentListKind の数。
    inline constexpr std::size_t kComponentListKindCount = static_cast<std::size_t>(ComponentListKind::Count);

    /// @brief 列に入っていない印（Component の列の中の位置）。
    inline constexpr std::uint32_t kNotInComponentList = 0xFFFFFFFFu;

    // 型が上書きした毎フレームの関数の印（GetComponentCallbackFlags。Scene は、印のある物だけを、その関数の呼ぶ列に入れる。DOD-1 の ④）
    inline constexpr std::uint8_t kComponentCallbackFixedUpdate = 1u << 0;
    inline constexpr std::uint8_t kComponentCallbackUpdate = 1u << 1;
    inline constexpr std::uint8_t kComponentCallbackLateUpdate = 1u << 2;

    template <class T>
    [[nodiscard]] consteval std::uint8_t GetComponentCallbackFlags();

    /// @brief GameObject に付ける機能の基底。Game 側の処理は、これを継承したクラスに書く（FW12-ARC-003）。
    /// @note  GameObject::AddComponent<T>() で作る。コンストラクタでは GameObject にまだ付いていないので、
    ///        GameObject や Transform に触るのは OnAwake から、他の Component を探すのは OnStart からにする（ENG-OBJ-001）。
    ///        Engine の機能に触るのは GetServices() からだけにする（OnDebugDraw の中では引数の DebugDraw& を、OnDebugGui の中では
    ///        引数の IDebugGui& を使ってよい。FW12-ARC-005）。
    ///        描画の関数は持たない。描画するものは IRenderable も継承し、Submit で描画の要求を積む。
    ///        デバッグの線は OnDebugDraw で積み、デバッグの窓（インスペクター）に出す値は OnDebugGui で出し、
    ///        「コードとしてコピー」で出すコードは BuildDebugCode で作る（ENGINE_DEBUG_TOOLS のときだけ。override も #if ENGINE_DEBUG_TOOLS で囲む）。
    ///
    /// 呼ばれる順:
    /// - OnAwake: AddComponent の中ですぐ
    /// - OnStart: 付けた次のフレームの最初の FixedUpdate / Update の前に 1 回（有効で、GameObject が階層の中で有効になってから）
    /// - FixedUpdate → Update → LateUpdate: 毎フレーム（有効で、GameObject が階層の中で有効で、OnStart が済んだものだけ）
    /// - コルーチンの再開: 毎フレーム、全部の Update の後、LateUpdate の前（Update と同じく、OnStart が済んで動いているものだけ。StartCoroutine）
    /// - OnCollisionEnter / Stay / Exit、OnTriggerEnter / Exit: 固定ステップごとの物理の中（その固定ステップの FixedUpdate の後。押し戻した後）。
    ///   OnStart が済んで動いているものだけ（自分の GameObject の破棄の予約、自分の取り除く予約をされたものには呼ばない。
    ///   物理のコールバックの中で動き始めたものには、次の固定ステップから呼ぶ）。どの接触も Enter から始まる
    /// - IRenderable::Submit: OnStart が済んで、動いているものだけ（付けたフレームには描かない。ENG-OBJ-004）
    /// - OnDebugDraw: 毎フレームの描画の入力を集める最後（Submit の後）。Submit と同じく、OnStart が済んで動いているものだけ。
    ///   DebugDraw が無効の間は呼ばない（ENGINE_DEBUG_TOOLS のときだけ）
    /// - OnEnable / OnDisable: SetEnabled、GameObject::SetActive、親の付け替えで、動く・止まるが切り替わったときだけ
    ///   （追加と破棄のときは呼ばない。そのときの処理は OnAwake と OnDestroy に書く）。
    ///   ENGINE_DEBUG_TOOLS のときは、描画の入力を集めた後（SceneDebugPanel、Component の OnDebugGui、IGame::OnDebugGui の中）にも
    ///   呼ばれることがある。その中では、このフレームに積んだ Mesh と Material を手放さない（描画の要求が借りている）
    /// - OnDebugGui: 描画の入力を集めた後（SceneDebugPanel の中）。選んだ GameObject の、OnStart が済んで取り除く予約をしていないものだけ
    ///   （無効でも呼ぶ。ENGINE_DEBUG_TOOLS のときだけ）。その中では、このフレームに積んだ Mesh と Material を手放さない
    /// - BuildDebugCode: 「コードとしてコピー」を押したとき（SceneDebugPanel の中）。OnStart が済んで取り除く予約をしていないものだけ
    ///   （無効でも呼ぶ。ENGINE_DEBUG_TOOLS のときだけ）。空の束を返したものには、窓に出さない IDebugGui で OnDebugGui をもう一度呼ぶ
    /// - OnDestroy: RemoveComponent か GameObject の破棄の後、フレームの区切りで 1 回。これが最後の呼び出し（呼ぶ前に、コルーチンを全部壊す）
    /// Scene::Load の直後（OnLoad の後）はフレームの区切りとして扱うので、OnLoad で付けたものは最初のフレームから動いて描かれる。
    class Component {
    public:
        virtual ~Component();

        Component(const Component&) = delete;
        Component& operator=(const Component&) = delete;

        /// @brief 有効・無効を切り替える。無効の間は FixedUpdate / Update / LateUpdate と描画の対象にしない。
        void SetEnabled(bool isEnabled);
        [[nodiscard]] bool IsEnabled() const { return m_isEnabled; }

        /// @brief 自分が有効で、GameObject も階層の中で有効で、破棄されていないか。
        [[nodiscard]] bool IsActiveAndEnabled() const;

        /// @brief 取り除く予約が済んでいるか（フレームの区切りで OnDestroy が呼ばれて消える）。
        [[nodiscard]] bool IsPendingDestroy() const { return m_isPendingDestroy; }

        /// @brief 自分が付いている GameObject（OnAwake から使える。コンストラクタの中ではまだ付いていない）。
        [[nodiscard]] GameObject& GetGameObject() const {
            ENGINE_ASSERT(m_gameObject != nullptr, "The component is not attached yet. Access the GameObject in OnAwake or later.");
            return *m_gameObject;
        }

        /// @brief 自分が付いている GameObject の Transform。
        [[nodiscard]] Transform& GetTransform() const;

        /// @brief 自分が付いている GameObject の Scene。
        [[nodiscard]] Scene& GetScene() const;

        /// @brief Engine の機能の束（Scene が読み込まれている間だけ使える）。
        [[nodiscard]] const EngineServices& GetServices() const;

        /// @brief 入力（GetServices().GetInput() の短縮）。
        [[nodiscard]] const Input& GetInput() const;

        /// @brief 名前付きの操作（GetServices().GetInputActions() の短縮。読むだけ）。
        [[nodiscard]] const InputActions& GetInputActions() const;

        /// @brief 自分の型の ID（AddComponent<T>() の T）。
        [[nodiscard]] ComponentTypeId GetTypeId() const { return m_typeId; }

        /// @brief OnStart が済んだか（インスペクターが欄の表を出すかを決める。エンジン化の E1 ③）。
        [[nodiscard]] bool HasStarted() const { return m_hasStarted; }

#if ENGINE_DEBUG_TOOLS
        /// @brief デバッグの窓に、この Component の値を出す（SceneDebugPanel が呼ぶ。ENGINE_DEBUG_TOOLS のときだけある）。
        /// @param gui 欄を出す口（呼ばれている間だけ使える）
        /// @return OnDebugGui を呼んだら true。OnStart が済んでいないものと、取り除く予約をしたものには呼ばずに false
        /// @note  Game のコードからは呼ばない（使える IDebugGui は SceneDebugPanel の中にしか無い）。
        [[nodiscard]] bool TryShowDebugGui(IDebugGui& gui);

        /// @brief 今の値を、貼れるコードの束にする（SceneDebugPanel が「コードとしてコピー」で呼ぶ。ENGINE_DEBUG_TOOLS のときだけある）。
        /// @param outCode 束を入れる先（true を返すときだけ書き換える）
        /// @return BuildDebugCode を呼んだら true。OnStart が済んでいないものと、取り除く予約をしたものには呼ばずに false
        [[nodiscard]] bool TryBuildDebugCode(DebugCode& outCode) const;
#endif

    protected:
        /// @note  定義は Component.cpp に置く（コルーチンの持ち物 m_coroutines の CoroutineRunner は、ヘッダーでは不完全な型のため）。
        Component();

        /// @brief GameObject に付いた直後に呼ばれる。自分の初期化だけを行う。
        virtual void OnAwake() {}

        /// @brief 最初の更新の前に 1 回呼ばれる。他の Component や他の GameObject を探すのはここから。
        virtual void OnStart() {}

        /// @brief 止まっていた状態から動く状態に切り替わったときに呼ばれる。
        virtual void OnEnable() {}

        /// @brief 動いていた状態から止まる状態に切り替わったときに呼ばれる。
        virtual void OnDisable() {}

        /// @brief 固定の間隔で呼ばれる更新（物理を扱う処理用）。
        /// @param fixedDeltaTime 固定の間隔（秒）
        virtual void FixedUpdate([[maybe_unused]] float fixedDeltaTime) {}

        /// @brief 毎フレームの更新。
        /// @param deltaTime 前のフレームからの経過時間（秒）
        virtual void Update([[maybe_unused]] float deltaTime) {}

        /// @brief すべての Update が終わった後の更新（カメラの追従など）。
        /// @param deltaTime 前のフレームからの経過時間（秒）
        virtual void LateUpdate([[maybe_unused]] float deltaTime) {}

        /// @brief 破棄される直前に 1 回呼ばれる。他のシステムへの登録の解除はここで行う。
        /// @note  呼ぶ前に、この Component のコルーチンを全部壊している（その中の StartCoroutine は動かさない）。
        virtual void OnDestroy() {}

        /// @brief 衝突が始まった固定ステップで呼ばれる（どちらの Collider も Trigger でない組）。
        /// @param info 相手と接触の情報（法線は相手から自分へ向く）
        /// @note  衝突が続いている途中で自分が動き始めた（追加された、有効に戻った、GameObject が有効に戻った）ときは、次の固定ステップで呼ばれる。
        virtual void OnCollisionEnter([[maybe_unused]] const CollisionInfo& info) {}

        /// @brief OnCollisionEnter の後、衝突が続いている固定ステップごとに呼ばれる（OnCollisionEnter を呼んだ固定ステップでは呼ばない）。
        /// @param info 相手と接触の情報（法線は相手から自分へ向く）
        virtual void OnCollisionStay([[maybe_unused]] const CollisionInfo& info) {}

        /// @brief OnCollisionEnter を受けた衝突が終わった固定ステップで呼ばれる。相手が破棄・無効になって終わったときも呼ぶ。
        /// @param info 相手と、最後に接触していた固定ステップの接触の情報
        /// @note  自分（か自分の GameObject）が動いていない間に終わった接触では、自分には呼ばない。
        ///        接触を数える Component は、OnDisable で数を 0 に戻す（動き始めたときにまだ接触していれば、次の固定ステップで Enter がもう一度来るので、数がそろう）。
        virtual void OnCollisionExit([[maybe_unused]] const CollisionInfo& info) {}

        /// @brief Trigger との重なりが始まった固定ステップで呼ばれる（どちらかの Collider が Trigger の組）。
        /// @param info 相手と接触の情報（法線は相手から自分へ向く）
        /// @note  重なりが続いている途中で自分が動き始めたときは、次の固定ステップで呼ばれる（OnCollisionEnter と同じ）。
        virtual void OnTriggerEnter([[maybe_unused]] const CollisionInfo& info) {}

        /// @brief OnTriggerEnter を受けた重なりが終わった固定ステップで呼ばれる。相手が破棄・無効になって終わったときも呼ぶ。
        /// @param info 相手と、最後に重なっていた固定ステップの接触の情報
        /// @note  OnCollisionExit と同じく、自分（か自分の GameObject）が動いていない間に終わった重なりでは、自分には呼ばない。
        ///        重なりを数える Component は、OnDisable で数を 0 に戻す。
        virtual void OnTriggerExit([[maybe_unused]] const CollisionInfo& info) {}

        //============================================================
        // コルーチン（自分のコルーチンだけを始めて止める。枠は this を覚えているので、ほかの Component に預けない。
        // 始める物と co_await する子は、自分のメンバ関数か、値の引数だけを受ける関数にする。ほかの Component のメンバ関数のコルーチンは、
        // その Component が先に消えると、壊れたメモリを読む）
        //============================================================

        /// @brief コルーチンを始める。その場で最初の co_await まで動かし、続きは毎フレームの再開の段（Update の後、LateUpdate の前）で動かす。
        /// @param coroutine 自分のメンバ関数のコルーチン（`StartCoroutine(Blink())`）
        /// @return 止める・有無を問う鍵。最初の区間で終わったときは、HasCoroutine が false の鍵
        /// @note  最初の区間は、動いていない間（無効、GameObject が階層の中で無効）と OnStart の前でも、ここで動く。
        ///        続きは、OnStart が済んで動いている間の段でだけ進め、動いていない間は時間も数も進まない（動き始めると続きから動く）。
        ///        待ち始めたフレームの再開の段では動かさない（次のフレームの段から。OnLoad と、読み込みのときの OnAwake で始めた物は、最初のフレームの段から）。
        ///        GameObject に付く前（コンストラクタの中）は使えない（アサート）。破棄の後（OnDestroy の中を含む）は、Warn を出して動かさない。
        ///        OnAwake で始めると、最初の区間は OnAwake の中で動く（ほかの Component を探すのは OnStart から。ENG-OBJ-001）。
        CoroutineHandle StartCoroutine(Coroutine coroutine);

        /// @brief slot のコルーチンを止めてから coroutine を始め、新しい鍵を slot に入れる（StopCoroutine と StartCoroutine を続けて呼ぶのと同じ）。
        /// @param slot      前のコルーチンの鍵（空、終わった、止めた物でもよい）。自分のメンバ変数にする
        /// @param coroutine 始めるコルーチン（StartCoroutine と同じ決まり）
        /// @return 新しい鍵（slot に入れた値）
        /// @note  値 1 つ（位置、透明度など）に鍵を 1 つ持ち、その値を動かす Tween をこれで始めると、前の Tween が残って同じ値を書き合わない。
        ///        coroutine の最初の区間は、slot を置き換える前に動く。コルーチンの中から自分の鍵で呼ぶと、自分は StopCoroutine と同じく
        ///        次の co_await で止まる。
        CoroutineHandle RestartCoroutine(CoroutineHandle& slot, Coroutine coroutine);

        /// @brief handle のコルーチンを止めて壊す。空、終わった、止めた、ほかの Component の handle なら何もしない。
        /// @param handle 止めるコルーチンの鍵
        /// @note  コルーチンの中から止めたときは、次の co_await で必ず止まる（すぐ満たされる待ちと子でも止まり、その co_await の後へは進まない）。
        void StopCoroutine(CoroutineHandle handle);

        /// @brief 自分のコルーチンを全部止めて壊す（コルーチンの中から呼んだときは、StopCoroutine と同じく次の co_await で止まる）。
        void StopAllCoroutines();

        /// @brief handle のコルーチンが、終わっておらず止めてもいないか（動いていない間に止まっている物も true）。
        /// @param handle 問うコルーチンの鍵
        [[nodiscard]] bool HasCoroutine(CoroutineHandle handle) const;

#if ENGINE_DEBUG_TOOLS
        /// @brief デバッグの窓（インスペクター）に値を出し、直せるようにする。描画の入力を集めた後に、
        ///        選んだ GameObject の、OnStart が済んで取り除く予約をしていない Component に呼ばれる（無効でも呼ばれる）。
        /// @param gui 欄を出す口（呼ばれている間だけ使える。覚えておかない。FW12-ARC-005）
        /// @note  描画の入力を集めた後に呼ばれるので、このフレームに積んだ Mesh と Material を手放さない（描画の要求が借りている）。
        ///        値を変えるのは、欄の関数が true を返したときだけにする（FW12-DBG-003。「コードとしてコピー」で、窓に出さない IDebugGui でもう一度呼ばれることがある）。
        ///        セッターのある値は、写しを欄に渡し、true のときにセッターを呼ぶ（セッターの確かめを通す）。
        virtual void OnDebugGui([[maybe_unused]] IDebugGui& gui) {}

        /// @brief 今の値を、Scene の OnLoad に貼れるコードの束にする。「コードとしてコピー」で、OnStart が済んで
        ///        取り除く予約をしていない Component に呼ばれる。
        /// @return 束。既定は空（そのときは、SceneDebugPanel が OnDebugGui の欄の値をコメントにして出す。FW12-DBG-003）
        /// @note  状態を変えない（const）。文字は CodeLiteral で作る。設定の値は m_calls、その瞬間の状態は m_snapshotCalls、
        ///        セッターで書けない値は m_comments に入れる。
        [[nodiscard]] virtual DebugCode BuildDebugCode() const;

        /// @brief デバッグの線（当たり判定、視界、レイなど）を積む。毎フレーム、描画の入力を集める最後に呼ばれる。
        /// @param draw 線を積む先（そのフレームだけ描かれる）
        /// @note  状態を変えない（const）。線は、FixedUpdate や物理のコールバックではなく、ここか Update / LateUpdate で積む
        ///        （固定ステップが 0 回のフレームには出ず、2 回以上のフレームでは重なって出るため）。
        virtual void OnDebugDraw([[maybe_unused]] DebugDraw& draw) const {}
#endif

    private:
        friend class CoroutineRunner;
        friend class GameObject;
        friend class PhysicsSystem;
        friend class Scene;
        // 型が FixedUpdate・Update・LateUpdate を上書きしたかを、protected の名前を見て決める（DOD-1 の ④）
        template <class T>
        friend consteval std::uint8_t GetComponentCallbackFlags();

        /// @brief 更新・描画・物理の対象か（動いていて、OnStart が済んでいる）。
        [[nodiscard]] bool IsReadyToUpdate() const { return m_isRunning && m_hasStarted; }

        /// @brief 「動いているか」を今の状態に合わせ、変わったときだけ OnEnable / OnDisable を呼ぶ。何度呼んでもよい。
        void RefreshRunningState();

        /// @brief 「OnStart が済んで動いている」状態になった時点として、Scene で最後に進めた固定ステップの番号を覚える（その状態になるたびに呼ぶ）。
        void RecordReadyStep();

        /// @brief 再開の段。コルーチンを進める（Scene が、コルーチンを持って動いている Component にだけ呼ぶ）。
        /// @param deltaTime         前のフレームからの経過時間（秒。時間の倍率を掛けた値）
        /// @param unscaledDeltaTime 前のフレームからの経過時間（秒。時間の倍率を掛けない値）
        /// @param frameIndex        今のフレームの番号（このフレームに止まったコルーチンは動かさない）
        void ResumeCoroutines(float deltaTime, float unscaledDeltaTime, std::uint64_t frameIndex);

        /// @brief コルーチンを全部壊す（GameObject が、m_isDestroyed を立てた後、OnDestroy の前に呼ぶ。OnDestroy を呼ばずに破棄するときは、メモリを放す前に呼ぶ）。
        void DestroyCoroutines();

        GameObject* m_gameObject = nullptr;  ///< 借用。AddComponent の中で設定する
        IRenderable* m_renderable = nullptr; ///< 自分が IRenderable も継承していれば、その部分。AddComponent の中で設定する
        ComponentTypeId m_typeId;            ///< AddComponent の中で設定する
        bool m_isEnabled = true;
        bool m_isRunning = false; ///< 最後に通知した「動いているか」（有効 かつ GameObject が階層の中で有効 かつ 破棄されていない）
        bool m_hasStarted = false;
        bool m_isPendingDestroy = false;
        bool m_isDestroyed = false;                    ///< 破棄の印（OnDestroy の直前に立てる。OnDestroy を呼ばずに破棄する物にも、コルーチンを壊す前に立てる。この後はコールバックを呼ばず、StartCoroutine も動かさない）
        std::uint64_t m_readyStep = 0;                 ///< 最後に「OnStart が済んで動いている」状態になったときの固定ステップの番号（接触の途中から動き始めたかを決めるのに使う）
        std::unique_ptr<CoroutineRunner> m_coroutines; ///< 自分のコルーチン（最初の StartCoroutine で作る）
        std::uint8_t m_callbackFlags = 0;              ///< 型が上書きした毎フレームの関数（kComponentCallback* の組。AddComponent の中で設定する。DOD-1 の ④）
        std::uint64_t m_registrationOrder = 0;         ///< Scene に登録した順の番号（呼ぶ順の鍵の後ろ半分。1 つの GameObject の中では付けた順と同じ。DOD-1 の ④）
        /// Scene の列（ComponentListKind）の中の自分の位置（入っていなければ kNotInComponentList。Scene が足す・外す・詰めるときに書き直す。DOD-1 の ④）
        std::array<std::uint32_t, kComponentListKindCount> m_listPositions = { kNotInComponentList, kNotInComponentList, kNotInComponentList, kNotInComponentList,
            kNotInComponentList, kNotInComponentList, kNotInComponentList };
        static_assert(kComponentListKindCount == 7, "m_listPositions must start with kNotInComponentList for every list.");
    };

    /// @brief 型 T が、FixedUpdate・Update・LateUpdate のどれを自分で（か、Component との間の基底で）宣言したか（kComponentCallback* の組。DOD-1 の ④）。
    /// @note  宣言していなければ、名前は Component の物で、メンバー関数のポインターの型が void (Component::*)(float) になる（Component の friend なので
    ///        protected でも見える）。T が自分で宣言した物は、型が void (T::*)(float) になるか、private で見えずに requires が偽になる（どちらも宣言した、とする）。
    ///        宣言していない関数は Component の空の関数なので、呼ばなくても振る舞いは同じ（Scene がその関数の呼ぶ列に入れない）。
    template <class T>
    [[nodiscard]] consteval std::uint8_t GetComponentCallbackFlags() {
        static_assert(std::is_base_of_v<Component, T>, "T must derive from Engine::Component.");
        std::uint8_t flags = 0;
        if constexpr (requires { &T::FixedUpdate; }) {
            if constexpr (!std::is_same_v<decltype(&T::FixedUpdate), void (Component::*)(float)>) {
                flags |= kComponentCallbackFixedUpdate;
            }
        }
        else {
            flags |= kComponentCallbackFixedUpdate;
        }
        if constexpr (requires { &T::Update; }) {
            if constexpr (!std::is_same_v<decltype(&T::Update), void (Component::*)(float)>) {
                flags |= kComponentCallbackUpdate;
            }
        }
        else {
            flags |= kComponentCallbackUpdate;
        }
        if constexpr (requires { &T::LateUpdate; }) {
            if constexpr (!std::is_same_v<decltype(&T::LateUpdate), void (Component::*)(float)>) {
                flags |= kComponentCallbackLateUpdate;
            }
        }
        else {
            flags |= kComponentCallbackLateUpdate;
        }
        return flags;
    }
} // namespace Engine
