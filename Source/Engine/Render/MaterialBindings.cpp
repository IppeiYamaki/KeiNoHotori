#include "Engine/Render/MaterialBindings.h"

#include <cstdint>

#include <d3d12.h>

#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Texture.h"
#include "Engine/Utility/Math/ColorSpace.h"

namespace Engine {
    namespace {
        // MaterialCB の g_sphereMode には SphereMode の値をそのまま書くので、ToonPixel.hlsli の SPHERE_MODE_* と MToonPixel.hlsli の MTOON_SPHERE_MODE_ADD と同じ値にしておく
        static_assert(static_cast<std::uint32_t>(SphereMode::Multiply) == 1 && static_cast<std::uint32_t>(SphereMode::Add) == 2, "SphereMode must match SPHERE_MODE_* in ToonPixel.hlsli and MToonPixel.hlsli.");
        // MaterialCB の g_emissionMask にも EmissionMask の値をそのまま書くので、Emission.hlsli の EMISSION_MASK_BASE_COLOR_ALPHA と同じ値にしておく
        static_assert(static_cast<std::uint32_t>(EmissionMask::None) == 0 && static_cast<std::uint32_t>(EmissionMask::BaseColorAlpha) == 1, "EmissionMask must match EMISSION_MASK_* in Emission.hlsli.");

        /// @brief Material のテクスチャの枡の番号。テクスチャが無いか、中身の無い Texture（Create の前か、Create に失敗したもの）なら、白の枡の番号
        ///        （中身の無い Texture の番号は、どの枡も指さないので、読むと GPU 検証が止める）。
        /// @param isDisplayColor 見た目の色で計算するシェーダー（Shader::IsDisplayColorShading）なら true（見た目の値のまま読む SRV の番号を返す。9e1）
        [[nodiscard]] std::uint32_t GetSrvIndexOrWhite(const Texture* texture, const Texture& whiteTexture, bool isDisplayColor) {
            const Texture& source = texture != nullptr && texture->IsCreated() ? *texture : whiteTexture;
            return isDisplayColor ? source.GetDisplaySrvIndex() : source.GetSrvIndex();
        }
    } // namespace

    MaterialCB MakeMaterialConstants(const Material& material, bool isAlphaToCoverage, bool isTransparent) {
        MaterialCB constants{};
        constants.g_baseColor = ToShaderColor(material.GetBaseColor());
        // 切り抜きの境目は、Cutout の Material だけ書く（ほかは 0 で、何も捨てない）
        constants.g_alphaCutoff = material.GetAlphaMode() == AlphaMode::Cutout ? material.GetAlphaCutoff() : 0.0f;
        // アルファ・トゥ・カバレッジで描くときは、PS が clip の代わりに、境目の前後を 0〜1 に広げた A を出す（AlphaCutout.hlsli）
        constants.g_alphaToCoverage = isAlphaToCoverage ? 1.0f : 0.0f;
        // スフィアの合わせ方は、中身のあるスフィアのテクスチャを持つ Material だけ書く（無いか中身の無い Texture なら 0 で、番号 2 に置く白を足しも掛けもしない）
        const Texture* sphereTexture = material.FindSphereTexture();
        const bool hasSphereTexture = sphereTexture != nullptr && sphereTexture->IsCreated();
        constants.g_sphereMode = hasSphereTexture ? static_cast<std::uint32_t>(material.GetSphereMode()) : 0u;
        // 発光の強さとマスクは、テクスチャの有無によらず書く（基本色のテクスチャの無い Material は、番号 0 に置く白の A = 1 がマスクになり、全体が光る）
        constants.g_emissionStrength = material.GetEmissionStrength();
        constants.g_emissionMask = static_cast<std::uint32_t>(material.GetEmissionMask());
        // 反射とリムは、印が on の Material だけ色を書く（off なら色が 0 で、Highlight.hlsli は何も足さない。印の bool は CB に入れない）
        constants.g_specularColor = material.IsSpecularEnabled() ? ToShaderColor(material.GetSpecularColor()) : Vector3::Zero();
        constants.g_specularPower = material.GetSpecularPower();
        constants.g_specularSoftness = material.GetSpecularSoftness();
        constants.g_rimColor = material.IsRimEnabled() ? ToShaderColor(material.GetRimColor()) : Vector3::Zero();
        constants.g_rimPower = material.GetRimPower();
        constants.g_rimSoftness = material.GetRimSoftness();
        // PBR の欄（PBR のシェーダーが読み、法線の強さと発光の色は MToon も読む。読まないシェーダーにも同じ値を書く。9e1）。印は光を当てないと、中身のある法線マップがあること
        constants.g_emissiveColor = ToShaderColor(material.GetEmissiveColor());
        constants.g_metallic = material.GetMetallic();
        constants.g_roughness = material.GetRoughness();
        constants.g_normalScale = material.GetNormalScale();
        constants.g_occlusionStrength = material.GetOcclusionStrength();
        const Texture* normalTexture = material.FindNormalTexture();
        const bool hasNormalMap = normalTexture != nullptr && normalTexture->IsCreated();
        // 透明の物は、自分のシェーダーで霞を掛ける印を立てる（不透明の物は霞のパスが掛ける。霞の無いフレームは、シェーダーが FrameCB を見て飛ばす。9e2w の a⑤）
        constants.g_materialFlags = (material.IsUnlit() ? kMaterialFlagUnlit : 0u) | (hasNormalMap ? kMaterialFlagNormalMap : 0u) | (isTransparent ? kMaterialFlagAtmosphereHaze : 0u);
        // 三平面・苔・濡れ（岩 R2。Pbr のシェーダーだけが読む。印の無い Material は、値も 0 のまま書く）
        if (material.GetTriplanarTileSize() > 0.0f) {
            constants.g_materialFlags |= kMaterialFlagTriplanar;
            constants.g_triplanarTileSize = material.GetTriplanarTileSize();
        }
        const MaterialMossSettings& moss = material.GetMoss();
        if (moss.m_amount > 0.0f) {
            constants.g_materialFlags |= kMaterialFlagMoss;
            constants.g_mossAmount = moss.m_amount;
            constants.g_mossUpStart = moss.m_upStart;
            constants.g_mossUpFull = moss.m_upFull;
            constants.g_mossColor = ToShaderColor(moss.m_color);
            constants.g_mossRoughness = moss.m_roughness;
            constants.g_mossNoiseScale = moss.m_noiseScale;
            constants.g_mossNoiseStrength = moss.m_noiseStrength;
        }
        if (material.IsWetBelowEnabled()) {
            constants.g_materialFlags |= kMaterialFlagWet;
            constants.g_wetBelowY = material.GetWetBelowHeight();
            constants.g_wetFade = material.GetWetFade();
        }
        // 濡れの見え方（濡れた物だけが読む。どの Material にも書く。濡れの仕組みの wt0）
        const MaterialWetnessResponse& wetness = material.GetWetnessResponse();
        constants.g_wetPorosity = wetness.m_porosity;
        constants.g_wetRoughness = wetness.m_wetRoughness;
        constants.g_wetPuddle = wetness.m_puddle;
        constants.g_wetStreak = wetness.m_streak;
        // Game のシェーダーが自由に使う値は、Material の描くときの値（部品が描く間だけ書いた値か、編集の値）を写す（8h。標準のシェーダーで読むのは、地形（TerrainComponent が Material に書いた値）と、
        // 草木（VegetationPass が、写した後に 0 番を上書きする）だけ。9e2n）
        constants.g_custom = material.GetDrawCustomParameters();
        // MToon の欄（MToon のシェーダーだけが読む。読まないシェーダーにも同じ値を書く。9m4）
        constants.g_shadeColor = ToShaderColor(material.GetShadeColor());
        constants.g_shadeShift = material.GetShadeShift();
        constants.g_shadeToony = material.GetShadeToony();
        constants.g_indirectLightIntensity = material.GetIndirectLightIntensity();
        if (material.GetMToonFormula() == MToonFormula::Vrm1) {
            constants.g_materialFlags |= kMaterialFlagMToonVrm1; // 陰の式の版（9m8c）
        }
        return constants;
    }

    void BindMaterialTextureIndices(ID3D12GraphicsCommandList* commandList, const Material& material, const Texture& whiteTexture, bool isDisplayColor) {
        // D3D11 の PSSetShaderResources で 1 回に置く形の代わり。無いテクスチャには白を置く（基本色は白 × 基本色 = 基本色なので、今までと同じ色になる。
        // トゥーンは白なら陰が付かない）
        commandList->SetGraphicsRoot32BitConstant(kRootParameterTextureIndices, GetSrvIndexOrWhite(material.FindBaseColorTexture(), whiteTexture, isDisplayColor), kBaseColorTextureSlot);
        commandList->SetGraphicsRoot32BitConstant(kRootParameterTextureIndices, GetSrvIndexOrWhite(material.FindToonTexture(), whiteTexture, isDisplayColor), kToonTextureSlot);
        commandList->SetGraphicsRoot32BitConstant(kRootParameterTextureIndices, GetSrvIndexOrWhite(material.FindSphereTexture(), whiteTexture, isDisplayColor), kSphereTextureSlot);
        // PBR の材質のテクスチャ（番号 3 と 9〜11。無いテクスチャには白を置く。法線マップは無ければ印が立たないので、白を読まない。9e1）
        commandList->SetGraphicsRoot32BitConstant(kRootParameterTextureIndices, GetSrvIndexOrWhite(material.FindNormalTexture(), whiteTexture, isDisplayColor), kNormalTextureSlot);
        commandList->SetGraphicsRoot32BitConstant(kRootParameterTextureIndices, GetSrvIndexOrWhite(material.FindMetallicRoughnessTexture(), whiteTexture, isDisplayColor),
            kMetallicRoughnessTextureSlot);
        commandList->SetGraphicsRoot32BitConstant(kRootParameterTextureIndices, GetSrvIndexOrWhite(material.FindOcclusionTexture(), whiteTexture, isDisplayColor), kOcclusionTextureSlot);
        commandList->SetGraphicsRoot32BitConstant(kRootParameterTextureIndices, GetSrvIndexOrWhite(material.FindEmissiveTexture(), whiteTexture, isDisplayColor), kEmissiveTextureSlot);
        // 苔の基本色のテクスチャ（番号 14。無ければ白で、苔の色だけ。岩 R2）
        commandList->SetGraphicsRoot32BitConstant(kRootParameterTextureIndices, GetSrvIndexOrWhite(material.FindMossTexture(), whiteTexture, isDisplayColor), kMossTextureSlot);
    }
} // namespace Engine
