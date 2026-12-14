#pragma once

#include <cstdint>

#include <d3d12.h>
#include <wrl/client.h>

namespace Engine {
    /// @brief GPU の進みを見るためのフェンス 1 本（ID3D12Fence と、待つための Win32 のイベント）。
    /// @note  値は 1 から単調に増える 1 つの数で、キューに Signal を積んだ順番を表す。GPU がその Signal まで実行し終えると、GetCompletedValue が
    ///        その値以上になる。D3D11 ではドライバーが資源の使用の終わりを見ていたので、こういう物は要らなかった。D3D12 では、コマンドアロケーターの
    ///        Reset、資源の解放、アップロードの区画の再利用の全部を、この値で自分で見る。
    ///        値 0 は「まだ 1 回も Signal していない」の意味で、Wait(0) はすぐに戻る。
    class GpuFence final {
    public:
        GpuFence() = default;
        ~GpuFence();
        GpuFence(const GpuFence&) = delete;
        GpuFence& operator=(const GpuFence&) = delete;

        /// @brief フェンスとイベントを作る。
        /// @param device デバイス（借用。保持しない）
        /// @return 成功したら true。初期化済みなら何もせず true
        [[nodiscard]] bool Initialize(ID3D12Device* device);

        /// @brief フェンスとイベントを手放す。何度呼んでもよい。
        /// @note  GPU がまだ終えていない Signal があるうちに呼ばない（呼ぶ側が先に Wait する）。
        void Finalize();

        /// @brief 落ちたデバイスのフェンスを、Release せずに捨てる（イベントは閉じる）。何度呼んでもよい。
        /// @note  落ちたデバイスの物を Release すると、ランタイムの中で落ちることがある。プロセスが終わる前にだけ使う（漏れてよい）。
        void Abandon();

        /// @brief キューに、次の値を書く命令を積む（キューの中で、それより前の命令が全部終わったときに、GPU がこの値を書く）。
        /// @param queue 積む先のキュー（借用）
        /// @return 積んだ値（Wait と IsCompleted に渡す）。失敗したら Error を出し、最後に積んだ値を返す（その値はいずれ完了するので、Wait が止まらない）
        [[nodiscard]] std::uint64_t Signal(ID3D12CommandQueue* queue);

        /// @brief GPU が value を書くまで、このスレッドを止めて待つ（書き終えていれば、すぐに戻る）。
        /// @param value Signal が返した値（0 なら待たない）
        /// @note  待つ時間に上限は無い（GPU の仕事は必ず終わる前提）。デバイスが落ちたときは、GetCompletedValue が最大値になるので、止まらない。
        void Wait(std::uint64_t value) const;

        /// @brief queue に、GPU が value を書くまで（そのキューのそれより後の命令を）待たせる命令を積む（GPU 側の待ち。CPU は止まらない）。
        /// @param queue 待つ側のキュー（借用。Signal を積んだキューとは別のキュー。7d の計算のキューの仕事を、直接のキューが待つ）
        /// @param value Signal が返した値（0 なら何も積まない）
        /// @note  ID3D12CommandQueue::Wait。失敗したら Error を出す（待たずに進むので、絵が乱れるかもしれない）。
        void WaitOnQueue(ID3D12CommandQueue* queue, std::uint64_t value) const;

        /// @brief GPU が value を書き終えたか。
        [[nodiscard]] bool IsCompleted(std::uint64_t value) const;

        /// @brief GPU が最後に書いた値（0 なら、まだ 1 つも終えていない。デバイスが落ちたときは UINT64_MAX）。
        [[nodiscard]] std::uint64_t GetCompletedValue() const;

        /// @brief 最後に Signal で積んだ値（0 なら、まだ 1 回も積んでいない）。
        [[nodiscard]] std::uint64_t GetLastSignaledValue() const { return m_lastSignaledValue; }

        [[nodiscard]] bool IsInitialized() const { return m_fence != nullptr; }

    private:
        Microsoft::WRL::ComPtr<ID3D12Fence> m_fence;
        HANDLE m_event = nullptr;              ///< GPU が値を書いたときに立つイベント（Wait が使う）
        std::uint64_t m_lastSignaledValue = 0; ///< Signal で最後に積んだ値
    };
} // namespace Engine
