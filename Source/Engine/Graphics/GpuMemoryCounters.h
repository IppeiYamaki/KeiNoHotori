#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include <unknwn.h>
#include <wrl/client.h>

namespace Engine {
    /// @brief GPU のメモリーの見積もりの種類（VRAM の窓の表の行。Backlog 13）。
    enum class GpuMemoryCategory : std::uint8_t {
        BackBuffer,            ///< スワップチェーンの裏のバッファと、GraphicsDevice の深度バッファ
        RenderTarget,          ///< 描画先（RenderTarget の色と深度、AO の中間）
        Texture,               ///< 絵（Texture）
        EnvironmentMap,        ///< 環境マップ（キューブと球面調和）
        Buffer,                ///< バッファ（メッシュの頂点と添字、GpuBuffer）
        AccelerationStructure, ///< レイトレーシングの加速構造と、その作業の領域
        ComputeTexture,        ///< 計算のテクスチャ（ComputeTexture）
        Upload,                ///< アップロード（リング、読み込みの一時の写し、シェーダーの表）
        Readback,              ///< 読み戻しとタイムスタンプのクエリの結果
        Other,                 ///< ほか
        Count,
    };

    /// @brief 種類の数。
    inline constexpr std::size_t kGpuMemoryCategoryCount = static_cast<std::size_t>(GpuMemoryCategory::Count);

    /// @brief どちらのメモリーに数えるか（DXGI の DXGI_MEMORY_SEGMENT_GROUP と同じ分け方）。
    /// @note  DEFAULT のヒープはローカル（GPU の VRAM）、UPLOAD と READBACK は非ローカル（共有のメモリー）。内蔵 GPU（UMA）では全部ローカル。
    enum class GpuMemoryPool : std::uint8_t {
        Local,
        NonLocal,
        Count,
    };

    /// @brief メモリーの分けの数。
    inline constexpr std::size_t kGpuMemoryPoolCount = static_cast<std::size_t>(GpuMemoryPool::Count);

    /// @brief 1 つの枡の量（今の大きさ、数、最大の大きさ）。
    struct GpuMemoryAmount {
        std::uint64_t m_bytes = 0;     ///< 今の大きさ（バイト）
        std::uint64_t m_count = 0;     ///< 今の数
        std::uint64_t m_peakBytes = 0; ///< 起動後か ResetPeaks の後の最大の大きさ（バイト）
    };

    /// @brief ある時の見積もりの写し（TakeSnapshot が返す。読む側はこれだけを見る）。
    struct GpuMemorySnapshot {
        std::array<std::array<GpuMemoryAmount, kGpuMemoryPoolCount>, kGpuMemoryCategoryCount> m_categories{}; ///< 種類 × 分け
        std::array<GpuMemoryAmount, kGpuMemoryPoolCount> m_totals{};                                         ///< 分けごとの合計（最大は合計の最大）

        /// @brief 種類の量（両方の分けの和。最大は分けごとの最大の和で、同じ時に重なったとは限らない）。
        [[nodiscard]] GpuMemoryAmount GetCategoryTotal(GpuMemoryCategory category) const;
    };

    /// @brief GPU のメモリーの見積もりの数（種類 × 分けごとの atomic。どのスレッドから足し引きしてもよい）。
    /// @note  資源を作った所が GpuMemoryTracker の TrackGpuMemory で足し、資源が本当に消えた時に見張り（CreateGpuMemoryTag）が引く。
    class GpuMemoryCounters final {
    public:
        GpuMemoryCounters() = default;
        GpuMemoryCounters(const GpuMemoryCounters&) = delete;
        GpuMemoryCounters& operator=(const GpuMemoryCounters&) = delete;

        /// @brief 1 つ足す。
        void Add(GpuMemoryCategory category, GpuMemoryPool pool, std::uint64_t bytes);

        /// @brief 1 つ引く（Add と同じ値で呼ぶ。0 より下にはしない）。
        void Remove(GpuMemoryCategory category, GpuMemoryPool pool, std::uint64_t bytes);

        /// @brief 今の値を写す（数の間で少しずれることがある。表示用）。
        [[nodiscard]] GpuMemorySnapshot TakeSnapshot() const;

        /// @brief 最大を今の値に戻す。
        void ResetPeaks();

    private:
        struct Cell {
            std::atomic<std::uint64_t> m_bytes{ 0 };
            std::atomic<std::uint64_t> m_count{ 0 };
            std::atomic<std::uint64_t> m_peakBytes{ 0 };
        };

        std::array<std::array<Cell, kGpuMemoryPoolCount>, kGpuMemoryCategoryCount> m_cells; ///< 種類 × 分け
        std::array<Cell, kGpuMemoryPoolCount> m_totals;                                     ///< 分けごとの合計
    };

    /// @brief プロセスに 1 つの見積もりの数（見張りが共有で持つので、GraphicsDevice より後に資源が消えても安全）。
    [[nodiscard]] const std::shared_ptr<GpuMemoryCounters>& GetGpuMemoryCounters();

    /// @brief 見張りを作る（作った時に counters に足し、最後の参照が手放された時に引く COM の物）。資源の私的なデータ（SetPrivateDataInterface）に付ける。
    [[nodiscard]] Microsoft::WRL::ComPtr<IUnknown> CreateGpuMemoryTag(std::shared_ptr<GpuMemoryCounters> counters, GpuMemoryCategory category, GpuMemoryPool pool,
        std::uint64_t bytes);

    /// @brief 見張りの大きさ（tag は CreateGpuMemoryTag が作った物だけ。nullptr は 0）。
    [[nodiscard]] std::uint64_t GetGpuMemoryTagBytes(IUnknown* tag);

    /// @brief DXGI の 1 つの分けの値（IDXGIAdapter3::QueryVideoMemoryInfo。バイト）。
    struct VideoMemorySegmentInfo {
        std::uint64_t m_budget = 0;             ///< OS が勧める使用の上限（予算）
        std::uint64_t m_currentUsage = 0;       ///< このプロセスの今の使用
        std::uint64_t m_currentReservation = 0; ///< このプロセスの予約
    };

    /// @brief DXGI のメモリーの値（GraphicsDevice::QueryVideoMemory が返す）。
    struct VideoMemoryInfo {
        bool m_isAvailable = false;        ///< 取れたか（false なら値は 0）
        VideoMemorySegmentInfo m_local;    ///< ローカル（GPU の VRAM）
        VideoMemorySegmentInfo m_nonLocal; ///< 非ローカル（共有のメモリー）
    };

    /// @brief 遅延解放の列の今の値と最大（GraphicsDevice::GetDeferredReleaseStats が返す）。
    struct DeferredReleaseStats {
        std::size_t m_count = 0;       ///< 待っている数
        std::uint64_t m_bytes = 0;     ///< 待っている物の見積もりの大きさ（バイト）
        std::size_t m_peakCount = 0;   ///< 数の最大
        std::uint64_t m_peakBytes = 0; ///< 大きさの最大（バイト）
    };

    /// @brief OS の値と見積もりの関係（VRAM の窓の下の判定）。
    enum class GpuMemoryGap : std::uint8_t {
        Consistent,        ///< 見積もり ≦ OS の使用（差はドライバー・ImGui・ほかの分）
        EstimateExceedsOs, ///< 見積もり > OS の使用（数え方の誤りの疑い）
        OsUnavailable,     ///< OS の値が取れない（見積もりだけ）
    };

    /// @brief OS の使用（取れなければ std::nullopt）と見積もりを比べる。
    [[nodiscard]] GpuMemoryGap EvaluateGpuMemoryGap(std::optional<std::uint64_t> osUsageBytes, std::uint64_t estimateBytes);

    /// @brief バイトを MB（1024 × 1024）の文に（小数 1 桁。例: "12.5 MB"）。
    [[nodiscard]] std::string FormatGpuMemoryMegabytes(std::uint64_t bytes);

    /// @brief VRAM の 1 行（ファイルのログに書く。LT の check_v13.sh が読む形。Backlog 13）。
    /// @param when 書く時の名前（"before-switch"、"after-switch"、"after-fence" など。空白を含めない）
    /// @note  形: `VRAM [<when>] estimate local=<B> nonlocal=<B> count=<N> deferred=<N>/<B> os=<local の使用>/<local の予算>,<非ローカルの使用>/<非ローカルの予算>`。
    ///        大きさはバイトの整数。OS の値が取れなければ `os=none`。
    [[nodiscard]] std::string FormatGpuMemoryLogLine(std::string_view when, const GpuMemorySnapshot& snapshot, const DeferredReleaseStats& deferred,
        const VideoMemoryInfo& videoMemory);
} // namespace Engine
