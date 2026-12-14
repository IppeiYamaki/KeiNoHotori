#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "Engine/Utility/Math/Frustum.h"

namespace Engine {
    class Shader;
    struct RenderItem;

    /// @brief 視点 1 つ分の、このフレームの視錐台のカリングの数（RenderSystem::GetFrustumCullingStats。Debug の表示と測り用。DOD-2a の ①）。
    struct FrustumCullingStats final {
        std::uint32_t m_objectCount = 0;       ///< 物の表の大きさ（描く要求の数）
        std::uint32_t m_visibleCount = 0;      ///< 視点の視錐台で見える数
        std::uint32_t m_shadowCasterCount = 0; ///< 影の段のどれかの箱に入る数（影の段の無いフレームは 0）
    };

    /// @brief 描く要求の、視錐台のカリングに使うワールドの囲む球（DOD-2a の ①）。
    /// @param item            要求（Mesh と Material は積まれた物。ワールド行列は m_world）
    /// @param cullableShaders 切ってよい Material のシェーダー（頂点を Mesh の境界の箱の外へ動かさない物。RenderSystem は標準の Lit・Toon・Unlit・Pbr・MToon を渡す）
    /// @return Mesh の境界の箱（GetLocalBoundsMin / GetLocalBoundsMax）をワールド行列で写した箱を包む球（MakeWorldBoundingSphere）。スキンの要求（モーションと
    ///         揺れもので、休みの姿勢の箱の外へ出る）と、cullableShaders に無いシェーダーの要求（Game のシェーダーは頂点を動かすことがある）と、Mesh か
    ///         Material の無い要求は、半径 +inf（どの視錐台でも見える。切らない）
    [[nodiscard]] BoundingSphere MakeItemBoundingSphere(const RenderItem& item, std::span<const Shader* const> cullableShaders);

    /// @brief 物の表の番号ごとの、ワールドの囲む球の列を作る（RenderQueue::AssignObjectIndices の後に呼ぶ）。
    /// @param opaqueItems      不透明の列（物の表の番号は RenderItem::m_objectIndex）
    /// @param transparentItems 透明の列（同じ）
    /// @param objectCount      物の表の大きさ（AssignObjectIndices の戻り値）
    /// @param cullableShaders  切ってよい Material のシェーダー（MakeItemBoundingSphere）
    /// @param outSpheres       書く先（大きさを objectCount にする。どの要求も持たない番号と、objectCount 以上の番号の要求は、切らない球のまま）
    void BuildObjectBoundingSpheres(std::span<const RenderItem> opaqueItems, std::span<const RenderItem> transparentItems, std::uint32_t objectCount,
        std::span<const Shader* const> cullableShaders, std::vector<BoundingSphere>& outSpheres);

    /// @brief 囲む球の列を視錐台で試し、見える印の列（番号ごとに 1 が見える、0 が見えない）を作る。
    /// @param spheres            物の表の番号ごとの囲む球
    /// @param frustum            視点の視錐台か、影の段の箱
    /// @param isNearPlaneIgnored 近い面を見ないか（影の段。光の側で近い面の手前にある物も、段の中へ影を落とすため）
    /// @param outVisible         書く先（大きさを spheres と同じにする）
    /// @return 見える物の数
    std::uint32_t CullObjects(std::span<const BoundingSphere> spheres, const Frustum& frustum, bool isNearPlaneIgnored, std::vector<std::uint8_t>& outVisible);

    /// @brief 見える印の列（CullObjects）で、物の表の番号 objectIndex の物が見えるか。
    /// @return 列が空なら true（カリングをしない視点とフレーム）。番号が列の外なら false
    [[nodiscard]] inline bool IsObjectVisible(std::span<const std::uint8_t> visible, std::uint32_t objectIndex) {
        return visible.empty() || (objectIndex < visible.size() && visible[objectIndex] != 0);
    }
} // namespace Engine
