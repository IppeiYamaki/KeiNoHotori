#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>

#include <unknwn.h>
#include <wrl/client.h>

namespace Engine {
    /// @brief 遅延解放の列。GPU がまだ使っているかもしれない物（資源、PSO）を、フェンスの値を付けて預かり、その値が完了したら手放す（GraphicsDevice が持つ）。
    /// @note  D3D11 では Release すればドライバーが GPU の使用の終わりまで持ってくれたが、D3D12 では GPU がまだ読んでいる資源を Release すると壊れる
    ///        （デバッグレイヤーの #921）。描いた物を手放すときは GraphicsDevice::ReleaseLater に渡し、GraphicsDevice::BeginFrame がフェンスを待った後に
    ///        Collect で手放す。値は単調に増えるので、列は前から見て止まればよい。
    class DeferredReleaseQueue final {
    public:
        DeferredReleaseQueue() = default;
        ~DeferredReleaseQueue() = default; ///< 残っていれば Release する（GPU を待った後に CollectAll する決まり。CPP-OWN-004）
        DeferredReleaseQueue(const DeferredReleaseQueue&) = delete;
        DeferredReleaseQueue& operator=(const DeferredReleaseQueue&) = delete;

        /// @brief 預ける（fenceValue が完了したら手放す）。nullptr は無視する。
        /// @param bytes 見積もりの大きさ（GPU のメモリーに数えた資源の大きさ。数えない物は 0。待っている大きさの表示だけに使う。Backlog 13）
        void Push(Microsoft::WRL::ComPtr<IUnknown> object, std::uint64_t fenceValue, std::uint64_t bytes = 0);

        /// @brief completedValue 以下の値の物を手放す。
        /// @return 手放した数
        std::size_t Collect(std::uint64_t completedValue);

        /// @brief 全部手放す（GPU を全部待った後。GraphicsDevice::Finalize）。
        void CollectAll();

        /// @brief Release せずに全部捨てる（落ちたデバイスの片付け。GraphicsDevice::AbandonResources）。
        void Abandon();

        /// @brief 預かっている数。
        [[nodiscard]] std::size_t GetCount() const { return m_entries.size(); }

        /// @brief 預かっている物の見積もりの大きさの和（バイト）。
        [[nodiscard]] std::uint64_t GetBytes() const { return m_bytes; }

        /// @brief 起動後か ResetPeaks の後の、預かった数の最大。
        [[nodiscard]] std::size_t GetPeakCount() const { return m_peakCount; }

        /// @brief 起動後か ResetPeaks の後の、預かった大きさの最大（バイト）。
        [[nodiscard]] std::uint64_t GetPeakBytes() const { return m_peakBytes; }

        /// @brief 最大を今の値に戻す。
        void ResetPeaks();

    private:
        struct Entry {
            Microsoft::WRL::ComPtr<IUnknown> m_object;
            std::uint64_t m_fenceValue = 0;
            std::uint64_t m_bytes = 0;
        };

        std::deque<Entry> m_entries;    ///< 預けた順（フェンスの値も単調に増える）
        std::uint64_t m_bytes = 0;      ///< 預かっている物の大きさの和
        std::size_t m_peakCount = 0;    ///< 数の最大
        std::uint64_t m_peakBytes = 0;  ///< 大きさの最大
    };
} // namespace Engine
