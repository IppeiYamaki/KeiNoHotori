#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>

#include "Engine/Graphics/OutlineTechnique.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    class MaterialRuntimeWriter;
    class Shader;
    class Texture;
    struct MaterialRuntimeToken;

    /// @brief Game のシェーダーが自由に使う値（Material::SetCustomParameter。MaterialCB の g_custom）の数。HLSL の MATERIAL_CUSTOM_PARAMETER_COUNT（Common.hlsli）と
    ///        同じ値にする（正本はここ。ShaderConstants.h の static_assert が合わせる。8h）。
    inline constexpr std::size_t kMaterialCustomParameterCount = 4;

    /// @brief 基本色（テクスチャの色 × 基本色）のアルファの使い方（Material::SetAlphaMode）。
    /// @note  基本色の A が 1 未満なら、どのモードでも混ぜて描く（透明のパス。材質のモーフやフェード）。
    ///        A が 0 以下なら、どのモードでも描かない（RenderQueue::Submit が積まない）。
    enum class AlphaMode : std::uint8_t {
        Opaque, ///< アルファで画素を捨てない（A が 1 なら不透明のパスで描く）
        Cutout, ///< アルファが切り抜きの境目（Material::GetAlphaCutoff）より小さい画素を描かない（A が 1 なら不透明のパスで描き、捨てた画素は深度も書かない）
        Blend,  ///< いつも混ぜて描く（透明のパス。深度は書かない。テクスチャのアルファが中間の値を持つもの）
    };

    /// @brief スフィア（ビュー空間の法線で読むテクスチャ）の合わせ方（Material::SetSphereMode）。PMX の材質のスフィアのモード 0〜2 と同じ値
    ///        （3 のサブテクスチャは無い）。
    /// @note  Toon と MToon のシェーダーが使う（MToon は加算だけ）。スフィアのテクスチャが無ければ、モードによらず使わない。
    enum class SphereMode : std::uint8_t {
        None,     ///< 使わない（既定）
        Multiply, ///< 色に掛ける（MMD の .sph）
        Add,      ///< 色に足す（MMD の .spa。縁の光など）
    };

    /// @brief 輪郭線の太さの空間（Material::SetOutlineWidthSpace。OutlinePass と輪郭線の頂点シェーダーが使う。9m8c）。
    enum class OutlineWidthSpace : std::uint8_t {
        World,  ///< 近くではワールドの長さ（太さ 1 で 4.6 mm）、遠くでも画面で最小のピクセル数（太さ 1 で 2 px）を保つ（既定。PMX のエッジと同じ）
        Screen, ///< 画面の高さに対する比（太さ 1 で kOutlineScreenHeightRatioPerSize。近くでも遠くでも画面の上の太さが同じ。VRM の MToon の画面の太さの形）
    };

    /// @brief 太さの空間が OutlineWidthSpace::Screen の輪郭線の、太さ 1 あたりの画面の高さに対する比（0.2%。1080 の高さで約 2 px。9m8c）。
    inline constexpr float kOutlineScreenHeightRatioPerSize = 0.002f;

    /// @brief MToon の陰の式の版（Material::SetMToonFormula。MToon のシェーダーが使う。9m8c）。
    enum class MToonFormula : std::uint8_t {
        Vrm0, ///< VRM 0.x の MToon（N·L を、ずれから lerp(1, ずれ, 硬さ) までで段にする。既定）
        Vrm1, ///< VRM 1.0 の MToon（N·L にずれを足して、−1 + 硬さ から 1 − 硬さ までで段にする）
    };

    /// @brief 発光の場所の決め方（Material::SetEmissionMask）。
    /// @note  Lit と Toon のシェーダーが使う。発光の強さ（Material::SetEmissionStrength）が 0（既定）なら、どちらでも光らない。
    enum class EmissionMask : std::uint8_t {
        None,           ///< マスクなし（材質の全体が同じ強さで光る。既定）
        BaseColorAlpha, ///< 基本色のテクスチャのアルファを強さに掛ける（模様だけを光らせる。テクスチャの無い Material は全体が光る）
    };

    /// @brief 描画に使うシェーダーと、その定数（基本色と切り抜きの境目）と、テクスチャ（基本色、トゥーン、スフィア）と、描き方（両面か、
    ///        アルファの使い方、スフィアの合わせ方）と、輪郭線（描くか、色、太さ、平均した法線）と、発光（強さ、マスク）と、段の付いた反射
    ///        （描くか、色、強さ、やわらかさ）と、N·V のリム（描くか、色、鋭さ、やわらかさ）と、Game のシェーダーが自由に使う値（g_custom。8h）と、PBR の欄（金属、粗さ、法線マップと強さ、金属と粗さ・遮蔽・発光のテクスチャ、遮蔽の強さ、発光の色、光を当てない印。9e1b）。
    /// @note  基本色のアルファが 1 未満か AlphaMode::Blend なら、透明のパスで混ぜて描く（ShouldBlend）。A が 0 以下なら描かない
    ///        （RenderQueue::Submit が積まない）。既定は片面（裏を消す）で AlphaMode::Opaque（アルファで画素を捨てない）。
    ///        トゥーンとスフィアのテクスチャと、スフィアの合わせ方は、Toon と MToon のシェーダーが使う（MToon はトゥーンの枡を陰の色の絵として読み、スフィアは加算だけ。Lit は読まない）。
    ///        輪郭線は、シェーダーによらず OutlinePass が描く（ShouldDrawOutline。既定は描かない）。
    ///        発光は、Lit と Toon のどちらのシェーダーでも、光と影の後の色に材質の色を足す（既定は強さ 0 で光らない）。
    ///        金属・粗さ・法線マップ・金属と粗さのテクスチャ・遮蔽・PBR の発光の色とテクスチャは、PBR のシェーダー（法線マップと発光は MToon も読む。StandardShader::Pbr と、ShaderDesc::m_isPbrShading の
    ///        Game のシェーダー）だけが読む。光を当てない印は、PBR と Lit と MToon が読む（9e1）。
    /// @brief 上向きの面に混ぜる苔の決め（Material::SetMoss。Pbr のシェーダーだけが読む。9e2n の続きの岩 R2）。
    struct MaterialMossSettings final {
        float m_amount = 0.0f;                          ///< 苔の量（0〜1。0 なら苔を混ぜない）
        Vector3 m_color = Vector3(0.24f, 0.33f, 0.12f); ///< 苔の色（見た目の色。0〜1。苔の絵（SetMossTexture）に掛ける）
        float m_roughness = 0.85f;                      ///< 苔の粗さ（0〜1）
        float m_upStart = 0.55f;                        ///< 苔が出始める上向きの度合い（面の法線の y。−1〜1）
        float m_upFull = 0.85f;                         ///< 苔が全部になる上向きの度合い（m_upStart より大きく 1 以下）
        float m_noiseScale = 0.8f;                      ///< 苔のむらの大きさ（m。0 より大きい）
        float m_noiseStrength = 0.6f;                   ///< 苔のむらの強さ（0〜1。0 ならむらなし）
    };

    /// @brief 濡れたときの見え方の決め（Material::SetWetnessResponse。標準の Pbr・Lit・Toon のシェーダーが、物の濡れ（Wetness の Component）に合わせて読む。
    ///        濡れの仕組みの wt0）。既定は「普通の物」の値で、置かなくても濡れる。金属の度合いの分だけ、暗さは掛からない（シェーダーが 1 − 金属を掛ける）。
    struct MaterialWetnessResponse final {
        float m_porosity = 1.0f;     ///< 吸い込み（0〜1。暗くなる度合い。布・土・木は 1、肌と樹脂は 0.3 ほど、ガラスは 0）
        float m_wetRoughness = 0.3f; ///< 濡れ 1 のときの粗さの上限（0〜1。小さいほどつやが鋭い。Lit と Toon はつやの鋭さに使う）
        float m_puddle = 0.5f;       ///< くぼみの水の強さ（0〜1。遮蔽のテクスチャの暗い所に、濡れが多いときだけ水が溜まる。Pbr のシェーダーだけ）
        float m_streak = 1.0f;       ///< 筋と水滴の強さ（0〜1。頂点の水で流れを描く物だけが読む。SurfaceWetness.hlsli の ComputeObjectStreakPatternPS。wt3）
    };

    class Material final {
    public:
        /// @param shader    使うシェーダー（共有する）
        /// @param baseColor 基本色（RGBA、0〜1。A が 1 未満なら混ぜて描き、0 以下なら描かない）
        Material(std::shared_ptr<Shader> shader, const Vector4& baseColor);

        [[nodiscard]] const Shader& GetShader() const { return *m_shader; }

        /// @brief シェーダーを替える（値とテクスチャはそのまま。並べ替えの番号は新しくする。同じ Material を持つ物すべてが、次の描画から新しいシェーダーで描く。
        ///        エンジン化の E2 ③）。
        /// @param shader 新しいシェーダー（nullptr はアサートで止め、受け付けない）
        void SetShader(std::shared_ptr<Shader> shader);
        [[nodiscard]] const Vector4& GetBaseColor() const { return m_baseColor; }
        void SetBaseColor(const Vector4& baseColor) { m_baseColor = baseColor; }

        /// @brief 基本色のアルファが 0 以下か（描かない。MMD の表情の材質のように、アルファの値で出し入れするもの）。
        [[nodiscard]] bool IsFullyTransparent() const { return m_baseColor.w <= 0.0f; }

        /// @brief 混ぜて描くか（AlphaMode::Blend か、基本色の A が 1 未満）。true なら RenderQueue::Submit が透明の列に積む。
        /// @note  A が 0 以下なら、RenderQueue::Submit はこれより先に「描かない」と決める（IsFullyTransparent）。
        [[nodiscard]] bool ShouldBlend() const { return m_alphaMode == AlphaMode::Blend || m_baseColor.w < 1.0f; }

        /// @brief 裏の面も描くか（両面。PMX の材質のフラグ bit0 と同じ意味）。既定は false（裏を消す。表は時計回り）。
        /// @param isDoubleSided true なら裏の面も描く
        /// @note  Lit と Toon は、裏の面も頂点の法線のまま陰を付ける（1 枚の板の裏は、表と同じ明るさになる）。Pbr は、裏の面で法線を裏返す（9e1b）。
        void SetDoubleSided(bool isDoubleSided) { m_isDoubleSided = isDoubleSided; }
        [[nodiscard]] bool IsDoubleSided() const { return m_isDoubleSided; }

        /// @brief アルファの使い方。既定は AlphaMode::Opaque。描くパス（不透明か透明か）は、次の RenderQueue::Submit から変わる。
        /// @param alphaMode アルファの使い方
        void SetAlphaMode(AlphaMode alphaMode) { m_alphaMode = alphaMode; }
        [[nodiscard]] AlphaMode GetAlphaMode() const { return m_alphaMode; }

        /// @brief 切り抜きの境目（0〜1。既定は 0.5）。AlphaMode::Cutout のときだけ使う。
        /// @param alphaCutoff 境目。テクスチャのアルファ × 基本色の A がこれより小さい画素を描かない（境目ちょうどの画素は描く）。
        ///                    0〜1 の外と有限でない値は、アサートで止め、受け付けない
        void SetAlphaCutoff(float alphaCutoff);
        [[nodiscard]] float GetAlphaCutoff() const { return m_alphaCutoff; }

        /// @brief 基本色のテクスチャを設定する（nullptr で外す。無いときは白として描く）。
        void SetBaseColorTexture(std::shared_ptr<Texture> texture) { m_baseColorTexture = std::move(texture); }

        /// @brief 基本色のテクスチャ（無ければ nullptr）。
        [[nodiscard]] const Texture* FindBaseColorTexture() const { return m_baseColorTexture.get(); }

        /// @brief トゥーンのテクスチャ（縦のランプ。上が光の側、下が影の側）を設定する（nullptr で外す。無いときは陰を付けない）。
        ///        Toon のシェーダーが使う。MToon のシェーダー（9m4）は、この枡を陰の色の絵（UV で読む色の絵）として読む。
        void SetToonTexture(std::shared_ptr<Texture> texture) { m_toonTexture = std::move(texture); }

        /// @brief トゥーンのテクスチャ（無ければ nullptr）。
        [[nodiscard]] const Texture* FindToonTexture() const { return m_toonTexture.get(); }

        /// @brief スフィアのテクスチャ（ビュー空間の法線で読む）を設定する（nullptr で外す。無いときは、スフィアの合わせ方によらず使わない。
        ///        中身の無い Texture（Create の前か、Create に失敗したもの）も、無いときと同じ）。Toon と MToon のシェーダーが使う。
        void SetSphereTexture(std::shared_ptr<Texture> texture) { m_sphereTexture = std::move(texture); }

        /// @brief スフィアのテクスチャ（無ければ nullptr）。
        [[nodiscard]] const Texture* FindSphereTexture() const { return m_sphereTexture.get(); }

        /// @brief スフィアの合わせ方。既定は SphereMode::None。スフィアのテクスチャがあるときだけ効く（Toon と MToon のシェーダーが使う。MToon は Add だけ）。
        /// @param sphereMode スフィアの合わせ方
        void SetSphereMode(SphereMode sphereMode) { m_sphereMode = sphereMode; }
        [[nodiscard]] SphereMode GetSphereMode() const { return m_sphereMode; }

        /// @brief 輪郭線を描くか（PMX の材質のフラグ bit4、エッジと同じ意味）。既定は false。どのシェーダーの Material にも OutlinePass が描く。
        /// @param isOutlineEnabled true なら輪郭線を描く（太さが 0、色の A が 0 以下、混ぜて描く Material では描かない。ShouldDrawOutline）
        void SetOutlineEnabled(bool isOutlineEnabled) { m_isOutlineEnabled = isOutlineEnabled; }
        [[nodiscard]] bool IsOutlineEnabled() const { return m_isOutlineEnabled; }

        /// @brief 輪郭線の色（RGBA、0〜1。PMX のエッジの色）。既定は (0, 0, 0, 1)。
        /// @param outlineColor 色。A が 0 以下なら描かず、1 未満なら後ろの色と混ぜる（基本色の A は掛けない）
        void SetOutlineColor(const Vector4& outlineColor) { m_outlineColor = outlineColor; }
        [[nodiscard]] const Vector4& GetOutlineColor() const { return m_outlineColor; }

        /// @brief 輪郭線の太さ（PMX のエッジサイズと同じ値）。既定は 1（近くではワールドで 4.6 mm、遠くでも画面で 2 px。太さの空間が Screen なら、画面の高さの 0.2%）。
        /// @param outlineSize 0 以上（0 なら描かない）。負の値と有限でない値は、アサートで止め、受け付けない
        void SetOutlineSize(float outlineSize);
        [[nodiscard]] float GetOutlineSize() const { return m_outlineSize; }

        /// @brief 輪郭線の太さの空間（既定 OutlineWidthSpace::World。Screen は、画面の上の太さを距離によらず同じにする。9m8c）。
        void SetOutlineWidthSpace(OutlineWidthSpace space) { m_outlineWidthSpace = space; }
        [[nodiscard]] OutlineWidthSpace GetOutlineWidthSpace() const { return m_outlineWidthSpace; }

        /// @brief OutlinePass が輪郭線を描くか（輪郭線が有効で、太さが 0 より大きく、色の A が 0 より大きく、混ぜて描く Material でない）。
        /// @note  混ぜて描く Material（ShouldBlend）は深度を書かないので、殻の裏がシルエットの内側に見えてしまう。そのため描かない。
        [[nodiscard]] bool ShouldDrawOutline() const { return m_isOutlineEnabled && m_outlineSize > 0.0f && m_outlineColor.w > 0.0f && !ShouldBlend(); }

        /// @brief 輪郭線の殻を、同じ位置の頂点の法線を平均した向きに押し出すか（既定 true。false なら頂点の法線で押す。MMD と同じ）。
        ///        true なら、法線の分かれる所（箱の角、髪の先、服の縁）でも殻が割れず、輪郭線がつながる（殻は、面の平面から太さの分だけ大きい形になる）。
        /// @param isEnabled true なら平均した法線で押す（Mesh::Create が作る輪郭線用の流れを使う。法線のそろった所は今と同じ）
        /// @note  大きさが一様な拡大縮小を前提にする（大きさの違う拡大縮小の物では、薄い向きの面の線が細くなる）。斜めから見る硬い辺の線は、
        ///        頂点の法線で押したときより太くなる。束は材質をまたいで作る（PMX は全部の材質が 1 本の頂点バッファを使う）ので、材質の境目の殻が
        ///        閉じるのは、境目の両側の材質が on で太さが同じときだけ（片側だけ on の境目は、すき間が小さくなるが残る）。
        void SetOutlineAveragedNormalsEnabled(bool isEnabled) { m_isOutlineAveragedNormalsEnabled = isEnabled; }
        [[nodiscard]] bool IsOutlineAveragedNormalsEnabled() const { return m_isOutlineAveragedNormalsEnabled; }

        /// @brief 輪郭線の殻の作り方（既定 OutlineTechnique::VertexShader。7b）。MeshShader なら、メッシュシェーダーのある GPU では OutlinePass が、CPU で分けた
        ///        メッシュレットをメッシュシェーダー（OutlineMS / OutlineSkinnedMS）で読んで同じ殻を作る（絵は頂点シェーダーと同じ。見本）。無い GPU では、
        ///        OutlinePass が Warn を 1 回出して頂点シェーダーで描く。
        void SetOutlineTechnique(OutlineTechnique technique) { m_outlineTechnique = technique; }
        [[nodiscard]] OutlineTechnique GetOutlineTechnique() const { return m_outlineTechnique; }

        /// @brief 発光の強さ（0 以上。既定は 0 で光らない）。足す色は 基本色 × 基本色のテクスチャの色 × 強さ（× マスク）で（Pbr は 発光の色 × 発光のテクスチャ × 強さ。SetEmissiveColor。9e1b）、Lit と Toon のどちらでも、
        ///        光と影（Toon はトゥーンも）の後の色に足す。にじむのは、足した後の色がカメラのブルームの閾値（既定 1）を超えた所だけ
        ///        （ブルームが off のカメラでは、明るくなるだけでにじまない。CameraComponent::SetBloomEnabled）。
        /// @param emissionStrength 0 以上の有限の値。負の値と有限でない値は、アサートで止め、受け付けない
        void SetEmissionStrength(float emissionStrength);
        [[nodiscard]] float GetEmissionStrength() const { return m_emissionStrength; }

        /// @brief 発光のマスク（光る場所の決め方）。既定は EmissionMask::None。
        /// @param emissionMask 発光のマスク（EmissionMask::BaseColorAlpha は、基本色のテクスチャがあるときだけ効く）
        /// @note  BaseColorAlpha のときも、テクスチャのアルファは切り抜きと透明度に使われたまま。アルファの使い方が AlphaMode::Opaque で、
        ///        基本色の A が 1 のとき（不透明のパスで描くとき）だけ、テクスチャのアルファは発光だけに効く（A が 1 未満なら、どのモードでも
        ///        透明度にも効き、光らない所が透ける）。
        void SetEmissionMask(EmissionMask emissionMask) { m_emissionMask = emissionMask; }
        [[nodiscard]] EmissionMask GetEmissionMask() const { return m_emissionMask; }

        /// @brief 段の付いた反射（スペキュラ）を足すか（既定 false）。Lit と Toon のどちらでも、光と影の後の色に、反射の色 × 光の色 × 段 を足す
        ///        （段は、Blinn-Phong の pow(N·H, 強さ) を、硬い段とやわらかい段でやわらかさに応じて切った物。光の当たらない側と影の中には出ない）。
        /// @param isEnabled true なら反射を足す（色の成分が全部 0 以下か、強さが 0 なら、true でも何も足さない）
        /// @note  加算のスフィアで反射の代わりをしている材質に on にすると、二重に光る。PMX の LoadModel は off のまま（反射色と強さは入れる）。
        void SetSpecularEnabled(bool isEnabled) { m_isSpecularEnabled = isEnabled; }
        [[nodiscard]] bool IsSpecularEnabled() const { return m_isSpecularEnabled; }

        /// @brief 反射の色（RGB。既定 (1, 1, 1)。PMX は材質の反射色）。1 を超えてもよい（ブルームが on のカメラではにじむ。インスペクターの色の欄は
        ///        0〜1 に収めるので、1 を超える色はコードで入れる。ParticleEmitter の色と同じ）。
        /// @param specularColor 色（確かめない。成分が全部 0 以下なら何も足さず、一部の成分だけが負なら、その成分は色を減らす）
        void SetSpecularColor(const Vector3& specularColor) { m_specularColor = specularColor; }
        [[nodiscard]] const Vector3& GetSpecularColor() const { return m_specularColor; }

        /// @brief 反射の強さ（Blinn-Phong の指数。大きいほど光る所が小さい。既定 30。PMX は材質の反射の強さ）。0 なら光らない。
        /// @param specularPower 0 以上の有限の値。負の値と有限でない値は、アサートで止め、受け付けない
        void SetSpecularPower(float specularPower);
        [[nodiscard]] float GetSpecularPower() const { return m_specularPower; }

        /// @brief 反射のやわらかさ（0 で硬い段、1 でなだらか。既定 0）。
        /// @param specularSoftness 0〜1 の値。範囲の外と有限でない値は、アサートで止め、受け付けない
        void SetSpecularSoftness(float specularSoftness);
        [[nodiscard]] float GetSpecularSoftness() const { return m_specularSoftness; }

        /// @brief N·V のリム（視線と面が平行に近い縁を光らせる）を足すか（既定 false）。Lit と Toon のどちらでも、光と影の後の色に、
        ///        リムの色 × 光の色 × 段 を足す（段は、pow(1 − |N·V|, 鋭さ) を、硬い段とやわらかい段でやわらかさに応じて切った物。影と光の向きは見ない）。
        /// @param isEnabled true ならリムを足す（色の成分が全部 0 以下なら、true でも何も足さない）
        /// @note  裏の面（両面の Material）も、|N·V| で表と同じに光る。
        void SetRimEnabled(bool isEnabled) { m_isRimEnabled = isEnabled; }
        [[nodiscard]] bool IsRimEnabled() const { return m_isRimEnabled; }

        /// @brief リムの色（RGB。既定 (1, 1, 1)）。1 を超えてもよい（範囲は反射の色と同じ）。
        /// @param rimColor 色（確かめない。反射の色と同じ）
        void SetRimColor(const Vector3& rimColor) { m_rimColor = rimColor; }
        [[nodiscard]] const Vector3& GetRimColor() const { return m_rimColor; }

        /// @brief リムの鋭さ（pow(1 − |N·V|, 鋭さ) の指数。大きいほど縁が細い。既定 3）。
        /// @param rimPower 0 より大きい有限の値。0 以下の値と有限でない値は、アサートで止め、受け付けない
        void SetRimPower(float rimPower);
        [[nodiscard]] float GetRimPower() const { return m_rimPower; }

        /// @brief リムのやわらかさ（0 で硬い段、1 でなだらか。既定 0.5）。
        /// @param rimSoftness 0〜1 の値。範囲の外と有限でない値は、アサートで止め、受け付けない
        void SetRimSoftness(float rimSoftness);
        [[nodiscard]] float GetRimSoftness() const { return m_rimSoftness; }

        /// @brief 金属の度合い（0〜1。既定 0 で金属でない。PBR のシェーダーだけが読む。9e1）。1 なら拡散が無く、正面の反射率が基本色になる。
        ///        金属と粗さのテクスチャがあれば、その B に掛ける（glTF の metallicFactor と同じ）。
        /// @param metallic 0〜1 の値。範囲の外と有限でない値は、アサートで止め、受け付けない
        void SetMetallic(float metallic);
        [[nodiscard]] float GetMetallic() const { return m_metallic; }

        /// @brief 粗さ（0〜1。既定 1 でいちばん粗い。PBR のシェーダーだけが読む。9e1）。小さいほど光の映り込みが小さく鋭い（シェーダーは下限で収める）。
        ///        金属と粗さのテクスチャがあれば、その G に掛ける（glTF の roughnessFactor と同じ）。
        /// @param roughness 0〜1 の値。範囲の外と有限でない値は、アサートで止め、受け付けない
        void SetRoughness(float roughness);
        [[nodiscard]] float GetRoughness() const { return m_roughness; }

        /// @brief 法線マップ（データの絵。TextureColorSpace::Data で読む。glTF の形で、緑が上。PBR と MToon のシェーダーが読む。9e1）。nullptr なら頂点の法線のまま。
        /// @param texture 法線マップ（共有する。中身の無い Texture は、無いのと同じ）
        /// @note  中身のある Texture が色の絵（TextureColorSpace::Color）なら、Warn を出して受け付ける（シェーダーは sRGB の SRV で読むので、値がずれる。
        ///        金属と粗さ・遮蔽も同じ。発光は、データの絵なら Warn。9e1b のレビューの直し）。
        void SetNormalTexture(std::shared_ptr<Texture> texture);
        /// @brief 法線マップ（無ければ nullptr。借用）。
        [[nodiscard]] const Texture* FindNormalTexture() const { return m_normalTexture.get(); }

        /// @brief 法線マップの強さ（有限の値。既定 1。法線マップの XY に掛ける。glTF の normalTexture.scale と同じ。9e1）。
        /// @param normalScale 有限の値。有限でない値は、アサートで止め、受け付けない
        void SetNormalScale(float normalScale);
        [[nodiscard]] float GetNormalScale() const { return m_normalScale; }

        /// @brief 金属と粗さのテクスチャ（データの絵。G が粗さ、B が金属。glTF の形。PBR のシェーダーだけが読む。9e1）。nullptr なら白（金属と粗さの値のまま）。
        void SetMetallicRoughnessTexture(std::shared_ptr<Texture> texture);
        [[nodiscard]] const Texture* FindMetallicRoughnessTexture() const { return m_metallicRoughnessTexture.get(); }

        /// @brief 遮蔽のテクスチャ（データの絵。R を読む。glTF の occlusionTexture と同じ。環境の光にだけ掛かる。PBR のシェーダーだけが読む。9e1）。nullptr なら遮らない。
        void SetOcclusionTexture(std::shared_ptr<Texture> texture);
        [[nodiscard]] const Texture* FindOcclusionTexture() const { return m_occlusionTexture.get(); }

        /// @brief 遮蔽の強さ（0〜1。既定 1。0 なら遮らない。glTF の occlusionTexture.strength と同じ。9e1）。
        /// @param occlusionStrength 0〜1 の値。範囲の外と有限でない値は、アサートで止め、受け付けない
        void SetOcclusionStrength(float occlusionStrength);
        [[nodiscard]] float GetOcclusionStrength() const { return m_occlusionStrength; }

        /// @brief PBR の発光の色（見た目の色。既定 (1, 1, 1)。9e1）。PBR と MToon のシェーダーは、発光の色 × 発光のテクスチャ × 発光の強さ（SetEmissionStrength）を足す
        ///        （基本色は掛けない。Lit と Toon の発光は今までどおり基本色を掛け、この色を読まない）。
        /// @param emissiveColor 0 以上の有限の色（負の成分と有限でない成分は、アサートで止め、受け付けない）
        void SetEmissiveColor(const Vector3& emissiveColor);
        [[nodiscard]] const Vector3& GetEmissiveColor() const { return m_emissiveColor; }

        /// @brief PBR の発光のテクスチャ（色の絵。glTF の emissiveTexture と同じ。PBR と MToon のシェーダーが読む。9e1）。nullptr なら白。
        void SetEmissiveTexture(std::shared_ptr<Texture> texture);
        [[nodiscard]] const Texture* FindEmissiveTexture() const { return m_emissiveTexture.get(); }

        /// @brief 光を当てない印（既定 false。9e1）。true なら、PBR と Lit と MToon のシェーダーは、基本色 × テクスチャをそのまま出す（光、影、反射、環境の光を当てない。
        ///        glTF の KHR_materials_unlit と同じ）。発光も足さない。Toon は読まない。
        void SetUnlit(bool isUnlit) { m_isUnlit = isUnlit; }
        [[nodiscard]] bool IsUnlit() const { return m_isUnlit; }

        /// @brief 絵（基本色、法線マップ、金属と粗さ、遮蔽、苔）を、UV でなくワールドの位置と法線で三平面に貼る（9e2n の続きの岩 R2。Pbr のシェーダーだけが読む）。
        /// @param tileSize 絵 1 枚ぶんの大きさ（m。0 なら UV で貼る（既定）。負と有限でない値は、アサートで止め、受け付けない）
        /// @note  手続きの岩など、UV の無い形や、大きさの違う物に同じ絵を同じ細かさで貼るとき。法線マップは貼り方ごとに向きを直して混ぜる。
        void SetTriplanar(float tileSize);
        [[nodiscard]] float GetTriplanarTileSize() const { return m_triplanarTileSize; }

        /// @brief 上向きの面に苔を混ぜる（基本色・粗さ・金属を苔の値へ寄せ、法線を少しならす。量は上向きの度合いとワールドの空間のむら。岩 R2）。
        /// @param settings 決め（量 0 なら苔なし（既定）。範囲の外と有限でない値は、アサートで止め、受け付けない）
        void SetMoss(const MaterialMossSettings& settings);
        [[nodiscard]] const MaterialMossSettings& GetMoss() const { return m_moss; }
        /// @brief 苔の決めの 1 つの値を書く（欄の表が使う。範囲は MaterialMossSettings。外の値は、アサートで止め、受け付けない）。
        void SetMossAmount(float amount);
        void SetMossColor(const Vector3& color);
        void SetMossRoughness(float roughness);
        void SetMossUpStart(float upStart);
        void SetMossUpFull(float upFull);
        void SetMossNoiseScale(float noiseScale);
        void SetMossNoiseStrength(float noiseStrength);

        /// @brief 苔の基本色のテクスチャ（色の絵。三平面で貼る（三平面でない Material は、絵 1 枚 1 m の大きさで貼る）。苔の色を掛ける。岩 R2）。nullptr なら苔の色だけ。
        void SetMossTexture(std::shared_ptr<Texture> texture);
        [[nodiscard]] const Texture* FindMossTexture() const { return m_mossTexture.get(); }

        /// @brief ワールドの高さ worldY より下を濡れた色にする（基本色を暗く、粗さを下げる。地形の濡れと同じ値。上へ fade の帯で 0 になる。岩 R2）。
        /// @param worldY 全部濡れる高さ（m。有限の値）
        /// @param fade   濡れが 0 になるまでの、上への帯の幅（m。0 より大きい有限の値）
        void SetWetBelow(float worldY, float fade);
        /// @brief 濡れを外す（既定）。
        void ClearWetBelow() { m_isWetBelowEnabled = false; }
        /// @brief 濡れの印と値を 1 つずつ書く（欄の表が使う）。
        void SetWetBelowEnabled(bool isEnabled) { m_isWetBelowEnabled = isEnabled; }
        void SetWetBelowHeight(float worldY);
        void SetWetFade(float fade);
        [[nodiscard]] bool IsWetBelowEnabled() const { return m_isWetBelowEnabled; }
        [[nodiscard]] float GetWetBelowHeight() const { return m_wetBelowHeight; }
        [[nodiscard]] float GetWetFade() const { return m_wetFade; }

        /// @brief 濡れたときの見え方を書く（範囲は MaterialWetnessResponse。外の値は、アサートで止め、受け付けない。濡れの仕組みの wt0）。
        void SetWetnessResponse(const MaterialWetnessResponse& response);
        [[nodiscard]] const MaterialWetnessResponse& GetWetnessResponse() const { return m_wetnessResponse; }
        /// @brief 濡れの見え方の 1 つの値を書く（欄の表が使う。範囲は MaterialWetnessResponse）。
        void SetWetPorosity(float porosity);
        void SetWetRoughness(float roughness);
        void SetWetPuddle(float puddle);
        void SetWetStreak(float streak);

        /// @brief この Material のシェーダーが、PBR の欄（金属、粗さ、法線マップ、遮蔽、発光の色）を読むか（Shader::IsPbrShading。インスペクターと LoadModel が見る。9e1）。
        [[nodiscard]] bool IsPbrShading() const;

        /// @brief MToon の陰の色（見た目の色。MToon のシェーダーだけが読む。陰の色の絵はトゥーンのテクスチャ（SetToonTexture）に置く。既定は MToon の既定の値。9m4）。
        /// @param shadeColor 0 以上の有限の色（負の成分と有限でない成分は、アサートで止め、受け付けない）
        void SetShadeColor(const Vector3& shadeColor);
        [[nodiscard]] const Vector3& GetShadeColor() const { return m_shadeColor; }

        /// @brief MToon の陰の境目のずれ（9m4）。
        /// @param shadeShift −1〜1（範囲の外は、アサートで止め、受け付けない）
        void SetShadeShift(float shadeShift);
        [[nodiscard]] float GetShadeShift() const { return m_shadeShift; }

        /// @brief MToon の陰の境目の硬さ（9m4）。
        /// @param shadeToony 0〜1。1 で段（範囲の外は、アサートで止め、受け付けない）
        void SetShadeToony(float shadeToony);
        [[nodiscard]] float GetShadeToony() const { return m_shadeToony; }

        /// @brief MToon の環境の光の向きの強さ（9m4）。
        /// @param intensity 0〜1。0 で上と下の平均、1 で法線の向き（範囲の外は、アサートで止め、受け付けない）
        void SetIndirectLightIntensity(float intensity);
        [[nodiscard]] float GetIndirectLightIntensity() const { return m_indirectLightIntensity; }

        /// @brief 輪郭線の色を光と混ぜる割合（既定 0 で決めた色のまま。1 で色 × 光の色と環境光。どのシェーダーの輪郭線でも効く。9m4）。
        /// @param mix 0〜1（範囲の外は、アサートで止め、受け付けない）
        void SetOutlineLightingMix(float mix);
        [[nodiscard]] float GetOutlineLightingMix() const { return m_outlineLightingMix; }

        /// @brief MToon の陰の式の版（既定 MToonFormula::Vrm0。VRM 1.0 の材質は Vrm1。MToon のシェーダーだけが読む。9m8c）。
        void SetMToonFormula(MToonFormula formula) { m_mtoonFormula = formula; }
        [[nodiscard]] MToonFormula GetMToonFormula() const { return m_mtoonFormula; }

        /// @brief この Material のシェーダーが、MToon の欄（陰の色、境目、環境の光の向き）を読むか（Shader::IsMToonShading。9m4）。
        [[nodiscard]] bool IsMToonShading() const;

        /// @brief Game のシェーダー（AssetManager::LoadShader）が自由に使う値を書く（MaterialCB の g_custom[index]。既定は全部 0。8h）。
        /// @note  標準のシェーダーで読むのは、地形（StandardShader::Terrain。絵を置いた TerrainComponent が、描く間だけ地形の値を使う。この欄の値は変えない）と、草木
        ///        （VegetationPass が、描くときの写しの 0 番と 1 番の x だけを上書きする。Material の値は変えない）だけ（9e2n）。ほかの標準のシェーダーは読まない。
        /// @param index 0 以上 kMaterialCustomParameterCount 未満（外の番号は、アサートで止め、受け付けない）
        /// @param value 値（意味は Game のシェーダーが決める。有限でない成分を含む値は、アサートで止め、受け付けない）
        void SetCustomParameter(std::size_t index, const Vector4& value);

        /// @brief Game のシェーダーが自由に使う値（SetCustomParameter で書いた物。外の番号は、アサートで止め、最後の値を返す）。
        [[nodiscard]] const Vector4& GetCustomParameter(std::size_t index) const;

        /// @brief Game のシェーダーが自由に使う値の全部（SetCustomParameter で書いた、編集して保存する値。kMaterialCustomParameterCount 個）。
        ///        描くときは、部品が書いた値もある GetDrawCustomParameters を使う。
        [[nodiscard]] std::span<const Vector4, kMaterialCustomParameterCount> GetCustomParameters() const { return m_customParameters; }

        /// @brief 描くときに使う、Game のシェーダーが自由に使う値の全部（描く部品が MaterialCB に写す）。
        /// @note  部品が書いた事の無い欄は編集の値、部品（MaterialRuntimeWriter）が使っている欄は部品の値、その部品が手放したか壊れた欄は、
        ///        次の部品が書くまで 0（手放した GPU の資源の番号を使わない）。部品が使っている間は、編集の値を変えても描く値は変わらない。
        ///        部品の値を書くのも手放すのも、主のスレッドの、描き始める前か描き終えた後だけ（描く間は、影を記録するスレッドも同時に読む）。
        [[nodiscard]] std::array<Vector4, kMaterialCustomParameterCount> GetDrawCustomParameters() const;

        /// @brief シェーダーだけを替えた写しを作る（値とテクスチャは同じ物を共有し、並べ替えの番号は新しくする。8h）。
        /// @param shader 写しのシェーダー（nullptr はアサート。Game のシェーダー（AssetManager::LoadShader）を渡すと、元の Material の値のまま、そのシェーダーで描く）
        /// @return 写し（部品が描く間だけ書く値は写さない。元の Material とは別の物。写した後に片方の値を直しても、もう片方は変わらない。テクスチャは同じ物を指す）
        [[nodiscard]] std::shared_ptr<Material> CloneWithShader(std::shared_ptr<Shader> shader) const;

        /// @brief 並べ替えのキーに使う、マテリアルごとに違う番号。
        [[nodiscard]] std::uint32_t GetId() const { return m_id; }

    private:
        friend class MaterialRuntimeWriter;

        /// @brief 部品が描く間だけ書く値（保存しない。編集の値とは別に持つ）。
        /// @note  Material を写して作った物には移さない（新しい物は、どの欄も部品が書いた事が無い）。代入では、代入される側の物を残す
        ///        （その Material を使っている部品は変わらないため）。Material の写しと代入は既定のままで、この型だけがこの決まりを持つ。
        struct RuntimeParameters final {
            RuntimeParameters() = default;
            ~RuntimeParameters() = default;
            RuntimeParameters(const RuntimeParameters&) noexcept {}
            RuntimeParameters(RuntimeParameters&&) noexcept {}
            RuntimeParameters& operator=(const RuntimeParameters&) noexcept { return *this; }
            RuntimeParameters& operator=(RuntimeParameters&&) noexcept { return *this; }

            std::array<Vector4, kMaterialCustomParameterCount> m_values{};
            std::array<std::weak_ptr<const MaterialRuntimeToken>, kMaterialCustomParameterCount> m_owners{}; ///< 最後に書いた部品のしるし（手放したら空）
            std::uint32_t m_usedBits = 0; ///< 部品が書いた事のある欄（手放した後も立てたまま。ビット n = 欄 n）
        };

        friend struct MaterialFieldAccess; ///< 欄の表（Engine/Scene/Reflection/MaterialFields.cpp）が、共有のポインタ（シェーダーとテクスチャ）を読む（エンジン化の E2 ③）

        std::shared_ptr<Shader> m_shader;
        Vector4 m_baseColor;
        std::shared_ptr<Texture> m_baseColorTexture; ///< 共有する（AssetManager のキャッシュは weak_ptr）
        std::uint32_t m_id = 0;
        bool m_isDoubleSided = false;
        AlphaMode m_alphaMode = AlphaMode::Opaque;
        float m_alphaCutoff = 0.5f;
        std::shared_ptr<Texture> m_toonTexture;   ///< 共有する（AssetManager のキャッシュは weak_ptr）
        std::shared_ptr<Texture> m_sphereTexture; ///< 共有する（AssetManager のキャッシュは weak_ptr）
        SphereMode m_sphereMode = SphereMode::None;
        bool m_isOutlineEnabled = false;
        Vector4 m_outlineColor = { 0.0f, 0.0f, 0.0f, 1.0f };
        float m_outlineSize = 1.0f;
        OutlineWidthSpace m_outlineWidthSpace = OutlineWidthSpace::World; ///< 輪郭線の太さの空間（9m8c）
        bool m_isOutlineAveragedNormalsEnabled = true;
        OutlineTechnique m_outlineTechnique = OutlineTechnique::VertexShader;
        float m_emissionStrength = 0.0f;
        EmissionMask m_emissionMask = EmissionMask::None;
        bool m_isSpecularEnabled = false;
        Vector3 m_specularColor{ 1.0f, 1.0f, 1.0f };
        float m_specularPower = 30.0f;
        float m_specularSoftness = 0.0f;
        bool m_isRimEnabled = false;
        Vector3 m_rimColor{ 1.0f, 1.0f, 1.0f };
        float m_rimPower = 3.0f;
        float m_rimSoftness = 0.5f;
        float m_metallic = 0.0f;                                                 ///< 金属の度合い（9e1）
        float m_roughness = 1.0f;                                                ///< 粗さ（9e1）
        std::shared_ptr<Texture> m_normalTexture;                                ///< 法線マップ（共有する。9e1）
        float m_normalScale = 1.0f;                                              ///< 法線マップの強さ（9e1）
        std::shared_ptr<Texture> m_metallicRoughnessTexture;                     ///< 金属と粗さのテクスチャ（共有する。9e1）
        std::shared_ptr<Texture> m_occlusionTexture;                             ///< 遮蔽のテクスチャ（共有する。9e1）
        float m_occlusionStrength = 1.0f;                                        ///< 遮蔽の強さ（9e1）
        Vector3 m_emissiveColor{ 1.0f, 1.0f, 1.0f };                             ///< PBR の発光の色（見た目の色。9e1）
        std::shared_ptr<Texture> m_emissiveTexture;                              ///< PBR の発光のテクスチャ（共有する。9e1）
        bool m_isUnlit = false;                                                  ///< 光を当てない印（9e1）
        Vector3 m_shadeColor{ 0.97f, 0.81f, 0.86f };                             ///< MToon の陰の色（見た目の色。9m4）
        float m_shadeShift = 0.0f;                                               ///< MToon の陰の境目のずれ（9m4）
        float m_shadeToony = 0.9f;                                               ///< MToon の陰の境目の硬さ（9m4）
        float m_indirectLightIntensity = 0.1f;                                   ///< MToon の環境の光の向きの強さ（9m4）
        MToonFormula m_mtoonFormula = MToonFormula::Vrm0;                        ///< MToon の陰の式の版（9m8c）
        float m_outlineLightingMix = 0.0f;                                       ///< 輪郭線の色を光と混ぜる割合（9m4）
        float m_triplanarTileSize = 0.0f;                                        ///< 三平面で貼る絵 1 枚ぶんの大きさ（m。0 なら UV。岩 R2）
        MaterialMossSettings m_moss;                                             ///< 苔の決め（岩 R2）
        std::shared_ptr<Texture> m_mossTexture;                                  ///< 苔の基本色のテクスチャ（共有する。岩 R2）
        bool m_isWetBelowEnabled = false;                                        ///< 濡れの印（岩 R2）
        float m_wetBelowHeight = 0.0f;                                           ///< 全部濡れる高さ（m。岩 R2）
        float m_wetFade = 0.3f;                                                  ///< 濡れの帯の幅（m。岩 R2）
        MaterialWetnessResponse m_wetnessResponse;                               ///< 濡れたときの見え方（濡れの仕組みの wt0）
        std::array<Vector4, kMaterialCustomParameterCount> m_customParameters{}; ///< Game のシェーダーが自由に使う値（既定は全部 0。8h）
        RuntimeParameters m_runtimeParameters;                                   ///< 部品が描く間だけ書く値（MaterialRuntimeWriter）
    };

    /// @brief Component などの部品が、Material の自由に使う値（g_custom）を、描く間だけ書く物。編集の値（SetCustomParameter）は変えない。
    /// @note  GPU の資源の番号など、保存してはいけない値を書く部品が、1 つずつ持つ。Material は持たない（weak_ptr）ので、
    ///        Material が先に消えたら何もしない。同じ欄に 2 つの部品が書いたら、後から書いた方の値で描く。
    ///        手放すのは、自分が最後に書いた欄だけ。手放した欄は、次の部品が書くまで 0 で描く（Material::GetDrawCustomParameters）。
    ///        壊れるときにも手放す。持ち主は 1 つずつ違うしるしで見分ける（写しも移し替えもできない）。
    ///        使えるのは主のスレッドの、描き始める前か描き終えた後だけ。
    class MaterialRuntimeWriter final {
    public:
        MaterialRuntimeWriter();
        ~MaterialRuntimeWriter();
        MaterialRuntimeWriter(const MaterialRuntimeWriter&) = delete;
        MaterialRuntimeWriter& operator=(const MaterialRuntimeWriter&) = delete;
        MaterialRuntimeWriter(MaterialRuntimeWriter&&) = delete;
        MaterialRuntimeWriter& operator=(MaterialRuntimeWriter&&) = delete;

        /// @brief 書く Material を決める（nullptr も可）。別の Material に替えるときは、前の Material の欄を手放す。同じなら何もしない。
        void Attach(const std::shared_ptr<Material>& material);

        /// @brief 決めた Material の欄に、描く間だけの値を書き、自分の欄にする（Material が無ければ何もしない）。
        /// @param index 0 以上 kMaterialCustomParameterCount 未満（外の番号は、アサートで止め、受け付けない）
        /// @param value 値（有限でない成分を含む値は、アサートで止め、受け付けない）。受け付けなければ、欄の持ち主も値も変えない
        void Write(std::size_t index, const Vector4& value);

        /// @brief 自分が最後に書いた欄を手放し、0 で描く形にする（ほかの部品が後から書いた欄は変えない。書く Material はそのまま）。
        void Release();

    private:
        std::shared_ptr<const MaterialRuntimeToken> m_token; ///< この部品だけのしるし（持つのはこの部品だけ。Material は weak_ptr で覚える）
        std::weak_ptr<Material> m_material;
    };
} // namespace Engine
