#pragma once

#include "Engine/Graphics/Water/WaterfallShape.h"
#include "Engine/Render/WaterfallItem.h"
#include "Engine/Scene/Component.h"
#include "Engine/Scene/IRenderable.h"
#include "Engine/Scene/Reflection/TypeBuilderFwd.h"

namespace Engine {
    /// @brief 滝 1 本（9 の段の 9e2w の c⑤。問 c5-1〜c5-4 の A）。落ち口の線・落ちる向き・滝つぼの水面の高さ・量を持ち、WaterPass が落ちる水の幕を描いて
    ///        滝つぼの水面に泡を足し、WaterfallParticlePass がしぶきと霧の粒を生む。二股の滝なら、筋ごとに 1 つずつ置く。
    /// @note  値はワールドに置く（WaterSurface と同じく、GameObject の Transform は使わない）。量はゲームが毎フレームか間をあけて渡してよい（0 で消える）。
    ///        欄は全部保存する（落ち口の線・向き・滝つぼの高さ・量・見た目）。川の線から置くときは MakeWaterfallsFromRivers で置き方を作り、SetDesc に渡す。
    class Waterfall final : public Component, public IRenderable {
    public:
        Waterfall();
        ~Waterfall() override;

        /// @brief 欄の表（インスペクター、コードとしてコピー、保存に使う）。
        static void Describe(TypeBuilder<Waterfall>& t);

        /// @brief 置き方をまとめて置く（値の決まりは WaterfallDesc。有限でない値はアサートで止め、置かない。量は 0〜1 に収める）。
        void SetDesc(const WaterfallDesc& desc);
        [[nodiscard]] const WaterfallDesc& GetDesc() const { return m_desc; }

        void SetLipStart(const Vector3& position);
        [[nodiscard]] const Vector3& GetLipStart() const { return m_desc.m_lipStart; }
        void SetLipEnd(const Vector3& position);
        [[nodiscard]] const Vector3& GetLipEnd() const { return m_desc.m_lipEnd; }
        /// @brief 落ちる向き（水平に直して使う。0 なら、線の始まり → 終わりを右としたときの前）。
        void SetDirection(const Vector3& direction);
        [[nodiscard]] const Vector3& GetDirection() const { return m_desc.m_direction; }
        void SetPoolHeight(float height);
        [[nodiscard]] float GetPoolHeight() const { return m_desc.m_poolHeight; }
        /// @brief 量（0〜1。範囲の外は収める。NaN はアサートで止め、置かない）。
        void SetAmount(float amount);
        [[nodiscard]] float GetAmount() const { return m_desc.m_amount; }

        /// @brief 見た目（色は見た目の色、各成分 0〜1。倍率と強さは 0〜kMaxStrength、筋の大きさは 0.1〜kMaxStrength、覆いの濃さは 0〜1。範囲の外はアサートで止め、置かない）。
        void SetLook(const WaterfallLook& look);
        [[nodiscard]] const WaterfallLook& GetLook() const { return m_look; }
        void SetColor(const Vector3& color);
        [[nodiscard]] const Vector3& GetColor() const { return m_look.m_color; }
        void SetStreakScale(float scale);
        [[nodiscard]] float GetStreakScale() const { return m_look.m_streakScale; }
        void SetFoamStrength(float strength);
        [[nodiscard]] float GetFoamStrength() const { return m_look.m_foamStrength; }
        void SetSprayStrength(float strength);
        [[nodiscard]] float GetSprayStrength() const { return m_look.m_sprayStrength; }
        void SetMistStrength(float strength);
        [[nodiscard]] float GetMistStrength() const { return m_look.m_mistStrength; }
        /// @brief 幕の覆いの濃さ（0〜1。1 で今の見た目。下げると幕の穴が増えて薄くなり、後ろが透けて筋が残る）。
        void SetDensity(float density);
        [[nodiscard]] float GetDensity() const { return m_look.m_density; }

        /// @brief 今の値の形（落差が足りないなど、形にならなければ std::nullopt）。
        [[nodiscard]] std::optional<WaterfallShape> ComputeShape() const { return TryComputeWaterfallShape(m_desc); }

        /// @brief 倍率と強さの上限。
        static constexpr float kMaxStrength = 4.0f;

        void Update(float deltaTime) override;
        /// @brief 形になり、量が 0 より大きいときだけ積む。
        void Submit(RenderQueue& queue) const override;

#if ENGINE_DEBUG_TOOLS
        /// @brief 落ち口の線と、幕の両端と真ん中の道を描く（薄い水色）。
        void OnDebugDraw(DebugDraw& draw) const override;
#endif

    private:
        WaterfallDesc m_desc;
        WaterfallLook m_look;
        float m_time = 0.0f;
    };
} // namespace Engine
