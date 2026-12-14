#pragma once

#include <array>
#include <cstdint>
#include <memory>

#include "Engine/Render/RenderItem.h"
#include "Engine/Scene/Component.h"
#include "Engine/Scene/IRenderable.h"
#include "Engine/Scene/Reflection/TypeBuilderFwd.h"
#include "Engine/Scene/UiHierarchy.h"
#include "Engine/Scene/UiLayout.h"
#include "Engine/Scene/UiNineSlice.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    class Texture;

    /// @brief 画面に重ねる 2D の四角（UI の画像）。テクスチャ（無ければ白）に色を掛けて、アンカーと基準の解像度で置き、
    ///        ポストエフェクトの後に描く（SpritePass。ブルーム、出口の色、ディザ、FXAA は掛からない。デバッグの線と ImGui の窓は UI の上に出る）。
    /// @note  置き方（UiRectLayout）は、y は上向き（画面の左下が (0, 0)）、単位は基準の解像度の画素
    ///        （Scene::SetUiCanvasSettings）。画面の大きさ（EngineServices::GetViewport。Debug は Game の窓の的。8c-1）が変わると、画面の端へのアンカーを保ったまま、同じ倍率で拡大する。
    ///        入れ子（9e4b）: Transform の親をたどって、最初に見つかった「動いている UiImage（無ければ UiText）を持つ GameObject」の四角を親にする
    ///        （UiHierarchy.h。見つからなければ画面が親）。アンカーは親の四角に対する割合で、親の回転と大きさが子に効く。間の UI を持たない GameObject は
    ///        素通りする（その Transform の位置は UI に効かない）。止めた親（GameObject の SetActive(false)）の子は描かれない。親の UI の部品だけを止める
    ///        （SetEnabled(false)）と、その GameObject は UI の親でなくなり、子はその上の UI の親（無ければ画面）に付く。親の四角が作れない（大きさ 0 など）と、
    ///        子孫も描かない。グループの透明度（SetGroupAlpha）は、自分と子孫の色の A に掛ける。
    ///        重なる四角は、層 → 層の中の順 → UI の親の数（同じなら親の後に子）→ Scene に登録した順（付けた順）で、後の物が上に描かれる。木の順（親、その子、
    ///        次の兄弟）ではないので、同じ層と順で重なる 2 つのパネルでは、前のパネルの子が後のパネルの上に出る。重なるパネルは、層の中の順を分ける。色の A が 0 以下なら描かない。
    ///        使えない値はアサートし、置かない。
    class UiImage final : public Component, public IRenderable {
    public:
        UiImage();
        ~UiImage() override;

        /// @brief 欄の表（色、UV の四角、9 スライスの 6 つ、グループの透明度、置き方の 6 つ、層と層の中の順。インスペクター、コードとしてコピー、保存に使う。エンジン化の E1）。
        static void Describe(TypeBuilder<UiImage>& t);

        /// @brief 描くテクスチャ（nullptr なら白で、色だけの四角になる。既定 nullptr）。
        void SetTexture(std::shared_ptr<Texture> texture);
        [[nodiscard]] const std::shared_ptr<Texture>& GetTexture() const { return m_texture; }

        /// @brief テクスチャに掛ける色（RGBA の各成分が有限で 0〜1。乗算済みでないアルファ。既定は白）。A が 0 以下なら描かない（当たりは残る）。
        void SetColor(const Vector4& color);
        [[nodiscard]] const Vector4& GetColor() const { return m_color; }

        /// @brief テクスチャのどこを描くか（x, y が絵の左上の角の UV、z, w が幅と高さ。各成分が有限。既定 (0, 0, 1, 1) で全部）。
        /// @note  UV は FW の決まり（テクスチャの左上が (0, 0)、v は下向き）で、置き方の y（上向き）とは逆。Unity の UV（左下が原点）とも v の向きが逆で、
        ///        Unity の (x, y, 幅, 高さ) は (x, 1 − y − 高さ, 幅, 高さ) になる。幅か高さが負なら、その向きに裏返して描く。
        void SetUvRect(const Vector4& uvRect);
        [[nodiscard]] const Vector4& GetUvRect() const { return m_uvRect; }

        /// @brief 置き方をまとめて置く（IsValidUiRectLayout が false の値は置かない）。
        void SetLayout(const UiRectLayout& layout);
        [[nodiscard]] const UiRectLayout& GetLayout() const { return m_layout; }

        /// @brief アンカーの最小と最大（各成分 0〜1 で、最小 ≤ 最大。既定はどちらも (0.5, 0.5) で画面の真ん中）。
        void SetAnchors(const Vector2& anchorMin, const Vector2& anchorMax);
        [[nodiscard]] const Vector2& GetAnchorMin() const { return m_layout.m_anchorMin; }
        [[nodiscard]] const Vector2& GetAnchorMax() const { return m_layout.m_anchorMax; }

        /// @brief ピボット（四角の大きさに対する割合。左下が (0, 0)。有限。既定 (0.5, 0.5)）。位置と回転の基準の点。
        void SetPivot(const Vector2& pivot);
        [[nodiscard]] const Vector2& GetPivot() const { return m_layout.m_pivot; }

        /// @brief アンカーからの位置（ピボットの位置を、アンカーの点からずらす量。基準の解像度の画素。有限。既定 (0, 0)）。
        void SetAnchoredPosition(const Vector2& anchoredPosition);
        [[nodiscard]] const Vector2& GetAnchoredPosition() const { return m_layout.m_anchoredPosition; }

        /// @brief 大きさの差（アンカーの四角の大きさに足す量。基準の解像度の画素。有限。既定 (100, 100)）。点のアンカーなら、四角の大きさそのもの。
        void SetSizeDelta(const Vector2& sizeDelta);
        [[nodiscard]] const Vector2& GetSizeDelta() const { return m_layout.m_sizeDelta; }

        /// @brief 回転（ラジアン。有限。ピボットの周りに左回りが正。既定 0）。
        void SetRotation(float radians);
        [[nodiscard]] float GetRotation() const { return m_layout.m_rotation; }

        /// @brief 描画の層（既定 Default）。層の小さい物から描く（後の物が上）。
        void SetLayer(RenderLayer layer) { m_layer = layer; }
        [[nodiscard]] RenderLayer GetLayer() const { return m_layer; }

        /// @brief 層の中の順（既定 0）。小さい物から描く（後の物が上）。同じなら、Scene に登録した順。
        void SetOrderInLayer(std::uint16_t orderInLayer) { m_orderInLayer = orderInLayer; }
        [[nodiscard]] std::uint16_t GetOrderInLayer() const { return m_orderInLayer; }

        /// @brief グループの透明度（有限で 0〜1。既定 1）。自分と子孫（UI の入れ子の子）の色の A に掛ける（パネルを薄くして消す演出を、子を 1 つずつ触らずに作る。9e4b）。
        void SetGroupAlpha(float alpha);
        [[nodiscard]] float GetGroupAlpha() const { return m_groupAlpha; }

        /// @brief 9 スライス（9e4b。UiNineSlice.h）。どれかの枠の幅が 0 より大きいと、UV の四角を枠の幅（テクスチャの画素）で 3 × 3 に分け、角は伸ばさず、
        ///        辺と真ん中を伸ばして描く（最大 9 枚の四角。同じテクスチャの続きなので、SpritePass は 1 回の描画にまとめる）。四角が枠より小さい軸は、
        ///        両側の枠を同じ割合で縮める。テクスチャが無いか、大きさが 0 なら、ふつうの四角で描く。既定は幅が全部 0（9 スライスでない）。
        ///        IsValidUiNineSlice が false の値はアサートし、置かない。当たり（IsScreenPointInside）は 9 スライスでも四角の全体。
        void SetNineSlice(const UiNineSlice& slice);
        [[nodiscard]] const UiNineSlice& GetNineSlice() const { return m_nineSlice; }

        /// @brief 四角の大きさを、テクスチャの画素の大きさ × UV の四角の大きさ（絶対値）にする（倍率 1 の画面で、絵が 1 対 1 の画素になる）。
        /// @note  伸びるアンカーでも結果の大きさが絵の大きさになるように、アンカーの最大を最小にそろえてから、大きさの差に入れる。
        ///        テクスチャが無ければ何もしない。
        void SetNativeSize();

        /// @brief 画面の画素の番号（Release はクライアント領域、Debug は Game の窓の絵（出力）の左上が原点。y は下。Input::GetMousePosition と同じ整数の位置）の、画素の真ん中が、描く四角の中か。
        /// @note  描くのと同じ計算（画面の大きさと Scene の UI の設定）で角を作り、ラスタライザーと同じく画素の真ん中（番号 + 0.5）で見る（倍率 1 の整数の
        ///        四角では、当たる画素と描く画素が同じで、隙間なく並べた四角の境目の画素は、描く側の 1 つだけに当たる）。止めた UiImage（IsActiveAndEnabled が false）は当たらない
        ///        （描く Scene::CollectRender が、動いている物だけを積むのに合わせる。付けたばかりで OnStart の前の 1 フレームは、描かれないが当たる）。
        ///        色の A は見ない（A が 0 の四角は描かないが当たるので、見えないクリックの所に使える）。重なる四角のどれが上か、
        ///        3D の物へのクリックを止めるかは、呼ぶ側が決める。
        [[nodiscard]] bool IsScreenPointInside(const Vector2& screenPoint) const;

        /// @brief 描画の要求（SpriteItem）を積む（9 スライスなら最大 9 枚）。色の A（グループの透明度を掛けた値）が 0 以下か、四角を作れない
        ///        （画面（EngineServices::GetViewport）が 0 の大きさ、大きさが 0 以下の軸、UI の親の四角が作れない）なら積まない。
        void Submit(RenderQueue& queue) const override;

    private:
        /// @brief 画面の大きさ（EngineServices::GetViewport。8c-1）と Scene の UI の設定で、UI の親をたどって四角を作る（TryResolveUiFrame。9e4b）。
        [[nodiscard]] bool TryResolveFrame(UiResolvedFrame& outFrame) const;

#if ENGINE_DEBUG_TOOLS
        /// @brief テクスチャの大きさと、親の四角（UI の親の名前か「画面」。9e4b の入れ子。出すだけ）を出す（テクスチャは資産の欄（E2）なので表に無い。値の欄は欄の表 Describe が出す。エンジン化の E1）。
        void OnDebugGui(IDebugGui& gui) override;
#endif

        std::shared_ptr<Texture> m_texture;
        Vector4 m_color = { 1.0f, 1.0f, 1.0f, 1.0f };
        Vector4 m_uvRect = { 0.0f, 0.0f, 1.0f, 1.0f }; ///< x, y が絵の左上の角の UV、z, w が幅と高さ
        UiRectLayout m_layout;
        RenderLayer m_layer = RenderLayer::Default;
        std::uint16_t m_orderInLayer = 0;
        float m_groupAlpha = 1.0f; ///< 自分と子孫の色の A に掛ける（9e4b）
        UiNineSlice m_nineSlice;   ///< 9 スライスの枠（9e4b。既定は幅 0 で、ふつうの四角）
    };
} // namespace Engine
