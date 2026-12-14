#include "Engine/Scene/SceneTransition.h"

#include <utility>

#include "Engine/Scene/Components/ScreenFade.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Utility/Assert.h"

namespace Engine {
    SceneTransition::SceneTransition(Scene& scene) : m_scene(&scene) {}

    SceneTransition::~SceneTransition() = default;

    void SceneTransition::StartFadeIn() {
        EnsureFade().SetOpaque();
        // 明るくし始めるのは 2 回目の Update（OnLoad の次のフレーム。ヘッダーの @note）
        m_updatesUntilFadeIn = 2;
    }

    void SceneTransition::Start(std::unique_ptr<Scene> next, PreloadHandle preload) {
        ENGINE_ASSERT(next != nullptr, "SceneTransition::Start needs the next scene.");
        if (m_isStarted) {
            return;
        }
        m_isStarted = true;
        m_updatesUntilFadeIn = 0; // まだ明るくし始めていなければ、明るくしない
        m_next = std::move(next);
        m_preload = std::move(preload);
        // 今の A から真っ黒までの分の秒で暗くする（真っ黒なら 0 秒で、すぐ済む）
        ScreenFade& fade = EnsureFade();
        fade.StartFadeOut(kFadeSeconds * (1.0f - fade.GetAlpha()));
    }

    void SceneTransition::Update() {
        // 明るくし始める時を待つ（StartFadeIn から 2 回目の Update）
        if (m_updatesUntilFadeIn > 0) {
            --m_updatesUntilFadeIn;
            if (m_updatesUntilFadeIn == 0) {
                if (ScreenFade* fade = FindFade()) {
                    fade->StartFadeIn(kFadeSeconds);
                }
            }
        }
        if (!m_isStarted || m_next == nullptr) {
            return;
        }
        // 暗くなるまで待つ（ScreenFade が無くなっていたら待たない）
        if (const ScreenFade* fade = FindFade(); fade != nullptr && fade->IsFading()) {
            return;
        }
        // 持ち手があれば、裏読みが済むまで SceneManager が待つ（済んでいれば次のフレームの頭で切り替わる）。頼んだら Scene と持ち手を手放す
        // （値の引数へ移すので、m_next は空になり、次からは頼まない）
        if (m_preload.IsValid()) {
            m_scene->RequestScene(std::move(m_next), std::exchange(m_preload, PreloadHandle()));
        }
        else {
            m_scene->RequestScene(std::move(m_next));
        }
    }

    ScreenFade* SceneTransition::FindFade() const {
        GameObject* fadeObject = m_scene->Resolve(m_fadeObject);
        if (fadeObject == nullptr || fadeObject->IsPendingDestroy()) {
            return nullptr;
        }
        ScreenFade* fade = fadeObject->FindComponent<ScreenFade>();
        return fade != nullptr && !fade->IsPendingDestroy() ? fade : nullptr;
    }

    ScreenFade& SceneTransition::EnsureFade() {
        if (ScreenFade* fade = FindFade()) {
            return *fade;
        }
        // GameObject が無いか、破棄の予約が済んでいれば作り直す。GameObject だけが残っていれば（Component を取り除いた）、Component を足す
        GameObject* fadeObject = m_scene->Resolve(m_fadeObject);
        if (fadeObject == nullptr || fadeObject->IsPendingDestroy()) {
            fadeObject = &m_scene->CreateObject("ScreenFade");
            m_fadeObject = fadeObject->GetHandle();
        }
        return fadeObject->AddComponent<ScreenFade>();
    }
} // namespace Engine
