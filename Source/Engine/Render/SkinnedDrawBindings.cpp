#include "Engine/Render/SkinnedDrawBindings.h"

#include <algorithm>
#include <cstring>
#include <optional>

#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/MorphOffsetStream.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Render/RenderItem.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Utility/Assert.h"

namespace Engine {
    namespace {
        /// @brief b4 に置ける骨の行の数の上限（SkinCB::g_skinRows の要素の数）。
        constexpr std::size_t kMaxSkinRows = static_cast<std::size_t>(kMaxSkinBones) * kSkinRowsPerBone;
        static_assert(sizeof(SkinCB) == kMaxSkinRows * sizeof(Vector4), "SkinCB must be the skin rows only.");

        /// @brief 0 の差分（float3 1 つ）を切り出す境界（MorphOffsetStream の差分の列と同じ）。
        constexpr std::uint32_t kZeroMorphOffsetAlignment = 16;
    } // namespace

    void SkinnedDrawBindings::NewPass() {
        m_writtenSkinRows = nullptr;
        m_writtenSkinRowCount = 0;
        m_boundMorphOffsets = nullptr;
        m_hasBoundMorphOffsets = false;
        m_zeroMorphOffsetGpu = 0;
    }

    void SkinnedDrawBindings::BindSkinWeights(ID3D12GraphicsCommandList* commandList, const Mesh& mesh) { mesh.BindSkinWeights(commandList); }

    bool SkinnedDrawBindings::BindItem(UploadRing& ring, ID3D12GraphicsCommandList* commandList, const RenderItem& item) {
        ENGINE_ASSERT(!item.m_skinRows.empty() && item.m_skinRows.size() <= kMaxSkinRows, "Skin rows must be 1 to kMaxSkinBones x 3 rows.");
        // b4 の骨の行。同じ物のサブメッシュは同じ行を借りるので、行の場所と数が前と同じなら置き直さない
        if (item.m_skinRows.data() != m_writtenSkinRows || item.m_skinRows.size() != m_writtenSkinRowCount) {
            // SkinCB の丸ごと（48 KB）を切り出す。シェーダーの cbuffer の宣言の大きさが全部リングの中にあるので、骨の番号が骨の数を超える頂点があっても、
            // 切り出しの中を読む（D3D12 のルート CBV には大きさが無く、外を読んだときの決まりが無い）。使わない行はリングの前の中身のまま（読まれない）
            const std::optional<UploadAllocation> allocation = ring.TryAllocate(sizeof(SkinCB), UploadRing::kDefaultAlignment);
            if (!allocation) {
                return false;
            }
            // アサートの無いビルドでも、切り出しの外には書かない（上限を超える骨の行は写さない）
            const std::size_t rowCount = std::min(item.m_skinRows.size(), kMaxSkinRows);
            std::memcpy(allocation->m_cpu, item.m_skinRows.data(), rowCount * sizeof(Vector4));
            commandList->SetGraphicsRootConstantBufferView(kRootParameterSkinCB, allocation->m_gpu);
            m_writtenSkinRows = item.m_skinRows.data();
            m_writtenSkinRowCount = item.m_skinRows.size();
        }
        // スロット 3 の頂点モーフの差分は物ごと（同じ Mesh の別の物が続いても、前の物の差分を読まないように、差分のポインタで見る）。
        // 差分の無い物と、このフレームに写せなかった物には 0 を置く（スキンの版の入力レイアウトはスロット 3 を読む。置き忘れても、デバッグレイヤーも GPU 検証も
        // 何も言わず、空のスロットが 0 として読まれて、モーフだけが消える。upload-ring の guide の「壊して確かめる」）
        if (!m_hasBoundMorphOffsets || item.m_morphOffsets != m_boundMorphOffsets) {
            const std::uint64_t morphOffsetGpu = item.m_morphOffsets != nullptr ? item.m_morphOffsets->FindGpuAddress(ring.GetFrameNumber()) : 0;
            D3D12_VERTEX_BUFFER_VIEW view{};
            if (morphOffsetGpu != 0) {
                view.BufferLocation = morphOffsetGpu;
                view.SizeInBytes = static_cast<UINT>(static_cast<std::uint64_t>(item.m_morphOffsets->GetVertexCount()) * sizeof(Vector3));
                view.StrideInBytes = static_cast<UINT>(sizeof(Vector3));
            }
            else {
                // 0 の float3 を 1 つ、ストライド 0 で置き、全部の頂点が同じ 0 を読む（Mesh::BindOutlineScales の 1.0 と同じ形）
                const std::uint64_t zeroGpu = FindOrWriteZeroMorphOffset(ring);
                if (zeroGpu == 0) {
                    return false;
                }
                view.BufferLocation = zeroGpu;
                view.SizeInBytes = static_cast<UINT>(sizeof(Vector3));
                view.StrideInBytes = 0;
            }
            commandList->IASetVertexBuffers(MorphOffsetStream::kMorphOffsetSlot, 1, &view);
            m_boundMorphOffsets = item.m_morphOffsets;
            m_hasBoundMorphOffsets = true;
        }
        return true;
    }

    std::uint64_t SkinnedDrawBindings::FindOrWriteZeroMorphOffset(UploadRing& ring) {
        if (m_zeroMorphOffsetGpu != 0) {
            return m_zeroMorphOffsetGpu;
        }
        const std::optional<UploadAllocation> allocation = ring.TryAllocate(sizeof(Vector3), kZeroMorphOffsetAlignment);
        if (!allocation) {
            return 0;
        }
        std::memset(allocation->m_cpu, 0, sizeof(Vector3));
        m_zeroMorphOffsetGpu = allocation->m_gpu;
        return m_zeroMorphOffsetGpu;
    }
} // namespace Engine
