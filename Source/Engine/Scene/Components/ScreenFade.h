#pragma once

#include <cstdint>

#include "Engine/Render/RenderItem.h"
#include "Engine/Scene/Component.h"
#include "Engine/Scene/Coroutine.h"

namespace Engine {
    /// @brief 画面を黒で覆って、明るくする・暗くする標準の Component（Scene の切り替えの演出。8e の ③）。
    /// @note  同じ GameObject の UiImage（無ければ OnAwake で足す。あれば、それを使う）を全画面（アンカー 0〜1、大きさの差 0、回転 0）にし、
    ///        テクスチャを外して UV を全体に戻し（白 × 黒 = 黒）、層 kLayer（255）と層の中の順 kOrderInLayer（0xFFFF）で、ほかの UI の上に描く
    ///        （Debug の線と ImGui の窓は、その上）。UiImage の有効・無効には触らない。黒の A（GetAlpha）を、StartFadeOut で 1 へ、StartFadeIn で 0 へ、
    ///        秒で線形に動かす（自分のコルーチンの TweenValueRealtime。時間の倍率を掛けないので、止めた時間の中でも動く）。
    ///        UiImage は使うたびに引く（ポインタを持たない。8e のレビュー）。Game が UiImage を取り除くと、その後は何も描かない（A は動く）。
    ///        ScreenFade か GameObject が動いていない間（無効、OnStart の前）は、コルーチンの決まりどおり A が進まず、IsFading も true のまま。
    ///        待つ側は、コルーチンの決まり（README の節「コルーチン」。ほかの Component のコルーチンを co_await しない）に合わせて、
    ///        GameObjectHandle と co_await WaitUntil([...] { return !fade->IsFading(); }) で待つ。
    class ScreenFade final : public Component {
    public:
        static constexpr RenderLayer kLayer = static_cast<RenderLayer>(255); ///< 描く層（RenderLayer::Foreground（200）より上）
        static constexpr std::uint16_t kOrderInLayer = 0xFFFF;               ///< 層の中の順（いちばん後）

        /// @brief 今の A から 1（真っ黒）へ、seconds 秒で暗くする（前の動きは止める）。
        /// @param seconds 秒（0 以下か有限でなければ、すぐ真っ黒にする）
        void StartFadeOut(float seconds);

        /// @brief 今の A から 0（透明）へ、seconds 秒で明るくする（前の動きは止める）。
        /// @param seconds 秒（0 以下か有限でなければ、すぐ透明にする）
        void StartFadeIn(float seconds);

        /// @brief すぐ真っ黒にする（動いていれば止める。Scene の OnLoad で作って、StartFadeIn の前に置く）。
        void SetOpaque();

        /// @brief 動いている途中か（StartFadeOut / StartFadeIn の後、終わるまで true。止めている間も true）。
        [[nodiscard]] bool IsFading() const { return m_isFading; }

        /// @brief 黒の A（0〜1。0 は透明、1 は真っ黒。既定は 0）。
        [[nodiscard]] float GetAlpha() const { return m_alpha; }

    protected:
        /// @brief 同じ GameObject の UiImage を探し（取り除く予約が済んだ物しか無ければ足す）、全画面・回転 0・テクスチャ無し・層・順・黒を決める。
        void OnAwake() override;

    private:
        /// @brief A を UiImage の色に写す（UiImage を引き、無いか取り除く予約が済んでいれば何もしない）。
        void ApplyAlpha();

        /// @brief A を target へ、seconds 秒で動かし始める。
        void StartFade(float target, float seconds);

        /// @brief A を from から to へ、seconds 秒で動かすコルーチン（終わったら IsFading を false にする）。
        Coroutine RunFade(float from, float to, float seconds);

        CoroutineHandle m_fadeCoroutine; ///< 動いているコルーチンの鍵（RestartCoroutine で置き換える）
        float m_alpha = 0.0f;            ///< 今の A
        bool m_isFading = false;
    };
} // namespace Engine
