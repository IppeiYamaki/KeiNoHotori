#pragma once

#include <cstdint>

namespace Engine {
    /// @brief Game のシェーダー（AssetManager::LoadShader の ShaderDesc）の頂点の形（入力レイアウト）を列挙で選ぶ（D3D12 の型を Game に出さない。FW12-ARC-002。8h）。
    /// @note  並び（D3D12_INPUT_ELEMENT_DESC）は VertexTypes.h の GetStandardInputLayout / GetStandardSkinnedInputLayout が返す。頂点シェーダーの VS_IN は、
    ///        選んだ形のセマンティクスと対応させる（LitVS.hlsl と LitSkinnedVS.hlsl の VS_IN が見本）。
    ///        今の Engine で Game の Material を描くのは MeshRenderer（Mesh の頂点は VertexPositionNormalTexture）だけなので、形はこの 1 つ。Game が粒や全画面の
    ///        三角形を自分のシェーダーで描く口ができたら、その頂点の形を足す（入力の無い物や VertexPositionColor を選べても、MeshRenderer の Mesh とは合わない）。
    enum class StandardVertexLayout : std::uint8_t {
        PositionNormalTexture, ///< VertexPositionNormalTexture（POSITION、NORMAL、TEXCOORD。Lit / Toon / Unlit / Shadow と同じ）。スキンの版は、スロット 2 の骨の番号と重みと
                               ///< スロット 3 の頂点モーフの差分を足した物（LitSkinnedVS.hlsl の VS_IN）
    };
} // namespace Engine
