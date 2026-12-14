#include "Engine/Graphics/Resources/AssetManager.h"

#include "Engine/Graphics/Resources/GltfParser.h"
#include "Engine/Graphics/Resources/MeshLodBuilder.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <tuple>
#include <utility>

#include "Engine/Graphics/Animation/MotionClip.h"
#include "Engine/Graphics/ComputeShader.h"
#include "Engine/Graphics/Font.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/MeshData.h"
#include "Engine/Graphics/MeshPrimitives.h"
#include "Engine/Graphics/Resources/AssetDecoding.h"
#include "Engine/Graphics/Resources/AssetLoadWorker.h"
#include "Engine/Graphics/Resources/AssetPreloadTracker.h"
#include "Engine/Graphics/Resources/FontFace.h"
#include "Engine/Graphics/Resources/FontLoader.h"
#include "Engine/Graphics/Resources/GltfParser.h"
#include "Engine/Graphics/Resources/ImageLoader.h"
#include "Engine/Graphics/Resources/ObjParser.h"
#include "Engine/Graphics/Resources/PmxParser.h"
#include "Engine/Graphics/ResourceUploader.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Graphics/Texture.h"
#include "Engine/Graphics/TextureData.h"
#include "Engine/Graphics/VertexTypes.h"
#include "Engine/Platform/Audio/MediaFoundationDecoder.h"
#include "Engine/Platform/Audio/SoundClip.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/FileRead.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/Math/Vector4.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        // パスの鍵（TryMakeAssetKey）、/ 区切り（ToSlashSeparated）、ファイルが無いときの文（FormatAssetFileNotFound）は、CPU の段と共有するので AssetDecoding.h にある（8e の ①）

        /// @brief Game のシェーダー（LoadShader）の desc の 1 つの欄の指し先（8h）。
        struct ShaderSourceRef {
            std::filesystem::path m_relative; ///< 正規化した相対パス（Game の物は Assets/Shaders から。Engine の物は名前だけ）
            std::filesystem::path m_key;      ///< 鍵（英字を小文字にした物。Engine の物は engineassets/shaders/ の頭が付いたまま）
            bool m_isEngine = false;          ///< Engine の標準のフォルダの物か
        };

        /// @brief 英字の A〜Z を小文字にした名前の終わりが suffix（小文字の "vs.hlsl" など）か。
        [[nodiscard]] bool HasShaderFileSuffix(const std::filesystem::path& path, std::string_view suffix) {
            std::string name = PathToUtf8(path.filename());
            for (char& character : name) {
                character = character >= 'A' && character <= 'Z' ? static_cast<char>(character - 'A' + 'a') : character;
            }
            return name.ends_with(suffix);
        }

        /// @brief desc の 1 つの欄（Game が書いた .hlsl のパス）を解く。Assets/Shaders からの相対パスか、EngineAssets/Shaders/<名前>（Engine の標準の物）。
        /// @param written  Game が書いたパス
        /// @param suffix   名前の終わり（"VS.hlsl" か "PS.hlsl"。英字の大文字小文字は区別しない）
        /// @param role     Error の文に入れる役（"vertex shader" など）
        /// @param outRef   解いた指し先
        /// @param outError 解けなかった理由（Error の文）
        /// @return 解けたら true
        [[nodiscard]] bool TryResolveShaderSource(const std::filesystem::path& written, std::string_view suffix, std::string_view role, ShaderSourceRef& outRef, std::string& outError) {
            std::filesystem::path relative;
            std::filesystem::path key;
            if (!TryMakeAssetKey(written, relative, key)) {
                outError = std::format("failed: the {} path must be relative and stay inside Assets/Shaders ({}).", role, PathToUtf8(written));
                return false;
            }
            std::string lowerSuffix(suffix);
            for (char& character : lowerSuffix) {
                character = character >= 'A' && character <= 'Z' ? static_cast<char>(character - 'A' + 'a') : character;
            }
            if (!HasShaderFileSuffix(relative, lowerSuffix)) {
                outError = std::format("failed: the {} file name must end with {} ({}).", role, suffix, PathToUtf8(written));
                return false;
            }
            // 頭が EngineAssets/Shaders/ なら Engine の標準の物（名前だけを残す。Engine のフォルダにサブフォルダは無い）
            auto part = key.begin();
            if (part != key.end() && *part == std::filesystem::path(L"engineassets")) {
                ++part;
                const bool isShadersFolder = part != key.end() && *part == std::filesystem::path(L"shaders");
                const bool isName = isShadersFolder && std::next(part) != key.end() && std::next(part, 2) == key.end();
                if (!isName) {
                    outError = std::format("failed: an engine shader is written as EngineAssets/Shaders/<name>.hlsl ({}).", PathToUtf8(written));
                    return false;
                }
                outRef.m_relative = relative.filename();
                outRef.m_key = std::move(key);
                outRef.m_isEngine = true;
                return true;
            }
            outRef.m_relative = std::move(relative);
            outRef.m_key = std::move(key);
            outRef.m_isEngine = false;
            return true;
        }

        /// @brief 読んだファイルの中身（文字列）を、バイトの列として見る（Shader::LoadFromBytecode とリフレクションに渡す）。
        [[nodiscard]] std::span<const std::byte> AsShaderBytes(const std::string& text) { return std::as_bytes(std::span<const char>(text.data(), text.size())); }

        /// @brief 1 回の LoadModel の中で読んだテクスチャ（鍵は Assets からの / 区切りのパス。読めなかったものも nullptr で覚える）。
        using LoadedTextures = std::map<std::filesystem::path, std::shared_ptr<Texture>>;

        /// @brief 1 回の LoadModel の中で、1 つのパスにつき LoadTexture を 1 回だけ呼ぶ（OBJ と PMX と glTF の LoadModel で共通）。
        /// @note  LoadTexture は失敗を覚えないので、表が無いと、同じ無いテクスチャを指す材質の数だけ Error が出る。
        /// @return 読めなければ nullptr（LoadTexture が Error を出す。2 回目からは出さない）
        /// @param colorSpace 色の空間（同じ表には、同じ色の空間のテクスチャだけを入れる。glTF のデータの絵は別の表。9e1b）
        [[nodiscard]] std::shared_ptr<Texture> LoadTextureOnce(AssetManager& assets, LoadedTextures& textures, const std::filesystem::path& path,
            TextureColorSpace colorSpace = kDefaultTextureColorSpace) {
            const auto [found, isNew] = textures.try_emplace(path);
            if (isNew) {
                found->second = assets.LoadTexture(path, colorSpace);
            }
            return found->second;
        }

        /// @brief 基本色のテクスチャを貼り、透ける画素があれば混ぜて描く Material にする（OBJ と PMX の LoadModel で共通）。
        /// @param material 貼る先
        /// @param texture  基本色のテクスチャ（nullptr なら貼らず、モードも変えない。基本色だけで描く）
        void ApplyBaseColorTexture(Material& material, const std::shared_ptr<Texture>& texture) {
            material.SetBaseColorTexture(texture);
            // テクスチャにアルファが 255 でない画素があれば、いつも混ぜて描く（MMD の表情の材質のように、テクスチャのアルファで
            // 重ねるもの。モーフで A を 1 にしても混ぜる）。無ければ既定の Opaque のまま。切り抜きは選ばない
            if (texture != nullptr && texture->HasTransparentPixels()) {
                material.SetAlphaMode(AlphaMode::Blend);
            }
        }

        /// @brief 読み込みの写し（Mesh::Create と Texture::Create が ResourceUploader に積む物）を、この物が生きている間はまとめて、End の待ちを 1 回にする。
        /// @note  開いていなければ Begin で開き、開いた側だけが、この物が終わるときに End で閉じる（開いていれば、外の物に乗る）。Begin が失敗したときは開かないままにし、
        ///        Mesh と Texture が自分で開いて閉じる（Error は ResourceUploader が出す）。End の失敗の Error も ResourceUploader が出す。
        class UploadBatch final {
        public:
            explicit UploadBatch(ResourceUploader& uploader) : m_uploader(uploader), m_opensHere(!uploader.IsOpen() && uploader.Begin()) {}
            ~UploadBatch() {
                if (m_opensHere) {
                    (void)m_uploader.End(); // 出せなければ Error は ResourceUploader が出す（Mesh と Texture は作ってあるが、中身は写っていない）
                }
            }
            UploadBatch(const UploadBatch&) = delete;
            UploadBatch& operator=(const UploadBatch&) = delete;

        private:
            ResourceUploader& m_uploader; ///< 借用
            bool m_opensHere;             ///< この物が開いたか（開いた側だけが閉じる）
        };

        /// @brief 裏読みの GPU の段にかける主の時間の予算（ms。1 回の Update の中で超えたら、残りは次のフレームに回す。少なくとも 1 件は行う。
        ///        推測の値で、手元で測って README に書く。8e の ②）。
        constexpr double kPreloadMainBudgetMilliseconds = 4.0;

        /// @brief 裏読みの頼みの種類を、働き手の仕事の種類にする。
        /// @note  今は 1 対 1 だが、Game が頼む種類（AssetRequestKind）と働き手の内側の仕事の種類（AssetLoadKind）は分けておく（Model の .mtl と材質の一覧だけを
        ///        読む仕事など、内側だけの種類を後で足すため。8e のレビュー C14。B5 の直しは後の段）。
        [[nodiscard]] AssetLoadKind ToLoadKind(AssetRequestKind kind) {
            switch (kind) {
            case AssetRequestKind::Texture:
                return AssetLoadKind::Texture;
            case AssetRequestKind::Mesh:
                return AssetLoadKind::Mesh;
            case AssetRequestKind::Model:
                return AssetLoadKind::Model;
            case AssetRequestKind::Motion:
                return AssetLoadKind::Motion;
            case AssetRequestKind::Sound:
                return AssetLoadKind::Sound;
            }
            // 種類を足して、ここを直し忘れた（/W4 では switch の抜けを知らせない）。黙ってテクスチャの仕事にしない
            ENGINE_ASSERT(false, "ToLoadKind does not handle the asset request kind.");
            return AssetLoadKind::Texture;
        }

        /// @brief 裏読みの頼みの拡張子が読める形式か（Load* と同じ決まり。テクスチャは WIC が決めるので見ない）。
        /// @return 読めなければ Load* と同じ文の Error の文。読めれば空
        [[nodiscard]] std::string CheckPreloadExtension(AssetRequestKind kind, const std::filesystem::path& writtenPath, const std::filesystem::path& key) {
            switch (kind) {
            case AssetRequestKind::Mesh:
            case AssetRequestKind::Model:
                if (!IsLoadableMeshExtension(key)) {
                    return FormatUnsupportedMeshFileType(kind == AssetRequestKind::Mesh ? "mesh" : "model", writtenPath);
                }
                break;
            case AssetRequestKind::Motion:
                if (!IsLoadableMotionExtension(key)) {
                    return FormatUnsupportedMotionFileType(writtenPath);
                }
                break;
            case AssetRequestKind::Sound:
                if (!IsLoadableSoundExtension(key)) {
                    return FormatUnsupportedSoundFileType(writtenPath);
                }
                break;
            case AssetRequestKind::Texture:
                break;
            }
            return {};
        }

        /// @brief MToon の陰のランプの高さ（行の数。Toon のシェーダーは線形で補って読む）。
        constexpr std::uint32_t kMToonRampHeight = 64;

        /// @brief VRM の MToon の値（0.x と 1.0）を、Material に写す（9 の段の 9m3 の ④ と 9m4。1.0 は 9m8c）。
        /// @note  輪郭線（どのシェーダーでも OutlinePass が描く）は、MToon の太さの形が World か Screen で太さが 0 より大きいときだけ。平均した法線は、
        ///        明示して on にする（VRoid の形は UV の継ぎ目で法線が分かれ、頂点の法線で押すと殻が割れる。輪郭線の既定も on）。
        ///        Toon のシェーダー: 陰のランプ（MakeMToonToonRamp）と基本色、加算のスフィア（_SphereAdd）、縁の光（_RimColor が黒でなければ）。
        ///        MToon のシェーダー（9m4）: 光の色と陰の色と境目、環境の光の向き、陰の色の絵（トゥーンの枡）、加算のマットキャップ、発光の色と絵、法線マップと強さ。
        ///        PBR のシェーダー: 金属 0・粗さ 1（推測: MToon は金属と粗さを持たない）、発光の色と絵、法線マップと強さ。ほかのシェーダーは輪郭線と両面だけ。
        template <typename LoadTexture, typename LoadRamp>
        void ApplyMToon(Material& material, const GltfMToonData& mtoon, bool isToonShading, bool isPbrShading, bool isMToonShading, const LoadTexture& loadTexture,
            const LoadRamp& loadRamp, bool& outHasMissingEmissiveTexture) {
            material.SetOutlineAveragedNormalsEnabled(true);
            // 発光と法線マップ（PBR と MToon のシェーダーが読む）
            const auto applyEmissionAndNormal = [&] {
                const Vector3 emission(std::clamp(mtoon.m_emissionColor.x, 0.0f, 1.0f), std::clamp(mtoon.m_emissionColor.y, 0.0f, 1.0f), std::clamp(mtoon.m_emissionColor.z, 0.0f, 1.0f));
                material.SetEmissiveColor(emission);
                bool isEmissiveTextureMissing = false;
                if (mtoon.m_emissionTexture.IsSpecified()) {
                    std::shared_ptr<Texture> emissiveTexture = loadTexture(mtoon.m_emissionTexture.m_path, mtoon.m_emissionTexture.m_image, TextureColorSpace::Color);
                    isEmissiveTextureMissing = emissiveTexture == nullptr;
                    material.SetEmissiveTexture(std::move(emissiveTexture));
                }
                // 発光の絵が書いてあるのに読めなかった材質は光らせない（枡が白になり、材質の全体が光るため。Warn は呼ぶ側が 1 回出す）
                const bool isEmissive = emission.x > 0.0f || emission.y > 0.0f || emission.z > 0.0f;
                material.SetEmissionStrength(isEmissive && !isEmissiveTextureMissing ? 1.0f : 0.0f);
                outHasMissingEmissiveTexture = outHasMissingEmissiveTexture || (isEmissive && isEmissiveTextureMissing);
                if (mtoon.m_normalTexture.IsSpecified()) {
                    material.SetNormalTexture(loadTexture(mtoon.m_normalTexture.m_path, mtoon.m_normalTexture.m_image, TextureColorSpace::Data));
                    if (std::isfinite(mtoon.m_normalScale)) {
                        material.SetNormalScale(mtoon.m_normalScale);
                    }
                }
            };
            const auto applySphereAdd = [&] {
                if (mtoon.m_sphereAddTexture.IsSpecified()) {
                    if (std::shared_ptr<Texture> sphere = loadTexture(mtoon.m_sphereAddTexture.m_path, mtoon.m_sphereAddTexture.m_image, TextureColorSpace::Color)) {
                        material.SetSphereTexture(std::move(sphere));
                        material.SetSphereMode(SphereMode::Add);
                    }
                }
            };
            const float outlineSize = ToMaterialOutlineSize(mtoon);
            if (outlineSize > 0.0f && std::isfinite(outlineSize)) {
                material.SetOutlineEnabled(true);
                material.SetOutlineSize(outlineSize);
                material.SetOutlineWidthSpace(mtoon.m_outlineWidthMode == GltfMToonOutlineWidthMode::Screen ? OutlineWidthSpace::Screen : OutlineWidthSpace::World);
                material.SetOutlineColor(Vector4(std::max(mtoon.m_outlineColor.x, 0.0f), std::max(mtoon.m_outlineColor.y, 0.0f), std::max(mtoon.m_outlineColor.z, 0.0f),
                    std::clamp(mtoon.m_outlineColor.w, 0.0f, 1.0f)));
                material.SetOutlineLightingMix(mtoon.m_isOutlineColorMixed ? mtoon.m_outlineLightingMix : 0.0f);
            }
            if (mtoon.m_isDoubleSided) {
                material.SetDoubleSided(true);
            }
            if (isMToonShading) {
                // MToon のシェーダー（9m4）: 基本色は光の当たる所の色のまま（A は、切り抜きの畳み込みの後の値を残す）。陰の色の絵はトゥーンの枡に置く
                material.SetBaseColor(Vector4(std::max(mtoon.m_color.x, 0.0f), std::max(mtoon.m_color.y, 0.0f), std::max(mtoon.m_color.z, 0.0f), material.GetBaseColor().w));
                // VRM の書き手は、MToon の材質に互換用の KHR_materials_unlit を付けることがある（推測）ので、MToon の値で描く材質は光を当てる
                material.SetUnlit(false);
                material.SetShadeColor(Vector3(std::max(mtoon.m_shadeColor.x, 0.0f), std::max(mtoon.m_shadeColor.y, 0.0f), std::max(mtoon.m_shadeColor.z, 0.0f)));
                material.SetShadeShift(mtoon.m_shadeShift);
                material.SetShadeToony(mtoon.m_shadeToony);
                material.SetIndirectLightIntensity(mtoon.m_indirectLightIntensity);
                material.SetMToonFormula(mtoon.m_isVrm1 ? MToonFormula::Vrm1 : MToonFormula::Vrm0);
                if (mtoon.m_shadeTexture.IsSpecified()) {
                    material.SetToonTexture(loadTexture(mtoon.m_shadeTexture.m_path, mtoon.m_shadeTexture.m_image, TextureColorSpace::Color));
                }
                applySphereAdd();
                applyEmissionAndNormal();
            }
            else if (isToonShading) {
                const MToonToonRamp ramp = MakeMToonToonRamp(mtoon, kMToonRampHeight);
                material.SetBaseColor(Vector4(ramp.m_baseColor.x, ramp.m_baseColor.y, ramp.m_baseColor.z, material.GetBaseColor().w));
                material.SetToonTexture(loadRamp(ramp));
                applySphereAdd();
                if (mtoon.m_rimColor.x > 0.0f || mtoon.m_rimColor.y > 0.0f || mtoon.m_rimColor.z > 0.0f) {
                    material.SetRimEnabled(true);
                    material.SetRimColor(Vector3(std::max(mtoon.m_rimColor.x, 0.0f), std::max(mtoon.m_rimColor.y, 0.0f), std::max(mtoon.m_rimColor.z, 0.0f)));
                    material.SetRimPower(std::max(mtoon.m_rimFresnelPower, 0.01f));
                }
            }
            else if (isPbrShading) {
                material.SetMetallic(0.0f);
                material.SetRoughness(1.0f);
                applyEmissionAndNormal();
            }
        }
    } // namespace

    // 持ち手の状態（PreloadState）と持ち手の口（PreloadHandle）は、帳簿と一緒に AssetPreloadTracker.cpp にある（8e のレビュー T5）

    AssetManager::AssetManager() = default;

    AssetManager::~AssetManager() { Finalize(); }

    bool AssetManager::Initialize(GraphicsDevice& graphicsDevice, std::filesystem::path projectAssetRoot, std::filesystem::path engineShaderDirectory,
        std::filesystem::path textureCacheFolder) {
        if (m_graphicsDevice != nullptr) {
            return true;
        }
        if (projectAssetRoot.empty()) {
            ENGINE_LOG_ERROR("failed: projectAssetRoot is empty.");
            return false;
        }
        m_imageLoader = std::make_unique<ImageLoader>();
        if (!m_imageLoader->Initialize()) {
            Finalize();
            return false;
        }
        // DirectWrite を使えなくても失敗にしない（字を使わない Game もある）。LoadFont が Error を出して nullptr を返す
        m_fontLoader = std::make_unique<FontLoader>();
        (void)m_fontLoader->Initialize();
        // Media Foundation を始められなくても失敗にしない（WAV しか使わない Game もある）。MP3 などの LoadSound が、理由と案内の付いた Error を出して nullptr を返す
        m_soundDecoder = std::make_unique<MediaFoundationDecoder>();
        (void)m_soundDecoder->Initialize();
        m_graphicsDevice = &graphicsDevice;
        m_ownerThread = std::this_thread::get_id();
        m_projectAssetRoot = std::move(projectAssetRoot);
        m_engineShaderDirectory = std::move(engineShaderDirectory);
        // 裏読みの働き手（スレッド 1 本。COM（MTA）と WIC の工場と Media Foundation の解き手は、働き手が自分のスレッドで持つ）と帳簿（主のスレッドだけ）。8e の ②
        // 画像の変換の置き場（Backlog の 18）は、働き手より先に開く（働き手は置き場のフォルダを読むだけ）。上限を越えた古い物は、ここで消す
        m_textureCache = std::make_unique<TextureCache>();
        m_textureCache->Open(std::move(textureCacheFolder));
        m_loadWorker = std::make_unique<AssetLoadWorker>();
        (void)m_loadWorker->Initialize(m_projectAssetRoot, m_textureCache.get());
        m_preloadTracker = std::make_unique<AssetPreloadTracker>();

        // フォルダが無くても失敗にはしない（Game が資産を使わないこともある）。読もうとしたときに、ファイルが無い Error になる
        std::error_code error;
        if (!std::filesystem::is_directory(m_projectAssetRoot, error)) {
            ENGINE_LOG_WARN(std::format("Asset folder was not found ({}). Assets cannot be loaded until it exists.", PathToUtf8(m_projectAssetRoot)));
        }
        return true;
    }

    void AssetManager::Finalize() {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::Finalize is called from a thread other than the one that initialized it (main thread only).");
        // 基本形と標準のシェーダーの名前の表（エンジン化の E2 ②）は、ここで手放す（基本形を Scene などがまだ持っていれば、下の Mesh の Warn と同じく持ち主が手放す）
        m_builtinMeshes.clear();
        m_standardShaders.clear();
        // 裏読み: 全部の仕事に取り消しの印を立ててから、働き手を止める（残りの仕事は印を見てすぐ戻る。途中の 1 件は終わるまで待つ。終わりの口が働き手の
        // スレッドで Media Foundation の解き手と WIC と COM を手放す）。届いた結果は捨てる（資源を作らない）。済んでいない持ち手は済まないまま残る。持ち手の状態が持つ資産は、
        // 直に持つ Texture と同じく、持ち手を持つ側が GraphicsDevice の Finalize の前（IGame::OnFinalize まで）に手放す（下の Warn に出る）。8e の ②
        if (m_preloadTracker != nullptr) {
            m_preloadTracker->CancelAllJobs();
        }
        if (m_loadWorker != nullptr) {
            m_loadWorker->Finalize();
            m_loadWorker.reset();
        }
        m_preloadTracker.reset();
        m_arrivedLoadResults.clear();
        // 画像の変換の置き場の数を 1 行出してから手放す（働き手が止まった後。Backlog の 18）
        if (m_textureCache != nullptr) {
            const TextureCacheStats stats = m_textureCache->GetStats();
            if (stats.m_loadedCount > 0 || stats.m_convertedCount > 0) {
                if (stats.m_isEnabled) {
                    ENGINE_LOG_INFO(std::format("Texture cache: {} loaded ({:.1f} ms), {} converted ({:.1f} ms), {} written ({:.1f} ms), {} broken, {} not written.",
                        stats.m_loadedCount, stats.m_loadMilliseconds, stats.m_convertedCount, stats.m_convertMilliseconds, stats.m_writtenCount, stats.m_writeMilliseconds,
                        stats.m_brokenCount, stats.m_writeFailedCount));
                }
                else {
                    ENGINE_LOG_INFO(std::format("Texture cache: off; {} converted ({:.1f} ms).", stats.m_convertedCount, stats.m_convertMilliseconds));
                }
            }
            m_textureCache.reset();
        }
        // 粗い段の働き手も、取り消しの印を立ててから止める（途中の 1 段は終わるまで待つ。DOD-2 の ⑥）
        for (const PendingMeshLod& pending : m_pendingMeshLods) {
            pending.m_cancelFlag->store(true, std::memory_order_relaxed);
        }
        if (m_meshLodWorker != nullptr) {
            m_meshLodWorker->Finalize();
            m_meshLodWorker.reset();
        }
        m_pendingMeshLods.clear();
        // 手放し忘れに気づけるように、まだ使われているものを知らせる（Texture と Mesh と MotionClip と SoundClip は持ち主が手放すまで使える）
        for (const auto& [key, entry] : m_textures) {
            for (const std::weak_ptr<Texture>& texture : entry.m_textures) {
                const long ownerCount = texture.use_count();
                if (ownerCount > 0) {
                    ENGINE_LOG_WARN(std::format("texture is still in use at AssetManager::Finalize ({}, owners={}).", PathToUtf8(entry.m_relativePath), ownerCount));
                }
            }
        }
        for (const auto& [key, entry] : m_meshes) {
            const long ownerCount = entry.m_mesh.use_count();
            if (ownerCount > 0) {
                ENGINE_LOG_WARN(std::format("mesh is still in use at AssetManager::Finalize ({}, owners={}).", PathToUtf8(entry.m_relativePath), ownerCount));
            }
        }
        for (const auto& [key, entry] : m_motions) {
            const long ownerCount = entry.m_motion.use_count();
            if (ownerCount > 0) {
                ENGINE_LOG_WARN(std::format("motion is still in use at AssetManager::Finalize ({}, owners={}).", PathToUtf8(entry.m_relativePath), ownerCount));
            }
        }
        for (const auto& [key, entry] : m_sounds) {
            const long ownerCount = entry.m_sound.use_count();
            if (ownerCount > 0) {
                ENGINE_LOG_WARN(std::format("sound is still in use at AssetManager::Finalize ({}, owners={}).", PathToUtf8(entry.m_relativePath), ownerCount));
            }
        }
        for (const auto& [key, entry] : m_shaders) {
            // AssetManager が 1 つ持つので、それを除いた数（Game が持ち続けている数）
            const long ownerCount = entry.m_shader.use_count() - 1;
            if (ownerCount > 0) {
                ENGINE_LOG_WARN(std::format("shader is still in use at AssetManager::Finalize ({}, owners={}).", PathToUtf8(entry.m_relativePath), ownerCount));
            }
        }
        for (const auto& [key, entry] : m_computeShaders) {
            const long ownerCount = entry.m_shader.use_count() - 1; // シェーダーと同じ数え方（9e4）
            if (ownerCount > 0) {
                ENGINE_LOG_WARN(std::format("compute shader is still in use at AssetManager::Finalize ({}, owners={}).", PathToUtf8(entry.m_relativePath), ownerCount));
            }
        }
        // Font は、手放された後もページを描けるが、デバイスを手放した後に字を足さないように、デバイスを外す
        for (const auto& [key, entry] : m_fonts) {
            const long ownerCount = entry.m_font.use_count();
            if (ownerCount > 0) {
                ENGINE_LOG_WARN(std::format("font is still in use at AssetManager::Finalize ({}, owners={}).", WideToUtf8(entry.m_familyName), ownerCount));
                if (const std::shared_ptr<Font> font = entry.m_font.lock()) {
                    font->DetachDevice();
                }
            }
        }
        m_textures.clear();
        m_meshes.clear();
        m_motions.clear();
        m_sounds.clear();
        m_materialAssets.clear();
        m_materialFileReader = nullptr;
        m_shaders.clear();
        m_computeShaders.clear();
        m_fonts.clear();
#if ENGINE_DEBUG_TOOLS
        m_loadCounts.clear();
        m_pendingTextureReloads.clear();
        m_assetReloadRoot.clear();
#endif
        // Initialize の逆の順に手放す（CPP-VOC-002）。主のスレッドの Media Foundation の解き手は、働き手を止めた後（上）に終える
        if (m_soundDecoder) {
            m_soundDecoder->Finalize();
            m_soundDecoder.reset();
        }
        if (m_fontLoader) {
            m_fontLoader->Finalize();
            m_fontLoader.reset();
        }
        if (m_imageLoader) {
            m_imageLoader->Finalize();
            m_imageLoader.reset();
        }
        m_projectAssetRoot.clear();
        m_engineShaderDirectory.clear();
        m_graphicsDevice = nullptr;
    }

    AssetFileRequest AssetManager::MakeFileRequest(const std::filesystem::path& writtenPath, std::filesystem::path relative, std::filesystem::path key) const {
        AssetFileRequest request;
        request.m_writtenPath = writtenPath;
        request.m_fullPath = m_projectAssetRoot / relative;
        request.m_relativePath = std::move(relative);
        request.m_key = std::move(key);
        return request;
    }

    std::shared_ptr<Texture> AssetManager::FindLiveTexture(const std::filesystem::path& key, TextureColorSpace colorSpace) const {
        const auto found = m_textures.find(key);
        return found != m_textures.end() ? found->second.Lock(colorSpace) : nullptr;
    }

    std::shared_ptr<Texture> AssetManager::AddTexture(std::filesystem::path key, std::filesystem::path relative, const TextureData& data, bool isEmbedded) {
        auto texture = std::make_shared<Texture>();
        // 資源の名前は Assets からの相対パス（デバッグレイヤーの文と RenderDoc で、どの絵かが分かる。SetName は Create の中で写すので、借用でよい）
        if (!texture->Create(*m_graphicsDevice, data, relative.c_str())) {
            return nullptr;
        }
        // 使われなくなって切れた項目は、ここで上書きする（色の空間ごとの欄だけ。もう 1 つの色の空間の Texture は残す。9e1）
        CountLoad(AssetKind::Texture, key);
        TextureEntry& entry = m_textures[std::move(key)];
        const std::size_t slot = static_cast<std::size_t>(data.m_colorSpace);
        entry.m_relativePath = std::move(relative);
        entry.m_textures[slot] = texture;
        entry.m_isLoaded[slot] = true;
        entry.m_isEmbedded = isEmbedded;
        return texture;
    }

    std::shared_ptr<Texture> AssetManager::LoadTexture(const std::filesystem::path& relativePath, TextureColorSpace colorSpace) {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::LoadTexture is called from a thread other than the one that initialized it (main thread only).");
        if (m_graphicsDevice == nullptr) {
            ENGINE_LOG_ERROR("failed: AssetManager is not initialized.");
            return nullptr;
        }
        std::filesystem::path relative;
        std::filesystem::path key;
        if (!TryMakeAssetKey(relativePath, relative, key)) {
            ENGINE_LOG_ERROR(std::format("failed: asset path must be relative and stay inside the asset folder ({}).", PathToUtf8(relativePath)));
            return nullptr;
        }

        // 同じ色の空間の物が使われている間は、同じものを返す（ファイルを読み直さない）
        if (std::shared_ptr<Texture> cached = FindLiveTexture(key, colorSpace)) {
            return cached;
        }

        // CPU の段（ファイルを読み、RGBA8 にしてミップまで作る）→ GPU の段（Texture を作ってキャッシュに入れる）。ファイルが無いときの Error は、ここで出す
        // （発生元を LoadTexture にする）。画像と大きさの Error は、ImageLoader と TryPrepareTextureData が出す
        const DecodedTexture decoded = DecodeTextureFile(*m_imageLoader, MakeFileRequest(relativePath, relative, key), colorSpace, m_textureCache.get());
        if (!decoded.m_error.empty()) {
            ENGINE_LOG_ERROR(decoded.m_error);
        }
        if (!decoded.m_data) {
            return nullptr;
        }
        return AddTexture(std::move(key), std::move(relative), *decoded.m_data, false);
    }

    std::shared_ptr<Shader> AssetManager::LoadShader(const ShaderDesc& desc) {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::LoadShader is called from a thread other than the one that initialized it (main thread only).");
        if (m_graphicsDevice == nullptr) {
            ENGINE_LOG_ERROR("failed: AssetManager is not initialized.");
            return nullptr;
        }
        // 1. desc の 4 つの欄を解く（VS と PS は必須。スキンの版とレイの影の版は、空なら無し）。鍵は 4 つの鍵と頂点の形を | でつないだ物
        struct Slot {
            const std::filesystem::path* m_written;
            std::string_view m_suffix;
            std::string_view m_role;
            bool m_isRequired;
        };
        const std::array<Slot, 4> slots = { {
            { &desc.m_vertexShader, "VS.hlsl", "vertex shader", true },
            { &desc.m_pixelShader, "PS.hlsl", "pixel shader", true },
            { &desc.m_skinnedVertexShader, "VS.hlsl", "skinned vertex shader", false },
            { &desc.m_rayTracedShadowPixelShader, "PS.hlsl", "ray-traced shadow pixel shader", false },
        } };
        std::array<std::optional<ShaderSourceRef>, 4> refs;
        std::wstring key;
        for (std::size_t i = 0; i < slots.size(); ++i) {
            key += L"|";
            if (slots[i].m_written->empty()) {
                if (slots[i].m_isRequired) {
                    ENGINE_LOG_ERROR(std::format("failed: ShaderDesc needs the {}.", slots[i].m_role));
                    return nullptr;
                }
                continue;
            }
            ShaderSourceRef ref;
            std::string error;
            if (!TryResolveShaderSource(*slots[i].m_written, slots[i].m_suffix, slots[i].m_role, ref, error)) {
                ENGINE_LOG_ERROR(error);
                return nullptr;
            }
            key += ref.m_key.native();
            refs[i] = std::move(ref);
        }
        key += std::format(L"|{}", static_cast<int>(desc.m_vertexLayout));
        const std::span<const D3D12_INPUT_ELEMENT_DESC> inputLayout = GetStandardInputLayout(desc.m_vertexLayout);
        const std::span<const D3D12_INPUT_ELEMENT_DESC> skinnedInputLayout = GetStandardSkinnedInputLayout(desc.m_vertexLayout);
        if (refs[2] && skinnedInputLayout.empty()) {
            ENGINE_LOG_ERROR(std::format("failed: the vertex layout has no skinned variant; remove the skinned vertex shader ({}).", PathToUtf8(desc.m_skinnedVertexShader)));
            return nullptr;
        }

        // 読んだ物は Finalize まで持つので、同じ desc ならいつも同じ物を返す（.cso を読み直さない。手放さない理由は AssetManager.h の LoadShader の注釈）
        if (const auto found = m_shaders.find(key); found != m_shaders.end()) {
            return found->second.m_shader;
        }

        // 2. .cso を読む（Game の物は実行ファイルの隣の Assets/Shaders、Engine の物は Engine のシェーダーのフォルダ。どちらもビルドが出した物）
        std::array<std::optional<std::string>, 4> codes;
        for (std::size_t i = 0; i < slots.size(); ++i) {
            if (!refs[i]) {
                continue;
            }
            if (refs[i]->m_isEngine && m_engineShaderDirectory.empty()) {
                ENGINE_LOG_ERROR(std::format("failed: the engine shader folder is not set, so an engine shader cannot be used ({}).", PathToUtf8(*slots[i].m_written)));
                return nullptr;
            }
            std::filesystem::path fullPath = (refs[i]->m_isEngine ? m_engineShaderDirectory : m_projectAssetRoot / "Shaders") / refs[i]->m_relative;
            fullPath.replace_extension(".cso");
            std::error_code error;
            if (!std::filesystem::exists(fullPath, error)) {
                // 頭が Shaders/ か Assets/ なら、テクスチャ（Assets から）かリポジトリの根からの書き方で書いた見込みが高いので、外すように書き添える
                const std::filesystem::path head = *refs[i]->m_key.begin();
                const std::string_view hint = !refs[i]->m_isEngine && (head == std::filesystem::path(L"shaders") || head == std::filesystem::path(L"assets"))
                    ? " The path is relative to Assets/Shaders; remove the leading Shaders/ or Assets/Shaders/."
                    : " The .hlsl is compiled to the .cso by the build when it is listed as a CustomBuild item in the .vcxproj.";
                ENGINE_LOG_ERROR(std::format("failed: {} file not found ({}, {}).{}", slots[i].m_role, PathToUtf8(*slots[i].m_written), PathToUtf8(fullPath), hint));
                return nullptr;
            }
            codes[i] = TryReadFile(fullPath);
            if (!codes[i]) {
                ENGINE_LOG_ERROR(std::format("failed: cannot read the {} ({}).", slots[i].m_role, PathToUtf8(fullPath)));
                return nullptr;
            }
        }

        // 3. Shader にする（名前は <VS の名前>+<PS の名前>。Shader::Load と同じ。空のバイトコードの Error は Shader が出す）
        auto shader = std::make_shared<Shader>();
        const std::wstring name = refs[0]->m_relative.stem().wstring() + L"+" + refs[1]->m_relative.stem().wstring();
        if (!shader->LoadFromBytecode(AsShaderBytes(*codes[0]), AsShaderBytes(*codes[1]), inputLayout, name) ||
            (refs[2] && !shader->LoadSkinnedVariantFromBytecode(AsShaderBytes(*codes[2]), skinnedInputLayout)) ||
            (refs[3] && !shader->LoadRayTracedShadowVariantFromBytecode(AsShaderBytes(*codes[3])))) {
            return nullptr;
        }

        shader->SetDisplayColorShading(desc.m_isDisplayColorShading); // 見た目の色で計算するか（9e1）
        shader->SetPbrShading(desc.m_isPbrShading);                   // Material の PBR の欄を読むか（9e1）

        ShaderEntry entry;
        entry.m_relativePath = std::filesystem::path(L"Shaders") / name;
        entry.m_shader = shader;
        entry.m_desc = desc;
#if ENGINE_DEBUG_TOOLS
        // 読み直し（RenderSystem::ReloadShaders）が比べる、起動時の .cso の形を覚える（読めなければ Warn を出して、この Shader は読み直さない）
        constexpr std::array<GameShaderRole, 4> kRoles = { GameShaderRole::Vertex, GameShaderRole::Pixel, GameShaderRole::SkinnedVertex, GameShaderRole::RayTracedShadowPixel };
        entry.m_isReloadable = true;
        for (std::size_t i = 0; i < slots.size() && entry.m_isReloadable; ++i) {
            if (!refs[i]) {
                continue;
            }
            std::optional<ShaderInterface> shape = TryReflectShaderInterface(AsShaderBytes(*codes[i]));
            if (!shape) {
                ENGINE_LOG_WARN(std::format("The shader cannot be reloaded because its built bytecode cannot be reflected ({}).", PathToUtf8(*slots[i].m_written)));
                entry.m_isReloadable = false;
                entry.m_sourceFiles.clear();
                break;
            }
            entry.m_sourceFiles.push_back(GameShaderSourceFile{ refs[i]->m_relative, refs[i]->m_isEngine, kRoles[i], i % 2 == 0 ? ShaderStage::Vertex : ShaderStage::Pixel, std::move(*shape) });
        }
#endif
        // 同じ鍵の項目はまだ無い（読んだ物は Finalize まで持つので、上で返している）
        CountLoad(AssetKind::Shader, std::filesystem::path(key));
        m_shaders.emplace(std::move(key), std::move(entry));
        return shader;
    }

    std::shared_ptr<ComputeShader> AssetManager::LoadComputeShader(const std::filesystem::path& computeShader) {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::LoadComputeShader is called from a thread other than the one that initialized it (main thread only).");
        if (m_graphicsDevice == nullptr) {
            ENGINE_LOG_ERROR("failed: AssetManager is not initialized.");
            return nullptr;
        }
        ShaderSourceRef ref;
        std::string error;
        if (!TryResolveShaderSource(computeShader, "CS.hlsl", "compute shader", ref, error)) {
            ENGINE_LOG_ERROR(error);
            return nullptr;
        }
        // 読んだ物は Finalize まで持つので、同じパスならいつも同じ物を返す（LoadShader と同じ）
        if (const auto found = m_computeShaders.find(ref.m_key); found != m_computeShaders.end()) {
            return found->second.m_shader;
        }
        if (ref.m_isEngine && m_engineShaderDirectory.empty()) {
            ENGINE_LOG_ERROR(std::format("failed: the engine shader folder is not set, so an engine compute shader cannot be used ({}).", PathToUtf8(computeShader)));
            return nullptr;
        }
        std::filesystem::path fullPath = (ref.m_isEngine ? m_engineShaderDirectory : m_projectAssetRoot / "Shaders") / ref.m_relative;
        fullPath.replace_extension(".cso");
        std::error_code existsError;
        if (!std::filesystem::exists(fullPath, existsError)) {
            ENGINE_LOG_ERROR(std::format("failed: compute shader file not found ({}, {}). The .hlsl is compiled to the .cso by the build when it is listed as a CustomBuild item in the .vcxproj.",
                PathToUtf8(computeShader), PathToUtf8(fullPath)));
            return nullptr;
        }
        const std::optional<std::string> code = TryReadFile(fullPath);
        if (!code) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the compute shader ({}).", PathToUtf8(fullPath)));
            return nullptr;
        }
        auto shader = std::make_shared<ComputeShader>();
        if (!shader->LoadFromBytecode(AsShaderBytes(*code), ref.m_relative.stem().wstring())) {
            return nullptr; // 空のバイトコードの Error は ComputeShader が出す
        }
        ComputeShaderEntry entry;
        entry.m_relativePath = (ref.m_isEngine ? std::filesystem::path(L"EngineAssets") / L"Shaders" : std::filesystem::path(L"Shaders")) / ref.m_relative;
        entry.m_shader = shader;
#if ENGINE_DEBUG_TOOLS
        // 読み直し（RenderSystem::ReloadShaders）が比べる、起動時の .cso の形を覚える（読めなければ Warn を出して、読み直さない）
        if (std::optional<ShaderInterface> shape = TryReflectShaderInterface(AsShaderBytes(*code))) {
            // b11 の定数の cbuffer の大きさを覚え（GpuCompute::Dispatch が、渡す定数が短くないかを確かめる）、b0・b12 に重ねた cbuffer を Error で知らせる
            shader->ApplyReflectedInterface(*shape);
            entry.m_sourceFile = GameShaderSourceFile{ ref.m_relative, ref.m_isEngine, GameShaderRole::Compute, ShaderStage::Compute, std::move(*shape) };
            entry.m_isReloadable = true;
        }
        else {
            ENGINE_LOG_WARN(std::format("The compute shader cannot be reloaded because its built bytecode cannot be reflected ({}).", PathToUtf8(computeShader)));
        }
#endif
        CountLoad(AssetKind::Shader, ref.m_key);
        m_computeShaders.emplace(ref.m_key, std::move(entry));
        return shader;
    }

    std::shared_ptr<Font> AssetManager::LoadFont(std::wstring_view familyName, FontWeight weight) {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::LoadFont is called from a thread other than the one that initialized it (main thread only).");
        if (m_graphicsDevice == nullptr) {
            ENGINE_LOG_ERROR("failed: AssetManager is not initialized.");
            return nullptr;
        }
        if (familyName.empty()) {
            ENGINE_LOG_ERROR("failed: font family name is empty.");
            return nullptr;
        }
        // ファミリーの名前の英字の大文字小文字は区別しない（DirectWrite の FindFamilyName と同じ）
        std::wstring key(familyName);
        std::transform(key.begin(), key.end(), key.begin(), [](wchar_t character) { return (character >= L'A' && character <= L'Z') ? static_cast<wchar_t>(character - L'A' + L'a') : character; });
        auto cacheKey = std::make_pair(std::move(key), weight);

        // 使われている間は、同じものを返す（アトラスを共有する）
        if (const auto found = m_fonts.find(cacheKey); found != m_fonts.end()) {
            if (std::shared_ptr<Font> cached = found->second.m_font.lock()) {
                return cached;
            }
        }
        if (m_fontLoader == nullptr || !m_fontLoader->IsInitialized()) {
            ENGINE_LOG_ERROR(std::format("failed: font '{}' cannot be loaded because DirectWrite is not available.", WideToUtf8(familyName)));
            return nullptr;
        }
        std::unique_ptr<FontFace> face = m_fontLoader->LoadFace(familyName, weight);
        if (face == nullptr) {
            return nullptr;
        }
        auto font = std::make_shared<Font>(*m_graphicsDevice, std::move(face));
        // 使われなくなって切れた項目は、ここで上書きする
        m_fonts[std::move(cacheKey)] = FontEntry{ std::wstring(familyName), weight, font };
        return font;
    }

    std::shared_ptr<Mesh> AssetManager::LoadMesh(const std::filesystem::path& relativePath) {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::LoadMesh is called from a thread other than the one that initialized it (main thread only).");
        // 基本形（"builtin:cube" など。エンジン化の E2 ②）
        const std::wstring& text = relativePath.native();
        constexpr std::wstring_view kBuiltinPrefix = L"builtin:";
        if (text.starts_with(kBuiltinPrefix)) {
            return LoadBuiltinMesh(WideToUtf8(std::wstring_view(text).substr(kBuiltinPrefix.size())));
        }
        MeshLoadResult loaded = LoadMeshFile(relativePath, "mesh");
        if (!loaded.m_error.empty()) {
            ENGINE_LOG_ERROR(loaded.m_error);
        }
        return std::move(loaded.m_mesh);
    }

    std::shared_ptr<Mesh> AssetManager::LoadBuiltinMesh(std::string_view name) {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::LoadBuiltinMesh is called from a thread other than the one that initialized it (main thread only).");
        if (const auto found = m_builtinMeshes.find(name); found != m_builtinMeshes.end()) {
            return found->second;
        }
        if (m_graphicsDevice == nullptr) {
            ENGINE_LOG_ERROR("failed: AssetManager is not initialized.");
            return nullptr;
        }
        std::shared_ptr<Mesh> mesh;
        if (name == "cube") {
            mesh = CreateCubeMesh(*m_graphicsDevice);
        }
        else if (name == "sphere") {
            mesh = CreateSphereMesh(*m_graphicsDevice);
        }
        else if (name == "capsule") {
            mesh = CreateCapsuleMesh(*m_graphicsDevice);
        }
        else if (name == "cylinder") {
            mesh = CreateCylinderMesh(*m_graphicsDevice);
        }
        else if (name == "plane") {
            mesh = CreatePlaneMesh(*m_graphicsDevice);
        }
        else if (name == "torus") {
            mesh = CreateTorusMesh(*m_graphicsDevice);
        }
        else {
            ENGINE_LOG_ERROR(std::format("unknown builtin mesh \"{}\" (cube, sphere, capsule, cylinder, plane, torus).", name));
            return nullptr;
        }
        if (mesh != nullptr) {
            m_builtinMeshes.emplace(std::string(name), mesh);
        }
        return mesh;
    }

    void AssetManager::RegisterStandardShader(std::string name, std::shared_ptr<Shader> shader) {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::RegisterStandardShader is called from a thread other than the one that initialized it (main thread only).");
        ENGINE_ASSERT(shader != nullptr, "shader is null.");
        m_standardShaders.insert_or_assign(std::move(name), std::move(shader));
    }

    namespace {
        // Scene のファイルの資産の参照の鍵と値（エンジン化の E2 ②）
        constexpr std::string_view kBuiltinMeshPrefix = "builtin:";
        constexpr std::string_view kDataTextureSuffix = "?data";
        constexpr std::string_view kEmbeddedImageMarker = "#images/";
        constexpr std::string_view kStandardShaderKey = "standard";
        constexpr std::string_view kFontFamilyKey = "family";
        constexpr std::string_view kFontWeightKey = "weight";
        constexpr std::string_view kShaderVertexKey = "vs";
        constexpr std::string_view kShaderPixelKey = "ps";
        constexpr std::string_view kShaderSkinnedVertexKey = "skinnedVs";
        constexpr std::string_view kShaderRayTracedPixelKey = "rayTracedPs";
        constexpr std::string_view kShaderLayoutKey = "layout";
        constexpr std::string_view kShaderDisplayColorKey = "displayColor";
        constexpr std::string_view kShaderPbrKey = "pbr";
        constexpr std::string_view kPositionNormalTextureLayoutName = "PositionNormalTexture";
        static_assert(kDefaultTextureColorSpace == TextureColorSpace::Color, "The texture reference writes ?data for the non-default color space.");

        /// @brief 相対パスを、参照の文字（UTF-8、/ 区切り）にする。
        [[nodiscard]] std::string ToReferencePath(const std::filesystem::path& relativePath) { return WideToUtf8(relativePath.generic_wstring()); }

        /// @brief 参照の文字のパスを、Load* に渡すパスにする（UTF-8 でなければ std::nullopt）。
        [[nodiscard]] std::optional<std::filesystem::path> FromReferencePath(std::string_view text) { return TryUtf8ToPath(text); }

        /// @brief 参照の形が違うときの Warn（参照は短い JSON で出す）。
        void WarnBadReference(std::string_view kindName, const JsonValue& reference) {
            ENGINE_LOG_WARN(std::format("the {} reference {} has a wrong form; the field is left empty.", kindName, WriteJson(reference, JsonWriteStyle::Compact)));
        }
    } // namespace

    JsonValue AssetManager::FindAssetReference(AssetKind kind, const void* asset) const {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::FindAssetReference is called from a thread other than the one that initialized it (main thread only).");
        if (asset == nullptr) {
            return JsonValue(nullptr);
        }
        switch (kind) {
        case AssetKind::Texture:
            for (const auto& [key, entry] : m_textures) {
                for (std::size_t slot = 0; slot < kTextureColorSpaceCount; ++slot) {
                    if (entry.m_textures[slot].lock().get() != asset) {
                        continue;
                    }
                    std::string reference = ToReferencePath(entry.m_relativePath);
                    // 埋め込みの物のうち、参照にできるのは glTF の画像（"<モデル>#images/<番号>"）だけ（MToon の陰のランプなど、作った物は読み直せない）
                    if (entry.m_isEmbedded && reference.find(kEmbeddedImageMarker) == std::string::npos) {
                        return JsonValue(nullptr);
                    }
                    if (static_cast<TextureColorSpace>(slot) != kDefaultTextureColorSpace) {
                        reference += kDataTextureSuffix;
                    }
                    return JsonValue(std::move(reference));
                }
            }
            return JsonValue(nullptr);
        case AssetKind::Mesh:
            for (const auto& [name, mesh] : m_builtinMeshes) {
                if (mesh.get() == asset) {
                    return JsonValue(std::string(kBuiltinMeshPrefix) + name);
                }
            }
            for (const auto& [key, entry] : m_meshes) {
                if (entry.m_mesh.lock().get() == asset) {
                    return JsonValue(ToReferencePath(entry.m_relativePath));
                }
            }
            return JsonValue(nullptr);
        case AssetKind::Motion:
            for (const auto& [key, entry] : m_motions) {
                if (entry.m_motion.lock().get() == asset) {
                    return JsonValue(ToReferencePath(entry.m_relativePath));
                }
            }
            return JsonValue(nullptr);
        case AssetKind::Sound:
            for (const auto& [key, entry] : m_sounds) {
                if (entry.m_sound.lock().get() == asset) {
                    return JsonValue(ToReferencePath(entry.m_relativePath));
                }
            }
            return JsonValue(nullptr);
        case AssetKind::Shader:
            for (const auto& [name, shader] : m_standardShaders) {
                if (shader.get() == asset) {
                    JsonValue reference = JsonValue::MakeObject();
                    reference.Set(kStandardShaderKey, JsonValue(name));
                    return reference;
                }
            }
            for (const auto& [key, entry] : m_shaders) {
                if (entry.m_shader.get() != asset) {
                    continue;
                }
                const ShaderDesc& desc = entry.m_desc;
                JsonValue reference = JsonValue::MakeObject();
                reference.Set(kShaderVertexKey, JsonValue(ToReferencePath(desc.m_vertexShader)));
                reference.Set(kShaderPixelKey, JsonValue(ToReferencePath(desc.m_pixelShader)));
                if (!desc.m_skinnedVertexShader.empty()) {
                    reference.Set(kShaderSkinnedVertexKey, JsonValue(ToReferencePath(desc.m_skinnedVertexShader)));
                }
                if (!desc.m_rayTracedShadowPixelShader.empty()) {
                    reference.Set(kShaderRayTracedPixelKey, JsonValue(ToReferencePath(desc.m_rayTracedShadowPixelShader)));
                }
                reference.Set(kShaderLayoutKey, JsonValue(kPositionNormalTextureLayoutName));
                reference.Set(kShaderDisplayColorKey, JsonValue(desc.m_isDisplayColorShading));
                reference.Set(kShaderPbrKey, JsonValue(desc.m_isPbrShading));
                return reference;
            }
            return JsonValue(nullptr);
        case AssetKind::Font:
            for (const auto& [key, entry] : m_fonts) {
                if (entry.m_font.lock().get() == asset) {
                    JsonValue reference = JsonValue::MakeObject();
                    reference.Set(kFontFamilyKey, JsonValue(WideToUtf8(entry.m_familyName)));
                    reference.Set(kFontWeightKey, JsonValue(entry.m_weight == FontWeight::Bold ? "Bold" : "Normal"));
                    return reference;
                }
            }
            return JsonValue(nullptr);
        case AssetKind::Material:
            // Material の資産だけ（Scene の中の Material は、Scene のファイルの口が "#m<番号>" にする）
            for (const auto& [key, entry] : m_materialAssets) {
                if (entry.m_material.lock().get() == asset) {
                    return JsonValue(ToReferencePath(entry.m_relativePath));
                }
            }
            return JsonValue(nullptr);
        }
        return JsonValue(nullptr);
    }

    std::shared_ptr<Material> AssetManager::LoadMaterial(const std::filesystem::path& relativePath) {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::LoadMaterial is called from a thread other than the one that initialized it (main thread only).");
        if (m_graphicsDevice == nullptr) {
            ENGINE_LOG_ERROR("failed: AssetManager is not initialized.");
            return nullptr;
        }
        std::filesystem::path relative;
        std::filesystem::path key;
        if (!TryMakeAssetKey(relativePath, relative, key)) {
            ENGINE_LOG_ERROR(std::format("failed: asset path must be relative and stay inside the asset folder ({}).", PathToUtf8(relativePath)));
            return nullptr;
        }
        // 使われている間は、同じものを返す（ファイルを読み直さない。直した値が、使っている物すべてに出る）
        if (const auto found = m_materialAssets.find(key); found != m_materialAssets.end()) {
            if (std::shared_ptr<Material> cached = found->second.m_material.lock()) {
                return cached;
            }
        }
        if (!m_materialFileReader) {
            ENGINE_LOG_ERROR(std::format("failed: no material file reader is installed, so {} cannot be read (Engine::InstallMaterialFileReader).", PathToUtf8(relativePath)));
            return nullptr;
        }
        const AssetFileRequest request = MakeFileRequest(relativePath, relative, key);
        const std::optional<std::string> text = TryReadFile(request.m_fullPath);
        if (!text) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the material file ({}, {}).", PathToUtf8(relativePath), PathToUtf8(request.m_fullPath)));
            return nullptr;
        }
        JsonParseError parseError;
        const std::optional<JsonValue> json = TryParseJson(*text, &parseError);
        if (!json) {
            ENGINE_LOG_ERROR(std::format("failed: {} is not valid JSON ({}).", PathToUtf8(relativePath), DescribeJsonParseError(parseError)));
            return nullptr;
        }
        std::shared_ptr<Material> material = m_materialFileReader(*json, PathToUtf8(request.m_relativePath));
        if (material == nullptr) {
            return nullptr; // 読めない理由は読み手が出す
        }
        m_materialAssets[std::move(key)] = MaterialEntry{ std::move(relative), material };
        return material;
    }

    std::vector<std::pair<std::filesystem::path, std::shared_ptr<Material>>> AssetManager::CollectMaterialAssets() const {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::CollectMaterialAssets is called from a thread other than the one that initialized it (main thread only).");
        std::vector<std::pair<std::filesystem::path, std::shared_ptr<Material>>> result;
        for (const auto& [key, entry] : m_materialAssets) {
            if (std::shared_ptr<Material> material = entry.m_material.lock()) {
                result.emplace_back(entry.m_relativePath, std::move(material));
            }
        }
        return result;
    }

    AssetManager::MaterialAdoptCheck AssetManager::CheckAdoptMaterialAsset(const std::filesystem::path& relativePath, const std::shared_ptr<Material>& material) const {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::CheckAdoptMaterialAsset is called from a thread other than the one that initialized it (main thread only).");
        std::filesystem::path relative;
        std::filesystem::path key;
        if (material == nullptr || !TryMakeAssetKey(relativePath, relative, key)) {
            return MaterialAdoptCheck::InvalidPath;
        }
        if (const auto found = m_materialAssets.find(key); found != m_materialAssets.end()) {
            if (const std::shared_ptr<Material> live = found->second.m_material.lock(); live != nullptr && live != material) {
                return MaterialAdoptCheck::UsedByAnother;
            }
        }
        return MaterialAdoptCheck::Ok;
    }

    bool AssetManager::AdoptMaterialAsset(const std::filesystem::path& relativePath, std::shared_ptr<Material> material) {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::AdoptMaterialAsset is called from a thread other than the one that initialized it (main thread only).");
        // 確かめは CheckAdoptMaterialAsset と同じ所で行う（2 つが食い違わないように）
        switch (CheckAdoptMaterialAsset(relativePath, material)) {
        case MaterialAdoptCheck::InvalidPath:
            ENGINE_LOG_ERROR(std::format("failed: asset path must be relative and stay inside the asset folder ({}).", PathToUtf8(relativePath)));
            return false;
        case MaterialAdoptCheck::UsedByAnother:
            ENGINE_LOG_ERROR(std::format("failed: another material is already loaded from {}.", PathToUtf8(relativePath)));
            return false;
        case MaterialAdoptCheck::Ok:
            break;
        }
        std::filesystem::path relative;
        std::filesystem::path key;
        if (!TryMakeAssetKey(relativePath, relative, key)) {
            return false; // 確かめで通っているので、ここには来ない
        }
        // 同じ Material がほかのパスで入っていれば、そのパスから外す（1 つの物は 1 つのパス）
        std::erase_if(m_materialAssets, [&material](const auto& item) { return item.second.m_material.lock() == material; });
        m_materialAssets[std::move(key)] = MaterialEntry{ std::move(relative), std::move(material) };
        return true;
    }

    std::shared_ptr<Mesh> AssetManager::FindMeshWithSkeleton(const ModelSkeleton* skeleton) const {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::FindMeshWithSkeleton is called from a thread other than the one that initialized it (main thread only).");
        if (skeleton == nullptr) {
            return nullptr;
        }
        for (const auto& [key, entry] : m_meshes) {
            if (std::shared_ptr<Mesh> mesh = entry.m_mesh.lock(); mesh != nullptr && mesh->FindSkeleton().get() == skeleton) {
                return mesh;
            }
        }
        return nullptr;
    }

    std::shared_ptr<Texture> AssetManager::LoadEmbeddedTextureReference(const std::filesystem::path& modelPath, std::uint32_t imageIndex, TextureColorSpace colorSpace) {
        // モデルの項目の材質の表から解く（使われていれば、LoadEmbeddedTexture がキャッシュの物を返す）
        const MeshLoadResult loaded = LoadMeshFile(modelPath, "model");
        if (!loaded.m_error.empty()) {
            ENGINE_LOG_ERROR(loaded.m_error);
        }
        if (loaded.m_mesh == nullptr || loaded.m_gltfMaterials == nullptr) {
            ENGINE_LOG_WARN(std::format("the embedded image {} of {} cannot be read because the file is not a glTF model; the field is left empty.", imageIndex, PathToUtf8(modelPath)));
            return nullptr;
        }
        for (const GltfImageData& image : loaded.m_gltfMaterials->m_images) {
            if (image.m_imageIndex == imageIndex) {
                return LoadEmbeddedTexture(modelPath, loaded.m_key, loaded.m_relativePath, image, colorSpace);
            }
        }
        ENGINE_LOG_WARN(std::format("{} has no embedded image {} used by its materials; the field is left empty.", PathToUtf8(modelPath), imageIndex));
        return nullptr;
    }

    std::shared_ptr<const void> AssetManager::LoadAssetReference(AssetKind kind, const JsonValue& reference) {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::LoadAssetReference is called from a thread other than the one that initialized it (main thread only).");
        switch (kind) {
        case AssetKind::Texture: {
            std::string_view text = reference.GetString();
            TextureColorSpace colorSpace = kDefaultTextureColorSpace;
            if (text.ends_with(kDataTextureSuffix)) {
                text.remove_suffix(kDataTextureSuffix.size());
                colorSpace = TextureColorSpace::Data;
            }
            // glTF の埋め込みの画像（"<モデル>#images/<番号>"）は、モデルの材質の表から解く
            if (const std::size_t marker = text.rfind(kEmbeddedImageMarker); reference.IsString() && marker != std::string_view::npos) {
                const std::string_view number = text.substr(marker + kEmbeddedImageMarker.size());
                std::uint32_t imageIndex = 0;
                const auto [end, error] = std::from_chars(number.data(), number.data() + number.size(), imageIndex);
                const std::optional<std::filesystem::path> model = FromReferencePath(text.substr(0, marker));
                if (number.empty() || error != std::errc{} || end != number.data() + number.size() || !model || model->empty()) {
                    WarnBadReference("texture", reference);
                    return nullptr;
                }
                return LoadEmbeddedTextureReference(*model, imageIndex, colorSpace);
            }
            const std::optional<std::filesystem::path> path = reference.IsString() && !text.empty() ? FromReferencePath(text) : std::nullopt;
            if (!path) {
                WarnBadReference("texture", reference);
                return nullptr;
            }
            return LoadTexture(*path, colorSpace);
        }
        case AssetKind::Mesh:
        case AssetKind::Motion:
        case AssetKind::Sound: {
            const std::optional<std::filesystem::path> path = reference.IsString() && !reference.GetString().empty() ? FromReferencePath(reference.GetString()) : std::nullopt;
            if (!path) {
                WarnBadReference(kind == AssetKind::Mesh ? "mesh" : kind == AssetKind::Motion ? "motion" : "sound", reference);
                return nullptr;
            }
            if (kind == AssetKind::Mesh) {
                return LoadMesh(*path);
            }
            if (kind == AssetKind::Motion) {
                return LoadMotion(*path);
            }
            return LoadSound(*path);
        }
        case AssetKind::Shader: {
            if (!reference.IsObject()) {
                WarnBadReference("shader", reference);
                return nullptr;
            }
            if (const JsonValue* standard = reference.Find(kStandardShaderKey)) {
                const auto found = m_standardShaders.find(standard->GetString());
                if (found == m_standardShaders.end()) {
                    ENGINE_LOG_WARN(std::format("unknown standard shader \"{}\"; the field is left empty.", standard->GetString()));
                    return nullptr;
                }
                return found->second;
            }
            ShaderDesc desc;
            const std::optional<std::filesystem::path> vertex = FromReferencePath(reference.GetMemberString(kShaderVertexKey));
            const std::optional<std::filesystem::path> pixel = FromReferencePath(reference.GetMemberString(kShaderPixelKey));
            const std::optional<std::filesystem::path> skinned = FromReferencePath(reference.GetMemberString(kShaderSkinnedVertexKey));
            const std::optional<std::filesystem::path> rayTraced = FromReferencePath(reference.GetMemberString(kShaderRayTracedPixelKey));
            if (!vertex || !pixel || vertex->empty() || pixel->empty() || !skinned || !rayTraced ||
                reference.GetMemberString(kShaderLayoutKey, kPositionNormalTextureLayoutName) != kPositionNormalTextureLayoutName) {
                WarnBadReference("shader", reference);
                return nullptr;
            }
            desc.m_vertexShader = *vertex;
            desc.m_pixelShader = *pixel;
            desc.m_skinnedVertexShader = *skinned;
            desc.m_rayTracedShadowPixelShader = *rayTraced;
            desc.m_isDisplayColorShading = reference.GetMemberBool(kShaderDisplayColorKey);
            desc.m_isPbrShading = reference.GetMemberBool(kShaderPbrKey);
            return LoadShader(desc);
        }
        case AssetKind::Font: {
            const std::string_view weight = reference.GetMemberString(kFontWeightKey, "Normal");
            const std::optional<std::filesystem::path> family = reference.IsObject() ? FromReferencePath(reference.GetMemberString(kFontFamilyKey)) : std::nullopt;
            if (!family || family->empty() || (weight != "Normal" && weight != "Bold")) {
                WarnBadReference("font", reference);
                return nullptr;
            }
            return LoadFont(family->native(), weight == "Bold" ? FontWeight::Bold : FontWeight::Normal);
        }
        case AssetKind::Material: {
            const std::optional<std::filesystem::path> path = reference.IsString() && !reference.GetString().empty() ? FromReferencePath(reference.GetString()) : std::nullopt;
            if (!path) {
                WarnBadReference("material", reference);
                return nullptr;
            }
            return LoadMaterial(*path);
        }
        }
        return nullptr;
    }

    Model AssetManager::LoadModel(const std::filesystem::path& relativePath, const std::shared_ptr<Shader>& shader) {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::LoadModel is called from a thread other than the one that initialized it (main thread only).");
        ENGINE_ASSERT(shader != nullptr, "shader is null.");
        if (m_graphicsDevice == nullptr) {
            ENGINE_LOG_ERROR("failed: AssetManager is not initialized.");
            return {};
        }
        // 形（Mesh）と材質のテクスチャの写しを、1 回の待ちにまとめる（D3D12 では既定のヒープへの写しが GPU の仕事。1 つずつ待つと、材質の数だけ止まる）
        const UploadBatch batch(m_graphicsDevice->GetResourceUploader());
        MeshLoadResult loaded = LoadMeshFile(relativePath, "model");
        if (loaded.m_mesh == nullptr) {
            if (!loaded.m_error.empty()) {
                ENGINE_LOG_ERROR(loaded.m_error);
            }
            return {};
        }
        // PMX の材質は、Mesh と一緒に覚えた表から作る（2 回目からは .pmx を読まない）
        if (loaded.m_pmxMaterials != nullptr) {
            Model model;
            model.m_materials = CreatePmxMaterials(relativePath, *loaded.m_pmxMaterials, shader);
            model.m_mesh = std::move(loaded.m_mesh);
            return model;
        }
        // glTF の材質も、Mesh と一緒に覚えた表から作る（2 回目からは .gltf と .glb を読まない。埋め込みの画像は、テクスチャが生きていればそれを使い、
        // 解放されていれば表のバイトから解き直す。8f）
        if (loaded.m_gltfMaterials != nullptr) {
            Model model;
            model.m_materials = CreateGltfMaterials(relativePath, loaded.m_key, loaded.m_relativePath, *loaded.m_gltfMaterials, shader);
            model.m_mesh = std::move(loaded.m_mesh);
            return model;
        }

        const std::string objText = PathToUtf8(relativePath);
        // .mtl は最初の LoadModel で読み、Mesh のキャッシュの項目が覚える（8e の ①。2 回目からはファイルを読まない。裏読み（8e の ②）が働き手で読んだ物も、ここで使う）
        std::shared_ptr<const MaterialLibraryContents> libraryContents;
        if (const auto found = m_meshes.find(loaded.m_key); found != m_meshes.end()) {
            if (found->second.m_materialLibraryContents == nullptr) {
                found->second.m_materialLibraryContents = std::make_shared<const MaterialLibraryContents>(ReadMaterialLibraries(m_projectAssetRoot, relativePath, loaded.m_materialLibraries));
            }
            libraryContents = found->second.m_materialLibraryContents;
        }
        else {
            libraryContents = std::make_shared<const MaterialLibraryContents>(ReadMaterialLibraries(m_projectAssetRoot, relativePath, loaded.m_materialLibraries)); // 項目は LoadMeshFile が入れてあるので、ここには来ない（念のため）
        }
        const MaterialLibraryContents& libraries = *libraryContents;

        // サブメッシュの材質を名前で引く。名前の無い組（材質なし）は、ログを出さずに白にする
        const std::span<const SubMesh> subMeshes = loaded.m_mesh->GetSubMeshes();
        std::vector<const MtlMaterialData*> sources(subMeshes.size(), nullptr);
        std::vector<std::string_view> missingNames;
        for (std::size_t i = 0; i < subMeshes.size(); ++i) {
            const std::string_view name = subMeshes[i].m_name;
            if (name.empty()) {
                continue;
            }
            const auto found = std::ranges::find_if(libraries.m_materials, [name](const MtlMaterialData& material) { return material.m_name == name; });
            if (found != libraries.m_materials.end()) {
                sources[i] = &*found;
            }
            else {
                missingNames.push_back(name);
            }
        }
        // 読めなかった .mtl があれば、その Error が原因を伝える（その .mtl に名前があったかもしれない）ので、重ねて出さない
        if (!missingNames.empty() && !libraries.m_hasUnreadLibrary) {
            constexpr std::size_t shownNameCount = 3; // Error に名前を出す数（残りは数だけで知らせる）
            std::string shownNames;
            for (std::size_t i = 0; i < missingNames.size() && i < shownNameCount; ++i) {
                shownNames += std::format("{}\"{}\"", i == 0 ? "" : ", ", missingNames[i]);
            }
            ENGINE_LOG_ERROR(std::format("failed: {} materials used in the OBJ file are not in its material libraries ({}: {}). They are drawn white.", missingNames.size(), objText, shownNames));
        }

        // Material はサブメッシュの順に、呼ぶたびに作る（1 つの物の色を変えても、ほかの物に移らない）。Mesh と Texture は共有する。
        // テクスチャは、この呼び出しの中だけの表で、1 つのパスにつき LoadTexture を 1 回だけ呼ぶ
        LoadedTextures textures;
        Model model;
        model.m_materials.reserve(subMeshes.size());
        for (std::size_t i = 0; i < subMeshes.size(); ++i) {
            const MtlMaterialData* source = sources[i];
            auto material = std::make_shared<Material>(shader, source != nullptr ? source->m_baseColor : Vector4::One());
            // 透ける画素のあるテクスチャなら Blend にする。両面と切り抜きは選ばない（.mtl に語が無い）
            if (source != nullptr && !source->m_baseColorTexture.empty()) {
                ApplyBaseColorTexture(*material, LoadTextureOnce(*this, textures, source->m_baseColorTexture));
            }
            // d（基本色の A）が 1 未満の材質は、モードによらず透明のパスで混ぜて描き、0 以下なら描かない（Material::ShouldBlend。
            // RenderQueue::Submit が決める）。そのため d ではモードを変えない（テクスチャで Blend にしていない材質は、A を 1 に戻せば、不透明のパスに戻る）
            model.m_materials.push_back(std::move(material));
        }
        model.m_mesh = std::move(loaded.m_mesh);
        return model;
    }

    PreloadHandle AssetManager::RequestPreload(std::span<const AssetRequest> requests) {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::RequestPreload is called from a thread other than the one that initialized it (main thread only).");
        auto state = std::make_shared<PreloadState>();
        state->m_startTime = std::chrono::steady_clock::now();
        state->m_ownerThread = std::this_thread::get_id();
        state->m_items.reserve(requests.size());
        if (m_graphicsDevice == nullptr) {
            ENGINE_LOG_ERROR("failed: AssetManager is not initialized.");
            // 頼みの数だけ失敗として済ませる（待つ側が止まらないように。重なった頼みも 1 つずつ数える）
            state->m_items.resize(requests.size());
            for (PreloadState::Item& item : state->m_items) {
                state->Complete(item, true);
            }
            return PreloadHandle(std::move(state));
        }
        // 1 回の頼みの中で重なった物は 1 つに数える（誤った頼みは除く前に数える。テクスチャは色の空間も比べる。9e1）
        std::set<std::tuple<AssetRequestKind, std::filesystem::path, TextureColorSpace>> requested;
        for (const AssetRequest& request : requests) {
            // パスと拡張子の誤りは、Load* と同じ文の Error をここで出し、失敗として済ませる（重なっても 1 つずつ。8e のレビュー B3）
            std::filesystem::path relative;
            std::filesystem::path key;
            std::string error;
            if (!TryMakeAssetKey(request.m_path, relative, key)) {
                error = std::format("failed: asset path must be relative and stay inside the asset folder ({}).", PathToUtf8(request.m_path));
            }
            else {
                error = CheckPreloadExtension(request.m_kind, request.m_path, key);
            }
            if (!error.empty()) {
                ENGINE_LOG_ERROR(error);
                PreloadState::Item& failedItem = state->m_items.emplace_back();
                failedItem.m_kind = request.m_kind;
                state->Complete(failedItem, true);
                continue;
            }
            const TextureColorSpace textureColorSpace = request.m_kind == AssetRequestKind::Texture ? request.m_textureColorSpace : kDefaultTextureColorSpace;
            if (!requested.emplace(request.m_kind, key, textureColorSpace).second) {
                continue;
            }
            const std::size_t itemIndex = state->m_items.size();
            PreloadState::Item& item = state->m_items.emplace_back();
            item.m_kind = request.m_kind;
            // キャッシュに生きている物は、その場で済んだに数える（持ち手が強く持つ）。無ければ働き手に渡す（読んでいる途中の同じ物があれば、分け合う）
            switch (request.m_kind) {
            case AssetRequestKind::Texture:
                item.m_texture = FindLiveTexture(key, textureColorSpace);
                break;
            case AssetRequestKind::Mesh:
            case AssetRequestKind::Model:
                if (const auto found = m_meshes.find(key); found != m_meshes.end()) {
                    item.m_mesh = found->second.m_mesh.lock();
                    // Model は、材質の表（PMX か glTF）か .mtl の材質（OBJ）を覚えていれば、ここで材質のテクスチャを頼む。覚えていなければ（LoadMesh だけで読んだ OBJ）、
                    // 働き手が .obj から全部読み直す（形は捨て、.mtl の材質を覚える。8e のレビュー B5 の直しは後の段）
                    const bool hasMaterialTable =
                        found->second.m_pmxMaterials != nullptr || found->second.m_materialLibraryContents != nullptr || found->second.m_gltfMaterials != nullptr;
                    if (request.m_kind == AssetRequestKind::Model && item.m_mesh != nullptr && !hasMaterialTable) {
                        item.m_mesh.reset();
                    }
                    // glTF の Model は、基本色の埋め込みの画像のテクスチャが全部生きていれば持ち（生きている PBR のテクスチャも一緒に持つ）、1 つでも生きていなければ、
                    // 働き手が .gltf か .glb から全部読み直す（形は捨て、画像を解く。埋め込みの画像だけを解く仕事は作らない。8f）。PBR の欄を読まないシェーダーの
                    // Material は PBR のテクスチャ（金属と粗さ、法線マップ、遮蔽、発光）を持たないので、それだけが切れていても読み直さない（9e1b のレビューの直し。
                    // 切れた PBR のテクスチャは、後で PBR のシェーダーで LoadModel したときに、主のスレッドで解く）
                    if (request.m_kind == AssetRequestKind::Model && item.m_mesh != nullptr && found->second.m_gltfMaterials != nullptr) {
                        const GltfMaterialTable& table = *found->second.m_gltfMaterials;
                        // 基本色の画像を 1 つずつ見る（生きている数で比べると、基本色が切れて PBR のテクスチャが生きているときに、数が合ってしまう）
                        const bool isEveryBaseColorLive = std::ranges::all_of(table.m_materials, [this, &key, &table](const GltfMaterialData& material) {
                            return !material.m_baseColorImage.has_value() || *material.m_baseColorImage >= table.m_images.size() ||
                                FindLiveTexture(MakeEmbeddedImagePath(key, table.m_images[*material.m_baseColorImage].m_imageIndex), TextureColorSpace::Color) != nullptr;
                        });
                        if (isEveryBaseColorLive) {
                            item.m_modelTextures = CollectLiveEmbeddedTextures(key, table);
                        }
                        else {
                            item.m_mesh.reset();
                        }
                    }
                }
                break;
            case AssetRequestKind::Motion:
                if (const auto found = m_motions.find(key); found != m_motions.end()) {
                    item.m_motion = found->second.m_motion.lock();
                }
                break;
            case AssetRequestKind::Sound:
                if (const auto found = m_sounds.find(key); found != m_sounds.end()) {
                    item.m_sound = found->second.m_sound.lock();
                }
                break;
            }
            const bool isCached = item.m_texture != nullptr || item.m_mesh != nullptr || item.m_motion != nullptr || item.m_sound != nullptr;
            if (!isCached) {
                EnqueueLoadJob(ToLoadKind(request.m_kind), textureColorSpace, request.m_path, std::move(relative), std::move(key), state, itemIndex, false);
            }
            else if (request.m_kind == AssetRequestKind::Model) {
                // 形はキャッシュにある。材質のテクスチャのうち、生きていない物だけを頼む（全部生きていれば、その場で済む）
                const MeshEntry& entry = m_meshes.at(key);
                state->MarkModelMeshDone(itemIndex);
                const std::vector<std::filesystem::path> texturePaths = CollectModelTexturePaths(m_projectAssetRoot, state->m_items[itemIndex].m_mesh->GetSubMeshes(),
                    entry.m_pmxMaterials.get(), entry.m_materialLibraryContents.get(), entry.m_gltfMaterials.get());
                const std::vector<std::filesystem::path> dataTexturePaths =
                    entry.m_gltfMaterials != nullptr ? CollectGltfDataTexturePaths(*entry.m_gltfMaterials) : std::vector<std::filesystem::path>{};
                RequestModelTextures(state, itemIndex, texturePaths, dataTexturePaths);
            }
            else {
                state->Complete(state->m_items[itemIndex], false);
            }
        }
        m_preloadTracker->Watch(state);
        return PreloadHandle(std::move(state));
    }

    void AssetManager::EnqueueLoadJob(AssetLoadKind kind, TextureColorSpace textureColorSpace, const std::filesystem::path& writtenPath, std::filesystem::path relative,
        std::filesystem::path key,
        const std::shared_ptr<PreloadState>& state, std::size_t itemIndex, bool isModelTexture) {
        // 帳簿に待ち手を足す（同じ種類と鍵の仕事が待っていれば分け合う。取り消しの印が立った仕事は分け合わない。AssetPreloadTracker::AddWaiter）
        const std::optional<AssetPreloadTracker::NewJob> newJob =
            m_preloadTracker->AddWaiter(kind, key, relative, AssetPreloadTracker::Waiter{ state, itemIndex, isModelTexture }, textureColorSpace);
        if (!newJob.has_value()) {
            return;
        }
        AssetLoadJob job;
        job.m_id = newJob->m_id;
        job.m_kind = kind;
        job.m_request = MakeFileRequest(writtenPath, std::move(relative), std::move(key));
        // メッシュレットは、頼むときの GPU の能力で決める（Mesh::Create は、違えばその場で作り直す）
        job.m_shouldBuildMeshlets = m_graphicsDevice->IsMeshShaderSupported();
        job.m_textureColorSpace = textureColorSpace;
        job.m_cancelFlag = newJob->m_cancelFlag;
        m_loadWorker->Submit(std::move(job));
    }

    bool AssetManager::RequestMeshLods(const Mesh& mesh, MeshLodBuildSettings settings) {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::RequestMeshLods is called from a thread other than the one that initialized it (main thread only).");
        if (IsMeshLodBuildPending(mesh)) {
            return true;
        }
        if (m_graphicsDevice == nullptr || m_meshLodCacheFolder.empty() || !IsValidMeshLodBuildSettings(settings)) {
            ENGINE_LOG_WARN("LOD levels were not requested: the asset manager is not ready, the cache folder is not set, or the ratios are invalid.");
            return false;
        }
        if (!mesh.GetLodMeshes().empty() || mesh.GetSkinWeightBuffer() != nullptr) {
            ENGINE_LOG_WARN("LOD levels were not requested: the mesh already has LOD levels or is skinned.");
            return false;
        }
        const auto entry = std::ranges::find_if(m_meshes, [&mesh](const auto& item) { return item.second.m_mesh.lock().get() == &mesh; });
        if (entry == m_meshes.end()) {
            ENGINE_LOG_WARN("LOD levels were not requested: the mesh was not loaded from a file by this asset manager.");
            return false;
        }
        if (m_meshLodWorker == nullptr) {
            m_meshLodWorker = std::make_unique<MeshLodBuildWorker>();
            (void)m_meshLodWorker->Initialize(); // 作れなければ Submit がその場で行う
        }
        const AssetFileRequest request = MakeFileRequest(entry->second.m_relativePath, entry->second.m_relativePath, entry->first);
        MeshLodBuildJob job;
        job.m_id = m_nextMeshLodJobId++;
        job.m_sourceFiles.push_back(request.m_fullPath);
        // .gltf は形を外の .bin に持てるので、buffers が指すファイルも中身の要約に入れる（Assets の外を指すパスは読まない。読み手が Error で断る）
        if (entry->first.extension() == std::filesystem::path(L".gltf")) {
            job.m_listExtraFiles = [root = m_projectAssetRoot, folder = request.m_relativePath.parent_path()](std::string_view text) {
                std::vector<std::filesystem::path> files;
                if (const auto paths = TryCollectGltfExternalBufferPaths(text)) {
                    for (const std::filesystem::path& path : *paths) {
                        std::filesystem::path relative;
                        std::filesystem::path key;
                        if (TryMakeAssetKey(folder / path, relative, key)) {
                            files.push_back(root / relative);
                        }
                    }
                }
                return files;
            };
        }
        job.m_cacheFolder = m_meshLodCacheFolder;
        job.m_settings = std::move(settings);
        job.m_cancelFlag = std::make_shared<std::atomic<bool>>(false);
        job.m_shouldPrepare = true;
        job.m_shouldBuildMeshlets = m_graphicsDevice->IsMeshShaderSupported();
        job.m_loadSource = [request]() -> std::optional<MeshSourceData> {
            DecodedMesh decoded = DecodeMeshFile(request, "mesh", false);
            if (!decoded.m_data) {
                if (!decoded.m_error.empty()) {
                    ENGINE_LOG_ERROR(decoded.m_error);
                }
                return std::nullopt;
            }
            return std::move(decoded.m_data->m_source);
        };
        m_pendingMeshLods.push_back(PendingMeshLod{ job.m_id, entry->second.m_mesh, &mesh, job.m_cancelFlag });
        m_meshLodWorker->Submit(std::move(job));
        return true;
    }

    bool AssetManager::IsMeshLodBuildPending(const Mesh& mesh) const {
        return std::ranges::any_of(m_pendingMeshLods, [&mesh](const PendingMeshLod& pending) { return pending.m_address == &mesh && !pending.m_mesh.expired(); });
    }

    void AssetManager::ProcessMeshLodResults() {
        if (m_meshLodWorker == nullptr) {
            return;
        }
        for (const PendingMeshLod& pending : m_pendingMeshLods) {
            if (pending.m_mesh.expired()) {
                pending.m_cancelFlag->store(true, std::memory_order_relaxed);
            }
        }
        for (MeshLodBuildResult& result : m_meshLodWorker->TakeResults()) {
            const auto found = std::ranges::find_if(m_pendingMeshLods, [&result](const PendingMeshLod& pending) { return pending.m_id == result.m_id; });
            if (found == m_pendingMeshLods.end()) {
                continue;
            }
            const std::shared_ptr<Mesh> mesh = found->m_mesh.lock();
            m_pendingMeshLods.erase(found);
            if (mesh == nullptr || result.m_isCancelled || !result.m_error.empty()) {
                continue; // 失敗の Error は働き手が出してある
            }
            if (result.m_preparedLevels.empty()) {
                ENGINE_LOG_WARN("The mesh could not be reduced, so no LOD levels were made.");
                continue;
            }
            // 読み込んだ後にファイルが変わっていると、サブメッシュの並びが今の Mesh と合わない（別の材質で描かないよう、段にしない）
            const std::span<const SubMesh> baseSubMeshes = mesh->GetSubMeshes();
            const bool isSameLayout = std::ranges::all_of(result.m_preparedLevels, [baseSubMeshes](const PreparedMeshData& level) {
                return std::ranges::equal(level.m_source.m_subMeshes, baseSubMeshes, [](const SubMesh& a, const SubMesh& b) { return a.m_name == b.m_name; });
            });
            if (!isSameLayout) {
                ENGINE_LOG_WARN("The LOD levels were discarded because the source file no longer matches the loaded mesh (its sub-meshes differ).");
                continue;
            }
            const UploadBatch batch(m_graphicsDevice->GetResourceUploader());
            std::vector<std::shared_ptr<Mesh>> lodMeshes;
            lodMeshes.reserve(result.m_preparedLevels.size());
            for (PreparedMeshData& level : result.m_preparedLevels) {
                auto lodMesh = std::make_shared<Mesh>();
                if (!lodMesh->Create(*m_graphicsDevice, std::move(level))) {
                    break; // Error は Mesh::Create が出す
                }
                lodMeshes.push_back(std::move(lodMesh));
            }
            mesh->SetLodMeshes(std::move(lodMeshes));
        }
    }

    void AssetManager::Update() {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::Update is called from a thread other than the one that initialized it (main thread only).");
        if (m_graphicsDevice == nullptr || m_loadWorker == nullptr || m_preloadTracker == nullptr) {
            return;
        }
        ProcessMeshLodResults(); // 粗い段（DOD-2 の ⑥）
        // 1. 待つ持ち手がいなくなった仕事に、取り消しの印を立てる（働き手は、始める前と、長い仕事の途中で見て、やめる。解き終わった物の結果は ApplyLoadResult が捨てる）
        m_preloadTracker->CancelAbandonedJobs();
        // 2. 届いた結果を受け取る（働き手 → 主。値だけ）
        for (AssetLoadResult& result : m_loadWorker->TakeResults()) {
            m_arrivedLoadResults.push_back(std::move(result));
        }
        // 3. 主の時間の予算まで、届いた順に GPU の段にかけ、1 つの束にまとめる（ResourceUploader の End は 1 回。前のフレームの GPU の仕事も待つので、束を分けない）。
        //    予算と比べるのは束を閉じる前の時間で、End の待ち（Texture か Mesh を作ったときだけ。写しの終わりと、直接のキューの前のフレームの仕事）は予算の外
        //    （持ち手には分けて足す。8e のレビュー G1、G3）
        if (!m_arrivedLoadResults.empty()) {
            const auto start = std::chrono::steady_clock::now();
            const auto elapsedMilliseconds = [&start] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(); };
            std::vector<std::shared_ptr<PreloadState>> touchedStates;
            std::size_t appliedCount = 0;
            double gpuStageMilliseconds = 0.0;
            {
                const UploadBatch batch(m_graphicsDevice->GetResourceUploader());
                do {
                    ApplyLoadResult(std::move(m_arrivedLoadResults[appliedCount]), touchedStates);
                    ++appliedCount;
                } while (appliedCount < m_arrivedLoadResults.size() && elapsedMilliseconds() < kPreloadMainBudgetMilliseconds);
                gpuStageMilliseconds = elapsedMilliseconds();
            } // ここで束を閉じる（何か積んでいれば、写しの終わりを 1 回待つ）
            m_arrivedLoadResults.erase(m_arrivedLoadResults.begin(), m_arrivedLoadResults.begin() + static_cast<std::ptrdiff_t>(appliedCount));
            const double waitMilliseconds = elapsedMilliseconds() - gpuStageMilliseconds;
            for (const std::shared_ptr<PreloadState>& state : touchedStates) {
                state->m_mainMilliseconds += gpuStageMilliseconds;
                state->m_mainWaitMilliseconds += waitMilliseconds;
                ++state->m_mainFrameCount;
            }
        }
        // 4. 済んだ持ち手の Info
        ReportFinishedPreloads();
        // 5. Mesh が消えた glTF の項目の材質の表（埋め込みの画像のバイト）を手放す。表を使うのは Mesh が生きている間だけで、消えた後の LoadModel と
        //    裏読みはファイルから読み直して項目を作り直す（8f のレビューの直し。PMX の小さな表は 8e までの決まりどおり Finalize まで残す）
        for (auto& item : m_meshes) {
            if (item.second.m_gltfMaterials != nullptr && item.second.m_mesh.expired()) {
                item.second.m_gltfMaterials.reset();
            }
        }
    }

    void AssetManager::ApplyLoadResult(AssetLoadResult&& result, std::vector<std::shared_ptr<PreloadState>>& touchedStates) {
        // 帳簿から仕事を外す（覚えの無い番号は捨てる。鍵の対応は、この仕事を指しているときだけ消える。AssetPreloadTracker::TakeJob）
        std::optional<AssetPreloadTracker::TakenJob> job = m_preloadTracker->TakeJob(result.m_id);
        if (!job.has_value()) {
            return;
        }
        // 取り消した仕事と、生きている待ち手のいない仕事の結果は捨てる（資源を作らない。Warn も Error も出さない）
        if (result.m_isCancelled || job->m_liveWaiters.empty()) {
            return;
        }
        // 時間とバイトは、この仕事を待つ持ち手のそれぞれに 1 回ずつ足す
        std::vector<PreloadState*> countedStates;
        for (const AssetPreloadTracker::LiveWaiter& waiter : job->m_liveWaiters) {
            if (std::ranges::find(countedStates, waiter.m_state.get()) == countedStates.end()) {
                countedStates.push_back(waiter.m_state.get());
                waiter.m_state->m_workerMilliseconds += result.m_cpuMilliseconds;
                waiter.m_state->m_fileBytes += result.m_fileBytes;
            }
            if (std::ranges::find(touchedStates, waiter.m_state) == touchedStates.end()) {
                touchedStates.push_back(waiter.m_state);
            }
        }
        // GPU の段。裏読みの途中に同期の Load* が先に読んでいれば、それを使う（資源を二重に作らない）。束の End が失敗しても、ここで作った物は読めたに数える
        // （End が失敗するのは記録の誤りか、待つ間のデバイスの落ちだけ。Error は ResourceUploader が出す。8e のレビュー G7。結果を返す口は後の段）
        switch (job->m_kind) {
        case AssetLoadKind::Texture: {
            std::shared_ptr<Texture> texture = FindLiveTexture(job->m_key, job->m_textureColorSpace);
            if (texture == nullptr && result.m_texture.m_data.has_value()) {
                texture = AddTexture(job->m_key, job->m_relative, *result.m_texture.m_data, false);
            }
            for (const AssetPreloadTracker::LiveWaiter& waiter : job->m_liveWaiters) {
                if (waiter.m_isModelTexture) {
                    // Model の材質のテクスチャ（読めなくても、Model は失敗にしない。後の LoadModel の LoadTexture が、同じ Error をもう 1 回出す）
                    waiter.m_state->OnModelTextureArrived(waiter.m_itemIndex, texture);
                    continue;
                }
                PreloadState::Item& item = waiter.m_state->m_items[waiter.m_itemIndex];
                item.m_texture = texture;
                waiter.m_state->Complete(item, texture == nullptr);
            }
            break;
        }
        case AssetLoadKind::Mesh:
        case AssetLoadKind::Model: {
            std::shared_ptr<Mesh> mesh;
            if (const auto cached = m_meshes.find(job->m_key); cached != m_meshes.end()) {
                mesh = cached->second.m_mesh.lock();
            }
            if (mesh == nullptr && result.m_mesh.m_data.has_value()) {
                mesh = AddMesh(job->m_key, job->m_relative, std::move(result.m_mesh)).m_mesh;
            }
            // OBJ の .mtl の材質を、Mesh のキャッシュの項目に覚える（後の LoadModel は .mtl を読まない）
            if (mesh != nullptr && result.m_materialLibraries.has_value()) {
                if (const auto entry = m_meshes.find(job->m_key); entry != m_meshes.end() && entry->second.m_materialLibraryContents == nullptr) {
                    entry->second.m_materialLibraryContents = std::make_shared<const MaterialLibraryContents>(std::move(*result.m_materialLibraries));
                }
            }
            // glTF の Model: 働き手が解いた埋め込みの画像を、テクスチャのキャッシュに「モデルのパス#images/番号」で入れる（生きている物があれば、それを使う。
            // 読めなかった画像は飛ばす。後の LoadModel が表のバイトから解き直し、同じ Error をもう 1 回出す。8f）
            std::vector<std::shared_ptr<Texture>> embeddedTextures;
            if (mesh != nullptr) {
                for (const DecodedEmbeddedImage& image : result.m_embeddedImages) {
                    std::filesystem::path key = MakeEmbeddedImagePath(job->m_key, image.m_imageIndex);
                    std::shared_ptr<Texture> texture = image.m_data.has_value() ? FindLiveTexture(key, image.m_data->m_colorSpace) : nullptr;
                    if (texture == nullptr && image.m_data.has_value()) {
                        texture = AddTexture(std::move(key), MakeEmbeddedImagePath(job->m_relative, image.m_imageIndex), *image.m_data, true);
                    }
                    if (texture != nullptr) {
                        embeddedTextures.push_back(std::move(texture));
                    }
                }
            }
            for (const AssetPreloadTracker::LiveWaiter& waiter : job->m_liveWaiters) {
                PreloadState::Item& item = waiter.m_state->m_items[waiter.m_itemIndex];
                item.m_mesh = mesh;
                if (job->m_kind == AssetLoadKind::Mesh || mesh == nullptr) {
                    waiter.m_state->Complete(item, mesh == nullptr);
                    continue;
                }
                // Model: 形が済んだので、埋め込みの画像のテクスチャを持ち、材質のテクスチャを頼む（キャッシュに無い物は働き手に渡す）
                waiter.m_state->MarkModelMeshDone(waiter.m_itemIndex);
                item.m_modelTextures.insert(item.m_modelTextures.end(), embeddedTextures.begin(), embeddedTextures.end());
                RequestModelTextures(waiter.m_state, waiter.m_itemIndex, result.m_modelTextures, result.m_modelDataTextures);
            }
            break;
        }
        case AssetLoadKind::Motion: {
            std::shared_ptr<const MotionClip> motion;
            if (const auto cached = m_motions.find(job->m_key); cached != m_motions.end()) {
                motion = cached->second.m_motion.lock();
            }
            if (motion == nullptr && result.m_motion.m_clip.has_value()) {
                motion = AddMotion(job->m_key, job->m_relative, std::move(*result.m_motion.m_clip));
            }
            for (const AssetPreloadTracker::LiveWaiter& waiter : job->m_liveWaiters) {
                PreloadState::Item& item = waiter.m_state->m_items[waiter.m_itemIndex];
                item.m_motion = motion;
                waiter.m_state->Complete(item, motion == nullptr);
            }
            break;
        }
        case AssetLoadKind::Sound: {
            std::shared_ptr<const SoundClip> sound;
            if (const auto cached = m_sounds.find(job->m_key); cached != m_sounds.end()) {
                sound = cached->second.m_sound.lock();
            }
            if (sound == nullptr && result.m_sound.m_clip.has_value()) {
                sound = AddSound(job->m_key, job->m_relative, std::move(*result.m_sound.m_clip));
            }
            for (const AssetPreloadTracker::LiveWaiter& waiter : job->m_liveWaiters) {
                PreloadState::Item& item = waiter.m_state->m_items[waiter.m_itemIndex];
                item.m_sound = sound;
                waiter.m_state->Complete(item, sound == nullptr);
            }
            break;
        }
        }
    }

    void AssetManager::RequestModelTextures(const std::shared_ptr<PreloadState>& state, std::size_t itemIndex, std::span<const std::filesystem::path> texturePaths,
        std::span<const std::filesystem::path> dataTexturePaths) {
        // 材質のテクスチャは、LoadModel が LoadTexture に渡すのと同じ色の空間（色の絵は既定の Color、glTF のデータの絵は Data。9e1、9e1b）
        for (const auto& [paths, colorSpace] : { std::pair(texturePaths, kDefaultTextureColorSpace), std::pair(dataTexturePaths, TextureColorSpace::Data) }) {
            for (const std::filesystem::path& path : paths) {
                std::filesystem::path relative;
                std::filesystem::path key;
                if (!TryMakeAssetKey(path, relative, key)) {
                    continue; // 外を指すパスは黙って飛ばす（後の LoadModel の LoadTexture が Error を出す。8e のレビュー B4）
                }
                if (std::shared_ptr<Texture> texture = FindLiveTexture(key, colorSpace)) {
                    state->m_items[itemIndex].m_modelTextures.push_back(std::move(texture));
                    continue;
                }
                state->AddPendingModelTexture(itemIndex);
                EnqueueLoadJob(AssetLoadKind::Texture, colorSpace, path, std::move(relative), std::move(key), state, itemIndex, true);
            }
        }
        // 待つ物が無ければ、ここで済む（形が読めなかったら失敗。両方の列を頼んだ後に 1 回だけ見る）
        state->CompleteModelIfReady(itemIndex);
    }

    void AssetManager::ReportFinishedPreloads() {
        // 済んだ持ち手を帳簿の見張りから外して受け取り、Info はこの関数の本体から出す（ラムダの中で出すと、発生元の名前がラムダの名前になる）
        for (const std::shared_ptr<PreloadState>& state : m_preloadTracker->TakeFinishedStates()) {
            const double totalMilliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - state->m_startTime).count();
            ENGINE_LOG_INFO(std::format("Preloaded {} assets ({} failed, {:.2f} MB of files) in {:.1f} ms (worker {:.1f} ms; main {:.1f} ms + End wait {:.1f} ms over {} frames).",
                state->m_items.size(), state->m_failedCount, static_cast<double>(state->m_fileBytes) / (1024.0 * 1024.0), totalMilliseconds, state->m_workerMilliseconds,
                state->m_mainMilliseconds, state->m_mainWaitMilliseconds, state->m_mainFrameCount));
        }
    }

    std::shared_ptr<const MotionClip> AssetManager::AddMotion(std::filesystem::path key, std::filesystem::path relative, MotionClip&& clip) {
        auto motion = std::make_shared<const MotionClip>(std::move(clip));
        // 使われなくなって切れた項目は、ここで上書きする
        CountLoad(AssetKind::Motion, key);
        m_motions[std::move(key)] = MotionEntry{ std::move(relative), motion };
        return motion;
    }

    std::shared_ptr<const SoundClip> AssetManager::AddSound(std::filesystem::path key, std::filesystem::path relative, SoundClip&& clip) {
        auto sound = std::make_shared<const SoundClip>(std::move(clip));
        // 使われなくなって切れた項目は、ここで上書きする
        CountLoad(AssetKind::Sound, key);
        m_sounds[std::move(key)] = SoundEntry{ std::move(relative), sound };
        return sound;
    }

    std::shared_ptr<const MotionClip> AssetManager::LoadMotion(const std::filesystem::path& relativePath) {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::LoadMotion is called from a thread other than the one that initialized it (main thread only).");
        // デバイスは使わないが、ほかの資産と同じく、初期化の前と Finalize の後は読まない
        if (m_graphicsDevice == nullptr) {
            ENGINE_LOG_ERROR("failed: AssetManager is not initialized.");
            return nullptr;
        }
        std::filesystem::path relative;
        std::filesystem::path key;
        if (!TryMakeAssetKey(relativePath, relative, key)) {
            ENGINE_LOG_ERROR(std::format("failed: asset path must be relative and stay inside the asset folder ({}).", PathToUtf8(relativePath)));
            return nullptr;
        }
        // 読めるのは VMD と FBX だけ（鍵は英字が小文字なので、.VMD と .FBX も通る）。.vpd などを書いた人に、読めない形式だと伝える
        if (!IsLoadableMotionExtension(key)) {
            ENGINE_LOG_ERROR(FormatUnsupportedMotionFileType(relativePath));
            return nullptr;
        }

        // 使われている間は、同じものを返す（ファイルを読み直さない）
        if (const auto found = m_motions.find(key); found != m_motions.end()) {
            if (std::shared_ptr<const MotionClip> cached = found->second.m_motion.lock()) {
                return cached;
            }
        }

        // CPU の段（読んで解く）→ キャッシュに入れる。ファイルが無い・読めないときの Error は、ここで出す（発生元を LoadMotion にする）。
        // 読めない VMD と FBX の Error（パス、理由、バイトの位置）は TryParseVmd と TryParseFbxMotion が出す
        DecodedMotion decoded = DecodeMotionFile(MakeFileRequest(relativePath, relative, key));
        if (!decoded.m_error.empty()) {
            ENGINE_LOG_ERROR(decoded.m_error);
        }
        if (!decoded.m_clip) {
            return nullptr;
        }
        return AddMotion(std::move(key), std::move(relative), std::move(*decoded.m_clip));
    }

    std::shared_ptr<const SoundClip> AssetManager::LoadSound(const std::filesystem::path& relativePath) {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::LoadSound is called from a thread other than the one that initialized it (main thread only).");
        // デバイスは使わないが、ほかの資産と同じく、初期化の前と Finalize の後は読まない
        if (m_graphicsDevice == nullptr) {
            ENGINE_LOG_ERROR("failed: AssetManager is not initialized.");
            return nullptr;
        }
        std::filesystem::path relative;
        std::filesystem::path key;
        if (!TryMakeAssetKey(relativePath, relative, key)) {
            ENGINE_LOG_ERROR(std::format("failed: asset path must be relative and stay inside the asset folder ({}).", PathToUtf8(relativePath)));
            return nullptr;
        }
        // 読めるのは WAV と、Media Foundation で解く MP3・FLAC・M4A・WMA（鍵は英字が小文字なので、.WAV や .MP3 も通る）。.ogg などを書いた人に、読めない形式だと伝える
        if (!IsLoadableSoundExtension(key)) {
            ENGINE_LOG_ERROR(FormatUnsupportedSoundFileType(relativePath));
            return nullptr;
        }

        // 使われている間は、同じものを返す（ファイルを読み直さない）
        if (const auto found = m_sounds.find(key); found != m_sounds.end()) {
            if (std::shared_ptr<const SoundClip> cached = found->second.m_sound.lock()) {
                return cached;
            }
        }

        // CPU の段（読んで解く）→ キャッシュに入れる。ファイルが無い・読めないときの Error は、ここで出す（発生元を LoadSound にする）。
        // 読めない音の Error（パス、理由）は、解く関数（TryParseWav と MediaFoundationDecoder::TryDecode）が出す。解き手は主のスレッドの物（働き手の物とは別）
        DecodedSound decoded = DecodeSoundFile(MakeFileRequest(relativePath, relative, key), m_soundDecoder.get());
        if (!decoded.m_error.empty()) {
            ENGINE_LOG_ERROR(decoded.m_error);
        }
        if (!decoded.m_clip) {
            return nullptr;
        }
        return AddSound(std::move(key), std::move(relative), std::move(*decoded.m_clip));
    }

#if ENGINE_DEBUG_TOOLS
    void AssetManager::SetPreloadDelayMilliseconds(std::uint32_t milliseconds) {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::SetPreloadDelayMilliseconds is called from a thread other than the one that initialized it (main thread only).");
        if (m_loadWorker != nullptr) {
            m_loadWorker->SetDebugDelayMilliseconds(milliseconds);
        }
    }

    std::uint32_t AssetManager::GetPreloadDelayMilliseconds() const {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::GetPreloadDelayMilliseconds is called from a thread other than the one that initialized it (main thread only).");
        return m_loadWorker != nullptr ? m_loadWorker->GetDebugDelayMilliseconds() : 0;
    }

    std::size_t AssetManager::GetPendingPreloadJobCount() const {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::GetPendingPreloadJobCount is called from a thread other than the one that initialized it (main thread only).");
        return m_preloadTracker != nullptr ? m_preloadTracker->GetPendingJobCount() : 0;
    }

    std::size_t AssetManager::GetArrivedPreloadResultCount() const {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::GetArrivedPreloadResultCount is called from a thread other than the one that initialized it (main thread only).");
        return m_arrivedLoadResults.size();
    }

    std::vector<AssetCacheEntry> AssetManager::CollectCacheEntries() const {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::CollectCacheEntries is called from a thread other than the one that initialized it (main thread only).");
        std::vector<AssetCacheEntry> entries;
        entries.reserve(m_textures.size() + m_meshes.size() + m_motions.size() + m_sounds.size() + m_shaders.size());
        // use_count は weak_ptr から読む（lock しないので、持ち主を増やさない）
        const auto makeEntry = [this](AssetKind kind, const std::filesystem::path& key, const std::filesystem::path& relativePath, long useCount) {
            AssetCacheEntry entry;
            entry.m_kind = kind;
            entry.m_relativePath = relativePath;
            entry.m_useCount = useCount;
            const auto found = m_loadCounts.find({ kind, key });
            entry.m_loadCount = found != m_loadCounts.end() ? found->second : 0;
            return entry;
        };
        for (const auto& [key, item] : m_textures) {
            // 一度でも読んだ色の空間ごとに 1 行（同じパスを色とデータで読むと 2 行。9e1）
            for (std::size_t slot = 0; slot < kTextureColorSpaceCount; ++slot) {
                if (!item.m_isLoaded[slot]) {
                    continue;
                }
                AssetCacheEntry entry = makeEntry(AssetKind::Texture, key, item.m_relativePath, item.m_textures[slot].use_count());
                entry.m_texture = item.m_textures[slot];
                entry.m_textureColorSpace = static_cast<TextureColorSpace>(slot);
                entry.m_isEmbedded = item.m_isEmbedded;
                entries.push_back(std::move(entry));
            }
        }
        for (const auto& [key, item] : m_meshes) {
            AssetCacheEntry entry = makeEntry(AssetKind::Mesh, key, item.m_relativePath, item.m_mesh.use_count());
            entry.m_mesh = item.m_mesh;
            entries.push_back(std::move(entry));
        }
        for (const auto& [key, item] : m_motions) {
            AssetCacheEntry entry = makeEntry(AssetKind::Motion, key, item.m_relativePath, item.m_motion.use_count());
            entry.m_motion = item.m_motion;
            entries.push_back(std::move(entry));
        }
        for (const auto& [key, item] : m_sounds) {
            AssetCacheEntry entry = makeEntry(AssetKind::Sound, key, item.m_relativePath, item.m_sound.use_count());
            entry.m_sound = item.m_sound;
            entries.push_back(std::move(entry));
        }
        for (const auto& [key, item] : m_shaders) {
            // シェーダーは AssetManager が Finalize まで持つので、持ち主の数に AssetManager の 1 つを含む（0 にならない）
            AssetCacheEntry entry = makeEntry(AssetKind::Shader, std::filesystem::path(key), item.m_relativePath, item.m_shader.use_count());
            entry.m_shader = item.m_shader;
            entries.push_back(std::move(entry));
        }
        return entries;
    }

    void AssetManager::RequestTextureReload(const std::filesystem::path& relativePath) {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::RequestTextureReload is called from a thread other than the one that initialized it (main thread only).");
        std::filesystem::path relative;
        std::filesystem::path key;
        if (!TryMakeAssetKey(relativePath, relative, key) || !m_textures.contains(key)) {
            ENGINE_LOG_WARN(std::format("The texture is not reloaded because it is not in the cache ({}).", PathToUtf8(relativePath)));
            return;
        }
        // glTF の埋め込みの画像は、読み直すファイルが無い（モデルのファイルの中にある。8f）
        if (m_textures.at(key).m_isEmbedded) {
            ENGINE_LOG_WARN(std::format("The texture is not reloaded because it is embedded in a model file (glTF or FBX) ({}).", PathToUtf8(relativePath)));
            return;
        }
        if (std::ranges::find(m_pendingTextureReloads, key) == m_pendingTextureReloads.end()) {
            m_pendingTextureReloads.push_back(std::move(key));
        }
    }

    void AssetManager::ReloadPendingTextures() {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::ReloadPendingTextures is called from a thread other than the one that initialized it (main thread only).");
        // 読み直している間に頼みが増えても、次の呼び出しに回す（ここでは、今ある頼みだけを読む）
        const std::vector<std::filesystem::path> keys = std::exchange(m_pendingTextureReloads, {});
        if (keys.empty() || m_graphicsDevice == nullptr) {
            return;
        }
        for (const std::filesystem::path& key : keys) {
            const auto found = m_textures.find(key);
            if (found == m_textures.end()) {
                continue; // 項目は Finalize まで消えず、Finalize は頼みも消すので、ここには来ない（念のため）
            }
            // 使われている色の空間の Texture を全部読み直す（同じ画像を色とデータで読んだ物は 2 つ。9e1）
            std::vector<std::pair<std::shared_ptr<Texture>, TextureColorSpace>> textures;
            for (std::size_t slot = 0; slot < kTextureColorSpaceCount; ++slot) {
                if (std::shared_ptr<Texture> texture = found->second.m_textures[slot].lock()) {
                    textures.emplace_back(std::move(texture), static_cast<TextureColorSpace>(slot));
                }
            }
            if (textures.empty()) {
                ENGINE_LOG_WARN(std::format("The texture is not reloaded because it has been released ({}).", PathToUtf8(found->second.m_relativePath)));
                continue;
            }
            // 画像を先に読む（読めなければ、作り直さずに前の中身のまま。ImageLoader が Error を出す）。読むのは、読み直しのフォルダ（リポジトリの Assets）
            const std::filesystem::path fullPath = GetAssetReloadRoot() / found->second.m_relativePath;
            std::error_code error;
            if (!std::filesystem::exists(fullPath, error)) {
                ENGINE_LOG_ERROR(std::format("failed: texture file not found; the texture is kept as it was ({}).", PathToUtf8(fullPath)));
                continue;
            }
            const std::optional<ImageData> image = m_imageLoader->TryLoad(fullPath);
            if (!image) {
                continue;
            }
            // 同じ Texture の中身を、前と同じ色の空間で作り直す（Material と MeshRenderer は、同じ shared_ptr のまま新しい絵を使う）
            for (const auto& [texture, colorSpace] : textures) {
                if (texture->Create(*m_graphicsDevice, image->m_width, image->m_height, image->m_pixels, true, found->second.m_relativePath.c_str(), colorSpace)) {
                    ENGINE_LOG_INFO(std::format("Reloaded the texture ({}, {} x {}).", PathToUtf8(found->second.m_relativePath), image->m_width, image->m_height));
                }
            }
        }
    }

    std::vector<GameShaderReloadEntry> AssetManager::CollectShaderReloadEntries() const {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::CollectShaderReloadEntries is called from a thread other than the one that initialized it (main thread only).");
        std::vector<GameShaderReloadEntry> entries;
        for (const auto& [key, item] : m_shaders) {
            // 読んだ物は Finalize まで持つので、全部を読み直す。形を読めなかった物だけは読み直さない（Warn は LoadShader が出した）
            if (!item.m_isReloadable) {
                continue;
            }
            entries.push_back(GameShaderReloadEntry{ item.m_shader, PathToUtf8(item.m_relativePath), item.m_desc.m_vertexLayout, item.m_sourceFiles });
        }
        return entries;
    }

    std::vector<ComputeShaderReloadEntry> AssetManager::CollectComputeShaderReloadEntries() const {
        ENGINE_ASSERT(IsOnOwnerThread(), "AssetManager::CollectComputeShaderReloadEntries is called from a thread other than the one that initialized it (main thread only).");
        std::vector<ComputeShaderReloadEntry> entries;
        for (const auto& [key, item] : m_computeShaders) {
            if (item.m_isReloadable) {
                entries.push_back(ComputeShaderReloadEntry{ item.m_shader, PathToUtf8(item.m_relativePath), item.m_sourceFile });
            }
        }
        return entries;
    }

    void AssetManager::CountLoad(AssetKind kind, const std::filesystem::path& key) { ++m_loadCounts[{ kind, key }]; }
#else
    void AssetManager::CountLoad([[maybe_unused]] AssetKind kind, [[maybe_unused]] const std::filesystem::path& key) {}
#endif

    AssetManager::MeshLoadResult AssetManager::LoadMeshFile(const std::filesystem::path& relativePath, std::string_view kind) {
        // Error の文は返して、LoadMesh と LoadModel が出す（発生元が、Game が呼んだ関数になる）
        MeshLoadResult result;
        if (m_graphicsDevice == nullptr) {
            result.m_error = "failed: AssetManager is not initialized.";
            return result;
        }
        std::filesystem::path relative;
        std::filesystem::path key;
        if (!TryMakeAssetKey(relativePath, relative, key)) {
            result.m_error = std::format("failed: asset path must be relative and stay inside the asset folder ({}).", PathToUtf8(relativePath));
            return result;
        }
        // 読めるのは OBJ と PMX と glTF だけ（鍵は英字が小文字なので、.OBJ と .GLB も通る）。.fbx などを書いた人に、読めない形式だと伝える
        if (!IsLoadableMeshExtension(key)) {
            result.m_error = FormatUnsupportedMeshFileType(kind, relativePath);
            return result;
        }

        // 使われている間は、同じものを返す（ファイルを読み直さない。LoadMesh と LoadModel で同じキャッシュ）
        if (const auto found = m_meshes.find(key); found != m_meshes.end()) {
            if (std::shared_ptr<Mesh> cached = found->second.m_mesh.lock()) {
                result.m_mesh = std::move(cached);
                result.m_key = key;
                result.m_relativePath = found->second.m_relativePath;
                result.m_materialLibraries = found->second.m_materialLibraries;
                if (found->second.m_pmxMaterials != nullptr) {
                    result.m_pmxMaterials = std::make_unique<PmxMaterialTable>(*found->second.m_pmxMaterials);
                }
                result.m_gltfMaterials = found->second.m_gltfMaterials;
                return result;
            }
        }

        // CPU の段（ファイルを読んで解き、確かめ・輪郭線の法線・メッシュレット・境界まで作る）→ GPU の段（Mesh を作ってキャッシュに入れる）。
        // ファイルが無い・読めないときの文は返して、LoadMesh と LoadModel が出す。パーサーと TryPrepareMeshData の Error は、それぞれが出す
        const AssetFileRequest fileRequest = MakeFileRequest(relativePath, relative, key);
        DecodedMesh decoded = DecodeMeshFile(fileRequest, kind, m_graphicsDevice->IsMeshShaderSupported());
        // MToon の輪郭線の太さの絵を、頂点の倍率へ焼く（Mesh のキャッシュは LoadMesh と LoadModel で同じ物なので、どちらでも焼く。9m4）
        (void)BakeMToonOutlineWidthTextures(m_imageLoader.get(), fileRequest, decoded); // 取り消しの印を渡さないので、いつも true
        if (!decoded.m_data) {
            result.m_error = std::move(decoded.m_error);
            return result;
        }
        return AddMesh(std::move(key), std::move(relative), std::move(decoded));
    }

    AssetManager::MeshLoadResult AssetManager::AddMesh(std::filesystem::path key, std::filesystem::path relative, DecodedMesh&& decoded) {
        MeshLoadResult result;
        ENGINE_ASSERT(decoded.m_data.has_value(), "AddMesh needs a decoded mesh.");
        auto mesh = std::make_shared<Mesh>();
        if (!decoded.m_data || !mesh->Create(*m_graphicsDevice, std::move(*decoded.m_data))) {
            return result; // Error は Mesh::Create が出す
        }
        // 粗い段（glTF の名前の約束）は、段 0 の Mesh が持つ（段 0 が生きている間だけ生きる。作れない段から後は持たない。Error は Mesh::Create が出す。DOD-2a の ⑤）
        std::vector<std::shared_ptr<Mesh>> lodMeshes;
        lodMeshes.reserve(decoded.m_lodLevels.size());
        for (PreparedMeshData& level : decoded.m_lodLevels) {
            auto lodMesh = std::make_shared<Mesh>();
            if (!lodMesh->Create(*m_graphicsDevice, std::move(level))) {
                break;
            }
            lodMeshes.push_back(std::move(lodMesh));
        }
        mesh->SetLodMeshes(std::move(lodMeshes));
        // 使われなくなって切れた項目は、ここで上書きする。mtllib の一覧と PMX と glTF の材質の表も入れる（LoadMesh で読んだ後の LoadModel も、.obj、.pmx、
        // glTF を読み直さない）。PMX の材質の表は項目だけが持ち、結果には写しを入れる（glTF の表は写さずに分け合う）
        result.m_materialLibraries = decoded.m_materialLibraries;
        if (decoded.m_pmxMaterials != nullptr) {
            result.m_pmxMaterials = std::make_unique<PmxMaterialTable>(*decoded.m_pmxMaterials);
        }
        result.m_gltfMaterials = decoded.m_gltfMaterials; // glTF の表は写さずに分け合う（埋め込みの画像のバイトを含む。8f）
        CountLoad(AssetKind::Mesh, key);
        result.m_key = key;
        result.m_relativePath = relative;
        m_meshes[std::move(key)] =
            MeshEntry{ std::move(relative), mesh, std::move(decoded.m_materialLibraries), std::move(decoded.m_pmxMaterials), nullptr, std::move(decoded.m_gltfMaterials) };
        result.m_mesh = std::move(mesh);
        return result;
    }

    std::vector<std::shared_ptr<Material>> AssetManager::CreatePmxMaterials(const std::filesystem::path& pmxPath, const PmxMaterialTable& table,
        const std::shared_ptr<Shader>& shader) {
        // テクスチャは、この呼び出しの中だけの表で、1 つのパスにつき LoadTexture を 1 回だけ呼ぶ（通常とスフィアに同じ番号を使っても 1 回）
        LoadedTextures textures;
        const auto loadTexture = [this, &table, &textures](std::int32_t index) -> std::shared_ptr<Texture> {
            // 番号は TryParsePmx が確かめてある（範囲の外は -1）。空のパスは無しとみなす
            if (index < 0) {
                return nullptr;
            }
            const std::filesystem::path& path = table.m_texturePaths[static_cast<std::size_t>(index)];
            return path.empty() ? nullptr : LoadTextureOnce(*this, textures, path);
        };
        // 共有トゥーン（toon01〜toon10）は、.pmx の隣にあるときだけ使う。番号ごとに 1 回だけ探す（std::nullopt はファイルが無い。
        // 有って読めなければ nullptr で、その Error は LoadTexture が出す）。無いことは LoadTexture の Error にせず、まとめて Warn にする
        std::map<std::int32_t, std::optional<std::shared_ptr<Texture>>> sharedToons;
        std::size_t missingSharedToonMaterialCount = 0;
        std::string missingSharedToonNames;

        std::vector<std::shared_ptr<Material>> materials;
        materials.reserve(table.m_materials.size());
        for (const PmxMaterialData& source : table.m_materials) {
            // 材質の 1 項目を、Material の 1 つの setter に写す（値は TryParsePmx が直してあるので、setter のアサートに当たらない）
            auto material = std::make_shared<Material>(shader, source.m_baseColor);
            material->SetDoubleSided(source.m_isDoubleSided);
            ApplyBaseColorTexture(*material, loadTexture(source.m_baseColorTextureIndex));
            // スフィアはモードによらず貼る（モードが None なら使わない。テクスチャが無くてもモードはそのまま写す）
            material->SetSphereTexture(loadTexture(source.m_sphereTextureIndex));
            material->SetSphereMode(source.m_sphereMode);
            if (source.m_toonTextureIndex >= 0) {
                material->SetToonTexture(loadTexture(source.m_toonTextureIndex));
            }
            else if (source.m_sharedToonIndex >= 0) {
                const auto [found, isNew] = sharedToons.try_emplace(source.m_sharedToonIndex);
                if (isNew) {
                    const std::filesystem::path toonPath = table.m_folder / std::format(L"toon{:02}.bmp", source.m_sharedToonIndex + 1);
                    std::error_code error;
                    if (std::filesystem::exists(m_projectAssetRoot / toonPath, error)) {
                        found->second = LoadTextureOnce(*this, textures, ToSlashSeparated(toonPath));
                    }
                    else {
                        missingSharedToonNames += std::format("{}{}", missingSharedToonNames.empty() ? "" : ", ", PathToUtf8(toonPath.filename()));
                    }
                }
                if (found->second.has_value()) {
                    material->SetToonTexture(*found->second);
                }
                else {
                    ++missingSharedToonMaterialCount;
                }
            }
            material->SetOutlineEnabled(source.m_isOutlineEnabled);
            material->SetOutlineColor(source.m_outlineColor);
            material->SetOutlineSize(source.m_outlineSize);
            // 反射色と反射の強さは入れるが、反射の印は off のまま（MMD の見え方を変えない。Game が on にしたときに、作者の値で光る）
            material->SetSpecularColor(source.m_specularColor);
            material->SetSpecularPower(source.m_specularPower);
            materials.push_back(std::move(material));
        }
        if (missingSharedToonMaterialCount > 0) {
            ENGINE_LOG_WARN(std::format("{} materials in the PMX file use shared toon textures that are not in its folder ({}); they have no toon shading until the files are put there ({}).",
                missingSharedToonMaterialCount, missingSharedToonNames, PathToUtf8(pmxPath)));
        }
        return materials;
    }

    std::vector<std::shared_ptr<Material>> AssetManager::CreateGltfMaterials(const std::filesystem::path& modelPath, const std::filesystem::path& modelKey,
        const std::filesystem::path& modelRelative, const GltfMaterialTable& table, const std::shared_ptr<Shader>& shader) {
        // テクスチャは、この呼び出しの中だけの表で、1 つのパスと色の空間につき LoadTexture を 1 回だけ呼ぶ。埋め込みの画像も、1 つの画像と色の空間につき
        // 1 回だけ取る（同じ画像を色とデータの両方で使えば、テクスチャは 2 つ。9e1b）
        LoadedTextures colorTextures;
        LoadedTextures dataTextures;
        std::map<std::pair<std::uint32_t, TextureColorSpace>, std::shared_ptr<Texture>> embeddedTextures; // 鍵は表の画像の位置と色の空間（読めなかった物も nullptr で覚える）
        const auto loadTexture = [&](const std::filesystem::path& path, const std::optional<std::uint32_t>& image, TextureColorSpace colorSpace) -> std::shared_ptr<Texture> {
            std::shared_ptr<Texture> result;
            if (image.has_value()) {
                // 埋め込みの画像（表の画像の位置。TryParseGltf が、足した画像の位置だけを入れる。外れたら、守りの if でテクスチャ無しにする）
                const std::uint32_t position = *image;
                ENGINE_ASSERT(position < table.m_images.size(), "A glTF material points to an embedded image that is not in its table.");
                const auto [found, isNew] = embeddedTextures.try_emplace(std::pair(position, colorSpace));
                if (isNew && position < table.m_images.size()) {
                    found->second = LoadEmbeddedTexture(modelPath, modelKey, modelRelative, table.m_images[position], colorSpace);
                }
                result = found->second;
            }
            else if (!path.empty()) {
                result = LoadTextureOnce(*this, colorSpace == TextureColorSpace::Data ? dataTextures : colorTextures, path, colorSpace);
            }
            return result;
        };
        // PBR の欄を読むシェーダーか（発光の写し方と、PBR のテクスチャを読むかを分ける。9e1b）
        const bool isPbrShading = shader != nullptr && shader->IsPbrShading();
        bool hasUnreadEmissiveTexture = false;
        bool hasMissingEmissiveTexture = false;

        // MToon（VRM 0.x。9m3 の ④）を Toon で読むとき: 陰のランプのテクスチャ（材質ごと。キャッシュの名前は「モデルのパス#mtoon/番号」）
        const bool isToonShading = shader != nullptr && shader->IsDisplayColorShading();
        const bool isMToonShading = shader != nullptr && shader->IsMToonShading();
        const auto loadToonRamp = [&](std::size_t materialIndex, const MToonToonRamp& ramp) -> std::shared_ptr<Texture> {
            const std::filesystem::path key(modelKey.native() + std::format(L"#mtoon/{}", materialIndex));
            if (std::shared_ptr<Texture> cached = FindLiveTexture(key, TextureColorSpace::Color)) {
                return cached;
            }
            std::optional<TextureData> data = TryPrepareTextureData(1, ramp.m_height, ramp.m_pixels, true, TextureColorSpace::Color);
            if (!data) {
                return nullptr;
            }
            return AddTexture(key, std::filesystem::path(modelRelative.native() + std::format(L"#mtoon/{}", materialIndex)), *data, true);
        };

        std::vector<std::shared_ptr<Material>> materials;
        materials.reserve(table.m_materials.size());
        for (const GltfMaterialData& source : table.m_materials) {
            // 材質の 1 項目を、Material の 1 つの setter に写す（値は TryParseGltf が範囲に収めてあるので、setter のアサートに当たらない）
            Vector4 baseColor = source.m_baseColor;
            float alphaCutoff = source.m_alphaCutoff;
            if (source.m_alphaMode == GltfAlphaMode::Mask) {
                const GltfMaskAlpha folded = FoldGltfMaskAlpha(baseColor.w, alphaCutoff);
                baseColor.w = folded.m_baseAlpha;
                alphaCutoff = folded.m_alphaCutoff;
            }
            auto material = std::make_shared<Material>(shader, baseColor);
            material->SetDoubleSided(source.m_isDoubleSided);
            // OPAQUE は TryParseGltf が A を 1 にしてある（テクスチャのアルファも使わない）。テクスチャの透ける画素では Blend にしない（alphaMode が決める）
            if (source.m_alphaMode == GltfAlphaMode::Mask) {
                material->SetAlphaMode(AlphaMode::Cutout);
                material->SetAlphaCutoff(alphaCutoff);
            }
            else if (source.m_alphaMode == GltfAlphaMode::Blend) {
                material->SetAlphaMode(AlphaMode::Blend);
            }
            // 光を当てない印（KHR_materials_unlit。PBR と Lit と MToon のシェーダーが読む）と、PBR の値の欄（読まないシェーダーでは使われない。9e1b）
            material->SetUnlit(source.m_isUnlit);
            material->SetMetallic(source.m_metallic);
            material->SetRoughness(source.m_roughness);
            material->SetNormalScale(source.m_normalScale);
            material->SetOcclusionStrength(source.m_occlusionStrength);
            material->SetEmissiveColor(source.m_emissiveColor);
            material->SetBaseColorTexture(loadTexture(source.m_baseColorTexturePath, source.m_baseColorImage, TextureColorSpace::Color));
            if (isPbrShading || (isMToonShading && !source.m_mtoon.has_value())) {
                // PBR の欄を読むシェーダー（と、MToon のシェーダーで描く MToon でない材質。法線と発光を同じ形で読む）: 金属と粗さ・法線マップ・遮蔽（データの絵）と発光（色の絵）のテクスチャを貼り、発光は 発光の色 × テクスチャ × 強さ
                // （強さは KHR_materials_emissive_strength。無ければ 1。発光の色が黒なら光らない）
                if (isPbrShading) {
                    material->SetMetallicRoughnessTexture(loadTexture(source.m_metallicRoughnessTexture.m_path, source.m_metallicRoughnessTexture.m_image, TextureColorSpace::Data));
                }
                material->SetNormalTexture(loadTexture(source.m_normalTexture.m_path, source.m_normalTexture.m_image, TextureColorSpace::Data));
                if (isPbrShading) {
                    material->SetOcclusionTexture(loadTexture(source.m_occlusionTexture.m_path, source.m_occlusionTexture.m_image, TextureColorSpace::Data));
                }
                std::shared_ptr<Texture> emissiveTexture = loadTexture(source.m_emissiveTexture.m_path, source.m_emissiveTexture.m_image, TextureColorSpace::Color);
                // 発光のテクスチャが書いてあるのに読めなかった材質（ファイルが無い、画像が壊れている、読み手が諦めた参照）は、白で全体を光らせずに、光らせない
                // （Error か Warn は読み手と LoadTexture が出してある。光るはずだった材質（発光の色が黒でなく強さが 0 より大きく、光を当てない印が無い）だけ、
                // Warn を 1 回足す。9e1b のレビューの直し）
                const bool isEmissiveTextureMissing = source.m_emissiveTexture.IsSpecified() && emissiveTexture == nullptr;
                material->SetEmissiveTexture(std::move(emissiveTexture));
                const Vector3& emissiveColor = source.m_emissiveColor;
                const bool isEmissive = (emissiveColor.x > 0.0f || emissiveColor.y > 0.0f || emissiveColor.z > 0.0f) && source.m_emissiveStrength > 0.0f;
                if (isEmissive && !isEmissiveTextureMissing) {
                    material->SetEmissionStrength(source.m_emissiveStrength);
                }
                else if (isEmissive && !source.m_isUnlit) {
                    hasMissingEmissiveTexture = true;
                }
            }
            else if (!source.m_emissiveTexture.IsSpecified()) {
                // PBR の欄を読まないシェーダー（Lit）: 発光の色は持てないので、基本色のまま光らせる（強さは emissiveFactor の最大の成分 × 強さ）。PBR のテクスチャは読まない
                if (source.m_emissionStrength > 0.0f) {
                    material->SetEmissionStrength(source.m_emissionStrength);
                }
            }
            else if (source.m_emissionStrength > 0.0f && !(isMToonShading && source.m_mtoon.has_value())) {
                // 発光のテクスチャが書いてある材質は（読めずに諦めた参照も。8f と同じ）、光る場所を表せないので、材質の全体を光らせずに、光らせない
                // （8f のレビューの直し。OBJ の map_Ke も読まず、光らせない）
                hasUnreadEmissiveTexture = true;
            }
            if (source.m_mtoon.has_value()) {
                ApplyMToon(*material, *source.m_mtoon, isToonShading, isPbrShading, isMToonShading, loadTexture, [&](const MToonToonRamp& ramp) { return loadToonRamp(materials.size(), ramp); }, hasMissingEmissiveTexture);
            }
            else if (isMToonShading) {
                // VRM の中の MToon でない材質（VRM/UnlitTexture など）を MToon のシェーダーで描くとき: 陰を付けない（陰の色と陰の絵を、基本色と基本色の絵にそろえる）
                material->SetShadeColor(Vector3(std::max(baseColor.x, 0.0f), std::max(baseColor.y, 0.0f), std::max(baseColor.z, 0.0f)));
                material->SetToonTexture(loadTexture(source.m_baseColorTexturePath, source.m_baseColorImage, TextureColorSpace::Color));
            }
            materials.push_back(std::move(material));
        }
        if (hasUnreadEmissiveTexture) {
            ENGINE_LOG_WARN(std::format("The glTF model {} has an emissive texture, which the shader does not read (only shaders that read the PBR fields do). "
                                        "The material is drawn without emission.",
                PathToUtf8(modelPath)));
        }
        if (hasMissingEmissiveTexture) {
            ENGINE_LOG_WARN(std::format("The glTF model {} has an emissive texture that could not be loaded. The material is drawn without emission "
                                        "(instead of glowing all over).",
                PathToUtf8(modelPath)));
        }
        return materials;
    }

    std::shared_ptr<Texture> AssetManager::LoadEmbeddedTexture(const std::filesystem::path& modelPath, const std::filesystem::path& modelKey,
        const std::filesystem::path& modelRelative, const GltfImageData& image, TextureColorSpace colorSpace) {
        std::filesystem::path key = MakeEmbeddedImagePath(modelKey, image.m_imageIndex);
        // 使われている間は、同じものを返す（解き直さない。裏読みの働き手が解いて入れた物も同じ。キャッシュは色の空間ごと。9e1、9e1b）
        if (std::shared_ptr<Texture> cached = FindLiveTexture(key, colorSpace)) {
            return cached;
        }
        // CPU の段（表のバイトを WIC で解き、ミップまで作る）→ GPU の段（Texture を作ってキャッシュに入れる）。Error の名前は、Game が書いたモデルのパス#images/番号
        const std::optional<TextureData> data =
            TryDecodeEmbeddedImage(*m_imageLoader, image, ToSlashSeparated(MakeEmbeddedImagePath(modelPath, image.m_imageIndex)), colorSpace, m_textureCache.get());
        if (!data) {
            return nullptr;
        }
        return AddTexture(std::move(key), MakeEmbeddedImagePath(modelRelative, image.m_imageIndex), *data, true);
    }

    std::vector<std::shared_ptr<Texture>> AssetManager::CollectLiveEmbeddedTextures(const std::filesystem::path& modelKey, const GltfMaterialTable& table) const {
        std::vector<std::shared_ptr<Texture>> textures;
        const std::vector<GltfImageUse> uses = CollectGltfImageUses(table);
        textures.reserve(uses.size());
        for (const GltfImageUse& use : uses) {
            if (std::shared_ptr<Texture> texture = FindLiveTexture(MakeEmbeddedImagePath(modelKey, table.m_images[use.m_image].m_imageIndex), use.m_colorSpace)) {
                textures.push_back(std::move(texture));
            }
        }
        return textures;
    }
} // namespace Engine
