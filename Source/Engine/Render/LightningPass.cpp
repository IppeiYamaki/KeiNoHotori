#include "Engine/Render/LightningPass.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <optional>

#include <d3d12.h>

#include "Engine/Graphics/GpuMarkerScope.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/PipelineStateCache.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Render/RenderContext.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    namespace {
        /// @brief 描く定数（b7。LightningVS / PS の LightningBuffer と同じ並び）。
        struct LightningCB final {
            std::array<Vector4, kLightningMaxPoints> g_lnPoints{};
            Vector3 g_lnColor;
            float g_lnWidth = 0.0f;
        };
        static_assert(sizeof(LightningCB) == 16 * kLightningMaxPoints + 16);
    } // namespace

    LightningPass::~LightningPass() { Finalize(); }

    bool LightningPass::Initialize([[maybe_unused]] GraphicsDevice& device, RenderSystem& renderSystem) {
        m_shader = renderSystem.GetStandardShader(StandardShader::Lightning);
        if (m_shader == nullptr) {
            ENGINE_LOG_ERROR("failed: the standard lightning shader is not loaded.");
            return false;
        }
        m_pipelineStates = &renderSystem.GetPipelineStateCache();
        return true;
    }

    void LightningPass::Finalize() {
        m_shader.reset();
        m_pipelineStates = nullptr;
    }

    void LightningPass::Draw(RenderContext& context) {
        const LightningBoltData& bolt = context.m_frame.m_lightning;
        if (m_shader == nullptr || context.m_viewFrame.m_id != RenderViewId::Main || bolt.m_pointCount < 2) {
            return;
        }
        PipelineStateKey key{};
        key.m_shader = m_shader.get();
        key.m_shaderVersion = m_shader->GetVersion();
        key.m_rasterizer = RasterizerStateType::CullNone;
        key.m_depthStencil = DepthStencilStateType::ReadOnly;
        key.m_blend = BlendStateType::Additive;
        key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        key.m_renderTargetFormat = context.GetTargetColorFormat();
        key.m_depthFormat = context.GetTargetDepthFormat();
        key.m_sampleCount = context.GetTargetSampleCount();
        ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreate(key);
        if (pipelineState == nullptr) {
            return; // Error は PipelineStateCache が出す
        }
        LightningCB constants;
        const std::uint32_t pointCount = std::min<std::uint32_t>(bolt.m_pointCount, static_cast<std::uint32_t>(kLightningMaxPoints));
        for (std::uint32_t i = 0; i < pointCount; ++i) {
            constants.g_lnPoints[i] = Vector4(bolt.m_points[i].x, bolt.m_points[i].y, bolt.m_points[i].z, 1.0f);
        }
        constants.g_lnColor = bolt.m_color;
        constants.g_lnWidth = bolt.m_width;
        const std::optional<UploadAllocation> allocation = context.m_device.GetUploadRing().TryAllocate(sizeof(LightningCB), UploadRing::kDefaultAlignment);
        if (!allocation) {
            return; // Error は UploadRing が出す
        }
        std::memcpy(allocation->m_cpu, &constants, sizeof(constants));
        const GpuMarkerScope marker(context.m_device, context.m_commandList, L"LightningDraw");
        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        commandList->SetPipelineState(pipelineState);
        commandList->SetGraphicsRootConstantBufferView(kRootParameterSkyCB, allocation->m_gpu);
        commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        commandList->DrawInstanced(4, pointCount - 1, 0, 0);
    }
} // namespace Engine
