#pragma once

#include "Engine/Render/ShaderConstants.h"

struct ID3D12GraphicsCommandList;

namespace Engine {
    class Material;
    class Texture;

    // Material の値を、描く命令の前に置く所（MaterialCB の中身と、テクスチャの番号）。RenderItem を描く部品（RenderItemDrawer）と、草木のパス
    // （VegetationPass。9e2n）が同じ決まりで使う（RenderItemDrawer.cpp から分けた。式は変えていない）。

    /// @brief Material の値から MaterialCB を作る（FW11 の描く部品と同じ決まり）。色（基本色、反射、リム、PBR の発光の色）は ToShaderColor でシェーダーの値にする（9e1）。
    /// @param isAlphaToCoverage この Material を、アルファ・トゥ・カバレッジの PSO で描くか（PSO の鍵の m_isAlphaToCoverage と同じ値。9aa）
    /// @param isTransparent     透明の物として混ぜて描くか（TransparentPass。立てると印 kMaterialFlagAtmosphereHaze を立て、標準のシェーダーが自分で霞を掛ける。9e2w の a⑤）
    /// @note  Game のシェーダーが自由に使う値（g_custom）は、Material の物をそのまま写す（草木のパスは、写した後に g_custom[0] と [1].x を自分の値で上書きする）。
    [[nodiscard]] MaterialCB MakeMaterialConstants(const Material& material, bool isAlphaToCoverage, bool isTransparent = false);

    /// @brief テクスチャの番号 0〜3 と 9〜11（基本色、トゥーン、スフィア、法線マップ、金属と粗さ、遮蔽、発光）に、Material のテクスチャの枡の番号を置く。
    ///        無いテクスチャと、中身の無い Texture（Create の前か、Create に失敗したもの）には、白の枡の番号を置く（中身の無い Texture の番号は、どの枡も
    ///        指さないので、読むと GPU 検証が止める）。全部を毎回置くので、前の Material の番号は残らない。サンプラーは static sampler なので置く物は無い。
    /// @param whiteTexture   RenderSystem の 1×1 の白（借用）
    /// @param isDisplayColor 見た目の色で計算するシェーダー（Shader::IsDisplayColorShading。標準の Toon）なら true（見た目の値のまま読む SRV の番号を置く。
    ///                       ほかは、色の絵なら読むと線形の値になる sRGB の形式の SRV、データの絵なら UNORM の SRV。データの絵は 2 つの口が同じ枡を返す。9e1）
    void BindMaterialTextureIndices(ID3D12GraphicsCommandList* commandList, const Material& material, const Texture& whiteTexture, bool isDisplayColor);
} // namespace Engine
