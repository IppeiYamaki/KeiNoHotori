#include "Engine/Render/RenderGraph.h"

#include <format>
#include <utility>

#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/ResourceStateTracker.h"
#include "Engine/Render/RenderContext.h"

namespace Engine {
    namespace {
        /// @brief 使い方から、パスの前に要る状態を決める。
        [[nodiscard]] D3D12_RESOURCE_STATES GetRequiredState(RenderGraphAccess access) {
            return access == RenderGraphAccess::Read ? D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE : D3D12_RESOURCE_STATE_RENDER_TARGET;
        }
    } // namespace

    void RenderGraph::Reset() {
        m_resources.clear();
        m_trackedResources.clear();
        m_passes.clear();
        m_accesses.clear();
        m_records.clear();
        m_extended.clear();
    }

    RenderGraph::Handle RenderGraph::ImportResource(std::string_view name, TrackedResource* resource) {
        m_resources.push_back({ name, RenderGraphResourceKind::External });
        m_trackedResources.push_back(resource);
        return static_cast<Handle>(m_resources.size() - 1);
    }

    RenderGraph::Handle RenderGraph::AddTransient(std::string_view name, TrackedResource& resource) {
        m_resources.push_back({ name, RenderGraphResourceKind::Transient });
        m_trackedResources.push_back(&resource);
        return static_cast<Handle>(m_resources.size() - 1);
    }

    void RenderGraph::AddPass(std::string_view name, const wchar_t* marker, std::initializer_list<RenderGraphAccessDesc> accesses, RecordFunction record) {
        m_passes.push_back({ name, static_cast<std::uint32_t>(m_accesses.size()), static_cast<std::uint32_t>(accesses.size()) });
        m_accesses.insert(m_accesses.end(), accesses.begin(), accesses.end());
        m_records.push_back({ marker, std::move(record) });
    }

    void RenderGraph::ExtendLifetime(std::string_view name) {
        for (std::size_t i = 0; i < m_resources.size(); ++i) {
            if (m_resources[i].m_name == name) {
                m_extended.push_back(static_cast<std::uint32_t>(i));
            }
        }
    }

    bool RenderGraph::Execute(RenderContext& context) {
        m_barrierCount = 0;
        CompileRenderGraph(m_resources, m_passes, m_accesses, m_extended, m_result);
        if (!m_result.IsValid()) {
            return false;
        }
        ResourceStateTracker& tracker = context.m_stateTracker;
        const wchar_t* openMarker = nullptr;
        for (std::size_t passIndex = 0; passIndex < m_passes.size(); ++passIndex) {
            const RenderGraphPassDesc& pass = m_passes[passIndex];
            PassRecord& record = m_records[passIndex];
            // 区切り: 前のパスと同じ名前なら続ける（今の道の BloomDownsample のように、いくつかのパスを 1 つの区切りで測る）
            if (record.m_marker != openMarker) {
                if (openMarker != nullptr) {
                    context.m_device.EndMarker(context.m_commandList);
                }
                openMarker = record.m_marker;
                if (openMarker != nullptr) {
                    context.m_device.BeginMarker(context.m_commandList, openMarker);
                }
            }
            // 宣言から決めた遷移を入れて、まとめて出す（描く先を置く BindTarget は、もう描く状態なので何も足さない）
            for (std::uint32_t i = 0; i < pass.m_accessCount; ++i) {
                const RenderGraphAccessDesc& access = m_accesses[pass.m_firstAccess + i];
                TrackedResource* const resource = m_trackedResources[access.m_resource];
                if (resource == nullptr || resource->m_resource == nullptr) {
                    continue;
                }
                const D3D12_RESOURCE_STATES required = GetRequiredState(access.m_access);
                if (resource->m_state != required) {
                    ++m_barrierCount;
                }
                tracker.Transition(*resource, required);
            }
            tracker.Flush(context.m_commandList);
            record.m_record(context);
        }
        if (openMarker != nullptr) {
            context.m_device.EndMarker(context.m_commandList);
        }
        return true;
    }

    void RenderGraph::WriteSnapshot(RenderGraphSnapshot& snapshot) const {
        snapshot.m_isWritten = true;
        snapshot.m_error = m_result.m_error;
        snapshot.m_errorText.clear();
        if (!m_result.IsValid()) {
            const std::string_view passName = m_result.m_errorPass >= 0 && static_cast<std::size_t>(m_result.m_errorPass) < m_passes.size() ? m_passes[m_result.m_errorPass].m_name : std::string_view("?");
            const std::string_view resourceName = m_result.m_errorResource >= 0 && static_cast<std::size_t>(m_result.m_errorResource) < m_resources.size() ? m_resources[m_result.m_errorResource].m_name : std::string_view("?");
            snapshot.m_errorText = std::format("{} (pass {}, resource {})", GetRenderGraphErrorName(m_result.m_error), passName, resourceName);
        }
        snapshot.m_barrierCount = m_barrierCount;
        snapshot.m_dependencyCount = static_cast<std::uint32_t>(m_result.m_dependencies.size());
        snapshot.m_resources.resize(m_resources.size());
        for (std::size_t i = 0; i < m_resources.size(); ++i) {
            RenderGraphSnapshot::Resource& row = snapshot.m_resources[i];
            row.m_name.assign(m_resources[i].m_name);
            row.m_kind = m_resources[i].m_kind;
            row.m_lifetime = i < m_result.m_lifetimes.size() ? m_result.m_lifetimes[i] : RenderGraphLifetime{};
        }
        snapshot.m_passes.resize(m_passes.size());
        for (std::size_t passIndex = 0; passIndex < m_passes.size(); ++passIndex) {
            RenderGraphSnapshot::Pass& row = snapshot.m_passes[passIndex];
            const RenderGraphPassDesc& pass = m_passes[passIndex];
            row.m_name.assign(pass.m_name);
            row.m_accesses.assign(m_resources.size(), -1);
            for (std::uint32_t i = 0; i < pass.m_accessCount; ++i) {
                const RenderGraphAccessDesc& access = m_accesses[pass.m_firstAccess + i];
                if (access.m_resource < m_resources.size()) {
                    row.m_accesses[access.m_resource] = static_cast<int>(access.m_access);
                }
            }
        }
    }
} // namespace Engine
