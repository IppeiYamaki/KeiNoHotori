#include "Engine/Render/ShadowPass.h"

#include <cstdint>
#include <span>

#include "ThirdParty/DirectX-Headers/include/directx/d3dx12.h"

#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderSystem.h"

namespace Engine {
    ShadowPass::~ShadowPass() { Finalize(); }

    bool ShadowPass::Initialize(GraphicsDevice& device, RenderSystem& renderSystem) {
        const RenderTargetDesc shadowMapDesc{ kShadowAtlasSize, kShadowAtlasSize, RenderTargetColorFormat::None, RenderTargetDepthFormat::Depth32Float };
        if (!m_shadowMap.Create(device, shadowMapDesc, L"ShadowMap")) {
            Finalize();
            return false;
        }
        // 影を落とす物を描く部品（シェーダー、PSO の表、白を RenderSystem から借り、よく使う PSO を作っておく。9e5b の b①）
        if (!m_itemDrawer.Initialize(renderSystem, m_shadowMap)) {
            Finalize();
            return false; // Error は ShadowItemDrawer か PipelineStateCache が出す
        }
        m_renderSystem = &renderSystem;
        // 影の絵は固定の的（Resize しない）なので、SRV の枡の番号は変わらない。RenderSystem が各束の頭でテクスチャの番号 4 に置く（7d の ③）
        renderSystem.SetShadowPassAvailable(true, m_shadowMap.GetDepthSrvIndex());
#if ENGINE_DEBUG_TOOLS
        // 途中の的の窓に、影の絵（段の枠を並べた深度のアトラス）を出す（9e1 の a⑤。正射影の深度なので、値をそのまま灰色にする）
        renderSystem.RegisterDebugTarget({ "ShadowMap", DebugTargetViewMode::SingleChannel, [this] {
                                              return m_shadowMap.IsCreated() ? DebugTargetSource{ &m_shadowMap.GetDepth(), m_shadowMap.GetDepthSrvIndex(), m_shadowMap.GetDesc().m_width, m_shadowMap.GetDesc().m_height }
                                                                             : DebugTargetSource{};
                                          } });
#endif
        return true;
    }

    void ShadowPass::Finalize() {
        if (m_renderSystem != nullptr) {
            m_renderSystem->SetShadowPassAvailable(false);
            m_renderSystem = nullptr;
        }
        m_itemDrawer.Finalize();
        m_shadowMap.Destroy();
    }

    void ShadowPass::Draw(RenderContext& context) {
        const ShadowCascades& cascades = context.m_viewFrame.m_shadowCascades;
        // レイの影のフレームは、草木の影の絵を重ねる時だけ描き、物の要求は描かない（物の影はレイが付ける。段は草木の影の距離で作ってある。T1 の形 M）
        const bool isRayTracedFrame = context.m_frame.m_isRayTracedShadowActive;
        if (cascades.m_count == 0 || (isRayTracedFrame && !context.m_viewFrame.m_isVegetationShadowMapActive)) {
            return; // 遷移をためる前に戻る（影の絵は前の状態のまま。Lit と Toon は段 0 個なら影の絵を読まない。草木を重ねないレイの影のフレームも描かない（7c））
        }
        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        UploadRing& ring = context.m_device.GetUploadRing();
        // 段の行列は、Draw のたびに（視点ごとに）段の数だけ書く（要求ごとには番地を置くだけ。FW11 は要求 × 段ごとに Map して書き直していた）
        bool isRingAvailable = true;
        for (std::uint32_t cascade = 0; cascade < cascades.m_count && isRingAvailable; ++cascade) {
            isRingAvailable = m_shadowCasterConstants[cascade].Write(ring, ShadowCasterCB{ cascades.m_viewProjections[cascade] });
        }

        // 影の深度を DEPTH_WRITE へ遷移させてから描く先に置き、深度を 1 に消す（深度は LESS_EQUAL で比べて書き、混ぜず、裏も描いて深度のクリップをしない。PSO の ShadowDepth）。
        // リングが溢れたとき（Error は UploadRing が出す）も、消して番号 4 に置くところまでは行う（FrameCB は段の数を書いてあり、Lit と Toon が影の絵を読むため。影の無い絵になる）
        context.BindTarget(m_shadowMap);
        m_shadowMap.Clear(commandList);
        // 段の枠（アトラスの左上から (cascade % 2, cascade / 2)）。シザーも同じ矩形にする
        std::array<D3D12_VIEWPORT, kMaxShadowCascades> viewports{};
        std::array<D3D12_RECT, kMaxShadowCascades> scissors{};
        for (std::uint32_t cascade = 0; cascade < cascades.m_count; ++cascade) {
            const std::uint32_t left = (cascade % kShadowAtlasTilesPerRow) * kShadowTileSize;
            const std::uint32_t top = (cascade / kShadowAtlasTilesPerRow) * kShadowTileSize;
            viewports[cascade] = CD3DX12_VIEWPORT(static_cast<float>(left), static_cast<float>(top), static_cast<float>(kShadowTileSize), static_cast<float>(kShadowTileSize));
            scissors[cascade] = CD3DX12_RECT(static_cast<LONG>(left), static_cast<LONG>(top), static_cast<LONG>(left + kShadowTileSize), static_cast<LONG>(top + kShadowTileSize));
        }

        // 不透明の列の、影を落とす要求を、段ごとの枠へ描く（物を外、段を内に回す。段の箱に入る物だけ。ShadowItemDrawer。9e5b の b①）
        std::array<std::span<const std::uint8_t>, kMaxShadowCascades> casterObjects{};
        for (std::uint32_t cascade = 0; cascade < cascades.m_count; ++cascade) {
            casterObjects[cascade] = context.m_viewFrame.m_shadowCasterObjects[cascade];
        }
        ShadowItemTiles tiles;
        tiles.m_tileCount = cascades.m_count;
        tiles.m_viewports = viewports;
        tiles.m_scissors = scissors;
        tiles.m_casterConstants = m_shadowCasterConstants;
        tiles.m_casterObjects = casterObjects;
        // リングが溢れたか、物の表が無ければ、ここから後は描かず、終わりの遷移と描く先の戻しだけをする
        const std::span<const RenderItem> items = isRayTracedFrame ? std::span<const RenderItem>{} : context.m_frame.m_queue.GetOpaqueItems();
        const bool isDrawn = isRingAvailable && m_itemDrawer.Draw(context, items, tiles);

        // 影を落とす追加の描き手（草木など。b③）。物の要求を描けたフレームだけ呼ぶ（リングか物の表が溢れたら、ここから後は描かない）
        if (isDrawn) {
            ShadowCasterTargets targets;
            targets.m_cascadeCount = cascades.m_count;
            targets.m_viewports = viewports;
            targets.m_scissors = scissors;
            targets.m_casterConstants = m_shadowCasterConstants;
            targets.m_viewProjections = cascades.m_viewProjections;
            for (const IShadowCasterDrawer* drawer : m_renderSystem->GetShadowCasterDrawers()) {
                drawer->DrawShadowCasters(context, targets);
            }
        }

        // 影の深度を読む状態へ遷移させ、描く先を出力へ戻す（遷移は BindBackBuffer がこの束のリストに出す。場面の束は別のリストで、ExecuteCommandLists の順で
        // この後に実行される。読む Lit と Toon の Draw は、このバリアの後。7d の ③）
        context.m_stateTracker.Transition(m_shadowMap.GetDepth(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        context.BindBackBuffer();
        // テクスチャの番号 4 に影の絵の枡の番号を置く（この束の後のパスのため。ほかの束の頭では RenderSystem が同じ番号を置く）
        const std::uint32_t shadowMapIndex = m_shadowMap.GetDepthSrvIndex();
        commandList->SetGraphicsRoot32BitConstant(kRootParameterTextureIndices, shadowMapIndex, kShadowMapSlot);
        context.m_shadowMapSrvIndex = shadowMapIndex;
    }
} // namespace Engine
