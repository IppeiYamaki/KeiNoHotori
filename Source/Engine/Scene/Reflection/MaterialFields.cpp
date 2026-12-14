#include "Engine/Scene/Reflection/MaterialFields.h"

#include <cstddef>
#include <memory>
#include <utility>

#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Graphics/Texture.h"
#include "Engine/Scene/Reflection/TypeBuilder.h"

namespace Engine {
    /// @brief 欄の表が、Material の共有のポインタ（シェーダーとテクスチャ）を読む口（Material の friend）。
    struct MaterialFieldAccess final {
        [[nodiscard]] static const std::shared_ptr<Shader>& GetShader(const Material& material) { return material.m_shader; }
        [[nodiscard]] static const std::shared_ptr<Texture>& GetBaseColorTexture(const Material& material) { return material.m_baseColorTexture; }
        [[nodiscard]] static const std::shared_ptr<Texture>& GetToonTexture(const Material& material) { return material.m_toonTexture; }
        [[nodiscard]] static const std::shared_ptr<Texture>& GetSphereTexture(const Material& material) { return material.m_sphereTexture; }
        [[nodiscard]] static const std::shared_ptr<Texture>& GetNormalTexture(const Material& material) { return material.m_normalTexture; }
        [[nodiscard]] static const std::shared_ptr<Texture>& GetMetallicRoughnessTexture(const Material& material) { return material.m_metallicRoughnessTexture; }
        [[nodiscard]] static const std::shared_ptr<Texture>& GetOcclusionTexture(const Material& material) { return material.m_occlusionTexture; }
        [[nodiscard]] static const std::shared_ptr<Texture>& GetEmissiveTexture(const Material& material) { return material.m_emissiveTexture; }
        [[nodiscard]] static const std::shared_ptr<Texture>& GetMossTexture(const Material& material) { return material.m_mossTexture; }
    };

    namespace {
        // インスペクターのドラッグの量と範囲（今までの MeshRenderer の Material の欄と同じ）
        constexpr float kFactorDragSpeed = 0.01f;
        constexpr double kOutlineSizeDragMax = 10.0;
        constexpr double kEmissionStrengthDragMax = 10.0;
        constexpr float kSpecularPowerDragSpeed = 0.1f;
        constexpr double kSpecularPowerDragMax = 200.0;
        constexpr double kRimPowerDragMin = 0.1;
        constexpr double kRimPowerDragMax = 16.0;
        constexpr double kNormalScaleDragMin = -2.0;
        constexpr double kNormalScaleDragMax = 2.0;
        constexpr double kTriplanarTileDragMax = 20.0;

        /// @brief Game のシェーダーの値の 1 つの欄（"custom<番号>"）を足す。
        template <std::size_t Index>
        void AddCustomParameterField(TypeBuilder<Material>& t, const char* name, const char* label) {
            t.Property(name, [](const Material& material) { return material.GetCustomParameter(Index); },
                 [](Material& material, const Vector4& value) { material.SetCustomParameter(Index, value); })
                .Label(label, name)
                .Code(std::string("SetCustomParameter(") + std::to_string(Index) + ", {" + name + "})");
        }
    } // namespace

    FieldList MakeMaterialFields() {
        FieldList list;
        TypeBuilder<Material> t(list);
        // シェーダー（替えても同じ Material のまま。null は入れない。問 ③-1 の A）
        t.Property("shader", [](const Material& material) { return MaterialFieldAccess::GetShader(material); },
             [](Material& material, std::shared_ptr<Shader> shader) {
                 if (shader != nullptr) {
                     material.SetShader(std::move(shader));
                 }
             })
            .Label("シェーダー", "Shader")
            .Code("SetShader");
        // 基本色と、そのテクスチャ（基本色の A が 1 未満なら混ぜて描き、0 以下なら描かない）
        ENGINE_PROPERTY(t, "baseColor", GetBaseColor, SetBaseColor).Label("基本色", "Base color").Color();
        t.Property("baseColorTexture", &MaterialFieldAccess::GetBaseColorTexture, &Material::SetBaseColorTexture).Label("基本色のテクスチャ", "Base color texture").Code("SetBaseColorTexture");

        t.BeginGroup("描き方", "Drawing");
        ENGINE_PROPERTY(t, "doubleSided", IsDoubleSided, SetDoubleSided).Label("両面", "Double-sided");
        ENGINE_PROPERTY(t, "alphaMode", GetAlphaMode, SetAlphaMode)
            .Label("アルファの使い方", "Alpha mode")
            .Enum({ EnumItem(AlphaMode::Opaque, "Opaque", "Opaque", "Opaque"), EnumItem(AlphaMode::Cutout, "Cutout", "Cutout", "Cutout"),
                EnumItem(AlphaMode::Blend, "Blend", "Blend", "Blend") });
        ENGINE_PROPERTY(t, "alphaCutoff", GetAlphaCutoff, SetAlphaCutoff)
            .Label("切り抜きの境目", "Alpha cutoff")
            .Range(0.0, 1.0)
            .Speed(kFactorDragSpeed)
            .VisibleIf([](const Material& material) { return material.GetAlphaMode() == AlphaMode::Cutout; });
        ENGINE_PROPERTY(t, "unlit", IsUnlit, SetUnlit).Label("光を当てない（Lit と Pbr と MToon が読む）", "Unlit (read by Lit, Pbr and MToon)");
        t.EndGroup();

        // トゥーンとスフィア（Toon と MToon のシェーダーが読む。MToon のトゥーンの行は陰の色の絵で、スフィアは Add だけが効く。PBR の欄を読むシェーダーの物には出さない）
        t.BeginGroup("トゥーンとスフィア", "Toon and sphere");
        const auto isNotPbr = [](const Material& material) { return !material.IsPbrShading(); };
        t.Property("toonTexture", &MaterialFieldAccess::GetToonTexture, &Material::SetToonTexture).Label("トゥーンのテクスチャ", "Toon texture").Code("SetToonTexture").VisibleIf(isNotPbr);
        t.Property("sphereTexture", &MaterialFieldAccess::GetSphereTexture, &Material::SetSphereTexture).Label("スフィアのテクスチャ", "Sphere texture").Code("SetSphereTexture").VisibleIf(isNotPbr);
        ENGINE_PROPERTY(t, "sphereMode", GetSphereMode, SetSphereMode)
            .Label("スフィアの使い方", "Sphere mode")
            .Enum({ EnumItem(SphereMode::None, "None", "None", "None"), EnumItem(SphereMode::Multiply, "Multiply", "Multiply", "Multiply"),
                EnumItem(SphereMode::Add, "Add", "Add", "Add") })
            .VisibleIf([](const Material& material) { return material.FindSphereTexture() != nullptr; });
        t.EndGroup();

        // 輪郭線（どのシェーダーの物にも OutlinePass が描く。色と太さと平均した法線と作り方は、輪郭線のときだけ出す）
        t.BeginGroup("輪郭線", "Outline");
        const auto isOutlined = [](const Material& material) { return material.IsOutlineEnabled(); };
        ENGINE_PROPERTY(t, "outline", IsOutlineEnabled, SetOutlineEnabled).Label("輪郭線", "Outline");
        ENGINE_PROPERTY(t, "outlineColor", GetOutlineColor, SetOutlineColor).Label("輪郭線の色", "Outline color").Color().VisibleIf(isOutlined);
        ENGINE_PROPERTY(t, "outlineSize", GetOutlineSize, SetOutlineSize)
            .Label("輪郭線の太さ", "Outline size")
            .Min(0.0)
            .DragRange(0.0, kOutlineSizeDragMax)
            .Speed(kFactorDragSpeed)
            .VisibleIf(isOutlined);
        ENGINE_PROPERTY(t, "outlineWidthSpace", GetOutlineWidthSpace, SetOutlineWidthSpace)
            .Label("輪郭線の太さの空間", "Outline width space")
            .Enum({ EnumItem(OutlineWidthSpace::World, "World", "World", "World"), EnumItem(OutlineWidthSpace::Screen, "Screen", "Screen", "Screen") })
            .VisibleIf(isOutlined);
        ENGINE_PROPERTY(t, "outlineAveragedNormals", IsOutlineAveragedNormalsEnabled, SetOutlineAveragedNormalsEnabled)
            .Label("輪郭線に平均した法線", "Outline averaged normals")
            .VisibleIf(isOutlined);
        ENGINE_PROPERTY(t, "outlineTechnique", GetOutlineTechnique, SetOutlineTechnique)
            .Label("輪郭線の描き方", "Outline technique")
            .Enum({ EnumItem(OutlineTechnique::VertexShader, "VertexShader", "VertexShader", "VertexShader"),
                EnumItem(OutlineTechnique::MeshShader, "MeshShader", "MeshShader", "MeshShader") })
            .VisibleIf(isOutlined);
        t.EndGroup();

        // 発光（Lit と Toon は基本色を掛けて足す。マスクは基本色のテクスチャがあるときだけ効く）
        t.BeginGroup("発光", "Emission");
        ENGINE_PROPERTY(t, "emissionStrength", GetEmissionStrength, SetEmissionStrength)
            .Label("発光の強さ", "Emission strength")
            .Min(0.0)
            .DragRange(0.0, kEmissionStrengthDragMax)
            .Speed(kFactorDragSpeed);
        ENGINE_PROPERTY(t, "emissionMask", GetEmissionMask, SetEmissionMask)
            .Label("発光のマスク", "Emission mask")
            .Enum({ EnumItem(EmissionMask::None, "None", "None", "None"), EnumItem(EmissionMask::BaseColorAlpha, "BaseColorAlpha", "BaseColorAlpha", "BaseColorAlpha") })
            .VisibleIf([](const Material& material) { return material.FindBaseColorTexture() != nullptr; });
        t.EndGroup();

        // 段の付いた反射と N·V のリム（印はいつも出し、値は印が true のときだけ出す）
        t.BeginGroup("反射とリム", "Specular and rim");
        const auto isSpecular = [](const Material& material) { return material.IsSpecularEnabled(); };
        const auto isRim = [](const Material& material) { return material.IsRimEnabled(); };
        ENGINE_PROPERTY(t, "specular", IsSpecularEnabled, SetSpecularEnabled).Label("反射", "Specular");
        ENGINE_PROPERTY(t, "specularColor", GetSpecularColor, SetSpecularColor).Label("反射の色", "Specular color").Color().VisibleIf(isSpecular);
        ENGINE_PROPERTY(t, "specularPower", GetSpecularPower, SetSpecularPower)
            .Label("反射の強さ", "Specular power")
            .Min(0.0)
            .DragRange(0.0, kSpecularPowerDragMax)
            .Speed(kSpecularPowerDragSpeed)
            .VisibleIf(isSpecular);
        ENGINE_PROPERTY(t, "specularSoftness", GetSpecularSoftness, SetSpecularSoftness)
            .Label("反射のやわらかさ", "Specular softness")
            .Range(0.0, 1.0)
            .Speed(kFactorDragSpeed)
            .VisibleIf(isSpecular);
        ENGINE_PROPERTY(t, "rim", IsRimEnabled, SetRimEnabled).Label("リム", "Rim");
        ENGINE_PROPERTY(t, "rimColor", GetRimColor, SetRimColor).Label("リムの色", "Rim color").Color().VisibleIf(isRim);
        ENGINE_PROPERTY(t, "rimPower", GetRimPower, SetRimPower)
            .Label("リムの鋭さ", "Rim power")
            .MinExclusive(0.0)
            .DragRange(kRimPowerDragMin, kRimPowerDragMax)
            .Speed(kFactorDragSpeed)
            .VisibleIf(isRim);
        ENGINE_PROPERTY(t, "rimSoftness", GetRimSoftness, SetRimSoftness).Label("リムのやわらかさ", "Rim softness").Range(0.0, 1.0).Speed(kFactorDragSpeed).VisibleIf(isRim);
        t.EndGroup();

        // PBR の欄（PBR の欄を読むシェーダーの物だけ出す。法線マップと発光は MToon も読む（9m4）。データの絵は "?data" の参照で書く）
        t.BeginGroup("PBR", "PBR");
        const auto isPbr = [](const Material& material) { return material.IsPbrShading(); };
        const auto isPbrOrMToon = [](const Material& material) { return material.IsPbrShading() || material.IsMToonShading(); };
        ENGINE_PROPERTY(t, "metallic", GetMetallic, SetMetallic).Label("金属", "Metallic").Range(0.0, 1.0).Speed(kFactorDragSpeed).VisibleIf(isPbr);
        ENGINE_PROPERTY(t, "roughness", GetRoughness, SetRoughness).Label("粗さ", "Roughness").Range(0.0, 1.0).Speed(kFactorDragSpeed).VisibleIf(isPbr);
        t.Property("normalTexture", &MaterialFieldAccess::GetNormalTexture, &Material::SetNormalTexture).Label("法線マップ", "Normal map").Code("SetNormalTexture").VisibleIf(isPbrOrMToon);
        ENGINE_PROPERTY(t, "normalScale", GetNormalScale, SetNormalScale)
            .Label("法線の強さ", "Normal scale")
            .DragRange(kNormalScaleDragMin, kNormalScaleDragMax)
            .Speed(kFactorDragSpeed)
            .VisibleIf(isPbrOrMToon);
        t.Property("metallicRoughnessTexture", &MaterialFieldAccess::GetMetallicRoughnessTexture, &Material::SetMetallicRoughnessTexture)
            .Label("金属と粗さのテクスチャ", "Metallic-roughness texture")
            .Code("SetMetallicRoughnessTexture")
            .VisibleIf(isPbr);
        t.Property("occlusionTexture", &MaterialFieldAccess::GetOcclusionTexture, &Material::SetOcclusionTexture).Label("遮蔽のテクスチャ", "Occlusion texture").Code("SetOcclusionTexture").VisibleIf(isPbr);
        ENGINE_PROPERTY(t, "occlusionStrength", GetOcclusionStrength, SetOcclusionStrength).Label("遮蔽の強さ", "Occlusion strength").Range(0.0, 1.0).Speed(kFactorDragSpeed).VisibleIf(isPbr);
        ENGINE_PROPERTY(t, "emissiveColor", GetEmissiveColor, SetEmissiveColor).Label("発光の色", "Emissive color").Color().Min(0.0).VisibleIf(isPbrOrMToon);
        t.Property("emissiveTexture", &MaterialFieldAccess::GetEmissiveTexture, &Material::SetEmissiveTexture).Label("発光のテクスチャ", "Emissive texture").Code("SetEmissiveTexture").VisibleIf(isPbrOrMToon);
        t.EndGroup();

        // MToon の欄（MToon のシェーダーの物だけ出す。9m4。陰の色の絵はトゥーンのテクスチャ、マットキャップはスフィアのテクスチャの行）
        t.BeginGroup("MToon", "MToon");
        const auto isMToon = [](const Material& material) { return material.IsMToonShading(); };
        ENGINE_PROPERTY(t, "mtoonFormula", GetMToonFormula, SetMToonFormula)
            .Label("MToon の式の版", "MToon formula")
            .Enum({ EnumItem(MToonFormula::Vrm0, "Vrm0", "VRM 0.x", "VRM 0.x"), EnumItem(MToonFormula::Vrm1, "Vrm1", "VRM 1.0", "VRM 1.0") })
            .VisibleIf(isMToon);
        ENGINE_PROPERTY(t, "shadeColor", GetShadeColor, SetShadeColor).Label("陰の色", "Shade color").Color().VisibleIf(isMToon);
        ENGINE_PROPERTY(t, "shadeShift", GetShadeShift, SetShadeShift).Label("陰の境目のずれ", "Shade shift").Range(-1.0, 1.0).Speed(kFactorDragSpeed).VisibleIf(isMToon);
        ENGINE_PROPERTY(t, "shadeToony", GetShadeToony, SetShadeToony).Label("陰の境目の硬さ", "Shade toony").Range(0.0, 1.0).Speed(kFactorDragSpeed).VisibleIf(isMToon);
        ENGINE_PROPERTY(t, "indirectLightIntensity", GetIndirectLightIntensity, SetIndirectLightIntensity)
            .Label("環境の光の向き", "Indirect light intensity")
            .Range(0.0, 1.0)
            .Speed(kFactorDragSpeed)
            .VisibleIf(isMToon);
        ENGINE_PROPERTY(t, "outlineLightingMix", GetOutlineLightingMix, SetOutlineLightingMix)
            .Label("輪郭線の光の混ぜ", "Outline lighting mix")
            .Range(0.0, 1.0)
            .Speed(kFactorDragSpeed)
            .VisibleIf(isMToon);
        t.EndGroup();

        // 岩肌の欄（三平面・苔・濡れ。9e2n の続きの岩 R2。Pbr のシェーダーの物だけ出す）
        t.BeginGroup("岩肌（三平面・苔・濡れ）", "Rock surface (triplanar, moss, wet)");
        ENGINE_PROPERTY(t, "triplanarTileSize", GetTriplanarTileSize, SetTriplanar)
            .Label("三平面の絵の大きさ（0 で UV）", "Triplanar tile size (0 = UV)")
            .Min(0.0)
            .DragRange(0.0, kTriplanarTileDragMax)
            .Speed(kFactorDragSpeed)
            .VisibleIf(isPbr);
        t.Property("mossAmount", [](const Material& material) { return material.GetMoss().m_amount; }, [](Material& material, float value) { material.SetMossAmount(value); }).Label("苔の量", "Moss amount").Code("SetMossAmount({mossAmount})").Range(0.0, 1.0).Speed(kFactorDragSpeed).VisibleIf(isPbr);
        t.Property("mossColor", [](const Material& material) { return material.GetMoss().m_color; }, [](Material& material, const Vector3& value) { material.SetMossColor(value); }).Label("苔の色", "Moss color").Code("SetMossColor({mossColor})").Color().VisibleIf(isPbr);
        t.Property("mossRoughness", [](const Material& material) { return material.GetMoss().m_roughness; }, [](Material& material, float value) { material.SetMossRoughness(value); }).Label("苔の粗さ", "Moss roughness").Code("SetMossRoughness({mossRoughness})").Range(0.0, 1.0).Speed(kFactorDragSpeed).VisibleIf(isPbr);
        t.Property("mossUpStart", [](const Material& material) { return material.GetMoss().m_upStart; }, [](Material& material, float value) { material.SetMossUpStart(value); }).Label("苔の始まりの上向き", "Moss up start").Code("SetMossUpStart({mossUpStart})").Range(-1.0, 1.0).Speed(kFactorDragSpeed).VisibleIf(isPbr);
        t.Property("mossUpFull", [](const Material& material) { return material.GetMoss().m_upFull; }, [](Material& material, float value) { material.SetMossUpFull(value); }).Label("苔が全部の上向き", "Moss up full").Code("SetMossUpFull({mossUpFull})").Range(-1.0, 1.0).Speed(kFactorDragSpeed).VisibleIf(isPbr);
        t.Property("mossNoiseScale", [](const Material& material) { return material.GetMoss().m_noiseScale; }, [](Material& material, float value) { material.SetMossNoiseScale(value); }).Label("苔のむらの大きさ", "Moss noise scale").Code("SetMossNoiseScale({mossNoiseScale})").MinExclusive(0.0).DragRange(0.05, 10.0).Speed(kFactorDragSpeed).VisibleIf(isPbr);
        t.Property("mossNoiseStrength", [](const Material& material) { return material.GetMoss().m_noiseStrength; }, [](Material& material, float value) { material.SetMossNoiseStrength(value); }).Label("苔のむらの強さ", "Moss noise strength").Code("SetMossNoiseStrength({mossNoiseStrength})").Range(0.0, 1.0).Speed(kFactorDragSpeed).VisibleIf(isPbr);
        t.Property("mossTexture", &MaterialFieldAccess::GetMossTexture, &Material::SetMossTexture).Label("苔のテクスチャ", "Moss texture").Code("SetMossTexture").VisibleIf(isPbr);
        ENGINE_PROPERTY(t, "wetBelow", IsWetBelowEnabled, SetWetBelowEnabled).Label("下を濡らす", "Wet below").VisibleIf(isPbr);
        const auto isWet = [](const Material& material) { return material.IsPbrShading() && material.IsWetBelowEnabled(); };
        ENGINE_PROPERTY(t, "wetBelowHeight", GetWetBelowHeight, SetWetBelowHeight).Label("濡れる高さ", "Wet below height").Speed(kFactorDragSpeed).VisibleIf(isWet);
        ENGINE_PROPERTY(t, "wetFade", GetWetFade, SetWetFade).Label("濡れの帯の幅", "Wet fade").MinExclusive(0.0).DragRange(0.01, 5.0).Speed(kFactorDragSpeed).VisibleIf(isWet);
        t.EndGroup();

        // 濡れたときの見え方（Wetness の Component で濡れた物に効く。Pbr・Lit・Toon のどのシェーダーにも出す。濡れの仕組みの wt0）
        t.BeginGroup("濡れたときの見え方", "Wet response");
        t.Property("wetPorosity", [](const Material& material) { return material.GetWetnessResponse().m_porosity; }, [](Material& material, float value) { material.SetWetPorosity(value); }).Label("吸い込み", "Porosity").Code("SetWetPorosity({wetPorosity})").Range(0.0, 1.0).Speed(kFactorDragSpeed);
        t.Property("wetRoughness", [](const Material& material) { return material.GetWetnessResponse().m_wetRoughness; }, [](Material& material, float value) { material.SetWetRoughness(value); }).Label("濡れの粗さ", "Wet roughness").Code("SetWetRoughness({wetRoughness})").Range(0.0, 1.0).Speed(kFactorDragSpeed);
        t.Property("wetPuddle", [](const Material& material) { return material.GetWetnessResponse().m_puddle; }, [](Material& material, float value) { material.SetWetPuddle(value); }).Label("くぼみの水", "Puddle").Code("SetWetPuddle({wetPuddle})").Range(0.0, 1.0).Speed(kFactorDragSpeed).VisibleIf(isPbr);
        t.Property("wetStreak", [](const Material& material) { return material.GetWetnessResponse().m_streak; }, [](Material& material, float value) { material.SetWetStreak(value); }).Label("筋と水滴", "Streaks").Code("SetWetStreak({wetStreak})").Range(0.0, 1.0).Speed(kFactorDragSpeed);
        t.EndGroup();

        // Game のシェーダーが自由に使う値（g_custom。標準のシェーダーは、地形と草木のほかは読まない）
        t.BeginGroup("Game のシェーダーの値", "Game shader values");
        static_assert(kMaterialCustomParameterCount == 4, "MakeMaterialFields lists custom0 to custom3.");
        AddCustomParameterField<0>(t, "custom0", "値 0");
        AddCustomParameterField<1>(t, "custom1", "値 1");
        AddCustomParameterField<2>(t, "custom2", "値 2");
        AddCustomParameterField<3>(t, "custom3", "値 3");
        t.EndGroup();
        return list;
    }

    const FieldList& GetMaterialFields() {
        static const FieldList fields = MakeMaterialFields();
        return fields;
    }
} // namespace Engine
