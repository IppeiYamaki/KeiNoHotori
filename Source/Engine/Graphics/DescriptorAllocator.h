#pragma once

#include <cstdint>
#include <optional>
#include <thread>
#include <vector>

#include <d3d12.h>
#include <wrl/client.h>

namespace Engine {
    /// @brief ディスクリプタヒープの 1 枡（CPU のハンドルと、ヒープの中の番号）。DescriptorAllocator が貸す。
    struct DescriptorHandle {
        D3D12_CPU_DESCRIPTOR_HANDLE m_cpu{}; ///< 枡の CPU のハンドル（Create*View に渡す）
        std::uint32_t m_index = 0;           ///< ヒープの中の番号（Free に使う）

        /// @brief 貸し出された枡か（ptr が 0 なら空）。
        [[nodiscard]] bool IsValid() const { return m_cpu.ptr != 0; }
    };

    /// @brief シェーダーから見えない（CPU だけの）ディスクリプタヒープ 1 つと、その枡の貸し借り。
    /// @note  D3D11 では RTV / DSV / SRV が資源ごとの COM オブジェクトだったが、D3D12 ではヒープの中の 1 枡（ハンドル）になる。
    ///        このクラスは、RTV と DSV のヒープや SRV の保管用のヒープのように、作った枡を長く持つ物に使う。
    ///        シェーダーから見えるヒープ（描くときにテーブルで指す物）は、固定の枡を貸す GpuDescriptorHeap（GraphicsDevice が 1 本持つ）で扱う。
    ///        枡は空き列で使い回す（Free した枡を、次の TryAllocate が返す）。容量を超えたら Error を出して std::nullopt（ヒープは増やさない）。
    ///        貸し借り（TryAllocate、Free）は、Initialize を呼んだスレッド（主）だけ（アサート。記録の束を並べて記録するワーカーは的を作らない。7d の ③。FW12-GPU-010）。
    class DescriptorAllocator final {
    public:
        DescriptorAllocator() = default;
        ~DescriptorAllocator();
        DescriptorAllocator(const DescriptorAllocator&) = delete;
        DescriptorAllocator& operator=(const DescriptorAllocator&) = delete;

        /// @brief ヒープを作る。
        /// @param device   デバイス（借用。保持しない）
        /// @param type     ヒープの種類（RTV、DSV、CBV_SRV_UAV、SAMPLER）
        /// @param capacity 枡の数（1 以上）
        /// @param name     デバッグ用の名前（SetName に渡す。借用）
        /// @return 成功したら true。初期化済みなら何もせず true
        [[nodiscard]] bool Initialize(ID3D12Device* device, D3D12_DESCRIPTOR_HEAP_TYPE type, std::uint32_t capacity, const wchar_t* name);

        /// @brief ヒープを手放す。何度呼んでもよい。貸した枡は全部無効になる。
        void Finalize();

        /// @brief 落ちたデバイスのヒープを、Release せずに捨てる。何度呼んでもよい。貸した枡は全部無効になる。
        /// @note  落ちたデバイスの物を Release すると、ランタイムの中で落ちることがある。プロセスが終わる前にだけ使う（漏れてよい）。
        void Abandon();

        /// @brief 空いている枡を 1 つ貸す。
        /// @return 枡。空きが無ければ std::nullopt（Error を出す）
        [[nodiscard]] std::optional<DescriptorHandle> TryAllocate();

        /// @brief 借りた枡を返す（空の枡は無視する）。
        void Free(const DescriptorHandle& handle);

        /// @brief 隣の枡までのバイト数（種類ごとにデバイスが決める）。
        [[nodiscard]] std::uint32_t GetIncrementSize() const { return m_incrementSize; }
        [[nodiscard]] std::uint32_t GetCapacity() const { return m_capacity; }

        /// @brief 今貸している枡の数。
        [[nodiscard]] std::uint32_t GetAllocatedCount() const { return m_nextFreshIndex - static_cast<std::uint32_t>(m_freeIndices.size()); }

        /// @brief ヒープ（借用。保持し続けない）。
        [[nodiscard]] ID3D12DescriptorHeap* GetHeap() const { return m_heap.Get(); }
        [[nodiscard]] bool IsInitialized() const { return m_heap != nullptr; }

    private:
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_heap;
        D3D12_CPU_DESCRIPTOR_HANDLE m_start{};    ///< 枡 0 の CPU のハンドル
        std::uint32_t m_incrementSize = 0;        ///< 隣の枡までのバイト数
        std::uint32_t m_capacity = 0;             ///< 枡の数
        std::uint32_t m_nextFreshIndex = 0;       ///< まだ 1 回も貸していない枡の先頭
        std::vector<std::uint32_t> m_freeIndices; ///< 返された枡（次に貸す）
        std::thread::id m_ownerThread;            ///< Initialize を呼んだスレッド（貸し借りを許すのはこのスレッドだけ）
    };
} // namespace Engine
