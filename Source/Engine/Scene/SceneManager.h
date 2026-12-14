#pragma once

#include <cstdint>
#include <memory>

#include "Engine/Graphics/Resources/AssetPreload.h"

namespace Engine {
    class EngineServices;
    class Scene;
    class World;

    /// @brief 今の Scene と次の Scene を持ち、切り替えの予約と適用を行う。
    /// @note  切り替えはフレームの先頭（World::ApplyPendingSceneChange）でだけ行う。すぐに読み込む public な関数は持たない。
    class SceneManager final {
    public:
        SceneManager();

        /// @brief 今の Scene を下ろしてから破棄する。
        ~SceneManager();

        SceneManager(const SceneManager&) = delete;
        SceneManager& operator=(const SceneManager&) = delete;

        /// @brief 次のフレームの先頭で切り替える Scene を予約する。前の予約があれば（同じフレームの物でも、裏読みを待っている前のフレームの物でも）、
        ///        Warn を出して後のものを使う。
        void Request(std::unique_ptr<Scene> scene);

        /// @brief 裏読み（AssetManager::RequestPreload）が済んだフレームの先頭で切り替える Scene を予約する（8e の ③）。
        /// @param scene   次の Scene
        /// @param preload 次の Scene の資産の裏読みの持ち手（済むまで切り替えない。次の Scene の OnLoad の後に手放すので、前の Scene が先に壊れても資産は残る。
        ///                空の持ち手なら、上の Request と同じ）
        /// @note  済むまでの間、今の Scene は動いて描かれる（HasPendingRequest は true）。済む前に別の予約が来たら、Warn を出して前の予約と持ち手を捨てる
        ///        （持ち手を全部手放せば、まだ始めていない仕事は次の AssetManager::Update で取り消される）。切り替えをやめるには、別の予約で置き換える。
        ///        持ち手の Cancel では切り替えは止まらない（取り消した持ち手は済んだに数えるので、次のフレームで切り替わり、次の Scene の OnLoad が全部を同期で読む）。
        ///        持ち手が守るのは、次の Scene の OnLoad（とその中の OnAwake）で読む物だけ（OnStart や Update で初めて読む物は、持ち手を手放した後なので、
        ///        ほかに持ち主が無ければ同期で読み直す）。
        void Request(std::unique_ptr<Scene> scene, PreloadHandle preload);

        /// @brief 今の Scene。まだ無ければ nullptr。
        [[nodiscard]] Scene* FindCurrent() { return m_current.get(); }
        [[nodiscard]] const Scene* FindCurrent() const { return m_current.get(); }

        /// @brief 切り替えの予約があるか。
        [[nodiscard]] bool HasPendingRequest() const { return m_next != nullptr; }

        /// @brief 切り替えの予約を、Warn を出さずに捨てる（予約が持つ裏読みの持ち手も手放す。予約が無ければ何もしない）。Debug の □（停止）が、作り直しの
        ///        予約の前に、再生の間に入った予約を捨てるのに使う（8c-2b）。
        void CancelRequest() {
            m_next.reset();
            m_nextPreload = PreloadHandle();
        }

    private:
        friend class World;

        /// @brief 予約があれば、今の Scene の OnUnload → 破棄 → 次の Scene の OnLoad の順に切り替える（予約の持ち手が済んでいなければ切り替えない）。
        ///        切り替えたら、OnLoad にかかった時間を Info で 1 行出し、OnLoad の後に持ち手を手放す（8e の ③）。
        /// @param sceneId 次の Scene に付ける読み込みの番号
        /// @return 切り替えたら true（予約が無いか、持ち手が済んでいなければ false）
        bool Apply(World& world, const EngineServices& services, std::uint32_t sceneId);

        /// @brief 今の Scene を下ろして破棄し、予約も捨てる。何度呼んでもよい。
        void UnloadAll();

        std::unique_ptr<Scene> m_current;
        std::unique_ptr<Scene> m_next;
        PreloadHandle m_nextPreload; ///< 次の Scene の資産の裏読み（済むまで切り替えない。切り替えた後、次の Scene の OnLoad の後に手放す。8e の ③）
    };
} // namespace Engine
