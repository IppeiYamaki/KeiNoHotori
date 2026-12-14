#include "Engine/Scene/SceneManager.h"

#include <chrono>
#include <format>
#include <typeinfo>
#include <utility>

#include "Engine/Scene/Scene.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    SceneManager::SceneManager() = default;

    SceneManager::~SceneManager() { UnloadAll(); }

    void SceneManager::Request(std::unique_ptr<Scene> scene) { Request(std::move(scene), PreloadHandle()); }

    void SceneManager::Request(std::unique_ptr<Scene> scene, PreloadHandle preload) {
        ENGINE_ASSERT(scene != nullptr, "The requested scene is null.");
        if (scene == nullptr) {
            return;
        }
        if (m_next != nullptr) {
            // 前の予約（と、その裏読みの持ち手）を捨てる。持ち手を全部手放せば、まだ始めていない仕事は次の AssetManager::Update で取り消される
            // 文は持ち手の有無で選ぶ（持ち手の無い予約は、次のフレームの頭に必ず切り替わるので、同じフレームの物だけ。持ち手付きの予約は、前のフレームから
            // 待っていることがある。取り消した持ち手も含む。捨てるのは予約が持つ持ち手の写しだけで、Game がほかに写しを持っていれば取り消されない。8e のレビュー）
            ENGINE_LOG_WARN(m_nextPreload.IsValid() ? "A scene change with a preload handle was already requested. The earlier request is discarded and its preload handle is released."
                                                    : "A scene change was already requested in this frame. The earlier request is discarded.");
        }
        m_next = std::move(scene);
        m_nextPreload = std::move(preload);
    }

    bool SceneManager::Apply(World& world, const EngineServices& services, std::uint32_t sceneId) {
        if (m_next == nullptr) {
            return false;
        }
        // 裏読みが済むまで切り替えない（今の Scene は動いて描かれる。済んだフレームの先頭で切り替える。8e の ③）
        if (!m_nextPreload.IsComplete()) {
            return false;
        }
        // 先に取り出しておく（OnUnload や OnLoad の中の予約は、次のフレームの先頭で切り替える）。裏読みの持ち手は、次の Scene の OnLoad の後まで持つ
        // （前の Scene が先に壊れても、読んだ資産を持ち続ける。OnLoad の Load* はキャッシュに当たる）
        std::unique_ptr<Scene> next = std::move(m_next);
        const PreloadHandle preload = std::exchange(m_nextPreload, PreloadHandle());
        if (m_current != nullptr) {
            m_current->Unload();
            m_current.reset();
        }
        m_current = std::move(next);
        // OnLoad にかかった時間を 1 行出す（読み込みの時間を測る。切り替えのたびに 1 行。8e の ③）
        const auto start = std::chrono::steady_clock::now();
        m_current->Load(world, services, sceneId);
        const double milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        const Scene& loaded = *m_current;
        // 取り消した持ち手は済んだに数えるので、ここに来る（読んだ資産は Cancel で手放してあり、OnLoad が同期で読んだ）
        const char* const preloadText = !preload.IsValid() ? "" : preload.IsCancelled() ? ", after its cancelled preload"
                                                                                        : ", after its preload";
        ENGINE_LOG_INFO(std::format("Loaded the scene {} in {:.1f} ms (OnLoad{}).", typeid(loaded).name(), milliseconds, preloadText));
        return true;
    }

    void SceneManager::UnloadAll() {
        m_next.reset();
        m_nextPreload = PreloadHandle();
        if (m_current != nullptr) {
            m_current->Unload();
            m_current.reset();
        }
        // Unload の中で予約されたものも捨てる
        m_next.reset();
        m_nextPreload = PreloadHandle();
    }
} // namespace Engine
