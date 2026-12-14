#include "Engine/Render/RenderGraphCompiler.h"

namespace Engine {
    void CompileRenderGraph(std::span<const RenderGraphResourceDesc> resources, std::span<const RenderGraphPassDesc> passes,
        std::span<const RenderGraphAccessDesc> accesses, std::span<const std::uint32_t> extendedResources, RenderGraphCompileResult& result) {
        result.m_error = RenderGraphError::None;
        result.m_errorPass = -1;
        result.m_errorResource = -1;
        result.m_lifetimes.assign(resources.size(), RenderGraphLifetime{});
        result.m_dependencies.clear();
        // 資源ごとの、最後に書いたパス（-1 はまだ誰も書いていない）
        std::vector<int> lastWriter(resources.size(), -1);
        const auto fail = [&result](RenderGraphError error, int pass, int resource) {
            result.m_error = error;
            result.m_errorPass = pass;
            result.m_errorResource = resource;
        };
        for (std::size_t passIndex = 0; passIndex < passes.size(); ++passIndex) {
            const RenderGraphPassDesc& pass = passes[passIndex];
            const int passNumber = static_cast<int>(passIndex);
            if (static_cast<std::size_t>(pass.m_firstAccess) + pass.m_accessCount > accesses.size()) {
                fail(RenderGraphError::InvalidResource, passNumber, -1);
                return;
            }
            const std::span<const RenderGraphAccessDesc> passAccesses = accesses.subspan(pass.m_firstAccess, pass.m_accessCount);
            // 読む側を先に見る（同じパスの書き込みより前の中身を読むため）
            for (const RenderGraphAccessDesc& access : passAccesses) {
                if (access.m_resource >= resources.size()) {
                    fail(RenderGraphError::InvalidResource, passNumber, static_cast<int>(access.m_resource));
                    return;
                }
                const int resource = static_cast<int>(access.m_resource);
                if (access.m_access == RenderGraphAccess::Read) {
                    // 同じパスが同じ資源を描く先にもする（SRV と描く先に同時に置けない）
                    for (const RenderGraphAccessDesc& other : passAccesses) {
                        if (other.m_resource == access.m_resource && other.m_access != RenderGraphAccess::Read) {
                            fail(RenderGraphError::SelfDependency, passNumber, resource);
                            return;
                        }
                    }
                }
                if (access.m_access == RenderGraphAccess::Write) {
                    continue;
                }
                const int producer = lastWriter[access.m_resource];
                if (producer < 0) {
                    if (resources[access.m_resource].m_kind == RenderGraphResourceKind::Transient) {
                        fail(RenderGraphError::UninitializedRead, passNumber, resource);
                        return;
                    }
                }
                else if (producer != passNumber) {
                    result.m_dependencies.push_back({ static_cast<std::uint32_t>(producer), static_cast<std::uint32_t>(passIndex), access.m_resource });
                }
            }
            for (const RenderGraphAccessDesc& access : passAccesses) {
                RenderGraphLifetime& lifetime = result.m_lifetimes[access.m_resource];
                if (lifetime.m_firstPass < 0) {
                    lifetime.m_firstPass = passNumber;
                }
                lifetime.m_lastPass = passNumber;
                if (access.m_access != RenderGraphAccess::Read) {
                    lastWriter[access.m_resource] = passNumber;
                }
            }
        }
        // 途中の的の表示で見ている資源は、最後のパスまで生かす（表示のパスがグラフの後で読むため。使わない資源は延ばさない）
        for (const std::uint32_t resource : extendedResources) {
            if (resource < result.m_lifetimes.size() && result.m_lifetimes[resource].m_firstPass >= 0) {
                result.m_lifetimes[resource].m_lastPass = static_cast<int>(passes.size()) - 1;
                result.m_lifetimes[resource].m_isExtended = true;
            }
        }
    }
} // namespace Engine
