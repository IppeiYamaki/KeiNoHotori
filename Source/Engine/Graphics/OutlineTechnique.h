#pragma once

#include <cstdint>

namespace Engine {
    /// @brief 輪郭線の殻の作り方（Material::SetOutlineTechnique。OutlinePass が PSO の鍵の m_isMeshShader に写す。7b）。Material.h が include するので、ほかの型を含まない。
    enum class OutlineTechnique : std::uint8_t {
        VertexShader, ///< 頂点シェーダー（OutlineVS / OutlineSkinnedVS）が、入力アセンブラーの頂点を押し出す（既定。どの GPU でも描ける）
        MeshShader,   ///< メッシュシェーダー（OutlineMS / OutlineSkinnedMS）が、CPU で分けたメッシュレットを Bindless で読んで押し出す（メッシュシェーダーの段 1 以上の GPU だけ。
                      ///< 無い GPU では、OutlinePass が Warn を 1 回出して頂点シェーダーで描く）
    };
} // namespace Engine
