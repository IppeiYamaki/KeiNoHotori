#include "Engine/Platform/SystemInfo.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <format>

#include <Windows.h>
#include <ShellScalingApi.h>
#if defined(_M_X64) || defined(_M_IX86)
#include <intrin.h>
#endif

// 画面の拡大率（GetDpiForMonitor）。このファイルだけが使う
#pragma comment(lib, "Shcore.lib")

namespace Engine {
    namespace {
        /// @brief OS の版を RtlGetVersion で読む（GetVersionEx は、マニフェストに書いていない版を 6.2 と答えるので使わない）。
        void QueryOsVersion(SystemInfo& info) {
            using RtlGetVersionFunction = LONG(WINAPI*)(RTL_OSVERSIONINFOW*);
            const HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
            if (ntdll == nullptr) {
                return;
            }
            // GetProcAddress が返す形の決まっていない関数のポインターを、宣言の型に替える（MediaFoundationDecoder.cpp と同じ形）
            const auto rtlGetVersion = reinterpret_cast<RtlGetVersionFunction>(reinterpret_cast<void*>(::GetProcAddress(ntdll, "RtlGetVersion")));
            if (rtlGetVersion == nullptr) {
                return;
            }
            RTL_OSVERSIONINFOW version{};
            version.dwOSVersionInfoSize = sizeof(version);
            if (rtlGetVersion(&version) == 0) {
                info.m_osMajor = version.dwMajorVersion;
                info.m_osMinor = version.dwMinorVersion;
                info.m_osBuild = version.dwBuildNumber;
            }
        }

        [[nodiscard]] std::string QueryArchitecture() {
            SYSTEM_INFO systemInfo{};
            ::GetNativeSystemInfo(&systemInfo);
            switch (systemInfo.wProcessorArchitecture) {
            case PROCESSOR_ARCHITECTURE_AMD64: return "x64";
            case PROCESSOR_ARCHITECTURE_ARM64: return "ARM64";
            case PROCESSOR_ARCHITECTURE_INTEL: return "x86";
            default: return "unknown";
            }
        }

        /// @brief CPU の名前（CPUID の 0x80000002〜4。48 字の ASCII）。前後の空白は外す。
        [[nodiscard]] std::string QueryCpuName() {
#if defined(_M_X64) || defined(_M_IX86)
            std::array<int, 4> registers{};
            __cpuid(registers.data(), static_cast<int>(0x80000000u));
            if (static_cast<unsigned int>(registers[0]) < 0x80000004u) {
                return "unknown";
            }
            std::array<char, 49> name{};
            for (int part = 0; part < 3; ++part) {
                __cpuid(registers.data(), static_cast<int>(0x80000002u + static_cast<unsigned int>(part)));
                std::memcpy(name.data() + part * 16, registers.data(), 16);
            }
            std::string text(name.data());
            const std::size_t first = text.find_first_not_of(' ');
            const std::size_t last = text.find_last_not_of(' ');
            return first == std::string::npos ? std::string("unknown") : text.substr(first, last - first + 1);
#else
            return "unknown";
#endif
        }

        /// @brief EnumDisplayMonitors の 1 つの画面（大きさとリフレッシュは今の表示の形、DPI は拡大率の物）。
        BOOL CALLBACK AddDisplay(HMONITOR monitor, [[maybe_unused]] HDC context, [[maybe_unused]] LPRECT rect, LPARAM userData) {
            auto& displays = *reinterpret_cast<std::vector<DisplayInfo>*>(userData);
            MONITORINFOEXW monitorInfo{};
            monitorInfo.cbSize = sizeof(monitorInfo);
            if (::GetMonitorInfoW(monitor, &monitorInfo) == FALSE) {
                return TRUE;
            }
            DisplayInfo display;
            display.m_width = monitorInfo.rcMonitor.right - monitorInfo.rcMonitor.left;
            display.m_height = monitorInfo.rcMonitor.bottom - monitorInfo.rcMonitor.top;
            display.m_isPrimary = (monitorInfo.dwFlags & MONITORINFOF_PRIMARY) != 0;
            DEVMODEW mode{};
            mode.dmSize = sizeof(mode);
            if (::EnumDisplaySettingsW(monitorInfo.szDevice, ENUM_CURRENT_SETTINGS, &mode) != FALSE) {
                display.m_width = static_cast<int>(mode.dmPelsWidth);
                display.m_height = static_cast<int>(mode.dmPelsHeight);
                // 0 と 1 は「機器の既定」の印で、値ではない
                display.m_refreshRate = mode.dmDisplayFrequency > 1 ? mode.dmDisplayFrequency : 0;
            }
            UINT dpiX = 0;
            UINT dpiY = 0;
            if (SUCCEEDED(::GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY)) && dpiX > 0) {
                display.m_dpi = dpiX;
            }
            displays.push_back(display);
            return TRUE;
        }
    } // namespace

    SystemInfo QuerySystemInfo() {
        SystemInfo info;
        QueryOsVersion(info);
        info.m_architecture = QueryArchitecture();
        info.m_cpuName = QueryCpuName();
        info.m_logicalProcessorCount = ::GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
        MEMORYSTATUSEX memory{};
        memory.dwLength = sizeof(memory);
        if (::GlobalMemoryStatusEx(&memory) != FALSE) {
            info.m_physicalMemoryBytes = memory.ullTotalPhys;
        }
        (void)::EnumDisplayMonitors(nullptr, nullptr, &AddDisplay, reinterpret_cast<LPARAM>(&info.m_displays));
        // 主の画面を先頭に（ほかは EnumDisplayMonitors の順のまま）
        std::stable_partition(info.m_displays.begin(), info.m_displays.end(), [](const DisplayInfo& display) { return display.m_isPrimary; });
        return info;
    }

    std::vector<std::string> DescribeSystemInfo(const SystemInfo& info) {
        std::vector<std::string> lines;
        lines.push_back(std::format("OS Windows {}.{}.{} ({})", info.m_osMajor, info.m_osMinor, info.m_osBuild, info.m_architecture));
        const double memoryGiB = static_cast<double>(info.m_physicalMemoryBytes) / static_cast<double>(1ull << 30);
        lines.push_back(std::format("CPU {} ({} logical processors), memory {:.1f} GiB", info.m_cpuName, info.m_logicalProcessorCount, memoryGiB));
        std::string displays = std::format("displays {}", info.m_displays.size());
        for (std::size_t index = 0; index < info.m_displays.size(); ++index) {
            const DisplayInfo& display = info.m_displays[index];
            displays += index == 0 ? " (" : ", ";
            displays += std::format("{} x {}", display.m_width, display.m_height);
            if (display.m_refreshRate > 0) {
                displays += std::format(" {} Hz", display.m_refreshRate);
            }
            displays += std::format(" {} %", static_cast<int>(std::lround(static_cast<double>(display.m_dpi) * 100.0 / 96.0)));
        }
        if (!info.m_displays.empty()) {
            displays += ")";
        }
        lines.push_back(std::move(displays));
        return lines;
    }
} // namespace Engine
