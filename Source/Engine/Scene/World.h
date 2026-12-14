#pragma once

#include <cstdint>
#include <memory>
#include <optional>

#include "Engine/Scene/EngineServices.h"

namespace Engine {
    class PhysicsSystem;
    struct RenderFrame;
    class SceneManager;

    /// @brief World の 1 フレームの CPU の時間（ms。NewFrame で 0 に戻し、Update・StartPending・CollectRender が足す。DOD-1 の ①）。
    /// @note  Application が描画の時間の道具（FrameTimings）に渡す。Scene 層は Render 層の FrameTimings を知らないので、値だけを持つ（FW12-ARC-001）。
    ///        呼ばなかった段（Debug の停止の間の Update など）は 0 のまま。
    struct WorldTimings final {
        double m_startMilliseconds = 0.0;       ///< OnStart の呼び出し（Scene::StartIfNeeded）
        double m_fixedUpdateMilliseconds = 0.0; ///< FixedUpdate（このフレームの固定ステップの全部の合計。0 回なら 0）
        double m_physicsMilliseconds = 0.0;     ///< 物理（固定ステップの全部の合計）
        double m_updateMilliseconds = 0.0;      ///< Update（Scene の OnUpdate を含む）
        double m_coroutineMilliseconds = 0.0;   ///< コルーチンの再開
        double m_lateUpdateMilliseconds = 0.0;  ///< LateUpdate
        double m_flushMilliseconds = 0.0;       ///< フレームの区切り（生成と破棄の反映）
        double m_collectMilliseconds = 0.0;     ///< 描画の入力の収集（CollectRender）
        int m_fixedStepCount = 0;               ///< このフレームの固定ステップの回数
    };

    /// @brief Engine 側の更新の司令塔。Scene の切り替えの適用、固定ステップの更新と物理の回数の計算、描画の入力の収集を行う。
    /// @note  GameObject には直接触らない（Scene を通す）。描画しない。物理の計算は PhysicsSystem に任せる。
    class World final {
    public:
        World();
        ~World();

        World(const World&) = delete;
        World& operator=(const World&) = delete;

        /// @brief 初期化する。初期化済みなら何もしない。
        /// @param services       Scene に貸す Engine の機能の束（中身は Application が持つ）
        /// @param fixedDeltaTime FixedUpdate の間隔（秒。0 より大きい）
        /// @param maxFixedSteps  1 フレームに回す FixedUpdate の最大の回数（処理落ちのときに増え続けないように）
        void Initialize(const EngineServices& services, float fixedDeltaTime, int maxFixedSteps);

        /// @brief 今の Scene を下ろして終了する。何度呼んでもよい。
        void Finalize();

        /// @brief Scene の切り替えの予約があれば適用する（フレームの先頭で 1 回呼ぶ。裏読みの持ち手付きの予約は、済むまで切り替えない。8e の ③）。
        /// @note  新しい Scene の OnLoad の直後にフレームの区切りを 1 回入れるので、OnLoad で作ったものは最初のフレームから動いて描かれる。
        void ApplyPendingSceneChange();

        /// @brief 今の Scene のフレームの番号を 1 進め、このフレームの CPU の時間（WorldTimings）を 0 に戻す（フレームの頭で 1 回。ApplyPendingSceneChange の後、
        ///        IGame::OnUpdate と Update の前）。
        /// @note  コルーチンは、止まったフレームの番号より後の段でだけ再開する（待ち始めたフレームの段では動かない）。
        ///        IGame::OnUpdate より前に進めるので、そこで始めた物も、そのフレームの段では動かない。
        void NewFrame();

        /// @brief 今の Scene を 1 フレーム進める（NewFrame の後に呼ぶ）。
        ///        OnStart → FixedUpdate と物理（固定ステップごとに交互。0 回以上）→ Update → コルーチンの再開 → LateUpdate → フレームの区切り（生成と破棄の反映）の順。
        /// @param deltaTime         前のフレームからの経過時間（秒。時間の倍率を掛けた値）
        /// @param unscaledDeltaTime 前のフレームからの経過時間（秒。時間の倍率を掛けない値。コルーチンの WaitForSecondsRealtime などに渡す）
        /// @note  時間は Application が Time から読んで渡す（Scene とコルーチンの待ちは Time を読まない）。
        void Update(float deltaTime, float unscaledDeltaTime);

        /// @brief 今の Scene を進めずに、OnStart と生成と破棄の反映だけを行う（Debug の停止と一時停止の間に、Update の代わりに呼ぶ。8c-2b）。
        /// @note  FixedUpdate、物理、Update、コルーチンの再開、LateUpdate は呼ばない。描く要求は OnStart が済んだ Component だけが出すので、停止の間も
        ///        OnStart は呼ぶ（起動したばかりの場面と、□ で作り直した場面を描くため）。
        void StartPending();

        /// @brief 今の Scene から、描画の入力（カメラ、ライト、描画の要求）を frame に集める。
        void CollectRender(RenderFrame& frame);

        /// @brief Scene の切り替えの窓口（初期化の後だけ使える）。
        [[nodiscard]] SceneManager& GetSceneManager();
        [[nodiscard]] const SceneManager& GetSceneManager() const;

        /// @brief 物理（重力などの設定の窓口。初期化の後だけ使える）。
        [[nodiscard]] PhysicsSystem& GetPhysics();
        [[nodiscard]] const PhysicsSystem& GetPhysics() const;

        /// @brief このフレームの CPU の時間（前の NewFrame から足した値。DOD-1 の ①）。
        [[nodiscard]] const WorldTimings& GetTimings() const { return m_timings; }

    private:
        std::unique_ptr<PhysicsSystem> m_physics;
        std::unique_ptr<SceneManager> m_sceneManager;
        std::optional<EngineServices> m_services;
        float m_fixedDeltaTime = 1.0f / 60.0f;
        int m_maxFixedSteps = 5;
        float m_fixedAccumulator = 0.0f;
        std::uint32_t m_nextSceneId = 1; ///< 次に読み込む Scene に付ける番号（Handle が前の Scene の GameObject を指さないように）
        WorldTimings m_timings;          ///< このフレームの CPU の時間（NewFrame で 0 に戻す）
    };
} // namespace Engine
