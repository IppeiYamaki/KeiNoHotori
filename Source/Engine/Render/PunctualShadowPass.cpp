#include "Engine/Render/PunctualShadowPass.h"

#include <cstdint>
#include <span>

#include "ThirdParty/DirectX-Headers/include/directx/d3dx12.h"

#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderSystem.h"

namespace Engine {
    PunctualShadowPass::~PunctualShadowPass() { Finalize(); }

    bool PunctualShadowPass::Initialize(GraphicsDevice& device, RenderSystem& renderSystem) {
        const RenderTargetDesc shadowMapDesc{ kPunctualShadowAtlasSize, kPunctualShadowAtlasSize, RenderTargetColorFormat::None, RenderTargetDepthFormat::Depth32Float };
        if (!m_shadowMap.Create(device, shadowMapDesc, L"PunctualShadowMap")) {
            Finalize();
            return false;
        }
        if (!m_itemDrawer.Initialize(renderSystem, m_shadowMap)) {
            Finalize();
            return false; // Error は ShadowItemDrawer か PipelineStateCache が出す
        }
        m_renderSystem = &renderSystem;
        // 影の絵は固定の的（Resize しない）なので、SRV の枡の番号は変わらない。RenderSystem が LightCB に書く
        renderSystem.SetPunctualShadowPassAvailable(true, m_shadowMap.GetDepthSrvIndex());
#if ENGINE_DEBUG_TOOLS
        // 途中の的の窓に、影の絵（枠を並べた深度のアトラス）を出す。透視投影の深度は 1 の近くに寄るので、値をそのまま灰色にすると、ほぼ白に見える
        renderSystem.RegisterDebugTarget({ "PunctualShadowMap", DebugTargetViewMode::SingleChannel, [this] {
                                              return m_shadowMap.IsCreated() ? DebugTargetSource{ &m_shadowMap.GetDepth(), m_shadowMap.GetDepthSrvIndex(), m_shadowMap.GetDesc().m_width, m_shadowMap.GetDesc().m_height }
                                                                             : DebugTargetSource{};
                                          } });
#endif
        return true;
    }

    void PunctualShadowPass::Finalize() {
        if (m_renderSystem != nullptr) {
            m_renderSystem->SetPunctualShadowPassAvailable(false);
            m_renderSystem = nullptr;
        }
        m_itemDrawer.Finalize();
        m_shadowMap.Destroy();
    }

    void PunctualShadowPass::Draw(RenderContext& context) {
        const PunctualShadows& shadows = context.m_viewFrame.m_punctualShadows;
        if (shadows.m_count == 0) {
            return; // 遷移をためる前に戻る（影の絵は前の状態のまま。どの光の記録も影の番号が「無い」ので、シェーダーは読まない）
        }
        UploadRing& ring = context.m_device.GetUploadRing();
        // 枠の行列は、Draw のたびに（視点ごとに）枠の数だけ書く（要求ごとには番地を置くだけ）
        bool isRingAvailable = true;
        for (std::uint32_t tile = 0; tile < shadows.m_count && isRingAvailable; ++tile) {
            isRingAvailable = m_shadowCasterConstants[tile].Write(ring, ShadowCasterCB{ shadows.m_viewProjections[tile] });
        }

        // 影の深度を DEPTH_WRITE へ遷移させてから描く先に置き、深度を 1 に消す（PSO の ShadowDepth。深度のクリップをしない）。
        // リングが溢れたとき（Error は UploadRing が出す）も、消して読む状態へ戻すところまでは行う（光の記録が影の番号を持っていて、シェーダーが読むため。影の無い絵になる）
        context.BindTarget(m_shadowMap);
        m_shadowMap.Clear(context.m_commandList);
        // 枠（アトラスの左上から (tile % 4, tile / 4)）。シザーも同じ矩形にする
        std::array<D3D12_VIEWPORT, kMaxPunctualShadowTiles> viewports{};
        std::array<D3D12_RECT, kMaxPunctualShadowTiles> scissors{};
        std::array<std::span<const std::uint8_t>, kMaxPunctualShadowTiles> casterObjects{};
        for (std::uint32_t tile = 0; tile < shadows.m_count; ++tile) {
            const std::uint32_t left = (tile % kPunctualShadowTilesPerRow) * kPunctualShadowTileSize;
            const std::uint32_t top = (tile / kPunctualShadowTilesPerRow) * kPunctualShadowTileSize;
            viewports[tile] = CD3DX12_VIEWPORT(static_cast<float>(left), static_cast<float>(top), static_cast<float>(kPunctualShadowTileSize), static_cast<float>(kPunctualShadowTileSize));
            scissors[tile] = CD3DX12_RECT(static_cast<LONG>(left), static_cast<LONG>(top), static_cast<LONG>(left + kPunctualShadowTileSize), static_cast<LONG>(top + kPunctualShadowTileSize));
            casterObjects[tile] = context.m_viewFrame.m_punctualShadowCasterObjects[tile];
        }

        ShadowItemTiles tiles;
        tiles.m_tileCount = shadows.m_count;
        tiles.m_viewports = viewports;
        tiles.m_scissors = scissors;
        tiles.m_casterConstants = m_shadowCasterConstants;
        tiles.m_casterObjects = casterObjects;
        // リングが溢れたか、物の表が無ければ、ここから後は描かず、終わりの遷移と描く先の戻しだけをする
        const bool isDrawn = isRingAvailable && m_itemDrawer.Draw(context, context.m_frame.m_queue.GetOpaqueItems(), tiles);

        // 影を落とす追加の描き手（草木など）にも、枠ごとに描かせる（ShadowCasterTargets の「段」を枠として渡す。9e5b の問 22 の 2 の A）
        if (isDrawn) {
            ShadowCasterTargets targets;
            targets.m_cascadeCount = shadows.m_count;
            targets.m_viewports = std::span<const D3D12_VIEWPORT>(viewports.data(), shadows.m_count);
            targets.m_scissors = std::span<const D3D12_RECT>(scissors.data(), shadows.m_count);
            targets.m_casterConstants = std::span<const ConstantBuffer<ShadowCasterCB>>(m_shadowCasterConstants.data(), shadows.m_count);
            targets.m_viewProjections = std::span<const Matrix>(shadows.m_viewProjections.data(), shadows.m_count);
            for (const IShadowCasterDrawer* drawer : m_renderSystem->GetShadowCasterDrawers()) {
                drawer->DrawShadowCasters(context, targets);
            }
        }

        // 影の深度を読む状態へ遷移させ、描く先を出力へ戻す（遷移は BindBackBuffer がこの束のリストに出す。読む Lit・Toon・Pbr・MToon の Draw は、このバリアの後）
        context.m_stateTracker.Transition(m_shadowMap.GetDepth(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        context.BindBackBuffer();
    }
} // namespace Engine
