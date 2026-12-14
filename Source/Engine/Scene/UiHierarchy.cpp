#include "Engine/Scene/UiHierarchy.h"

#include "Engine/Scene/Components/UiImage.h"
#include "Engine/Scene/Components/UiText.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Scene/ViewportInfo.h"

namespace Engine {
    namespace {
        /// @brief UI の親の置き方とグループの透明度（UiImage を先に見る。同じ GameObject の UiImage と UiText は、UiImage が子の親の四角になる）。
        struct UiParentInfo {
            const GameObject* m_gameObject = nullptr;
            const UiRectLayout* m_layout = nullptr;
            float m_groupAlpha = 1.0f;
        };

        [[nodiscard]] UiParentInfo FindUiParentInfo(const GameObject& gameObject) {
            for (const Transform* transform = gameObject.GetTransform().FindParent(); transform != nullptr; transform = transform->FindParent()) {
                const GameObject& candidate = transform->GetGameObject();
                if (const UiImage* image = candidate.FindComponent<UiImage>(); image != nullptr && image->IsActiveAndEnabled()) {
                    return UiParentInfo{ &candidate, &image->GetLayout(), image->GetGroupAlpha() };
                }
                if (const UiText* text = candidate.FindComponent<UiText>(); text != nullptr && text->IsActiveAndEnabled()) {
                    return UiParentInfo{ &candidate, &text->GetLayout(), text->GetGroupAlpha() };
                }
            }
            return UiParentInfo{};
        }
    } // namespace

    const GameObject* FindUiParent(const GameObject& gameObject) { return FindUiParentInfo(gameObject).m_gameObject; }

    bool TryResolveUiFrame(const GameObject& gameObject, const UiRectLayout& layout, float groupAlpha, const ViewportInfo& viewport, const UiCanvasSettings& settings,
        UiResolvedFrame& outFrame) {
        const UiParentInfo parent = FindUiParentInfo(gameObject);
        if (parent.m_gameObject == nullptr) {
            // 画面が親（今までと同じ計算。入れ子の無い UI の絵は前とビットまで同じ）
            UiRectFrame frame;
            if (!TryBuildUiRectFrame(viewport.m_width, viewport.m_height, settings, layout, frame)) {
                return false;
            }
            outFrame.m_frame = frame;
            outFrame.m_depth = 0;
            outFrame.m_groupAlpha = groupAlpha;
            return true;
        }
        // 親の四角を、同じく親をたどって作る（深さの数だけたどる。UI の数（数百まで）なら困らない）
        UiResolvedFrame parentFrame;
        if (!TryResolveUiFrame(*parent.m_gameObject, *parent.m_layout, parent.m_groupAlpha, viewport, settings, parentFrame)) {
            return false;
        }
        UiRectFrame frame;
        if (!TryBuildUiRectFrameInParent(parentFrame.m_frame, layout, frame)) {
            return false;
        }
        outFrame.m_frame = frame;
        outFrame.m_depth = parentFrame.m_depth + 1;
        outFrame.m_groupAlpha = groupAlpha * parentFrame.m_groupAlpha;
        return true;
    }
} // namespace Engine
