#include "Engine/Graphics/Material.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <string_view>
#include <utility>

#include "Engine/Graphics/Shader.h"
#include "Engine/Graphics/Texture.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    /// @brief MaterialRuntimeWriter を見分けるしるし（中身は無い。shared_ptr の管理の場所で見分けるので、アドレスが使い回されても混ざらない）。
    struct MaterialRuntimeToken final {};

    namespace {
        /// @brief 自由に使う値として受け付けられるか（受け付けなければ、アサートで止める）。
        /// @note  意味は Game のシェーダーが決めるので範囲は見ないが、NaN と無限大は（閾値や色に使われて）絵を壊すので受け付けない
        [[nodiscard]] bool IsCustomParameterAcceptable(std::size_t index, const Vector4& value) {
            const bool isIndexValid = index < kMaterialCustomParameterCount;
            ENGINE_ASSERT(isIndexValid, "Custom parameter index is out of range.");
            const bool isValueFinite = std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z) && std::isfinite(value.w);
            ENGINE_ASSERT(isValueFinite, "Custom parameter must be finite.");
            return isIndexValid && isValueFinite;
        }

        /// @brief 次のマテリアルの番号（起動後は増えるだけ。CPP-OWN-005 の例外）。
        std::uint32_t NextMaterialId() {
            static std::uint32_t s_nextId = 1;
            return s_nextId++;
        }

        /// @brief PBR のテクスチャの色の空間が使い道と違えば、Warn を出す（受け付ける。nullptr と中身の無い Texture は見ない。作る前の色の空間に意味は無いため。
        ///        アサートにしないのは、Release でも知らせるためと、受け付けない形では法線マップが文も無く外れるため。9e1b のレビューの直し）。
        /// @param texture    渡されたテクスチャ
        /// @param expected   使い道の色の空間（法線マップ・金属と粗さ・遮蔽は Data、発光は Color）
        /// @param setterName 文に出す setter の名前
        void WarnIfUnexpectedColorSpace(const Texture* texture, TextureColorSpace expected, std::string_view setterName) {
            if (texture == nullptr || !texture->IsCreated() || texture->GetColorSpace() == expected) {
                return;
            }
            if (expected == TextureColorSpace::Data) {
                ENGINE_LOG_WARN(std::format("Material::{}: the texture is a color texture (TextureColorSpace::Color), but this slot reads data. The shader reads it "
                                            "through the sRGB view, so the values are wrong. Load it with TextureColorSpace::Data.",
                    setterName));
            }
            else {
                ENGINE_LOG_WARN(std::format("Material::{}: the texture is a data texture (TextureColorSpace::Data), but this slot reads a color. The shader reads the "
                                            "stored values as linear colors, so the emission is too bright. Load it with TextureColorSpace::Color.",
                    setterName));
            }
        }
    } // namespace

    Material::Material(std::shared_ptr<Shader> shader, const Vector4& baseColor)
        : m_shader(std::move(shader))
        , m_baseColor(baseColor)
        , m_id(NextMaterialId()) {
        ENGINE_ASSERT(m_shader != nullptr, "shader is null.");
    }

    void Material::SetShader(std::shared_ptr<Shader> shader) {
        ENGINE_ASSERT(shader != nullptr, "shader is null.");
        if (shader == nullptr || shader == m_shader) {
            return;
        }
        m_shader = std::move(shader);
        // 並べ替えの鍵はシェーダーと Material の番号なので、替えたら新しい番号にする（CloneWithShader と同じ）
        m_id = NextMaterialId();
    }

    void Material::SetAlphaCutoff(float alphaCutoff) {
        // 比べ方で NaN と無限大も外れる。シェーダーは境目より小さいアルファの画素を捨てるので、1 より大きいと全部が消え、負は意味が無い
        const bool isValid = alphaCutoff >= 0.0f && alphaCutoff <= 1.0f;
        ENGINE_ASSERT(isValid, "Alpha cutoff must be between 0 and 1.");
        if (isValid) {
            m_alphaCutoff = alphaCutoff;
        }
    }

    void Material::SetOutlineSize(float outlineSize) {
        // 負の太さは殻を内側へ押し込むので意味が無く、NaN と無限大は頂点の位置を壊す（比べ方で NaN も外れる）
        const bool isValid = outlineSize >= 0.0f && std::isfinite(outlineSize);
        ENGINE_ASSERT(isValid, "Outline size must be finite and not negative.");
        if (isValid) {
            m_outlineSize = outlineSize;
        }
    }

    void Material::SetEmissionStrength(float emissionStrength) {
        // 負の強さは色を引くので意味が無く、NaN と無限大は足した色（とブルーム）を壊す（比べ方で NaN も外れる）。上限は設けない
        // （強さの意味は、カメラのブルームの閾値と強さで決まる）
        const bool isValid = emissionStrength >= 0.0f && std::isfinite(emissionStrength);
        ENGINE_ASSERT(isValid, "Emission strength must be finite and not negative.");
        if (isValid) {
            m_emissionStrength = emissionStrength;
        }
    }

    void Material::SetSpecularPower(float specularPower) {
        // 負の指数は N·H の小さい所ほど光り、NaN と無限大は段を壊す（比べ方で NaN も外れる）。0 は「光らない」として受ける
        // （シェーダーは強さが 0 より大きいときだけ反射を足す。pow(0, 0) の値を選ばないため）
        const bool isValid = specularPower >= 0.0f && std::isfinite(specularPower);
        ENGINE_ASSERT(isValid, "Specular power must be finite and not negative.");
        if (isValid) {
            m_specularPower = specularPower;
        }
    }

    void Material::SetSpecularSoftness(float specularSoftness) {
        // 2 つの段を混ぜる重みなので、0〜1 の外は意味が無い（比べ方で NaN も外れる）
        const bool isValid = specularSoftness >= 0.0f && specularSoftness <= 1.0f;
        ENGINE_ASSERT(isValid, "Specular softness must be between 0 and 1.");
        if (isValid) {
            m_specularSoftness = specularSoftness;
        }
    }

    void Material::SetRimPower(float rimPower) {
        // 0 の指数は面の全体を光らせ（pow(x, 0) は 1）、負は向きが逆になる。NaN と無限大は段を壊す（比べ方で NaN も外れる）
        const bool isValid = rimPower > 0.0f && std::isfinite(rimPower);
        ENGINE_ASSERT(isValid, "Rim power must be finite and greater than 0.");
        if (isValid) {
            m_rimPower = rimPower;
        }
    }

    void Material::SetRimSoftness(float rimSoftness) {
        // 反射のやわらかさと同じ
        const bool isValid = rimSoftness >= 0.0f && rimSoftness <= 1.0f;
        ENGINE_ASSERT(isValid, "Rim softness must be between 0 and 1.");
        if (isValid) {
            m_rimSoftness = rimSoftness;
        }
    }

    void Material::SetCustomParameter(std::size_t index, const Vector4& value) {
        if (IsCustomParameterAcceptable(index, value)) {
            m_customParameters[index] = value;
        }
    }

    void Material::SetMetallic(float metallic) {
        // 0〜1 の外は意味が無い（比べ方で NaN も外れる）
        const bool isValid = metallic >= 0.0f && metallic <= 1.0f;
        ENGINE_ASSERT(isValid, "Metallic must be between 0 and 1.");
        if (isValid) {
            m_metallic = metallic;
        }
    }

    void Material::SetRoughness(float roughness) {
        const bool isValid = roughness >= 0.0f && roughness <= 1.0f;
        ENGINE_ASSERT(isValid, "Roughness must be between 0 and 1.");
        if (isValid) {
            m_roughness = roughness;
        }
    }

    void Material::SetNormalScale(float normalScale) {
        // 負の値は凹凸を逆にする（glTF も禁じていない）ので受け付け、有限でない値だけを断る
        const bool isValid = std::isfinite(normalScale);
        ENGINE_ASSERT(isValid, "Normal scale must be finite.");
        if (isValid) {
            m_normalScale = normalScale;
        }
    }

    void Material::SetOcclusionStrength(float occlusionStrength) {
        const bool isValid = occlusionStrength >= 0.0f && occlusionStrength <= 1.0f;
        ENGINE_ASSERT(isValid, "Occlusion strength must be between 0 and 1.");
        if (isValid) {
            m_occlusionStrength = occlusionStrength;
        }
    }

    void Material::SetEmissiveColor(const Vector3& emissiveColor) {
        const bool isValid = std::isfinite(emissiveColor.x) && std::isfinite(emissiveColor.y) && std::isfinite(emissiveColor.z) && emissiveColor.x >= 0.0f && emissiveColor.y >= 0.0f &&
            emissiveColor.z >= 0.0f;
        ENGINE_ASSERT(isValid, "Emissive color must be finite and not negative.");
        if (isValid) {
            m_emissiveColor = emissiveColor;
        }
    }

    void Material::SetNormalTexture(std::shared_ptr<Texture> texture) {
        WarnIfUnexpectedColorSpace(texture.get(), TextureColorSpace::Data, "SetNormalTexture");
        m_normalTexture = std::move(texture);
    }

    void Material::SetMetallicRoughnessTexture(std::shared_ptr<Texture> texture) {
        WarnIfUnexpectedColorSpace(texture.get(), TextureColorSpace::Data, "SetMetallicRoughnessTexture");
        m_metallicRoughnessTexture = std::move(texture);
    }

    void Material::SetOcclusionTexture(std::shared_ptr<Texture> texture) {
        WarnIfUnexpectedColorSpace(texture.get(), TextureColorSpace::Data, "SetOcclusionTexture");
        m_occlusionTexture = std::move(texture);
    }

    void Material::SetEmissiveTexture(std::shared_ptr<Texture> texture) {
        WarnIfUnexpectedColorSpace(texture.get(), TextureColorSpace::Color, "SetEmissiveTexture");
        m_emissiveTexture = std::move(texture);
    }

    void Material::SetTriplanar(float tileSize) {
        const bool isValid = std::isfinite(tileSize) && tileSize >= 0.0f;
        ENGINE_ASSERT(isValid, "Triplanar tile size must be 0 or more.");
        if (isValid) {
            m_triplanarTileSize = tileSize;
        }
    }

    void Material::SetMoss(const MaterialMossSettings& settings) {
        const auto isIn = [](float value, float low, float high) { return std::isfinite(value) && value >= low && value <= high; };
        const bool isValid = isIn(settings.m_amount, 0.0f, 1.0f) && isIn(settings.m_color.x, 0.0f, 1.0f) && isIn(settings.m_color.y, 0.0f, 1.0f) &&
            isIn(settings.m_color.z, 0.0f, 1.0f) && isIn(settings.m_roughness, 0.0f, 1.0f) && isIn(settings.m_upStart, -1.0f, 1.0f) &&
            isIn(settings.m_upFull, -1.0f, 1.0f) && settings.m_upFull > settings.m_upStart && std::isfinite(settings.m_noiseScale) && settings.m_noiseScale > 0.0f &&
            isIn(settings.m_noiseStrength, 0.0f, 1.0f);
        ENGINE_ASSERT(isValid, "Moss settings are out of range (amount, color, roughness and noise strength 0 to 1, up start below up full within -1 to 1, noise scale above 0).");
        if (isValid) {
            m_moss = settings;
        }
    }

    void Material::SetMossAmount(float value) {
        MaterialMossSettings settings = m_moss;
        settings.m_amount = value;
        SetMoss(settings);
    }

    void Material::SetMossColor(const Vector3& value) {
        MaterialMossSettings settings = m_moss;
        settings.m_color = value;
        SetMoss(settings);
    }

    void Material::SetMossRoughness(float value) {
        MaterialMossSettings settings = m_moss;
        settings.m_roughness = value;
        SetMoss(settings);
    }

    void Material::SetMossUpStart(float value) {
        MaterialMossSettings settings = m_moss;
        settings.m_upStart = value;
        SetMoss(settings);
    }

    void Material::SetMossUpFull(float value) {
        MaterialMossSettings settings = m_moss;
        settings.m_upFull = value;
        SetMoss(settings);
    }

    void Material::SetMossNoiseScale(float value) {
        MaterialMossSettings settings = m_moss;
        settings.m_noiseScale = value;
        SetMoss(settings);
    }

    void Material::SetMossNoiseStrength(float value) {
        MaterialMossSettings settings = m_moss;
        settings.m_noiseStrength = value;
        SetMoss(settings);
    }

    void Material::SetMossTexture(std::shared_ptr<Texture> texture) {
        WarnIfUnexpectedColorSpace(texture.get(), TextureColorSpace::Color, "SetMossTexture");
        m_mossTexture = std::move(texture);
    }

    void Material::SetWetBelow(float worldY, float fade) {
        const bool isValid = std::isfinite(worldY) && std::isfinite(fade) && fade > 0.0f;
        ENGINE_ASSERT(isValid, "Wet height must be finite and the fade must be above 0.");
        if (isValid) {
            m_isWetBelowEnabled = true;
            m_wetBelowHeight = worldY;
            m_wetFade = fade;
        }
    }

    void Material::SetWetBelowHeight(float worldY) {
        const bool isValid = std::isfinite(worldY);
        ENGINE_ASSERT(isValid, "Wet height must be finite.");
        if (isValid) {
            m_wetBelowHeight = worldY;
        }
    }

    void Material::SetWetFade(float fade) {
        const bool isValid = std::isfinite(fade) && fade > 0.0f;
        ENGINE_ASSERT(isValid, "Wet fade must be above 0.");
        if (isValid) {
            m_wetFade = fade;
        }
    }

    void Material::SetWetnessResponse(const MaterialWetnessResponse& response) {
        const auto isUnit = [](float value) { return std::isfinite(value) && value >= 0.0f && value <= 1.0f; };
        const bool isValid = isUnit(response.m_porosity) && isUnit(response.m_wetRoughness) && isUnit(response.m_puddle) && isUnit(response.m_streak);
        ENGINE_ASSERT(isValid, "Wetness response values must be within 0 to 1.");
        if (isValid) {
            m_wetnessResponse = response;
        }
    }

    void Material::SetWetPorosity(float porosity) {
        MaterialWetnessResponse response = m_wetnessResponse;
        response.m_porosity = porosity;
        SetWetnessResponse(response);
    }

    void Material::SetWetRoughness(float roughness) {
        MaterialWetnessResponse response = m_wetnessResponse;
        response.m_wetRoughness = roughness;
        SetWetnessResponse(response);
    }

    void Material::SetWetPuddle(float puddle) {
        MaterialWetnessResponse response = m_wetnessResponse;
        response.m_puddle = puddle;
        SetWetnessResponse(response);
    }

    void Material::SetWetStreak(float streak) {
        MaterialWetnessResponse response = m_wetnessResponse;
        response.m_streak = streak;
        SetWetnessResponse(response);
    }

    bool Material::IsPbrShading() const { return m_shader->IsPbrShading(); }

    bool Material::IsMToonShading() const { return m_shader->IsMToonShading(); }

    void Material::SetShadeColor(const Vector3& shadeColor) {
        const bool isValid = std::isfinite(shadeColor.x) && std::isfinite(shadeColor.y) && std::isfinite(shadeColor.z) && shadeColor.x >= 0.0f && shadeColor.y >= 0.0f &&
            shadeColor.z >= 0.0f;
        ENGINE_ASSERT(isValid, "Shade color must be finite and not negative.");
        if (isValid) {
            m_shadeColor = shadeColor;
        }
    }

    void Material::SetShadeShift(float shadeShift) {
        const bool isValid = shadeShift >= -1.0f && shadeShift <= 1.0f;
        ENGINE_ASSERT(isValid, "Shade shift must be between -1 and 1.");
        if (isValid) {
            m_shadeShift = shadeShift;
        }
    }

    void Material::SetShadeToony(float shadeToony) {
        const bool isValid = shadeToony >= 0.0f && shadeToony <= 1.0f;
        ENGINE_ASSERT(isValid, "Shade toony must be between 0 and 1.");
        if (isValid) {
            m_shadeToony = shadeToony;
        }
    }

    void Material::SetIndirectLightIntensity(float intensity) {
        const bool isValid = intensity >= 0.0f && intensity <= 1.0f;
        ENGINE_ASSERT(isValid, "Indirect light intensity must be between 0 and 1.");
        if (isValid) {
            m_indirectLightIntensity = intensity;
        }
    }

    void Material::SetOutlineLightingMix(float mix) {
        const bool isValid = mix >= 0.0f && mix <= 1.0f;
        ENGINE_ASSERT(isValid, "Outline lighting mix must be between 0 and 1.");
        if (isValid) {
            m_outlineLightingMix = mix;
        }
    }

    std::shared_ptr<Material> Material::CloneWithShader(std::shared_ptr<Shader> shader) const {
        ENGINE_ASSERT(shader != nullptr, "shader is null.");
        // 値とテクスチャ（shared_ptr）は全部写し、シェーダーと番号だけを替える（番号は並べ替えのキーなので、元と重ねない）。
        // 欄を足しても、ここを直さずに写る（欄ごとに setter を並べて写す形にしない。RuntimeParameters だけは、自分の決まりで写さない）
        auto clone = std::make_shared<Material>(*this);
        clone->m_shader = std::move(shader);
        clone->m_id = NextMaterialId();
        return clone;
    }

    const Vector4& Material::GetCustomParameter(std::size_t index) const {
        ENGINE_ASSERT(index < kMaterialCustomParameterCount, "Custom parameter index is out of range.");
        return m_customParameters[std::min(index, kMaterialCustomParameterCount - 1)];
    }

    std::array<Vector4, kMaterialCustomParameterCount> Material::GetDrawCustomParameters() const {
        std::array<Vector4, kMaterialCustomParameterCount> values = m_customParameters;
        const RuntimeParameters& runtime = m_runtimeParameters;
        if (runtime.m_usedBits == 0) {
            return values; // 部品が書いた事の無い Material（ほとんど全部）は、持ち主を調べない
        }
        for (std::size_t index = 0; index < values.size(); ++index) {
            if ((runtime.m_usedBits & (1u << index)) != 0) {
                values[index] = runtime.m_owners[index].expired() ? Vector4() : runtime.m_values[index];
            }
        }
        return values;
    }

    MaterialRuntimeWriter::MaterialRuntimeWriter() : m_token(std::make_shared<const MaterialRuntimeToken>()) {}

    MaterialRuntimeWriter::~MaterialRuntimeWriter() { Release(); }

    void MaterialRuntimeWriter::Attach(const std::shared_ptr<Material>& material) {
        if (m_material.lock() == material) {
            return;
        }
        Release();
        m_material = material;
    }

    void MaterialRuntimeWriter::Write(std::size_t index, const Vector4& value) {
        const std::shared_ptr<Material> material = m_material.lock();
        if (!IsCustomParameterAcceptable(index, value) || material == nullptr) {
            return;
        }
        Material::RuntimeParameters& runtime = material->m_runtimeParameters;
        runtime.m_values[index] = value;
        runtime.m_owners[index] = m_token;
        runtime.m_usedBits |= 1u << index;
    }

    void MaterialRuntimeWriter::Release() {
        const std::shared_ptr<Material> material = m_material.lock();
        if (material == nullptr) {
            return;
        }
        Material::RuntimeParameters& runtime = material->m_runtimeParameters;
        for (std::size_t index = 0; index < kMaterialCustomParameterCount; ++index) {
            if (runtime.m_owners[index].lock() == m_token) {
                // 使った印（m_usedBits）は残すので、編集の値には戻らず、次の部品が書くまで 0 で描く
                runtime.m_owners[index].reset();
                runtime.m_values[index] = Vector4();
            }
        }
    }
} // namespace Engine
