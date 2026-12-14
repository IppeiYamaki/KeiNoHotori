#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <thread>
#include <vector>

#include "Engine/Graphics/GpuBufferDesc.h"
#include "Engine/Graphics/GpuReadbackTicket.h"

// このヘッダは D3D12 と Windows のヘッダを読まない（Game の Component のヘッダと Tests12 が include する。GpuBuffer と GpuReadback は前方宣言で持つ）。
// 枡の番号を取る Game の .cpp は GpuBuffer.h を読む（<d3d12.h> が間接に入る。.cpp への間接の include は FW12-ARC-002 が許す）。

namespace Engine {
    class ComputeShader;
    class GpuBuffer;
    class GpuReadback;
    class GraphicsDevice;

    /// @brief 計算の資源の番号の数（b12。Render/ShaderConstants.h の kComputeIndexCount と同じ値。RenderSystem.cpp が static_assert で見る）。
    inline constexpr std::uint32_t kGpuComputeIndexCount = 16;
    /// @brief 計算の定数（b11）の大きさの上限（バイト。kMaxComputeConstantsBytes と同じ値）。
    inline constexpr std::size_t kGpuComputeMaxConstantsBytes = 8192;
    /// @brief 計算の定数の register の番号（b11。kComputeConstantsSlot と同じ値。CS の定数の cbuffer の大きさを、リフレクションの形から引くのに使う）。
    inline constexpr std::uint32_t kGpuComputeConstantsSlot = 11;
    /// @brief 標準の計算のルートシグネチャで、Engine の cbuffer が置いてある register の番号（b0 の FrameBuffer と b12 の ComputeIndexBuffer。kFrameBufferSlot と
    ///        kComputeIndicesSlot と同じ値。ComputeShader が、CS の cbuffer がここに重なっていないかを Debug で見る）。
    inline constexpr std::uint32_t kGpuComputeFrameConstantsSlot = 0;
    inline constexpr std::uint32_t kGpuComputeIndicesSlot = 12;
    /// @brief 群の数の、1 つの次元の上限（D3D12_CS_DISPATCH_MAX_THREAD_GROUPS_PER_DIMENSION と同じ値）。
    inline constexpr std::uint32_t kGpuComputeMaxGroupCount = 65535;
    /// @brief UploadRing から切り出すときの境界（バイト。UploadRing::kDefaultAlignment と同じ値。頼みが切り出す量を、この境界に切り上げて数える）。
    inline constexpr std::uint64_t kGpuComputeUploadAlignment = 256;

    /// @brief GpuCompute::Dispatch に渡す引数（9e4）。
    struct GpuComputeDispatch {
        std::shared_ptr<const ComputeShader> m_shader;                         ///< 流す計算シェーダー（AssetManager::LoadComputeShader の物）
        /// @brief b11 の定数（CS の cbuffer と同じ並び。kGpuComputeMaxConstantsBytes まで）。後ろは 256 の境界まで 0 で埋めて置く（空なら 0 を 256 バイト置く）。
        ///        CS の cbuffer より短い物は、Dispatch が断る（CS は cbuffer の大きさまで読む。大きさはリフレクションで分かるので、確かめるのは Debug の道具があるときだけ）。
        std::vector<std::byte> m_constants;
        std::array<std::uint32_t, kGpuComputeIndexCount> m_indices{};         ///< b12 の資源の番号（GpuBuffer::GetSrvIndex / GetUavIndex など。CS が GetComputeIndex で読む）
        /// @brief この計算が書くバッファ（UAV。UNORDERED_ACCESS へ移し、流した後に UAV のバリアを置く）。
        /// @note  CS が m_indices の番号で触る GpuBuffer は、全部を m_writeBuffers か m_readBuffers のどちらかに並べる。番号だけを置いて並べないと、Engine は
        ///        状態を移さず、UAV のバリアも置かない（書けてしまうが、同じ段の後の頼みの遷移の before が食い違う。前の頼みが書いた物なら、UAV の状態のまま読む）。
        ///        Bindless の読み書きはふつうのデバッグ層に見えないので、この誤りは GPU ベースの検証にしか出ない。
        std::vector<std::shared_ptr<GpuBuffer>> m_writeBuffers;
        std::vector<std::shared_ptr<GpuBuffer>> m_readBuffers;  ///< この計算が読むバッファ（SRV。読む状態へ明示に移す。書くバッファと重ねない。並べる決まりは m_writeBuffers の注）
        std::uint32_t m_groupCountX = 1;                        ///< 群の数（CS の [numthreads] で割った数。0 なら流さない。kGpuComputeMaxGroupCount まで）
        std::uint32_t m_groupCountY = 1;
        std::uint32_t m_groupCountZ = 1;
    };

    /// @brief GpuCompute::RequestReadback が返す札（0 は札なし）。
    struct GpuComputeReadbackHandle {
        std::uint64_t m_id = 0;

        [[nodiscard]] bool IsValid() const { return m_id != 0; }
    };

    /// @brief Game の計算シェーダーの口（9e4。Application が持ち、EngineServices::GetGpuCompute で Component に渡す）。Game は D3D12 の型を見ずに、
    ///        バッファを作り（CreateBuffer。その場で作る）、「写す・流す・読み戻す」の頼みを積む。Engine（RenderSystem）は、次に描くフレームの前の束（kPreSlot）で、
    ///        頼みの順に直接のキューへ記録する（計算のキューは使わない。内蔵の Intel でも動く）。
    /// @note  - 流す頼みは Component の Update で積む（Debug の停止の間は Update が呼ばれないので、積まれず、計算も止まる。FW12-DBG-004）。OnStart と
    ///          IGame::OnUpdate は停止の間にも呼ばれるので、そこで積んだ頼みは停止の間にも流れる。視点が 2 つ（Debug の Scene の窓）でも、1 フレームに 1 回だけ流す。
    ///        - バッファの状態の決まりは GpuBuffer の注のとおり（区切りの外では COMMON）。流す計算が書く・読むバッファを、全部 m_writeBuffers / m_readBuffers に書く
    ///          （Engine が明示に移し、計算の段の終わりに COMMON へ戻す）。描画のシェーダーは、その後の束で COMMON のまま読める（Material の g_custom に SRV の番号を置く）。
    ///        - 頼みが UploadRing から切り出す量（Upload の中身と Dispatch の定数。256 の境界に切り上げて数える）は、ためた分の和を 1 フレームの予算
    ///          （GetUploadBudgetBytes。区画の 1 / kUploadBudgetDivisor）までにする。超える頼みは断る（描画の定数の分を残すため。FW12-GPU-004）。
    ///          大きい中身は CreateBuffer の初めの中身（フレームの外の写し）で渡すか、フレームに分けて写す。
    ///        - 描けなかったフレーム（FrameCB を書けないときなど）と、ためた量が区画の残りに入らないフレーム（ほかの物が先に多く切り出したとき）は、頼みを全部
    ///          次の描くフレームに持ち越す（順は変えない。持ち越したフレームの描画は、1 フレーム前の中身を読む）。頼みの数が kMaxCommandCount を超えるか、
    ///          量が予算を超えたら、新しい頼みを断る（Warn は、溢れてから次に記録されるまでに 1 回だけ）。
    ///        - 読み戻しは 3 段の札（FW12-GPU-006）。PollReadback は待たない（結果は数フレーム後）。札は GpuReadback::kMaxPendingCount（64）個まで。
    ///        主のスレッドだけで使う（Initialize を呼んだスレッド。アサート）。
    class GpuCompute final {
    public:
        /// @brief ためる頼みの数の上限（超えた頼みは断る。Warn は、溢れてから次に記録されるまでに 1 回だけ）。
        static constexpr std::size_t kMaxCommandCount = 1024;
        /// @brief ためた頼みが UploadRing から切り出す量の予算を決める割り算（予算は、1 フレームの区画の大きさ / この数。4 MiB の区画なら 1 MiB）。
        static constexpr std::uint64_t kUploadBudgetDivisor = 4;

        GpuCompute();  ///< .cpp で定める（読み戻しの部品を前方宣言で指して持つので、作ると壊すの両方を GpuReadback が見える所に置く）
        ~GpuCompute(); ///< Finalize を呼ぶ（CPP-OWN-004）
        GpuCompute(const GpuCompute&) = delete;
        GpuCompute& operator=(const GpuCompute&) = delete;

        /// @brief デバイスを覚える（借用。この口より長く生きること）。呼んだスレッドを主のスレッドとして覚え、1 フレームの予算を UploadRing の区画から決める。
        void Initialize(GraphicsDevice& device);

        /// @brief ためた頼みと読み戻しを捨てる。何度呼んでもよい。
        void Finalize();

        /// @brief バッファを作る（GpuBuffer::Create。その場で作る。フレームの外、主のスレッド。初めの中身があれば GPU を 1 回待つので、OnStart などで呼ぶ）。
        /// @return 作れなければ Error を出して nullptr
        [[nodiscard]] std::shared_ptr<GpuBuffer> CreateBuffer(const GpuBufferDesc& desc, std::span<const std::byte> initialData = {});

        /// @brief bytes を buffer の offset バイト目から写す頼みを積む（次の描くフレームの頭で、UploadRing から写す）。
        /// @return 範囲の外か、1 回の写しが 1 フレームの予算（GetUploadBudgetBytes）を超えるなら Error を出して false。頼みが多すぎるか、ためた量が予算を超えるなら
        ///         false（Warn は溢れの間に 1 回）
        [[nodiscard]] bool Upload(const std::shared_ptr<GpuBuffer>& buffer, std::span<const std::byte> bytes, std::uint64_t offset = 0);

        /// @brief 計算を流す頼みを積む。
        /// @return 読み込んでいない CS、定数が 8192 バイトを超えるか CS の cbuffer より短い（Debug の道具があるときだけ分かる）、群の数が kGpuComputeMaxGroupCount を
        ///         超える、書くバッファが UAV を許さないか読むバッファと重なるときは Error を出して false。頼みが多すぎるか、ためた量が予算を超えるなら false
        ///         （Warn は溢れの間に 1 回）
        [[nodiscard]] bool Dispatch(GpuComputeDispatch dispatch);

        /// @brief buffer の全体を読み戻す頼みを積み、札を返す（頼みが多すぎれば札なし。Warn は溢れの間に 1 回）。
        [[nodiscard]] GpuComputeReadbackHandle RequestReadback(const std::shared_ptr<GpuBuffer>& buffer);

        /// @brief 札の中身を読む（待たない。GpuReadback::Poll と同じ。済んでいれば outBytes に写して Ready。まだ記録していない札も Pending）。
        ///        Lost のうち、デバイスが落ちたための物は IsDeviceLost で見分ける（落ちた Error は GraphicsDevice が出すので、呼ぶ側は重ねて Error を出さない）。
        /// @note  「待ち・済み・失った」の 3 つを返すので、bool か optional を返す Try の名前（CPP-VOC-015）にしない。写す先は呼ぶ側が持つ（CPP-NAM-015 の out）。
        [[nodiscard]] GpuReadbackStatus PollReadback(const GpuComputeReadbackHandle& handle, std::span<std::byte> outBytes);

        /// @brief 札を読まずに捨てる（札なしと、知らない札は何もしない）。
        void DiscardReadback(const GpuComputeReadbackHandle& handle);

        /// @brief デバイスが落ちたか（GraphicsDevice::IsDeviceLost。PollReadback が Lost を返した訳を見分けるのに使う。落ちた後は Application が周回を抜ける）。
        [[nodiscard]] bool IsDeviceLost() const;

        /// @brief ためた頼みの数（まだ記録していない物）。
        [[nodiscard]] std::size_t GetPendingCommandCount() const { return m_commands.size(); }

        /// @brief ためた頼みが UploadRing から切り出す量（バイト。256 の境界に切り上げて数えた和。RenderSystem が、記録する前に区画の残りと比べる）。
        [[nodiscard]] std::uint64_t GetPendingUploadBytes() const { return m_pendingUploadBytes; }

        /// @brief ためた頼みが UploadRing から切り出す量の、1 フレームの予算（バイト。Initialize が決める。その前は 0）。
        [[nodiscard]] std::uint64_t GetUploadBudgetBytes() const { return m_uploadBudgetBytes; }

        /// @brief 頼みの 1 つ（RenderSystem が記録に使う。Game は直に作らない）。
        struct Command {
            enum class Kind : std::uint8_t { Upload, Dispatch, Readback };
            Kind m_kind = Kind::Dispatch;
            std::shared_ptr<GpuBuffer> m_buffer;   ///< Upload と Readback の相手
            std::vector<std::byte> m_bytes;        ///< Upload の中身
            std::uint64_t m_offset = 0;            ///< Upload の写す先の頭
            GpuComputeDispatch m_dispatch;         ///< Dispatch の引数
            std::uint64_t m_readbackId = 0;        ///< Readback の札の番号
        };

        /// @brief ためた頼みを取り出す（RenderSystem が、記録する前の束で呼ぶ。中身は空になり、ためた量も 0 に戻る）。
        [[nodiscard]] std::vector<Command> TakeCommands();

        /// @brief Readback の頼みを記録した後に、RenderSystem が札を結ぶ（readbackId の札の中身は ticket で読む）。
        void BindReadbackTicket(std::uint64_t readbackId, const GpuReadbackTicket& ticket);

        /// @brief 読み戻しの部品（RenderSystem が Readback の頼みを記録するのに使う。Initialize の後だけ）。
        [[nodiscard]] GpuReadback& GetReadback();

    private:
        /// @brief 頼みを足せるか（数の上限と、UploadRing から切り出す量の予算。超えたら false。Warn は、溢れてから次に記録されるまでに 1 回だけ出す）。
        /// @param uploadBytes 足す頼みが UploadRing から切り出す量（256 の境界に切り上げた数。Readback は 0）
        [[nodiscard]] bool CanPush(std::uint64_t uploadBytes);

        /// @brief Initialize を呼んだスレッドか（Initialize の前は true。Tests12 が、デバイスなしで頼みの確かめだけを呼ぶため）。
        [[nodiscard]] bool IsOnOwnerThread() const;

        /// @brief 札の番号と、記録した後の GpuReadback の札。
        struct ReadbackRequest {
            std::uint64_t m_id = 0;
            GpuReadbackTicket m_ticket; ///< 記録する前は札なし
        };

        GraphicsDevice* m_device = nullptr;      ///< 借用
        std::thread::id m_ownerThread;           ///< Initialize を呼んだスレッド（主のスレッド。頼みの列を触るのはこのスレッドだけ）
        std::vector<Command> m_commands;         ///< まだ記録していない頼み（積んだ順）
        std::uint64_t m_pendingUploadBytes = 0;  ///< m_commands が UploadRing から切り出す量の和（256 の境界に切り上げた数）
        std::uint64_t m_uploadBudgetBytes = 0;   ///< m_pendingUploadBytes の上限（UploadRing の 1 フレームの区画 / kUploadBudgetDivisor）
        std::unique_ptr<GpuReadback> m_readback; ///< 読み戻しの部品（Initialize で作る。D3D12 の型を持つので、ヘッダを軽くするために指して持つ）
        std::vector<ReadbackRequest> m_readbackRequests; ///< 読み戻しの札（読み終えるか捨てるまで）
        std::uint64_t m_nextReadbackId = 1;
        bool m_hasWarnedFull = false; ///< 溢れの Warn を出したか（TakeCommands で戻す）
    };
} // namespace Engine
