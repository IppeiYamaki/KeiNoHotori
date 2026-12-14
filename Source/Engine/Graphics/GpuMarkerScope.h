#pragma once

#include "Engine/Graphics/GraphicsDevice.h"

namespace Engine {
    /// @brief 生きている間、GPU のマーカーの区切りを開く RAII の部品（コンストラクタで GraphicsDevice::BeginMarker、デストラクタで EndMarker）。
    /// @note  RenderDoc などのツールで、描画の区切りに名前が付く（ツールが付いていなくても、区切りの印はコマンドリストに積まれる。描画は変わらない）。Release にも置く（FW12-DBG-001）。
    ///        区切りを積むコマンドリストを受ける（7d の ③ から、フレームのリストは記録の束ごとに分かれる。パスは RenderContext::m_commandList を渡す）。
    ///        GraphicsDevice.h を include するので、このヘッダを include してよいのは Graphics/ と Render/ のヘッダと、ほかの層の .cpp だけ（FW12-ARC-002 の趣旨）。
    ///        一時オブジェクトで書くとすぐ閉じるので、名前を付けた変数で持つ（コンストラクタの [[nodiscard]] で、コンパイラーが知らせる）。
    class GpuMarkerScope final {
    public:
        /// @param device      区切りを付けるデバイス（借用。この部品より長く生きること）
        /// @param commandList 区切りを積むコマンドリスト（借用。開いている物。この部品より長く生きること）
        /// @param name        区切りの名前（0 終端のリテラル。借用。この部品より長く生きること）
        [[nodiscard]] GpuMarkerScope(GraphicsDevice& device, ID3D12GraphicsCommandList* commandList, const wchar_t* name) : m_device(device), m_commandList(commandList) {
            m_device.BeginMarker(m_commandList, name);
        }
        ~GpuMarkerScope() { m_device.EndMarker(m_commandList); }
        GpuMarkerScope(const GpuMarkerScope&) = delete;
        GpuMarkerScope& operator=(const GpuMarkerScope&) = delete;
        GpuMarkerScope(GpuMarkerScope&&) = delete;
        GpuMarkerScope& operator=(GpuMarkerScope&&) = delete;

    private:
        GraphicsDevice& m_device;
        ID3D12GraphicsCommandList* m_commandList;
    };
} // namespace Engine
