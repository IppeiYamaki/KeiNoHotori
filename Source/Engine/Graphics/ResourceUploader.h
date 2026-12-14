#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <thread>
#include <vector>

#include <d3d12.h>
#include <wrl/client.h>

#include "Engine/Graphics/GpuFence.h"

namespace Engine {
    /// @brief ResourceUploader::TryAllocateStaging で切り出した staging（Begin と End の間だけ有効）。
    struct StagingAllocation {
        ID3D12Resource* m_resource = nullptr; ///< アップロードヒープのバッファ（借用。End まで ResourceUploader が持つ。写す命令の元に渡す。頭が 0 なので置き場所の境界は気にしなくてよい）
        void* m_cpu = nullptr;                ///< 書き込む先（Map したまま。End で Unmap する。CPU は書くだけで読まない）
    };

    /// @brief 読み込み時に、既定のヒープの資源へアップロードヒープから写す部品（GraphicsDevice が持つ）。
    /// @note  D3D11 の CreateBuffer に初期データを渡す形の代わり。D3D12 では既定のヒープへ CPU から直に書けないので、アップロードヒープの staging に書き、
    ///        コピーの命令を自分のコマンドリストに積んで、キューに出し、GPU を待ってから staging を手放す（Begin → CreateBufferWithData × N → End）。
    ///        読み込み時だけに使う（End が GPU を待つので、フレームの中で使うと止まる。AssetManager::LoadModel は Begin / End でまとめる）。
    ///        写しは写しのキュー（COPY）に出す（7d の ④）。リストは 2 本: 写しのリスト（COPY の種類。CreateBufferWithData の CopyBufferRegion と、Texture.cpp が積む
    ///        CopyTextureRegion）と、直接のリスト（DIRECT の種類。後処理 = 写したテクスチャを COMMON から読める状態へ遷移させる物と、作った後の範囲の
    ///        書き換え（Texture::WriteR8Region。読める状態の的は写しのキューに出せない））。End は、写しのリストを写しのキューに出して写しのフェンスに
    ///        Signal し、直接のキューに GPU 側で待たせて（ID3D12CommandQueue::Wait）から直接のリストを出し、CPU は直接のフェンスを 1 回待つ（待つ回数は 1 本だったときと同じ）。
    ///        状態の決まり（FW12-GPU-009）: 写しのキューで作る資源は COMMON で作り（COPY_DEST への昇格は暗黙）、写した後に写しのリストで COPY_DEST → COMMON の
    ///        遷移を張って終える（写しのキューで触った資源は ExecuteCommandLists の終わりに COMMON へ減衰するので仕様の上では要らないが、内蔵の Intel の GPU ベースの
    ///        検証は減衰を追わず、次の Draw で #942 を出すため。7c-1 の ④ と同じ理由）。テクスチャは、直接のリストで COMMON → 読める状態（PIXEL_SHADER_RESOURCE |
    ///        NON_PIXEL_SHADER_RESOURCE。画素シェーダーと計算シェーダーの両方。Texture.cpp の kTextureReadState）へ遷移させてから読む（Texture.cpp）。バッファは COMMON のまま使う（頂点・インデックスの読みへは暗黙に昇格する）。
    class ResourceUploader final {
    public:
        ResourceUploader() = default;
        ~ResourceUploader(); ///< Finalize を呼ぶ（CPP-OWN-004）
        ResourceUploader(const ResourceUploader&) = delete;
        ResourceUploader& operator=(const ResourceUploader&) = delete;

        /// @brief 自分のコマンドアロケーターとコマンドリスト（写しの COPY と後処理の DIRECT。作ってすぐ Close）と写しのフェンスを作る。初期化済みなら何もせず true。
        /// @param device      デバイス（借用）
        /// @param directQueue 後処理のリストを出すキュー（借用。GraphicsDevice の直接のキュー。写しの終わりを GPU 側で待つ）
        /// @param copyQueue   写しのリストを出すキュー（借用。GraphicsDevice の写しのキュー）
        /// @param fence       CPU が GPU を待つのに使うフェンス（借用。GraphicsDevice の直接のフェンス）
        [[nodiscard]] bool Initialize(ID3D12Device* device, ID3D12CommandQueue* directQueue, ID3D12CommandQueue* copyQueue, GpuFence& fence);

        /// @brief 手放す（開いていれば捨てる）。何度呼んでもよい。
        void Finalize();

        /// @brief Release せずに捨てる（落ちたデバイスの片付け）。
        void Abandon();

        /// @brief 写しの記録を始める（2 本のアロケーターとリストを Reset）。開いていれば何もせず true。
        /// @return 始められなければ Error を出して false（End の Close の失敗の後に、リストを作り直せなかったときも）
        [[nodiscard]] bool Begin();

        /// @brief 既定のヒープのバッファを COMMON で作り、data を写す命令（と COPY_DEST → COMMON の遷移）を写しのリストに積む（Begin の後）。staging は End まで持つ。
        /// @param data 中身（空は Error）
        /// @param name 資源の名前（SetName）
        /// @return 作ったバッファ（失敗したら Error を出して nullptr）
        [[nodiscard]] Microsoft::WRL::ComPtr<ID3D12Resource> CreateBufferWithData(std::span<const std::byte> data, const wchar_t* name);

        /// @brief アップロードヒープの staging を size バイト作り、Map したまま貸す（Begin の後）。End まで持ち、End で Unmap して手放す。
        /// @param size 大きさ（0 は Error）
        /// @param name 資源の名前（SetName）
        /// @return 貸した staging（失敗したら Error を出して std::nullopt）
        /// @note  テクスチャの写しの元に使う（Texture.cpp が行の間隔をそろえて書き、GetCopyCommandList に CopyTextureRegion を積む）。
        [[nodiscard]] std::optional<StagingAllocation> TryAllocateStaging(std::uint64_t size, const wchar_t* name);

        /// @brief 写しの命令を積むコマンドリスト（COPY の種類。借用。Begin と End の間だけ呼ぶ。外で呼ぶのは誤り（アサート））。
        /// @note  積めるのは写し（CopyBufferRegion / CopyTextureRegion）と、COMMON と COPY_SOURCE / COPY_DEST の間の遷移だけ（ほかの状態への遷移は、記録のときに
        ///        デバッグレイヤーが止める）。
        /// @note  const でない（貸すと「積んだ」の印が立ち、End の振る舞いが変わるため。CPP-CON-002。8e のレビュー C1）。
        [[nodiscard]] ID3D12GraphicsCommandList* GetCopyCommandList();

        /// @brief 後処理の命令を積むコマンドリスト（DIRECT の種類。借用。Begin と End の間だけ呼ぶ。外で呼ぶのは誤り（アサート））。写しのリストの後に実行される。
        /// @note  写したテクスチャを COMMON から PIXEL_SHADER_RESOURCE へ遷移させる物と、作った後の範囲の書き換え（Texture::WriteR8Region）に使う。
        [[nodiscard]] ID3D12GraphicsCommandList* GetCommandList();

        /// @brief 積んだ命令を出し（写しのリストを写しのキューに、直接のキューが GPU 側で待ってから後処理のリストを直接のキューに）、GPU を待ってから staging を手放す。
        ///        開いていなければ何もせず true。Begin から何も積んでいなければ（CreateBufferWithData と TryAllocateStaging のどれも成功せず、GetCopyCommandList と
        ///        GetCommandList のどれもリストを貸していなければ）、リストを閉じるだけで、出さず待たずに true（8e の ①。キャッシュに当たった LoadModel の束などで、写しの無いリストのために
        ///        直接のキューの前のフレームの仕事まで CPU で待たない）。
        /// @return 出せなければ Error を出して false（staging は手放す。待っている間にデバイスが落ちたときも Error を出して false で、staging は Release せずに捨てる）
        /// @note  Close が失敗した（記録に誤りがある）リストは、次の Reset も失敗し続ける。読み込みのリストはフレームをまたぐ状態を持たないので、
        ///        2 本ともアロケーターとリストを作り直して、次の Begin を通す（作り直せなければ、それ以降の Begin が Error を出して false）。
        [[nodiscard]] bool End();

        /// @brief Begin と End の間か。
        [[nodiscard]] bool IsOpen() const { return m_isOpen; }

        /// @brief Initialize に成功したか。
        [[nodiscard]] bool IsInitialized() const { return m_commandList != nullptr; }

    private:
        /// @brief 2 本のコマンドアロケーターとコマンドリスト（COPY と DIRECT）を作り、リストを閉じておく（Initialize と、End の Close が失敗した後の作り直し）。
        /// @return 失敗したら Error を出して false（作りかけは手放す）
        [[nodiscard]] bool CreateCommandObjects(ID3D12Device* device);

        /// @brief 2 本のコマンドアロケーターとコマンドリストを手放す。
        void ReleaseCommandObjects();

        /// @brief End まで持つ staging（CreateBufferWithData は書いて Unmap した物、TryAllocateStaging は Map したままの物）。
        struct StagingBuffer {
            Microsoft::WRL::ComPtr<ID3D12Resource> m_resource;
            bool m_isMapped = false; ///< true なら手放す前に Unmap する
        };

        /// @brief アップロードヒープのバッファを size バイト作る（失敗したら Error を出して nullptr）。
        [[nodiscard]] Microsoft::WRL::ComPtr<ID3D12Resource> CreateStagingBuffer(std::uint64_t size, const wchar_t* name) const;

        /// @brief 持っている staging を全部手放す（Map したままの物は Unmap してから）。
        void ReleaseStagingBuffers();

        /// @brief 持っている staging を、Unmap も Release もせずに捨てる（落ちたデバイスの物。Abandon と、End の待ちの間に落ちたとき）。
        void AbandonStagingBuffers();

        ID3D12Device* m_device = nullptr;                                      ///< 借用
        ID3D12CommandQueue* m_queue = nullptr;                                 ///< 直接のキュー（借用。後処理のリストを出す）
        ID3D12CommandQueue* m_copyQueue = nullptr;                             ///< 写しのキュー（借用。写しのリストを出す）
        GpuFence* m_fence = nullptr;                                           ///< 直接のフェンス（借用。CPU が待つ）
        GpuFence m_copyFence;                                                  ///< 写しのフェンス（自分の物。写しのキューに Signal し、直接のキューが GPU 側で待つ）
        Microsoft::WRL::ComPtr<ID3D12CommandAllocator> m_commandAllocator;     ///< 後処理（DIRECT）
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> m_commandList;       ///< 後処理（DIRECT）
        Microsoft::WRL::ComPtr<ID3D12CommandAllocator> m_copyCommandAllocator; ///< 写し（COPY）
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> m_copyCommandList;   ///< 写し（COPY）
        std::vector<StagingBuffer> m_stagingBuffers;                           ///< End まで持つアップロードヒープのバッファ
        bool m_isOpen = false;
        bool m_hasRecorded = false;    ///< Begin から命令を積んだか（積む口が成功したか、リストを貸したら true。積んでいなければ End は出さずに閉じる。8e の ①）
        std::thread::id m_ownerThread; ///< Initialize を呼んだスレッド（Begin を許すのはこのスレッドだけ。読み込みは主のスレッドで行う決まり。7d の ③）
        bool m_isUnusable = false;     ///< End の Close の失敗の後に、リストを作り直せなかった（Begin が Error を出して false）
    };
} // namespace Engine
