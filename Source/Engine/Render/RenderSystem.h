#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "Engine/Graphics/ConstantBuffer.h"
#include "Engine/Graphics/GpuReadback.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/PipelineStateCache.h"
#include "Engine/Graphics/ResourceStateTracker.h"
#include "Engine/Graphics/Resources/ImageData.h"
#include "Engine/Graphics/Texture.h"
#include "Engine/Platform/WorkerThreads.h"
#include "Engine/Render/AtmosphereTables.h"
#include "Engine/Render/EnvironmentLighting.h"
#include "Engine/Render/FrameTimings.h"
#include "Engine/Render/FrustumCulling.h"
#include "Engine/Render/MeshShaderPath.h"
#include "Engine/Render/MeshletCullDebug.h"
#include "Engine/Render/OcclusionStats.h"
#include "Engine/Render/IRenderPass.h"
#include "Engine/Render/LightClusterGrid.h"
#include "Engine/Render/MaterialDebugView.h"
#include "Engine/Render/MotionVectors.h"
#include "Engine/Render/PunctualLightCulling.h"
#include "Engine/Render/PunctualShadowAllocation.h"
#include "Engine/Render/RaytracingScene.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderGraph.h"
#include "Engine/Render/RootSignature.h"
#include "Engine/Render/ShadowCasterDrawer.h"
#include "Engine/Render/ShaderConstants.h"
#if ENGINE_DEBUG_TOOLS
#include <map>
#include <span>
#include <string>
#include <vector>

#include "Engine/Graphics/RenderTarget.h"
#include "Engine/Graphics/ShaderCompiler.h"
#include "Engine/Render/DebugTargetView.h"
#endif

namespace Engine {
    class GraphicsDevice;
    class RenderQueue;
    class AssetManager;
    class ComputeShader;
    class GpuBuffer;
    class GpuCompute;
    class Shader;
#if ENGINE_DEBUG_TOOLS
    class PathTracePass;
#endif

    /// @brief 視点 1 つ分の、点光源とスポットの数（RenderSystem::Draw が書く。Debug の窓の数の欄。9e5a）。
    struct PunctualLightStats {
        std::uint32_t m_sceneCount = 0;            ///< 場面の点光源とスポットの数（絞る前）
        std::uint32_t m_visibleCount = 0;          ///< この視点で使う数（絞った後。シェーダーが読む光の記録の数）
        std::uint32_t m_outsideCount = 0;          ///< 視錐台の外で外した数
        std::uint32_t m_fadedOutCount = 0;         ///< 遠くて外した数
        std::uint32_t m_unusableCount = 0;         ///< 値が使えなくて外した数（範囲が 0 以下か NaN、位置が有限でない）
        std::uint32_t m_overLimitCount = 0;        ///< 1 つの視点の上限（kMaxVisiblePunctualLights）を超えて外した数
        bool m_isClustered = false;                ///< 光の箱の列で回しているか（false は、見えている光を全部回す。光が少ない視点、透視投影でない視点、切り替えを外している間）
        std::uint32_t m_clusterIndexCount = 0;     ///< 光の番号の列の長さ（箱ごとの列を全部つないだ長さ。上限は kMaxLightClusterIndices）
        std::uint32_t m_maxCountPerCluster = 0;    ///< いちばん光の多い箱の、光の数
        std::uint32_t m_droppedLightCount = 0;     ///< 列の長さの上限を超えて、箱に入れなかった光の数
        std::uint32_t m_clusterCountX = 0;         ///< 使った格子の横の数（箱を使っていなければ 0。列が上限に入らないときは、既定より粗い）
        std::uint32_t m_clusterCountY = 0;         ///< 使った格子の縦の数
        std::uint32_t m_clusterCountZ = 0;         ///< 使った格子の奥の数
        float m_clusterNearDepth = 0.0f;           ///< 箱の奥に分ける範囲の、手前の端の深さ（m。箱を使っていなければ 0。LightClusterGrid::m_sliceNearDepth）
        float m_clusterFarDepth = 0.0f;            ///< 箱の奥に分ける範囲の、奥の端の深さ（m。箱を使っていなければ 0）
        std::uint32_t m_shadowTileCount = 0;       ///< 影を落とす光に配った影の絵の枠の数（9e5b）
        std::uint32_t m_unassignedShadowCount = 0; ///< 影を落とす印があるのに、枠が足りずに影なしにした光の数（9e5b）
        std::uint32_t m_unassignedCookieCount = 0; ///< 模様のあるスポットのうち、模様の記録が足りずに模様なしにした光の数（9e5b の b④）
    };

    /// @brief 標準のシェーダーの種類（RenderSystem が .cso から読んで持ち、パスと Material が共有する）。
    /// @note  並びは材質 → パス → デバッグ（FW11 と同じ）。
    ///        Lit・Pbr・Toon・Unlit・MToon と Outline と Shadow は、スキンの版（LitSkinnedVS、OutlineSkinnedVS、ShadowSkinnedVS。Shader::LoadSkinnedVariant）も持つ（スキンの要求を
    ///        描く部品とパスが、PSO の鍵の m_isSkinned で使う）。
    enum class StandardShader {
        Lit,   ///< 基本色のテクスチャ（番号 0）に基本色を掛け、平行光源と環境光と点光源（b8）で陰影を付ける（入力は VertexPositionNormalTexture）
        Toon,  ///< MMD の標準の材質の式（基本色 × 光の色 × 基本色のテクスチャ（番号 0）→ スフィア（番号 2）→ トゥーン（番号 1）。N·L の陰は付けず、陰はトゥーンだけで付ける。
               ///< 頂点シェーダーは Lit と同じ LitVS）
        Unlit, ///< 材質の基本色（MaterialCB の g_baseColor）をそのまま出す（光もテクスチャも読まない。入力は VertexPositionNormalTexture。頂点シェーダーは Lit と同じ LitVS）
        Pbr,   ///< 金属と粗さの PBR（基本色（番号 0）、法線マップ（3）、金属と粗さ（9）、遮蔽（10）、発光（11）のテクスチャと、Material の PBR の欄を読み、平行光源と
               ///< 点光源と環境光で陰影を付ける。入力は VertexPositionNormalTexture。頂点シェーダーは Lit と同じ LitVS。Shader::IsPbrShading が立つ。9e1b）
        Terrain, ///< 地形の層の塗り分け（9e2n）。層（8 つまで）の絵を重みの絵で混ぜて表面の値を作り、Pbr と同じ光の式で陰影を付ける（TerrainPixel.hlsli）。層と重みの値は、
                 ///< TerrainComponent が Material の自由欄に書く（層の数が 0 なら、Material の PBR の欄で描く = Pbr と同じ絵）。入力は VertexPositionNormalTexture。
                 ///< 頂点シェーダーは Lit と同じ LitVS。Shader::IsPbrShading が立つ
        MToon,   ///< VRM 0.x の MToon（光の色と陰の色をしきい値で混ぜるトゥーン。線形の色で計算する。陰の色の絵はトゥーンの枡（番号 1）、マットキャップはスフィアの枡（2）、
                 ///< 法線マップ（3）、発光（11）。頂点シェーダーは Lit と同じ LitVS。Shader::IsMToonShading が立つ。9m4）
        // ここから、パスだけが使う（Material には使わない）
        Outline,    ///< 輪郭線（頂点を法線の向きに押し出した殻を、表を消して輪郭線の色で描く。OutlinePass。スキンの版は OutlineSkinnedVS）
        Shadow,     ///< 影の絵（光から見た深度。ShadowPass。PS（ShadowCutoutPS）は切り抜きの物だけに使い、ほかの物は PS を置かない PSO で描く）
        Particle,   ///< 粒を、カメラを向く板にして、テクスチャ × 粒の色で描く（光は当てない。ParticlePass）
        Sky,        ///< 手続きの空（大気の散乱の簡易形で、空、地平線、地面、太陽を画素ごとに描く。頂点のシェーダーは入力の無い SkyVS（SV_VertexID で全画面の三角形を
                    ///< 遠い面に作る）。SkyPass）
        Vegetation, ///< 草木（同じ形をたくさん置く物。9e2n）。頂点のシェーダーは VegetationVS（見える列とインスタンスのバッファから 1 本の置き方を読む。入力は
                    ///< VertexPositionNormalTexture）で、ピクセルのシェーダーは Pbr と同じ物（レイの影の版も）。VegetationPass が ExecuteIndirect で描く
        VegetationShadow, ///< 草木の影（影の絵へ光から見た深度。b③。頂点は VegetationShadowVS（VegetationVS と同じ 1 本の置き方で、ShadowVS と同じ出力）、PS は
                          ///< ShadowCutoutPS（切り抜きの Material だけ。ほかは PS を置かない PSO）。VegetationPass が影の束で ExecuteIndirect で描く）
        VegetationTree,       ///< 草木の木の版（b③ の風。頂点は VegetationTreeVS（スロット 5 の風の重みで、試作の 3 段の風で揺らす。入力は kVegetationTreeInputLayout）、
                              ///< PS は Vegetation と同じ。風の重みを持つ Mesh（Mesh::HasVegetationWind）の型を VegetationPass が描く）
        VegetationTreeShadow, ///< 草木の木の版の影（頂点は VegetationTreeShadowVS、PS は VegetationShadow と同じ）
        Sprite,     ///< 画面の 2D の四角を、テクスチャ（番号 0）× 四角の色で描く（入力は四角ごとの SpriteInstance。光は当てない。SpritePass）
        SpriteText, ///< 画面の字を、字のアトラス（番号 0）の SDF から、縁取りの輪つきで描く（頂点のシェーダーと入力は Sprite と同じ。SpritePass）
        WorldText,  ///< 3D 空間の字と地の板を、場面の深度（番号 5）と比べて物の陰を捨てながら描く（頂点のシェーダーと入力は Sprite と同じ。WorldTextPS。WorldTextPass）
        // ポストエフェクト（PostEffectPass が使う）。頂点のシェーダーはどれも FullScreenVS（入力なし。SV_VertexID で全画面の三角形を作る）
        BloomPrefilter,      ///< ブルームの抽出（場面の色を 4 回読んで平均し、RGB の最大が閾値を超えた分だけを 1/2 の大きさの 0 段へ）
        BloomDownsample,     ///< ブルームの縮小（1 つ大きい段を 4 回読んで平均し、半分の大きさの段へ）
        BloomUpsample,       ///< ブルームの拡大（小さい段を 3 × 3 のテントで読み、1 つ大きい段へ。PostEffectPass が加算で足す）
        PostEffectComposite, ///< 合成（（場面の色 + ブルームの 0 段 × 強さ）× 露出 → 出口の曲線 → sRGB への直し → 彩度・粒・ガンマ → ディザ を、出力へ。FXAA が on なら中間の的へ）
        Fxaa,                ///< FXAA（中間の的の縁を、輝度の差で見つけて和らげ、出力へ）
        AmbientOcclusion,    ///< 遮蔽（AO）のぼかした的（番号 5）を画素どおりに読んで (ao, ao, ao, 1) を出す（AmbientOcclusionApplyPS。AmbientOcclusionPass が、掛け算の
                             ///< ブレンドで場面の的に掛ける。頂点のシェーダーは FullScreenVS。レイ生成とミスのライブラリとぼかしの計算シェーダーは、表に入れない（パスが自分で読む）。7c-2）
        MsaaResolve,         ///< 多重サンプル（MSAA）の場面の的の色（番号 5）を、画面に出る色に合わせて平均し、1 サンプルの色の的へ解決する（MsaaResolvePS。
                             ///< SceneTargetPass::ResolveColor。頂点のシェーダーは FullScreenVS。9aa）
        MsaaDepthResolve,    ///< 多重サンプルの場面の的の深度（番号 5）のサンプル 0 を、1 サンプルの深度の的へ写す（MsaaDepthResolvePS。SV_Depth を出す。
                             ///< SceneTargetPass::ResolveDepth。遮蔽（AO）が深度を読むため。9aa）
        DebugLine,           ///< 頂点の色をそのまま出す（入力は VertexPositionColor。3 の段の P-1 のデバッグの線（DebugLinePass）が使う。2 の段のデモの三角形が使っていた）
        DebugTargetView,     ///< 途中の的（番号 5）を、表示の方式で 8 ビットの表示用の的へ写す（DebugTargetViewPS。DebugTargetViewPass。Debug の確かめの道具。9e1 の a⑤）
        EditorPick,          ///< 物の番号の的（R32_UINT）に、要求の番号を書く（EditorPickVS と EditorPickPS。スキンの版は EditorPickSkinnedVS。EditorPickPass。Debug の Scene の窓の
                             ///< クリックで選ぶ口と、選んだ物の縁の印。レーン E）
        EditorSelectionOutline, ///< 選んだ物の印の的（番号 5。R32_UINT）の縁の外を、b2 の g_custom[0] の色で塗る（EditorSelectionOutlinePS。頂点のシェーダーは FullScreenVS。
                                ///< EditorSelectionOutlinePass。レーン E）
        AtmosphereHaze,         ///< 霞（場面の深度（番号 5）から位置を作り、霞の 3D の表を引いて、散った光（SV_Target0）と透過（RGB。SV_Target1）を出す。AtmosphereHazePS。
                                ///< AtmospherePass が 2 つの出力で混ぜて場面の的に掛ける。頂点のシェーダーは FullScreenVS。9e2w の a⑤）
        AtmosphereHazeMs,       ///< 多重サンプルの場面の霞（AtmosphereHaze と同じ式で、深度を Texture2DMS のサンプル 0 から直に読む。AtmosphereHazeMsPS。追加の問 15）
        FireVolumeSlice,        ///< 体積の火の Debug の断面（火の箱の中の 1 枚の板。FireVolumePass）
        FireVolumeComposite,    ///< 体積の火の半分の解像度の色を、深度を見て全解像度へ戻す（FireVolumeCompositePS。頂点のシェーダーは FullScreenVS。FireVolumePass が乗算済みのアルファで「光 + 後ろ × 透過」に混ぜる）
        FireVolumeSpark,        ///< 体積の火の火の粉（速度の向きに伸ばした、カメラを向く小さな光る板。FireVolumeSparkVS / PS。FireVolumePass が加算で足す）
        Water,                  ///< 水面（WaterPass。頂点は SV_VertexID から水の高さ場の格子で作るので、入力は無い。WaterVS / WaterPS。9e2w の c③）
        WaterMs,                ///< 多重サンプルの場面の水面（Water と同じ式で、場面の深度を Texture2DMS のサンプル 0 から読む。WaterVS / WaterMsPS）
        GpuParticle,            ///< GPU の粒の土台の粒（滴としぶきの板。GpuParticleVS / PS。GpuParticlePass がアルファで混ぜる。濡れの仕組みの wt4）
        Lightning,              ///< 稲妻の帯（折れ線の区間ごとのカメラを向く板。LightningVS / PS。LightningPass が加算で足す。天気の見た目の w4）
        Waterfall,              ///< 滝の幕（WaterPass。頂点は SV_VertexID と SV_InstanceID から放物線の帯で作るので、入力は無い。WaterfallVS / PS。9e2w の c⑤）
        WaterfallMs,            ///< 多重サンプルの場面の滝の幕（Waterfall と同じ式で、場面の深度を Texture2DMS のサンプル 0 から読む。WaterfallVS / WaterfallMsPS）
        SkyVolumetric,          ///< 手続きの空の体積の雲の版（SkyVS / SkyVolumetricPS。Sky の PS に体積の雲の行進を足した物。体積の雲の欄が 0 でないフレームだけ SkyPass が使い、
                                ///< 体積の雲を使えない内蔵の GPU では借りない。9e2w の d6。Sky の PS に行進を入れると、雲なしの空まで重くなるため分けた）
        MotionVectorCamera,     ///< カメラの動きだけの速度（場面の深度（番号 5）から位置を戻し、前の view-projection で写す。MotionVectorCameraPS。頂点のシェーダーは
                                ///< FullScreenVS。MotionVectorPass の 1 段目。TAA の t1）
        MotionVectorObject,     ///< 動いた剛体の速度（前と今の world で写し、場面の深度より奥の画素を捨てる。MotionVectorObjectVS / PS。入力は VertexPositionNormalTexture。
                                ///< スキンの版は無い（t2）。MotionVectorPass の 2 段目）
#if ENGINE_DEBUG_TOOLS
        PathTraceResolve, ///< パストレースの蓄積の平均を、1 サンプルの Rgba16Float の的に書く（PathTraceResolvePS。頂点のシェーダーは FullScreenVS。PathTracePass。
                          ///< Debug と Development だけ（.hlsl を Release のビルドから外すので、行も Release に置かない。PT0）。表の終わりに置く（ほかの行の番号を変えない）
#endif
        Count,
    };

    /// @brief 1 フレームの描画の手順を統括する。フレームを始め、ルートシグネチャを置き、パスを順に描き、表示する。
    /// @note  Scene / GameObject / Component を知らない。RenderFrame に入っている値だけを見る。
    ///        D3D12 で描くための共有の物（Engine で 1 本のルートシグネチャ、PSO の表、標準のシェーダー、テクスチャの無い Material に置く 1×1 の白）を持ち、パスが借りる。
    ///        頂点モーフの差分（MorphOffsetStream）は、Draw の BeginFrame の後に、フレームに 1 回だけ UploadRing へ写す（PrepareMorphOffsets）。
    ///        影の段（FitShadowCascades）は、影のパス（ShadowPass）があるときだけ、Draw の BeginFrame の後（FrameCB を書く前。CPU の計算だけ）で作り、FrameCB に書く。
    ///        FrameCB（b0）と LightCB（b8）は Draw の頭で UploadRing に書いてルート CBV に置く。出力の読み戻し（RequestCapture）は、写す命令を
    ///        Present の前に記録し、Present の後にフェンスを待って読む（GraphicsDevice の 2 段の口）。シェーダーの読み直し（ReloadShaders。
    ///        Debug だけ。Engine の標準の物と、AssetManager が読んだ Game の物（8h））は、Shader の中身を差し替えて版を進め、古い PSO を表から外して遅延解放の列へ渡す。
    ///        描画の時間（7d）は、Draw の中の区切り（GPU のマーカーと同じ所）ごとに、CPU の時計と GPU のタイムスタンプ（GraphicsDevice::BeginGpuTiming）で測って
    ///        FrameTimings にためる（GetFrameTimings。Finalize で、走らせた間の平均を Info の 1 行で出す）。
    ///        記録の束（7d の ③）: パスを 4 本のコマンドリスト（前 = BeginFrame の消去と FrameCB と計算のキューを使わないフレームの加速構造と Debug の最後の的の消去、
    ///        影 = ShadowPass、場面 = SceneTargetPass から TransparentPass まで、後 = ParticlePass からのパスと Game のパス、最後に ImGuiPass）に分けて記録し、影の束はワーカーのスレッドが、
    ///        場面の束は主が並べて記録して、EndFrame に束の順でまとめて出す。束ごとに遷移の列（RenderContext::m_stateTracker）と CPU の時間の列を持ち、束の頭で
    ///        フレームの結び付け（BindFrameBindings。ルートシグネチャ、b0・b8、テクスチャの番号、描く先）を置く。「並べて記録する」はチェック（SetParallelRecordingEnabled）で
    ///        切り替えられる（off なら主が順に記録する。束の分け方は同じ）。
    ///        出力（パスが描く最後の先。8c-1）は、Release では裏のバッファと深度バッファ、Debug では最後の的（CreateFinalTarget。Game の窓に出す）。大きさは ResizeOutput で変え、
    ///        パスは RenderContext の出力の大きさを読む。最後に描くパス（IsDrawnLast。ImGuiPass）は、後の束の最後に置く（AddPass が、後から足したパスをその前に入れる）。
    ///        編集用の視点（8c-2。Debug だけ）: RenderFrame::m_editorView が入っていて、編集用の的（ResizeEditorOutput）があるフレームは、同じ要求と光を、その視点で
    ///        編集用の的にもう一度描く（Debug の Scene の窓）。視点ごとの物は、FrameCB（b0）、点光源とスポットの絞り込みと LightCB（b8。9e5a）、影の段、透明の物と粒の並べ替え、出力の大きさと的、パスが持つ
    ///        「出力の大きさに合わせる的」（IRenderPass::OnResize の視点の番号）。1 フレームに 1 回の物は、頂点モーフの差分の写し、場面の加速構造、空から作る環境の光
    ///        （9e1c。メインの視点の空から作り、編集用の視点も同じ物を読む）。
    ///        編集用の視点は、後の束のリストの、メインの視点のパスの後、最後に描くパスの前に、主が順に記録する（束とコマンドリストは増やさない）。束の頭と同じ
    ///        結び付けを編集用の物で置き直し（BindFrameBindings）、IRenderPass::IsDrawnInEditorView が true のパスを、足した順に描く。影の絵（1 枚）は、ShadowPass が
    ///        編集用の視点の段で描き直す（メインの視点が影の絵を読む命令は、前のリストと、同じリストの前の所にあるので、実行の順でも描き直しが後になる）。
    ///        RenderFrame::m_isMainViewHidden のフレーム（Debug の Game の窓の絵が見えない。撮る頼みのあるフレームを除く）は、メインの視点を描かない（影の束と
    ///        場面の束を開かず、後の束でもメインの視点のパスを描かない。前の束の書き込みと的の消去、編集用の視点、最後に描くパスは残る）。
    ///        2 つの視点を描くフレームは、リングの区画（UploadRing）の定数を視点の数だけ使う（デバッグの線の頂点は 1 回分を使い回す）。メインの視点の「入る分だけ
    ///        切り出す」パスは、編集用の視点が残りを数えずに切り出す分（影の束と場面の束で使った量と、後のパスの枠）と、編集用の線（格子。EditorLinePass。8c-2c）の頂点を、区画の終わりに残す
    ///        （RenderContext::m_reservedRingBytes。FW12-GPU-004）。それでも足りないフレームは、編集用の視点を描かずに Warn を 1 回出す。
    ///        場面の的の多重サンプル（MSAA。9aa）のサンプルの数は、描き方の設定としてここが持つ（Initialize の引数と SetMsaaSampleCount。全部のカメラと、Debug の編集用の視点で同じ。8c-2）。
    ///        この GPU が扱える数は Initialize で 1 回だけ調べ（FW12-GPU-008 と同じ形）、扱えない数は下げて Warn を出す。的を作るのは SceneTargetPass。
    class RenderSystem final {
    public:
        RenderSystem();
        ~RenderSystem();
        RenderSystem(const RenderSystem&) = delete;
        RenderSystem& operator=(const RenderSystem&) = delete;

        /// @brief デバイスを借り、ルートシグネチャを作り、PSO の表を初期化し、標準のシェーダーを shaderDirectory の .cso から読む。
        ///        起動時に、標準のシェーダーで裏のバッファと場面の的に描く PSO を作っておく（最初の Draw の遅れを避ける）。
        /// @param device          デバイス（借用。Application が所有する）
        /// @param shaderDirectory Engine のシェーダー（.cso）のフォルダ
        /// @param msaaSampleCount 場面の的の多重サンプル（MSAA）の 1 画素のサンプルの数（1、2、4、8。1 は MSAA なし。この GPU が扱えない数は、それ以下で扱える一番大きい数に
        ///                        下げて Warn を出す。Application が settings.json の graphics.msaa を渡す。9aa）
        /// @param assetManager    Material に使う標準のシェーダー（Lit・Toon・Unlit・Pbr）を名前で渡す先（借用。Scene のファイルのシェーダーの参照に使う。エンジン化の E2 ②。nullptr なら渡さない）
        /// @param pipelineCachePath PSO のディスクのキャッシュのファイル（12。起動時の PSO を作る前に開き、Finalize で書く。空ならキャッシュを使わない）
        /// @return 成功したら true（失敗したら Error を出し、作った物を片付けて false。CPP-ERR-003）。初期化済みなら何もせず true
        [[nodiscard]] bool Initialize(GraphicsDevice& device, const std::filesystem::path& shaderDirectory, std::uint32_t msaaSampleCount = 1, AssetManager* assetManager = nullptr,
            const std::filesystem::path& pipelineCachePath = {});

        /// @brief PSO のディスクのキャッシュの数（読んだ数、作った数、かかった時間。12）。
        [[nodiscard]] PipelineDiskCacheStats GetPipelineDiskCacheStats() const { return m_pipelineStates.GetDiskCacheStats(); }

        /// @brief すべてのパスを、並び（描く順）の逆の順に終了して取り除き、シェーダー、PSO の表、ルートシグネチャの順に手放す。何度呼んでもよい。
        void Finalize();

        /// @brief パスを初期化して末尾に足す（所有権を受け取る）。最後に描くパス（IsDrawnLast。ImGuiPass）を足した後は、その前に入れる（8c-1）。
        /// @return パスの初期化に成功したら true。失敗したパスは足さない（束の順が前に戻るパス、2 つ目の最後に描くパス、後の束でない最後に描くパスも、Error を出して false）
        [[nodiscard]] bool AddPass(std::unique_ptr<IRenderPass> pass);

        /// @brief 1 フレームを描く（BeginFrame（消去）→ ルートシグネチャを置く → FrameCB（b0）と LightCB（b8）を書いて置く → 要求を並べ替える →
        ///        物の表を書く（DOD-1 の ③）→ 頂点モーフの差分をリングに写す → 各パスの Draw → EndFrame（Present））。
        ///        物の表を書けなかったフレーム（リングが溢れた）は、パスは描くが、描く部品は要求を描かない（RenderContext::BindObject が false）。
        /// @note  BeginFrame がフレームを開けなかったとき（デバイスが落ちた後など）は、パスを描かずに戻る。FrameCB か LightCB をリングに書けなかったときも同じ。
        ///        描けなかったフレームの撮る頼み（RequestCapture）は、Warn を出して捨てる（描くのを止めた道（デバイスが落ちた、フレームの記録が壊れた）では、Application が知らせる）。
        ///        ルートシグネチャと FrameCB と LightCB は、ここで 1 回置く（パスは置かない。全部のシェーダーが同じ表に従う。自分のルートシグネチャを置いたパスだけが、
        ///        RestoreFrameBindings で置き直す。ImGuiPass は最後に描くので置き直さない）。
        ///        Debug で RenderFrame::m_isMainViewHidden が立っているフレーム（Game の窓の絵が見えない）は、メインの視点を描かない（撮る頼みのあるフレームは描く。8c-2）。
        void Draw(RenderFrame& frame);

        /// @brief 出力の大きさを width × height にし（Debug の最後の的もその大きさに作り直す）、各パスに知らせる（画面の大きさに合わせる的を持つパスが作り直す。
        ///        IRenderPass::OnResize）。
        /// @param width  幅（1 以上）
        /// @param height 高さ（1 以上。どちらかが 0 以下ならアサートで止め、何もしない）
        /// @note  フレームの外で呼ぶ（的を作り直すため）。Application が、Release では窓の大きさが変わったとき（裏のバッファを作り直した後）、Debug では Game の窓の
        ///        中身の大きさが変わったとき（次のフレームの頭）に呼ぶ（8c-1。8c-1 の前の名前は OnResize）。
        void ResizeOutput(int width, int height);

        /// @brief 出力の大きさ（パスが描く最後の先の大きさ。Initialize で裏のバッファの大きさにし、ResizeOutput で受けた大きさにする。8c-1）。
        /// @note  パスは画面の大きさを GraphicsDevice::GetWidth / GetHeight（裏のバッファの大きさ）から読まず、Initialize の中はこの口、記録の中は
        ///        RenderContext::m_outputWidth / m_outputHeight、OnResize は引数を読む（Debug の出力は最後の的で、裏のバッファと大きさが違うため）。
        [[nodiscard]] int GetOutputWidth() const { return m_outputWidth; }
        [[nodiscard]] int GetOutputHeight() const { return m_outputHeight; }

        /// @brief 場面の的の多重サンプル（MSAA）のサンプルの数の候補（1 は MSAA なし）。
        static constexpr std::array<std::uint32_t, 4> kMsaaSampleCounts = { 1, 2, 4, 8 };

        /// @brief 場面の的の多重サンプル（MSAA）の 1 画素のサンプルの数を変える（9aa。描き方の設定で、全部のカメラで同じ）。
        /// @param sampleCount 1、2、4、8（1 は MSAA なし）。この GPU が場面の的の形式で扱えない数（と、候補に無い数）は、それ以下で扱える一番大きい数に下げて、Warn を出す
        /// @note  フレームの外で呼ぶ（場面の的を持つパスが、IRenderPass::OnMsaaSampleCountChanged で的を作り直すため。Game は OnUpdate か OnDebugGui で呼ぶ。フレームの中は
        ///        アサート）。前と同じ頼みなら何もしない。2 以上なら、ポストエフェクトが全部 off のカメラも場面の的に描き、PostEffectPass が 1 サンプルへ解決して出力へ出す
        ///        （フリップモデルの裏のバッファは多重サンプルにできないため）。場面の物を描く PSO は、次に描くときに新しい数の鍵で作る（変えた後の最初のフレームが少し遅い）。
        void SetMsaaSampleCount(std::uint32_t sampleCount);

        /// @brief 場面の的のサンプルの数（Initialize と SetMsaaSampleCount で決まった、この GPU が扱える数。1 は MSAA なし）。
        [[nodiscard]] std::uint32_t GetMsaaSampleCount() const { return m_msaaSampleCount; }

        /// @brief この GPU が、場面の的（色 R16G16B16A16_FLOAT と深度 D24_UNORM_S8_UINT）をその数の多重サンプルで作れるか（Initialize で調べた印。候補に無い数は false）。
        [[nodiscard]] bool IsMsaaSampleCountSupported(std::uint32_t sampleCount) const;

        /// @brief 束の頭で置いた物（Engine のルートシグネチャ、FrameCB（b0）と LightCB（b8）、テクスチャの番号（白と、影の絵と、レイの影か AO のフレームは TLAS と幾何の表）と、
        ///        今の描く先（ふつうは出力）と Viewport と Scissor を、もう一度置く。
        /// @note  自分のルートシグネチャと PSO と Viewport を置いて戻さない物を描いたパス（Game のパス）が、Draw の終わりに呼ぶ。後のパスが、束の頭と同じ状態で
        ///        描けるようにするため。パスの Draw の中（フレームの中）でだけ呼ぶ。本物の裏のバッファを置いた後（ImGuiPass の後）に呼ぶとアサートで止まる
        ///        （8c-1 の前は ImGuiPass が呼んでいた。ImGuiPass は最後に描くので、今は呼ばない）。置き直す FrameCB と出力は、context の視点の物
        ///        （編集用の視点を記録している間に呼べば、編集用の FrameCB と編集用の的。8c-2）。
        void RestoreFrameBindings(RenderContext& context);

        /// @brief 次の Draw で、全部のパスを描いた後、EndFrame（Present）の前に出力（Release は裏のバッファ、Debug は最後の的。Debug の絵は Game の窓の中身で、
        ///        ImGui の窓は入らない。8c-1）を読み戻しのバッファへ写し、Present の後に GPU を待って読む（GraphicsDevice::RequestBackBufferReadback か
        ///        RequestReadback と、TryReadBackBuffer）。
        /// @note  1 回の頼みで 1 回だけ読む（頼みの無いフレームは何もしない。描けなかったフレームでは、Warn を出して頼みを捨てる）。読んだ絵は TryTakeCapturedImage で
        ///        取り出す。頼んだときに、前に読んで取り出していない絵は捨てる（読めなかったフレームで、古い絵を返さないため）。撮るフレームは GPU を待つので止まる。
        ///        Release にも置く（FW12-DBG-001）。
        void RequestCapture() {
            m_isCaptureRequested = true;
            m_capturedImage.reset();
        }

        /// @brief RequestCapture で読んだ絵を取り出す（取り出したら空にする）。
        /// @return 読んだ絵。頼みが無かったか、描けなかったか、読めなかった（RenderSystem か GraphicsDevice が Warn か Error を出した）なら std::nullopt
        [[nodiscard]] std::optional<ImageData> TryTakeCapturedImage();

#if ENGINE_DEBUG_TOOLS
        /// @brief Engine の標準のシェーダーと、Game のシェーダー（AssetManager::LoadShader で読んだ物。8h）を、元の .hlsl からコンパイルし直して入れ替える（シェーダーの読み直し。Debug だけ）。
        /// @param engineSourceDirectory Engine の元の .hlsl と .hlsli のフォルダ（リポジトリの EngineAssets/Shaders。Application が ApplicationSettings から渡す）
        /// @param assetManager          Game のシェーダーの材料（CollectShaderReloadEntries。使われている物だけ）と、その元のフォルダ（GetAssetReloadRoot の Shaders）を持つ物
        /// @return 結果（入れ替えたか、数、秒、窓に出す行）。誤りと警告の行と、結果の 1 行はログにも出す
        /// @note  表（kStandardShaders）と Game の項目が使う .hlsl を、元のパスごとに 1 回ずつコンパイルし（同じ LitVS.hlsl を両方が使っても 1 回。Game のフォルダの物は、Engine の
        ///        .hlsli を include できるように -I に engineSourceDirectory を渡す）、起動したときに読んだ .cso の形に収まるか（DescribeShaderInterfaceConflict。表の物は Initialize で
        ///        読んだ形、Game の物は LoadShader が読んだ形）と、行と項目ごとの VS（とスキンの版の VS。表はメッシュシェーダーの版も）と PS（とレイの影の版の PS）のつなぎ
        ///        （DescribeShaderLinkageConflict）を確かめ、全部を一時の Shader に作れたときだけ、行と項目ごとに Shader::LoadFromBytecode（と版の *FromBytecode）で中身を
        ///        差し替える（版が進む。同じ Shader を共有する Material と描く部品には、次の鍵から届く）。差し替えた Shader の PSO は PipelineStateCache::Invalidate で表から外して
        ///        遅延解放の列へ渡し（GPU がまだ古い PSO で描いているかもしれないため）、起動時の表を作り直す。1 本でも失敗したら、Engine と Game のどちらも全部前のまま
        ///        （全部か無しか）。描画の外（Application が Draw の後）で呼ぶ。全部をコンパイルするので止まる（本数による。本数と時間は README の「シェーダーの読み直し」の
        ///        「止まる時間」）。Initialize の前に呼ぶのはアサート。
        [[nodiscard]] ShaderReloadResult ReloadShaders(const std::filesystem::path& engineSourceDirectory, AssetManager& assetManager);
#endif

        /// @brief 標準のシェーダー（共有。Initialize の後は読み込み済み。Count はアサート）。
        [[nodiscard]] const std::shared_ptr<Shader>& GetStandardShader(StandardShader shader) const;

        /// @brief PSO の表（パスが鍵で PSO を取る。借用。Initialize の後に使う）。
        [[nodiscard]] PipelineStateCache& GetPipelineStateCache() { return m_pipelineStates; }
        /// @brief 大気の表（9e2w の a③。SkyPass が表の番号を読む）。
        [[nodiscard]] const AtmosphereTables& GetAtmosphereTables() const { return m_atmosphereTables; }
#if ENGINE_DEBUG_TOOLS
        /// @brief 空から作る環境の光（9e1c。パストレースがキューブの番号と作った回数を読む。Debug だけ。PT3）。
        [[nodiscard]] const EnvironmentLighting& GetEnvironmentLighting() const { return m_environmentLighting; }
        /// @brief 同じ物の書ける形（パストレースが、読む前にキューブの状態を両方の読みへ戻すのに使う。ほかからは使わない。Debug だけ。PT3）。
        [[nodiscard]] EnvironmentLighting& GetEnvironmentLightingForPathTrace() { return m_environmentLighting; }
        /// @brief このフレームの環境の光の強さ（FrameCB の g_environmentIntensity と同じ値。0 なら off で、環境光の色を使う。Draw の前の束で決まる。パストレースが読む。
        ///        Debug だけ。PT3）。
        [[nodiscard]] float GetFrameEnvironmentIntensity() const { return m_frameEnvironmentIntensity; }
#endif

        /// @brief Engine のパスが使う計算シェーダー（EngineAssets/Shaders の <stem>.cso。名前の終わりは CS）を読み、RenderSystem が Finalize まで持つ（9e4。草木のカリングなど）。
        ///        同じ名前なら同じ物を返す。計算の PSO は PipelineStateCache::FindOrCreateCompute で取り、RenderContext::BindComputePipeline で置く。
        ///        Debug では、起動したときの .cso の形を覚え、F5 の読み直し（ReloadShaders）が元の .hlsl から入れ替える。
        /// @param stem 拡張子の無い名前（例: "VegetationCullCS"）
        /// @return 読めなければ Error を出して nullptr
        [[nodiscard]] std::shared_ptr<ComputeShader> LoadEngineComputeShader(std::string_view stem);

        /// @brief Game の計算の口（9e4。Application が持つ物を借りる）を覚える。Draw が、ためた頼みを前の束で記録する。nullptr で外す。
        void SetGpuCompute(GpuCompute* gpuCompute) { m_gpuCompute = gpuCompute; }

        /// @brief ルートシグネチャ（Draw の頭で置く物。パスは置かない。借用）。
        [[nodiscard]] const RootSignature& GetRootSignature() const { return m_rootSignature; }

        /// @brief 1×1 の白（テクスチャの無い Material の番号 0〜3 と 9〜11 に置く。借用。Initialize の後は中身がある）。
        [[nodiscard]] const Texture& GetWhiteTexture() const { return m_whiteTexture; }

        /// @brief 標準のシェーダー（.cso）のフォルダ（Initialize で受けた物。表に入れないシェーダー（DXR のライブラリと計算シェーダー）を、パスが自分で読むのに使う。7c-2）。
        [[nodiscard]] const std::filesystem::path& GetShaderDirectory() const { return m_shaderDirectory; }

        /// @brief 描画の時間（区切りごとの CPU の記録の時間と GPU の時間。Draw が毎フレーム足す。見本の GameMain が「デバッグ」の窓の「描画の時間」に出す。7d）。
        /// @note  CPU の値はそのフレーム、GPU の値は同じ番号の組を最後に使ったフレーム（GraphicsDevice::kFrameCount フレーム前）の同じ区切りの値。平均と最大は
        ///        直近 RollingTimingStat::kWindowSize フレーム。Release にも置く（FW12-DBG-001 の「囲まない物」。Release の時間を測るため）。
        [[nodiscard]] const FrameTimings& GetFrameTimings() const { return m_frameTimings; }

        /// @brief Draw の外で測った CPU の時間（World の更新の段など。DOD-1 の ①）を、このフレームの描画の時間に足す（Draw の前に呼ぶ。Draw の終わりの
        ///        EndFrame が、走らせた間の平均に入れる）。同じ名前を同じフレームに 2 回足すと、直近の窓の平均と最大には両方が入り、走らせた間の平均には後の値だけが入る。
        /// @param samples 区切りの名前（0 終端のリテラル）と時間（ms）の並び
        void AddCpuTimings(std::span<const FrameTimingSample> samples) { m_frameTimings.AddCpu(samples); }

        /// @brief 影の絵を描くパス（ShadowPass）があるかを知らせる（ShadowPass が Initialize の終わりに true と影の絵の SRV の枡の番号、Finalize で false を渡す）。
        /// @param isAvailable       影のパスがあるか
        /// @param shadowMapSrvIndex 影の絵の SRV の枡の番号（あるとき。各束の頭でテクスチャの番号 4 に置く。影の絵は固定の的なので番号は変わらない。7d の ③）
        /// @note  無いあいだは影の段を作らない（段 0 個。Lit と Toon は影の絵を読まない）。
        void SetShadowPassAvailable(bool isAvailable, std::optional<std::uint32_t> shadowMapSrvIndex = std::nullopt) {
            m_isShadowPassAvailable = isAvailable;
            m_shadowMapSrvIndex = isAvailable ? shadowMapSrvIndex : std::nullopt;
        }

        /// @brief 点光源とスポットの影の絵を描くパス（PunctualShadowPass）があるかを知らせる（Initialize の終わりに true と影の絵の SRV の枡の番号、Finalize で false。9e5b）。
        /// @note  無いあいだは、影を落とす印のある光にも枠を配らない（影なしで照らす）。
        void SetPunctualShadowPassAvailable(bool isAvailable, std::uint32_t shadowMapSrvIndex = 0) {
            m_isPunctualShadowPassAvailable = isAvailable;
            m_punctualShadowMapSrvIndex = isAvailable ? shadowMapSrvIndex : 0;
        }

        /// @brief 影を落とす追加の描き手を登録する（草木など。ShadowPass が物の要求の後に、登録の順に呼ぶ。描き手の Initialize で登録し、Finalize で外す。b③）。
        /// @note  登録と外しは主のスレッドで、描かない間（Initialize と Finalize）に行う（影の束のワーカーは、Draw の間に一覧を読むだけ）。
        void AddShadowCasterDrawer(const IShadowCasterDrawer* drawer);
        void RemoveShadowCasterDrawer(const IShadowCasterDrawer* drawer);
        [[nodiscard]] std::span<const IShadowCasterDrawer* const> GetShadowCasterDrawers() const { return m_shadowCasterDrawers; }

        /// @brief 記録の束を並べて記録するか（7d の ③。既定 true。影の束をワーカーが、場面の束を主が同時に記録する）。false なら主が束を順に記録する
        ///        （束の分け方とリストは同じ。並べない形との比べと、壊して確かめる用）。ワーカーが無い（CPU が 1 つ）PC では、どちらも主が順に記録する。
        void SetParallelRecordingEnabled(bool isEnabled) { m_isParallelRecordingEnabled = isEnabled; }
        [[nodiscard]] bool IsParallelRecordingEnabled() const { return m_isParallelRecordingEnabled; }

        /// @brief レイの影と遮蔽の場面の加速構造（RaytracingScene::Build）を、計算のキューに出すか（7d の ②。既定 true）。false なら直接のリストの頭に記録する
        ///        （計算のキューを使わない形との比べと、壊して確かめる用。RayQuery を使えない GPU では、どちらも何もしない）。
        void SetAsyncComputeEnabled(bool isEnabled) { m_isAsyncComputeEnabled = isEnabled; }
        [[nodiscard]] bool IsAsyncComputeEnabled() const { return m_isAsyncComputeEnabled; }

        /// @brief 点光源とスポットを、光の箱（クラスター）の列で回すか（9e5a。既定 true）。false なら、どの画素も、その視点で見えている光を全部回す
        ///        （箱を使わない形との比べと、壊して確かめる用。箱に入らない光は、その箱の画素への減衰がちょうど 0 なので、絵はビットまで同じになる。
        ///        違えば、箱の振り分けの取りこぼし）。true でも、見えている光が少ない視点（kMaxUnclusteredPunctualLights 個以下）は、箱を作らない。
        void SetLightClusteringEnabled(bool isEnabled) { m_isLightClusteringEnabled = isEnabled; }
        [[nodiscard]] bool IsLightClusteringEnabled() const { return m_isLightClusteringEnabled; }

        /// @brief 視点の、点光源とスポットの数（最後の Draw が書いた値。その Draw で描かなかった視点は、全部 0。Debug の窓の数の欄。9e5a）。
        [[nodiscard]] const PunctualLightStats& GetPunctualLightStats(RenderViewId view) const { return m_punctualLightStats[static_cast<std::size_t>(view)]; }

        /// @brief 視錐台のカリング（DOD-2a の ①。既定 true）をするか。true なら、Draw が物の表の後に、視点の視錐台と影の段の箱で見えない物を外す（スキンの物と、
        ///        標準でない（Game の）シェーダーで描く物は外さない。輪郭線のパスは外さない）。false なら、どの要求も、どの視点と影の段でも描く（比べと確かめ用）。
        void SetFrustumCullingEnabled(bool isEnabled) { m_isFrustumCullingEnabled = isEnabled; }
        [[nodiscard]] bool IsFrustumCullingEnabled() const { return m_isFrustumCullingEnabled; }

        /// @brief 遮蔽のカリング（DOD-2 の ⑦。既定は、専用のビデオメモリの GPU で true、内蔵の GPU（GraphicsDevice::IsUnifiedMemoryArchitecture）で false。
        ///        内蔵の Intel では山を作る時間（2.9 ms）が草木の得より重かったため。H6。Initialize が決める）をするか。true なら、HiZPass がメインの視点の深度の山を作り、草木のカリングが山で隠れた 1 本を外す。
        ///        false なら山を作らず、遮蔽では外さない（前後の比べと確かめ用）。
        void SetOcclusionCullingEnabled(bool isEnabled) { m_isOcclusionCullingEnabled = isEnabled; }
        [[nodiscard]] bool IsOcclusionCullingEnabled() const { return m_isOcclusionCullingEnabled; }

        /// @brief 不透明の物をメッシュシェーダーの道（DOD-2 の ⑩）で描くかの選び（settings.json の graphics.meshShaderPath。Application が起動で置き、Debug の
        ///        プロファイラーの窓で変えられる。次のフレームから効く）。載せる物と GPU の条件は RenderItemDrawer。
        void SetMeshShaderPathMode(MeshShaderPathMode mode) { m_meshShaderPathMode = mode; }
        [[nodiscard]] MeshShaderPathMode GetMeshShaderPathMode() const { return m_meshShaderPathMode; }

        /// @brief 遮蔽のカリング（DOD-2 の ⑧'）のメインの視点の数を受け取る（OcclusionCulling が読み戻したときに呼ぶ。Finalize で平均を Info の 1 行で出す）。
        void ReportOcclusionStats(const OcclusionStats& stats);
        /// @brief 最後に受け取った遮蔽のカリングの数（数フレーム遅れ）。
        [[nodiscard]] const OcclusionStats& GetOcclusionStats() const { return m_occlusionStats; }

        /// @brief 前の Draw の、メインの視点の視錐台のカリングの数（物の数、視錐台で見える数、影の段のどれかに入る数）。カリングを切ったフレームと、物の表を
        ///        書けなかったフレームは、どれも 0。
        [[nodiscard]] const FrustumCullingStats& GetFrustumCullingStats() const { return m_frustumCullingStats; }
#if ENGINE_DEBUG_TOOLS
        /// @brief メッシュシェーダーの道の塊の数え札と、カリングの視点を止める印（Debug だけ。プロファイラーの窓が数を読み、印を変える。DOD-2 の ⑫b）。
        [[nodiscard]] MeshletCullDebug& GetMeshletCullDebug() { return m_meshletCullDebug; }
        [[nodiscard]] const MeshletCullDebug& GetMeshletCullDebug() const { return m_meshletCullDebug; }
#endif

        /// @brief メインの視点の、材質の値を色で見る表示（9e1b の ③。既定は None で光を当てる）。値を出す表示（IsMaterialValueView）の間は、メインの視点に
        ///        ポストエフェクトと遮蔽（AO）を掛けない合成を通す（露出 1、出口の曲線なしで sRGB に直すだけ）。値は Release にもあり（FrameCB に書く）、変える欄は
        ///        Debug の Game の窓の上の帯の「表示」。Debug の編集用の視点（Scene の窓）は、RenderView::m_materialDebugView の別の値を使う。範囲の外はアサートで
        ///        知らせて、前の値のまま。
        void SetMaterialDebugView(MaterialDebugView view);
        [[nodiscard]] MaterialDebugView GetMaterialDebugView() const { return m_materialDebugView; }

        /// @brief 色分けの枠の名前（Game と Scene の窓の「表示」の「色分け」の見出しに出す）。
        struct DebugColorKeyName final {
            std::string m_japanese; ///< 日本語の名前
            std::string m_english;  ///< 英語の名前（同じ枠を引く鍵にもする）
        };

        /// @brief 色分けの枠に名前を付けて、枠の番号（0〜kDebugColorKeyCount − 1）を返す。描く要求を作る所（LOD を選ぶ所など）が、その枠に番号を入れる
        ///        （RenderItem::SetDebugColorKey）と、「表示」の「色分け: 名前」で、その番号ごとに色を変えて描く。同じ英語の名前の 2 度目の登録は、同じ枠を返す
        ///        （LOD の段のように、いくつもの仕組みが同じ枠を使えるように）。枠が全部埋まっていれば Warn を出して std::nullopt。Release でも呼べる（名前は Debug だけが出す）。
        [[nodiscard]] std::optional<std::uint32_t> RegisterDebugColorKey(std::string_view japanese, std::string_view english);
        /// @brief 名前を付けた色分けの枠（番号の順）。
        [[nodiscard]] std::span<const DebugColorKeyName> GetDebugColorKeys() const { return m_debugColorKeys; }

        /// @brief 後処理（ブルームと合成と FXAA）を Render Graph の道で描くか（Backlog 16。Application が settings.json の graphics.renderGraph を入れ、
        ///        Render Graph の窓がその回だけ切り替える。すぐ効く。既定は false で今の道）。
        void SetRenderGraphEnabled(bool isEnabled) { m_isRenderGraphEnabled = isEnabled; }
        [[nodiscard]] bool IsRenderGraphEnabled() const { return m_isRenderGraphEnabled; }

        /// @brief メインの視点の Render Graph の、前のフレームの様子（PostEffectPass が毎フレーム書き、Render Graph の窓が読む。Backlog 16）。
        [[nodiscard]] RenderGraphSnapshot& GetRenderGraphSnapshot() { return m_renderGraphSnapshot; }
        [[nodiscard]] const RenderGraphSnapshot& GetRenderGraphSnapshot() const { return m_renderGraphSnapshot; }

#if ENGINE_DEBUG_TOOLS
        /// @brief パストレースで描く視点（Debug の Game と Scene の窓の「表示」の描き方。PT0。既定は std::nullopt で、どの視点もラスターで描く）。
        /// @note  1 度に 1 つの視点だけ（別の視点を渡すと、前の視点はラスターに戻る。計画の問 12）。PathTracePass が無いか、使えない GPU（RayQuery の無い GPU）では、
        ///        何を渡しても std::nullopt のまま。パストレースの視点では、場面の物を描くパス（IRenderPass::IsReplacedByPathTrace）を飛ばし、FXAA と AO を掛けない。
        void SetPathTracedView(std::optional<RenderViewId> view);
        [[nodiscard]] std::optional<RenderViewId> GetPathTracedView() const { return m_pathTracedView; }

        /// @brief パストレースのパスを覚える（AddStandardRenderPasses が、PathTracePass を足した後に 1 回渡す。借用。パスより先に RenderSystem を手放さない）。
        void AttachPathTracePass(PathTracePass* pass) { m_pathTracePass = pass; }

        /// @brief パストレースのパス（借用。足していなければ nullptr。窓の帯が、サンプルの数と目標を読み書きする）。
        [[nodiscard]] PathTracePass* GetPathTracePass() const { return m_pathTracePass; }

        /// @brief 「表示」の一覧に描き方の「パストレース（参照）」を出すか（パスがあり、GPU が RayQuery（DXR 1.1）を使え、パスの資源を作れたとき）。
        [[nodiscard]] bool IsPathTraceAvailable() const;

        /// @brief このフレームのパストレースの場面の表（材質の表と場面の指紋。パストレースの視点を描くフレームに RaytracingScene が作る。作れなければ std::nullopt。PT1）。
        [[nodiscard]] const std::optional<PathTraceSceneTables>& GetPathTraceSceneTables() const { return m_raytracingScene.GetPathTraceTables(); }

        /// @brief 撮る頼み（RequestCapture）のフレームで、メインの視点がパストレースだったときに読んだ蓄積の平均（線形の RGB の float）を取り出す（取り出したら空にする）。
        /// @return 読んだ絵。頼みが無かったか、メインの視点がパストレースでなかったか、読めなかったなら std::nullopt
        [[nodiscard]] std::optional<HdrImageData> TryTakeCapturedPathTraceImage();

        /// @brief 出力を、裏のバッファでなく最後の的（色 Rgba8Unorm + 深度 Depth24Stencil8。今の出力の大きさ。表示用の SRV を持つ）にする（Debug の Game の窓。8c-1）。
        /// @return 作れたら true（失敗は Error を出して false）。もう作ってあれば何もせず true
        /// @note  Application が、的を出す ImGuiPass（AddStandardDebugRenderPasses）を足した後に 1 回呼ぶ（的を出す物が無いと、場面は画面に出ない）。
        ///        形式は裏のバッファと深度バッファと同じなので、PSO の鍵は増えない。Draw が前の束の終わり（影の束と場面の束を記録する前）で描く状態にして消し（影の束と場面の束は置くだけで、遷移を
        ///        積まない。FW12-GPU-010）、ImGuiPass が読む状態にする。大きさは ResizeOutput、消す色は SetFinalTargetClearColor で変える（どちらもフレームの外）。
        [[nodiscard]] bool CreateFinalTarget();

        /// @brief CreateFinalTarget を呼んだか（作り直しに失敗して的が無い間も true。その間の出力は裏のバッファ）。
        [[nodiscard]] bool IsFinalTargetEnabled() const { return m_isFinalTargetEnabled; }

        /// @brief 最後の的（Game の窓が出す。作っていないか、作り直しに失敗して無ければ nullptr）。
        [[nodiscard]] const RenderTarget* FindFinalTarget() const { return m_finalTarget.IsCreated() ? &m_finalTarget : nullptr; }

        /// @brief 最後の的を消す色を決める（違えば、その色を最適な消す値にして作り直す。違う色で消すと D3D12 の #820 が出るため。SceneTargetPass と同じ形）。
        /// @note  フレームの外で、Game の窓が絵を出す前（World::CollectRender の後、GameViewPanel::Show の前）に、メインのビューの消す色で毎フレーム呼ぶ
        ///        （作り直すと表示用の SRV の枡が変わるので、絵を出した後に作り直さない）。的が無いときは色だけ覚える（次に作るときの色）。
        ///        編集用の的（8c-2）も同じ色で消すので、作ってあれば同じく作り直す（Scene の窓が絵を出す前でもある）。
        void SetFinalTargetClearColor(const std::array<float, 4>& clearColor);

        /// @brief 編集用の視点（Debug の Scene の窓。8c-2）の出力の大きさを width × height にし、編集用の的（色と深度の形式は最後の的と同じ。表示用の SRV を持つ）を、
        ///        最初の呼び出しで作り、後はその大きさに作り直して、各パスに知らせる（IRenderPass::OnResize(RenderViewId::Editor, …)。出力の大きさに合わせる的を持つ
        ///        パスが、編集用の組を作るか作り直す）。
        /// @param width  幅（1 以上）
        /// @param height 高さ（1 以上。どちらかが 0 以下ならアサートで止め、何もしない）
        /// @note  フレームの外で呼ぶ（Application が、Scene の窓の中身の大きさが変わった次のフレームの頭に呼ぶ。Scene の窓を一度も出さなければ呼ばれず、
        ///        編集用の的も、パスの編集用の組も作らない）。失敗したら Warn を出し、的が無い間は編集用の視点を描かない（FindEditorTarget が nullptr）。
        void ResizeEditorOutput(int width, int height);

        /// @brief 編集用の視点の出力の大きさ（ResizeEditorOutput で受けた大きさ。まだ呼ばれていなければ 0）。
        [[nodiscard]] int GetEditorOutputWidth() const { return m_editorOutputWidth; }
        [[nodiscard]] int GetEditorOutputHeight() const { return m_editorOutputHeight; }

        /// @brief 編集用の的（Scene の窓が出す。まだ作っていないか、作り直しに失敗して無ければ nullptr）。
        [[nodiscard]] const RenderTarget* FindEditorTarget() const { return m_editorTarget.IsCreated() ? &m_editorTarget : nullptr; }

        /// @brief 途中の的の一覧に 1 行足す（的を持つパスが Initialize で呼ぶ。9e1 の a⑤。RenderSystem も Initialize で、自分が持つ環境の光のキューブマップと
        ///        球面調和の 2 行を、一覧の頭に足す。9e1c の c②）。一覧は Finalize（パスと環境の光を終える前）で消す。
        void RegisterDebugTarget(DebugTargetEntry entry) { m_debugTargets.push_back(std::move(entry)); }
#endif

        /// @brief このフレームに前の world の列を書くよう頼む（MotionVectorPass が PrepareFrame で呼ぶ。主のスレッドで、フレームの外。TAA の t1）。頼みは次の Draw で使い切る。
        void RequestPreviousWorldTable() { m_isPreviousWorldTableRequested = true; }

        /// @brief このフレームの前の world の列を書いたか（MotionVectorPass が Draw で見る。書いていなければ、動いた物を描き直さない）。
        [[nodiscard]] bool IsPreviousWorldTableWritten() const { return m_previousWorldTable.has_value() && m_isPreviousWorldTableFilled; }
#if ENGINE_DEBUG_TOOLS

        /// @brief 途中の的の一覧（登録した順）。
        [[nodiscard]] std::span<const DebugTargetEntry> GetDebugTargets() const { return m_debugTargets; }

        /// @brief Debug の窓に出す GPU の値の読み戻しに 1 行足す（値のバッファを持つパスが Initialize で呼ぶ。9e5c）。RenderSystem が前の束（主のスレッド）で、
        ///        kDebugReadbackInterval フレームごとに source の返すバッファ（nullptr なら飛ばす）の全体を写し、済んだら覚える（数フレーム遅れの値。
        ///        絵の計算には使わない）。一覧は Finalize（パスを終える前）で消す。
        void RegisterDebugReadback(std::string name, std::function<GpuBuffer*()> source);

        /// @brief name の行の、最後に読めた中身（まだ読めていないか、知らない名前なら空）。
        [[nodiscard]] std::span<const std::byte> GetDebugReadbackBytes(std::string_view name) const;

        /// @brief 途中の的の窓（channel が Panel）か Game の窓の「表示」（GameView）の、このフレームの頼み（窓が毎フレーム、Draw の前に入れる。番号 -1 で写さない）。
        void SetDebugTargetViewRequest(const DebugTargetViewRequest& request, DebugTargetViewChannel channel = DebugTargetViewChannel::Panel) {
            m_debugTargetViewRequests[static_cast<std::size_t>(channel)] = request;
        }
        [[nodiscard]] const DebugTargetViewRequest& GetDebugTargetViewRequest(DebugTargetViewChannel channel = DebugTargetViewChannel::Panel) const {
            return m_debugTargetViewRequests[static_cast<std::size_t>(channel)];
        }

        /// @brief 写した表示用の的を知らせる（DebugTargetViewPass が、写したフレームに呼ぶ。Draw の数と、写した的の一覧の番号を覚える）。
        void SetDebugTargetViewImage(RenderTarget* image, DebugTargetViewChannel channel = DebugTargetViewChannel::Panel, int targetIndex = -1) {
            const auto index = static_cast<std::size_t>(channel);
            m_debugTargetViewImages[index] = image;
            m_debugTargetViewDrawIndices[index] = m_drawIndex;
            m_debugTargetViewImageTargets[index] = targetIndex;
        }

        /// @brief 前のフレームの Draw で写した表示用の的の、一覧の番号（写していなければ -1。選び直した直後のフレームに、前の的の絵を出さないために比べる）。
        [[nodiscard]] int GetDebugTargetViewImageTarget(DebugTargetViewChannel channel = DebugTargetViewChannel::Panel) const {
            return FindDebugTargetViewImage(channel) != nullptr ? m_debugTargetViewImageTargets[static_cast<std::size_t>(channel)] : -1;
        }

        /// @brief 前のフレームの Draw で写した表示用の的（写していなければ nullptr。Game の窓が見えず、メインの視点を描かなかったフレームも nullptr）。
        [[nodiscard]] const RenderTarget* FindDebugTargetViewImage(DebugTargetViewChannel channel = DebugTargetViewChannel::Panel) const {
            const auto index = static_cast<std::size_t>(channel);
            return m_debugTargetViewImages[index] != nullptr && m_debugTargetViewDrawIndices[index] == m_drawIndex ? m_debugTargetViewImages[index] : nullptr;
        }
#endif

    private:
        /// @brief 標準のシェーダーの表の全部の行を読む（1 行でも読めなければ false）。
        [[nodiscard]] bool LoadStandardShaders();

        /// @brief 1×1 の白を作る（ResourceUploader で 1 回写して待つ。フレームの前なので止まらない）。
        [[nodiscard]] bool CreateWhiteTexture();

        /// @brief b9 のテクスチャの番号を、全部（場面の TLAS の番号も）1×1 の白の枡の番号にする（ルートシグネチャを置いた直後に呼ぶ。置かない番号に前の値やごみが残らないように。
        ///        パスは使う番号を自分で置く）。
        void BindWhiteTextureIndices(ID3D12GraphicsCommandList* commandList) const;

        /// @brief 起動時に作る PSO（標準のシェーダーで、裏のバッファと深度バッファ、場面の的（Rgba16Float + D24S8。今の多重サンプルの数）に描く組）を作る
        ///        （最初に作れなかった所で false）。読み直しの後にも呼ぶ（新しい版で作り直す）。
        [[nodiscard]] bool CreateStartupPipelineStates();

        /// @brief 場面の的（今の多重サンプルの数）に描く頻出の PSO（起動時の表の場面の的の行と、測って選んだ両面・透明・粒子の行）を、裏のスレッドで作り始める（12）。
        ///        前の裏の仕事が残っていれば、止めて待ってから始める。起動の終わりと、多重サンプルの数を替えたときに呼ぶ。作れなかった鍵は表が覚える（Error は表が出す）。
        void StartPipelinePrewarm();

        /// @brief 裏の事前生成を止めて待つ（作っている途中の 1 個は作り終える）。Finalize と、次の StartPipelinePrewarm の前に呼ぶ。
        void StopPipelinePrewarm();

        /// @brief この GPU が場面の的の形式で扱える多重サンプルの数を調べて、印（m_isMsaaSampleCountSupported）に覚える（Initialize が 1 回だけ呼ぶ）。
        void DetectMsaaSampleCounts();

        /// @brief requested 以下で、この GPU が扱える一番大きい候補（1 はいつも扱える）。requested と違えば Warn を出す。
        [[nodiscard]] std::uint32_t FindSupportedMsaaSampleCount(std::uint32_t requested) const;

        /// @brief 要求が借りている頂点モーフの差分を、このフレームのリングに写す（MorphOffsetStream::PrepareGpu。1 つの物のサブメッシュは同じ差分を借りるので、2 回目は何もしない）。
        /// @note  Draw の BeginFrame の後（リングの区画を戻す UploadRing::NewFrame が BeginFrame の中にある）、パスの前でだけ呼ぶ。FW11 は BeginFrame の前で
        ///        D3D11 の Map で写していたが、FW12 でその場所に置くと、前のフレームの番号で覚えて、モーフが文も無く消える。CPU の写しだけで GPU の命令は無い。
        ///        リングが溢れたら、そこで止める（Error は UploadRing が出す。残りの物は 0 の差分で描かれるか、リングが溢れた描く側が止まる）。
        void PrepareMorphOffsets(const RenderQueue& queue);

        /// @brief Game の計算の口（GpuCompute）にためた頼み（写す・流す・読み戻す）を、頼みの順に context のリストへ記録する（9e4。Draw が前の束で呼ぶ。主のスレッド）。
        /// @note  流す計算が書くバッファは UNORDERED_ACCESS、読むバッファは NON_PIXEL_SHADER_RESOURCE へ明示に移し、流した後に書いたバッファへ UAV のバリアを置く。
        ///        段の終わりに、触ったバッファを COMMON へ戻す（GpuBuffer の状態の決まり）。描画のシェーダーは、後の束で COMMON のまま読める。
        ///        PSO を作れない・リングが溢れた頼みは飛ばす（Error は PipelineStateCache か UploadRing が出す）。
        void RecordGameCompute(RenderContext& context);

        /// @brief 視点 1 つ分の点光源とスポットを、絞って（CullPunctualLights）、箱に振り分けて（BuildLightClusterLists）、光の記録と箱の表と光の番号の列を
        ///        UploadRing に書き、その視点の LightCB（b8）を書く（置くのは呼ぶ側と BindFrameBindings）。数を m_punctualLightStats に入れる（9e5a）。
        ///        影を落とす印のある光に、影の絵の枠を配り（AllocatePunctualShadows）、枠の記録もリングに書いて、viewFrame.m_punctualShadows に入れる（9e5b）。
        /// @param viewFrame 視点（番号と、カメラの行列と位置。点の光の影の枠を書き込む）
        /// @param lights    場面の点光源とスポット（RenderFrame::m_punctualLights。描かない視点には、空の列を渡す。LightCB は 0 個で書く）
        /// @return UploadRing から切り出せなければ false（Error は UploadRing が出す。呼ぶ側は、このフレームを描かずに終える）
        [[nodiscard]] bool WritePunctualLights(RenderViewFrame& viewFrame, std::span<const PunctualLightData> lights);
        /// @brief 視点の FrameCB に前のフレームの view-projection を入れ（SelectPreviousViewProjection）、このフレームの行列を覚える（モーションベクトル。TAA の t1）。
        /// @param view           視点の番号
        /// @param outputWidth    視点の出力の幅（画素。大きさが変わったフレームは、前の行列を使わない）
        /// @param outputHeight   視点の出力の高さ（画素）
        /// @param frameConstants MakeFrameConstants で作った値（g_viewProjection を読み、g_previousViewProjection と g_motionVectorReprojection と、前の world の列の場所を書く）
        void ApplyPreviousViewProjection(RenderViewId view, int outputWidth, int outputHeight, FrameCB& frameConstants);
        /// @brief 頼まれたフレームなら、前の world の列（PreviousWorldEntry の並び。物の表と同じ番号）をアップロードのリングから切り出す（FrameCB を書く前。中身は
        ///        物の表の番号を振った後に FillPreviousWorldTable が書く）。切り出せなければ、このフレームは列なし（Error は UploadRing が出す）。
        void AllocatePreviousWorldTable(const RenderQueue& queue);
        /// @brief 切り出した前の world の列に、要求ごとの前の world（前が無い要求と草木は今の world）を書く（TryWriteObjectTable の後。DOD-1 の ③ と同じ番号）。
        void FillPreviousWorldTable(const RenderQueue& queue);

        /// @brief Engine のパスの計算シェーダー（LoadEngineComputeShader）の 1 項目（9e4）。
        struct EngineComputeShaderEntry {
            std::string m_stem;                      ///< 拡張子の無い名前（EngineAssets/Shaders/<m_stem>.hlsl）
            std::shared_ptr<ComputeShader> m_shader; ///< Finalize まで持つ（PSO の表の鍵が番地と版なので）
#if ENGINE_DEBUG_TOOLS
            std::optional<ShaderInterface> m_builtInterface; ///< 起動したときに読んだ .cso の形（読めなければ読み直さない）
#endif
        };

        /// @brief 同じ番号の組を最後に使ったフレームの GPU の時間（GraphicsDevice::GetCompletedGpuTimings。ms。直接と計算のリストの分）を、区切りの名前ごとに FrameTimings に足す
        ///        （BeginFrame の後に呼ぶ。クエリが無ければ何もしない）。
        void AddCompletedGpuTimings();

        /// @brief EndFrame を CPU の区切りとして測って呼び、フレーム全体の CPU の時間を足して、FrameTimings のフレームを終える（Draw の終わりと、描かずに戻る道）。
        /// @param drawStart Draw の始めの時刻
        /// @param slotOrder EndFrame に出す束の順（最後の束は開いたまま渡す。描かずに戻る道は前の束だけ）
        void EndFrameAndRecordTimings(std::chrono::steady_clock::time_point drawStart, std::span<const std::uint32_t> slotOrder);

        /// @brief 記録の束の番号（GraphicsDevice::kCommandListSlotCount の 4 本。EndFrame に出す順でもある）。
        static constexpr std::uint32_t kPreSlot = 0;                                                                 ///< 前の束（BeginFrame の消去、空から作る環境の光の作り直し（9e1c）、FrameConstants、計算のキューを使わないフレームの RaytracingScene、Debug の最後の的の遷移と消去。主）
        static constexpr std::uint32_t kShadowSlot = 1;                                                              ///< 影の束（RecordingBatch::Shadow。ワーカー）
        static constexpr std::uint32_t kSceneSlot = 2;                                                               ///< 場面の束（RecordingBatch::Scene。主）
        static constexpr std::uint32_t kMainSlot = 3;                                                                ///< 後の束（RecordingBatch::Main。主。全部そろってから。EndFrame が閉じる）
        static constexpr std::array<std::uint32_t, 4> kSlotOrder = { kPreSlot, kShadowSlot, kSceneSlot, kMainSlot }; ///< 全部の束を出す順
        static constexpr std::array<std::uint32_t, 1> kPreSlotOnlyOrder = { kPreSlot };                              ///< 描かずに戻る道（前の束だけ）
        static_assert(kMainSlot + 1 == GraphicsDevice::kCommandListSlotCount, "the recording batches must use all the command list slots.");

        /// @brief 束ごとの物（7d の ③）。
        struct BatchState {
            ResourceStateTracker m_stateTracker;         ///< この束の遷移の列（RenderContext::m_stateTracker。束の中で出し切る）
            std::vector<FrameTimingSample> m_cpuSamples; ///< この束の記録で測った CPU の時間（全部の束がそろってから、主が FrameTimings に足す）
            RenderTarget* m_endTarget = nullptr;         ///< 束の終わりの描く先（次の束の頭に引き継ぐ。nullptr は出力）
        };

        /// @brief 影の束か場面の束のパスを、束のリストに記録する（束の頭の結び付けを置き、パスを順に Draw し、束の終わりの描く先を覚えて、リストを閉じる）。
        /// @param batch         記録する束（Shadow か Scene。m_batchPasses の番号。後の束は RecordMainBatch）
        /// @param slot          リストの番号（kShadowSlot など）
        /// @param frame         このフレームの値
        /// @param viewFrame     この束で描く視点の値（8c-2。Draw の間だけ有効な借用）
        /// @param initialTarget 束の頭の描く先（nullptr は出力）
        /// @param isMainThread  主のスレッドが記録するか（GraphicsDevice::OpenCommandList の isMainThreadList）
        /// @note  ワーカーのスレッドから呼ばれることがある（影の束）。触るのは、その束の物（リスト、遷移の列、CPU の時間の列）と、スレッド安全な物（リング、PSO の表）だけ。
        void RecordBatch(RecordingBatch batch, std::uint32_t slot, const RenderFrame& frame, const RenderViewFrame& viewFrame, RenderTarget* initialTarget, bool isMainThread);

        /// @brief 後の束を、後の束のリストに記録する（主。全部の束がそろってから）。メインの視点のパス（最後に描くパスを除く）→ 編集用の視点（あれば。8c-2）→
        ///        最後に描くパス（ImGuiPass）の順。リストは閉じずに戻る（EndFrame が閉じて出す）。
        /// @param frame           このフレームの値（編集用の視点を描く前に、要求を編集用のカメラの位置で並べ直すので、const でない）
        /// @param mainViewFrame      メインの視点の値
        /// @param shouldDrawMainView メインの視点のパスを描くか（Debug の Game の窓の絵が見えないフレームは false。最後に描くパスは、どちらでも描く。8c-2）
        /// @param editorViewFrame    編集用の視点の値（描かないフレームと Release は nullptr）
        /// @param editorViewRingBytes 編集用の視点が、リングの区画の残りを数えずに切り出す量の見積もり（影の束と場面の束で使った量。メインの視点も描くフレームだけ。
        ///                           ほかは 0）。メインの視点の「入る分だけ切り出す」パスは、これと後のパスの枠を区画の終わりに残す（8c-2）
        /// @param initialTarget      束の頭の描く先（場面の束の終わりの描く先。nullptr は出力）
        void RecordMainBatch(RenderFrame& frame, const RenderViewFrame& mainViewFrame, bool shouldDrawMainView, const RenderViewFrame* editorViewFrame, std::uint64_t editorViewRingBytes,
            RenderTarget* initialTarget);

        /// @brief 束の頭の結び付けを置く（ルートシグネチャ、b0・b8、テクスチャの番号（白、影の絵、TLAS と幾何の表）、描く先と Viewport と Scissor、
        ///        context の出力の大きさと的）。RestoreFrameBindings と同じ物。b0 と出力は、context の視点（m_viewFrame.m_id）の物を置く（8c-2）。
        /// @param initialTarget 置く描く先（nullptr は出力）
        void BindFrameBindings(RenderContext& context, RenderTarget* initialTarget);

        /// @brief 視点 1 つ分の、視錐台のカリングの印を作る（m_objectSpheres を、視点の視錐台と、影の段ごとの箱（近い面は見ない）で試し、m_visibleObjects と
        ///        m_shadowCasterObjects に書いて、viewFrame の印に貸す。DOD-2a の ①）。視錐台を作れない行列（つぶれた行列）の視点と段は、印を空のまま（全部描く）。
        /// @return その視点の数
        FrustumCullingStats CullViewObjects(RenderViewFrame& viewFrame);

#if ENGINE_DEBUG_TOOLS
        /// @brief 編集用の視点（8c-2）を、後の束のリストに記録する（要求を編集用のカメラの位置で並べ直し、束の頭と同じ結び付けを編集用の物で置いて、
        ///        IRenderPass::IsDrawnInEditorView が true のパスを、足した順に Draw する）。
        /// @param handle    後の束のリスト（開いている）
        /// @param frame     このフレームの値（要求を並べ直す）
        /// @param viewFrame 編集用の視点の値
        /// @param ringBytes 編集用の視点が、リングの区画の残りを数えずに切り出す量の見積もり（0 なら見ない）。区画の残りが足りなければ、描かずに Warn を 1 回出す
        /// @note  全体を 1 つの区切り「EditorView」で測り、中のパスには GPU のマーカーだけを付ける（メインの視点の同じ名前の行と、時間を混ぜない）。
        ///        編集用の的は、前の束の終わりで描く状態にして消してあり、最後に描くパス（ImGuiPass）が読む状態にする。
        void RecordEditorView(const GraphicsDevice::CommandListHandle& handle, RenderFrame& frame, const RenderViewFrame& viewFrame, std::uint64_t ringBytes);

        /// @brief 空から作る環境の光の、キューブマップ（EnvironmentCube。6 面の TEXTURE2DARRAY、ミップ 7）と球面調和（EnvironmentHarmonics。9 × 1）の 2 行を、途中の的の
        ///        一覧に足す（9e1c の c②。Initialize が、全部を作れた後、パスを足す前に 1 回呼ぶので、一覧の頭に並ぶ）。
        void RegisterEnvironmentDebugTargets();

        /// @brief 起動したときに読んだ .cso の形（表が使う .cso を、ファイルの名前ごとにリフレクション）を覚える（読み直しが比べる相手）。
        /// @note  読めなければ Error を出し、読み直しを断る（起動は続ける）。Initialize の最後に呼ぶ。
        void RememberBuiltShaderInterfaces();
#endif

        GraphicsDevice* m_device = nullptr;      ///< 借用。Application が所有する
        std::filesystem::path m_shaderDirectory; ///< 標準のシェーダー（.cso）のフォルダ
        int m_outputWidth = 0;                   ///< 出力の幅（GetOutputWidth。Initialize で裏のバッファの大きさにし、ResizeOutput で替える）
        int m_outputHeight = 0;                  ///< 出力の高さ（同じ）
        std::vector<std::unique_ptr<IRenderPass>> m_passes;
        RootSignature m_rootSignature;                                                                                   ///< Engine で 1 本（PSO より長く生きる。Finalize の順）
        ComputeRootSignature m_computeRootSignature;                                                                     ///< 標準の計算のルートシグネチャ（Engine で 1 本。計算の PSO より長く生きる。9e4）
        PipelineStateCache m_pipelineStates;                                                                             ///< 鍵ごとの PSO（パスが借りる）
        std::array<std::shared_ptr<Shader>, static_cast<std::size_t>(StandardShader::Count)> m_standardShaders;          ///< 標準のシェーダー（パスと Material が共有する）
        Texture m_whiteTexture;                                                                                          ///< パスが借りる 1×1 の白（テクスチャの無い Material の番号 0〜3 と 9〜11。Draw の頭でテクスチャの番号を全部これにする。1 段だけの、変更しない資源。Finalize で遅延解放の列へ）
        /// 視点ごとの、前のフレームの view-projection の覚え（FrameCB の g_previousViewProjection。モーションベクトル。TAA の t1）
        std::array<MotionVectorViewHistory, static_cast<std::size_t>(RenderViewId::Count)> m_motionVectorHistories;
        bool m_isPreviousWorldTableRequested = false;           ///< 次の Draw で前の world の列を書くか（RequestPreviousWorldTable。Draw が下ろす）
        std::optional<UploadAllocation> m_previousWorldTable;   ///< このフレームの前の world の列（頼まれて切り出せたフレームだけ）
        bool m_isPreviousWorldTableFilled = false;              ///< 前の world の列に中身を書いたか（物の表を書けなかったフレームは false）
        std::array<ConstantBuffer<FrameCB>, static_cast<std::size_t>(RenderViewId::Count)> m_frameConstants;             ///< b0（視点ごとの、フレームの値。Draw の頭でリングに書き、束の頭と、編集用の視点の頭で置く。8c-2 から視点ごと）
        std::array<ConstantBuffer<LightCB>, static_cast<std::size_t>(RenderViewId::Count)> m_lightConstants;             ///< b8（視点ごとの、点光源とスポット。FrameCB と一緒に書き、束の頭と、編集用の視点の頭で置く。ほかのパスは b8 を使わない。9e5a から視点ごと）
        std::array<VisiblePunctualLights, static_cast<std::size_t>(RenderViewId::Count)> m_visibleLights;                ///< 視点ごとの、見えている点光源とスポット（Draw の頭で絞る。列は、フレームをまたいで使い回す。9e5a）
        std::array<PunctualShadowAllocation, static_cast<std::size_t>(RenderViewId::Count)> m_punctualShadowAllocations; ///< 視点ごとの、点の光の影の枠の配り（9e5b）
        bool m_isPunctualShadowPassAvailable = false;                                                                    ///< PunctualShadowPass が SetPunctualShadowPassAvailable で知らせたか（9e5b）
        std::uint32_t m_punctualShadowMapSrvIndex = 0;                                                                   ///< 点の光の影の絵の SRV の枡の番号（9e5b）
        bool m_hasWarnedPunctualShadowTiles = false;                                                                     ///< 影の枠が足りずに影なしにした光がある Warn を出したか（足りるようになったら戻す。9e5b）
        bool m_hasWarnedPunctualCookies = false; ///< 模様の記録が足りずに模様なしにした光がある Warn を出したか（足りるようになったら戻す。9e5b の b④）
        bool m_hasWarnedPunctualLightLimit = false;                                                                      ///< 見えている点光源とスポットが上限（kMaxVisiblePunctualLights）を超えた Warn を出したか（超えなくなったら戻す。9e5a）
        std::array<LightClusterLists, static_cast<std::size_t>(RenderViewId::Count)> m_lightClusterLists;                ///< 視点ごとの、光の箱の表と光の番号の列（Draw の頭で振り分ける。列は、フレームをまたいで使い回す。9e5a）
        bool m_isLightClusteringEnabled = true;                                                                          ///< 点光源とスポットを、光の箱の列で回すか（SetLightClusteringEnabled。9e5a）
        bool m_hasWarnedLightClusterIndexLimit = false;                                                                  ///< 光の番号の列が上限（kMaxLightClusterIndices）を超えて、箱に入らない光が出た Warn を出したか（出なくなったら戻す。9e5a）
        std::array<PunctualLightStats, static_cast<std::size_t>(RenderViewId::Count)> m_punctualLightStats;              ///< 視点ごとの、点光源とスポットの数（Draw が書く。描かなかった視点は全部 0。9e5a）
        bool m_isCaptureRequested = false;                                                                               ///< 次の Draw で出力を読むか（RequestCapture）
        RaytracingScene m_raytracingScene;                                                                               ///< レイの影の場面の加速構造（RayQuery を使える GPU でだけ Initialize する。7c）
        bool m_hasWarnedRayTracedShadowUnsupported = false;                                                              ///< レイの影を頼まれたが GPU が対応していない Warn を出したか
        bool m_hasWarnedAmbientOcclusionUnsupported = false;                                                             ///< 遮蔽（AO）を頼まれたが GPU が対応していない Warn を出したか（7c-2）
        std::vector<const IShadowCasterDrawer*> m_shadowCasterDrawers;                                                   ///< 影を落とす追加の描き手（借用。登録の順。b③）
        bool m_isShadowPassAvailable = false;                                                                            ///< ShadowPass が SetShadowPassAvailable で知らせたか
        std::optional<ImageData> m_capturedImage;                                                                        ///< 読んだ絵（TryTakeCapturedImage で取り出す）
        FrameTimings m_frameTimings;                                                                                     ///< 描画の時間（区切りごとの CPU と GPU。Draw が足す。7d）
        bool m_isAsyncComputeEnabled = true;                                                                             ///< RaytracingScene::Build を計算のキューに出すか（7d の ②）
        MaterialDebugView m_materialDebugView = MaterialDebugView::None;                                                 ///< メインの視点の、材質の値を色で見る表示（9e1b の ③）
#if ENGINE_DEBUG_TOOLS
        std::optional<RenderViewId> m_pathTracedView;                                                           ///< パストレースで描く視点（SetPathTracedView。PT0）
        PathTracePass* m_pathTracePass = nullptr;                                                               ///< パストレースのパス（借用。AttachPathTracePass）
        std::optional<HdrImageData> m_capturedPathTraceImage;                                                   ///< 撮る頼みのフレームに読んだ蓄積の平均（TryTakeCapturedPathTraceImage で取り出す）
#endif
        std::vector<DebugColorKeyName> m_debugColorKeys;                                                        ///< 名前を付けた色分けの枠（RegisterDebugColorKey。kDebugColorKeyCount まで）
        bool m_isParallelRecordingEnabled = true;                                                               ///< 影の束をワーカーが、場面の束を主が並べて記録するか（7d の ③）
        std::array<BatchState, GraphicsDevice::kCommandListSlotCount> m_batches;                                ///< 束ごとの物（番号は kPreSlot など）
        std::array<std::vector<IRenderPass*>, static_cast<std::size_t>(RecordingBatch::Count)> m_batchPasses;   ///< 束ごとのパス（m_passes の借用。描く順）
        IRenderPass* m_lastPass = nullptr;                                                                      ///< 後の束の最後に描くパス（IsDrawnLast。ImGuiPass。無ければ nullptr。m_passes の借用。8c-1）
        WorkerThreads m_workers;                                                                                ///< 影の束を記録するワーカー（1 本。CPU が 1 つなら 0 本）
        std::optional<std::uint32_t> m_shadowMapSrvIndex;                                                       ///< 影の絵の SRV の枡の番号（ShadowPass があるとき。SetShadowPassAvailable）
        std::vector<EngineComputeShaderEntry> m_engineComputeShaders; ///< Engine のパスの計算シェーダー（LoadEngineComputeShader。9e4）
        GpuCompute* m_gpuCompute = nullptr;                           ///< Game の計算の口（借用。SetGpuCompute。9e4）
        bool m_hasWarnedGameComputeCarriedOver = false;               ///< リングの区画の残りが足りずに、Game の計算の頼みを次のフレームへ持ち越したことを Warn したか（1 回だけ。9e4）
        std::optional<RaytracingSceneViews> m_frameRaytracingViews;                                             ///< このフレームの TLAS と幾何の表の番号（レイの影か AO のフレームで、作れたとき）
        std::optional<ObjectTableLocation> m_frameObjectTable;                                                  ///< このフレームの物の表の場所（並べ替えの後に書く。書けなければ空で、描く要求を描かない。DOD-1 の ③）
        AtmosphereTables m_atmosphereTables;                                                                    ///< 大気の表（9e2w の a③。空が on になるまで何も作らない。前の束で環境の光より先に作り直す）
        EnvironmentLighting m_environmentLighting;                                                              ///< 空から作る環境の光（9e1c。前の束の頭で作り直し、束の頭で番号 12・13 を置く。Debug の途中の的の窓の 2 行が、一度作った後だけ読む）
#if ENGINE_DEBUG_TOOLS
        MeshletCullDebug m_meshletCullDebug; ///< メッシュシェーダーの道の塊の数え札と止めた視点（GetMeshletCullDebug。DOD-2 の ⑫b）
        float m_frameEnvironmentIntensity = 0.0f; ///< このフレームの環境の光の強さ（GetFrameEnvironmentIntensity。Debug だけ）
#endif
        bool m_isFrameEnvironmentLightingActive = false;                                                       ///< このフレームに環境の光を使うか（作ってあり、場面の空と環境の光が on。FrameCB の強さと番号 12・13）
        std::array<RenderViewFrame, static_cast<std::size_t>(RenderViewId::Count)> m_viewFrames;               ///< 視点ごとの、このフレームの値（Draw が頭で作り、束の RenderContext が借りる。編集用の視点は、描くフレームだけ作る。8c-2）
        OcclusionStats m_occlusionStats;                                                                       ///< 最後の遮蔽のカリングの数（ReportOcclusionStats）
        std::array<std::uint64_t, 4> m_occlusionStatsSums{};                                                   ///< 走らせた間の数の合計（Finalize の平均）
        std::uint64_t m_occlusionStatsReports = 0;                                                             ///< 受け取った回数
        bool m_isOcclusionCullingEnabled = true;                                                               ///< 遮蔽のカリングをするか（SetOcclusionCullingEnabled。DOD-2 の ⑦）
        MeshShaderPathMode m_meshShaderPathMode = MeshShaderPathMode::Auto;                                    ///< メッシュシェーダーの道の選び（SetMeshShaderPathMode。DOD-2 の ⑩）
        bool m_isFrustumCullingEnabled = true;                                                                 ///< 視錐台のカリングをするか（SetFrustumCullingEnabled。DOD-2a の ①）
        std::vector<BoundingSphere> m_objectSpheres;                                                           ///< このフレームの、物の表の番号ごとのワールドの囲む球（毎フレーム作り直す。入れ物は使い回す）
        std::array<std::vector<std::uint8_t>, static_cast<std::size_t>(RenderViewId::Count)> m_visibleObjects; ///< 視点ごとの見える印（RenderViewFrame::m_visibleObjects が借りる）
        /// 視点と影の段ごとの、段の箱に入る物の印（RenderViewFrame::m_shadowCasterObjects が借りる）
        std::array<std::array<std::vector<std::uint8_t>, ShadowCascades::kMaxCount>, static_cast<std::size_t>(RenderViewId::Count)> m_shadowCasterObjects;
        /// 視点と点の光の影の枠ごとの、枠の視錐台に入る物の印（RenderViewFrame::m_punctualShadowCasterObjects が借りる。9e5b）
        std::array<std::array<std::vector<std::uint8_t>, PunctualShadows::kMaxCount>, static_cast<std::size_t>(RenderViewId::Count)> m_punctualShadowCasterObjects;
        FrustumCullingStats m_frustumCullingStats;                                 ///< 前の Draw の、メインの視点の視錐台のカリングの数（GetFrustumCullingStats）
        std::uint32_t m_msaaSampleCount = 1;                                       ///< 場面の的の多重サンプルのサンプルの数（この GPU が扱える数。GetMsaaSampleCount。9aa）
        std::uint32_t m_requestedMsaaSampleCount = 1;                              ///< 最後に頼まれた数（Initialize か SetMsaaSampleCount。同じ頼みで、下げた Warn を繰り返さないために覚える）
        std::array<bool, kMsaaSampleCounts.size()> m_isMsaaSampleCountSupported{}; ///< 候補ごとの、この GPU が扱えるかの印（Initialize で調べる）
        bool m_isRenderGraphEnabled = false;                                       ///< 後処理を Render Graph の道で描くか（Backlog 16）
        RenderGraphSnapshot m_renderGraphSnapshot;                                 ///< メインの視点の Render Graph の様子（Backlog 16）
#if ENGINE_DEBUG_TOOLS
        std::map<std::string, ShaderInterface> m_builtShaderInterfaces; ///< 起動したときに読んだ .cso の形（ファイルの名前（拡張子なし）ごと）
        bool m_isShaderReloadAvailable = false;                         ///< 起動のときに全部の .cso の形を読めたか（読めなければ読み直さない）
        RenderTarget m_finalTarget;                                     ///< 最後の的（Debug の出力。CreateFinalTarget で作る。8c-1）
        std::array<float, 4> m_finalTargetClearColor{};                 ///< 最後の的を消す色（SetFinalTargetClearColor。作り直しに失敗した後に作るときも、この色で作る）
        bool m_isFinalTargetEnabled = false;                            ///< CreateFinalTarget を呼んだか（作り直しに失敗して的が無い間も true）

        RenderTarget m_editorTarget;                                                                 ///< 編集用の的（編集用の視点の出力。ResizeEditorOutput で作る。消す色は m_finalTargetClearColor。8c-2）
        int m_editorOutputWidth = 0;                                                                 ///< 編集用の視点の出力の幅（ResizeEditorOutput。0 はまだ呼ばれていない）
        int m_editorOutputHeight = 0;                                                                ///< 編集用の視点の出力の高さ（同じ）
        std::array<RenderTarget*, static_cast<std::size_t>(RenderViewId::Count)> m_displayTargets{}; ///< ImGui の窓に出す的（最後の的と編集用の的のうち、作ってある物。Draw が頭で詰め、RenderContext::m_displayTargets が借りる）
        std::size_t m_displayTargetCount = 0;                                                        ///< m_displayTargets の、詰めた数
        bool m_hasWarnedEditorViewRingFull = false;                                                  ///< リングの区画の残りが足りずに、編集用の視点を描かなかったことを Warn したか（1 回だけ。8c-2）

        std::vector<DebugTargetEntry> m_debugTargets;         ///< 途中の的の一覧（RegisterDebugTarget。9e1 の a⑤）

        /// @brief Debug の値の読み戻しの 1 行（RegisterDebugReadback。9e5c）。
        struct DebugReadbackEntry {
            std::string m_name;                   ///< 名前（GetDebugReadbackBytes で引く）
            std::function<GpuBuffer*()> m_source; ///< 写すバッファ（nullptr なら飛ばす）
            GpuReadbackTicket m_ticket;           ///< 読んでいない札（無ければ札なし）
            std::uint64_t m_pendingBytes = 0;     ///< 札の中身の大きさ（記録したときのバッファの大きさ）
            std::vector<std::byte> m_bytes;       ///< 最後に読めた中身
        };
        /// @brief 読み戻しを記録する間のフレームの数（毎フレーム READBACK のバッファを作らないため）。
        static constexpr std::uint64_t kDebugReadbackInterval = 15;
        /// @brief 前の束で、済んだ札を読み、間のフレームごとに次の写しを記録する（主のスレッド）。
        void RecordDebugReadbacks(ID3D12GraphicsCommandList* commandList, ResourceStateTracker& tracker);
        std::vector<DebugReadbackEntry> m_debugReadbacks; ///< Debug の値の読み戻しの一覧（RegisterDebugReadback。9e5c）
        GpuReadback m_debugReadback;                      ///< その読み戻しの部品
        std::uint64_t m_debugReadbackFrame = 0;           ///< 前の束を記録した数（間のフレームを数える）
        static constexpr std::size_t kDebugTargetViewChannelCount = static_cast<std::size_t>(DebugTargetViewChannel::Count);
        std::array<DebugTargetViewRequest, kDebugTargetViewChannelCount> m_debugTargetViewRequests{};       ///< 途中の的の窓と Game の窓の頼み
        std::array<RenderTarget*, kDebugTargetViewChannelCount> m_debugTargetViewImages{};                  ///< 最後に写した表示用の的（DebugTargetViewPass が持つ。借用。Game の窓の分は F9 で読む）
        std::array<int, kDebugTargetViewChannelCount> m_debugTargetViewImageTargets{ -1, -1 };              ///< 最後に写した的の一覧の番号
        std::array<std::uint64_t, kDebugTargetViewChannelCount> m_debugTargetViewDrawIndices{};           ///< 最後に写した Draw の番号（写した Draw の頭で進めた後の m_drawIndex の値）
        std::uint64_t m_drawIndex = 0;                        ///< Draw の数（Draw の頭で 1 進める。写したフレームかを比べるだけに使う）
#endif

        // 頻出の PSO の裏の事前生成（12）
        std::thread m_pipelinePrewarmThread; ///< 頻出の PSO を作る裏のスレッド（StartPipelinePrewarm）
        std::atomic<bool> m_isPipelinePrewarmStopRequested{ false };
    };
} // namespace Engine
