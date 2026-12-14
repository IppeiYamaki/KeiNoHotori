#pragma once

#include <cstdint>

namespace Engine {
    /// @brief 物の表を GPU Upload Heap（D3D12_HEAP_TYPE_GPU_UPLOAD）に置くかの状態（Backlog 15。VRAM の窓に出す）。
    enum class GpuUploadHeapState : std::uint8_t {
        Off,         ///< 設定で切ってある（settings.json の graphics.gpuUploadHeap が偽。今のアップロードのリングだけを使う）
        Unsupported, ///< 設定は真だが、GPU か OS が対応していない（D3D12_FEATURE_D3D12_OPTIONS16::GPUUploadHeapSupported が偽。Resizable BAR が要る）
        Failed,      ///< 設定は真で対応しているが、2 本目のリングか SRV を作れなかった（今のリングで動く）
        Active,      ///< 物の表を GPU Upload Heap のリングから切り出している
    };

    /// @brief 設定・対応・作れたかから状態を決める（GraphicsDevice::Initialize が使う。D3D12 に触れない）。
    [[nodiscard]] constexpr GpuUploadHeapState ChooseGpuUploadHeapState(bool isRequested, bool isSupported, bool isCreated) {
        if (!isRequested) {
            return GpuUploadHeapState::Off;
        }
        if (!isSupported) {
            return GpuUploadHeapState::Unsupported;
        }
        return isCreated ? GpuUploadHeapState::Active : GpuUploadHeapState::Failed;
    }

    /// @brief ログの文に出す名前（英語）。
    [[nodiscard]] constexpr const char* GetGpuUploadHeapStateName(GpuUploadHeapState state) {
        switch (state) {
        case GpuUploadHeapState::Off:
            return "off";
        case GpuUploadHeapState::Unsupported:
            return "not supported";
        case GpuUploadHeapState::Failed:
            return "failed";
        case GpuUploadHeapState::Active:
            return "on";
        }
        return "?";
    }
} // namespace Engine
