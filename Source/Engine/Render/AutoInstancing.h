#pragma once

#include <cstdint>
#include <span>

#include "Engine/Render/RenderItem.h"

namespace Engine {
    /// @brief 自動のインスタンス化（DOD-2a の ②）: 並べた要求の列の頭から、1 回の DrawIndexedInstanced にまとめられる要求の数を数える。
    ///        まとめるのは、頭と同じ Mesh のサブメッシュと Material の、スキンでない要求で、物の表の番号が頭から 1 ずつ続き（シェーダーは、b1 の物の番号に
    ///        SV_InstanceID を足して物の表を読む。Common.hlsli の g_objectInstance）、パスの決まり（isJoinable）に合う物が続く間。
    /// @param items      並べた要求の列（頭がまとめの頭。RenderQueue は、不透明の列で同じ Material の同じ Mesh のサブメッシュの要求を続けて並べる）
    /// @param isJoinable 2 つ目から後の要求を、まとめに入れてよいか（パスの決まり。視錐台で見えるか、影を落とすか。頭の要求には呼ばない）
    /// @return まとめる数（items が空なら 0。頭がスキンの要求なら 1）
    /// @note  同じ Mesh・サブメッシュ・Material のスキンでない要求は、PSO、Material の値、頂点とインデックスのバッファが同じで、違うのは物の番号だけ。
    ///        スキンの要求は、骨の行（b4）と頂点モーフの差分（スロット 3）が要求ごとなので、まとめない。1 回の描画の中では、インスタンスの番号の順に描かれる
    ///        （D3D12 の描く順の決まり）ので、まとめても、混ぜる物と同じ深度の物の重なり方は変わらない。
    template <typename IsJoinable>
    [[nodiscard]] std::uint32_t CountInstanceRun(std::span<const RenderItem> items, IsJoinable&& isJoinable) {
        if (items.empty()) {
            return 0;
        }
        const RenderItem& head = items.front();
        if (!head.m_skinRows.empty()) {
            return 1;
        }
        std::uint32_t count = 1;
        while (count < items.size()) {
            const RenderItem& next = items[count];
            if (next.m_mesh != head.m_mesh || next.m_subMeshIndex != head.m_subMeshIndex || next.m_material != head.m_material || !next.m_skinRows.empty() ||
                next.m_objectIndex != head.m_objectIndex + count || !isJoinable(next)) {
                break;
            }
            ++count;
        }
        return count;
    }
} // namespace Engine
