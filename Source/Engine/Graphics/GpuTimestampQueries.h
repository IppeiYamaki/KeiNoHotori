#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include <d3d12.h>
#include <wrl/client.h>

namespace Engine {
    /// @brief GPU の時間の区切り 1 つの結果（始まりから終わりまでの ms。ティックは、そのキューの ID3D12CommandQueue::GetTimestampFrequency で秒にしてある）。
    struct GpuTimingResult {
        const wchar_t* m_name = nullptr; ///< 区切りの名前（Begin に渡した 0 終端のリテラル。借用）
        double m_milliseconds = 0.0;     ///< 区切りの GPU の時間（ms）
    };

    /// @brief GPU のタイムスタンプのクエリを、フレームの組ごとの区画に記録し、読み戻しのヒープのバッファへ写して、GPU がそのフレームを終えた後に読む部品
    ///        （GraphicsDevice が持つ。描画の時間を測る道具。7d）。
    /// @note  D3D11 の D3D11_QUERY_TIMESTAMP（GetData で待つか、S_FALSE なら後にする）が、D3D12 では「EndQuery で記録 → ResolveQueryData で読み戻しの
    ///        バッファへ写す → そのフレームのフェンス → Map」の 3 段になる（裏のバッファの読み戻しと同じ形。FW12-GPU-006）。区画は組（GraphicsDevice::kFrameCount）
    ///        ごとで、同じ番号の組を次に使う BeginFrame がフェンスを待った後に読むので、GPU がまだ書いている区画を読まない（アップロードのリングの区画と同じ約束）。
    ///        1 つの区切りは、始まりと終わりの 2 つのクエリ（タイムスタンプのクエリには BeginQuery が無く、EndQuery を 2 回積む）。区画に入らない区切りは
    ///        記録しない（Begin が nullopt を返し、Warn を 1 回出す）。名前は Begin に渡したリテラルをそのまま持つ（GPU のマーカーの名前と同じ決まり）。
    ///        Begin と End は、記録の束を並べて記録するスレッド（7d の ③）から同時に呼べる（区切りの番号を atomic で進める。同じキューの別のリストに積んでよい。
    ///        1 つの区切りの始まりと終わりは同じリストに積む。Resolve は、全部の束がそろった後に主が最後のリストに積む）。NewFrame と ReadResults は主だけ。
    ///        Release にも置く（FW12-DBG-001 の「囲まない物」。Release の絵の時間を測るため）。
    class GpuTimestampQueries final {
    public:
        /// @brief 1 つの組（フレーム）に記録できる区切りの数の上限（フレーム全体、消去、定数、レイの影の場面、パスの数だけ、撮る。今は 20 ほど）。
        static constexpr std::uint32_t kMaxSectionsPerFrame = 64;

        GpuTimestampQueries() = default;
        ~GpuTimestampQueries(); ///< Finalize を呼ぶ（CPP-OWN-004）
        GpuTimestampQueries(const GpuTimestampQueries&) = delete;
        GpuTimestampQueries& operator=(const GpuTimestampQueries&) = delete;

        /// @brief クエリのヒープ（区切り × 2 × 組）と読み戻しのバッファを作り、キューのタイムスタンプの 1 秒のティック数を覚える。作成済みなら何もせず true。
        /// @param device     デバイス（借用。保持しない）
        /// @param queue      記録するリストを出すキュー（借用。保持しない。GetTimestampFrequency を読む。直接と計算のキューで値が違うので、キューごとに 1 つ持つ）
        /// @param frameCount 組の数（GraphicsDevice::kFrameCount。0 は Error）
        /// @param name       資源の名前（SetName）
        /// @return 成功したら true（失敗したら Error を出して false）
        [[nodiscard]] bool Initialize(ID3D12Device* device, ID3D12CommandQueue* queue, std::uint32_t frameCount, const wchar_t* name);

        /// @brief 手放す。何度呼んでもよい。GPU がまだ使っていないこと（GraphicsDevice::WaitForGpu の後）は、呼ぶ側が保証する。
        void Finalize();

        /// @brief Release せずに捨てる（落ちたデバイスの片付け。GraphicsDevice::AbandonResources が呼ぶ）。
        void Abandon();

        /// @brief フレームの始めに、その番号の組の区画を使い始める（区切りの数を 0 に戻す）。GPU がその組の前のフレームを終えた後（フェンスの待ちの後）、
        ///        その組の結果を ReadResults で読んだ後に呼ぶ（読んでいない結果は捨てる）。対の End は無い（フレームの先頭で状態を切り替えるだけ。CPP-VOC-012 の NewFrame）。
        void NewFrame(std::uint32_t frameIndex);

        /// @brief 区切りの始まりのタイムスタンプを記録する（End と対。どのスレッドからでもよい）。
        /// @param commandList 積むコマンドリスト（借用。このフレームのどのリストでもよい）
        /// @param name        区切りの名前（0 終端のリテラル。借用。この部品より長く生きること）
        /// @return 区切りの番号（End に渡す）。区画がいっぱいなら nullopt（Warn を 1 回）
        [[nodiscard]] std::optional<std::uint32_t> Begin(ID3D12GraphicsCommandList* commandList, const wchar_t* name);

        /// @brief 区切りの終わりのタイムスタンプを記録する（Begin と対）。
        /// @param commandList Begin と同じコマンドリスト（借用）
        /// @param section     Begin が返した番号
        void End(ID3D12GraphicsCommandList* commandList, std::uint32_t section);

        /// @brief このフレームに記録した区切りの分を、読み戻しのバッファの今の組の区画へ写す命令を積む（全部の束の記録がそろった後、最後に出すリストを閉じる前に 1 回。
        ///        GraphicsDevice::EndFrame）。
        void Resolve(ID3D12GraphicsCommandList* commandList);

        /// @brief 組 frameIndex の区画の結果を読む（その組のフレームの GPU の仕事が終わった後（フェンスの待ちの後）に呼ぶ。読み戻しのバッファを Map して写す）。
        /// @param frameIndex 読む組の番号
        /// @param outResults 結果の置き場所（区切りの順に足す。前の中身は消さない（直接と計算の 2 つの分を 1 つにまとめるため）。毎フレームの確保を減らすため、呼ぶ側が持ち続ける）
        /// @note  Resolve していない組（まだ 1 回も使っていない、フレームを開けなかった）は何も足さない。読んだ結果は消える（次の NewFrame まで持たない）。
        ///        終わりが始まりより前の区切り（読めなかった、GPU が止まった）は足さない。
        void ReadResults(std::uint32_t frameIndex, std::vector<GpuTimingResult>& outResults);

        /// @brief Initialize に成功したか。
        [[nodiscard]] bool IsInitialized() const { return m_queryHeap != nullptr; }

    private:
        /// @brief 1 つの組の区画（区切りごとの名前と、記録した区切りの数と、写したか）。
        struct FrameRegion {
            std::array<const wchar_t*, kMaxSectionsPerFrame> m_names{}; ///< 区切りごとの名前（Begin の順）
            std::atomic<std::uint32_t> m_sectionCount = 0;              ///< 記録した区切りの数（Begin の数。複数のスレッドが進める。上限を超えた分は記録しない）
            bool m_isResolved = false;                                  ///< Resolve で読み戻しのバッファへ写したか（ReadResults が読んで消す）
        };

        /// @brief 組 frameIndex の区画の最初のクエリの番号（区切り s の始まりは + s × 2、終わりは + s × 2 + 1）。
        [[nodiscard]] static constexpr std::uint32_t GetFirstQueryIndex(std::uint32_t frameIndex) { return frameIndex * kMaxSectionsPerFrame * 2; }

        /// @brief 組の区画に記録した区切りの数（上限で切った値）。
        [[nodiscard]] static std::uint32_t GetSectionCount(const FrameRegion& region);

        Microsoft::WRL::ComPtr<ID3D12QueryHeap> m_queryHeap;     ///< TIMESTAMP のクエリ（kMaxSectionsPerFrame × 2 × 組）
        Microsoft::WRL::ComPtr<ID3D12Resource> m_readbackBuffer; ///< 読み戻しのヒープのバッファ（クエリと同じ並びの UINT64。COPY_DEST のまま）
        std::vector<std::unique_ptr<FrameRegion>> m_regions;     ///< 組ごとの区画（atomic を持つので、動かさない）
        std::uint64_t m_ticksPerSecond = 0;                      ///< キューのタイムスタンプの 1 秒のティック数（Initialize で読む）
        std::uint32_t m_frameIndex = 0;                          ///< 今の組（NewFrame で決まる）
        std::atomic<bool> m_hasWarnedFull = false;               ///< 区画がいっぱいの Warn を出したか（1 回だけ）
    };
} // namespace Engine
