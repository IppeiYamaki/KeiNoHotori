#pragma once

// 値を時間で動かす Tween（コルーチンの関数）。co_await で終わるまで待つか、StartCoroutine（RestartCoroutine）で並べて動かす。
// - Tween と TweenRealtime は、曲線を通した 0〜1 の値を apply に渡す。TweenValue と TweenValueRealtime は、2 つの値の間を補間して渡す。
// - 始めたその場（最初の区間）で 0 の値（TweenValue は from）を 1 回渡し、その後は毎フレームの再開の段で渡す。経過が長さに届いたフレームに
//   1 の値（TweenValue は to そのもの）を渡して終わる。止める決まりと、動いていない間は進まない決まりは、31 のコルーチンのまま。
// - Tween 1 つごとに、コルーチンの枠を 1 つ new する（毎フレーム始めるような使い方はしない）。

#include <cmath>
#include <type_traits>
#include <utility>

#include "Engine/Scene/Coroutine.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Math/Ease.h"
#include "Engine/Utility/Math/MathConstants.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    /// @brief 時間の倍率を掛けた時間で、曲線を通した 0〜1 の値を apply に渡し続ける（倍率 0 の間は、同じ値を毎フレーム渡す）。
    /// @param seconds 長さ（秒。0 以下なら、その場で 1 を 1 回渡して終わる。NaN と ±inf はアサートで止め、Release では 0 として扱う）
    /// @param ease    曲線
    /// @param apply   `void(float)` で呼べる物（値で受け、コルーチンの枠に写る）。自分の Component のメンバを書くときだけ this を捕まえる。
    ///                ほかの物を書くときは Handle を捕まえて、呼ばれるたびに解決する（ENG-OBJ-002）。局所の変数を参照で捕まえない
    /// @return co_await で終わるまで待つか、StartCoroutine で並べて動かすコルーチン
    /// @note  渡す値は、始めたその場で 0、途中は EvaluateEase(ease, 経過 / 長さ)、最後は 1（Back と Elastic では途中で 0〜1 の外に出る）。
    ///        経過は double で足し、31 の秒の待ちと同じ幅（kCoroutineSecondsTolerance）で終える。
    ///        長さ 0 以下の Tween は待たない。それだけを回すループは、止まらずに固まる（WaitForFrames(0) だけを回すループと同じ）。
    ///        apply の中から同じ形の Tween を始め直す形は、始めるたびに呼び出しが入れ子になり、スタックがあふれて落ちる。
    template <class TApply>
    Coroutine Tween(float seconds, Ease ease, TApply apply) {
        static_assert(std::is_invocable_v<TApply&, float>, "The apply of Engine::Tween must be callable with a float.");
        ENGINE_ASSERT(std::isfinite(seconds), "The seconds of a tween must be finite.");
        const double duration = std::isfinite(seconds) ? static_cast<double>(seconds) : 0.0;
        if (duration <= 0.0) {
            apply(1.0f);
            co_return;
        }
        apply(0.0f);
        double elapsedSeconds = 0.0;
        for (;;) {
            elapsedSeconds += static_cast<double>(co_await WaitForNextFrame());
            if (elapsedSeconds >= duration - duration * kCoroutineSecondsTolerance) {
                apply(1.0f);
                co_return;
            }
            apply(EvaluateEase(ease, static_cast<float>(elapsedSeconds / duration)));
        }
    }

    /// @brief 時間の倍率を掛けない時間で、曲線を通した 0〜1 の値を apply に渡し続ける（倍率 0 の間も進む。ポーズの中の UI など）。
    /// @param seconds 長さ（Tween と同じ）
    /// @param ease    曲線
    /// @param apply   `void(float)` で呼べる物（決まりは Tween と同じ）
    /// @return co_await で終わるまで待つか、StartCoroutine で並べて動かすコルーチン
    /// @note  渡す値と気を付けることは Tween と同じ。時間は WaitForSecondsRealtime と同じく、再開の段が渡す倍率を掛けない経過時間の合計。
    template <class TApply>
    Coroutine TweenRealtime(float seconds, Ease ease, TApply apply) {
        static_assert(std::is_invocable_v<TApply&, float>, "The apply of Engine::TweenRealtime must be callable with a float.");
        ENGINE_ASSERT(std::isfinite(seconds), "The seconds of a tween must be finite.");
        const double duration = std::isfinite(seconds) ? static_cast<double>(seconds) : 0.0;
        if (duration <= 0.0) {
            apply(1.0f);
            co_return;
        }
        apply(0.0f);
        double elapsedSeconds = 0.0;
        for (;;) {
            elapsedSeconds += static_cast<double>(co_await WaitForNextFrameRealtime());
            if (elapsedSeconds >= duration - duration * kCoroutineSecondsTolerance) {
                apply(1.0f);
                co_return;
            }
            apply(EvaluateEase(ease, static_cast<float>(elapsedSeconds / duration)));
        }
    }

    /// @brief TweenValue が渡す値（曲線を通した t で from と to の間を補間する）。
    /// @param from 始まりの値
    /// @param to   終わりの値
    /// @param t    曲線を通した値（0〜1。Back と Elastic では外に出る）
    /// @return t が 0 なら from、1 なら to そのもの（ビットまで同じ）。ほかは補間した値
    /// @note  float は Math::Lerp、Vector2〜4 は Lerp（色はガンマのまま成分ごと）、Quaternion は Slerp。どれも t を [0, 1] に収めない
    ///        （Back と Elastic のはみ出しを、そのまま外へ延ばす）。曲線の値がちょうど 1 になったフレームでは、最後のフレームでなくても to そのものを
    ///        返す（終わりがゆっくりの曲線（InOut の族と Out の族の多く）は、float の丸めで最後より少し前から 1 になる。OutElastic と OutBack は、
    ///        途中で 1 をちょうど通るフレームがある）。Quaternion の内積が負の組では、そのフレームで Slerp が通る -to の側から to に変わる
    ///        （回転としては同じ）。
    template <class T>
    [[nodiscard]] T InterpolateTweenValue(const T& from, const T& to, float t) {
        static_assert(std::is_same_v<T, float> || std::is_same_v<T, Vector2> || std::is_same_v<T, Vector3> || std::is_same_v<T, Vector4> || std::is_same_v<T, Quaternion>,
            "Engine::TweenValue supports float, Vector2, Vector3, Vector4 and Quaternion.");
        if (t == 0.0f) {
            return from;
        }
        if (t == 1.0f) {
            return to;
        }
        if constexpr (std::is_same_v<T, float>) {
            return Math::Lerp(from, to, t);
        }
        else if constexpr (std::is_same_v<T, Quaternion>) {
            return Slerp(from, to, t);
        }
        else {
            return Lerp(from, to, t);
        }
    }

    /// @brief 時間の倍率を掛けた時間で、from から to へ補間した値を apply に渡し続ける。
    /// @param from    始まりの値（始めたその場で、そのまま渡す）
    /// @param to      終わりの値（最後のフレームと、曲線の値がちょうど 1 になったフレームに、そのまま渡す。InterpolateTweenValue）
    /// @param seconds 長さ（Tween と同じ）
    /// @param ease    曲線
    /// @param apply   `void(const T&)` で呼べる物（決まりは Tween と同じ）
    /// @return co_await で終わるまで待つか、StartCoroutine で並べて動かすコルーチン
    /// @note  T は float、Vector2、Vector3、Vector4、Quaternion（Slerp）。途中の値は InterpolateTweenValue。気を付けることは Tween と同じ。
    template <class T, class TApply>
    Coroutine TweenValue(T from, T to, float seconds, Ease ease, TApply apply) {
        static_assert(std::is_invocable_v<TApply&, const T&>, "The apply of Engine::TweenValue must be callable with the value type.");
        return Tween(seconds, ease, [from, to, apply = std::move(apply)](float t) mutable { apply(InterpolateTweenValue(from, to, t)); });
    }

    /// @brief 時間の倍率を掛けない時間で、from から to へ補間した値を apply に渡し続ける。
    /// @param from    始まりの値（TweenValue と同じ）
    /// @param to      終わりの値（TweenValue と同じ）
    /// @param seconds 長さ（Tween と同じ）
    /// @param ease    曲線
    /// @param apply   `void(const T&)` で呼べる物（決まりは Tween と同じ）
    /// @return co_await で終わるまで待つか、StartCoroutine で並べて動かすコルーチン
    /// @note  渡す値と気を付けることは TweenValue と同じ。時間は TweenRealtime と同じ。
    template <class T, class TApply>
    Coroutine TweenValueRealtime(T from, T to, float seconds, Ease ease, TApply apply) {
        static_assert(std::is_invocable_v<TApply&, const T&>, "The apply of Engine::TweenValueRealtime must be callable with the value type.");
        return TweenRealtime(seconds, ease, [from, to, apply = std::move(apply)](float t) mutable { apply(InterpolateTweenValue(from, to, t)); });
    }
} // namespace Engine
