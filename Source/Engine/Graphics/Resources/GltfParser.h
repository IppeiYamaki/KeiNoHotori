#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Engine/Graphics/Animation/MotionClip.h"
#include "Engine/Graphics/MeshData.h"
#include "Engine/Graphics/Resources/VrmExtensions.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    /// @brief glTF の材質のアルファの使い方（alphaMode）。
    enum class GltfAlphaMode : std::uint8_t {
        Opaque, ///< OPAQUE（基本色の A は 1 にする）
        Mask,   ///< MASK（alphaCutoff で切り抜く）
        Blend,  ///< BLEND（混ぜて描く）
    };

    /// @brief glTF の材質の 1 つのテクスチャ（textures → images）の参照（9e1b）。外のファイルのパスか、埋め込みの画像の位置のどちらか（両方とも無ければ、
    ///        テクスチャ無し。読み手が読めずに諦めた参照も同じ形で、書いてあったかは m_isSpecified で分かる）。基本色のテクスチャは、前からの 2 つの欄
    ///        （GltfMaterialData::m_baseColorTexturePath と m_baseColorImage）で持つ。
    struct GltfTextureRef final {
        std::filesystem::path m_path;         ///< 外のファイルの画像（m_baseColorTexturePath と同じ決まり。無いか、埋め込みか、読めない uri なら空）
        std::optional<std::uint32_t> m_image; ///< 埋め込みの画像（GltfModelData::m_images の位置。無いか、外のファイルか、型の読めない画像なら nullopt）
        bool m_isSpecified = false;           ///< 材質の JSON にこのテクスチャが書いてあったか（source の無いテクスチャ、使えない uri、PNG と JPEG でない画像など、
                                              ///< 読めずに諦めた参照も true。発光のテクスチャを読めなかった材質を光らせないために見る。9e1b のレビューの直し）

        /// @brief 外のファイルも埋め込みの画像も無いか（テクスチャ無し）。
        [[nodiscard]] bool IsEmpty() const { return m_path.empty() && !m_image.has_value(); }
        /// @brief 書いてあったか（m_isSpecified か、パスか画像がある。手で組んだ参照は、パスか画像があれば書いてあったと見る）。
        [[nodiscard]] bool IsSpecified() const { return m_isSpecified || !IsEmpty(); }
    };

    /// @brief MToon の輪郭線の太さの形（VRM 0.x は keywordMap の MTOON_OUTLINE_WIDTH_WORLD / SCREEN、1.0 は outlineWidthMode）。
    enum class GltfMToonOutlineWidthMode : std::uint8_t {
        None,   ///< 輪郭線なし
        World,  ///< ワールドの太さ（m_outlineWidth は cm）
        Screen, ///< 画面の太さ（m_outlineWidth は画面の高さの百分率）
    };

    /// @brief VRM の MToon の材質の値（0.x は materialProperties の shader が "VRM/MToon" の材質。9 の段の 9m3 の ④。1.0 は材質の VRMC_materials_mtoon を
    ///        同じ形に写した物。9m8c）。AssetManager が、MToon のシェーダーでは同じ意味の Material の欄に（9m4）、Toon のシェーダーでは陰のランプのテクスチャ・
    ///        スフィア・リム・輪郭線に、PBR のシェーダーでは金属 0・粗さ 1・発光・法線マップに写す。
    /// @note  色は見た目の色（sRGB の値）で持つ。0.x はファイルの値のまま（推測: VRM 0.x の書き手は Unity の材質の色をガンマの空間で書く。glTF の
    ///        baseColorFactor のように線形から直さない）。1.0 は glTF の線形の値を LinearToGamma で直す。
    struct GltfMToonData final {
        Vector4 m_color{ 1.0f, 1.0f, 1.0f, 1.0f };   ///< _Color（光の当たる所の色）
        Vector3 m_shadeColor{ 0.97f, 0.81f, 0.86f }; ///< _ShadeColor（陰の色。MToon の既定の値）
        float m_shadeShift = 0.0f;                   ///< _ShadeShift（陰の境目のずれ。−1〜1）
        float m_shadeToony = 0.9f;                   ///< _ShadeToony（陰の境目の硬さ。0〜1。1 で段）
        Vector3 m_rimColor{ 0.0f, 0.0f, 0.0f };      ///< _RimColor（縁の光の色。黒なら無し）
        float m_rimFresnelPower = 1.0f;              ///< _RimFresnelPower（縁の光の鋭さ）
        Vector3 m_emissionColor{ 0.0f, 0.0f, 0.0f }; ///< _EmissionColor（発光の色）
        GltfTextureRef m_emissionTexture;            ///< _EmissionMap（色の絵）
        GltfTextureRef m_normalTexture;              ///< _BumpMap（データの絵。法線マップ）
        float m_normalScale = 1.0f;                  ///< _BumpScale
        GltfTextureRef m_sphereAddTexture;           ///< _SphereAdd（加算のマットキャップ。色の絵）
        GltfTextureRef m_shadeTexture;               ///< _ShadeTexture（陰の色の絵。色の絵。9m4）
        float m_indirectLightIntensity = 0.1f;       ///< _IndirectLightIntensity（環境の光の向きの強さ。0〜1。9m4）
        GltfMToonOutlineWidthMode m_outlineWidthMode = GltfMToonOutlineWidthMode::None;
        float m_outlineWidth = 0.0f;                      ///< _OutlineWidth（World は cm、Screen は画面の高さの百分率。0 以上）
        GltfTextureRef m_outlineWidthTexture;             ///< _OutlineWidthTexture（データの絵。読むときに R（1.0 は G）を頂点の輪郭線の倍率へ焼く。BakeMToonOutlineWidthTextures。9m4）
        Vector4 m_outlineColor{ 0.0f, 0.0f, 0.0f, 1.0f }; ///< _OutlineColor
        bool m_isOutlineColorMixed = false;               ///< _OutlineColorMode が 1（輪郭線の色を光と混ぜる。9m4）
        float m_outlineLightingMix = 1.0f;                ///< _OutlineLightingMix（0〜1。9m4）
        bool m_isDoubleSided = false;                     ///< _CullMode が 0（面を消さない）
        bool m_isVrm1 = false;                            ///< VRM 1.0 の MToon（陰を 1.0 の式で出し、輪郭線の太さの絵の G を読む。9m8c）
    };

    /// @brief glTF の材質（このフレームワークの Material に写す値。サブメッシュと同じ数と順）。
    /// @note  色の値（基本色、発光の色）は、glTF の線形の値を見た目の色（sRGB の値。LinearToGamma）に直して持つ（Material の色の欄の決まり。FW12-COL-001）。
    ///        テクスチャの色の空間は使い道で決まる（基本色と発光は色の絵、金属と粗さ・法線マップ・遮蔽はデータの絵。AssetManager が決める。9e1b）。
    struct GltfMaterialData final {
        std::string m_name;                            ///< 材質の name（UTF-8 のバイトのまま。無ければ空。サブメッシュの名前と同じ）
        Vector4 m_baseColor{ 1.0f, 1.0f, 1.0f, 1.0f }; ///< baseColorFactor の RGB を見た目の色に直したもの（LinearToGamma）と A（OPAQUE なら 1。MASK で
                                                       ///< alphaCutoff が 1 より大きければ 0 で、どの画素も描かない）
        std::filesystem::path m_baseColorTexturePath;  ///< 基本色の外のファイルの画像（uri の %XX を解いた、glTF のファイルのフォルダからの相対パス。AssetManager が
                                                       ///< Assets からのパスにして確かめる（.mtl の map_Kd と同じ）。無いか、埋め込みか、読めない uri（ルートの付いた物など。
                                                       ///< Error は出してある）なら空）
        std::optional<std::uint32_t> m_baseColorImage; ///< 基本色の埋め込みの画像（GltfModelData::m_images の位置。無いか、外のファイルか、型の読めない画像なら nullopt）
        GltfAlphaMode m_alphaMode = GltfAlphaMode::Opaque;
        float m_alphaCutoff = 0.5f;      ///< MASK の閾値（0〜1。glTF の既定の 0.5。書いてある値が 1 より大きければ 1 で、m_baseColor の A を 0 にする）
        bool m_isDoubleSided = false;    ///< doubleSided
        float m_emissionStrength = 0.0f; ///< PBR の欄を読まないシェーダー（Lit）の発光の強さ: emissiveFactor の 3 つの成分の最大 × emissiveStrength（発光の色は
                                         ///< 持てないので、基本色のまま光らせる。発光のテクスチャのある材質を光らせないかは、シェーダーの分かる AssetManager が決める。9e1b）
        // PBR の欄（9e1b。値はどの Material にも写し、テクスチャは PBR の欄を読むシェーダーで LoadModel したときだけ読む。Material の setter の範囲に収めてある）
        float m_metallic = 1.0f;                     ///< pbrMetallicRoughness.metallicFactor（0〜1 に収める。glTF の既定 1）
        float m_roughness = 1.0f;                    ///< pbrMetallicRoughness.roughnessFactor（0〜1 に収める。glTF の既定 1）
        GltfTextureRef m_metallicRoughnessTexture;   ///< pbrMetallicRoughness.metallicRoughnessTexture（データの絵。G が粗さ、B が金属）
        GltfTextureRef m_normalTexture;              ///< normalTexture（データの絵。緑が上）
        float m_normalScale = 1.0f;                  ///< normalTexture.scale（有限の値。既定 1）
        GltfTextureRef m_occlusionTexture;           ///< occlusionTexture（データの絵。R を読む）
        float m_occlusionStrength = 1.0f;            ///< occlusionTexture.strength（0〜1 に収める。既定 1）
        Vector3 m_emissiveColor{ 0.0f, 0.0f, 0.0f }; ///< emissiveFactor を見た目の色に直したもの（LinearToGamma。0〜1。glTF の既定 黒。1 を超える成分（仕様の外）が
                                                     ///< あれば、色を成分の最大で割って色合いを残し、その最大を m_emissiveStrength に掛ける）
        float m_emissiveStrength = 1.0f;             ///< KHR_materials_emissive_strength の emissiveStrength（0 以上。無ければ 1。emissiveFactor の 1 を超える成分の
                                                     ///< 最大を掛けた値。PBR の発光は 発光の色 × テクスチャ × この値）
        GltfTextureRef m_emissiveTexture;            ///< emissiveTexture（色の絵）
        bool m_isUnlit = false;                      ///< KHR_materials_unlit がある（光を当てない。Material::SetUnlit）
        std::optional<GltfMToonData> m_mtoon;        ///< VRM の MToon の値（0.x は materialProperties の shader が "VRM/MToon" の材質、1.0 は VRMC_materials_mtoon の材質だけ。9m3 の ④・9m8c。
                                                     ///< AssetManager の LoadModel が、シェーダーに合わせて Material に写す）
    };

    /// @brief glTF の埋め込みの画像（images の bufferView（.glb の BIN でも、.gltf の .bin や data: の buffer でも）か、data: の URI。PNG か JPEG の
    ///        バイトのまま）。
    struct GltfImageData final {
        std::uint32_t m_imageIndex = 0;    ///< glTF の images の番号（テクスチャのキャッシュの鍵「モデルのパス#images/番号」に使う）
        std::string m_mimeType;            ///< "image/png" か "image/jpeg"
        std::vector<std::uint8_t> m_bytes; ///< 画像のファイルのバイト
    };

    /// @brief glTF のファイルから読んだ物（このフレームワークの座標に直した形と、材質と、材質が使う埋め込みの画像）。
    struct GltfModelData final {
        MeshSourceData m_mesh;                     ///< 形（材質ごとに 1 つのサブメッシュ。最初に出た順）。骨の表を作るファイル（TryParseGltf の注）は、重みと一般の骨の表
                                                   ///< （と、targets があればモーフの表）も持つ。ほかは、ノードの行列を焼き込み、重み、骨、モーフを持たない
        std::vector<GltfMaterialData> m_materials; ///< サブメッシュと同じ数と順（材質の無いプリミティブは、白の不透明の材質）
        std::vector<GltfImageData> m_images;       ///< 材質が使う埋め込みの画像（使う物だけ。サブメッシュの順に材質を読み、初めて出た順。同じ images の番号は
                                                   ///< 1 つ。images の番号の順とは限らない）
        /// 粗い段の形（段 1 から順。名前の約束 `<名前>_LOD0`、`_LOD1`… の同じ親の下のノードを段に分けた物。DOD-2a の ⑤。m_mesh が段 0 で、どの段もサブメッシュの数と順は
        /// m_mesh と同じ（その段に無い材質は数 0）。約束に当たらないノードは全部の段に入る。骨の表を作るファイルは段に分けない（空））
        std::vector<MeshSourceData> m_lodLevels;
        std::optional<Vrm0Extension> m_vrm0; ///< VRM の拡張（extensions.VRM か extensions.VRMC_vrm のあるファイルだけ。meta、humanoid（骨の表の番号つき）、
                                             ///< 表情、揺れもの、材質の値。9m3。1.0 は 0.x の形に写し、m_isVrm1 が true。9m8a）
    };

    /// @brief glTF の外のファイル（buffers の uri の .bin）を読む口（AssetManager は、Assets からのパスにして確かめてから読む。Tests12 はメモリの表から返す）。
    /// @param uriPath   uri の %XX を解いた、glTF のファイルのフォルダからの相対パス（ルートの付いた物は渡さない）
    /// @param outBytes  ファイルの中身
    /// @param outError  読めないときの理由（TryParseGltf が、どの buffer かと一緒に Error に出す）
    /// @return 読めたら true
    using GltfExternalFileReader = std::function<bool(const std::filesystem::path& uriPath, std::string& outBytes, std::string& outError)>;

    /// @brief glTF 2.0 の .gltf か .glb のバイトから、形と材質と埋め込みの画像を読む（AssetManager の中で使う。CPU の段。どのスレッドで呼んでもよい。8f の ①）。
    /// @param bytes            ファイルの中身（先頭の 4 バイトが "glTF" なら .glb、ほかは .gltf の JSON として読む。JSON の頭の UTF-8 の BOM は TryParseJson が
    ///                         読み飛ばす）
    /// @param sourcePath       ファイルの Assets からの相対パス（ログに出す）
    /// @param readExternalFile 外の .bin を読む口（外の画像は読まず、パスだけを材質に入れる）
    /// @return 読めなければ std::nullopt（Error に、パス、どの物か（meshes[0].primitives[1] など）、理由を出す）
    /// @note  右手系の glTF を左手系に直す（OBJ と同じく、位置と法線は X の符号を変え、三角形の順を逆にする。UV は glTF も左上が原点なので変えない）。
    ///        scene（無ければ 0）の nodes の木を辿り、ノードの行列（matrix か translation / rotation / scale）を頂点に焼き込む（法線は逆転置で掛ける。
    ///        行列式が負のノードの下は、三角形の順をもう一度逆にする）。同じ mesh を 2 つのノードが指せば 2 回焼き込む。
    ///        読むのは TRIANGLES のプリミティブの POSITION、NORMAL（無ければ面ごとの法線で、面ごとに頂点を分ける）、TEXCOORD_0（無ければ (0, 0)）、indices。
    ///        材質は baseColorFactor と baseColorTexture、alphaMode と alphaCutoff、doubleSided、emissiveFactor と emissiveTexture、metallicFactor と
    ///        roughnessFactor と metallicRoughnessTexture、normalTexture（と scale）、occlusionTexture（と strength）、拡張の KHR_materials_unlit と
    ///        KHR_materials_emissive_strength（9e1b）。TANGENT と、ほかの拡張は読まない。
    ///        骨の表を作るファイル（9 の段の 9m2）: 場面に、skin のある形のノード（JOINTS_0 と WEIGHTS_0 のプリミティブ）か、targets のある形か、
    ///        アニメの曲線の的のノードがあれば、一般の骨の表（ModelSkeletonKind::General）を作る。骨は、skin の joints、skin の無い形のノード、
    ///        translation・rotation・scale の曲線の的のノードと、その先祖（場面の木の前順。親が先）。骨の名前はノードの name（空か、先に同じ名前があれば
    ///        「<name>#<ノードの番号>」）。休みの姿勢はノードの既定の値で、ワールドの一様な大きさは位置に焼く（骨の表は大きさを持たない。一様でない大きさと
    ///        鏡は Warn を 1 回）。skin の形はノードの行列を掛けず（仕様どおり）、逆バインド行列（無ければ単位）に骨の大きさを掛けて回転と移動だけにする
    ///        （回転と移動だけにならなければ Warn を 1 回。同じ骨を 2 つの skin が違う行列で指せば、最初の skin の物で Warn を 1 回）。重みは JOINTS_0 /
    ///        WEIGHTS_0（と _1）の重い 4 本で和を 1 にし、重みの無い頂点は skin の最初の joint に付ける（Warn を 1 回）。skin の無い形のノードは、今と同じく
    ///        ワールドを焼き、そのノードの骨に重み 1 で付ける。targets の POSITION の差分は、(形のノード, targets の番号) ごとの頂点モーフにする（名前は
    ///        mesh の extras.targetNames、無ければ最初のプリミティブの extras.targetNames、無ければ「target<番号>」。ファイルの中で重なる名前は
    ///        「<ノードの名前>/<名前>」。NORMAL の差分は読まない。mesh の weights（既定の重み）が 0 でなければ Warn を 1 回出して読まない）。
    ///        同じノードの中で、属性と targets の accessor が同じプリミティブ（VRoid の形）は、頂点を 1 回だけ積む。骨が kMaxSkinBones を超えれば Error を出し、
    ///        重みと骨を持たない形（ワールドを焼く）で読む。アニメは読まない（TryParseGltfMotion）。
    ///        テクスチャの texCoord が 0 でなければ Warn を 1 回出して TEXCOORD_0 で貼り、source の無いテクスチャ（拡張だけの画像）は Warn を 1 回出して、
    ///        テクスチャ無しにする。
    ///        カメラと光は読まない。
    ///        VRM 0.x（extensions.VRM のあるファイル。.vrm を AssetManager が glTF として渡す。9 の段の 9m3）: モデルの前が −Z なので、X でなく Z の符号を変えて
    ///        左手系にする（形・骨・逆バインド行列・モーフ・アニメの全部。前が +Z になる）。拡張の meta と humanoid を m_vrm0 に入れ（ReadVrm0Extension）、
    ///        meta と、読まない firstPerson と lookAt を Info に 1 行ずつ出す。VRM 1.0 で必須の人型の骨が無ければ Warn を 1 回。
    ///        表情（blendShapeMaster。9m3 の ②）は、モーフの表の後ろのグループのモーフにする（名前は VRM 1.0 の表情の名前で、0.x の name を別の名前に持つ。
    ///        bind はその mesh の targets の頂点モーフを子にし、材質の値の _Color は加算の材質モーフにする。ほかの材質の値は数を Warn に出す）。
    ///        揺れもの（secondaryAnimation。9m3 の ③）は、根の骨ごとの鎖と、根からの子孫の関節（尾は最初の子の骨の休みの位置。末端は 7 cm 先の仮の尾）と、
    ///        当たりの球の、揺れものの表（MeshSourceData::m_springBones）にする。
    ///        材質の値（materialProperties。9m3 の ④）は、shader が VRM/MToon の材質の GltfMaterialData::m_mtoon に入れる。
    ///        人型の骨の印（9m6）: VRM 0.x は humanoid の骨に、VRM でないファイルは Mixamo の名前の表で、骨の表の骨（ModelBone::m_humanoidBone）に付ける。
    ///        読むのをやめて Error にする物: sparse の accessor、bufferView の無い POSITION とインデックス（NORMAL と TEXCOORD_0 は 0 で埋める）、TRIANGLES でない
    ///        プリミティブ、extensionsRequired にある読めない拡張（Draco など。KHR_materials_unlit と KHR_materials_emissive_strength は読める）、ノードの木の輪と、
    ///        親を 2 つ持つノード、base64 でない data: の URI、ほかの形の誤り
    ///        （範囲の外を読む accessor、uri も bufferView も無い image、誤った alphaMode など）。その材質のテクスチャだけを諦めて Error を出す物（形は読む）:
    ///        外の画像の uri の誤り（ルートの付いた物、`:` や制御文字を含む物など）、PNG と JPEG でない埋め込みの画像。
    ///        要素は、数と範囲を確かめてから確保する（壊れた count で大きく確保しない）。JSON の数は float に収まる有限の値だけを読み（1e39 などは Error。
    ///        alphaCutoff だけは 0〜1 に収める）、ノードの行列を掛けて無限大になる位置も Error（8f の ②）。
    /// @brief .gltf の JSON の buffers が指す外のファイルのパスを集める（段の置き場の中身の要約に入れる。DOD-2 の ⑥）。
    /// @param text .gltf のファイルの中身
    /// @return uri の %XX を解いた、.gltf のフォルダからの相対パス（buffers の順。data: と uri の無い buffer は入れない）。JSON か uri が読めなければ std::nullopt
    [[nodiscard]] std::optional<std::vector<std::filesystem::path>> TryCollectGltfExternalBufferPaths(std::string_view text);

    [[nodiscard]] std::optional<GltfModelData> TryParseGltf(std::string_view bytes, const std::filesystem::path& sourcePath, const GltfExternalFileReader& readExternalFile);

    /// @brief glTF 2.0 の .gltf か .glb のバイトから、最初のアニメ（animations[0]）を、小数のフレームのクリップとして読む（AssetManager の LoadMotion の中で使う。
    ///        CPU の段。どのスレッドで呼んでもよい。9 の段の 9m2）。
    /// @param bytes            ファイルの中身（TryParseGltf と同じ）
    /// @param sourcePath       ファイルの Assets からの相対パス（ログに出す）
    /// @param readExternalFile 外の .bin を読む口
    /// @return 読めなければ std::nullopt（Error に、パス、どの物か、理由を出す）。アニメの無いファイルも Error
    /// @note  骨のトラックは、translation と rotation の曲線のあるノードごとに 1 本（名前は TryParseGltf の骨の名前と同じ決まり）。値は、同じファイルの
    ///        骨の表（TryParseGltf と同じ休みの姿勢）からの差（MakeBoneLocalPose）。キーの時刻は、そのノードの曲線のキーの時刻を合わせた物（1 フレームの
    ///        1/1000 秒より近い時刻は 1 つ）で、最初の曲線の最初の時刻をフレーム 0 にする（30 fps）。LINEAR は線形と Slerp、STEP は段（ノードの曲線が
    ///        全部 STEP なら段のトラック、混ざれば次のキーの少し前にも標本）、CUBICSPLINE は区間に 1/60 秒ごとの標本を置く（回転は長さ 1 に直す）。
    ///        移動には親のワールドの一様な大きさを掛ける。scale の曲線は読まない（休みの大きさと違えば Warn を 1 回）。weights の曲線は、モーフの名前の決まり
    ///        （TryParseGltf と同じ）でモーフのトラックにする。アニメが 2 つ以上なら、読まない物があることを Warn で 1 回知らせる。
    ///        骨の表に Mixamo の名前の表で人型の骨の印を付け、トラックに写し、休みの hips の高さをクリップに渡す（人型の移し。9m6）。
    ///        VRMA（根の extensions.VRMC_vrm_animation。9m8d）は、humanBones で人型の骨の印を付け、表情のノードの translation の X（0〜1 に収める）を
    ///        表情の名前のモーフのトラックにする（表情と視線のノードは骨のトラックにしない。視線は読まず、Info に 1 行）。
    [[nodiscard]] std::optional<MotionClip> TryParseGltfMotion(std::string_view bytes, const std::filesystem::path& sourcePath, const GltfExternalFileReader& readExternalFile);
} // namespace Engine
