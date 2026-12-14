#include "Engine/Scene/Components/UiImage.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "Engine/Graphics/Texture.h"
#include "Engine/Render/RenderQueue.h"
#include "Engine/Render/SpriteItem.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/ViewportInfo.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Utility/Assert.h"

#include "Engine/Scene/Reflection/ComponentRegistration.h"

#if ENGINE_DEBUG_TOOLS
#include <format>
#include <string>

#include "Engine/Scene/DebugCode.h"
#include "Engine/Scene/IDebugGui.h"
#include "Engine/Utility/DebugLanguage.h"
#endif

namespace {
    /// @brief インスペクターのドラッグの速さ（UV とアンカーとピボットは割合、位置と大きさは基準の解像度の画素。置き方の速さは UiText と同じ）。
    constexpr float kUvDragSpeed = 0.005f;
    constexpr float kAnchorDragSpeed = 0.005f;
    constexpr float kPivotDragSpeed = 0.005f;
    constexpr float kPositionDragSpeed = 1.0f;
    constexpr float kSizeDragSpeed = 1.0f;
    /// 9 スライスの欄（枠の幅はテクスチャの画素、倍率は割合）
    constexpr float kNineSliceDragSpeed = 0.25f;
    constexpr float kMaxNineSliceField = 4096.0f;
    constexpr float kBorderScaleDragSpeed = 0.01f;
    constexpr float kMinBorderScaleField = 0.01f;
    constexpr float kMaxBorderScaleField = 16.0f;
    /// グループの透明度の欄（9e4b の入れ子）
    constexpr float kGroupAlphaDragSpeed = 0.01f;
} // namespace

namespace Engine {
    namespace {
        /// @brief 有限で、0〜1 に入るか。
        [[nodiscard]] bool IsFiniteInUnitRange(float value) { return std::isfinite(value) && value >= 0.0f && value <= 1.0f; }

        /// @brief 使える組のときだけ 9 スライスを入れる（欄の表の 1 つずつの欄から入れる。SetNineSlice は使えない組でアサートする）。
        void TrySetNineSlice(UiImage& image, const UiNineSlice& slice) {
            if (IsValidUiNineSlice(slice)) {
                image.SetNineSlice(slice);
            }
        }
    } // namespace

    UiImage::UiImage() = default;

    UiImage::~UiImage() = default;

    void UiImage::SetTexture(std::shared_ptr<Texture> texture) { m_texture = std::move(texture); }

    void UiImage::SetColor(const Vector4& color) {
        const bool isUsable = IsFiniteInUnitRange(color.x) && IsFiniteInUnitRange(color.y) && IsFiniteInUnitRange(color.z) && IsFiniteInUnitRange(color.w);
        ENGINE_ASSERT(isUsable, "A UI image color must be finite and between 0 and 1.");
        if (!isUsable) {
            return;
        }
        m_color = color;
    }

    void UiImage::SetUvRect(const Vector4& uvRect) {
        const bool isUsable = std::isfinite(uvRect.x) && std::isfinite(uvRect.y) && std::isfinite(uvRect.z) && std::isfinite(uvRect.w);
        ENGINE_ASSERT(isUsable, "A UI image UV rect must be finite.");
        if (!isUsable) {
            return;
        }
        m_uvRect = uvRect;
    }

    void UiImage::SetLayout(const UiRectLayout& layout) {
        const bool isUsable = IsValidUiRectLayout(layout);
        ENGINE_ASSERT(isUsable, "A UI image layout needs anchors within [0, 1] with min <= max and finite values.");
        if (!isUsable) {
            return;
        }
        m_layout = layout;
    }

    void UiImage::SetAnchors(const Vector2& anchorMin, const Vector2& anchorMax) {
        UiRectLayout layout = m_layout;
        layout.m_anchorMin = anchorMin;
        layout.m_anchorMax = anchorMax;
        SetLayout(layout);
    }

    void UiImage::SetPivot(const Vector2& pivot) {
        UiRectLayout layout = m_layout;
        layout.m_pivot = pivot;
        SetLayout(layout);
    }

    void UiImage::SetAnchoredPosition(const Vector2& anchoredPosition) {
        UiRectLayout layout = m_layout;
        layout.m_anchoredPosition = anchoredPosition;
        SetLayout(layout);
    }

    void UiImage::SetSizeDelta(const Vector2& sizeDelta) {
        UiRectLayout layout = m_layout;
        layout.m_sizeDelta = sizeDelta;
        SetLayout(layout);
    }

    void UiImage::SetRotation(float radians) {
        UiRectLayout layout = m_layout;
        layout.m_rotation = radians;
        SetLayout(layout);
    }

    void UiImage::SetGroupAlpha(float alpha) {
        const bool isUsable = IsFiniteInUnitRange(alpha);
        ENGINE_ASSERT(isUsable, "A UI image group alpha must be finite and between 0 and 1.");
        if (!isUsable) {
            return;
        }
        m_groupAlpha = alpha;
    }

    void UiImage::SetNineSlice(const UiNineSlice& slice) {
        const bool isUsable = IsValidUiNineSlice(slice);
        ENGINE_ASSERT(isUsable, "A UI image nine slice needs finite borders of 0 or more and a finite border scale greater than 0.");
        if (!isUsable) {
            return;
        }
        m_nineSlice = slice;
    }

    void UiImage::SetNativeSize() {
        if (m_texture == nullptr) {
            return;
        }
        UiRectLayout layout = m_layout;
        // 伸びるアンカーのままだと、大きさの差に絵の大きさを入れても絵の大きさにならないので、アンカーを点にする
        layout.m_anchorMax = layout.m_anchorMin;
        layout.m_sizeDelta = Vector2(static_cast<float>(m_texture->GetWidth()) * std::abs(m_uvRect.z), static_cast<float>(m_texture->GetHeight()) * std::abs(m_uvRect.w));
        SetLayout(layout);
    }

    bool UiImage::IsScreenPointInside(const Vector2& screenPoint) const {
        // 描くのは動いている物だけなので、止めた物は当たらない（IsReadyToUpdate は Scene だけが呼べるので、公開の口を使う）
        if (!IsActiveAndEnabled()) {
            return false;
        }
        // 描くのと同じ角（UI の親をたどった四角）で見る（入れ子でも、描いた所に当たる）
        UiResolvedFrame frame;
        if (!TryResolveFrame(frame)) {
            return false;
        }
        // マウスの位置は画素の番号なので、ラスタライザーと同じく画素の真ん中で見る（倍率 1 の整数の四角では、当たる画素と描く画素が同じになる）
        return IsPointInsideUiQuad(frame.m_frame.m_corners, screenPoint + Vector2(0.5f, 0.5f));
    }

    void UiImage::Submit(RenderQueue& queue) const {
        // A が 0 以下の四角は見えないので積まない（NaN はセッターが置かないが、比べの形で断る）
        if (!(m_color.w > 0.0f)) {
            return;
        }
        UiResolvedFrame frame;
        if (!TryResolveFrame(frame)) {
            return;
        }
        // グループの透明度（自分と UI の親の全部）を A に掛ける。0 になれば積まない
        const float alpha = m_color.w * frame.m_groupAlpha;
        if (!(alpha > 0.0f)) {
            return;
        }
        SpriteItem item;
        item.m_corners = frame.m_frame.m_corners;
        // UV の四角（左上の角と幅・高さ）を、左上の角と右下の角にする（幅か高さが負なら、右下の角が左上より手前になり、裏返して読む）
        item.m_uvRect = Vector4(m_uvRect.x, m_uvRect.y, m_uvRect.x + m_uvRect.z, m_uvRect.y + m_uvRect.w);
        item.m_color = Vector4(m_color.x, m_color.y, m_color.z, alpha);
        item.m_texture = m_texture.get();
        item.m_layer = m_layer;
        item.m_orderInLayer = m_orderInLayer;
        item.m_hierarchyDepth = static_cast<std::uint8_t>(frame.m_depth < 255 ? frame.m_depth : 255);
        // 9 スライス（9e4b）: テクスチャの大きさがあれば、最大 9 枚に分けて積む（角と UV だけが違う。同じテクスチャの続きなので、SpritePass は 1 回で描く）
        if (IsUiNineSliceEnabled(m_nineSlice) && m_texture != nullptr && m_texture->GetWidth() > 0 && m_texture->GetHeight() > 0) {
            std::array<UiNineSlicePiece, 9> pieces;
            const std::size_t count = BuildUiNineSlicePieces(frame.m_frame, m_uvRect,
                Vector2(static_cast<float>(m_texture->GetWidth()), static_cast<float>(m_texture->GetHeight())), m_nineSlice, pieces);
            for (std::size_t index = 0; index < count; ++index) {
                item.m_corners = pieces[index].m_corners;
                item.m_uvRect = pieces[index].m_uvRect;
                queue.SubmitSprite(item);
            }
            return;
        }
        queue.SubmitSprite(item);
    }

    bool UiImage::TryResolveFrame(UiResolvedFrame& outFrame) const {
        return TryResolveUiFrame(GetGameObject(), m_layout, m_groupAlpha, GetServices().GetViewport(), GetScene().GetUiCanvasSettings(), outFrame);
    }

    void UiImage::Describe(TypeBuilder<UiImage>& t) {
        // テクスチャ（資産の欄。無しは白。エンジン化の E2 ②）
        ENGINE_PROPERTY(t, "texture", GetTexture, SetTexture).Label("テクスチャ", "Texture");
        // 色は RGBA の各成分を 0〜1 に収める（セッターの範囲と同じ。A も同じ欄で直す。A が 0 なら描かない。欄で上げれば戻る）
        ENGINE_PROPERTY(t, "color", GetColor, SetColor).Label("色", "Color").Color().Range(0.0, 1.0);
        // UV の四角は 1 つの欄（x, y が絵の左上の角、z, w が幅と高さ）。セッターが 1 つなので、コードとしてコピーも SetUvRect の 1 行にする
        ENGINE_PROPERTY(t, "uvRect", GetUvRect, SetUvRect).Label("UV の四角", "UV rect").Speed(kUvDragSpeed);
        // 9 スライス（9e4b）: 枠の幅（テクスチャの画素。左・上・右・下）、枠の倍率、真ん中を描くか。セッターは構造体 1 つなので、欄ごとに今の値の 1 つを
        // 替えて入れ（使えない組なら入れない）、コードとしてコピーは SetNineSlice の 1 行にする（コードの形の {} は欄の名前に使うので、構造体はかっこで作る）
        constexpr const char* kNineSliceCode =
            "SetNineSlice(Engine::UiNineSlice({nineSliceLeft}, {nineSliceTop}, {nineSliceRight}, {nineSliceBottom}, {nineSliceBorderScale}, {nineSliceDrawCenter}))";
        t.Property("nineSliceLeft", [](const UiImage& image) { return image.GetNineSlice().m_left; },
             [](UiImage& image, float value) {
                 UiNineSlice slice = image.GetNineSlice();
                 slice.m_left = value;
                 TrySetNineSlice(image, slice);
             })
            .Label("9 スライスの左", "Nine slice left")
            .Speed(kNineSliceDragSpeed)
            .DragRange(0.0, kMaxNineSliceField)
            .Min(0.0)
            .Code(kNineSliceCode);
        t.Property("nineSliceTop", [](const UiImage& image) { return image.GetNineSlice().m_top; },
             [](UiImage& image, float value) {
                 UiNineSlice slice = image.GetNineSlice();
                 slice.m_top = value;
                 TrySetNineSlice(image, slice);
             })
            .Label("9 スライスの上", "Nine slice top")
            .Speed(kNineSliceDragSpeed)
            .DragRange(0.0, kMaxNineSliceField)
            .Min(0.0)
            .Code(kNineSliceCode);
        t.Property("nineSliceRight", [](const UiImage& image) { return image.GetNineSlice().m_right; },
             [](UiImage& image, float value) {
                 UiNineSlice slice = image.GetNineSlice();
                 slice.m_right = value;
                 TrySetNineSlice(image, slice);
             })
            .Label("9 スライスの右", "Nine slice right")
            .Speed(kNineSliceDragSpeed)
            .DragRange(0.0, kMaxNineSliceField)
            .Min(0.0)
            .Code(kNineSliceCode);
        t.Property("nineSliceBottom", [](const UiImage& image) { return image.GetNineSlice().m_bottom; },
             [](UiImage& image, float value) {
                 UiNineSlice slice = image.GetNineSlice();
                 slice.m_bottom = value;
                 TrySetNineSlice(image, slice);
             })
            .Label("9 スライスの下", "Nine slice bottom")
            .Speed(kNineSliceDragSpeed)
            .DragRange(0.0, kMaxNineSliceField)
            .Min(0.0)
            .Code(kNineSliceCode);
        t.Property("nineSliceBorderScale", [](const UiImage& image) { return image.GetNineSlice().m_borderScale; },
             [](UiImage& image, float value) {
                 UiNineSlice slice = image.GetNineSlice();
                 slice.m_borderScale = value;
                 TrySetNineSlice(image, slice);
             })
            .Label("枠の倍率", "Border scale")
            .Tooltip("1 なら、テクスチャの 1 画素が基準の解像度の 1 画素", "1 maps one texture pixel to one reference-resolution pixel")
            .Speed(kBorderScaleDragSpeed)
            .DragRange(kMinBorderScaleField, kMaxBorderScaleField)
            .MinExclusive(0.0)
            .Code(kNineSliceCode);
        t.Property("nineSliceDrawCenter", [](const UiImage& image) { return image.GetNineSlice().m_shouldDrawCenter; },
             [](UiImage& image, bool value) {
                 UiNineSlice slice = image.GetNineSlice();
                 slice.m_shouldDrawCenter = value;
                 TrySetNineSlice(image, slice);
             })
            .Label("真ん中を描く", "Draw center")
            .Code(kNineSliceCode);
        // グループの透明度（9e4b の入れ子）: 自分と UI の子孫の色の A に掛ける
        ENGINE_PROPERTY(t, "groupAlpha", GetGroupAlpha, SetGroupAlpha)
            .Label("グループの透明度", "Group alpha")
            .Tooltip("自分と UI の子孫の色の A に掛ける", "Multiplies the alpha of this image and its UI descendants")
            .Speed(kGroupAlphaDragSpeed)
            .Range(0.0, 1.0);
        // 置き方（UiText と同じ 6 つの欄）。アンカーの最小と最大は 2 つ組のセッターに片方ずつ入れ、最小を最大より大きくしたら最大を、最大を最小より
        // 小さくしたら最小を一緒に動かす（読み込みの途中でも最小 ≤ 最大を崩さず、SetLayout のアサートに当たらないように）
        t.Property("anchorMin", &UiImage::GetAnchorMin,
             [](UiImage& image, const Vector2& anchorMin) {
                 const Vector2& anchorMax = image.GetAnchorMax();
                 image.SetAnchors(anchorMin, Vector2(std::max(anchorMax.x, anchorMin.x), std::max(anchorMax.y, anchorMin.y)));
             })
            .Label("アンカーの最小", "Anchor min")
            .Speed(kAnchorDragSpeed)
            .Range(0.0, 1.0)
            .Code("SetAnchors({anchorMin}, {anchorMax})");
        t.Property("anchorMax", &UiImage::GetAnchorMax,
             [](UiImage& image, const Vector2& anchorMax) {
                 const Vector2& anchorMin = image.GetAnchorMin();
                 image.SetAnchors(Vector2(std::min(anchorMin.x, anchorMax.x), std::min(anchorMin.y, anchorMax.y)), anchorMax);
             })
            .Label("アンカーの最大", "Anchor max")
            .Speed(kAnchorDragSpeed)
            .Range(0.0, 1.0)
            .Code("SetAnchors({anchorMin}, {anchorMax})");
        ENGINE_PROPERTY(t, "pivot", GetPivot, SetPivot).Label("ピボット", "Pivot").Speed(kPivotDragSpeed);
        ENGINE_PROPERTY(t, "anchoredPosition", GetAnchoredPosition, SetAnchoredPosition).Label("位置", "Position").Speed(kPositionDragSpeed);
        ENGINE_PROPERTY(t, "sizeDelta", GetSizeDelta, SetSizeDelta).Label("大きさ", "Size").Speed(kSizeDragSpeed);
        ENGINE_PROPERTY(t, "rotation", GetRotation, SetRotation).Label("回転", "Rotation").Angle();
        // 描画の層はどの数も並べの鍵として正しい（0 背景、100 既定、200 前景。ScreenFade は 255）ので、列挙の項目でなく 0〜255 の整数の欄にする
        t.Property("layer", [](const UiImage& c) { return static_cast<std::uint8_t>(c.GetLayer()); }, [](UiImage& c, std::uint8_t layer) { c.SetLayer(static_cast<RenderLayer>(layer)); })
            .Label("層", "Layer")
            .Tooltip("小さい層から描く（0 背景、100 既定、200 前景）", "Drawn from the smallest layer (0 background, 100 default, 200 foreground)")
            .Code("SetLayer(static_cast<Engine::RenderLayer>({layer}))");
        ENGINE_PROPERTY(t, "orderInLayer", GetOrderInLayer, SetOrderInLayer).Label("層の中の順", "Order in layer");
    }

#if ENGINE_DEBUG_TOOLS
    void UiImage::OnDebugGui(IDebugGui& gui) {
        // 値の欄は欄の表（Describe）が出す。ここはテクスチャ（資産。E2）と、親の四角（計算で決まる。9e4b）だけ。Texture はパスを持たないので、読めたかが
        // 分かるように画素の大きさだけを出す
        const DebugLanguage language = gui.GetLanguage();
        if (m_texture != nullptr) {
            const std::string text = language == DebugLanguage::Japanese ? std::format("テクスチャ: {} × {}", m_texture->GetWidth(), m_texture->GetHeight())
                                                                         : std::format("Texture: {} x {}", m_texture->GetWidth(), m_texture->GetHeight());
            gui.ShowText(text.c_str());
        }
        else {
            gui.ShowText(SelectDebugText(language, "テクスチャ: なし（白）", "Texture: none (white)"));
        }
        // 親の四角（9e4b の入れ子。UI の親の GameObject の名前か、画面）
        const GameObject* parent = FindUiParent(GetGameObject());
        const std::string parentText = parent != nullptr ? std::format("{}{}", SelectDebugText(language, "親の四角: ", "Parent rect: "), parent->GetName())
                                                         : std::string(SelectDebugText(language, "親の四角: 画面", "Parent rect: screen"));
        gui.ShowText(parentText.c_str());
    }

#endif

    ENGINE_REGISTER_COMPONENT(UiImage, "UI");
} // namespace Engine
