#include "Engine/Core/StandardRenderPasses.h"

#include <memory>
#include <utility>

#include "Engine/Render/AmbientOcclusionPass.h"
#include "Engine/Render/AtmospherePass.h"
#include "Engine/Render/FireVolumePass.h"
#include "Engine/Render/WaterPass.h"
#include "Engine/Render/GpuParticlePass.h"
#include "Engine/Render/HiZPass.h"
#include "Engine/Render/LightningPass.h"
#include "Engine/Render/MotionVectorPass.h"
#include "Engine/Render/OpaqueLatePass.h"
#include "Engine/Render/OpaquePass.h"
#include "Engine/Render/OutlinePass.h"
#include "Engine/Render/ParticlePass.h"
#include "Engine/Render/PostEffectPass.h"
#include "Engine/Render/PunctualShadowPass.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Render/SceneTargetPass.h"
#include "Engine/Render/ShadowPass.h"
#include "Engine/Render/SkyPass.h"
#include "Engine/Render/SpritePass.h"
#include "Engine/Render/TransparentPass.h"
#include "Engine/Render/VegetationPass.h"
#include "Engine/Render/WaterfallParticlePass.h"
#include "Engine/Render/WeatherParticlePass.h"
#include "Engine/Render/WetnessFlowPass.h"
#include "Engine/Render/WorldTextPass.h"
#if ENGINE_DEBUG_TOOLS
#include "Engine/DebugTools/ImGuiPass.h"
#include "Engine/Render/DebugLinePass.h"
#include "Engine/Render/EditorLinePass.h"
#include "Engine/Render/PathTracePass.h"
#include "Engine/Render/DebugTargetViewPass.h"
#include "Engine/Render/EditorPickPass.h"
#include "Engine/Render/EditorSelectionOutlinePass.h"
#endif

namespace Engine {
    bool AddStandardRenderPasses(RenderSystem& renderSystem) {
        // 並びは StandardRenderPasses.h の表のとおり
        if (!renderSystem.AddPass(std::make_unique<ShadowPass>())) {
            return false;
        }
        if (!renderSystem.AddPass(std::make_unique<PunctualShadowPass>())) {
            return false;
        }
        // AmbientOcclusionPass と PostEffectPass に渡すために、場面の的のパスを先に作って参照を取る（足せなかったら、ここで止めるので、参照はその後に使わない）
        auto sceneTargetPass = std::make_unique<SceneTargetPass>();
        SceneTargetPass& sceneTarget = *sceneTargetPass;
        if (!renderSystem.AddPass(std::move(sceneTargetPass))) {
            return false;
        }
        // GPU の粒の土台（濡れの仕組みの wt4）: 足すのは後の束（AO の後ろ）だが、滴を生む WetnessFlowPass に渡すため、先に作って参照を取る
        auto gpuParticlePass = std::make_unique<GpuParticlePass>(sceneTarget);
        GpuParticlePass& gpuParticles = *gpuParticlePass;
        // 頂点の水と流れ（濡れの仕組みの wt2）: 場面の束の、不透明の物より前（同じ束の頂点のシェーダーが、計算した描く水を読む）
        if (!renderSystem.AddPass(std::make_unique<WetnessFlowPass>(gpuParticles))) {
            return false;
        }
        // 不透明の物（遮蔽のカリングに載せられる組は、前のフレームに見えた物だけを 1 段目として描く。DOD-2 の ⑧'）
        auto opaquePass = std::make_unique<OpaquePass>();
        OcclusionCulling& occlusion = opaquePass->GetOcclusionCulling();
        if (!renderSystem.AddPass(std::move(opaquePass))) {
            return false;
        }
        // 深度の山は不透明の物の後・草木の前（草木のカリングと遮蔽のカリングの 2 段目が、同じフレームの山で隠れた物を外す。DOD-2 の ⑦ と ⑧'）
        auto hiZPass = std::make_unique<HiZPass>(sceneTarget, &occlusion);
        const HiZPass& hiZ = *hiZPass;
        // MS の道の遮蔽の 1 段目は、前のフレームの山を引く（DOD-2 の ⑪）
        occlusion.SetHiZPass(&hiZ);
        if (!renderSystem.AddPass(std::move(hiZPass))) {
            return false;
        }
        // 遮蔽のカリングの 2 段目（山で試し、新しく見えた物を描く。DOD-2 の ⑧'）
        if (!renderSystem.AddPass(std::make_unique<OpaqueLatePass>(occlusion, hiZ))) {
            return false;
        }
        if (!renderSystem.AddPass(std::make_unique<VegetationPass>(&hiZ))) {
            return false;
        }
        // モーションベクトル（TAA の t1）: 不透明の物と草木の後・空の前（場面の深度を読み、速度の的に描いて、場面の的に戻す）。速度の的が要るフレームだけ描く
        if (!renderSystem.AddPass(std::make_unique<MotionVectorPass>(sceneTarget))) {
            return false;
        }
        if (!renderSystem.AddPass(std::make_unique<SkyPass>())) {
            return false;
        }
        if (!renderSystem.AddPass(std::make_unique<OutlinePass>())) {
            return false;
        }
        if (!renderSystem.AddPass(std::make_unique<AtmospherePass>(sceneTarget))) {
            return false;
        }
        // 水面は霞の後、透明の物の前（場面の色の写しを読むので、透明の物より先に 1 回で描く。9e2w の c③。問 11 の A）
        if (!renderSystem.AddPass(std::make_unique<WaterPass>(sceneTarget))) {
            return false;
        }
        if (!renderSystem.AddPass(std::make_unique<TransparentPass>())) {
            return false;
        }
        if (!renderSystem.AddPass(std::make_unique<ParticlePass>())) {
            return false;
        }
        if (!renderSystem.AddPass(std::make_unique<AmbientOcclusionPass>(sceneTarget))) {
            return false;
        }
        // 体積の火は AO の後ろ（AO が炎の光を暗くしない。加算なので、粒との前後で見た目は変わらない。火の F3 の G5）
        if (!renderSystem.AddPass(std::make_unique<FireVolumePass>(sceneTarget))) {
            return false;
        }
        // 天気の粒（雨と雪。天気の見た目の w2）: GPU の粒の土台のすぐ前で生む（同じ後の束。土台が同じフレームに進めて描く）
        if (!renderSystem.AddPass(std::make_unique<WeatherParticlePass>(gpuParticles))) {
            return false;
        }
        // 滝つぼのしぶきと霧（9e2w の c⑤）: 天気の粒の後、GPU の粒の土台の前で生む（同じ後の束）
        if (!renderSystem.AddPass(std::make_unique<WaterfallParticlePass>(gpuParticles))) {
            return false;
        }
        if (!renderSystem.AddPass(std::move(gpuParticlePass))) {
            return false;
        }
        // 稲妻の帯（天気の見た目の w4）: 粒の後、ポストエフェクトの前（加算。ブルームで光る）
        if (!renderSystem.AddPass(std::make_unique<LightningPass>())) {
            return false;
        }
#if ENGINE_DEBUG_TOOLS
        if (!renderSystem.AddPass(std::make_unique<EditorLinePass>())) {
            return false;
        }
        // パストレース（Debug の「表示」の描き方。PostEffectPass の前で、パストレースの視点だけ、平均の絵をポストエフェクトの入力にする。PT0）。
        // Initialize が RenderSystem::AttachPathTracePass で自分を覚えさせる
        if (!renderSystem.AddPass(std::make_unique<PathTracePass>())) {
            return false;
        }
#endif
        if (!renderSystem.AddPass(std::make_unique<PostEffectPass>(sceneTarget))) {
            return false;
        }
        // 3D 空間の字は、ポストエフェクトの後・画面の 2D の前（光らず、出口の色も掛からない。場面の深度はシェーダーで比べる。WorldText）
        if (!renderSystem.AddPass(std::make_unique<WorldTextPass>(sceneTarget))) {
            return false;
        }
        if (!renderSystem.AddPass(std::make_unique<SpritePass>())) {
            return false;
        }
        return true;
    }

#if ENGINE_DEBUG_TOOLS
    bool AddStandardDebugRenderPasses(RenderSystem& renderSystem, const DebugDraw& debugDraw, EditorPicking& picking) {
        // 並びは StandardRenderPasses.h の表のとおり（DebugLinePass → ImGuiPass。ImGui の窓を線の上に描く）
        if (!renderSystem.AddPass(std::make_unique<DebugLinePass>(debugDraw))) {
            return false;
        }
        // Scene の窓のクリックで選ぶ物の番号の的（レーン E。頼みのあるフレームの編集用の視点だけに描く。ほかのフレームは何もしない）
        if (!renderSystem.AddPass(std::make_unique<EditorPickPass>(picking))) {
            return false;
        }
        // Scene の窓で選んだ物の縁（レーン E。編集用の視点だけに、選んだ物があるフレームだけ描く）
        if (!renderSystem.AddPass(std::make_unique<EditorSelectionOutlinePass>(picking))) {
            return false;
        }
        // 途中の的を表示用の的へ写す（9e1 の a⑤。ImGuiPass の前。窓を閉じている間は何もしない）
        if (!renderSystem.AddPass(std::make_unique<DebugTargetViewPass>())) {
            return false;
        }
        if (!renderSystem.AddPass(std::make_unique<ImGuiPass>())) {
            return false;
        }
        return true;
    }
#endif
} // namespace Engine
