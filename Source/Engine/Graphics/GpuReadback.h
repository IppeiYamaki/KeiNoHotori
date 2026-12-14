#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <thread>
#include <vector>

#include <d3d12.h>
#include <wrl/client.h>

#include "Engine/Graphics/GpuReadbackTicket.h"

namespace Engine {
    class GpuBuffer;
    class GraphicsDevice;
    class ResourceStateTracker;
    struct TrackedResource;

    // GpuReadbackTicket と GpuReadbackStatus は GpuReadbackTicket.h（D3D12 のヘッダを読まない所）

    /// @brief GpuBuffer の中身を CPU へ読み戻す部品（9e4。Engine の計算の土台）。持ち主ごとに 1 つ持つ（Game の計算の口（GpuCompute）が持ち、Engine のパスも持てる）。
    /// @note  読み戻しは「記録 → そのフレームのフェンス → 済んだのを見て Map」の 3 段（FW12-GPU-006）。RecordCopy はフレームの中（記録の間）に、写す命令と、
    ///        そのフレームの EndFrame が積むフェンスの値を覚えて札を返す。Poll は、その値まで GPU が進んだかを見て（待たない）、済んでいれば Map して写す。
    ///        結果は、記録したフレームから数フレーム後（フレームの重ね合わせの数まで）に読める。READBACK のバッファは頼みごとに作り、読んだら手放す
    ///        （頼みは多くない前提。毎フレーム読むなら、組ごとの区画を使い回す形に直す）。
    ///        主のスレッドだけで使う（Initialize を呼んだスレッド。アサート。バッファを手放すのが遅延解放の列で、主だけが触るため）。読まない札は Discard で捨てる（残したままだと、kMaxPendingCount で
    ///        次の RecordCopy が断られる）。
    class GpuReadback final {
    public:
        /// @brief 同時に持つ札の数の上限（超えた RecordCopy は札なし。Warn は、溢れてから札が減るまでに 1 回だけ）。
        static constexpr std::size_t kMaxPendingCount = 64;

        GpuReadback() = default;
        ~GpuReadback(); ///< Finalize を呼ぶ（CPP-OWN-004）
        GpuReadback(const GpuReadback&) = delete;
        GpuReadback& operator=(const GpuReadback&) = delete;

        /// @brief デバイスを覚える（借用。この部品より長く生きること）。呼んだスレッドを主のスレッドとして覚える。
        void Initialize(GraphicsDevice& device);

        /// @brief 読んでいない札とバッファを全部手放す（遅延解放の列へ）。何度呼んでもよい。
        void Finalize();

        /// @brief buffer の全体を READBACK のバッファへ写す命令を記録し、札を返す（フレームの中。buffer を今の状態から COPY_SOURCE へ移して写し、元の状態へ戻す。
        ///        ためていたバリアも、この中で出す）。
        /// @param commandList 記録するリスト（この束の物）
        /// @param tracker     この束の遷移の列
        /// @return 札（フレームの外か、READBACK のバッファを作れないか、札が多すぎるときは Error か Warn を出して札なし）
        [[nodiscard]] GpuReadbackTicket RecordCopy(ID3D12GraphicsCommandList* commandList, ResourceStateTracker& tracker, GpuBuffer& buffer);

        /// @brief 2D のテクスチャ（1 サンプル、ミップ 0）の 1 テクセル (x, y) を READBACK のバッファへ写す命令を記録し、札を返す（フレームの中。テクスチャを今の状態から
        ///        COPY_SOURCE へ移して写し、元の状態へ戻す。ためていたバリアも、この中で出す。Debug の Scene の窓のクリックで選ぶ口が、物の番号の的の 1 画素を読む。レーン E）。
        /// @param texture 写す元（TrackedResource の資源と状態。RenderTarget::GetColor など）
        /// @param x       テクセルの列（0 〜 幅 − 1。範囲の外は Error を出して札なし）
        /// @param y       テクセルの行（0 〜 高さ − 1。同じ）
        /// @return 札（Poll は、テクセルの中身（形式の 1 テクセルのバイト。R32_UINT なら 4 バイト）を outBytes の頭に写す。バッファは、1 × 1 のテクスチャを
        ///         GetCopyableFootprints で置いた大きさで作るので、outBytes が長ければ後ろも写す。失敗は RecordCopy と同じく札なし）
        [[nodiscard]] GpuReadbackTicket RecordCopyTexel(ID3D12GraphicsCommandList* commandList, ResourceStateTracker& tracker, TrackedResource& texture, std::uint32_t x, std::uint32_t y);

        /// @brief 札の中身を読む（待たない）。済んでいれば outBytes に写して Ready（outBytes が短ければ、入る分だけ写す。長ければ後ろは変えない）。
        ///        読む前に、デバイスが落ちていないかを確かめる（GraphicsDevice::PollDeviceLost。落ちていれば Lost。落ちた Error は GraphicsDevice が 1 回だけ出す）。
        /// @note  「待ち・済み・失った」の 3 つを返すので、bool か optional を返す Try の名前（CPP-VOC-015）にしない。写す先は呼ぶ側が持つ（CPP-NAM-015 の out）。
        [[nodiscard]] GpuReadbackStatus Poll(const GpuReadbackTicket& ticket, std::span<std::byte> outBytes);

        /// @brief 札を読まずに捨てる（バッファを遅延解放の列へ）。知らない札は何もしない。
        void Discard(const GpuReadbackTicket& ticket);

        /// @brief まだ読んでいない札の数。
        [[nodiscard]] std::size_t GetPendingCount() const { return m_pending.size(); }

    private:
        /// @brief 1 つの頼み。
        struct Pending {
            std::uint64_t m_id = 0;
            std::uint64_t m_fenceValue = 0; ///< 写す命令を含むフレームの EndFrame が積む値
            std::uint64_t m_byteSize = 0;
            Microsoft::WRL::ComPtr<ID3D12Resource> m_buffer; ///< READBACK のヒープのバッファ
        };

        /// @brief 頼みを足す前の確かめ（初期化、スレッド、フレームの中、札の数の上限）。
        /// @param functionName Error の文に出す関数の名前
        /// @return 記録してよければ true（だめなら Error か Warn を出してある）
        [[nodiscard]] bool CanRecord(const char* functionName);

        /// @brief READBACK のヒープのバッファを作る（COPY_DEST のまま使う）。
        /// @return 作れなければ空（Error を出してある）
        [[nodiscard]] Microsoft::WRL::ComPtr<ID3D12Resource> CreateReadbackBuffer(std::uint64_t byteSize);

        /// @brief 写す命令を記録したバッファを、頼みの列に足して札を返す（このフレームの EndFrame が積む値を覚える）。
        [[nodiscard]] GpuReadbackTicket AddPending(Microsoft::WRL::ComPtr<ID3D12Resource> readbackBuffer, std::uint64_t byteSize);

        /// @brief m_pending の番号 index の頼みを手放す。
        void ReleaseAt(std::size_t index);

        GraphicsDevice* m_device = nullptr; ///< 借用
        std::thread::id m_ownerThread;      ///< Initialize を呼んだスレッド（主のスレッド）
        std::vector<Pending> m_pending;     ///< 読んでいない頼み（頼んだ順）
        std::uint64_t m_nextId = 1;
        bool m_hasWarnedFull = false;       ///< 札が多すぎる Warn を出したか（札が上限より減ったら戻す）
    };
} // namespace Engine
