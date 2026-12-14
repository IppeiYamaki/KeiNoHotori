#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>

#include <d3d12.h>
#include <wrl/client.h>

namespace Engine {
    /// @brief UploadRing から切り出した 1 区画（切り出したフレームの間だけ有効）。
    struct UploadAllocation {
        void* m_cpu = nullptr;               ///< 書き込む先（区画の頭。アップロードのヒープは CPU から読むと遅いので、書くだけにする）
        D3D12_GPU_VIRTUAL_ADDRESS m_gpu = 0; ///< GPU の番地（ルート CBV や頂点バッファのビューに渡す）
        std::uint64_t m_size = 0;            ///< 切り出した大きさ（要求した size）
        std::uint64_t m_offset = 0;          ///< リングのバッファの頭からの位置（テクスチャへ写す元にするとき、D3D12_PLACED_SUBRESOURCE_FOOTPRINT::Offset に渡す。UploadRing::GetResource と組。
                                             ///< 区画の大きさが UploadRing::kMaxAlignment の倍数なので、切り出しの境界の倍数になる）
    };

    /// @brief アップロードヒープの 1 本の大きなバッファを、フレームごとの区画に分けて切り出すリング（GraphicsDevice が持つ）。
    /// @note  D3D11 の D3D11_USAGE_DYNAMIC + Map(WRITE_DISCARD) の代わり。定数（ルート CBV）、動的な頂点（デバッグの線、粒、スプライト）、スキンの行列、
    ///        モーフの差分が、毎フレームここから切り出して書く。番号 i の区画は、GraphicsDevice::BeginFrame がその組のフェンスを待った後に NewFrame(i) で
    ///        頭に戻るので、前にその区画を使ったフレームの GPU の仕事はもう終わっている（これが WRITE_DISCARD の代わりの約束。区画を 1 つにすると壊れる）。
    ///        ルート CBV の番地は 256 バイト境界（D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT）なので、既定の境界を 256 にする。
    ///        資源は作った直後に 1 回だけ Map し、Finalize まで書き込みの先を変えない（CPU は書くだけで読み返さないので、Map には空の読む範囲を渡す）。
    ///        切り出し（TryAllocate）は、記録の束を並べて記録するスレッド（7d の ③）から同時に呼べる（使った量を atomic の比べて入れ替えで進める。区画は
    ///        切り出す順に取り合う）。GetRemainingBytes と GetUsedBytes はその時点の値で、「入る分だけ切り出す」パスは主の束（ほかのスレッドが切り出していない間）で
    ///        だけ使う（FW12-GPU-010）。NewFrame と Initialize と Finalize は主だけ。
    class UploadRing final {
    public:
        /// @brief 既定の境界（ルート CBV の番地の境界。256 バイト）。頂点などは 16 を渡してよい。
        static constexpr std::uint32_t kDefaultAlignment = D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT;
        /// @brief 切り出しの境界の上限（テクスチャへ写す元の置き場所の境界。512 バイト）。区画の大きさはこの倍数にする（Initialize が確かめる）。
        /// @note  切り出しは区画の中の位置を境界に切り上げるので、区画の大きさがこの倍数でないと、バッファの頭からの位置（m_offset。footprint の Offset）が
        ///        境界の倍数にならない（壊して確かめるの 2a のとおり、デバッグレイヤーは境界の違反を言わず、絵が化けるか失敗する）。
        static constexpr std::uint32_t kMaxAlignment = D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT;
        static_assert(kMaxAlignment % kDefaultAlignment == 0, "kMaxAlignment must be a multiple of kDefaultAlignment.");

        UploadRing() = default;
        ~UploadRing(); ///< Finalize を呼ぶ（CPP-OWN-004）
        UploadRing(const UploadRing&) = delete;
        UploadRing& operator=(const UploadRing&) = delete;

        /// @brief バッファ（bytesPerFrame × frameCount）を作って Map する。作成済みなら何もせず true。
        /// @param device        デバイス（借用）
        /// @param bytesPerFrame 1 フレームの区画の大きさ（バイト。0 と、kMaxAlignment の倍数でない大きさは Error）
        /// @param frameCount    区画の数（GraphicsDevice::kFrameCount。0 は Error）
        /// @param name          資源の名前（SetName）
        /// @param heapType      ヒープの種類（既定は UPLOAD。D3D12_HEAP_TYPE_GPU_UPLOAD は VRAM の中で CPU から書けるヒープで、物の表の 2 本目のリングが使う。Backlog 15。
        ///                      どちらも CPU からは書くだけにし、読み返さない（GPU_UPLOAD は CPU から読むと非常に遅い））
        /// @return 成功したら true（失敗したら Error を出して false）
        [[nodiscard]] bool Initialize(ID3D12Device* device, std::uint64_t bytesPerFrame, std::uint32_t frameCount, const wchar_t* name,
            D3D12_HEAP_TYPE heapType = D3D12_HEAP_TYPE_UPLOAD);

        /// @brief Unmap して手放す。何度呼んでもよい。GPU がまだ読んでいないこと（GraphicsDevice::WaitForGpu の後）は、呼ぶ側が保証する。
        void Finalize();

        /// @brief Release せずに捨てる（落ちたデバイスの片付け。GraphicsDevice::AbandonResources が呼ぶ）。
        void Abandon();

        /// @brief フレームの始めに、その番号の区画の頭に戻す（GraphicsDevice::BeginFrame が、その組のフェンスを待った後に呼ぶ）。通し番号（GetFrameNumber）が 1 進む。対の End は無い（フレームの先頭で状態を切り替えるだけ。CPP-VOC-012 の NewFrame）。
        void NewFrame(std::uint32_t frameIndex);

        /// @brief 今の区画から切り出す（alignment は 2 のべき乗で kMaxAlignment 以下。区画が足りなければ、そのフレームで 1 回だけ Error を出して nullopt）。
        ///        テクスチャへ写す元にするときは D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT（512 = kMaxAlignment）を渡す。
        [[nodiscard]] std::optional<UploadAllocation> TryAllocate(std::uint64_t size, std::uint32_t alignment = kDefaultAlignment);

        /// @brief リングのバッファ（借用。保持し続けない。切り出した区画をテクスチャへ写す元（CopyTextureRegion）にするときに渡す。Texture::WriteR8Region が使う）。
        [[nodiscard]] ID3D12Resource* GetResource() const { return m_buffer.Get(); }

        /// @brief 今の区画で使った量（境界の余りを含む。その時点の値。RenderSystem::Draw が、Debug の編集用の視点の分の見積もりに、ほかのスレッドが切り出していない間に読む。8c-2）。
        [[nodiscard]] std::uint64_t GetUsedBytes() const { return m_used.load(std::memory_order_relaxed); }

        /// @brief 1 フレームの区画の大きさ。
        [[nodiscard]] std::uint64_t GetBytesPerFrame() const { return m_bytesPerFrame; }

        /// @brief 今の区画から、alignment の境界でまだ切り出せる大きさ（TryAllocate と同じ切り上げで数える。0 なら何も切り出せない）。
        /// @param alignment 切り出すときに TryAllocate に渡す境界（2 のべき乗で kMaxAlignment 以下）
        /// @note  入る分だけを切り出す使い手（デバッグの線など）が、溢れの Error を出さずに切る数を決めるのに使う（この大きさ以下なら TryAllocate は失敗しない）。
        [[nodiscard]] std::uint64_t GetRemainingBytes(std::uint32_t alignment = kDefaultAlignment) const;

        /// @brief NewFrame のたびに 1 進む通し番号（最初の NewFrame で 1。ConstantBuffer が、書いたフレームと今のフレームが同じかを見る）。
        [[nodiscard]] std::uint64_t GetFrameNumber() const { return m_frameNumber; }

        /// @brief 今の区画の番号（NewFrame で決まる）。
        [[nodiscard]] std::uint32_t GetFrameIndex() const { return m_frameIndex; }

        /// @brief Initialize に成功したか。
        [[nodiscard]] bool IsInitialized() const { return m_buffer != nullptr; }

    private:
        Microsoft::WRL::ComPtr<ID3D12Resource> m_buffer;
        std::byte* m_cpuBase = nullptr;          ///< Map した先頭（区画 0 の頭）
        D3D12_GPU_VIRTUAL_ADDRESS m_gpuBase = 0; ///< GPU の番地の先頭
        std::uint64_t m_bytesPerFrame = 0;
        std::uint32_t m_frameCount = 0;
        std::uint32_t m_frameIndex = 0;
        std::uint64_t m_frameNumber = 0;
        std::atomic<std::uint64_t> m_used = 0;         ///< 今の区画で使った量（次に切り出す位置。複数のスレッドが比べて入れ替えで進める）
        std::atomic<bool> m_hasWarnedOverflow = false; ///< このフレームで溢れの Error を出したか（1 フレームに 1 回）
    };
} // namespace Engine
