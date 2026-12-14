// 草木の木の版の頂点シェーダー（標準の VegetationTree（木の本体）。9 の段の 9e2n の b③ の風）。VegetationVS.hlsl を、スロット 5 の風の重み（Mesh::kVegetationWindSlot）を読む
// 形（VEGETATION_TREE_WIND 1）で作る。入力レイアウトは kVegetationTreeInputLayout（VertexTypes.h）。
#define VEGETATION_TREE_WIND 1
#include "VegetationVS.hlsl"
