#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

#include "Engine/Graphics/Resources/AssetDecoding.h"
#include "Engine/Platform/ComApartment.h"
#include "Engine/Platform/WorkerThreads.h"

namespace Engine {
    class ImageLoader;
    class MediaFoundationDecoder;

    /// @brief 裏読みの働き手の 1 件の仕事の種類（8e の ②）。
    enum class AssetLoadKind : std::uint8_t {
        Texture, ///< テクスチャ（DecodeTextureFile）
        Mesh,    ///< 形（DecodeMeshFile。LoadMesh と同じ）
        Model,   ///< 形と、材質が使うテクスチャの一覧（OBJ は .mtl も読み、glTF は埋め込みの画像も解く。Material は作らない。LoadModel と同じ物の CPU の段）
        Motion,  ///< モーション（DecodeMotionFile）
        Sound,   ///< 音（DecodeSoundFile）
    };

    /// @brief 働き手に渡す 1 件の仕事（値だけ。AssetManager が主のスレッドで作る）。
    struct AssetLoadJob final {
        std::uint64_t m_id = 0; ///< AssetManager が振る番号（結果を仕事に結ぶ）
        AssetLoadKind m_kind = AssetLoadKind::Texture;
        AssetFileRequest m_request;                                        ///< 読むファイル（主のスレッドがパスを確かめて作った物）
        bool m_shouldBuildMeshlets = false;                                ///< Mesh と Model: メッシュレットを作るか（主が GraphicsDevice の能力を読んで渡す）
        TextureColorSpace m_textureColorSpace = kDefaultTextureColorSpace; ///< Texture: 色の空間（ミップの平均の仕方。9e1）
        std::shared_ptr<std::atomic<bool>> m_cancelFlag;                   ///< 取り消しの印（立っていれば、始める前に何もせず「取り消した」で返す。glTF の Model は、埋め込みの画像を
                                                                           ///< 解く区切りでも、Media Foundation で解く音は標本を読むたびに見て、途中で同じ形で返す。主が立てる。nullptr は立たない印）
    };

    /// @brief 働き手が返す 1 件の結果（値だけ。主のスレッドの AssetManager::Update が GPU の段にかける）。
    /// @note  種類に合う欄だけを使う。Error（ファイルが無い、形の誤りなど）は、働き手の CPU の段が出してある（主は重ねて出さない）。
    struct AssetLoadResult final {
        std::uint64_t m_id = 0;
        AssetLoadKind m_kind = AssetLoadKind::Texture;
        bool m_isCancelled = false;                                 ///< 始める前か、途中（glTF の画像の区切り、音の解き）で、取り消しの印が立っていた（中身は空）
        DecodedTexture m_texture;                                   ///< Texture
        DecodedMesh m_mesh;                                         ///< Mesh と Model
        std::optional<MaterialLibraryContents> m_materialLibraries; ///< Model の OBJ: .mtl から集めた材質（形を読めたときだけ）
        std::vector<std::filesystem::path> m_modelTextures;         ///< Model: 材質が使う外のファイルのテクスチャ（Assets からの / 区切り。重ならない。LoadModel が LoadTexture に渡すのと同じパス。
                                                                    ///< 既定の色の空間（Color）で読む物）
        std::vector<std::filesystem::path> m_modelDataTextures;     ///< Model の glTF: 材質が使う外のファイルのデータの絵（金属と粗さ、法線マップ、遮蔽。Data で読む。9e1b）
        std::vector<DecodedEmbeddedImage> m_embeddedImages;         ///< Model の glTF: 材質が使う埋め込みの画像を、使い方（色の空間）ごとに解いた物（形を読めたときだけ。
                                                                    ///< CollectGltfImageUses の順。読めなかった画像の、後の使い方は入らない（主は名前と色の空間で引くので、順に頼らない）。
                                                                    ///< 8f。9e1b から、同じ画像を色とデータの両方で解くことがある）
        DecodedMotion m_motion;                                     ///< Motion
        DecodedSound m_sound;                                       ///< Sound
        std::uint64_t m_fileBytes = 0;                              ///< 読んだファイルの大きさ（Model は形のファイルだけ（.gltf の外の .bin と .mtl は入らない）。ファイルがあれば、解けなかった物も入る。
                                                                    ///< ファイルが無いときと取り消したときは 0）
        double m_cpuMilliseconds = 0.0;                             ///< CPU の段にかかった時間（「読み込みを遅くする」の待ちは除く）
    };

    /// @brief 裏読みの働き手（スレッド 1 本。8e の ②）。CPU の段（AssetDecoding.h の Decode*）だけを行い、結果を値で列に返す。
    /// @note  GPU の物、キャッシュ、Material、Scene に触れない（FW12-THR-001）。働き手のスレッドは、始めの口で COM（MTA）と WIC の工場（自分の ImageLoader）と
    ///        Media Foundation の解き手（自分の MediaFoundationDecoder。8g）を作り、終わりの口で手放す（働き手は 1 本なので、この物の中の 1 つずつの入れ物に持つ。
    ///        thread_local は使わない。FW12-ARC-006）。
    ///        Submit と TakeResults と Finalize は主のスレッドから呼ぶ（WorkerThreads の決まり）。取り消しは仕事ごとの印で行い、WorkerThreads の列は変えない
    ///        （印は持ち主（AssetManager）が立てる。Finalize の前に立てると、残りの仕事はすぐ戻る）。
    ///        GPU に頼らないので、Tests12 で試せる（AssetManager が持つ）。
    class AssetLoadWorker final {
    public:
        AssetLoadWorker();
        ~AssetLoadWorker(); ///< Finalize を呼ぶ（CPP-OWN-004）
        AssetLoadWorker(const AssetLoadWorker&) = delete;
        AssetLoadWorker& operator=(const AssetLoadWorker&) = delete;

        /// @brief 働き手のスレッドを 1 本作る（名前は "FW12 AssetLoader 0"）。作成済みなら何もせず true。
        /// @param assetRoot    Game の資産のフォルダ（.mtl と共有トゥーンを探す）
        /// @param textureCache 画像の変換の置き場（Backlog の 18。借用。nullptr なら使わない。働き手が Finalize で止まるまで生きている物。置き場は自分の鍵なしで
        ///                     どのスレッドから使ってもよい作りなので、FW12-THR-001 の「キャッシュ」（AssetManager の表）には当たらない）
        /// @return 作れたら true。WIC と Media Foundation を使えないかは、働き手が始めの口で知り、テクスチャと MP3 などの音の仕事ごとに Error を出す（形と WAV は読める）
        [[nodiscard]] bool Initialize(std::filesystem::path assetRoot, TextureCache* textureCache = nullptr);

        /// @brief 残っている仕事を待ってから（取り消しの印が立った仕事はすぐ戻る。途中の 1 件は終わるまで待つ）、働き手を止めて手放す。届いた結果も捨てる。
        ///        何度呼んでもよい。
        /// @note  急いで止めるときは、呼ぶ前に仕事の取り消しの印を立てる（AssetManager::Finalize）。
        void Finalize();

        /// @brief 仕事を 1 件渡す（主のスレッドから。戻るのを待たない）。Initialize の前と Finalize の後は、その場で行う（WorkerThreads の 0 本と同じ。
        ///        「読み込みを遅くする」の待ちはしない。ImageLoader と Media Foundation の解き手が無いので、テクスチャの仕事と、glTF の Model の仕事の埋め込みの
        ///        画像と、MP3 などの音の仕事は、「働き手が動いていない」の Error で失敗する。形と WAV は読める）。
        /// @param job 仕事（受け取る）
        void Submit(AssetLoadJob job);

        /// @brief 届いた結果を全部受け取る（主のスレッドから。届いた順）。
        [[nodiscard]] std::vector<AssetLoadResult> TakeResults();

#if ENGINE_DEBUG_TOOLS
        /// @brief 1 件ごとに、働き手のスレッドが仕事の前に待つ時間（資産の窓の「読み込みを遅くする」の欄が使う。どのスレッドから呼んでもよい。
        ///        デバッグ機能なので ENGINE_DEBUG_TOOLS の中だけにある。FW12-DBG-001。8e のレビュー C4）。
        /// @param milliseconds 待つ時間（ms。0 なら待たない。取り消しの印を見ながら 10 ms ずつ待つ）
        void SetDebugDelayMilliseconds(std::uint32_t milliseconds) { m_debugDelayMilliseconds.store(milliseconds, std::memory_order_relaxed); }

        /// @brief 1 件ごとに、仕事の前に待つ時間（ms）。
        [[nodiscard]] std::uint32_t GetDebugDelayMilliseconds() const { return m_debugDelayMilliseconds.load(std::memory_order_relaxed); }
#endif

        /// @brief 働き手のスレッドがあるか。
        [[nodiscard]] bool IsInitialized() const { return m_threads.GetThreadCount() > 0; }

    private:
        /// @brief 働き手のスレッドの始めの口（そのスレッドの上で、最初の仕事の前に 1 回）。COM（MTA）と ImageLoader と Media Foundation の解き手を作る。
        void OnThreadStart();

        /// @brief 働き手のスレッドの終わりの口（止まるときに 1 回）。Media Foundation の解き手と ImageLoader と COM を手放す（作った逆の順）。
        void OnThreadStop();

#if ENGINE_DEBUG_TOOLS
        /// @brief 「読み込みを遅くする」の時間だけ、取り消しの印を見ながら小刻みに待つ（働き手のスレッドの上で、Execute の前に）。
        void WaitDebugDelay(const AssetLoadJob& job) const;
#endif

        /// @brief 仕事を 1 件行い、結果を列に入れる（ふつうは働き手のスレッドの上で）。
        /// @param job      仕事
        /// @param isInline 働き手が無く、Submit を呼んだスレッドの上で行うか（テクスチャと glTF の埋め込みの画像と MP3 などの音の Error の文を変える）
        void Execute(const AssetLoadJob& job, bool isInline);

        std::filesystem::path m_assetRoot; ///< スレッドを作る前に決め、働き手は読むだけ
        TextureCache* m_textureCache = nullptr; ///< スレッドを作る前に決める（借用。Backlog の 18）
        // 働き手のスレッドだけが触る物（始めの口で作り、終わりの口で手放す。働き手は 1 本）
        ComApartment m_comApartment;
        std::unique_ptr<ImageLoader> m_imageLoader;
        bool m_isImageLoaderReady = false;
        std::unique_ptr<MediaFoundationDecoder> m_soundDecoder; ///< COM を始められたときだけ作る（始められなかった解き手も持つ。MP3 などの解きが Error を出す）
        // 働き手と主が共有する物
        std::mutex m_resultMutex;               ///< m_results の鍵
        std::vector<AssetLoadResult> m_results; ///< 届いた結果（届いた順）
#if ENGINE_DEBUG_TOOLS
        std::atomic<std::uint32_t> m_debugDelayMilliseconds{ 0 };
#endif
        // スレッドは最後に置く（壊すときに最初に止まる。働き手が触る上のメンバより後に壊れないように。8e のレビュー C17。デストラクタも先に Finalize で止める）
        WorkerThreads m_threads;
    };
} // namespace Engine
