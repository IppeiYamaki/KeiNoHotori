#include "Engine/Scene/Components/ScreenFade.h"

#include <algorithm>
#include <cmath>

#include "Engine/Scene/Components/UiImage.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Tween.h"
#include "Engine/Utility/Math/Ease.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector4.h"

#include "Engine/Scene/Reflection/ComponentRegistration.h"

namespace Engine {
    void ScreenFade::StartFadeOut(float seconds) { StartFade(1.0f, seconds); }

    void ScreenFade::StartFadeIn(float seconds) { StartFade(0.0f, seconds); }

    void ScreenFade::SetOpaque() {
        StopCoroutine(m_fadeCoroutine);
        m_fadeCoroutine = CoroutineHandle();
        m_isFading = false;
        m_alpha = 1.0f;
        ApplyAlpha();
    }

    void ScreenFade::OnAwake() {
        // 同じ GameObject の UiImage を使う（無いか、取り除く予約が済んだ物しか無ければ足す。テクスチャは外すので、白 × 色 = 黒で描く）。
        // ポインタは持たない（Game が UiImage を取り除けるので、使うたびに引く。ENG-OBJ-002、CPP-OWN-003）
        GameObject& gameObject = GetGameObject();
        UiImage* found = gameObject.FindComponent<UiImage>();
        UiImage& image = found != nullptr && !found->IsPendingDestroy() ? *found : gameObject.AddComponent<UiImage>();
        // 全画面（アンカー 0〜1、大きさの差 0、回転 0。先にある UiImage の回転・テクスチャ・UV も戻す）。ほかの UI の上（層 255、層の中のいちばん後）
        image.SetAnchors(Vector2(0.0f, 0.0f), Vector2(1.0f, 1.0f));
        image.SetSizeDelta(Vector2(0.0f, 0.0f));
        image.SetAnchoredPosition(Vector2(0.0f, 0.0f));
        image.SetRotation(0.0f);
        image.SetTexture(nullptr);
        image.SetUvRect(Vector4(0.0f, 0.0f, 1.0f, 1.0f));
        image.SetLayer(kLayer);
        image.SetOrderInLayer(kOrderInLayer);
        // UiImage::SetColor は 0〜1 の外をアサートするので、A を収めてから渡す
        image.SetColor(Vector4(0.0f, 0.0f, 0.0f, std::clamp(m_alpha, 0.0f, 1.0f)));
    }

    void ScreenFade::ApplyAlpha() {
        UiImage* image = GetGameObject().FindComponent<UiImage>();
        if (image == nullptr || image->IsPendingDestroy()) {
            return; // Game が取り除いた（取り除く予約が済んだ）。A は動き続けるが、何も描かない
        }
        // UiImage::SetColor は 0〜1 の外をアサートするので、A を収めてから渡す（補間の丸めの誤差でも外に出さない）
        image->SetColor(Vector4(0.0f, 0.0f, 0.0f, std::clamp(m_alpha, 0.0f, 1.0f)));
    }

    void ScreenFade::StartFade(float target, float seconds) {
        // 0 秒以下と、有限でない秒は、すぐに（動いていた物は止める）
        if (!(std::isfinite(seconds) && seconds > 0.0f)) {
            StopCoroutine(m_fadeCoroutine);
            m_fadeCoroutine = CoroutineHandle();
            m_isFading = false;
            m_alpha = target;
            ApplyAlpha();
            return;
        }
        // 前の動きを止めてから、今の A から動かす（自分のコルーチン。時間の倍率を掛けない。待つ側は IsFading を WaitUntil で見る）
        m_isFading = true;
        RestartCoroutine(m_fadeCoroutine, RunFade(m_alpha, target, seconds));
    }

    Coroutine ScreenFade::RunFade(float from, float to, float seconds) {
        // apply が this で書くのは自分のメンバだけ（UiImage は ApplyAlpha が毎回引く。README の節「Tween」）
        co_await TweenValueRealtime(from, to, seconds, Ease::Linear, [this](float alpha) {
            m_alpha = alpha;
            ApplyAlpha();
        });
        m_isFading = false;
    }

    // 欄は無い（黒の A は動きの途中の値。名前から足せるように登録だけする。エンジン化の E1）
    ENGINE_REGISTER_COMPONENT(ScreenFade, "UI");
} // namespace Engine
