#include "Engine/Graphics/RenderTarget.h"

#include <format>
#include <optional>

#include "ThirdParty/DirectX-Headers/include/directx/d3dx12.h"

#include "Engine/Graphics/GpuMemoryTracker.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief 色の形式ごとの、資源と RTV と SRV の形式（どれも同じ形式で作る）。
        [[nodiscard]] DXGI_FORMAT ToColorFormat(RenderTargetColorFormat format) {
            switch (format) {
            case RenderTargetColorFormat::Rgba8Unorm:
                return DXGI_FORMAT_R8G8B8A8_UNORM;
            case RenderTargetColorFormat::Rgba16Float:
                return DXGI_FORMAT_R16G16B16A16_FLOAT;
            case RenderTargetColorFormat::Rg16Float:
                return DXGI_FORMAT_R16G16_FLOAT;
            case RenderTargetColorFormat::R32Uint:
                return DXGI_FORMAT_R32_UINT;
            case RenderTargetColorFormat::None:
                break;
            }
            return DXGI_FORMAT_UNKNOWN;
        }

        /// @brief 深度の形式ごとの、資源（TYPELESS）、DSV、SRV の形式。
        struct DepthFormats {
            DXGI_FORMAT m_resource = DXGI_FORMAT_UNKNOWN;
            DXGI_FORMAT m_depthStencilView = DXGI_FORMAT_UNKNOWN;
            DXGI_FORMAT m_shaderResourceView = DXGI_FORMAT_UNKNOWN;
            bool m_hasStencil = false;
        };

        [[nodiscard]] DepthFormats ToDepthFormats(RenderTargetDepthFormat format) {
            switch (format) {
            case RenderTargetDepthFormat::Depth24Stencil8:
                return { DXGI_FORMAT_R24G8_TYPELESS, DXGI_FORMAT_D24_UNORM_S8_UINT, DXGI_FORMAT_R24_UNORM_X8_TYPELESS, true };
            case RenderTargetDepthFormat::Depth32Float:
                return { DXGI_FORMAT_R32_TYPELESS, DXGI_FORMAT_D32_FLOAT, DXGI_FORMAT_R32_FLOAT, false };
            case RenderTargetDepthFormat::None:
                break;
            }
            return {};
        }

        /// @brief 大きさ（1〜16384）と形式（色と深度の両方が None でない）とサンプルの数（1、2、4、8 で、GPU が色と深度の形式で扱える数。表示用の SRV は 1 のときだけ）を
        ///        確かめる。だめなら Error を出して false。
        [[nodiscard]] bool ValidateDesc(const RenderTargetDesc& desc, const GraphicsDevice& device) {
            if (desc.m_width == 0 || desc.m_height == 0 || desc.m_width > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION || desc.m_height > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION) {
                ENGINE_LOG_ERROR(std::format("failed: render target size must be 1 to {} per side ({} x {}).", D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION, desc.m_width, desc.m_height));
                return false;
            }
            if (desc.m_colorFormat == RenderTargetColorFormat::None && desc.m_depthFormat == RenderTargetDepthFormat::None) {
                ENGINE_LOG_ERROR("failed: render target needs a color format or a depth format.");
                return false;
            }
            if (desc.m_sampleCount != 1 && desc.m_sampleCount != 2 && desc.m_sampleCount != 4 && desc.m_sampleCount != 8) {
                ENGINE_LOG_ERROR(std::format("failed: render target sample count must be 1, 2, 4 or 8 ({}).", desc.m_sampleCount));
                return false;
            }
            if (desc.m_sampleCount > 1) {
                // 多重サンプルの資源は ImGui の窓に出せない（ImGui は Texture2D で読む）
                if (desc.m_hasDisplayView) {
                    ENGINE_LOG_ERROR("failed: a multisampled render target cannot have a display view.");
                    return false;
                }
                // 深度は DSV の形式で問い合わせる（資源は TYPELESS で作るが、多重サンプルで扱えるかは描く形式で決まる）
                const DXGI_FORMAT colorFormat = ToColorFormat(desc.m_colorFormat);
                const DXGI_FORMAT depthFormat = ToDepthFormats(desc.m_depthFormat).m_depthStencilView;
                if ((colorFormat != DXGI_FORMAT_UNKNOWN && !device.IsMultisampleSupported(colorFormat, desc.m_sampleCount)) ||
                    (depthFormat != DXGI_FORMAT_UNKNOWN && !device.IsMultisampleSupported(depthFormat, desc.m_sampleCount))) {
                    ENGINE_LOG_ERROR(std::format("failed: the GPU does not support {}x multisampling for the render target formats (color {}, depth {}).", desc.m_sampleCount,
                        static_cast<int>(colorFormat), static_cast<int>(depthFormat)));
                    return false;
                }
            }
            return true;
        }
    } // namespace

    RenderTarget::~RenderTarget() { Destroy(); }

    bool RenderTarget::Create(GraphicsDevice& device, const RenderTargetDesc& desc, const wchar_t* name) {
        Destroy();
        if (!ValidateDesc(desc, device)) {
            return false;
        }
        m_device = &device;
        m_name = name != nullptr ? name : L"RenderTarget";
        if (!CreateResources(desc)) {
            Destroy();
            return false;
        }
        m_desc = desc;
        return true;
    }

    bool RenderTarget::Resize(GraphicsDevice& device, std::uint32_t width, std::uint32_t height) {
        ENGINE_ASSERT(IsCreated(), "RenderTarget::Resize is called before Create.");
        if (!IsCreated()) {
            return false;
        }
        ENGINE_ASSERT(&device == m_device, "RenderTarget::Resize is called with another device.");
        if (width == m_desc.m_width && height == m_desc.m_height) {
            return true;
        }
        RenderTargetDesc desc = m_desc;
        desc.m_width = width;
        desc.m_height = height;
        if (!ValidateDesc(desc, device)) {
            Destroy();
            return false;
        }
        // GPU がまだ前のフレームで読んでいるかもしれないので、資源は遅延解放の列へ、SRV の枡は返す予約へ渡し、新しい枡を借りる。
        // RTV と DSV の枡は記録の時に読まれ、ここはフレームの外なので、同じ枡に新しい資源のビューを書き直してよい
        ReleaseResources();
        if (!CreateResources(desc)) {
            Destroy();
            return false;
        }
        m_desc = desc;
        return true;
    }

    void RenderTarget::Destroy() {
        ReleaseResources();
        if (m_device != nullptr) {
            // RTV と DSV の枡は記録の時に読まれる（GPU は枡を読まない）ので、すぐに返してよい
            m_device->GetRtvAllocator().Free(m_rtv);
            m_device->GetDsvAllocator().Free(m_dsv);
        }
        m_rtv = DescriptorHandle{};
        m_dsv = DescriptorHandle{};
        m_device = nullptr;
        m_name.clear();
        m_desc = { 0, 0, RenderTargetColorFormat::None, RenderTargetDepthFormat::None };
    }

    void RenderTarget::Bind(ID3D12GraphicsCommandList* commandList) const {
        ENGINE_ASSERT(IsCreated(), "RenderTarget::Bind is called before Create.");
        if (!IsCreated()) {
            return;
        }
        // 色の無い的（影）は RTV を 0 枚置く（PSO の NumRenderTargets も 0 にする）
        const D3D12_CPU_DESCRIPTOR_HANDLE* const renderTargetView = m_rtv.IsValid() ? &m_rtv.m_cpu : nullptr;
        const D3D12_CPU_DESCRIPTOR_HANDLE* const depthStencilView = m_dsv.IsValid() ? &m_dsv.m_cpu : nullptr;
        commandList->OMSetRenderTargets(renderTargetView != nullptr ? 1 : 0, renderTargetView, FALSE, depthStencilView);
        const CD3DX12_VIEWPORT viewport(0.0f, 0.0f, static_cast<float>(m_desc.m_width), static_cast<float>(m_desc.m_height));
        commandList->RSSetViewports(1, &viewport);
        // D3D12 ではシザーのテストがいつも有効で、Viewport を替えてもシザーは替わらない（裏のバッファの大きさのシザーのままだと、窓より大きい的の外が切れる）
        const CD3DX12_RECT scissor(0, 0, static_cast<LONG>(m_desc.m_width), static_cast<LONG>(m_desc.m_height));
        commandList->RSSetScissorRects(1, &scissor);
    }

    void RenderTarget::BindColorOnly(ID3D12GraphicsCommandList* commandList) const {
        ENGINE_ASSERT(IsCreated() && m_rtv.IsValid(), "RenderTarget::BindColorOnly is called before Create or on a target without color.");
        if (!IsCreated() || !m_rtv.IsValid()) {
            return;
        }
        commandList->OMSetRenderTargets(1, &m_rtv.m_cpu, FALSE, nullptr);
        const CD3DX12_VIEWPORT viewport(0.0f, 0.0f, static_cast<float>(m_desc.m_width), static_cast<float>(m_desc.m_height));
        commandList->RSSetViewports(1, &viewport);
        const CD3DX12_RECT scissor(0, 0, static_cast<LONG>(m_desc.m_width), static_cast<LONG>(m_desc.m_height));
        commandList->RSSetScissorRects(1, &scissor);
    }

    void RenderTarget::Clear(ID3D12GraphicsCommandList* commandList) const {
        ENGINE_ASSERT(IsCreated(), "RenderTarget::Clear is called before Create.");
        if (!IsCreated()) {
            return;
        }
        if (m_rtv.IsValid()) {
            commandList->ClearRenderTargetView(m_rtv.m_cpu, m_desc.m_clearColor.data(), 0, nullptr);
        }
        if (m_dsv.IsValid()) {
            // ステンシルを持たない形式（D32_FLOAT）には、ステンシルを消す印を渡さない
            const D3D12_CLEAR_FLAGS clearFlags = ToDepthFormats(m_desc.m_depthFormat).m_hasStencil ? D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL : D3D12_CLEAR_FLAG_DEPTH;
            commandList->ClearDepthStencilView(m_dsv.m_cpu, clearFlags, 1.0f, 0, 0, nullptr);
        }
    }

    DXGI_FORMAT RenderTarget::GetColorFormat() const { return ToColorFormat(m_desc.m_colorFormat); }

    DXGI_FORMAT RenderTarget::GetDepthFormat() const { return ToDepthFormats(m_desc.m_depthFormat).m_depthStencilView; }

    bool RenderTarget::CreateResources(const RenderTargetDesc& desc) {
        ID3D12Device* const device = m_device->GetDevice();
        const CD3DX12_HEAP_PROPERTIES heapProperties(D3D12_HEAP_TYPE_DEFAULT);
        if (desc.m_colorFormat != RenderTargetColorFormat::None) {
            const DXGI_FORMAT format = ToColorFormat(desc.m_colorFormat);
            // 多重サンプル（9aa）は資源の SampleDesc.Count で決まる（品質は 0 の標準の並び）。RTV と色の SRV は記述を渡さずに作るので、ランタイムが資源から
            // TEXTURE2DMS の次元を選ぶ
            const CD3DX12_RESOURCE_DESC resourceDesc =
                CD3DX12_RESOURCE_DESC::Tex2D(format, desc.m_width, desc.m_height, 1, 1, desc.m_sampleCount, 0, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
            // 最初に使うのは描く先なので、RENDER_TARGET で作る。消す色を最適な消す値として資源に覚えさせる（付けずに消すと #820。クラスの注釈）
            const CD3DX12_CLEAR_VALUE clearValue(format, desc.m_clearColor.data());
            const HRESULT result = device->CreateCommittedResource(&heapProperties, D3D12_HEAP_FLAG_NONE, &resourceDesc, D3D12_RESOURCE_STATE_RENDER_TARGET, &clearValue,
                IID_PPV_ARGS(m_color.m_resource.ReleaseAndGetAddressOf()));
            TrackGpuMemory(m_color.m_resource.Get(), GpuMemoryCategory::RenderTarget); // 見積もりに数える（失敗して空なら何もしない。Backlog 13）
            if (FAILED(result)) {
                ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommittedResource for a render target color (hr=0x{:08X}).", static_cast<unsigned int>(result)));
                return false;
            }
            m_color.m_state = D3D12_RESOURCE_STATE_RENDER_TARGET;
            (void)m_color.m_resource->SetName((m_name + L"Color").c_str());
            if (!m_rtv.IsValid()) {
                const std::optional<DescriptorHandle> handle = m_device->GetRtvAllocator().TryAllocate();
                if (!handle) {
                    return false; // Error は DescriptorAllocator が出す
                }
                m_rtv = *handle;
            }
            device->CreateRenderTargetView(m_color.m_resource.Get(), nullptr, m_rtv.m_cpu);
            const std::optional<GpuDescriptor> srv = m_device->GetGpuDescriptorHeap().TryAllocate();
            if (!srv) {
                return false; // Error は GpuDescriptorHeap が出す
            }
            m_colorSrv = *srv;
            device->CreateShaderResourceView(m_color.m_resource.Get(), nullptr, m_colorSrv.m_cpu);
            if (desc.m_hasDisplayView) {
                // 表示用の SRV（8c-1）: A を 1 に固定して読む（ImGui は SRC_ALPHA で混ぜ、Lit と Toon は A に基本色の A を書くので、そのまま出すと窓の下が透ける）
                const std::optional<GpuDescriptor> displaySrv = m_device->GetGpuDescriptorHeap().TryAllocate();
                if (!displaySrv) {
                    return false; // Error は GpuDescriptorHeap が出す
                }
                m_displaySrv = *displaySrv;
                D3D12_SHADER_RESOURCE_VIEW_DESC displayViewDesc{};
                displayViewDesc.Format = format;
                displayViewDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                displayViewDesc.Shader4ComponentMapping =
                    D3D12_ENCODE_SHADER_4_COMPONENT_MAPPING(D3D12_SHADER_COMPONENT_MAPPING_FROM_MEMORY_COMPONENT_0, D3D12_SHADER_COMPONENT_MAPPING_FROM_MEMORY_COMPONENT_1,
                        D3D12_SHADER_COMPONENT_MAPPING_FROM_MEMORY_COMPONENT_2, D3D12_SHADER_COMPONENT_MAPPING_FORCE_VALUE_1);
                displayViewDesc.Texture2D.MipLevels = 1;
                device->CreateShaderResourceView(m_color.m_resource.Get(), &displayViewDesc, m_displaySrv.m_cpu);
            }
        }

        if (desc.m_depthFormat != RenderTargetDepthFormat::None) {
            // 深度をシェーダーからも読めるように、資源は TYPELESS で作り、DSV と SRV で形式を決める（D3D11 と同じ）
            const DepthFormats formats = ToDepthFormats(desc.m_depthFormat);
            const bool isMultisampled = desc.m_sampleCount > 1;
            const CD3DX12_RESOURCE_DESC resourceDesc =
                CD3DX12_RESOURCE_DESC::Tex2D(formats.m_resource, desc.m_width, desc.m_height, 1, 1, desc.m_sampleCount, 0, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
            // いつも 1 とステンシル 0 で消すので、その値を最適な消す値として資源に覚えさせる（同じ値で消すときに速い）
            const CD3DX12_CLEAR_VALUE clearValue(formats.m_depthStencilView, 1.0f, 0);
            const HRESULT result = device->CreateCommittedResource(&heapProperties, D3D12_HEAP_FLAG_NONE, &resourceDesc, D3D12_RESOURCE_STATE_DEPTH_WRITE, &clearValue,
                IID_PPV_ARGS(m_depth.m_resource.ReleaseAndGetAddressOf()));
            TrackGpuMemory(m_depth.m_resource.Get(), GpuMemoryCategory::RenderTarget); // 見積もりに数える（失敗して空なら何もしない。Backlog 13）
            if (FAILED(result)) {
                ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommittedResource for a render target depth (hr=0x{:08X}).", static_cast<unsigned int>(result)));
                return false;
            }
            m_depth.m_state = D3D12_RESOURCE_STATE_DEPTH_WRITE;
            (void)m_depth.m_resource->SetName((m_name + L"Depth").c_str());
            if (!m_dsv.IsValid()) {
                const std::optional<DescriptorHandle> handle = m_device->GetDsvAllocator().TryAllocate();
                if (!handle) {
                    return false;
                }
                m_dsv = *handle;
            }
            // 深度は形式を変えるので記述を渡す（多重サンプルの資源は TEXTURE2DMS の次元にする。TEXTURE2D のままだと作るときに誤り）
            D3D12_DEPTH_STENCIL_VIEW_DESC depthStencilViewDesc{};
            depthStencilViewDesc.Format = formats.m_depthStencilView;
            depthStencilViewDesc.ViewDimension = isMultisampled ? D3D12_DSV_DIMENSION_TEXTURE2DMS : D3D12_DSV_DIMENSION_TEXTURE2D;
            device->CreateDepthStencilView(m_depth.m_resource.Get(), &depthStencilViewDesc, m_dsv.m_cpu);
            const std::optional<GpuDescriptor> srv = m_device->GetGpuDescriptorHeap().TryAllocate();
            if (!srv) {
                return false;
            }
            m_depthSrv = *srv;
            D3D12_SHADER_RESOURCE_VIEW_DESC shaderResourceViewDesc{};
            shaderResourceViewDesc.Format = formats.m_shaderResourceView;
            shaderResourceViewDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            if (isMultisampled) {
                shaderResourceViewDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMS; // シェーダーは Texture2DMS で読む（Texture2DMS の記述に欄は無い）
            }
            else {
                shaderResourceViewDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                shaderResourceViewDesc.Texture2D.MipLevels = 1;
            }
            device->CreateShaderResourceView(m_depth.m_resource.Get(), &shaderResourceViewDesc, m_depthSrv.m_cpu);
        }
        return true;
    }

    void RenderTarget::ReleaseResources() {
        if (m_device != nullptr) {
            // GPU がまだ読んでいるかもしれないので、資源は遅延解放の列へ、SRV の枡は返す予約へ（どちらも、このフレームのフェンスの値が完了してから手放す。Texture と同じ）
            m_device->FreeDescriptorLater(m_colorSrv);
            m_device->FreeDescriptorLater(m_displaySrv);
            m_device->FreeDescriptorLater(m_depthSrv);
            m_device->ReleaseLater(m_color.m_resource);
            m_device->ReleaseLater(m_depth.m_resource);
        }
        m_color = TrackedResource{};
        m_depth = TrackedResource{};
        m_colorSrv = GpuDescriptor{};
        m_displaySrv = GpuDescriptor{};
        m_depthSrv = GpuDescriptor{};
    }
} // namespace Engine
