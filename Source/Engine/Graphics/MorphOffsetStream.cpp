#include "Engine/Graphics/MorphOffsetStream.h"

#include <cstring>
#include <optional>
#include <type_traits>

#include "Engine/Graphics/UploadRing.h"

namespace Engine {
    namespace {
        // 差分の列は、UploadRing に Vector3 の列のまま写して頂点バッファ（MORPHOFFSET の R32G32B32_FLOAT。ストライド 12）にするので、float 3 つと同じ形にしておく
        static_assert(sizeof(Vector3) == sizeof(float) * 3 && std::is_trivially_copyable_v<Vector3>, "Vector3 must be 3 floats to be copied to the morph offset buffer.");

        /// @brief 差分の列を切り出す境界（頂点バッファのビューの番地。float の 4 の倍数で足りるが、ほかの切り出しと同じく 16 にそろえる）。
        constexpr std::uint32_t kMorphOffsetAlignment = 16;
    } // namespace

    MorphOffsetStream::MorphOffsetStream(std::uint32_t vertexCount)
        : m_offsets(vertexCount, Vector3::Zero()) {}

    bool MorphOffsetStream::PrepareGpu(UploadRing& ring) const {
        const std::uint64_t frameNumber = ring.GetFrameNumber();
        if (m_gpuAddress != 0 && m_gpuFrameNumber == frameNumber) {
            return true; // このフレームに写してある（同じ物の 2 つ目のサブメッシュ）
        }
        // 前のフレームの番地は、もう使わない（溢れたときに残さない）
        m_gpuAddress = 0;
        m_gpuFrameNumber = frameNumber;
        if (m_offsets.empty()) {
            return true; // 写す物が無い（描く側は 0 の差分を置く）
        }
        const std::uint64_t size = static_cast<std::uint64_t>(m_offsets.size()) * sizeof(Vector3);
        const std::optional<UploadAllocation> allocation = ring.TryAllocate(size, kMorphOffsetAlignment);
        if (!allocation) {
            return false;
        }
        std::memcpy(allocation->m_cpu, m_offsets.data(), size);
        m_gpuAddress = allocation->m_gpu;
        return true;
    }
} // namespace Engine
