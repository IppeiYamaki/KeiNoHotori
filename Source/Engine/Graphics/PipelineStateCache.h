#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <d3d12.h>
#include <wrl/client.h>

#include "Engine/Graphics/PipelineCacheFile.h"

namespace Engine {
#if ENGINE_DEBUG_TOOLS
    class GraphicsDevice;
#endif
    class ComputeShader;
    class Shader;

    // 種類の名前の決まり（ラスタライザー、深度、ブレンドの全部の列挙。FW11 の StateCache と同じ）:
    // - 同じ列挙の最初の値（基準: CullBack、ReadWrite、Opaque。D3D12 の既定のことではない）から 1 つの性質だけが違う物は、
    //   性質の名前にする（CullNone、CullFront、ReadOnly、Disabled、AlphaBlend、Additive）。
    // - いくつもの違いを 1 つの用途のために組んだ物は、用途の名前にする（ShadowDepth）。
    // 性質は、裏を消すか（CullMode）、深度を書くか、深度を使うか（DepthEnable）、混ぜ方のような 1 つの設定の意味で数え、desc の欄の数では数えない
    // （Disabled の DepthWriteMask の ZERO は、DepthEnable が FALSE なら読まれない値を明らかにしただけで、2 つ目の性質ではない）。
    // D3D12 では、これらは PSO の記述の一部で、オブジェクトは無い（サンプラーは RootSignature の static sampler）。

    /// @brief ラスタライザーの状態の種類（どれも塗りつぶし、時計回りが表。ShadowDepth のほかは深度のクリップあり）。
    enum class RasterizerStateType : std::uint8_t {
        CullBack,    ///< 裏を消す（D3D12 の既定と同じ値）
        CullNone,    ///< 裏も描く（両面）
        CullFront,   ///< 表を消す（OutlinePass が、法線の向きに押し出した殻の裏の面だけを描く）
        ShadowDepth, ///< 影の絵（ShadowPass）。裏も描き（片面の板も影を落とす）、深度のクリップなし（光の手前の物を、範囲の手前に潰して残す）、
                     ///< 傾きに比べた深度のずらし（SlopeScaledDepthBias）あり
        Count,
    };

    /// @brief 深度の状態の種類（Disabled のほかは LESS_EQUAL で比べる。同じ位置に重ねた材質は、後に描いた方が勝つ）。
    enum class DepthStencilStateType : std::uint8_t {
        ReadWrite, ///< 比べて書く（不透明のパス、OutlinePass、ShadowPass）
        ReadOnly,  ///< 比べるだけで書かない（透明のパス、粒（ParticlePass）、SkyPass と PostEffectPass の全画面の三角形、SpritePass の画面の 2D の四角）
        Disabled,  ///< 比べも書きもしない（深度のテストを切る。深度の的は置いたまま無視する。デバッグの線（DebugLinePass）が、いつも手前に描くのに使う）
        Count,
    };

    /// @brief ブレンドの状態の種類。
    enum class BlendStateType : std::uint8_t {
        Opaque,     ///< 混ぜない（D3D12 の既定と同じ値。FW11 では nullptr を置いていた物）
        AlphaBlend, ///< RenderTarget[0] だけ。色は SRC_ALPHA / INV_SRC_ALPHA / ADD、アルファは ONE / INV_SRC_ALPHA / ADD（乗算済みでないアルファ）。
                    ///< RenderTargetWriteMask は ALL（ゼロのままだと、何も書かれない）
        Additive,   ///< 加算（ParticlePass の加算の粒と、PostEffectPass のブルームの拡大）。色は SRC_ALPHA / ONE / ADD（色 × A を足す）、
                    ///< アルファは ZERO / ONE / ADD（描く先の A を変えない）
        PremultipliedAlpha, ///< 乗算済みのアルファ（体積の火の煙。色は ONE / INV_SRC_ALPHA / ADD（出した色 + 描く先 ×（1 − A））、アルファは ZERO / ONE / ADD（描く先の A を変えない））
        Multiply,   ///< 掛け算（AmbientOcclusionPass が、ぼかした遮蔽（AO）を場面の色に掛ける。7c-2）。色は ZERO / SRC_COLOR / ADD（描く先 × 出した色）、
                    ///< アルファは ZERO / ONE / ADD（描く先の A を変えない）
        DualSourceTransmittance, ///< 2 つの出力で混ぜる（AtmospherePass が霞を掛ける。9e2w の a⑤）。色は ONE / SRC1_COLOR / ADD（出力 0 + 描く先 × 出力 1。出力 1 は透過（RGB））、
                                 ///< アルファは ZERO / ONE / ADD（描く先の A を変えない）。PS は SV_Target0 と SV_Target1 を出し、描く先は 1 枚
        Count,
    };

    /// @brief PSO の鍵（この組ごとに 1 つの ID3D12PipelineState を作る）。
    /// @note  ルートシグネチャは Engine で 1 本なので鍵に入らない。的の形式（RTV と DSV）が鍵に入るのが D3D11 との違い（的の形式が変わると PSO も変わる）。
    ///        m_shaderVersion は Shader::GetVersion（読み直しで進む。古い PSO と区別する）。
    ///        ブレンドの記述のうち、アルファ・トゥ・カバレッジだけは、種類（BlendStateType）でなく別の欄（m_isAlphaToCoverage）で持つ（混ぜ方と別の性質で、
    ///        多重サンプルの的の切り抜きの Material にだけ立てる。9aa）。
    ///        欄を足すときは、既定の比べ（operator==）に入るので、ハッシュ（PipelineStateKeyHash）と Create と PSO の名前を同じコミットで直す（比べから外すと、
    ///        先に作った方の PSO を両方が使い、文も出ずに絵が変わる。m_isSkinned を外すと、スキンの人形が休みの姿勢で描かれる。pipeline-state の guide の「壊して確かめる」）。
    struct PipelineStateKey {
        const Shader* m_shader = nullptr;
        std::uint32_t m_shaderVersion = 0;
        bool m_isSkinned = false; ///< スキンの版（Shader::LoadSkinnedVariant）の頂点シェーダーと入力レイアウトで作る（ピクセルシェーダーは同じ。版の無い Shader では作れない）
        RasterizerStateType m_rasterizer = RasterizerStateType::CullBack;
        DepthStencilStateType m_depthStencil = DepthStencilStateType::ReadWrite;
        BlendStateType m_blend = BlendStateType::Opaque;
        D3D12_PRIMITIVE_TOPOLOGY_TYPE m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        DXGI_FORMAT m_renderTargetFormat = DXGI_FORMAT_UNKNOWN; ///< 描く先の色の形式（UNKNOWN なら色を書かない。ShadowPass）
        DXGI_FORMAT m_depthFormat = DXGI_FORMAT_UNKNOWN;        ///< 描く先の深度の形式（UNKNOWN なら深度を使わない）
        std::uint32_t m_sampleCount = 1;                        ///< 描く先の 1 画素のサンプルの数（PSO の SampleDesc.Count。RenderContext::GetTargetSampleCount から取る。描く先と違うと、
                                                                ///< デバッグレイヤーが Draw ごとに誤りを出して描かない。9aa）
        bool m_isAlphaToCoverage = false;                       ///< true なら PSO のブレンドの AlphaToCoverageEnable を立てる（ピクセルシェーダーが出した A を、画素のサンプルのうち覆う数に
                                                                ///< する。多重サンプルの的に描く、不透明の切り抜きの Material。RenderItemDrawer が立てる。1 サンプルの的では立てない。9aa）
        bool m_isPixelShaderOmitted = false;                    ///< true なら PSO の PS を空にする（深度だけを描く。ShadowPass の切り抜きでない物。D3D11 の PSSetShader(nullptr) の代わり）
        bool m_isRayTracedShadow = false;                       ///< レイの影の版（Shader::LoadRayTracedShadowVariant）のピクセルシェーダーで作る（7c。版の無い Shader では作れない。
                                                                ///< RayQuery を含むので、DXR の段 1.1 以上の GPU でだけ立てる）
        bool m_isMeshShader = false;                            ///< メッシュシェーダーの版（Shader::LoadMeshShaderVariant。m_isSkinned ならスキンのメッシュシェーダーの版）で作る（7b。
                                                                ///< 頂点シェーダーと入力レイアウトと m_topology は使わず、PSO はパイプラインの状態のストリーム（ID3D12Device2::CreatePipelineState）で
                                                                ///< 作る。版の無い Shader では作れない。メッシュシェーダーの段 1 以上の GPU でだけ立てる）

        [[nodiscard]] bool operator==(const PipelineStateKey&) const = default;
    };

    /// @brief PipelineStateKey のハッシュ（unordered_map 用）。
    struct PipelineStateKeyHash {
        [[nodiscard]] std::size_t operator()(const PipelineStateKey& key) const noexcept;
    };

    /// @brief 計算の PSO の鍵（ComputeShader の番地と版。ルートシグネチャは標準の計算の物 1 本なので入れない。9e4）。
    struct ComputePipelineKey {
        const ComputeShader* m_shader = nullptr;
        std::uint32_t m_shaderVersion = 0;

        [[nodiscard]] bool operator==(const ComputePipelineKey&) const = default;
    };

    /// @brief ComputePipelineKey のハッシュ（unordered_map 用）。
    struct ComputePipelineKeyHash {
        [[nodiscard]] std::size_t operator()(const ComputePipelineKey& key) const noexcept;
    };

    /// @brief PSO のディスクのキャッシュの数（PipelineStateCache::GetDiskCacheStats。終了時の 1 行と、回帰テストの run.json に出す。12）。
    struct PipelineDiskCacheStats {
        bool m_isEnabled = false;          ///< ディスクのキャッシュ（ID3D12PipelineLibrary）を使っているか
        std::uint32_t m_loadedCount = 0;   ///< キャッシュから読んだ PSO の数
        std::uint32_t m_compiledCount = 0; ///< キャッシュに無く、ドライバーに作らせた PSO の数
        double m_createMilliseconds = 0.0; ///< PSO を作る（読む）のにかかった時間の合計（ms）
    };

    /// @brief 鍵（Shader と描画の状態の種類と的の形式の組）ごとに PSO を作って持つ表（RenderSystem が持ち、パスが借りる）。
    /// @note  FW11 の StateCache（状態ごとのオブジェクト）の役目を引き継ぐ。PSO は最初に要るときに作る（FindOrCreate）ので、最初の Draw が少し遅い。
    ///        メッシュシェーダーの鍵（m_isMeshShader。7b）は、CreateGraphicsPipelineState では作れない（記述に MS の欄が無い）ので、パイプラインの状態のストリームを
    ///        ID3D12Device2::CreatePipelineState に渡して作る（ID3D12Device2 は Initialize で取る。取れなければ、その鍵だけ作れない）。
    ///        作れなかった鍵は nullptr を覚え、2 回目からは Error を出さずに nullptr を返す。シェーダーの読み直し（Shader の中身の差し替え。版が進む）の後は、
    ///        Invalidate（ENGINE_DEBUG_TOOLS のときだけ。読み直しは Debug の道具なので、FW11 の Shader::Swap と同じく囲む）でその Shader の PSO を表から外して
    ///        遅延解放の列へ渡し、次の FindOrCreate が新しい版で作り直す。
    ///        FindOrCreate は、記録の束を並べて記録するスレッド（7d の ③）と、裏の事前生成（12）から同時に呼べる（表の読み書きを鍵（mutex）で守る。作る間は鍵を
    ///        持たないので、同じ鍵を 2 つのスレッドが同時に作ることがあり、そのときは先に表に入れた方を使う）。Invalidate は主だけ（遅延解放の列は主だけが触る）。
    ///        ディスクのキャッシュ（12。OpenDiskCache の後）: 作る前に、記述（バイトコード、入力レイアウト、状態、形式、サンプルの数）のハッシュの名前で、前の回の
    ///        ライブラリから読む。無ければ作る。どちらの物も、この回のライブラリに入れ、SaveDiskCache で書く（使わなくなった PSO は次のファイルに残らない）。
    ///        シェーダーを読み直すとバイトコードが変わり名前も変わるので、読み直した物は前の PSO を使わない。
    class PipelineStateCache final {
    public:
        PipelineStateCache() = default;
        ~PipelineStateCache(); ///< Finalize を呼ぶ（CPP-OWN-004）
        PipelineStateCache(const PipelineStateCache&) = delete;
        PipelineStateCache& operator=(const PipelineStateCache&) = delete;

        /// @brief 借用を覚える。初期化済みなら何もせず true。
        /// @param device        デバイス（借用）
        /// @param rootSignature        全部の描画の PSO が使うルートシグネチャ（借用。この表より後に手放す）
        /// @param computeRootSignature 計算の PSO が使う、標準の計算のルートシグネチャ（借用。この表より後に手放す。nullptr なら計算の PSO は作れない。9e4）
        /// @return 成功したら true
        [[nodiscard]] bool Initialize(ID3D12Device* device, ID3D12RootSignature* rootSignature, ID3D12RootSignature* computeRootSignature = nullptr);

        /// @brief 全部の PSO を手放し、借用を外す。何度呼んでもよい。
        void Finalize();

        /// @brief Release せずに全部捨てる（落ちたデバイスの片付け。RenderSystem::Finalize が IsDeviceLost のときに呼ぶ。GraphicsDevice::AbandonResources と同じ方針）。
        void Abandon();

        /// @brief 鍵の PSO を返す（無ければ作る）。借用（保持し続けない）。作れないときは nullptr なので、Get でなく Find（CPP-VOC-015）。
        /// @return 作れなければ Error を出して nullptr（同じ鍵で 2 回目からは Error を出さない）
        [[nodiscard]] ID3D12PipelineState* FindOrCreate(const PipelineStateKey& key);

        /// @brief shader の今の版の計算の PSO を返す（無ければ標準の計算のルートシグネチャで作る。9e4）。借用。決まりは FindOrCreate と同じ（どのスレッドからでもよい）。
        /// @return 読み込んでいない shader か、作れなければ Error を出して nullptr（同じ鍵で 2 回目からは Error を出さない）
        [[nodiscard]] ID3D12PipelineState* FindOrCreateCompute(const ComputeShader& shader);

#if ENGINE_DEBUG_TOOLS
        /// @brief shader の PSO を全部、表から外して GPU が使い終わってから手放す（GraphicsDevice::ReleaseLater。遅延解放）。ENGINE_DEBUG_TOOLS のときだけある。
        /// @param shader 中身を差し替えた Shader（RenderSystem::ReloadShaders が、Shader::LoadFromBytecode で差し替えた後に呼ぶ。Engine の標準の物と Game の物（8h））
        /// @param device 手放す先（ReleaseLater。今のフレームの命令がまだ古い PSO で描いているかもしれないので、即座には Release しない）
        /// @return 外した鍵の数（作れなかった鍵も数える）
        /// @note  鍵には Shader の版が入るので、外し忘れても古い PSO が使われることは無い（表に残り続けるだけ。D3D11 の「Shader の中身を入れ替えれば次の Bind から
        ///        効く」が、D3D12 では「PSO ごと作り直す」になる。upload-ring の guide の「PSO の作り直しと遅延解放」）。ただし、これは Shader が表より長く生きる前提
        ///        （標準の物は RenderSystem が、Game の物（AssetManager::LoadShader。8h）は AssetManager が Finalize まで持つ）。表に鍵が残っている Shader を手放すと、
        ///        同じ番地に作られた別の Shader が、版の数が同じなら古い PSO を引く（鍵は Shader の番地と版）。
        std::size_t Invalidate(const Shader& shader, GraphicsDevice& device);

        /// @brief shader の計算の PSO を表から外して遅延解放の列へ渡す（計算シェーダーの読み直しの後。決まりは Shader の Invalidate と同じ。9e4）。
        /// @return 外した鍵の数（作れなかった鍵も数える）
        std::size_t Invalidate(const ComputeShader& shader, GraphicsDevice& device);
#endif

        /// @brief ディスクのキャッシュを開く（12。Initialize の後、最初の FindOrCreate より前に 1 回）。ファイルが無い・環境が違う・壊れているときは、空のライブラリで始める
        ///        （壊れていれば Warn、ほかは Info）。この GPU か環境がライブラリを使えなければ、Info を出してキャッシュなしのまま（今までの作り方）。
        /// @param path     キャッシュのファイル（利用者のフォルダの PipelineCache.bin）
        /// @param identity このファイルを使ってよい環境（GPU、ドライバー、ルートシグネチャ）
        void OpenDiskCache(const std::filesystem::path& path, const PipelineCacheIdentity& identity);

        /// @brief この回に使った PSO を、ディスクのキャッシュに書く（Finalize の前に、デバイスが生きている間に 1 回。開いていなければ何もしない）。
        /// @return 書いたか（書けなければ Error を出して false）
        bool SaveDiskCache();

        /// @brief ディスクのキャッシュの数。
        [[nodiscard]] PipelineDiskCacheStats GetDiskCacheStats() const {
            const std::lock_guard<std::mutex> lock(m_libraryMutex);
            return m_diskStats;
        }

        /// @brief 作った PSO の数（作れなかった鍵は数えない）。
        [[nodiscard]] std::size_t GetCount() const {
            const std::lock_guard<std::mutex> lock(m_mutex);
            return m_createdCount;
        }

        /// @brief Initialize に成功したか。
        [[nodiscard]] bool IsInitialized() const { return m_device != nullptr; }

    private:
        [[nodiscard]] Microsoft::WRL::ComPtr<ID3D12PipelineState> Create(const PipelineStateKey& key);

        /// @brief 前の回のライブラリから name の PSO を読むか、無ければ create で作り、この回のライブラリに入れる（ディスクのキャッシュが無ければ create だけ）。
        template <typename LoadFunction, typename CreateFunction>
        [[nodiscard]] Microsoft::WRL::ComPtr<ID3D12PipelineState> LoadOrCreate(const std::wstring& name, LoadFunction&& load, CreateFunction&& create);

        /// @brief ディスクのキャッシュを閉じる（ライブラリと塊を手放す。m_libraryMutex を持って呼ぶ）。
        void CloseDiskCache();

        ID3D12Device* m_device = nullptr;                                                                                 ///< 借用
        Microsoft::WRL::ComPtr<ID3D12Device2> m_streamDevice;                                                             ///< m_device の ID3D12Device2（メッシュシェーダーの PSO をストリームで作る口。7b。取れなければ空）
        ID3D12RootSignature* m_rootSignature = nullptr;                                                                   ///< 借用
        ID3D12RootSignature* m_computeRootSignature = nullptr;                                                            ///< 借用（標準の計算のルートシグネチャ。9e4）
        std::unordered_map<PipelineStateKey, Microsoft::WRL::ComPtr<ID3D12PipelineState>, PipelineStateKeyHash> m_states; ///< 作れなかった鍵は nullptr
        std::unordered_map<ComputePipelineKey, Microsoft::WRL::ComPtr<ID3D12PipelineState>, ComputePipelineKeyHash> m_computeStates; ///< 計算の PSO（作れなかった鍵は nullptr。9e4）
        std::size_t m_createdCount = 0;
        mutable std::mutex m_mutex; ///< 表と数の鍵（複数のスレッドの FindOrCreate。7d の ③）
        // ディスクのキャッシュ（12）。下の欄は m_libraryMutex で守る（PSO を作る間は、どちらの鍵も持たない）
        mutable std::mutex m_libraryMutex;
        Microsoft::WRL::ComPtr<ID3D12Device1> m_libraryDevice;             ///< ライブラリを作る口（取れなければキャッシュなし）
        Microsoft::WRL::ComPtr<ID3D12PipelineLibrary> m_previousLibrary;   ///< 前の回のファイルから作ったライブラリ（読むだけ）
        Microsoft::WRL::ComPtr<ID3D12PipelineLibrary1> m_previousLibrary1; ///< 同じ物の ID3D12PipelineLibrary1（メッシュシェーダーの PSO を読む口）
        std::vector<std::byte> m_previousBlob;                             ///< m_previousLibrary の塊（ライブラリが生きている間、持ち続ける決まり）
        Microsoft::WRL::ComPtr<ID3D12PipelineLibrary> m_currentLibrary;    ///< この回に使った PSO を入れるライブラリ（SaveDiskCache が書く）
        std::unordered_set<std::wstring> m_storedNames;                    ///< m_currentLibrary に入れた名前
        std::filesystem::path m_diskCachePath;
        PipelineCacheIdentity m_diskCacheIdentity;
        PipelineDiskCacheStats m_diskStats;
        bool m_hasWarnedStoreFailure = false;
    };
} // namespace Engine
