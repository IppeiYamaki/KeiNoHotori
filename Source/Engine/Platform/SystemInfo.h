#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace Engine {
    /// @brief 画面 1 つ（起動のときの機器の情報。9e4b）。
    struct DisplayInfo {
        int m_width = 0;                 ///< 画面の画素（今の表示の形）
        int m_height = 0;
        std::uint32_t m_refreshRate = 0; ///< リフレッシュ（Hz。取れなければ 0）
        std::uint32_t m_dpi = 96;        ///< 拡大率の DPI（96 で 100 %）
        bool m_isPrimary = false;        ///< 主の画面か
    };

    /// @brief 起動のときにログのファイルの頭に書く機器の情報（9e4b。memo09e の候補 9。別の PC の報告から、古いドライバーや内蔵の GPU を選んだことなどを探す）。
    /// @note  利用者の名前と、機器を特定する値（PC の名前、ドライブのシリアル番号）は持たない。
    struct SystemInfo {
        std::uint32_t m_osMajor = 0; ///< OS の版（RtlGetVersion。Windows 11 も 10.0 で、ビルドの番号で分かる）
        std::uint32_t m_osMinor = 0;
        std::uint32_t m_osBuild = 0;
        std::string m_architecture = "unknown";     ///< "x64"、"ARM64"、"x86"
        std::string m_cpuName = "unknown";          ///< CPU の名前（CPUID の拡張の名前）
        std::uint32_t m_logicalProcessorCount = 0;  ///< 論理のプロセッサの数（全部のグループ）
        std::uint64_t m_physicalMemoryBytes = 0;    ///< 物理のメモリ（バイト）
        std::vector<DisplayInfo> m_displays;        ///< 画面（主の画面が先頭）
    };

    /// @brief 機器の情報を集める（主のスレッド。プロセスを Per-Monitor V2 の DPI に対応させた後に呼ぶ。前に呼ぶと、画面の DPI が 96 に見える）。
    [[nodiscard]] SystemInfo QuerySystemInfo();

    /// @brief ログの行にする（"OS Windows 10.0.26300 (x64)"、"CPU ... (16 logical processors), memory 31.7 GiB"、"displays 2 (1920 x 1080 144 Hz 150 %, ...)"）。
    [[nodiscard]] std::vector<std::string> DescribeSystemInfo(const SystemInfo& info);
} // namespace Engine
