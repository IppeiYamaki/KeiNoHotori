#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include "Engine/Render/RenderItem.h"
#include "Engine/Scene/Component.h"
#include "Engine/Scene/Reflection/TypeBuilderFwd.h"
#include "Engine/Scene/IRenderable.h"

namespace Engine {
    class Material;
    class Mesh;

    /// @brief Mesh を、サブメッシュごとの Material で、GameObject の Transform の位置に描く。
    /// @note  Mesh と Material は shared_ptr で持つ（RenderItem がそのフレームの間だけ借用するため）。
    ///        Material はサブメッシュの番号ごとに持つ。番号の無いサブメッシュと nullptr の番号は 0 番の Material で描き、
    ///        0 番も無ければ描かない（SetMaterial で 1 つだけ付ければ、全部のサブメッシュをその Material で描く）。
    ///        同じ GameObject に、Mesh の骨の表が同じ Animator があれば、その骨の行でスキンして描き、さらに Animator::CanApplyMorphsTo が
    ///        true なら、Animator の頂点モーフの差分も描く（材質モーフは、Animator が GetMaterials の Material の setter で書く）。
    ///        同じ GameObject に動いている LodGroup があれば、その LodGroup が選んだ段の Mesh を、同じ番号の Material で描く（スキンして描く間は段を使わない。
    ///        DOD-2a の ③）。
    class MeshRenderer final : public Component, public IRenderable {
    public:
        MeshRenderer();

        /// @brief 欄の表（Mesh（エンジン化の E2 ②）、サブメッシュの番号の順の Material（エンジン化の E2 ③）、影を落とす・受ける、描画の層と層の中の順。エンジン化の E1）。
        static void Describe(TypeBuilder<MeshRenderer>& t);
        ~MeshRenderer() override;

        void SetMesh(std::shared_ptr<Mesh> mesh) { m_mesh = std::move(mesh); }

        /// @brief 描く Mesh（無ければ nullptr。CPP-VOC-015 の Find）。
        [[nodiscard]] const Mesh* FindMesh() const { return m_mesh.get(); }

        /// @brief Material を 1 つにする。サブメッシュが 2 つ以上でも、全部をこの Material で描く（nullptr で外す）。
        void SetMaterial(std::shared_ptr<Material> material);

        /// @brief サブメッシュごとの Material を、番号の順で設定する（LoadModel の m_materials を std::move で渡す）。
        /// @note  番号の無いサブメッシュと nullptr の番号は、0 番の Material で描く。
        void SetMaterials(std::vector<std::shared_ptr<Material>> materials) { m_materials = std::move(materials); }

        /// @brief サブメッシュの番号の順の Material（SetMaterial と SetMaterials で置いたもの。nullptr の番号もある）。
        /// @note  列の場所は SetMaterial と SetMaterials で変わる（覚えて持ち続けない）。Material の値は、ここから setter で直せる
        ///        （Animator の材質モーフもこれで書く）。
        [[nodiscard]] std::span<const std::shared_ptr<Material>> GetMaterials() const { return m_materials; }

        /// @brief 描画の層（不透明と透明のそれぞれの列の中で、小さい層から描く。透明の列は、どの層も不透明の列の後に描く）。
        void SetLayer(RenderLayer layer) { m_layer = layer; }
        [[nodiscard]] RenderLayer GetLayer() const { return m_layer; }

        /// @brief 同じ層の中の描く順（小さい順。透明の列では、カメラからの距離が同じときだけ効く）。
        void SetOrderInLayer(std::uint16_t orderInLayer) { m_orderInLayer = orderInLayer; }
        [[nodiscard]] std::uint16_t GetOrderInLayer() const { return m_orderInLayer; }

        /// @brief 影を落とすか（既定 true）。混ぜて描く Material（透明のパスで描くもの）のサブメッシュは、この印によらず落とさない。
        void SetShadowCastingEnabled(bool isEnabled) { m_isShadowCastingEnabled = isEnabled; }
        [[nodiscard]] bool IsShadowCastingEnabled() const { return m_isShadowCastingEnabled; }

        /// @brief 影を受けるか（既定 true。Lit と Toon の Material で効く）。
        void SetShadowReceivingEnabled(bool isEnabled) { m_isShadowReceivingEnabled = isEnabled; }
        [[nodiscard]] bool IsShadowReceivingEnabled() const { return m_isShadowReceivingEnabled; }

        /// @brief サブメッシュごとに、描画の要求を 1 つずつ積む（数が 0 のものと、描く Material が無いものは積まない）。
        ///        スキンして描くときは Animator の骨の行を貸し、Animator::CanApplyMorphsTo(Mesh) が true なら頂点モーフの差分も貸す。
        ///        スキンしない物は、同じ GameObject の動いている LodGroup が選んだ段の Mesh（LodGroup::FindDrawLevels。替わり目の帯の中は 2 つの段で、替わり目の値
        ///        RenderItem::m_lodFade と、割合の小さい方の印 m_isLodFadeSecondary を入れる。混ぜて描く材質は割合の大きい方の段だけ）を積み、「LOD の段」の色分けの番号を入れる
        ///        （描かない段なら何も積まない）。
        void Submit(RenderQueue& queue) const override;

    private:
#if ENGINE_DEBUG_TOOLS
        /// @brief Mesh の頂点と三角形の数（サブメッシュが 2 つ以上なら、その数も）と、スキンして描くか（Animator があるときだけ）と、Material ごとの知らせ
        ///        （共有していれば持ち主の数、描かないことか透明のパスで描くこと、輪郭線を描かないこと）をデバッグの窓に出す。Material の値の欄は、
        ///        欄の表の「materials」の下に Material の欄の表で出る（エンジン化の E2 ③）。
        void OnDebugGui(IDebugGui& gui) override;
#endif

        std::shared_ptr<Mesh> m_mesh;
        std::vector<std::shared_ptr<Material>> m_materials; ///< サブメッシュの番号の順
        RenderLayer m_layer = RenderLayer::Default;
        std::uint16_t m_orderInLayer = 0;
        bool m_isShadowCastingEnabled = true;
        bool m_isShadowReceivingEnabled = true;
        // 前のフレームのワールド行列の覚え（RenderItem::m_previousWorld。モーションベクトル。TAA の t1）。Submit は const で、描く物の値だけを覚えるので mutable
        mutable Matrix m_lastSubmittedWorld;        ///< 最後に積んだフレームのワールド行列
        mutable Matrix m_previousWorld;             ///< 最後に積んだフレームの「前のフレームのワールド行列」
        mutable std::uint64_t m_lastSubmitFrame = 0; ///< 最後に積んだフレームの番号（Time::GetFrameCount + 1。0 は積んだ事が無い）
    };
} // namespace Engine
