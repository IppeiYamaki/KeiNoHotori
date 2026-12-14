#include "Engine/Graphics/VertexTypes.h"

#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/MorphOffsetStream.h"
#include "Engine/Utility/Assert.h"

namespace Engine {
    // スロットの番号の正本は、置く側（Mesh::BindSkinWeights と SkinnedDrawBindings）の定数。MorphOffsetStream.h は Scene の .cpp が include するので <d3d12.h> を含む
    // VertexTypes.h を include できず、VertexTypes.h の側に同じ値を書いて、ここで合わせる
    static_assert(kSkinWeightInputSlot == Mesh::kSkinWeightSlot, "VertexTypes.h's skin weight slot must match Mesh::kSkinWeightSlot.");
    static_assert(kMorphOffsetInputSlot == MorphOffsetStream::kMorphOffsetSlot, "VertexTypes.h's morph offset slot must match MorphOffsetStream::kMorphOffsetSlot.");

    std::span<const D3D12_INPUT_ELEMENT_DESC> GetStandardInputLayout(StandardVertexLayout layout) {
        switch (layout) {
        case StandardVertexLayout::PositionNormalTexture:
            return VertexPositionNormalTexture::kInputLayout;
        }
        ENGINE_ASSERT(false, "unknown StandardVertexLayout.");
        return {};
    }

    std::span<const D3D12_INPUT_ELEMENT_DESC> GetStandardSkinnedInputLayout(StandardVertexLayout layout) {
        switch (layout) {
        case StandardVertexLayout::PositionNormalTexture:
            return kSkinnedPositionNormalTextureInputLayout;
        }
        ENGINE_ASSERT(false, "unknown StandardVertexLayout.");
        return {};
    }
} // namespace Engine
