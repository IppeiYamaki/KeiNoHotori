#include "Engine/Graphics/Resources/AssetLoadWorker.h"

#include <algorithm>
#include <chrono>
#include <format>
#include <string>
#include <system_error>
#include <thread>
#include <utility>

#include "Engine/Graphics/Resources/ImageLoader.h"
#include "Engine/Platform/Audio/MediaFoundationDecoder.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
#if ENGINE_DEBUG_TOOLS
        /// @brief 「読み込みを遅くする」の待ちを刻む長さ（ms。取り消しの印をこの間隔で見る）。
        constexpr std::uint32_t kDelaySliceMilliseconds = 10;
#endif

        /// @brief 仕事が取り消されたか（印が無ければ取り消されない）。
        [[nodiscard]] bool IsCancelled(const AssetLoadJob& job) { return job.m_cancelFlag != nullptr && job.m_cancelFlag->load(std::memory_order_relaxed); }

        /// @brief ファイルの大きさ（ファイルが無ければ 0）。
        [[nodiscard]] std::uint64_t GetFileBytes(const std::filesystem::path& path) {
            std::error_code error;
            const std::uintmax_t size = std::filesystem::file_size(path, error);
            return error ? 0 : static_cast<std::uint64_t>(size);
        }

        /// @brief WIC を使えないので画像を解けないときの Error の文（テクスチャの仕事と、glTF の Model の埋め込みの画像で同じ文）。
        /// @param name     画像のパスか名前（Game が書いたパス。埋め込みの画像は「モデルのパス#images/番号」）
        /// @param isInline 働き手が無く、Submit を呼んだスレッドの上で行ったか
        [[nodiscard]] std::string FormatImageLoaderUnavailable(const std::filesystem::path& name, bool isInline) {
            return isInline ? std::format("failed: the texture cannot be preloaded because the asset loader thread is not running ({}).", PathToUtf8(name))
                            : std::format("failed: the texture cannot be preloaded because the asset loader thread cannot use WIC ({}).", PathToUtf8(name));
        }

        /// @brief Media Foundation の解き手の物が無いので音を解けないときの Error の文（MP3 などの仕事。WAV は解き手が要らない）。
        /// @param name     音のパス（Game が書いたパス）
        /// @param isInline 働き手が無く、Submit を呼んだスレッドの上で行ったか
        [[nodiscard]] std::string FormatSoundDecoderUnavailable(const std::filesystem::path& name, bool isInline) {
            return isInline ? std::format("failed: the sound cannot be preloaded because the asset loader thread is not running ({}).", PathToUtf8(name))
                            : std::format("failed: the sound cannot be preloaded because the asset loader thread cannot use Media Foundation ({}).", PathToUtf8(name));
        }
    } // namespace

    AssetLoadWorker::AssetLoadWorker() = default;

    AssetLoadWorker::~AssetLoadWorker() { Finalize(); }

    bool AssetLoadWorker::Initialize(std::filesystem::path assetRoot, TextureCache* textureCache) {
        if (IsInitialized()) {
            return true;
        }
        m_assetRoot = std::move(assetRoot);
        m_textureCache = textureCache;
        WorkerThreadHooks hooks;
        hooks.m_onStart = [this]([[maybe_unused]] std::uint32_t index) { OnThreadStart(); };
        hooks.m_onStop = [this]([[maybe_unused]] std::uint32_t index) { OnThreadStop(); };
        // 働き手は CPU の数によらず 1 本（読み込みはファイルの読みと解きで、主のフレームを止めないことが目的。2 本にすると、WIC の工場と COM と Media Foundation の解き手も 2 つずつ要る）
        return m_threads.Initialize(1, L"FW12 AssetLoader", std::move(hooks));
    }

    void AssetLoadWorker::Finalize() {
        // 残っている仕事は、取り消しの印を見てすぐ戻る（印を立てるのは呼ぶ側）。終わりの口が働き手のスレッドで Media Foundation の解き手と ImageLoader と COM を手放す
        m_threads.Finalize();
        const std::lock_guard<std::mutex> lock(m_resultMutex);
        m_results.clear();
    }

    void AssetLoadWorker::Submit(AssetLoadJob job) {
        if (!IsInitialized()) {
            // 働き手が無い（Initialize の前か Finalize の後）。その場で行う（「読み込みを遅くする」の待ちはしない。ImageLoader と Media Foundation の解き手が無いので、
            // テクスチャと glTF の Model の埋め込みの画像と MP3 などの音は Error で失敗する）
            Execute(job, true);
            return;
        }
        m_threads.Run([this, job = std::move(job)] {
#if ENGINE_DEBUG_TOOLS
            WaitDebugDelay(job);
#endif
            Execute(job, false);
        });
    }

    std::vector<AssetLoadResult> AssetLoadWorker::TakeResults() {
        const std::lock_guard<std::mutex> lock(m_resultMutex);
        return std::exchange(m_results, {});
    }

    void AssetLoadWorker::OnThreadStart() {
        // WIC の工場は、そのスレッドで初期化した COM の上で作る（働き手は主の STA と別。MTA で初期化し、主の窓の仕組みに触れない）
        if (!m_comApartment.Initialize(ComApartmentKind::MultiThreaded)) {
            return; // Error は ComApartment が出す。テクスチャの仕事と、glTF の Model の仕事の埋め込みの画像と、MP3 などの音の仕事は、それぞれ Error で失敗する
        }
        m_imageLoader = std::make_unique<ImageLoader>();
        m_isImageLoaderReady = m_imageLoader->Initialize();
        // Media Foundation の解き手も、働き手が自分の物を持つ（主のスレッドの AssetManager の物を使わない。FW12-THR-001）。WIC を使えたかによらず作る。
        // 始められなくても、ここでは Error を出さない（Media Foundation の無い PC。MP3 などの仕事が、理由と案内の付いた Error で失敗する。WAV は読める）
        m_soundDecoder = std::make_unique<MediaFoundationDecoder>();
        (void)m_soundDecoder->Initialize();
    }

    void AssetLoadWorker::OnThreadStop() {
        // Media Foundation を終え、COM のオブジェクト（WIC の工場）を手放してから COM を終える（始めの口の逆の順）
        if (m_soundDecoder != nullptr) {
            m_soundDecoder->Finalize();
            m_soundDecoder.reset();
        }
        if (m_imageLoader != nullptr) {
            m_imageLoader->Finalize();
            m_imageLoader.reset();
        }
        m_isImageLoaderReady = false;
        m_comApartment.Finalize();
    }

#if ENGINE_DEBUG_TOOLS
    void AssetLoadWorker::WaitDebugDelay(const AssetLoadJob& job) const {
        // Debug の「読み込みを遅くする」: 仕事の前に、取り消しの印を見ながら小刻みに待つ（手元の資産は小さいので、読み込みの画面を見るため）
        const std::uint32_t delay = m_debugDelayMilliseconds.load(std::memory_order_relaxed);
        for (std::uint32_t waited = 0; waited < delay && !IsCancelled(job); waited += kDelaySliceMilliseconds) {
            std::this_thread::sleep_for(std::chrono::milliseconds(std::min(kDelaySliceMilliseconds, delay - waited)));
        }
    }
#endif

    void AssetLoadWorker::Execute(const AssetLoadJob& job, bool isInline) {
        AssetLoadResult result;
        result.m_id = job.m_id;
        result.m_kind = job.m_kind;
        if (IsCancelled(job)) {
            result.m_isCancelled = true;
        }
        else {
            const auto start = std::chrono::steady_clock::now();
            const AssetFileRequest& request = job.m_request;
            bool isCancelledMidway = false; // glTF の埋め込みの画像か輪郭線の太さの絵の区切りか、音の解きの途中で、取り消しの印が立った
            // ファイルが無い・読めないときの文は、働き手が出す（主は重ねて出さない。発生元はこの関数になる）
            switch (job.m_kind) {
            case AssetLoadKind::Texture:
                if (!m_isImageLoaderReady) {
                    // その場で行う道（働き手が無い）か、働き手のスレッドが WIC を使えない（始めの口で COM か WIC の工場を作れなかった）
                    result.m_texture.m_error = FormatImageLoaderUnavailable(request.m_writtenPath, isInline);
                }
                else {
                    result.m_texture = DecodeTextureFile(*m_imageLoader, request, job.m_textureColorSpace, m_textureCache);
                }
                if (!result.m_texture.m_error.empty()) {
                    ENGINE_LOG_ERROR(result.m_texture.m_error);
                }
                break;
            case AssetLoadKind::Mesh:
            case AssetLoadKind::Model:
                result.m_mesh = DecodeMeshFile(request, job.m_kind == AssetLoadKind::Model ? "model" : "mesh", job.m_shouldBuildMeshlets);
                // MToon の輪郭線の太さの絵を、頂点の倍率へ焼く（Mesh のキャッシュは Mesh と Model の頼みで同じ物なので、どちらでも焼く。9m4）
                isCancelledMidway = !BakeMToonOutlineWidthTextures(m_isImageLoaderReady ? m_imageLoader.get() : nullptr, request, result.m_mesh, job.m_cancelFlag.get());
                if (!result.m_mesh.m_error.empty()) {
                    ENGINE_LOG_ERROR(result.m_mesh.m_error);
                }
                if (!isCancelledMidway && job.m_kind == AssetLoadKind::Model && result.m_mesh.m_data.has_value()) {
                    const GltfMaterialTable* gltfMaterials = result.m_mesh.m_gltfMaterials.get();
                    // OBJ は .mtl も読む（LoadModel が主のスレッドで読んでいた物。Mesh のキャッシュの項目が覚え、後の LoadModel は読まない）
                    if (result.m_mesh.m_pmxMaterials == nullptr && gltfMaterials == nullptr) {
                        result.m_materialLibraries = ReadMaterialLibraries(m_assetRoot, request.m_writtenPath, result.m_mesh.m_materialLibraries);
                    }
                    // glTF は、材質が使う埋め込みの画像も、この仕事で解く（値で返し、主が「モデルのパス#images/番号」の名前でテクスチャのキャッシュに入れる。8f）。
                    // 使い方（色の空間）ごとに解く（同じ画像を色とデータの両方で使う材質があれば 2 回。読めなかった画像は、もう 1 つの使い方では解き直さない。9e1b）
                    if (gltfMaterials != nullptr) {
                        const std::vector<GltfImageUse> uses = CollectGltfImageUses(*gltfMaterials);
                        std::vector<std::uint32_t> failedImages;
                        result.m_embeddedImages.reserve(uses.size());
                        for (const GltfImageUse& use : uses) {
                            // 画像ごとに取り消しの印を見る（大きな画像を何枚も埋め込んだ .glb で、Finalize と後ろの仕事を長く待たせない。8f のレビューの直し）
                            if (IsCancelled(job)) {
                                isCancelledMidway = true;
                                break;
                            }
                            if (std::ranges::find(failedImages, use.m_image) != failedImages.end()) {
                                continue;
                            }
                            const GltfImageData& image = gltfMaterials->m_images[use.m_image];
                            DecodedEmbeddedImage& decoded = result.m_embeddedImages.emplace_back();
                            decoded.m_imageIndex = image.m_imageIndex;
                            const std::filesystem::path name = ToSlashSeparated(MakeEmbeddedImagePath(request.m_writtenPath, image.m_imageIndex));
                            if (!m_isImageLoaderReady) {
                                ENGINE_LOG_ERROR(FormatImageLoaderUnavailable(name, isInline));
                                failedImages.push_back(use.m_image);
                                continue;
                            }
                            decoded.m_data = TryDecodeEmbeddedImage(*m_imageLoader, image, name, use.m_colorSpace, m_textureCache);
                            if (!decoded.m_data.has_value()) {
                                failedImages.push_back(use.m_image);
                            }
                        }
                    }
                    if (!isCancelledMidway) {
                        result.m_modelTextures = CollectModelTexturePaths(m_assetRoot, result.m_mesh.m_data->m_source.m_subMeshes, result.m_mesh.m_pmxMaterials.get(),
                            result.m_materialLibraries ? &*result.m_materialLibraries : nullptr, gltfMaterials);
                        if (gltfMaterials != nullptr) {
                            result.m_modelDataTextures = CollectGltfDataTexturePaths(*gltfMaterials);
                        }
                    }
                }
                break;
            case AssetLoadKind::Motion:
                result.m_motion = DecodeMotionFile(request);
                if (!result.m_motion.m_error.empty()) {
                    ENGINE_LOG_ERROR(result.m_motion.m_error);
                }
                break;
            case AssetLoadKind::Sound:
                if (m_soundDecoder == nullptr && IsMediaFoundationSoundExtension(request.m_key)) {
                    // その場で行う道（働き手が無い）か、働き手のスレッドが始めの口で COM を始められなかった（解き手を作っていない）。WAV は解き手が要らないので読める
                    result.m_sound.m_error = FormatSoundDecoderUnavailable(request.m_writtenPath, isInline);
                }
                else {
                    // 長い音（MP3 など）は、解いている途中でも取り消しの印を見る（解き手は、Error を出さずに音の無い結果を返す）。印は立ったら下りないので、
                    // 解きの後に読めば、取り消された解きを見分けられる（音も Error も無い結果を、失敗として主に返さない）
                    result.m_sound = DecodeSoundFile(request, m_soundDecoder.get(), job.m_cancelFlag.get());
                    isCancelledMidway = IsCancelled(job);
                }
                if (!result.m_sound.m_error.empty()) {
                    ENGINE_LOG_ERROR(result.m_sound.m_error);
                }
                break;
            }
            if (isCancelledMidway) {
                // 途中で取り消した結果は、始める前に取り消した物と同じ空の形にする（主の ApplyLoadResult が捨てる。待ち手のいない仕事にだけ印が立つ）
                AssetLoadResult cancelled;
                cancelled.m_id = job.m_id;
                cancelled.m_kind = job.m_kind;
                cancelled.m_isCancelled = true;
                result = std::move(cancelled);
            }
            else {
                result.m_fileBytes = GetFileBytes(request.m_fullPath);
                result.m_cpuMilliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            }
        }
        const std::lock_guard<std::mutex> lock(m_resultMutex);
        m_results.push_back(std::move(result));
    }
} // namespace Engine
