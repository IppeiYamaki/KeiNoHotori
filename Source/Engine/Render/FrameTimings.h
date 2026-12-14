#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Engine {
    /// @brief 直近の窓（kWindowSize フレーム）の値の平均と最大と、最後の値（描画の時間の 1 つの区切りの、CPU か GPU の分）。
    class RollingTimingStat final {
    public:
        /// @brief 窓の大きさ（フレームの数。60 fps なら 1 秒）。
        static constexpr std::size_t kWindowSize = 60;

        /// @brief 値を 1 つ足す（窓がいっぱいなら、一番古い値を捨てる）。
        void Push(double value);

        /// @brief 空にする。
        void Clear();

        /// @brief 値が 1 つでもあるか。
        [[nodiscard]] bool HasValue() const { return m_count > 0; }

        /// @brief 最後に足した値（無ければ 0）。
        [[nodiscard]] double GetLast() const { return m_last; }

        /// @brief 窓の中の平均（無ければ 0）。
        [[nodiscard]] double GetAverage() const;

        /// @brief 窓の中の最大（無ければ 0）。
        [[nodiscard]] double GetMax() const;

        /// @brief 窓の中の値の数（kWindowSize まで）。
        [[nodiscard]] std::size_t GetCount() const { return m_count; }

    private:
        std::array<double, kWindowSize> m_values{}; ///< 窓（m_next の位置に次を書く）
        std::size_t m_next = 0;
        std::size_t m_count = 0;
        double m_last = 0.0;
    };

    /// @brief 区切り 1 つの CPU の時間の値（名前と ms。記録の束ごとにためて、全部の束がそろってから FrameTimings に足す。7d の ③）。
    struct FrameTimingSample {
        const wchar_t* m_name = nullptr; ///< 区切りの名前（0 終端のリテラル。借用）
        double m_milliseconds = 0.0;
    };

    /// @brief 描画の時間の 1 つの区切り（名前と、CPU の記録の時間と、GPU の時間）。
    struct FrameTimingSection {
        std::wstring m_wideName;             ///< 区切りの名前（鍵。GPU のマーカーの名前と同じリテラルの文字）
        std::string m_name;                  ///< 区切りの名前（表示用の UTF-8）
        RollingTimingStat m_cpu;             ///< CPU の時間（ms。そのフレームの値。描画の区切りは記録の時間、World の段（DOD-1 の ①）は更新の時間）
        RollingTimingStat m_gpu;             ///< GPU の時間（ms。同じ番号の組を最後に使ったフレームの同じ区切りの値）
        double m_runCpuSum = 0.0;            ///< 走らせた間の CPU の合計（最初の FrameTimings::kWarmUpFrames を除く。終了時の 1 行用）
        std::uint64_t m_runCpuCount = 0;     ///< 同じく、足した数
        double m_runGpuSum = 0.0;            ///< 走らせた間の GPU の合計（同じ）
        std::uint64_t m_runGpuCount = 0;     ///< 同じく、足した数
        bool m_hasCpuValueThisFrame = false; ///< このフレームに CPU の値を足したか（EndFrame が走らせた間の合計に足して消す）
        bool m_hasGpuValueThisFrame = false; ///< このフレームに GPU の値を足したか（同じ）
    };

    /// @brief 描画の時間（区切りごとの CPU の記録の時間と GPU の時間。RenderSystem が毎フレーム足し、見本の GameMain が「デバッグ」の窓に出す。7d）。
    /// @note  D3D12 に触れない集計だけ（Tests12 で確かめる）。区切りは最初に足した順に並び、CPU と GPU は同じ名前で 1 つの区切りにまとまる。
    ///        CPU の値はそのフレーム、GPU の値は同じ番号の組を最後に使ったフレーム（GraphicsDevice::kFrameCount フレーム前）の値で、同じ区切りの名前で足す
    ///        （GPU の時間はタイムスタンプの読み戻しなので、同じフレームでは読めない。FW12-GPU-006 の 3 段）。平均と最大は直近 RollingTimingStat::kWindowSize
    ///        フレーム。走らせた間の平均（DescribeRunAverages。終了時に 1 行で出す）は、最初の kWarmUpFrames（読み込みと PSO の作成で重い）を除く。
    class FrameTimings final {
    public:
        /// @brief 走らせた間の平均に入れない、最初のフレームの数。
        static constexpr std::uint64_t kWarmUpFrames = 60;

        /// @brief 区切りの CPU の記録の時間を、このフレームの値として足す（同じ名前の区切りが無ければ作る）。
        /// @param name         区切りの名前（GPU のマーカーと同じ文字）
        /// @param milliseconds 時間（ms）
        void AddCpu(std::wstring_view name, double milliseconds);

        /// @brief 区切りの CPU の記録の時間を、まとめて足す（記録の束ごとにためた列。名前の無い物は飛ばす）。
        void AddCpu(std::span<const FrameTimingSample> samples);

        /// @brief 区切りの GPU の時間を足す（同じ名前の区切りが無ければ作る）。
        void AddGpu(std::wstring_view name, double milliseconds);

        /// @brief フレームの終わりに呼ぶ（フレームの数を進め、このフレームに足した値を走らせた間の合計に入れる）。
        void EndFrame();

        /// @brief 区切り（最初に足した順）。
        [[nodiscard]] std::span<const FrameTimingSection> GetSections() const { return m_sections; }

        /// @brief EndFrame を呼んだ数。
        [[nodiscard]] std::uint64_t GetFrameCount() const { return m_frameCount; }

        /// @brief 走らせた間の平均（最初の kWarmUpFrames を除く）を、ログの 1 行の英文にする（1 フレームも無ければ空の文字列。kWarmUpFrames 以下なら、
        ///        フレームの数だけの 1 行）。
        [[nodiscard]] std::string DescribeRunAverages() const;

        /// @brief 全部消す。
        void Clear();

    private:
        /// @brief 名前の区切りを返す（無ければ末尾に作る）。
        [[nodiscard]] FrameTimingSection& FindOrAddSection(std::wstring_view name);

        std::vector<FrameTimingSection> m_sections;
        std::uint64_t m_frameCount = 0;
    };
} // namespace Engine
