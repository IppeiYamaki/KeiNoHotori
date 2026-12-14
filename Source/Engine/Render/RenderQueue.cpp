#include "Engine/Render/RenderQueue.h"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <initializer_list>

#include "Engine/Graphics/Animation/ModelSkeleton.h"
#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/MorphOffsetStream.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Utility/Assert.h"

namespace Engine {
    namespace {
        constexpr std::uint32_t kOpaqueSortMaterialMask = 0xFFFFFFu; ///< 不透明のキーに入れる Material の番号のビット（下位 24 ビット）
        constexpr std::uint32_t kOpaqueSortMeshMask = 0xFFFu;        ///< 不透明のキーに入れる Mesh の番号のビット（下位 12 ビット）
        constexpr std::uint32_t kOpaqueSortMaxSubMesh = 15;          ///< 不透明のキーに入れるサブメッシュの番号の上限（4 ビット。後の番号は 15 と同じ値）

        /// @brief 不透明の要求の並べ替えのキー。上位から 層（8 ビット）→ マテリアル（24 ビット）→ Mesh（12 ビット）→ サブメッシュ（4 ビット）→ 層の中の順（16 ビット）。
        /// @note  同じ Material の中で同じ Mesh のサブメッシュの要求を並べ、RenderItemDrawer と ShadowPass が 1 回の描画にまとめられるようにする（自動のインスタンス化。
        ///        DOD-2a の ②。物の表の番号は並べた順に振るので、並んだ要求の番号は続く）。番号は Material と Mesh の作った順の番号の下位のビットだけを使う
        ///        （上のビットだけが違う物は、同じキーの値で積んだ順に混ざり、まとめが減るだけ）。
        [[nodiscard]] std::uint64_t MakeOpaqueSortKey(const RenderItem& item) {
            const std::uint64_t layer = static_cast<std::uint64_t>(item.m_layer);
            const std::uint64_t material = item.m_material != nullptr ? item.m_material->GetId() & kOpaqueSortMaterialMask : 0;
            const std::uint64_t mesh = item.m_mesh != nullptr ? item.m_mesh->GetId() & kOpaqueSortMeshMask : 0;
            const std::uint64_t subMesh = std::min(item.m_subMeshIndex, kOpaqueSortMaxSubMesh);
            return (layer << 56) | (material << 32) | (mesh << 20) | (subMesh << 16) | item.m_orderInLayer;
        }

        /// @brief 遠い順に並べるキー（透明の列と粒の列）。上位から 層（8 ビット）→ 距離（32 ビット。遠いほど小さい）→ 層の中の順（16 ビット）。
        /// @param position       距離を測る要求の位置（透明の要求は物の原点（ワールド行列の位置）、粒の要求は ParticleItem::m_origin）
        /// @param cameraPosition 距離を測るカメラの位置
        [[nodiscard]] std::uint64_t MakeBackToFrontSortKey(RenderLayer layer, std::uint16_t orderInLayer, const Vector3& position, const Vector3& cameraPosition) {
            // 長さの 2 乗はいつも 0 以上で、正の float のビットは、大きさの順に並ぶ。ビットを反転すると、遠いほど小さくなる
            const float distanceSquared = (position - cameraPosition).LengthSquared();
            const std::uint64_t distance = static_cast<std::uint32_t>(~std::bit_cast<std::uint32_t>(distanceSquared));
            return (static_cast<std::uint64_t>(layer) << 56) | (distance << 16) | orderInLayer;
        }

        /// @brief 透明の要求の並べ替えのキー（物の原点（ワールド行列の位置）までの距離で、遠い順）。
        [[nodiscard]] std::uint64_t MakeTransparentSortKey(const RenderItem& item, const Vector3& cameraPosition) {
            return MakeBackToFrontSortKey(item.m_layer, item.m_orderInLayer, item.m_world.TransformPoint(Vector3::Zero()), cameraPosition);
        }

        /// @brief キーの小さい順に並べる（同じキーは積んだ順のまま）。
        template <typename Item>
        void SortByKey(std::vector<Item>& items) {
            std::stable_sort(items.begin(), items.end(), [](const Item& lhs, const Item& rhs) { return lhs.m_sortKey < rhs.m_sortKey; });
        }
    } // namespace

    void RenderQueue::Submit(const RenderItem& item) {
        ENGINE_ASSERT(item.m_mesh != nullptr && item.m_material != nullptr, "RenderItem needs a mesh and a material.");
        ENGINE_ASSERT(item.m_subMeshIndex < item.m_mesh->GetSubMeshes().size(), "RenderItem sub-mesh index is out of range.");
        // スキンの行は、Mesh の骨の表の番号で読まれるので、骨の無い Mesh と、骨の数に合わない行は積ませない
        ENGINE_ASSERT(item.m_skinRows.empty() ||
                (item.m_mesh->FindSkeleton() != nullptr && item.m_skinRows.size() == item.m_mesh->FindSkeleton()->GetBones().size() * kSkinRowsPerBone),
            "RenderItem skin rows need a mesh with a skeleton and 3 rows per bone.");
        // 頂点モーフの差分は、スキンの版のシェーダーだけが Mesh の頂点の番号で読むので、スキンしない要求と、頂点の数の合わない差分は積ませない
        ENGINE_ASSERT(item.m_morphOffsets == nullptr || (!item.m_skinRows.empty() && item.m_morphOffsets->GetVertexCount() == item.m_mesh->GetVertexCount()),
            "RenderItem morph offsets need skin rows and one offset per vertex of the mesh.");
        // 基本色のアルファが 0 以下の Material は、どのモードでも描かない（MMD の表情の材質など）
        if (item.m_material->IsFullyTransparent()) {
            return;
        }
        // 毎フレーム決めるので、A が動く Material（材質のモーフ、フェード）も、そのフレームのうちに正しい列に入る
        if (item.m_material->ShouldBlend()) {
            m_transparentItems.push_back(item);
            return;
        }
        RenderItem& added = m_opaqueItems.emplace_back(item);
        added.m_sortKey = MakeOpaqueSortKey(added);
    }

    void RenderQueue::SubmitParticles(const ParticleItem& item) {
        // 粒の無い要求は、描くものが無いので積まない（パスが状態を置かずに戻れるように）
        if (item.m_particles.empty()) {
            return;
        }
        m_particleItems.push_back(item);
    }

    void RenderQueue::SubmitSprite(const SpriteItem& item) {
        // A が 0 以下の四角は見えないので積まない（NaN も、比べが false になるので積まない。パスが状態を置かずに戻れるように）。
        // 字は、縁取り（色の A が 0 より大きく、縁が 0.5 未満）が効けば、字の A が 0 でも積む（縁取りだけの字）
        const bool hasFill = item.m_color.w > 0.0f;
        const bool hasOutline = item.m_shading == SpriteShading::DistanceFieldText && item.m_outlineColor.w > 0.0f && item.m_outlineEdge < 0.5f;
        if (!hasFill && !hasOutline) {
            return;
        }
        m_spriteItems.push_back(item);
    }

    void RenderQueue::SubmitWorldText(const WorldTextItem& item, std::span<const WorldTextGlyph> glyphs) {
        if (glyphs.empty()) {
            return;
        }
        WorldTextItem stored = item;
        stored.m_firstGlyph = static_cast<std::uint32_t>(m_worldTextGlyphs.size());
        stored.m_glyphCount = static_cast<std::uint32_t>(glyphs.size());
        m_worldTextGlyphs.insert(m_worldTextGlyphs.end(), glyphs.begin(), glyphs.end());
        m_worldTextItems.push_back(stored);
    }

    void RenderQueue::SubmitVegetation(const VegetationItem& item) {
        ENGINE_ASSERT(item.m_material != nullptr && item.m_instances != nullptr && item.m_visibleInstances != nullptr && item.m_drawArguments != nullptr,
            "VegetationItem needs a material and the three GPU buffers.");
        ENGINE_ASSERT(item.m_variantCount >= 1 && item.m_lodCount >= 1 && item.m_lodCount <= kVegetationMaxLodCount && item.m_variantCount * item.m_lodCount <= kVegetationMaxGroupCount &&
                item.m_groupMeshes.size() == static_cast<std::size_t>(item.m_variantCount) * item.m_lodCount,
            "VegetationItem needs one mesh slot per group (variant x LOD) and at most kVegetationMaxGroupCount groups.");
        ENGINE_ASSERT(item.m_instanceCount <= item.m_instanceCapacity, "VegetationItem instance count exceeds the capacity of the visible list.");
        // 1 本も無い型と、基本色のアルファが 0 以下の Material の型は、描く物が無いので積まない（パスが計算を流さずに済むように）
        if (item.m_instanceCount == 0 || item.m_material->IsFullyTransparent()) {
            return;
        }
        m_vegetationItems.push_back(item);
    }

    void RenderQueue::Sort(const Vector3& cameraPosition) {
        SortByKey(m_opaqueItems);
        // 透明のキーは、カメラの位置が分かるここで作る。1 つの物のサブメッシュは、同じワールド行列で続けて積まれるので、
        // 同じキーになり、stable_sort で積んだ順（サブメッシュの番号の順。MMD の材質の順）のまま並ぶ
        for (RenderItem& item : m_transparentItems) {
            item.m_sortKey = MakeTransparentSortKey(item, cameraPosition);
        }
        SortByKey(m_transparentItems);
        // 粒の要求も、出す物の位置で遠い順に並べる（アルファの粒が、奥の出す物の粒の上に混ざるように）
        for (ParticleItem& item : m_particleItems) {
            item.m_sortKey = MakeBackToFrontSortKey(item.m_layer, item.m_orderInLayer, item.m_origin, cameraPosition);
        }
        SortByKey(m_particleItems);
        // 画面の 2D の四角は、層 → 層の中の順 → UI の親の数（9e4b。同じ層と順なら親の後に子）で並べる（画面に重ねる物なので、カメラからの距離は使わない）。
        // 同じキーは積んだ順（Scene が描画の Component を登録した順）のまま。親の数が 0 の物（入れ子の無い UI）の順は、前の (層 << 16) | 順 と同じ
        for (SpriteItem& item : m_spriteItems) {
            item.m_sortKey = (static_cast<std::uint64_t>(item.m_layer) << 24) | (static_cast<std::uint64_t>(item.m_orderInLayer) << 8) | item.m_hierarchyDepth;
        }
        SortByKey(m_spriteItems);
    }

    std::uint32_t RenderQueue::AssignObjectIndices() {
        std::uint32_t index = 0;
        for (std::vector<RenderItem>* const items : { &m_opaqueItems, &m_transparentItems }) {
            for (RenderItem& item : *items) {
                item.m_objectIndex = index++;
            }
        }
        // 草木の要求（型ごとに 1 つ。物の行列と影を受ける印は、ふつうの要求と同じ表から読む。9e2n）は、その後ろに続ける
        for (VegetationItem& item : m_vegetationItems) {
            item.m_objectIndex = index++;
        }
        return index;
    }
} // namespace Engine
