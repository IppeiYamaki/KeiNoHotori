#include "Engine/Graphics/Animation/ModelMorphs.h"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <utility>

#include "Engine/Utility/Assert.h"

namespace Engine {
    namespace {
        /// @brief 種類が kind のモーフの要素の範囲を返す。
        /// @param morphs   モーフの表
        /// @param elements その種類の要素の列
        /// @param morph    モーフの番号（範囲の外はアサート）
        /// @param kind     要素の列の種類
        /// @return 範囲の外の番号と、違う種類のモーフでは空
        template <class TElement>
        [[nodiscard]] std::span<const TElement> GetMorphElements(std::span<const ModelMorph> morphs, std::span<const TElement> elements, std::uint32_t morph, ModelMorphKind kind) {
            ENGINE_ASSERT(morph < morphs.size(), "A morph index is out of range.");
            if (morph >= morphs.size() || morphs[morph].m_kind != kind) {
                return {};
            }
            const ModelMorph& entry = morphs[morph];
            return elements.subspan(entry.m_firstElement, entry.m_elementCount);
        }
    } // namespace

    ModelMorphs::ModelMorphs(std::vector<ModelMorph> morphs, std::vector<ModelVertexMorphOffset> vertexOffsets, std::vector<ModelMaterialMorphOffset> materialOffsets,
        std::vector<ModelGroupMorphChild> groupChildren, std::vector<std::uint32_t> expressionOrder, std::uint32_t vertexCount, std::uint32_t materialCount)
        : m_morphs(std::move(morphs))
        , m_vertexOffsets(std::move(vertexOffsets))
        , m_materialOffsets(std::move(materialOffsets))
        , m_groupChildren(std::move(groupChildren))
        , m_expressionOrder(std::move(expressionOrder))
        , m_vertexCount(vertexCount)
        , m_materialCount(materialCount) {
        ENGINE_ASSERT(!m_morphs.empty() && m_morphs.size() <= std::numeric_limits<std::uint32_t>::max(), "A morph table needs 1 to 2^32 - 1 morphs.");
        ENGINE_ASSERT(std::ranges::all_of(m_morphs,
                          [this](const ModelMorph& morph) {
                              // 64 ビットで足す（32 ビットどうしの和があふれないように）
                              const std::uint64_t end = static_cast<std::uint64_t>(morph.m_firstElement) + morph.m_elementCount;
                              switch (morph.m_kind) {
                              case ModelMorphKind::Vertex:
                                  return end <= m_vertexOffsets.size();
                              case ModelMorphKind::Material:
                                  return end <= m_materialOffsets.size();
                              case ModelMorphKind::Group:
                                  return end <= m_groupChildren.size();
                              default:
                                  return morph.m_elementCount == 0;
                              }
                          }),
            "A morph's element range is out of its element list.");
        ENGINE_ASSERT(std::ranges::all_of(m_vertexOffsets, [this](const ModelVertexMorphOffset& offset) { return offset.m_vertex < m_vertexCount; }),
            "A vertex morph names a vertex out of range.");
        ENGINE_ASSERT(std::ranges::all_of(m_materialOffsets,
                          [this](const ModelMaterialMorphOffset& offset) {
                              return offset.m_material >= -1 && static_cast<std::int64_t>(offset.m_material) < static_cast<std::int64_t>(m_materialCount);
                          }),
            "A material morph names a material out of range.");
        ENGINE_ASSERT(std::ranges::all_of(m_groupChildren,
                          [this](const ModelGroupMorphChild& child) {
                              // グループの子にグループが無いので、入れ子と輪ができない
                              return child.m_morph < m_morphs.size() && m_morphs[child.m_morph].m_kind != ModelMorphKind::Group;
                          }),
            "A group morph child is out of range or is a group morph.");
        ENGINE_ASSERT(std::ranges::all_of(m_expressionOrder, [this](std::uint32_t morph) { return morph < m_morphs.size(); }), "The expression order names a morph out of range.");

        // 表示枠から並びが取れなければ、当てる種類の全部を番号の順にする（表示枠は欄の並びにしか効かないため）
        if (m_expressionOrder.empty()) {
            for (std::size_t i = 0; i < m_morphs.size(); ++i) {
                if (IsSupportedMorphKind(m_morphs[i].m_kind)) {
                    m_expressionOrder.push_back(static_cast<std::uint32_t>(i));
                }
            }
        }
    }

    std::span<const ModelVertexMorphOffset> ModelMorphs::GetVertexOffsets(std::uint32_t morph) const {
        return GetMorphElements<ModelVertexMorphOffset>(m_morphs, m_vertexOffsets, morph, ModelMorphKind::Vertex);
    }

    std::span<const ModelMaterialMorphOffset> ModelMorphs::GetMaterialOffsets(std::uint32_t morph) const {
        return GetMorphElements<ModelMaterialMorphOffset>(m_morphs, m_materialOffsets, morph, ModelMorphKind::Material);
    }

    std::span<const ModelGroupMorphChild> ModelMorphs::GetGroupChildren(std::uint32_t morph) const {
        return GetMorphElements<ModelGroupMorphChild>(m_morphs, m_groupChildren, morph, ModelMorphKind::Group);
    }

    std::optional<std::uint32_t> ModelMorphs::TryGetMorphIndex(std::string_view name) const {
        for (std::size_t i = 0; i < m_morphs.size(); ++i) {
            if (m_morphs[i].m_name == name) {
                return static_cast<std::uint32_t>(i);
            }
        }
        // 名前に当たらなければ、別の名前（VRM 0.x の表情の名前など。空の名前は当てない。9m3）
        for (std::size_t i = 0; i < m_morphs.size(); ++i) {
            if (!name.empty() && m_morphs[i].m_alias == name) {
                return static_cast<std::uint32_t>(i);
            }
        }
        return std::nullopt;
    }
} // namespace Engine
