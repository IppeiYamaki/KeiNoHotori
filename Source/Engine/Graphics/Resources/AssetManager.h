#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "Engine/Graphics/Model.h"
#include "Engine/Graphics/Resources/AssetKind.h"
#include "Engine/Graphics/Resources/AssetPreload.h"
#include "Engine/Graphics/Resources/FontTypes.h"
#include "Engine/Graphics/Resources/MeshLodBuildSettings.h"
#include "Engine/Graphics/Resources/TextureCache.h"
#include "Engine/Graphics/ShaderDesc.h"
#include "Engine/Utility/Json.h"
#if ENGINE_DEBUG_TOOLS
#include "Engine/Graphics/ShaderCompiler.h" // 読み直しの材料（起動時の .cso の形）のため（D3D12 の型を含まない）
#endif

namespace Engine {
    class Font;
    class FontLoader;
    class GraphicsDevice;
    class ImageLoader;
    class Material;
    class MediaFoundationDecoder;
    class Mesh;
    class ModelSkeleton;
    class MotionClip;
    class ComputeShader;
    class Shader;
    class SoundClip;
    class Texture;
    struct AssetFileRequest;
    struct DecodedMesh;
    struct GltfImageData;
    struct GltfMaterialTable;
    struct MaterialLibraryContents;
    struct PmxMaterialTable;
    struct TextureData;
    class AssetLoadWorker;
    class AssetPreloadTracker;
    struct AssetLoadResult;
    enum class AssetLoadKind : std::uint8_t;

#if ENGINE_DEBUG_TOOLS
    /// @brief キャッシュの 1 項目の写し（AssetManager::CollectCacheEntries が返す。資産の窓が読む。持ち主を増やさない）。
    /// @note  種類に合う weak_ptr だけが入る。lock するのは、使うフレームの中だけにする（持ち続けると解放されない）。
    struct AssetCacheEntry final {
        AssetKind m_kind = AssetKind::Texture;
        std::filesystem::path m_relativePath;                            ///< 読んだときの相対パス（正規化したもの。区切りは \ になり、英字の大文字と小文字は書いたまま）
        long m_useCount = 0;                                             ///< 持ち主の数（weak_ptr::use_count。0 なら解放済み。写した時点の値）
        std::uint32_t m_loadCount = 0;                                   ///< ファイルから読んだ回数（解放されてから同じパスを読み直すと増える。使われている間は増えない）
        std::weak_ptr<Texture> m_texture;                                ///< 種類が Texture のときだけ
        TextureColorSpace m_textureColorSpace = TextureColorSpace::Data; ///< Texture のときだけ: 色の空間（同じパスを色とデータで読むと、2 行になる。9e1）
        bool m_isEmbedded = false;                                       ///< Texture のときだけ: glTF の埋め込みの画像か（ファイルが無いので、読み直せない（RequestTextureReload が断る）。8f。8c-3）
        std::weak_ptr<Mesh> m_mesh;                                      ///< Mesh のときだけ
        std::weak_ptr<const MotionClip> m_motion;                        ///< Motion のときだけ
        std::weak_ptr<const SoundClip> m_sound;                          ///< Sound のときだけ
        std::weak_ptr<Shader> m_shader;                                  ///< Shader のときだけ（8h）
    };

    /// @brief Game のシェーダー（LoadShader）の読み直しの材料の .hlsl 1 本の役（Shader のどの版か。8h）。
    enum class GameShaderRole : std::uint8_t {
        Vertex,
        Pixel,
        SkinnedVertex,
        RayTracedShadowPixel,
        Compute, ///< 計算シェーダー（LoadComputeShader。9e4）
    };

    /// @brief Game のシェーダーの読み直しの材料の .hlsl 1 本（元のパスと、起動したときに読んだ .cso の形。8h）。
    struct GameShaderSourceFile final {
        std::filesystem::path m_relativePath;           ///< Game の物は Assets/Shaders からの相対パス（.hlsl。正規化した物）。Engine の物は名前だけ（EngineAssets/Shaders の中）
        bool m_isEngine = false;                        ///< Engine の標準の .hlsl か（元は Engine の元のフォルダ。RenderSystem::ReloadShaders がつなぐ）
        GameShaderRole m_role = GameShaderRole::Vertex; ///< Shader のどの版か
        ShaderStage m_stage = ShaderStage::Vertex;      ///< コンパイルの種類
        ShaderInterface m_builtInterface;               ///< 起動したときに読んだ .cso の外から見える形（読み直しが比べる相手）
    };

    /// @brief Game のシェーダー 1 つの読み直しの材料（AssetManager::CollectShaderReloadEntries が返し、RenderSystem::ReloadShaders が使う。8h）。
    struct GameShaderReloadEntry final {
        std::shared_ptr<Shader> m_shader;                                                  ///< 読み直す Shader（読み直しの間だけ強く持つ）
        std::string m_name;                                                                ///< ログに出す名前（Shaders/<VS の名前>+<PS の名前>）
        StandardVertexLayout m_vertexLayout = StandardVertexLayout::PositionNormalTexture; ///< 頂点の形（入力レイアウトを引く）
        std::vector<GameShaderSourceFile> m_sourceFiles;                                   ///< VS、PS、（スキンの版の VS）、（レイの影の版の PS）の順
    };

    /// @brief 計算シェーダー 1 本の読み直しの材料（AssetManager::CollectComputeShaderReloadEntries が返し、RenderSystem::ReloadShaders が使う。9e4）。
    struct ComputeShaderReloadEntry final {
        std::shared_ptr<ComputeShader> m_shader; ///< 読み直す ComputeShader（読み直しの間だけ強く持つ）
        std::string m_name;                      ///< ログに出す名前（Shaders/<CS の名前>）
        GameShaderSourceFile m_sourceFile;       ///< 元の .hlsl と、起動したときに読んだ .cso の形（役は Compute、種類は ShaderStage::Compute）
    };
#endif

    /// @brief Game の資産（テクスチャと、OBJ と PMX と glTF のモデルと、VMD のモーションと、音（WAV と、Media Foundation で解く MP3・FLAC・M4A・WMA。8g）と、Game のシェーダー（Assets/Shaders の .hlsl をビルドした .cso。8h））を
    ///        Assets のフォルダから読み、使われている間は同じものを返す。システムのフォントの字体（字のアトラスの Font）も開く（LoadFont）。
    /// @note  Application が所有する。Scene と Component からは GetServices().GetAssetManager() で使う（FW12-ARC-005）。
    ///        キャッシュは weak_ptr で持つ（CPP-OWN-002）。誰も使わなくなった資産は、そのとき解放される。
    ///        PMX の材質の表（数 KB）は、mtllib の名前と同じく、Mesh のキャッシュの項目が強く持つ（Mesh が消えても、同じパスを読み直すか Finalize まで残る）。
    ///        glTF の材質の表（埋め込みの画像のバイトを含む。8f）も項目が強く持つが、使うのは Mesh が生きている間だけなので、Mesh が消えた次の Update で手放す。
    ///        メインのスレッド（Initialize を呼んだスレッド）からだけ使う（ほかのスレッドから呼ぶとアサート。8e の ①。8h の inline の読み直しのフォルダの 3 つの口
    ///        （SetAssetReloadRoot、GetAssetReloadRoot、HasAssetReloadRoot）は確かめない）。Engine の資産（EngineAssets の標準のシェーダー）は、
    ///        RenderSystem が直接読む（Game のシェーダーが Engine の標準の .hlsl（LitVS など）と組むときだけ、AssetManager も Engine のシェーダーのフォルダ（Initialize で受ける）の
    ///        .cso を読む。8h）。
    ///        読み込みは、ファイルを読んで解く CPU の段（AssetDecoding.h の Decode*。TextureData と PreparedMeshData などの値にする）と、資源を作ってキャッシュに入れる
    ///        GPU の段（Add*）に分けてある（8e の ①。同期の Load* は 2 つを続けて呼ぶ）。
    class MeshLodBuildWorker;

    class AssetManager final {
    public:
        AssetManager();
        ~AssetManager();
        AssetManager(const AssetManager&) = delete;
        AssetManager& operator=(const AssetManager&) = delete;

        /// @brief 資源を作るデバイスと、Game の資産のフォルダを覚え、WIC を使えるようにする。DirectWrite（LoadFont）も使えるようにする
        ///        （作れなくても失敗にしない。そのときは LoadFont が Error を出して nullptr を返す）。Media Foundation の解き手も作る（始められなくても失敗に
        ///        しない。そのときは、MP3 などの LoadSound が Error を出して nullptr を返す。8g）。裏読みの働き手のスレッド（"FW12 AssetLoader 0"）と帳簿も作る
        ///        （8e の ②）。初期化済みなら何もせず true。
        /// @param graphicsDevice        デバイス（借用。Application が所有する。DX11-RES-004）
        /// @param projectAssetRoot      Game の資産のフォルダ（実行ファイルの隣の Assets）。無ければ Warn を出す（失敗にはしない）
        /// @param engineShaderDirectory Engine のシェーダー（.cso）のフォルダ（実行ファイルの隣の EngineAssets/Shaders。RenderSystem と同じ物。LoadShader の desc の
        ///                              EngineAssets/Shaders/<名前> の読み替え先。空なら、Engine の標準の .hlsl と組む desc を断る。8h）
        /// @param textureCacheFolder    画像の変換の置き場のフォルダ（Backlog の 18。Application が利用者のフォルダの Cache/Texture を渡す。空なら置き場を使わず、
        ///                              毎回変換する）。働き手を作る前に開く（働き手が読むので、後から替えない）
        /// @return 成功したら true。projectAssetRoot が空か、WIC を使えなければ false
        [[nodiscard]] bool Initialize(GraphicsDevice& graphicsDevice, std::filesystem::path projectAssetRoot, std::filesystem::path engineShaderDirectory,
            std::filesystem::path textureCacheFolder = {});

        /// @brief まだ使われているテクスチャと Mesh とモーションと音とシェーダー（AssetManager のほかに持ち主がある物）と Font ごとに Warn（パスかファミリーの名前と、持ち主の数）を出し、
        ///        まだ使われている Font の DetachDevice を呼び、キャッシュと Media Foundation の解き手と DirectWrite と WIC を手放す。何度呼んでもよい。
        ///        その前に、裏読みの全部の仕事に取り消しの印を立てて働き手を止め（途中の 1 件は終わるまで待つ）、届いた結果を捨てる（8e の ②）。
        /// @note  読んだテクスチャと Mesh とモーションと音は、持っている側がそのまま使える。Font は作ったページをそのまま描けるが、新しい字は足せない。
        ///        済んでいない PreloadHandle は済まないまま残る。持ち手が持つ資産も、上の Warn に出る（持ち手も、直に持つ Texture と同じく、
        ///        GraphicsDevice の Finalize の前（IGame::OnFinalize まで）に手放す）。
        void Finalize();

        /// @brief Game の資産のフォルダ（実行ファイルの隣の Assets。Initialize で渡した物）。Game が独自の形のファイル（地形の格子など）を読むときに使う。
        /// @return フォルダ（Initialize の前と Finalize の後は空）
        [[nodiscard]] const std::filesystem::path& GetProjectAssetRoot() const { return m_projectAssetRoot; }

        /// @brief テクスチャを読む（RGBA8、ミップ付き）。同じファイルを同じ色の空間で読んだ物が使われている間は、同じものを返す。
        /// @param relativePath Assets からの相対パス（例: "Textures/Player.png"）。区切りは / か \。英字の大文字小文字は区別しない。
        ///                     ルートの外を指すパス（..、C:、先頭の /）は読まない。日本語は u8"..." か L"..." で書く
        /// @param colorSpace   色の空間（色の絵は Color、法線や粗さなどのデータは Data。同じパスを両方で読むと、別の Texture になる。既定は kDefaultTextureColorSpace。9e1）
        /// @return 読めなければ Error を出して nullptr（nullptr のまま Material に渡してよい。基本色だけで描く）
        [[nodiscard]] std::shared_ptr<Texture> LoadTexture(const std::filesystem::path& relativePath, TextureColorSpace colorSpace = kDefaultTextureColorSpace);

        /// @brief モデルの形を読む（.obj、.pmx、.gltf と .glb、.fbx、.vrm。拡張子で決め、英字の大文字小文字は区別しない）。同じファイルが使われている間は、同じ Mesh を返す。
        /// @param relativePath Assets からの相対パス（LoadTexture と同じ決まり。例: "Models/Player/Player.obj"）
        /// @return 読めなければ Error を出して nullptr
        /// @note  材質（.mtl、PMX の材質の値、glTF の materials）は Material にしない（材質を使うなら LoadModel）。Mesh は材質（usemtl の名前、PMX の材質、
        ///        glTF の材質）ごとのサブメッシュを持つ（MeshRenderer に Material を 1 つ付けると、全体がその色になる）。
        ///        右手系の OBJ を左手系に直す（X の符号、三角形の順、V を 1 - v）。モデルの前（+Z）は Transform の前と同じ。
        ///        PMX は、位置を (-x, y, -z) × 0.08、法線を (-x, y, -z) にする（Y の周りの 180 度。三角形の順と UV はそのまま。TryParsePmx）。
        ///        PMX の Mesh は、頂点のスキンの重みと骨の表（Mesh::FindSkeleton）と、モーフの表（Mesh::FindMorphs。頂点、材質、グループの
        ///        モーフと表示枠の表情の並び。モーフの無いモデルは nullptr）と、剛体とジョイントの表（Mesh::FindPhysics。剛体の無いモデルは nullptr）も持つ。
        ///        骨が kMaxSkinBones（1,024）本を超えるモデルは、Error を出して、重みと骨とモーフと物理の表を持たない（動かない）Mesh にする
        ///        （形と材質は使える。モーフと物理の表は骨の表と一緒にだけ持つ）。
        ///        glTF（2.0 の .gltf と .glb。8f）は、右手系を左手系に直し（位置と法線の X の符号と三角形の順。UV はそのまま）、scene のノードの行列を
        ///        頂点に焼き込む（材質ごとのサブメッシュ。読める物と断る物は TryParseGltf）。skin のある形か targets のある形か、アニメの的のノードのある
        ///        ファイル（9m2）は、ノードを骨にした一般の骨の表（Mesh::FindSkeleton。ModelSkeletonKind::General）と頂点のスキンの重み（1 頂点 4 本まで）と、
        ///        targets の POSITION の差分の頂点モーフの表（Mesh::FindMorphs）を持つ（skin の形はノードの行列を掛けない）。
        ///        .gltf の外の .bin は、.gltf のフォルダからの相対パスで、Assets の中だけを読む。
        ///        VRM 0.x（.vrm。9m3）は、.glb と同じ形として glTF の道で読み、前が −Z のモデルを、Z の符号を変えて +Z に向ける。拡張の meta を Info に出し、
        ///        表情をグループのモーフに（②）、揺れものを揺れものの表（Mesh::FindSpringBones。③）にし、MToon の材質の値を、LoadModel に渡したシェーダーに
        ///        合わせて Material に写す（④。Toon では陰のランプのテクスチャを「モデルのパス#mtoon/番号」の名前で作る）。
        ///        humanoid を骨の表の人型の骨の印にする（TryParseGltf と ReadVrm0Extension。9m6）。FBX と、VRM でない glTF の骨の表には、Mixamo の名前の表で
        ///        人型の骨の印を付ける（AssignMixamoHumanoidBones。人型の移しに使う）。
        ///        FBX（バイナリの 7.x。9m5）は、ファイルの軸（GlobalSettings）で右手系の Y が上の形にしてから左手系に直し（X の符号と三角形の順）、単位を m にする
        ///        （cm なら 0.01 倍）。Mesh の形の全部を 1 つにまとめ、多角形は三角形に分ける（材質ごとのサブメッシュ）。スキンのあるファイルの Mesh は、
        ///        頂点のスキンの重み（1 頂点 4 本まで）と、一般の骨の表（Mesh::FindSkeleton。ModelSkeletonKind::General）を持つ（モーフと物理の表は持たない）。
        ///        ASCII の FBX と、7.0 より古い版は読まない（Error）。読める物と読まない物は TryParseFbxModel。
        [[nodiscard]] std::shared_ptr<Mesh> LoadMesh(const std::filesystem::path& relativePath);

        /// @brief 基本形の Mesh（"builtin:cube"・"builtin:sphere"・"builtin:capsule"・"builtin:cylinder"・"builtin:plane"・"builtin:torus" の名前の部分。エンジン化の E2 ②）。
        /// @return 初めて頼まれたときに決まった大きさ（MeshPrimitives の既定: 1 辺 1 の箱、直径 1 の球、半径 0.5・高さ 2 のカプセルと円柱、1 辺 1 の板、0.5 と 0.2 の輪）で作って
        ///         Finalize まで持つ（大きさは Transform で変える）。知らない名前は Error を出して nullptr
        /// @note  LoadMesh("builtin:cube") でも同じ物を返す（Game のコードからも Scene のファイルからも同じ 1 つ）。
        [[nodiscard]] std::shared_ptr<Mesh> LoadBuiltinMesh(std::string_view name);

        /// @brief 標準のシェーダーを名前（"Lit" など。RenderSystem の StandardShader の名前）で覚える（Application が RenderSystem を作った後に呼ぶ。エンジン化の E2 ②）。
        /// @note  Scene のファイルのシェーダーの参照 { "standard": "Lit" } を読み書きするため。Finalize で手放す。
        void RegisterStandardShader(std::string name, std::shared_ptr<Shader> shader);

        /// @brief 資産を、Scene のファイルに書く参照の JSON にする（エンジン化の E2 ②。全部の構成。読んだ物が生きている間だけ引ける）。
        /// @param kind  資産の種類（asset はその型の物）
        /// @param asset 資産
        /// @return Texture・Mesh・Motion・Sound は Assets からの相対パス（/ 区切り。データの絵のテクスチャは後ろに "?data"）、基本形は "builtin:<名前>"、
        ///         glTF の埋め込みの画像は "<モデルのパス>#images/<番号>"、フォントは { "family", "weight" }、シェーダーは { "standard": <名前> } か ShaderDesc の形。
        ///         Material の資産（LoadMaterial）は Assets からの相対パス。引けない物（コードで作った物と、Scene の中の Material。Scene の中の Material は
        ///         Scene のファイルの口が "#m<番号>" にする。エンジン化の E2 ③）は null
        [[nodiscard]] JsonValue FindAssetReference(AssetKind kind, const void* asset) const;

        /// @brief Scene のファイルの参照の JSON から資産を読む（Load* と同じキャッシュ。エンジン化の E2 ②）。
        /// @return kind の型の物（読む側が型を戻す）。形が違うか読めなければ nullptr（形の違いは Warn。読めない理由は Load* が出す）
        [[nodiscard]] std::shared_ptr<const void> LoadAssetReference(AssetKind kind, const JsonValue& reference);

        /// @brief .material.json の JSON から Material を作る関数（Scene の層の欄の表で読む。Graphics の層は欄の表を知らないので、Application が置く。エンジン化の E2 ③）。
        using MaterialFileReader = std::function<std::shared_ptr<Material>(const JsonValue& json, std::string_view source)>;

        /// @brief LoadMaterial が使う読み手を置く（Engine::InstallMaterialFileReader が呼ぶ。Finalize で外す）。
        void SetMaterialFileReader(MaterialFileReader reader) { m_materialFileReader = std::move(reader); }

        /// @brief Material の資産（Assets/Materials/<名前>.material.json。fw12_material）を読む（エンジン化の E2 ③）。
        /// @param relativePath Game の Assets からの相対パス
        /// @return 使われている間は、同じパスなら同じ物を返す（インスペクターで直すと、使っている物すべてに出る）。読めなければ Error を出して nullptr
        /// @note  ファイルに書くのは E2 ⑤ の保存の操作。読み手（SetMaterialFileReader）が無ければ Error。
        [[nodiscard]] std::shared_ptr<Material> LoadMaterial(const std::filesystem::path& relativePath);

        /// @brief 生きている Material の資産の、Assets からの相対パスと物（保存のときに書く物を集める。エンジン化の E2 ⑤）。
        [[nodiscard]] std::vector<std::pair<std::filesystem::path, std::shared_ptr<Material>>> CollectMaterialAssets() const;

        /// @brief Material を、relativePath の Material の資産としてキャッシュに入れる（Scene の中の Material を資産にしたとき。以後 FindAssetReference がそのパスを返し、
        ///        LoadMaterial は同じ物を返す。ファイルを書くのは呼ぶ側。エンジン化の E2 ⑤）。
        /// @return パスの誤りか、同じパスに別の生きている Material があれば false（Error）
        bool AdoptMaterialAsset(const std::filesystem::path& relativePath, std::shared_ptr<Material> material);

        /// @brief AdoptMaterialAsset ができるかの答え（R4・R5 の段 2）。
        enum class MaterialAdoptCheck : std::uint8_t {
            Ok,            ///< 空いている・同じ物・前の物はもう消えた
            InvalidPath,   ///< パスが正しくないか、物が無い
            UsedByAnother, ///< 別の生きている Material が、そのパスで使われている
        };
        /// @brief AdoptMaterialAsset と同じ確かめを、表もログも変えずに行う（ファイルを書く前に、同じ名前の保存を断るため）。
        [[nodiscard]] MaterialAdoptCheck CheckAdoptMaterialAsset(const std::filesystem::path& relativePath, const std::shared_ptr<Material>& material) const;

        /// @brief 骨の表 skeleton を持つ、読んだ Mesh を逆に引く（Animator のモデルを Scene のファイルに書く。エンジン化の E2 ②）。
        /// @return 生きている Mesh（無ければ nullptr。コードで作った骨の表など）
        [[nodiscard]] std::shared_ptr<Mesh> FindMeshWithSkeleton(const ModelSkeleton* skeleton) const;

        /// @brief モデルを、形（Mesh）と材質（.mtl か PMX か glTF か FBX の材質から作った Material）の束で読む（.obj、.pmx、.gltf と .glb、.fbx、.vrm。LoadMesh と同じ決め方）。
        /// @param relativePath Assets からの相対パス（LoadMesh と同じ決まり。例: "Models/Player/Player.obj"、"Models/Hero/Hero.pmx"）
        /// @param shader       作る Material のシェーダー（Lit など。PMX は Toon を渡す。nullptr はアサート）
        /// @return m_mesh は、読めなければ nullptr（Error を出す）。m_materials はサブメッシュと同じ数と順で、呼ぶたびに新しく作る
        /// @note  Mesh は LoadMesh と同じキャッシュで共有し、2 回目からは .obj、.pmx、.gltf、.glb、.fbx と .vrm を読まない（.mtl も、最初の LoadModel で読んだ物を Mesh のキャッシュの項目が
        ///        覚え、2 回目からは読まない（8e の ①。.mtl の Error も最初の 1 回だけ出る）。PMX と glTF（と FBX）の材質の表は、Mesh と一緒に覚えたものを使う）。
        ///        .mtl が無い、材質が見つからないときは Error を出し、その材質を白にする（形は描く）。
        ///        Kd は線形の値として読み、ガンマの値に直す。d（無ければ 1 - Tr）は基本色の A（1 未満なら混ぜて描き、0 なら描かない）。
        ///        基本色のテクスチャにアルファが 255 でない画素がある材質は AlphaMode::Blend にし、ほかは Opaque のまま（A ではモードを変えない）。
        ///        OBJ の両面はいつも false で、切り抜き（Cutout）は選ばない（.mtl に語が無い。使うなら FindMaterial で探して設定する）。
        ///        PMX は、材質の 1 項目を 1 つの setter に写す（拡散色、両面、テクスチャ、スフィアとモード、自前のトゥーン、輪郭線、反射色と反射の強さ。
        ///        反射の印は off のまま）。
        ///        PMX の m_mesh は、LoadMesh と同じく骨の表、モーフの表、物理の表も持つ（モーフの材質の番号は、m_materials の番号）。
        ///        テクスチャは .pmx のフォルダからの相対パス。共有トゥーン（toon01〜10）は .pmx の隣の toonNN.bmp を使い、無ければ
        ///        トゥーン無しにして、呼ぶたびに Warn を 1 回出す。
        ///        glTF は、材質の 1 項目を 1 つの setter に写す（基本色（baseColorFactor の線形の値を見た目の色に）、基本色のテクスチャ、alphaMode（OPAQUE は
        ///        A を 1 にし、MASK は Cutout にして基本色の A を切り抜きの境目に畳み込み、BLEND は Blend）、両面、PBR の値の欄と光を当てない印（9e1b）、発光。
        ///        PBR のテクスチャと発光の写し方は、shader が PBR の欄を読むか（Shader::IsPbrShading）で分ける。CreateGltfMaterials の注釈）。テクスチャの透ける画素では Blend にしない（alphaMode が決める）。外のファイルの画像は
        ///        .gltf のフォルダからの相対パスで LoadTexture に渡し、埋め込みの画像（bufferView の画像（.glb でも .gltf でも）と data: の URI の画像）は、
        ///        テクスチャのキャッシュに「モデルのパス#images/番号」の名前で入れる（同じモデルを何度読んでも、解くのは使われている間に 1 回。資産の窓にも
        ///        出る。読み直しはできない）。8f。
        ///        FBX の材質（Lambert と Phong）は、glTF と同じ表に写してから、glTF と同じ道で Material にする（9m5）: 基本色は DiffuseColor × DiffuseFactor
        ///        （見た目の色としてそのまま。推測: 書き手で色の空間が違う）、不透明度（Opacity か、1 − TransparentColor の平均 × TransparencyFactor）が 1 より小さければ Blend、
        ///        金属は 0、粗さは Phong の Shininess から（Lambert と鏡面の無い材質は 1）、発光は EmissiveColor × EmissiveFactor、Model の Culling が
        ///        CullingOff なら両面。基本色（DiffuseColor）と法線マップ（NormalMap）のテクスチャは、外のファイル（.fbx のフォルダからの相対パス。
        ///        `..` を含むパスとルートの付いたパスは、ファイルの名前だけにして .fbx の隣を探す）か、埋め込みの画像（PNG と JPEG）。
        [[nodiscard]] Model LoadModel(const std::filesystem::path& relativePath, const std::shared_ptr<Shader>& shader);

        /// @brief モーションを読む（.vmd の骨のキー、モーフのキー、表示/IK のキーか、.fbx・.gltf・.glb・.vrma のアニメ。英字の大文字小文字は区別しない）。同じファイルが
        ///        使われている間は、同じ MotionClip を返す。
        /// @param relativePath Assets からの相対パス（LoadTexture と同じ決まり。例: "Models/PmxDoll/PmxDollWave.vmd"）
        /// @return 読めなければ Error を出して nullptr（nullptr のまま Animator::SetMotion に渡してよい。何も付けない）
        /// @note  Animator::SetMotion に渡して再生する（骨とモーフは cp932 の 15 バイト、IK は 20 バイトの名前で結びつく）。読むのはヘッダー、モデルの名前、
        ///        骨のキー、モーフのキー、表示/IK のキーで、カメラ、照明、セルフ影の節は数で飛ばす（TryParseVmd）。拡張子が .vmd・.fbx・.gltf・.glb・.vrma のほかなら Error を出す。
        ///        VMD の形の誤り（パス、理由、バイトの位置）は TryParseVmd が出す（ここでは重ねて出さない）。デバイスは使わないが、
        ///        ほかの資産と同じく、Initialize の前と Finalize の後は読まない。
        ///        FBX（バイナリの 7.x。9m5）は、最初の AnimationStack の最初の層の、移動と回転の曲線を、小数のフレームのキーのクリップ（MotionClipKind::Sampled）にする
        ///        （そのファイルの骨の休みの姿勢からの差。骨は UTF-8 の名前で結びつき、"mixamorig:Hips" のような名前空間の印は外しても当たる。TryParseFbxMotion）。
        ///        glTF（.gltf と .glb。9m2）は、最初のアニメ（animations[0]）の translation と rotation の曲線（と weights の曲線）を、小数のフレームのキーのクリップに
        ///        する（同じファイルの骨の表の休みの姿勢からの差。骨の名前はノードの name。TryParseGltfMotion）。
        ///        VRMA（.vrma。9m8d）は glTF と同じ道で読み、人型の骨の印を humanBones で付け、表情のノードの translation の X を表情の名前のモーフの
        ///        トラックにする（視線は読まない）。
        ///        同じ .fbx・.gltf・.glb を、LoadModel（形）と LoadMotion（アニメ）の両方で読める（キャッシュは別）。
        [[nodiscard]] std::shared_ptr<const MotionClip> LoadMotion(const std::filesystem::path& relativePath);

        /// @brief 音を読む（.wav、.mp3、.flac、.m4a、.wma。英字の大文字小文字は区別しない）。同じファイルが使われている間は、同じ SoundClip を返す。
        /// @param relativePath Assets からの相対パス（LoadTexture と同じ決まり。例: "Sounds/DemoBgm.mp3"）
        /// @return 読めなければ Error を出して nullptr（nullptr のまま AudioSource::SetClip に渡してよい。鳴らない）
        /// @note  AudioSource::SetClip、AudioPlayback::Initialize、AudioSystem::PlayOneShot に渡して鳴らす。全部を解いてメモリに置く（1 分のステレオ 44.1 kHz
        ///        16 ビットで約 10 MB）。.wav は TryParseWav が読む（読める形式と、形の誤りの Error（パス、理由、バイトの位置）は TryParseWav が決めて出す）。
        ///        .mp3、.flac、.m4a、.wma は、Windows の Media Foundation が 16 ビットの PCM に解く（MediaFoundationDecoder。標本の周波数とチャンネルは元のまま。
        ///        LAME のタグの付いた MP3 は、タグの数が中身と合えば、頭と終わりの余りを切る（ループのつなぎ目に無音が入らない。合わなければ、切らずに
        ///        Warn）。Media Foundation の無い PC では、Error を出して nullptr。8g）。長い曲を解く間は主のスレッドが止まるので、裏の前読み（RequestPreload）で
        ///        読む。ほかの拡張子は Error を出す（OGG は読まない）。デバイスは使わないが、ほかの資産と同じく、Initialize の前と Finalize の後は読まない。
        [[nodiscard]] std::shared_ptr<const SoundClip> LoadSound(const std::filesystem::path& relativePath);

        /// @brief システムのフォントの字体を開き、字のアトラス（Font）にする。同じファミリーと太さが使われている間は、同じ Font を返す（アトラスも共有する）。
        /// @param familyName ファミリーの名前（例: L"Yu Gothic UI"。英字の大文字小文字は区別しない。PLT-WIN-003）
        /// @param weight     太さ
        /// @return 開けなければ Error を出して nullptr（その PC に字体が無いとき、DirectWrite を使えないとき。nullptr のまま UiText::SetFont に渡してよい。描かない）
        /// @note  ファイルは読まない（Windows のシステムのフォント。DirectWrite の FontLoader）。字は、UiText が求めたときに Font がアトラスに入れる。
        ///        資産の窓（CollectCacheEntries）と読んだ回数には出さない。Finalize で、まだ使われている Font の Warn を出し、Font::DetachDevice を呼ぶ。
        [[nodiscard]] std::shared_ptr<Font> LoadFont(std::wstring_view familyName, FontWeight weight = FontWeight::Normal);

        /// @brief Game のシェーダーを読む（desc の .hlsl を、ビルドが実行ファイルの隣の Assets/Shaders の下（.hlsl と同じフォルダの形）に出した .cso で。8h）。
        ///        同じ desc（4 つのパスと頂点の形）なら、いつも同じ Shader を返す（AssetManager が Finalize まで持ち、使われなくなっても手放さない。PSO の表
        ///        （PipelineStateCache）の鍵は Shader の番地と版なので、手放した後に同じ番地へ別の Shader が作られると、版の数が同じなら古い PSO を引くため。
        ///        Shader はバイトコードを持つだけで小さい）。
        /// @param desc 頂点とピクセルのシェーダー（必須）、無くてもよいスキンの版とレイの影の版、頂点の形（決まりは ShaderDesc）
        /// @return 読めなければ Error を出して nullptr（desc の誤り（パス、名前の終わり、スキンの版の無い頂点の形）、.cso が無い（.hlsl が .vcxproj の CustomBuild に無いか、
        ///         ビルドしていない）、読めない。nullptr のまま Material に渡さない（アサート））
        /// @note  Material に渡して描く（Material::SetCustomParameter で g_custom の値を渡す）。Engine の標準の .hlsl は EngineAssets/Shaders/<名前> で指す（Initialize で
        ///        受けた Engine のシェーダーのフォルダから読む）。ENGINE_DEBUG_TOOLS のときは、読んだ .cso の形（リフレクション）を覚え、F5 の読み直し
        ///        （RenderSystem::ReloadShaders）が Engine の標準の物と一緒に元の .hlsl（GetAssetReloadRoot の Shaders と Engine の元のフォルダ）から入れ替える
        ///        （形を読めなかった Shader は Warn を出して読み直さない）。資産の窓にも「シェーダー」の種類で出る（持ち主の数に AssetManager の 1 つを含む）。
        [[nodiscard]] std::shared_ptr<Shader> LoadShader(const ShaderDesc& desc);

        /// @brief Game の計算シェーダー（Assets/Shaders の *CS.hlsl をビルドした .cso。9e4）を読む。読んだ物は Finalize まで持ち、同じパスならいつも同じ物を返す
        ///        （PSO の表の鍵が ComputeShader の番地と版なので、LoadShader と同じく手放さない）。GpuCompute::Dispatch に渡して流す。
        /// @param computeShader Assets/Shaders からの相対パス（名前の終わりは CS.hlsl。Engine の物は EngineAssets/Shaders/<名前>CS.hlsl。.hlsl を .vcxproj の CustomBuild に
        ///                      書くと、ビルドが .cso にする）。CS は ComputeCommon.hlsli を include し、標準の計算のルートシグネチャに従う
        /// @return 読めなければ Error を出して nullptr（パスや名前の終わりの誤り、.cso が無い、読めない）
        /// @note  ENGINE_DEBUG_TOOLS のときは、読んだ .cso の形（cbuffer、資源、[numthreads]）を覚え、F5 の読み直し（RenderSystem::ReloadShaders）が元の .hlsl から入れ替える
        ///        （形を読めなかった物は Warn を出して読み直さない）。資産の窓には出さない。
        [[nodiscard]] std::shared_ptr<ComputeShader> LoadComputeShader(const std::filesystem::path& computeShader);

        /// @brief 資産を裏で読む（ファイルを読んで解く CPU の段を働き手のスレッドで行い、資源にする GPU の段を、後の Update が主のスレッドで行う。8e の ②）。
        /// @param requests 読む物（種類と、Load* と同じ決まりの相対パス。同じ物が重なれば 1 つに数える。ただし、パスか拡張子が誤った頼みと、初期化の前の頼みは、
        ///                 重なっても 1 つずつ数える）
        /// @return 持ち手（進み具合、済んだか、取り消し。読み終えた資産を強く持つので、持ち手がある間の Load* はキャッシュに当たり、ファイルを読まない）
        /// @note  パスと拡張子の誤りは、Load* と同じ文の Error をここで出し、失敗として済んだに数える。キャッシュに生きている物は、その場で済んだに数える
        ///        （ただし、LoadMesh だけで読んだ OBJ の Model は .mtl を覚えていないので、働き手が .obj から全部読み直す。glTF と FBX の Model も、基本色の埋め込みの画像の
        ///        テクスチャが 1 つでも生きていなければ、働き手が .gltf・.glb・.fbx から全部読み直す（8f。PBR のテクスチャだけが切れていても読み直さない。切れた物は、後で
        ///        PBR のシェーダーで LoadModel したときに、主のスレッドで解く。9e1b）。材質のテクスチャが生きていなければ、その仕事が済むまで済まない）。ほかの持ち手が頼んで読んでいる途中の物は、同じ仕事を分け合う。ファイルが無い・形の誤りの Error は働き手が出す
        ///        （後で同期の Load* を呼べば、同じ Error がもう 1 回出る。失敗は覚えない。OBJ の .mtl の Error だけは、形が読めれば Mesh の項目が中身を覚えるので、
        ///        後の LoadModel では出ない）。Model は形と、材質が使うテクスチャ（OBJ は .mtl も。glTF と FBX は埋め込みの画像も、働き手が形と同じ仕事で解く。8f、9m5）を読む
        ///        （Material は作らない。後の LoadModel が主のスレッドで作る）。
        ///        材質のテクスチャと .mtl が読めなくても、Model は失敗に数えない（LoadModel と同じく、後で白で描く。外を指す材質のテクスチャのパスは裏読みでは黙って飛ばし、
        ///        後の LoadModel が Error を出す）。シェーダーとフォントは裏で読まない（.cso は小さく、字は使うときにアトラスに入れる）。
        ///        裏読みの途中で同じ物を同期の Load* で読むと、待たずにその場で読み、後で届いた結果は捨てる（資源を二重に作らない）。
        [[nodiscard]] PreloadHandle RequestPreload(std::span<const AssetRequest> requests);

        /// @brief 画像の変換の置き場の数（置き場から読んだ数・変換した数・かかった時間。Backlog の 18。回帰テストの run.json に書く）。Initialize の前と
        ///        Finalize の後は、全部 0 の物。
        [[nodiscard]] TextureCacheStats GetTextureCacheStats() const { return m_textureCache ? m_textureCache->GetStats() : TextureCacheStats{}; }

        /// @brief 粗い段の置き場のフォルダを決める（Application が、利用者のフォルダの下を渡す。空なら段を作らない。DOD-2 の ⑥）。
        void SetMeshLodCacheFolder(std::filesystem::path folder) { m_meshLodCacheFolder = std::move(folder); }

        /// @brief 読み込んだ Mesh の粗い段を、裏で作るように頼む（置き場にあれば読むだけ。できたら Update が Mesh::SetLodMeshes で持たせる。DOD-2 の ⑥）。
        /// @param mesh     このマネージャーが読んで、使われている Mesh（スキンの物はだめ）
        /// @param settings 段の作り方
        /// @return 頼めたか、もう頼んであれば true。読んだ物でない、スキンの物、もう段がある、置き場が決まっていない、作り方が使えないときは Warn を出して false
        bool RequestMeshLods(const Mesh& mesh, MeshLodBuildSettings settings = {});

        /// @brief mesh の粗い段を作っている途中か。
        [[nodiscard]] bool IsMeshLodBuildPending(const Mesh& mesh) const;

        /// @brief 裏読みの結果を資源にする（Application が毎フレーム、フレームの頭（Scene の切り替えの前。フレームの外）で呼ぶ。8e の ②）。
        /// @note  まず、待つ持ち手がいなくなった仕事に取り消しの印を立てる（働き手は、始める前と、長い仕事の途中で見て、やめる）。次に、届いた結果を順に GPU の段にかけ、
        ///        1 つの束（ResourceUploader の Begin / End が 1 回）にまとめる。主の時間の予算（kPreloadMainBudgetMilliseconds）を超えたら、残りは次のフレームに回す
        ///        （少なくとも 1 件は行う。大きな 1 件は、予算と関係なくそのフレームを止める）。予算と比べるのは束を閉じる前の時間で、束を閉じる End の待ち
        ///        （Texture か Mesh を作ったときだけ。写しの終わりと、直接のキューに積まれた前のフレームの仕事が済むまで CPU が待つ）は予算の外。
        ///        Model の形が届いたら、キャッシュに無い材質のテクスチャの仕事を働き手に渡す。持ち手の全部が済んだら、Info を 1 行出す
        ///        （件数、失敗の数、読んだファイルのバイト、かかった時間、働き手の時間、主の時間と End の待ちとフレームの数）。
        void Update();

#if ENGINE_DEBUG_TOOLS
        /// @brief 裏読みの 1 件ごとに、働き手が仕事の前に待つ時間（資産の窓の「読み込みを遅くする」の欄が使う。手元の資産は小さいので、読み込みの画面を見るため。
        ///        FW12-DBG-001 のデバッグ機能）。
        /// @param milliseconds 待つ時間（ms。0 なら待たない）
        void SetPreloadDelayMilliseconds(std::uint32_t milliseconds);

        /// @brief 裏読みの 1 件ごとに、働き手が仕事の前に待つ時間（ms。SetPreloadDelayMilliseconds で決めた値）。
        [[nodiscard]] std::uint32_t GetPreloadDelayMilliseconds() const;

        /// @brief 裏読みの仕事のうち、結果を待っている数（取り消しの印が立った物も、結果が届くまで数える。資産の窓が出す）。
        [[nodiscard]] std::size_t GetPendingPreloadJobCount() const;

        /// @brief 裏読みの結果のうち、届いて GPU の段を待っている数（資産の窓が出す）。
        [[nodiscard]] std::size_t GetArrivedPreloadResultCount() const;

        /// @brief キャッシュの全部の項目（解放済みも）を写す（資産の窓が読む。FW12-DBG-001 のデバッグ機能）。
        /// @return 種類の順（テクスチャ、Mesh、モーション、音、シェーダー（8h））、同じ種類の中は鍵（正規化して英字を小文字にした相対パス。シェーダーは desc の鍵）の順。持ち主を増やさない
        [[nodiscard]] std::vector<AssetCacheEntry> CollectCacheEntries() const;

        /// @brief テクスチャをファイルから読み直す頼み（ReloadPendingTextures で、同じ Texture の中身を作り直す。Material はそのまま新しい絵を使う）。
        /// @param relativePath 読み直すテクスチャ（LoadTexture と同じ決まり。CollectCacheEntries の m_relativePath を渡せばよい）
        /// @note  キャッシュに無いパスと、glTF の埋め込みの画像（ファイルが無い。8f）は、Warn を出して何もしない。同じパスを 2 回頼んでも 1 回だけ読み直す。
        void RequestTextureReload(const std::filesystem::path& relativePath);

        /// @brief テクスチャの読み直しと、Game のシェーダーの読み直し（8h）で読むフォルダを決める（Application が、ApplicationSettings::m_projectAssetSourceDirectory を渡す）。
        /// @param root 読むフォルダ（リポジトリの Assets を想定する。空なら Initialize で渡した資産のフォルダ）。相対パスは、キャッシュの項目のパスと同じ
        /// @note  LoadTexture は、いつも Initialize で渡したフォルダ（実行ファイルの隣の Assets）から読む。そのため、読み直したテクスチャが解放された後に
        ///        LoadTexture で読むと、Initialize のフォルダの絵に戻る。Game のシェーダーの元（Assets/Shaders の .hlsl）は、ビルドが実行ファイルの隣に写さないので、
        ///        このフォルダを決めていない（空の）ときは、Game のシェーダーを読み直さない（RenderSystem::ReloadShaders が Error の文で断る。HasAssetReloadRoot）。
        ///        Finalize で空に戻る。
        void SetAssetReloadRoot(std::filesystem::path root) { m_assetReloadRoot = std::move(root); }

        /// @brief テクスチャとシェーダーの読み直しで読むフォルダ（SetAssetReloadRoot で決めた物。空なら Initialize で渡した資産のフォルダ）。
        /// @return 読むフォルダ
        [[nodiscard]] const std::filesystem::path& GetAssetReloadRoot() const { return m_assetReloadRoot.empty() ? m_projectAssetRoot : m_assetReloadRoot; }

        /// @brief 読み直しのフォルダを SetAssetReloadRoot で決めたか（空でないか）。決めていなければ、Game のシェーダーの元は読めない（SetAssetReloadRoot の注釈。8h）。
        [[nodiscard]] bool HasAssetReloadRoot() const { return !m_assetReloadRoot.empty(); }

        /// @brief 頼まれたテクスチャを読み直す（Application が、描画の後に呼ぶ。描画の間に SRV を差し替えないため）。
        /// @note  画像を先に読み、読めなければ Error を出して前の中身のまま（Texture::Create の失敗だけは空になる）。解放済みの項目は Warn を出して何もしない。
        ///        大きさは変わってよい。Material のアルファの使い方（LoadModel が読んだときに決めた Blend）は変えない。
        void ReloadPendingTextures();

        /// @brief Game のシェーダー（LoadShader）の読み直しの材料を集める（RenderSystem::ReloadShaders が使う。8h）。
        /// @return 読んだ Shader（AssetManager が Finalize まで持つ）のうち、起動時の .cso の形を読めた物ごとの材料（Shader を強く持つので、読み直しの間だけ持つ）。元の .hlsl は、Game の物が
        ///         GetAssetReloadRoot() の Shaders からの相対パス、Engine の物が名前だけ（Engine の元のフォルダは RenderSystem がつなぐ）
        [[nodiscard]] std::vector<GameShaderReloadEntry> CollectShaderReloadEntries() const;

        /// @brief Game の計算シェーダー（LoadComputeShader）の読み直しの材料を集める（RenderSystem::ReloadShaders が使う。9e4）。決まりは CollectShaderReloadEntries と同じ。
        [[nodiscard]] std::vector<ComputeShaderReloadEntry> CollectComputeShaderReloadEntries() const;
#endif

    private:
        /// @brief テクスチャのキャッシュの 1 項目。
        struct TextureEntry {
            std::filesystem::path m_relativePath;                                   ///< 読んだときの相対パス（正規化したもの。Warn に出す。glTF の埋め込みの画像は「モデルのパス#images/番号」）
            std::array<std::weak_ptr<Texture>, kTextureColorSpaceCount> m_textures; ///< 色の空間（TextureColorSpace の番号）ごとの Texture。使われている間だけ lock できる（CPP-OWN-002。9e1）
            std::array<bool, kTextureColorSpaceCount> m_isLoaded{};                 ///< その色の空間で一度でも読んだか（資産の窓の一覧と Finalize の Warn に出す行）
            bool m_isEmbedded = false;                                              ///< glTF の埋め込みの画像か（ファイルが無いので、読み直さない。8f）

            /// @brief colorSpace の Texture（使われていなければ nullptr）。
            [[nodiscard]] std::shared_ptr<Texture> Lock(TextureColorSpace colorSpace) const { return m_textures[static_cast<std::size_t>(colorSpace)].lock(); }
        };

        /// @brief Mesh のキャッシュの 1 項目。
        /// @note  PmxMaterialTable と MaterialLibraryContents と GltfMaterialTable は AssetDecoding.h で定義する（このヘッダに PmxParser.h と ObjParser.h と GltfParser.h を
        ///        include しないため）。
        struct MeshEntry {
            std::filesystem::path m_relativePath;                                     ///< 読んだときの相対パス（正規化したもの。Finalize の Warn に出す）
            std::weak_ptr<Mesh> m_mesh;                                               ///< 使われている間だけ lock できる（CPP-OWN-002）
            std::vector<std::string> m_materialLibraries;                             ///< mtllib の名前（書いたまま。LoadModel が 2 回目に使う。PMX と glTF なら空）
            std::unique_ptr<const PmxMaterialTable> m_pmxMaterials;                   ///< PMX の材質の表（この項目だけが持つ。LoadModel が 2 回目に使う。OBJ と glTF なら nullptr）
            std::shared_ptr<const MaterialLibraryContents> m_materialLibraryContents; ///< OBJ の .mtl から集めた材質（最初の LoadModel が読んで覚える。読む前と PMX と glTF は nullptr。8e の ①）
            std::shared_ptr<const GltfMaterialTable> m_gltfMaterials;                 ///< glTF の材質の表と埋め込みの画像（LoadModel が写さずに使う。OBJ と PMX なら nullptr。8f）
        };

        /// @brief モーションのキャッシュの 1 項目。
        struct MotionEntry {
            std::filesystem::path m_relativePath;     ///< 読んだときの相対パス（正規化したもの。Finalize の Warn に出す）
            std::weak_ptr<const MotionClip> m_motion; ///< 使われている間だけ lock できる（CPP-OWN-002）
        };

        /// @brief Material の資産のキャッシュの 1 項目（エンジン化の E2 ③）。
        struct MaterialEntry {
            std::filesystem::path m_relativePath; ///< 読んだときの相対パス（正規化したもの。参照の文字に使う）
            std::weak_ptr<Material> m_material;   ///< 使われている間だけ lock できる（CPP-OWN-002）
        };

        /// @brief 音のキャッシュの 1 項目。
        struct SoundEntry {
            std::filesystem::path m_relativePath;   ///< 読んだときの相対パス（正規化したもの。Finalize の Warn に出す）
            std::weak_ptr<const SoundClip> m_sound; ///< 使われている間だけ lock できる（CPP-OWN-002）
        };

        /// @brief Game のシェーダー（LoadShader）のキャッシュの 1 項目（8h）。
        struct ShaderEntry {
            std::filesystem::path m_relativePath; ///< 表示の名前（Shaders/<VS の名前>+<PS の名前>。資産の窓と Finalize の Warn に出す）
            std::shared_ptr<Shader> m_shader;     ///< Finalize まで持つ（使われなくなっても手放さない。PSO の表の鍵が Shader の番地と版なので。LoadShader の注釈）
            ShaderDesc m_desc;                    ///< 読んだときの desc（書いたまま）
#if ENGINE_DEBUG_TOOLS
            std::vector<GameShaderSourceFile> m_sourceFiles; ///< 読み直しの材料（VS、PS、（スキンの版の VS）、（レイの影の版の PS）の順。m_isReloadable が false なら空）
            bool m_isReloadable = false;                     ///< 全部の .cso の形を読めたか（読めなければ読み直さない）
#endif
        };

        /// @brief Game の計算シェーダー（LoadComputeShader）のキャッシュの 1 項目（9e4）。
        struct ComputeShaderEntry {
            std::filesystem::path m_relativePath;    ///< 表示の名前（Shaders/<CS の名前>。Finalize の Warn に出す）
            std::shared_ptr<ComputeShader> m_shader; ///< Finalize まで持つ（PSO の表の鍵が ComputeShader の番地と版なので）
#if ENGINE_DEBUG_TOOLS
            GameShaderSourceFile m_sourceFile; ///< 読み直しの材料（m_isReloadable が false なら使わない）
            bool m_isReloadable = false;       ///< .cso の形を読めたか（読めなければ読み直さない）
#endif
        };

        /// @brief フォントのキャッシュの 1 項目。
        struct FontEntry {
            std::wstring m_familyName; ///< LoadFont に渡したときのファミリーの名前（Finalize の Warn に出す）
            FontWeight m_weight = FontWeight::Normal;
            std::weak_ptr<Font> m_font; ///< 使われている間だけ lock できる（CPP-OWN-002）
        };

        /// @brief LoadMeshFile の結果。
        struct MeshLoadResult {
            std::shared_ptr<Mesh> m_mesh;                             ///< 読めなければ nullptr
            std::filesystem::path m_key;                              ///< キャッシュの鍵（m_mesh があるときだけ。LoadModel が .mtl の材質を項目に覚える。8e の ①）
            std::filesystem::path m_relativePath;                     ///< 正規化した相対パス（m_mesh があるときだけ。glTF の埋め込みの画像の名前に使う。8f）
            std::vector<std::string> m_materialLibraries;             ///< その .obj の mtllib の名前（キャッシュの項目の写し）
            std::unique_ptr<PmxMaterialTable> m_pmxMaterials;         ///< その .pmx の材質の表（キャッシュの項目の写し。OBJ と glTF なら nullptr）
            std::shared_ptr<const GltfMaterialTable> m_gltfMaterials; ///< その glTF の材質の表（キャッシュの項目と分け合う。OBJ と PMX なら nullptr。8f）
            std::string m_error;                                      ///< 呼んだ側が出す Error の文（空なら無い。パーサーと TryPrepareMeshData と Mesh::Create の Error は、それぞれが出す）
        };

        /// @brief キャッシュを引き、無ければ .obj、.pmx、.gltf、.glb、.fbx か .vrm を読んで Mesh を作り、キャッシュに入れる（LoadMesh と LoadModel が共有する）。
        /// @param relativePath Game が書いたパス
        /// @param kind         Error の文に入れる資産の種類（LoadMesh は "mesh"、LoadModel は "model"）
        /// @return m_mesh は、読めなければ nullptr（Error の文は m_error。発生元が LoadMesh と LoadModel になるように、呼んだ側が出す）
        [[nodiscard]] MeshLoadResult LoadMeshFile(const std::filesystem::path& relativePath, std::string_view kind);

        /// @brief 呼んだのが Initialize を呼んだスレッドか（初期化の前と Finalize の後は、どのスレッドでも true。SaveStore と同じ形。8e の ①）。
        [[nodiscard]] bool IsOnOwnerThread() const { return m_graphicsDevice == nullptr || std::this_thread::get_id() == m_ownerThread; }

        /// @brief CPU の段の頼みを作る（フルパスは Assets のフォルダ / relative）。
        [[nodiscard]] AssetFileRequest MakeFileRequest(const std::filesystem::path& writtenPath, std::filesystem::path relative, std::filesystem::path key) const;

        /// @brief GPU の段: CPU の段が作ったテクスチャの中身から Texture を作り、キャッシュに入れる（使われなくなって切れた項目は上書きする。8e の ①）。
        /// @param isEmbedded glTF の埋め込みの画像か（key と relative は「モデルのパス#images/番号」。読み直さない。8f）
        /// @return 作れなければ nullptr（Error は Texture::Create が出す）
        [[nodiscard]] std::shared_ptr<Texture> AddTexture(std::filesystem::path key, std::filesystem::path relative, const TextureData& data, bool isEmbedded);

        /// @brief テクスチャのキャッシュの、key と色の空間の Texture（無いか、使われていなければ nullptr。9e1）。
        [[nodiscard]] std::shared_ptr<Texture> FindLiveTexture(const std::filesystem::path& key, TextureColorSpace colorSpace) const;

        /// @brief GPU の段: CPU の段が作った Mesh の中身（と mtllib の名前か、PMX か glTF の材質の表）から Mesh を作り、キャッシュに入れる（8e の ①）。
        /// @param decoded CPU の段の結果（m_data があること。中身を受け取る。大きな値なので && で受け、写しを型で防ぐ。8e のレビュー C7）
        /// @return 作れなければ m_mesh が nullptr（Error は Mesh::Create が出す）。作れたら、mtllib の名前と PMX の材質の表の写しと、glTF の材質の表
        ///         （写さずに分け合う）も入れる
        [[nodiscard]] MeshLoadResult AddMesh(std::filesystem::path key, std::filesystem::path relative, DecodedMesh&& decoded);

        /// @brief GPU の段（GPU には触れない）: CPU の段が解いたモーションを共有の物にし、キャッシュに入れる（8e の ①）。
        [[nodiscard]] std::shared_ptr<const MotionClip> AddMotion(std::filesystem::path key, std::filesystem::path relative, MotionClip&& clip);

        /// @brief 裏読みの仕事を帳簿に足し、新しい仕事なら働き手に渡す（同じ種類と鍵の仕事が待っていれば、待ち手を足すだけ。取り消しの印が立った仕事は分け合わず、
        ///        新しい仕事を作る。AssetPreloadTracker::AddWaiter。8e の ②）。
        /// @param kind           仕事の種類
        /// @param textureColorSpace テクスチャの仕事の色の空間（ほかの種類は kDefaultTextureColorSpace。9e1）
        /// @param writtenPath    Game が書いたパス（Error の文に出す）
        /// @param relative       正規化した相対パス
        /// @param key            キャッシュの鍵
        /// @param state          待つ持ち手の状態
        /// @param itemIndex      状態の中の項目の番号
        /// @param isModelTexture Model の項目が、材質のテクスチャを待つか
        void EnqueueLoadJob(AssetLoadKind kind, TextureColorSpace textureColorSpace, const std::filesystem::path& writtenPath, std::filesystem::path relative, std::filesystem::path key,
            const std::shared_ptr<PreloadState>& state, std::size_t itemIndex, bool isModelTexture);

        /// @brief 届いた 1 件の結果を GPU の段にかけ、待つ持ち手に渡す（取り消された仕事と、待ち手のいない仕事は捨てる。8e の ②）。
        /// @param result        届いた結果（中身を受け取る。大きな値なので && で受け、写しを型で防ぐ）
        /// @param touchedStates このフレームに進んだ持ち手の状態（主の時間を数える）
        void ApplyLoadResult(AssetLoadResult&& result, std::vector<std::shared_ptr<PreloadState>>& touchedStates);

        /// @brief Model の項目の、材質のテクスチャを頼む（キャッシュに生きている物は持ち、無い物は仕事を渡して待つ。全部そろっていれば項目を済ませる。8e の ②）。
        /// @param texturePaths     既定の色の空間（Color）で読むテクスチャ（CollectModelTexturePaths）
        /// @param dataTexturePaths データの絵（Data）で読むテクスチャ（glTF の金属と粗さ、法線マップ、遮蔽。CollectGltfDataTexturePaths。9e1b）
        void RequestModelTextures(const std::shared_ptr<PreloadState>& state, std::size_t itemIndex, std::span<const std::filesystem::path> texturePaths,
            std::span<const std::filesystem::path> dataTexturePaths);

        /// @brief 済んだ持ち手の Info を 1 回だけ出し、見ている列から外す（8e の ②）。
        void ReportFinishedPreloads();

        /// @brief GPU の段（GPU には触れない）: CPU の段が解いた音を共有の物にし、キャッシュに入れる（8e の ①）。
        [[nodiscard]] std::shared_ptr<const SoundClip> AddSound(std::filesystem::path key, std::filesystem::path relative, SoundClip&& clip);

        /// @brief LoadModel の中で、PMX の材質の表から、サブメッシュの順に Material を作る（テクスチャは LoadTexture で取る）。
        /// @param pmxPath Game が書いた .pmx のパス（共有トゥーンの Warn に出す）
        /// @param table   材質の表（テクスチャは Assets からの / 区切りのパスにしてある）
        /// @param shader  作る Material のシェーダー
        [[nodiscard]] std::vector<std::shared_ptr<Material>> CreatePmxMaterials(const std::filesystem::path& pmxPath, const PmxMaterialTable& table,
            const std::shared_ptr<Shader>& shader);

        /// @brief LoadModel の中で、glTF の材質の表から、サブメッシュの順に Material を作る（外のファイルの画像は LoadTexture で、埋め込みの画像は
        ///        LoadEmbeddedTexture で取る。8f）。テクスチャの色の空間は使い道で決める（基本色と発光は色の絵、金属と粗さ・法線マップ・遮蔽はデータの絵。9e1b）。
        ///        PBR の値の欄（金属、粗さ、法線の強さ、遮蔽の強さ、発光の色）と光を当てない印は、どの Material にも写す。PBR のテクスチャ（金属と粗さ、法線マップ、
        ///        遮蔽、発光）は、シェーダーが PBR の欄を読むとき（Shader::IsPbrShading）だけ読んで貼る。発光も、これで分ける: 読むシェーダーには発光の色とテクスチャと
        ///        強さを（発光のテクスチャが書いてあるのに読めなかった材質は、白で全体を光らせずに光らせない）、読まないシェーダー（Lit）には強さだけ（基本色のまま
        ///        光らせる。発光のテクスチャが書いてある材質は、読めなかった物も、光る場所を表せないので光らせない）。どちらの Warn も、光るはずだった材質
        ///        （emissiveFactor × 強さが 0 より大きい。PBR は光を当てない印の無い物）があるときだけ、LoadModel のたびに 1 回出す（PMX の共有トゥーンの Warn と同じ）。
        /// @param modelPath     Game が書いたモデルのパス（埋め込みの画像の Error に出す）
        /// @param modelKey      モデルのキャッシュの鍵（埋め込みの画像のテクスチャの鍵を作る）
        /// @param modelRelative モデルの正規化した相対パス（埋め込みの画像のテクスチャの名前を作る）
        /// @param table         材質の表（外の画像は Assets からの / 区切りのパスにしてある）
        /// @param shader        作る Material のシェーダー
        [[nodiscard]] std::vector<std::shared_ptr<Material>> CreateGltfMaterials(const std::filesystem::path& modelPath, const std::filesystem::path& modelKey,
            const std::filesystem::path& modelRelative, const GltfMaterialTable& table, const std::shared_ptr<Shader>& shader);

        /// @brief 参照の "<モデル>#images/<番号>" のテクスチャを、モデルの材質の表から取る（エンジン化の E2 ②）。
        /// @return 読めなければ nullptr（Warn か Error を出す）
        [[nodiscard]] std::shared_ptr<Texture> LoadEmbeddedTextureReference(const std::filesystem::path& modelPath, std::uint32_t imageIndex, TextureColorSpace colorSpace);

        /// @brief glTF の埋め込みの画像のテクスチャを、キャッシュから取るか、バイトから解いて作る（主のスレッドの CPU の段と GPU の段。8f）。
        /// @param modelPath     Game が書いたモデルのパス（Error に出す）
        /// @param modelKey      モデルのキャッシュの鍵
        /// @param modelRelative モデルの正規化した相対パス
        /// @param image         埋め込みの画像
        /// @param colorSpace    色の空間（使い道で決まる。キャッシュの鍵の一部。9e1b）
        /// @return 読めなければ nullptr（Error は ImageLoader と TryPrepareTextureData と Texture::Create が出す）
        [[nodiscard]] std::shared_ptr<Texture> LoadEmbeddedTexture(const std::filesystem::path& modelPath, const std::filesystem::path& modelKey,
            const std::filesystem::path& modelRelative, const GltfImageData& image, TextureColorSpace colorSpace);

        /// @brief glTF のモデルの埋め込みの画像の使い方（画像と色の空間の組。CollectGltfImageUses）のうち、テクスチャがキャッシュに生きている物を集める
        ///        （裏読みの持ち手が持つ。8f。9e1b から使い方ごと）。
        /// @param modelKey モデルのキャッシュの鍵
        /// @param table    材質の表
        /// @return 生きているテクスチャ（使い方の数より少なければ、生きていない物がある）
        [[nodiscard]] std::vector<std::shared_ptr<Texture>> CollectLiveEmbeddedTextures(const std::filesystem::path& modelKey, const GltfMaterialTable& table) const;

        /// @brief ファイルから読んで項目を作ったことを数える（資産の窓の「読んだ回数」。ENGINE_DEBUG_TOOLS でなければ何もしない）。
        /// @param kind 資産の種類
        /// @param key  キャッシュの鍵
        void CountLoad(AssetKind kind, const std::filesystem::path& key);

        GraphicsDevice* m_graphicsDevice = nullptr;               ///< 借用（DX11-RES-004、CPP-OWN-003）
        std::thread::id m_ownerThread;                            ///< Initialize を呼んだスレッド（使えるのはこのスレッドだけ。8e の ①）
        std::filesystem::path m_projectAssetRoot;                 ///< Game の資産のフォルダ
        std::unique_ptr<ImageLoader> m_imageLoader;               ///< WIC で画像を読む部品
        std::unique_ptr<TextureCache> m_textureCache;             ///< 画像の変換の置き場（Initialize で作り、働き手を止めた後に手放す。Backlog の 18）
        std::map<std::filesystem::path, TextureEntry> m_textures; ///< 鍵は正規化して英字を小文字にした相対パス
        std::map<std::filesystem::path, MeshEntry> m_meshes;      ///< 鍵はテクスチャと同じ作り方
        std::map<std::filesystem::path, MotionEntry> m_motions;   ///< 鍵はテクスチャと同じ作り方
        std::map<std::filesystem::path, SoundEntry> m_sounds;     ///< 鍵はテクスチャと同じ作り方
        std::map<std::filesystem::path, MaterialEntry> m_materialAssets; ///< Material の資産（LoadMaterial）。鍵はテクスチャと同じ作り方（エンジン化の E2 ③）
        MaterialFileReader m_materialFileReader;                  ///< .material.json の読み手（SetMaterialFileReader。エンジン化の E2 ③）
        std::map<std::wstring, ShaderEntry> m_shaders;            ///< 鍵は desc の 4 つのパス（テクスチャと同じ作り方の鍵）と頂点の形を | でつないだ物（8h）
        std::map<std::filesystem::path, ComputeShaderEntry> m_computeShaders; ///< 鍵はテクスチャと同じ作り方（9e4）
        std::filesystem::path m_engineShaderDirectory;            ///< Engine のシェーダー（.cso）のフォルダ（desc の EngineAssets/Shaders/ の読み替え先。8h）

        std::unique_ptr<FontLoader> m_fontLoader;                         ///< DirectWrite でシステムのフォントを開く部品（Initialize に失敗しても持つ。LoadFont が断る）
        std::map<std::pair<std::wstring, FontWeight>, FontEntry> m_fonts; ///< 鍵は英字を小文字にしたファミリーの名前と太さ
        std::map<std::string, std::shared_ptr<Mesh>, std::less<>> m_builtinMeshes;     ///< 基本形（"cube" など。初めて頼まれたときに作り、Finalize まで持つ。エンジン化の E2 ②）
        std::map<std::string, std::shared_ptr<Shader>, std::less<>> m_standardShaders; ///< 標準のシェーダーの名前の表（RegisterStandardShader。Finalize で手放す。エンジン化の E2 ②）

        std::unique_ptr<MediaFoundationDecoder> m_soundDecoder; ///< Media Foundation で音を解く部品（主のスレッド用。Initialize に失敗しても持つ。MP3 などの LoadSound が断る。8g）

        // 裏読み（8e の ②）。働き手と共有するのは、AssetLoadWorker の中の結果の列と、仕事ごとの取り消しの印だけ（ほかは主のスレッドだけが触る）
        std::unique_ptr<AssetLoadWorker> m_loadWorker;         ///< 働き手（Initialize で作り、Finalize で止める）
        std::unique_ptr<AssetPreloadTracker> m_preloadTracker; ///< 帳簿（仕事の表、待ち手、取り消しの印、鍵の対応、済んだ持ち手の見張り。8e のレビュー T5）
        /// @brief 粗い段を作っている途中の仕事（DOD-2 の ⑥）。
        struct PendingMeshLod final {
            std::uint64_t m_id = 0;
            std::weak_ptr<Mesh> m_mesh;                      ///< 段を持たせる Mesh（待っている間に手放されたら、結果を捨てる）
            const Mesh* m_address = nullptr;                 ///< 同じ Mesh の頼みを 1 つにする（比べるだけ）
            std::shared_ptr<std::atomic<bool>> m_cancelFlag; ///< Mesh が手放されたときと Finalize で立てる
        };

        /// @brief 届いた粗い段を Mesh にして持たせ、手放された Mesh の仕事を取り消す（Update が呼ぶ）。
        void ProcessMeshLodResults();

        std::unique_ptr<MeshLodBuildWorker> m_meshLodWorker;   ///< 粗い段の働き手（初めて頼まれたときに作る）
        std::vector<PendingMeshLod> m_pendingMeshLods;         ///< 作っている途中の仕事
        std::uint64_t m_nextMeshLodJobId = 1;
        std::filesystem::path m_meshLodCacheFolder;            ///< 粗い段の置き場（空なら作らない）
        std::vector<AssetLoadResult> m_arrivedLoadResults;     ///< 届いて GPU の段を待っている結果（届いた順）
#if ENGINE_DEBUG_TOOLS
        std::map<std::pair<AssetKind, std::filesystem::path>, std::uint32_t> m_loadCounts; ///< 種類と鍵ごとの、ファイルから読んだ回数（項目を上書きしても残す）
        std::vector<std::filesystem::path> m_pendingTextureReloads;                        ///< 読み直しを頼まれたテクスチャの鍵（重ならない）
        std::filesystem::path m_assetReloadRoot;                                           ///< テクスチャとシェーダーの読み直しで読むフォルダ（空なら、テクスチャは m_projectAssetRoot から読み、Game のシェーダーは読み直さない）
#endif
    };
} // namespace Engine
