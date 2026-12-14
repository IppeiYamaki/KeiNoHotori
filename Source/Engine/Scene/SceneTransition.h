#pragma once

#include <memory>

#include "Engine/Graphics/Resources/AssetPreload.h"
#include "Engine/Scene/GameObjectHandle.h"

namespace Engine {
    class Scene;
    class ScreenFade;

    /// @brief 画面を暗くしてから Scene を切り替える手順（切り替えを持つ Scene が 1 つずつ持つ。8e の ④。見本の Game から Engine に上げた。9z）。
    /// @note  画面は ScreenFade（GameObject「ScreenFade」）で覆う。持ち主の Scene は、OnLoad で StartFadeIn を（黒から明るくするときだけ）、
    ///        OnUpdate で切り替えの操作を読んだ後に Update を、毎フレーム呼ぶ。Start で暗くし始め、暗くなった後の Update で Scene::RequestScene
    ///        （裏読みの持ち手があれば、その版）を 1 回だけ呼ぶ。Scene はコルーチンを持てないので（README の節「コルーチン」）、
    ///        ScreenFade.h の勧める WaitUntil の代わりに、Update で毎フレーム ScreenFade::IsFading を見る。
    ///        ScreenFade を止めている間（インスペクターで GameObject か Component の有効を外す）は、暗くも明るくもならず、切り替えも止まる。
    class SceneTransition final {
    public:
        /// @brief 透明から真っ黒まで（真っ黒から透明まで）の秒（時間の倍率を掛けない）。
        static constexpr float kFadeSeconds = 0.4f;

        /// @param scene この手順を持つ Scene（借用。持ち主の Scene のメンバの初期化で *this を渡す）
        explicit SceneTransition(Scene& scene);
        ~SceneTransition();
        SceneTransition(const SceneTransition&) = delete;
        SceneTransition& operator=(const SceneTransition&) = delete;

        /// @brief 画面を真っ黒で覆い、kFadeSeconds 秒で明るくする（OnLoad で呼ぶ）。
        /// @note  明るくし始めるのは、2 回目の Update（OnLoad の次のフレーム）から。OnLoad の時間は次のフレームの経過時間に入り（1 フレーム 0.1 秒まで）、
        ///        OnLoad のフレームに始めると、頭の 4 分の 1 ほどが 1 フレームで飛ぶため。それより前に Start を呼ぶと、明るくせずに切り替える。
        void StartFadeIn();

        /// @brief 暗くし始める（もう始めていれば何もしない。ScreenFade が無ければ、透明で作ってから暗くする）。
        /// @param next    暗くなった後に切り替える Scene
        /// @param preload 次の Scene の資産の裏読みの持ち手（空なら、持ち手の無い RequestScene）。済んでいない持ち手を渡すと、暗くなった後、
        ///                済むまで真っ黒のまま待つ（SceneManager が待つ。進み具合は出ない）
        /// @note  暗くする秒は、今の A から真っ黒までの分（明るくしている途中なら短く、真っ黒なら待たない）。
        void Start(std::unique_ptr<Scene> next, PreloadHandle preload = {});

        /// @brief 毎フレーム 1 回（OnUpdate で）。StartFadeIn の後は明るくし始める時を待ち、Start の後は暗くなっていれば切り替えを頼む（1 回だけ）。
        void Update();

        /// @brief Start を呼んだか（呼ぶ側は、切り替えに向かっている間、切り替えの操作をもう受けない）。
        [[nodiscard]] bool IsStarted() const { return m_isStarted; }

    private:
        /// @brief ScreenFade を引く（GameObject か Component が無いか、取り除く予約が済んでいれば nullptr）。
        [[nodiscard]] ScreenFade* FindFade() const;

        /// @brief ScreenFade を返す（無ければ透明で作る。GameObject だけが残っていれば Component を足す）。
        ScreenFade& EnsureFade();

        Scene* m_scene = nullptr;      ///< 借用（この手順を持つ Scene）
        GameObjectHandle m_fadeObject; ///< ScreenFade の GameObject（Scene が持つ）
        std::unique_ptr<Scene> m_next; ///< 暗くなった後に切り替える Scene（頼んだら手放す）
        PreloadHandle m_preload;       ///< 次の Scene の資産の裏読みの持ち手（頼むときに渡す）
        int m_updatesUntilFadeIn = 0;          ///< 明るくし始めるまでの Update の数（StartFadeIn で 2。0 なら待っていない）
        bool m_isStarted = false;              ///< Start を呼んだか
    };
} // namespace Engine
