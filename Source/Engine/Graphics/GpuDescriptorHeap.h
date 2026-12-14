#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <thread>
#include <vector>

#include <d3d12.h>
#include <wrl/client.h>

namespace Engine {
    /// @brief シェーダーから見えるディスクリプタヒープの 1 枡（CPU のハンドル、GPU のハンドル、ヒープの中の番号）。GpuDescriptorHeap が貸す。
    struct GpuDescriptor {
        D3D12_CPU_DESCRIPTOR_HANDLE m_cpu{}; ///< 枡の CPU のハンドル（Create*View に渡す。枡に書くときに使う）
        D3D12_GPU_DESCRIPTOR_HANDLE m_gpu{}; ///< 枡の GPU のハンドル（ImGui の ImTextureID に渡す）
        std::uint32_t m_index = 0;           ///< ヒープの中の番号（描く側がテクスチャの番号のルート定数に置き、シェーダーが ResourceDescriptorHeap[番号] で引く）

        /// @brief 貸し出された枡か（CPU の ptr が 0 なら空）。
        [[nodiscard]] bool IsValid() const { return m_cpu.ptr != 0; }
    };

    /// @brief バッファの生の SRV（HLSL の ByteAddressBuffer。R32_TYPELESS の 4 バイトずつ、D3D12_BUFFER_SRV_FLAG_RAW）を、借りた枡に書く。
    /// @param device   デバイス（借用）
    /// @param buffer   読むバッファ（借用。既定のヒープでもアップロードのヒープでもよい）
    /// @param byteSize 読める大きさ（バイト。4 の倍数。バッファの大きさ以下）
    /// @param descriptor 書く枡（GpuDescriptorHeap::TryAllocate で借りた物）
    /// @note  メッシュシェーダーが Bindless で読む Mesh のバッファ（MeshletResources。7b）と、UploadRing（GraphicsDevice。7b）が使う。
    ///        7c-1 のレイの影の MeshRaytracingResources は、同じ形の関数（WriteRawBufferSrv）を自分の .cpp の匿名名前空間に持つ
    ///        （7c-1 のレビューと重ならないように 7b ではそのままにし、こちらの名前を変えて呼び出しがあいまいにならないようにした。1 つにまとめるのは後の候補）。
    void WriteByteAddressBufferSrv(ID3D12Device* device, ID3D12Resource* buffer, std::uint64_t byteSize, const GpuDescriptor& descriptor);

    /// @brief シェーダーから見える（shader-visible）CBV_SRV_UAV のディスクリプタヒープ 1 本と、固定の枡の貸し借り。GraphicsDevice が持つ。
    /// @note  D3D11 では SRV を資源ごとの COM オブジェクトとしてスロットに置いたが、D3D12 では「コマンドリストに置いたヒープ（同じ種類は 1 本だけ）の中の枡」を
    ///        シェーダーが番号で引く（ResourceDescriptorHeap。FW12-GPU-001）。このクラスは、テクスチャの SRV、的の SRV、ImGui の字のように長く持つ物に、枡を 1 つずつ貸す
    ///        （テクスチャ 1 枚 = 枡 1 つ。描く側はテクスチャの番号のルート定数に、その枡の番号を置く）。フレームごとに写し直すリングは持たない（固定の枡で足りる。guide の対比）。
    ///        返す枡は、GPU がまだその枡を読んでいるかもしれないので、フェンスの値を付けて預かり（FreeLater）、その値が完了してから空き列に戻す（CollectFreed。
    ///        DeferredReleaseQueue と同じ考え方）。容量を超えたら Error を出して std::nullopt（ヒープは増やさない）。空きが 2 割を切ったら Warn を 1 回出す。
    ///        貸し借り（TryAllocate、FreeLater、CollectFreed）は、Initialize を呼んだスレッド（主）だけ（アサート。記録の束を並べて記録するワーカーは枡を借りない。
    ///        7d の ③。FW12-GPU-010）。GetHeap と枡の番号を読むのは、どのスレッドでもよい。
    class GpuDescriptorHeap final {
    public:
        GpuDescriptorHeap() = default;
        ~GpuDescriptorHeap();
        GpuDescriptorHeap(const GpuDescriptorHeap&) = delete;
        GpuDescriptorHeap& operator=(const GpuDescriptorHeap&) = delete;

        /// @brief ヒープを作る（CBV_SRV_UAV。シェーダーから見える）。
        /// @param device   デバイス（借用。保持しない）
        /// @param capacity 枡の数（1 以上）
        /// @param name     デバッグ用の名前（SetName に渡す。借用）
        /// @return 成功したら true。初期化済みなら何もせず true
        [[nodiscard]] bool Initialize(ID3D12Device* device, std::uint32_t capacity, const wchar_t* name);

        /// @brief ヒープを手放す。何度呼んでもよい。貸した枡と預かっている枡は全部無効になる（GPU を全部待った後に呼ぶ決まり）。
        void Finalize();

        /// @brief 落ちたデバイスのヒープを、Release せずに捨てる。何度呼んでもよい。
        void Abandon();

        /// @brief 空いている枡を 1 つ貸す。
        /// @return 枡。空きが無ければ std::nullopt（Error を出す）
        [[nodiscard]] std::optional<GpuDescriptor> TryAllocate();

        /// @brief 借りた枡を、fenceValue が完了してから返す（空の枡は無視する）。
        /// @note  ふつうは GraphicsDevice::FreeDescriptorLater を使う（次に積むフェンスの値を付けてくれる）。即座に返す口は無い（GPU が読んでいる枡を
        ///        書き換えると、絵が壊れるか GPU 検証が止める）。
        void FreeLater(const GpuDescriptor& descriptor, std::uint64_t fenceValue);

        /// @brief completedValue 以下の値で預かっている枡を、空き列に戻す（GraphicsDevice::BeginFrame がフェンスを待った後に呼ぶ）。
        /// @return 戻した数
        std::size_t CollectFreed(std::uint64_t completedValue);

        /// @brief 預かっている枡を全部、空き列に戻す（GPU を全部待った後。GraphicsDevice::Finalize）。
        void CollectAllFreed();

        /// @brief ヒープ（借用。保持し続けない。コマンドリストの SetDescriptorHeaps に渡す）。
        [[nodiscard]] ID3D12DescriptorHeap* GetHeap() const { return m_heap.Get(); }

        /// @brief 隣の枡までのバイト数（デバイスが決める）。
        [[nodiscard]] std::uint32_t GetIncrementSize() const { return m_incrementSize; }
        [[nodiscard]] std::uint32_t GetCapacity() const { return m_capacity; }

        /// @brief 今貸している枡の数（返す予約で預かっている物を含む）。
        [[nodiscard]] std::uint32_t GetAllocatedCount() const { return m_nextFreshIndex - static_cast<std::uint32_t>(m_freeIndices.size()); }

        /// @brief 返す予約で預かっている枡の数。
        [[nodiscard]] std::size_t GetPendingFreeCount() const { return m_pendingFrees.size(); }
        [[nodiscard]] bool IsInitialized() const { return m_heap != nullptr; }

    private:
        /// @brief 返す予約（枡の番号と、完了を待つフェンスの値）。
        struct PendingFree {
            std::uint32_t m_index = 0;
            std::uint64_t m_fenceValue = 0;
        };

        /// @brief ヒープ以外の値を初期化の前に戻す（Finalize と Abandon が使う）。
        void Clear();

        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_heap;
        D3D12_CPU_DESCRIPTOR_HANDLE m_cpuStart{}; ///< 枡 0 の CPU のハンドル
        D3D12_GPU_DESCRIPTOR_HANDLE m_gpuStart{}; ///< 枡 0 の GPU のハンドル
        std::uint32_t m_incrementSize = 0;        ///< 隣の枡までのバイト数
        std::uint32_t m_capacity = 0;             ///< 枡の数
        std::uint32_t m_nextFreshIndex = 0;       ///< まだ 1 回も貸していない枡の先頭
        std::vector<std::uint32_t> m_freeIndices; ///< 空き列（返されて GPU が使い終わった枡。次に貸す）
        std::deque<PendingFree> m_pendingFrees;   ///< 返す予約（預けた順。フェンスの値も単調に増える）
        std::thread::id m_ownerThread;            ///< Initialize を呼んだスレッド（貸し借りを許すのはこのスレッドだけ）
        bool m_hasWarnedLow = false;              ///< 空きが少ない Warn を出したか（1 回だけ）
    };
} // namespace Engine
