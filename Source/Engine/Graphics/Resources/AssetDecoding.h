#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Engine/Graphics/Animation/MotionClip.h"
#include "Engine/Graphics/MeshData.h"
#include "Engine/Graphics/Resources/GltfParser.h"
#include "Engine/Graphics/Resources/ObjParser.h"
#include "Engine/Graphics/Resources/PmxParser.h"
#include "Engine/Graphics/TextureData.h"
#include "Engine/Platform/Audio/SoundClip.h"

// 資産の読み込みの CPU の段（ファイルを読んで解き、TextureData と PreparedMeshData などの値にする。8e の ①）。キャッシュと GPU と Material に触れないので、
// どのスレッドから呼んでもよい（8e の ② の裏読みの働き手が呼ぶ）。主のスレッドの GPU の段（資源を作ってキャッシュに入れる）は AssetManager が持つ。
namespace Engine {
    class ImageLoader;
    class MediaFoundationDecoder;
    class TextureCache;

    /// @brief 資産の 1 件の CPU の段の頼み（AssetManager が主のスレッドでパスを確かめて作る値。どのスレッドで読んでもよい）。
    struct AssetFileRequest final {
        std::filesystem::path m_writtenPath;  ///< Game が書いたパス（Error の文に出す）
        std::filesystem::path m_relativePath; ///< 正規化した相対パス（英字の大文字小文字は書いたまま。TryMakeAssetKey）
        std::filesystem::path m_key;          ///< キャッシュの鍵（m_relativePath の英字の A〜Z を小文字にした物）
        std::filesystem::path m_fullPath;     ///< 読むファイル（Assets のフォルダ / m_relativePath）
    };

    /// @brief PMX の材質の表（Mesh のキャッシュの項目が持ち、LoadModel が Material を作るのに使う。数 KB）。
    struct PmxMaterialTable final {
        std::filesystem::path m_folder;                    ///< .pmx のフォルダ（Assets からの相対パス。共有トゥーンの toonNN.bmp を探す）
        std::vector<std::filesystem::path> m_texturePaths; ///< テクスチャの表（PMX の番号の順。Assets からの / 区切りのパスにしたもの。空なら無し）
        std::vector<PmxMaterialData> m_materials;          ///< サブメッシュと同じ数と順（値は TryParsePmx が直してある）
    };

    /// @brief LoadModel が OBJ の .mtl から集めた材質（Mesh のキャッシュの項目が覚える。8e の ① から、2 回目の LoadModel は .mtl を読まない）。
    struct MaterialLibraryContents final {
        std::vector<MtlMaterialData> m_materials; ///< 名前の重ならない材質（先に読んだものを使う。テクスチャは Assets からの / 区切りのパスにしたもの）
        bool m_hasUnreadLibrary = false;          ///< 読めなかった .mtl がある（無い、パスの誤り、名前が UTF-8 でない、読めない・形の誤り）
    };

    /// @brief glTF の材質の表と、材質が使う埋め込みの画像（Mesh のキャッシュの項目が持ち、LoadModel が Material を作るのに使う。8f の ②）。
    /// @note  埋め込みの画像は、ファイルのバイト（PNG か JPEG のまま）で持つので、PMX の表より大きい（画像のファイルの大きさの分）。使うのは Mesh が生きている
    ///        間だけ（その間の 2 回目からの LoadModel は、ファイルを読まず、テクスチャが解放されていれば、このバイトから解き直す）。Mesh が消えた後の
    ///        LoadModel はファイルから読み直して表を作り直すので、キャッシュの項目は、Mesh が消えた次の AssetManager::Update で表を手放す（PMX の表と違い、
    ///        Finalize まで残さない。8f のレビューの直し）。
    struct GltfMaterialTable final {
        std::vector<GltfMaterialData> m_materials; ///< サブメッシュと同じ数と順（外の画像のパスは、Assets からの / 区切りのパスにしたもの。外へ出るものは LoadTexture が断る）
        std::vector<GltfImageData> m_images;       ///< 材質が使う埋め込みの画像（GltfMaterialData::m_baseColorImage と GltfTextureRef::m_image の位置。
                                                   ///< GltfModelData::m_images と同じく、材質が初めて使った順）
    };

    /// @brief glTF の材質が使う埋め込みの画像の、1 つの使い方（画像の位置と色の空間の組。9e1b）。同じ画像を色とデータの両方で使う材質があれば、2 つの組になり、
    ///        テクスチャも 2 つ作る（テクスチャのキャッシュは、パスと色の空間の組で引く）。
    struct GltfImageUse final {
        std::uint32_t m_image = 0;                                  ///< GltfMaterialTable::m_images の位置
        TextureColorSpace m_colorSpace = kDefaultTextureColorSpace; ///< 基本色と発光は Color、金属と粗さ・法線マップ・遮蔽は Data

        friend bool operator==(const GltfImageUse&, const GltfImageUse&) = default;
    };

    /// @brief 裏読みの働き手が解いた glTF の埋め込みの画像（AssetLoadResult が持つ。8f の ②）。色の空間は m_data の中（9e1b からは、使い方ごとに 1 つ）。
    struct DecodedEmbeddedImage final {
        std::uint32_t m_imageIndex = 0;    ///< glTF の images の番号（テクスチャのキャッシュの名前「モデルのパス#images/番号」に使う）
        std::optional<TextureData> m_data; ///< 読めなければ std::nullopt（Error は ImageLoader と TryPrepareTextureData か、働き手が出してある）
    };

    /// @brief glTF の材質の表が使う埋め込みの画像の使い方（画像の位置と色の空間の組）を集める（CPU の段。9e1b）。
    /// @return 重ならない組（材質の順、材質の中は基本色、金属と粗さ、法線マップ、遮蔽、発光の順に、初めて出た順）。範囲の外の位置は入れない
    /// @note  AssetManager::CreateGltfMaterials と同じ決まり（基本色と発光は色の絵、ほかはデータの絵）。発光のテクスチャは、PBR の欄を読まないシェーダーでは
    ///        使わないが、裏読みはシェーダーを知らないので集める。
    [[nodiscard]] std::vector<GltfImageUse> CollectGltfImageUses(const GltfMaterialTable& table);

    /// @brief glTF の材質の表が使う、外のファイルのデータの絵（金属と粗さ、法線マップ、遮蔽）のパスを集める（CPU の段。裏読みが TextureColorSpace::Data で頼む。9e1b）。
    /// @return Assets からの / 区切りのパス（重ならない。出てきた順。埋め込みの画像は集めない）
    [[nodiscard]] std::vector<std::filesystem::path> CollectGltfDataTexturePaths(const GltfMaterialTable& table);

    /// @brief DecodeTextureFile の結果。
    struct DecodedTexture final {
        std::optional<TextureData> m_data; ///< 読めなければ std::nullopt（画像の形の誤りは ImageLoader が、大きさの誤りは TryPrepareTextureData が Error を出してある）
        std::string m_error;               ///< 呼んだ側が出す Error の文（空なら無い。ファイルが無いとき。発生元が、Game が呼んだ関数になるように返す）
    };

    /// @brief DecodeMeshFile の結果。
    struct DecodedMesh final {
        std::vector<PreparedMeshData> m_lodLevels;                ///< glTF の名前の約束の粗い段（段 1 から順。無ければ空。DOD-2a の ⑤）
        std::optional<PreparedMeshData> m_data;                   ///< 読めなければ std::nullopt（パーサーと TryPrepareMeshData の Error は、それぞれが出してある）
        std::vector<std::string> m_materialLibraries;             ///< OBJ の mtllib の名前（書いたまま。PMX と glTF なら空）
        std::unique_ptr<PmxMaterialTable> m_pmxMaterials;         ///< PMX の材質の表（OBJ と glTF なら nullptr）
        std::shared_ptr<const GltfMaterialTable> m_gltfMaterials; ///< glTF の材質の表と埋め込みの画像（OBJ と PMX なら nullptr。キャッシュの項目と LoadModel が写さずに分け合う。8f の ②）
        std::string m_error;                                      ///< 呼んだ側が出す Error の文（空なら無い。ファイルが無い、読めないとき）
    };

    /// @brief DecodeMotionFile の結果。
    struct DecodedMotion final {
        std::optional<MotionClip> m_clip; ///< 読めなければ std::nullopt（VMD の形の誤りは TryParseVmd が Error を出してある）
        std::string m_error;              ///< 呼んだ側が出す Error の文（空なら無い）
    };

    /// @brief DecodeSoundFile の結果。
    struct DecodedSound final {
        std::optional<SoundClip> m_clip; ///< 読めなければ std::nullopt（形の誤りと解けない音は、解いた関数が Error を出してある。取り消された解きは m_error も空）
        std::string m_error;             ///< 呼んだ側が出す Error の文（空なら無い）
    };

    /// @brief Game が書いた相対パスを、正規化した相対パスとキャッシュの鍵にする（英字の A〜Z だけを小文字にする）。
    /// @param path        Game が書いたパス（Assets からの相対）
    /// @param outRelative 正規化した相対パス（英字の大文字小文字は書いたまま）
    /// @param outKey      キャッシュの鍵（outRelative の英字の A〜Z を小文字にしたもの）
    /// @return Assets の中のファイルを指す相対パスなら true（ルートの付いたもの、外へ出るもの、ファイルを指さないものは false）
    [[nodiscard]] bool TryMakeAssetKey(const std::filesystem::path& path, std::filesystem::path& outRelative, std::filesystem::path& outKey);

    /// @brief パスの区切りを / にする（Windows の lexically_normal() は \ にする。LoadModel が LoadTexture に渡すパスと、Error に出す .mtl のパスを、Game が書くパスと同じ形にする）。
    /// @param path パス
    [[nodiscard]] std::filesystem::path ToSlashSeparated(const std::filesystem::path& path);

    /// @brief 資産のファイルが無いときの Error の文（Game が書いたパスとフルパス。先頭が Assets/ なら、外すように書き添える）。
    /// @param kind        資産の種類（"texture"、"mesh"、"model"、"motion"、"sound"）
    /// @param writtenPath Game が書いたパス
    /// @param key         キャッシュの鍵（先頭が assets かを見る）
    /// @param fullPath    探したフルパス
    [[nodiscard]] std::string FormatAssetFileNotFound(std::string_view kind, const std::filesystem::path& writtenPath, const std::filesystem::path& key, const std::filesystem::path& fullPath);

    /// @brief 形のファイルとして読める拡張子か（.obj、.pmx、.gltf、.glb、.fbx、.vrm。同期の LoadMesh / LoadModel と裏読みの RequestPreload が同じ決まりで見る。8f の ②。
    ///        .fbx は 9m5、.vrm は 9m3 から）。
    /// @param key キャッシュの鍵（英字が小文字なので、.OBJ と .GLB も通る）
    [[nodiscard]] bool IsLoadableMeshExtension(const std::filesystem::path& key);

    /// @brief 形のファイルの拡張子が読めないときの Error の文（同期の LoadMesh / LoadModel と裏読みの RequestPreload が同じ文を出す。8e のレビュー C14）。
    /// @param kind        資産の種類（"mesh" か "model"）
    /// @param writtenPath Game が書いたパス
    [[nodiscard]] std::string FormatUnsupportedMeshFileType(std::string_view kind, const std::filesystem::path& writtenPath);

    /// @brief glTF の埋め込みの画像の、テクスチャのキャッシュでの名前（「モデルのパス#images/番号」。8f の ②）。
    /// @param modelPath  モデルのパス（鍵を渡せばキャッシュの鍵、正規化した相対パスを渡せば資産の窓に出す名前、Game が書いたパスを渡せば Error に出す名前になる）
    /// @param imageIndex glTF の images の番号
    /// @return 正規化したパス（区切りは \）。Game が LoadTexture に書くファイルのパスとは重ならない前提（Assets に、名前に # を含むフォルダを置かない）
    [[nodiscard]] std::filesystem::path MakeEmbeddedImagePath(const std::filesystem::path& modelPath, std::uint32_t imageIndex);

    /// @brief モーションのファイルとして読める拡張子か（.vmd、.fbx、.gltf、.glb、.vrma。同期の LoadMotion と裏読みの RequestPreload が同じ決まりで見る。9m5。
    ///        .gltf と .glb は 9m2、.vrma は 9m8d）。
    /// @param key キャッシュの鍵（英字が小文字なので、.VMD と .FBX も通る）
    [[nodiscard]] bool IsLoadableMotionExtension(const std::filesystem::path& key);

    /// @brief モーションのファイルの拡張子が読めないとき（.vmd、.fbx、.gltf、.glb、.vrma のほか）の Error の文（LoadMotion と RequestPreload が同じ文を出す）。
    /// @param writtenPath Game が書いたパス
    [[nodiscard]] std::string FormatUnsupportedMotionFileType(const std::filesystem::path& writtenPath);

    /// @brief 音のファイルとして読める拡張子か（.wav と、Media Foundation で解く .mp3、.flac、.m4a、.wma。同期の LoadSound と裏読みの RequestPreload が同じ決まりで見る。8g）。
    /// @param key キャッシュの鍵（英字が小文字なので、.WAV と .MP3 も通る）
    [[nodiscard]] bool IsLoadableSoundExtension(const std::filesystem::path& key);

    /// @brief Media Foundation で解く音の拡張子か（.mp3、.flac、.m4a、.wma。裏読みの働き手が、解き手を持たないときに断る仕事を見分ける。8g）。
    /// @param key キャッシュの鍵
    [[nodiscard]] bool IsMediaFoundationSoundExtension(const std::filesystem::path& key);

    /// @brief 音のファイルの拡張子が読めないときの Error の文（LoadSound と RequestPreload が同じ文を出す）。
    /// @param writtenPath Game が書いたパス
    [[nodiscard]] std::string FormatUnsupportedSoundFileType(const std::filesystem::path& writtenPath);

    /// @brief テクスチャのファイルを読み、RGBA8 にしてミップまで作る（CPU の段）。
    /// @param imageLoader WIC の部品（呼ぶスレッドで COM を初期化して作った物。借用）
    /// @param request     読むファイル
    /// @param colorSpace  色の空間（ミップの平均の仕方。既定は kDefaultTextureColorSpace。9e1）
    /// @param cache       画像の変換の置き場（Backlog の 18。nullptr なら使わず、時間も数えない）。使う置き場は、ファイルの中身の要約で引き、無ければ今までどおりに
    ///                    作って書く。使わない置き場（IsEnabled が false）は、作った時間だけを数える
    /// @return m_data は、ファイルが無い（m_error）、画像を読めない、大きさが範囲の外なら std::nullopt
    [[nodiscard]] DecodedTexture DecodeTextureFile(const ImageLoader& imageLoader, const AssetFileRequest& request,
        TextureColorSpace colorSpace = kDefaultTextureColorSpace, TextureCache* cache = nullptr);

    /// @brief FoldGltfMaskAlpha の結果（Material に渡す値。どちらも 0〜1）。
    struct GltfMaskAlpha final {
        float m_baseAlpha = 1.0f;   ///< 基本色の A
        float m_alphaCutoff = 0.0f; ///< 切り抜きの境目
    };

    /// @brief glTF の MASK の材質の基本色の A を、切り抜きの境目に畳み込む（LoadModel が glTF の材質を Material に写すときに使う。8f の ②）。
    /// @param alpha       基本色の A（0〜1）
    /// @param alphaCutoff 切り抜きの境目（0〜1）
    /// @return Material に渡す基本色の A と切り抜きの境目
    /// @note  MASK は「テクスチャのアルファ × 基本色の A」が境目以上の画素を描く。Material は基本色の A が 1 未満なら混ぜて描く（透明のパス）ので、
    ///        A を 1 にして境目を A で割る（同じ画素が残る）。A が境目より小さければ、どの画素も残らないので、A を 0 にして描かない（境目が 0 なら全部の画素を描く）。
    [[nodiscard]] GltfMaskAlpha FoldGltfMaskAlpha(float alpha, float alphaCutoff);

    /// @brief MToon の陰を、Toon のシェーダーのトゥーンのランプにした物（9 の段の 9m3 の ④）。
    struct MToonToonRamp final {
        std::uint32_t m_height = 0;         ///< ランプの高さ（幅は 1）
        std::vector<std::uint8_t> m_pixels; ///< RGBA8（見た目の値。上の行が光の当たる所）
        Vector4 m_baseColor;                ///< Material の基本色（_Color と _ShadeColor の成分ごとの大きい方。A は _Color の A）
    };

    /// @brief MToon の陰の色と境目（_Color、_ShadeColor、_ShadeShift、_ShadeToony）を、Toon のシェーダーのトゥーンのランプ（基本色 × ランプ）に焼く。
    /// @param mtoon  MToon の値
    /// @param height ランプの高さ（1 以上）
    /// @note  Toon のシェーダーは、v = 0.5 − 0.5 × N·L の行を読み、基本色に掛ける。MToon（0.x）の陰は、x = N·L のとき、
    ///        t = saturate((x − _ShadeShift) / (lerp(1, _ShadeShift, _ShadeToony) − _ShadeShift)) で、色 = lerp(陰の色 × 陰の絵, 光の色 × 主の絵, t)。
    ///        1.0 の MToon（m_isVrm1。9m8c）は t = saturate((x + ずれ − (−1 + 硬さ)) / ((1 − 硬さ) − (−1 + 硬さ)))。
    ///        陰の絵と主の絵が同じ（VRoid の形）とき、基本色を B = 成分ごとの max(光の色, 陰の色) にし、ランプを lerp(陰の色 / B, 光の色 / B, t) にすると
    ///        同じ色になる（ランプは 0〜1 に収まる）。推測: MToon 0.x の陰の式を、影の受け方と陰の濃さの絵を使わない形にした物。
    [[nodiscard]] MToonToonRamp MakeMToonToonRamp(const GltfMToonData& mtoon, std::uint32_t height);

    /// @brief MToon の輪郭線の太さを、Material の輪郭線の太さ（PMX のエッジサイズの単位。1 で近くは 4.6 mm）にする（9m3 の ④）。
    /// @note  World は cm を m にして 4.6 mm で割る。Screen は、画面の高さの百分率を比にして kOutlineScreenHeightRatioPerSize で割る（Material の
    ///        太さの空間を OutlineWidthSpace::Screen にして使う。9m8c）。
    [[nodiscard]] float ToMaterialOutlineSize(const GltfMToonData& mtoon);

    /// @brief glTF の埋め込みの画像を読み、RGBA8 にしてミップまで作る（CPU の段。8f の ②）。
    /// @param imageLoader WIC の部品（呼ぶスレッドで COM を初期化して作った物。借用）
    /// @param image       埋め込みの画像
    /// @param name        Error の文に出す名前（Game が書いたモデルのパスで MakeEmbeddedImagePath を作り、/ 区切りにした物）
    /// @param colorSpace  色の空間（ミップの平均の仕方。既定は kDefaultTextureColorSpace。9e1）
    /// @param cache       画像の変換の置き場（Backlog の 18。画像のバイトの要約で引く。決まりは DecodeTextureFile と同じ）
    /// @return 画像を読めない、大きさが範囲の外なら std::nullopt（Error は ImageLoader と TryPrepareTextureData が出す）
    [[nodiscard]] std::optional<TextureData> TryDecodeEmbeddedImage(const ImageLoader& imageLoader, const GltfImageData& image, const std::filesystem::path& name,
        TextureColorSpace colorSpace = kDefaultTextureColorSpace, TextureCache* cache = nullptr);

    /// @brief モデルの形のファイル（.obj、.pmx、.gltf か .glb。鍵の拡張子で決める）を読んで解き、Mesh の中身まで作る（CPU の段）。
    /// @param request             読むファイル
    /// @param kind                Error の文に入れる資産の種類（LoadMesh は "mesh"、LoadModel は "model"）
    /// @param shouldBuildMeshlets メッシュレットを作るか（TryPrepareMeshData に渡す）
    /// @return m_data は、ファイルが無いか読めない（m_error）、形の誤り、材料の誤りなら std::nullopt。骨が kMaxSkinBones を超える PMX は、Error を出して、重み・骨・
    ///         モーフ・物理の表を持たない形にする（LoadMesh の注釈）
    /// @note  glTF は、外の .bin を .gltf のフォルダからの相対パスで読む（Assets の外に出るパスは読まず、TryParseGltf がどの buffer かと一緒に Error を出す）。
    ///        外の画像は読まず、材質の表に Assets からの / 区切りのパスで入れる。埋め込みの画像はバイトのまま材質の表に入れる（解くのは LoadModel と裏読みの働き手）。
    [[nodiscard]] DecodedMesh DecodeMeshFile(const AssetFileRequest& request, std::string_view kind, bool shouldBuildMeshlets);

    /// @brief 輪郭線の太さの絵の読む成分（VRM 0.x の MToon の _OutlineWidthTexture は R、VRM 1.0 の outlineWidthMultiplyTexture は G。9m4）。
    enum class OutlineWidthChannel : std::uint8_t {
        Red,   ///< R（VRM 0.x）
        Green, ///< G（VRM 1.0。1.0 の MToon を読むのは 9m8 から）
    };

    /// @brief 輪郭線の太さの絵の画素（RGBA8 の借用。m_channel の成分を読む。9m4）。
    struct OutlineWidthImage final {
        std::uint32_t m_width = 0;                                ///< 幅（0 なら絵が無い物として扱う）
        std::uint32_t m_height = 0;                               ///< 高さ（0 なら絵が無い物として扱う）
        std::span<const std::uint8_t> m_pixels;                   ///< 幅 × 高さ × 4 バイト（足りなければ絵が無い物として扱う）
        bool m_isOutlined = true;                                 ///< この材質が輪郭線を描くか（false の材質の頂点は、倍率を決める数に入れない）
        OutlineWidthChannel m_channel = OutlineWidthChannel::Red; ///< 読む成分
    };

    /// @brief サブメッシュごとの輪郭線の太さの絵を、頂点ごとの輪郭線の倍率に焼く（CPU の段。どのスレッドから呼んでもよい。9m4）。
    /// @param vertices  頂点（UV で絵を読む。繰り返しで線形に補う）
    /// @param indices   インデックス
    /// @param subMeshes サブメッシュの表
    /// @param images    サブメッシュと同じ順の絵（足りない分と、絵の無い項目の頂点は倍率 1。m_isOutlined が false の項目は数えない）
    /// @return 頂点と同じ数の倍率（0〜1）。輪郭線を描くサブメッシュに使われない頂点は 1、輪郭線を描くサブメッシュで頂点を分け合うなら大きい方
    [[nodiscard]] std::vector<float> BakeOutlineWidthImages(std::span<const VertexPositionNormalTexture> vertices, std::span<const std::uint32_t> indices,
        std::span<const SubMesh> subMeshes, std::span<const OutlineWidthImage> images);

    /// @brief VRM 0.x の MToon の輪郭線の太さの絵（_OutlineWidthTexture の R）を解き、Mesh の材料の輪郭線の倍率へ焼く（CPU の段。9m4）。
    /// @param imageLoader WIC の部品（呼ぶスレッドで COM を初期化して作った物。借用。使えないときは nullptr で、太さの絵のある材質は読めない絵と同じ扱い）
    /// @param request     読んだファイル（外の画像のパスと、Warn の文に使う）
    /// @param mesh        DecodeMeshFile の結果（形が読めていて、太さの絵を使う材質があるときだけ、倍率を書き換える）
    /// @param cancelFlag  取り消しの印（借用。無ければ nullptr。絵を解く前ごとに読む。FW12-THR-001）
    /// @return 取り消しの印で途中でやめたら false（倍率は書き換えていない。呼ぶ側は結果を捨てる）。ほかは true
    /// @note  輪郭線の無い材質の絵は読まない。読めない絵は Warn を出し、その材質は倍率 1（一定の太さ）で描く。Mesh のキャッシュは LoadMesh と LoadModel で同じ物なので、
    ///        どちらの読み方でも呼ぶ。
    [[nodiscard]] bool BakeMToonOutlineWidthTextures(const ImageLoader* imageLoader, const AssetFileRequest& request, DecodedMesh& mesh, const std::atomic<bool>* cancelFlag = nullptr);

    /// @brief OBJ の mtllib の .mtl を順に読み、材質を集める（CPU の段。.mtl ごとの Error は、ここと TryParseMtl が出す）。
    /// @param assetRoot         Assets のフォルダ
    /// @param objPath           Game が書いた .obj のパス（mtllib は、このフォルダからの相対パス。Error にも出す）
    /// @param materialLibraries mtllib の名前（書いたまま。UTF-8 のバイト）
    /// @return 集めた材質（読めなかった .mtl があれば m_hasUnreadLibrary）
    [[nodiscard]] MaterialLibraryContents ReadMaterialLibraries(const std::filesystem::path& assetRoot, const std::filesystem::path& objPath, std::span<const std::string> materialLibraries);

    /// @brief LoadModel の材質が使うテクスチャのパスを集める（CPU の段。裏読みが、Model の材質のテクスチャを先に読むのに使う。8e の ②）。
    /// @param assetRoot         Assets のフォルダ（PMX の共有トゥーン toonNN.bmp が .pmx の隣にあるかを見る。LoadModel と同じく、無ければ集めない）
    /// @param subMeshes         形のサブメッシュの表（OBJ は名前で .mtl の材質を引く。名前の無い組と、.mtl に無い名前は集めない）
    /// @param pmxMaterials      PMX の材質の表（OBJ と glTF なら nullptr）。基本色、スフィア、自前のトゥーン（無ければ共有トゥーン）を、LoadModel と同じ決まりで集める
    /// @param materialLibraries OBJ の .mtl から集めた材質（PMX と glTF なら nullptr）。基本色のテクスチャを集める
    /// @param gltfMaterials     glTF の材質の表（OBJ と PMX なら nullptr）。外のファイルの色の絵（基本色と、9e1b からは発光）のテクスチャを集める（埋め込みの画像は
    ///                          集めない。働き手が形と一緒に解く。8f の ②。データの絵は CollectGltfDataTexturePaths）
    /// @return LoadModel が LoadTexture に渡すのと同じパス（Assets からの / 区切り。重ならない。出てきた順。どれも既定の色の空間（Color）で読む物）
    [[nodiscard]] std::vector<std::filesystem::path> CollectModelTexturePaths(const std::filesystem::path& assetRoot, std::span<const SubMesh> subMeshes, const PmxMaterialTable* pmxMaterials,
        const MaterialLibraryContents* materialLibraries, const GltfMaterialTable* gltfMaterials);

    /// @brief モーションのファイル（.vmd、.fbx、.gltf、.glb、.vrma。鍵の拡張子で決める）を読んで解く（CPU の段。拡張子は呼ぶ側が確かめてある）。.fbx は、最初の
    ///        AnimationStack を小数のフレームのキーのクリップにする（TryParseFbxMotion。9m5）。.gltf と .glb と .vrma は、最初のアニメ（animations[0]）を小数の
    ///        フレームのキーのクリップにする（TryParseGltfMotion。外の .bin は形と同じ口で読む。9m2。.vrma は 9m8d）。
    /// @param request 読むファイル
    [[nodiscard]] DecodedMotion DecodeMotionFile(const AssetFileRequest& request);

    /// @brief 音のファイルを読んで解く（CPU の段。拡張子は呼ぶ側が確かめてある）。.wav は TryParseWav、.mp3 / .flac / .m4a / .wma は Media Foundation（8g）。
    /// @param request    読むファイル
    /// @param decoder    Media Foundation の解き手（呼ぶスレッドの持ち主の物。借用。.wav には要らない。Media Foundation の拡張子で nullptr なら m_error）
    /// @param cancelFlag 取り消しの印（裏読みの働き手が渡す。nullptr なら見ない。Media Foundation の解きが、標本を読むたびに見る）
    /// @return m_clip は、ファイルが無いか読めない（m_error）、形の誤りや解けない音（解いた関数が Error を出してある）、取り消された解き（m_error も空。
    ///         呼ぶ側が印を見る）なら std::nullopt
    [[nodiscard]] DecodedSound DecodeSoundFile(const AssetFileRequest& request, const MediaFoundationDecoder* decoder = nullptr, const std::atomic<bool>* cancelFlag = nullptr);
} // namespace Engine
