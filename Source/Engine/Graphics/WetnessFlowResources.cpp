#include "Engine/Graphics/WetnessFlowResources.h"

#include <bit>
#include <format>
#include <optional>
#include <string>

#include "Engine/Graphics/GpuBuffer.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/VertexTypes.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief 位置と法線の 1 頂点ぶんのバイト数（float4 × 2。WetnessFlowCommon.hlsli と同じ）。
        constexpr std::uint32_t kPositionStride = 32;

        /// @brief 生のバッファを作る（計算シェーダーで書く。4 バイト × count）。
        [[nodiscard]] std::unique_ptr<GpuBuffer> CreateRawBuffer(GraphicsDevice& device, std::uint32_t wordCount, const wchar_t* name) {
            GpuBufferDesc desc;
            desc.m_kind = GpuBufferKind::Raw;
            desc.m_elementSize = 4;
            desc.m_elementCount = wordCount;
            desc.m_isUnorderedAccess = true;
            desc.m_name = name;
            return GpuBuffer::Create(device, desc);
        }
    } // namespace

    WetnessFlowResources::WetnessFlowResources() = default;

    WetnessFlowResources::~WetnessFlowResources() { Destroy(); }

    bool WetnessFlowResources::EnsureCreated(GraphicsDevice& device, const Mesh& mesh) {
        if (IsCreated() && m_meshId == mesh.GetId() && m_device == &device) {
            return true;
        }
        Destroy();
        const std::uint32_t vertexCount = mesh.GetVertexCount();
        if (vertexCount == 0) {
            return false;
        }
        if (vertexCount > kMaxVertexCount) {
            if (m_rejectedMeshId != mesh.GetId()) {
                m_rejectedMeshId = mesh.GetId();
                ENGINE_LOG_ERROR(std::format("failed: the wetness flow supports {} vertices at most (the mesh has {}). The vertex water is off for it.", kMaxVertexCount, vertexCount));
            }
            return false;
        }
        // 表の枠は、頂点の数の 2 倍以上の 2 の累乗（開いた番地の表が、空きを必ず持つ）
        const std::uint32_t hashCapacity = std::bit_ceil(vertexCount * 2u);
        m_positions = CreateRawBuffer(device, vertexCount * (kPositionStride / 4), L"WetnessFlow.Positions");
        m_representatives = CreateRawBuffer(device, vertexCount, L"WetnessFlow.Representatives");
        m_valences = CreateRawBuffer(device, vertexCount, L"WetnessFlow.Valences");
        m_water = CreateRawBuffer(device, vertexCount, L"WetnessFlow.Water");
        m_delta = CreateRawBuffer(device, vertexCount, L"WetnessFlow.Delta");
        m_renderWater = CreateRawBuffer(device, vertexCount, L"WetnessFlow.RenderWater");
        m_hash = CreateRawBuffer(device, hashCapacity * 2u, L"WetnessFlow.WeldHash");
        m_flowDown = CreateRawBuffer(device, vertexCount * 4u, L"WetnessFlow.FlowDown");
        m_velocities = CreateRawBuffer(device, vertexCount * 4u, L"WetnessFlow.Velocities");
        if (m_positions == nullptr || m_representatives == nullptr || m_valences == nullptr || m_water == nullptr || m_delta == nullptr || m_renderWater == nullptr ||
            m_hash == nullptr || m_flowDown == nullptr || m_velocities == nullptr) {
            Destroy(); // Error は GpuBuffer が出す
            return false;
        }
        m_device = &device;
        // スキンの重みの生の SRV（スキンの Mesh だけ。Mesh のスロット 2 のバッファ）
        if (ID3D12Resource* const skinWeights = mesh.GetSkinWeightBuffer(); skinWeights != nullptr) {
            const std::optional<GpuDescriptor> srv = device.GetGpuDescriptorHeap().TryAllocate();
            if (!srv) {
                ENGINE_LOG_ERROR("failed: no shader-visible descriptor is left for the wetness flow skin weights.");
                Destroy();
                return false;
            }
            WriteByteAddressBufferSrv(device.GetDevice(), skinWeights, static_cast<std::uint64_t>(vertexCount) * sizeof(VertexSkinWeights), *srv);
            m_skinWeightSrv = *srv;
        }
        m_meshId = mesh.GetId();
        m_vertexCount = vertexCount;
        m_hashCapacity = hashCapacity;
        m_isWelded = false;
        m_hasPreviousPositions = false;
        m_lastStepFrame = 0;
        return true;
    }

    void WetnessFlowResources::Destroy() {
        if (m_device != nullptr && m_skinWeightSrv.IsValid()) {
            m_device->FreeDescriptorLater(m_skinWeightSrv);
        }
        m_skinWeightSrv = GpuDescriptor{};
        // GpuBuffer は、壊すときに GPU が使い終わってから資源と枡を手放す（遅延解放）
        m_positions.reset();
        m_representatives.reset();
        m_valences.reset();
        m_water.reset();
        m_delta.reset();
        m_renderWater.reset();
        m_hash.reset();
        m_flowDown.reset();
        m_velocities.reset();
        m_device = nullptr;
        m_meshId = 0;
        m_vertexCount = 0;
        m_hashCapacity = 0;
        m_isWelded = false;
        m_hasPreviousPositions = false;
    }

    std::uint32_t WetnessFlowResources::GetVertexWaterSrvIndex() const { return IsCreated() && m_isWelded ? m_renderWater->GetSrvIndex() : 0u; }

    std::uint32_t WetnessFlowResources::GetFlowDownSrvIndex() const { return IsCreated() && m_isWelded ? m_flowDown->GetSrvIndex() : 0u; }
} // namespace Engine
