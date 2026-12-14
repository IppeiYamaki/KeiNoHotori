#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include <d3d12.h>

#include "Engine/Graphics/StandardVertexLayout.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    /// @brief 位置、法線、テクスチャの座標を持つ頂点（Lit シェーダー用）。
    struct VertexPositionNormalTexture {
        Vector3 m_position;
        Vector3 m_normal;
        Vector2 m_texCoord; ///< 左上が (0, 0)、右下が (1, 1)

        /// @brief この頂点の入力レイアウト（LitVS.hlsl の VS_IN と対応する）。
        static constexpr std::array<D3D12_INPUT_ELEMENT_DESC, 3> kInputLayout = { {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        } };
    };
    static_assert(sizeof(VertexPositionNormalTexture) == 32, "VertexPositionNormalTexture must match its input layout (12 + 12 + 8 bytes).");

    /// @brief 位置と色を持つ頂点（DebugLine シェーダー用）。
    struct VertexPositionColor {
        Vector3 m_position;
        Vector4 m_color;

        /// @brief この頂点の入力レイアウト（DebugLineVS.hlsl の VS_IN と対応する）。
        static constexpr std::array<D3D12_INPUT_ELEMENT_DESC, 2> kInputLayout = { {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        } };
    };
    static_assert(sizeof(VertexPositionColor) == 28, "VertexPositionColor must match its input layout (12 + 16 bytes).");

    /// @brief 頂点のスキンの重み（骨の番号 4 つと重み 4 つ）。頂点とは別の流れで、頂点と同じ数と順に持つ。
    /// @note  骨の番号は R16G16B16A16_UINT、重みは R32G32B32A32_FLOAT で読む形（入力レイアウトはスキンの版のシェーダーの側に置く）。
    ///        使わない枠は、番号 0、重み 0。重みの和は 1 に直さない（PMX の BDEF4 の値を書いたまま持つ）。
    struct VertexSkinWeights {
        std::array<std::uint16_t, 4> m_boneIndices{}; ///< 骨の番号（ModelSkeleton の番号）
        std::array<float, 4> m_weights{};             ///< m_boneIndices と同じ順の重み（0 以上の有限の値）
    };
    static_assert(sizeof(VertexSkinWeights) == 24, "VertexSkinWeights must match its input layout (8 + 16 bytes).");

    /// @brief スキンの版の入力レイアウトのスロット（2: スキンの重み（Mesh::kSkinWeightSlot）、3: 頂点モーフの差分（MorphOffsetStream::kMorphOffsetSlot））。
    ///        正本は置く側の定数で、VertexTypes.cpp の static_assert が合わせる（MorphOffsetStream.h は Scene の .cpp が include するので、このヘッダを include できない）。
    inline constexpr std::uint32_t kSkinWeightInputSlot = 2;
    inline constexpr std::uint32_t kMorphOffsetInputSlot = 3;

    /// @brief スロット 2 のスキンの重み（VertexSkinWeights。Mesh::BindSkinWeights がストライド 24 で置く）の 2 つの要素と、スロット 3 の頂点モーフの差分（float3。スキンの要求を描く
    ///        パスの SkinnedDrawBindings が、UploadRing に写した差分を置く。差分の無い物には、リングに書いた 0 の float3 をストライド 0 で置く）の要素。スキンの版の入力レイアウト
    ///        （下の kSkinnedPositionNormalTextureInputLayout と、RenderSystem.cpp の Outline のスキンの版）が並べる。
    static_assert(offsetof(VertexSkinWeights, m_boneIndices) == 0 && offsetof(VertexSkinWeights, m_weights) == 8, "VertexSkinWeights must match the skin input elements.");
    inline constexpr D3D12_INPUT_ELEMENT_DESC kSkinBoneIndicesElement = { "BLENDINDICES", 0, DXGI_FORMAT_R16G16B16A16_UINT, kSkinWeightInputSlot, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 };
    inline constexpr D3D12_INPUT_ELEMENT_DESC kSkinWeightsElement = { "BLENDWEIGHT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, kSkinWeightInputSlot, 8, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 };
    inline constexpr D3D12_INPUT_ELEMENT_DESC kMorphOffsetElement = { "MORPHOFFSET", 0, DXGI_FORMAT_R32G32B32_FLOAT, kMorphOffsetInputSlot, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 };

    /// @brief VertexPositionNormalTexture のスキンの版の入力レイアウト（LitSkinnedVS.hlsl と ShadowSkinnedVS.hlsl の VS_IN と対応する。Lit・Toon・Unlit・Shadow と、
    ///        同じ頂点の形の Game のシェーダー（StandardVertexLayout::PositionNormalTexture）のスキンの版が使う）。スロット 0 は Lit と同じ頂点。
    inline constexpr std::array<D3D12_INPUT_ELEMENT_DESC, 6> kSkinnedPositionNormalTextureInputLayout = { {
        VertexPositionNormalTexture::kInputLayout[0],
        VertexPositionNormalTexture::kInputLayout[1],
        VertexPositionNormalTexture::kInputLayout[2],
        kSkinBoneIndicesElement,
        kSkinWeightsElement,
        kMorphOffsetElement,
    } };

    /// @brief 列挙の頂点の形の入力レイアウト（Game のシェーダー（AssetManager::LoadShader と、RenderSystem::ReloadShaders の Game の項目）が使う。8h）。
    /// @note  標準のシェーダーの表（RenderSystem.cpp の kStandardShaders）は constexpr の表なので、この関数を呼ばずに同じ定数（VertexPositionNormalTexture::kInputLayout と
    ///        kSkinnedPositionNormalTextureInputLayout）を直に並べる。並びを変えるときは、定数の方を直す（両方に届く）。
    [[nodiscard]] std::span<const D3D12_INPUT_ELEMENT_DESC> GetStandardInputLayout(StandardVertexLayout layout);

    /// @brief 列挙の頂点の形の、スキンの版の入力レイアウト（PositionNormalTexture は kSkinnedPositionNormalTextureInputLayout。スキンの版を持てない形は空）。8h。
    [[nodiscard]] std::span<const D3D12_INPUT_ELEMENT_DESC> GetStandardSkinnedInputLayout(StandardVertexLayout layout);

    /// @brief 輪郭線の殻を押し出す向きと太さの倍率（頂点ごと）。頂点とは別の流れ（スロット 4。Mesh::kOutlineNormalSlot）で、頂点と同じ数と順に持ち、
    ///        Mesh::Create が BuildOutlineNormals（OutlineNormals.h）で作る。
    /// @note  R32G32B32A32_FLOAT の 1 要素で読む形（入力レイアウトは RenderSystem.cpp の Outline の側に置く）。Material::SetOutlineAveragedNormalsEnabled が
    ///        true の Material の輪郭線だけが使う。
    struct VertexOutlineNormal {
        Vector3 m_normal;          ///< 押し出す向き（平均を入れた頂点は、長さ 1 の平均した向き。ほかの頂点は、元の法線をビットまで写した物で、長さ 1 とは限らない。
                                   ///< シェーダーがワールドで長さ 1 に直す）
        float m_widthScale = 1.0f; ///< 太さに掛ける倍率（1 / max(dot(平均, 元の法線を長さ 1 にした物), 0.5)。1〜2。元の法線のままの頂点は 1）
    };
    static_assert(sizeof(VertexOutlineNormal) == 16, "VertexOutlineNormal must match the outline normal input element (12 + 4 bytes).");

    /// @brief 草木の木の風の重み（頂点ごと）。頂点とは別の流れ（スロット 5。Mesh::kVegetationWindSlot）で、頂点と同じ数と順に持つ（9e2n の b③ の風）。
    /// @note  手続きの木（TreeVertex）の風の欄を写した物。CreateVegetationTreeMesh（Graphics/Vegetation/VegetationTreeMesh.h）が作り、標準の
    ///        VegetationTree と VegetationTreeShadow のシェーダーだけが読む（入力レイアウトは kVegetationTreeInputLayout）。
    struct VertexVegetationWind {
        Vector4 m_weights; ///< x 枝の揺れの重み（0〜2.5）、y 枝の位相（0〜1）、z 葉のはためきの重み（0〜1）、w 幹のしなりの重み（(高さ ÷ 木の高さ)²）
        Vector2 m_extra;   ///< x 葉ごとの乱数（0〜1）、y 木の高さ（形の空間の m。揺れの大きさに掛ける）
    };
    static_assert(sizeof(VertexVegetationWind) == 24, "VertexVegetationWind must match the vegetation wind input elements (16 + 8 bytes).");

    /// @brief 草木の木の入力レイアウト（スロット 0 の VertexPositionNormalTexture の 3 つと、スロット 5 の VertexVegetationWind の 2 つ。VegetationVS.hlsl の
    ///        VEGETATION_TREE_WIND の版の VS_IN と対応する）。
    inline constexpr std::array<D3D12_INPUT_ELEMENT_DESC, 5> kVegetationTreeInputLayout = { {
        VertexPositionNormalTexture::kInputLayout[0],
        VertexPositionNormalTexture::kInputLayout[1],
        VertexPositionNormalTexture::kInputLayout[2],
        { "WINDWEIGHTS", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 5, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "WINDEXTRA", 0, DXGI_FORMAT_R32G32_FLOAT, 5, 16, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
    } };
} // namespace Engine
