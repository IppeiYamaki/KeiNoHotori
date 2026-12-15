#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "Engine/Graphics/Animation/ModelSkeleton.h"
#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Meshlets.h"
#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"

// HLSL の EngineAssets/Shaders/Common.hlsli の cbuffer と資源（テクスチャ、サンプラー）に対応する C++ の構造体とスロット番号。
// どちらかを変えたら、同じコミットでもう一方も直す（DX11-CB-001、DX11-HLSL-013）。

namespace Engine {
    /// @brief b0: フレームごとの値（FrameBuffer）。
    inline constexpr std::uint32_t kFrameBufferSlot = 0;
    /// @brief b1: 物の表のルート定数（ObjectBuffer。表の場所と描く物の番号。物ごとの値は、物の表（ObjectData）から読む。DOD-1 の ③）。
    inline constexpr std::uint32_t kObjectBufferSlot = 1;
    /// @brief b2: マテリアルごとの値（MaterialBuffer）。
    inline constexpr std::uint32_t kMaterialBufferSlot = 2;
    /// @brief b3: 輪郭線の値（OutlineBuffer。OutlinePass が Material ごとに書く）。
    inline constexpr std::uint32_t kOutlineBufferSlot = 3;
    /// @brief b4: スキンの骨の行（SkinBuffer。スキンの要求を描くパスの SkinnedDrawBindings が、UploadRing から切り出して書き、ルート CBV で置く）。
    inline constexpr std::uint32_t kSkinBufferSlot = 4;
    // テクスチャは b9 のルート定数（TextureIndexBuffer）に枡の番号で置き、シェーダーが ResourceDescriptorHeap[番号] で引く（Bindless。FW12-GPU-001）。
    // k*TextureSlot と kShadowMapSlot は、ルート定数の中の値の位置（FW11 の t の番号と同じ）
    /// @brief テクスチャの番号 0: Material の基本色のテクスチャ（Common.hlsli の g_baseColorTextureIndex。GetBaseColorTexture）。
    inline constexpr std::uint32_t kBaseColorTextureSlot = 0;
    /// @brief テクスチャの番号 1: Material のトゥーンのテクスチャ（Common.hlsli の g_toonTextureIndex。GetToonTexture）。
    inline constexpr std::uint32_t kToonTextureSlot = 1;
    /// @brief テクスチャの番号 2: Material のスフィアのテクスチャ（Common.hlsli の g_sphereTextureIndex。GetSphereTexture）。
    inline constexpr std::uint32_t kSphereTextureSlot = 2;
    /// @brief テクスチャの番号 3: Material の法線マップ（Common.hlsli の g_normalTextureIndex。GetNormalTexture。データの絵で、glTF の形の緑が上。Pbr のシェーダーが読む。9e1b。描く部品は、中身のある法線マップがあるときだけ MaterialCB の印 kMaterialFlagNormalMap を立て、シェーダーは印が無ければ読まない）。
    inline constexpr std::uint32_t kNormalTextureSlot = 3;
    /// @brief s0: 線形で繰り返すサンプラー（Common.hlsli の g_LinearWrapSampler。RootSignature.cpp の static sampler）。
    inline constexpr std::uint32_t kLinearWrapSamplerSlot = 0;
    /// @brief s1: 線形で端を伸ばすサンプラー（Common.hlsli の g_LinearClampSampler。static sampler）。
    inline constexpr std::uint32_t kLinearClampSamplerSlot = 1;
    // 描く部品（RenderItemDrawer）は、Material の番号 0〜3 と 9〜11 に Texture の枡の番号を置く（無い物は 1×1 の白）。サンプラーは static sampler なので、置く物は無い
    // （D3D11 の PSSetSamplers に当たる物は無い）
    static_assert(kToonTextureSlot == kBaseColorTextureSlot + 1 && kSphereTextureSlot == kBaseColorTextureSlot + 2 && kNormalTextureSlot == kBaseColorTextureSlot + 3);
    static_assert(kLinearClampSamplerSlot == kLinearWrapSamplerSlot + 1);
    /// @brief b5: ShadowPass が今描いている段の行列（ShadowCasterBuffer。影の VS だけが読む）。
    inline constexpr std::uint32_t kShadowCasterBufferSlot = 5;
    /// @brief テクスチャの番号 4: 影の絵（Common.hlsli の g_shadowMapIndex。GetShadowMap。ShadowPass が描いた後に置く。外す必要は無い（影の無いフレームは
    ///        g_shadowCascadeCount が 0 で読まない））。
    inline constexpr std::uint32_t kShadowMapSlot = 4;
    /// @brief s2: 影の絵を比べて読むサンプラー（Common.hlsli の g_ShadowComparisonSampler。static sampler なので置く物は無い）。
    inline constexpr std::uint32_t kShadowComparisonSamplerSlot = 2;
    // s0〜s2 は RootSignature.cpp の static sampler の並び
    static_assert(kShadowComparisonSamplerSlot == kLinearClampSamplerSlot + 1);
    /// @brief b6: ポストエフェクトの値（PostEffectBuffer。ブルームと出口の色（トーンマップ、露出、ディザ）。PostEffectPass が Draw のたびに（Debug で編集用の視点も描くフレームは視点ごとに 1 回ずつ）書き、ブルームの抽出と合成の PS が読む）。
    inline constexpr std::uint32_t kPostEffectBufferSlot = 6;
    /// @brief テクスチャの番号 5: ポストエフェクトの入力（Common.hlsli の g_postEffectSourceTextureIndex。GetPostEffectSourceTexture。場面の的の色か、
    ///        1 つ前のブルームの段か、FXAA の中間の的。PostEffectPass が置く。遮蔽（AO。7c-2）のぼかした的も、AmbientOcclusionPass が掛ける全画面の段で置く。
    ///        多重サンプル（9aa）の解決では、SceneTargetPass が多重サンプルの色か深度（Texture2DMS）を置く）。Debug の途中の的の窓（DebugTargetViewPass。9e1a）も、
    ///        写す的の SRV をここに置く（TEXTURE2D か、環境のキューブマップの 6 面を並べた TEXTURE2DARRAY（9e1c）。DebugTargetViewPS が、一覧の行の形の一様な分かれ道の
    ///        中でだけ、その型で引く）。
    inline constexpr std::uint32_t kPostEffectSourceTextureSlot = 5;
    /// @brief テクスチャの番号 6: 合成が読むブルームの 0 段（Common.hlsli の g_bloomTextureIndex。GetBloomTexture。ブルームを描かないフレームは RenderSystem の
    ///        1×1 の白で、強さ 0 で足す。場面の色を置くと、場面の的の inf × 0 が NaN になる。PostEffectPass が置く）。
    inline constexpr std::uint32_t kBloomTextureSlot = 6;
    /// @brief テクスチャの番号 7: 場面の TLAS（Common.hlsli の g_sceneAccelerationStructureIndex。GetSceneAccelerationStructure。レイの影の版の PS だけが読む。
    ///        テクスチャではないが、同じルート定数で番号を渡す。遮蔽（AO。7c-2）のレイ生成は、同じ枡の番号を AmbientOcclusionCB で受ける。7c）。
    inline constexpr std::uint32_t kSceneAccelerationStructureSlot = 7;
    /// @brief テクスチャの番号 8: 場面の幾何の表（Common.hlsli の g_raytracingGeometryTableIndex。GetRaytracingGeometryTable。RaytracingGeometryEntry の
    ///        並びの生の SRV。レイの影の版の PS が、不透明でない候補の三角形で読む。7c）。
    inline constexpr std::uint32_t kRaytracingGeometryTableSlot = 8;
    /// @brief テクスチャの番号 9: Material の金属と粗さのテクスチャ（Common.hlsli の g_metallicRoughnessTextureIndex。G が粗さ、B が金属。データの絵。PBR のシェーダーが s0 で読む。9e1）。
    inline constexpr std::uint32_t kMetallicRoughnessTextureSlot = 9;
    /// @brief テクスチャの番号 10: Material の遮蔽のテクスチャ（g_occlusionTextureIndex。R を読む。データの絵。9e1）。
    inline constexpr std::uint32_t kOcclusionTextureSlot = 10;
    /// @brief テクスチャの番号 11: Material の PBR の発光のテクスチャ（g_emissiveTextureIndex。色の絵。9e1）。
    inline constexpr std::uint32_t kEmissiveTextureSlot = 11;
    /// @brief テクスチャの番号 12: 空から作る環境のキューブマップ（g_environmentMapIndex。環境の光の鏡面。ミップ = 粗さ。環境の光が off のフレームは白の 2D で、
    ///        シェーダーは読まない。9e1c）。
    inline constexpr std::uint32_t kEnvironmentMapTextureSlot = 12;
    /// @brief テクスチャの番号 13: 空から作る環境の球面調和の係数（g_environmentHarmonicsIndex。9 × 1。環境の光の拡散。off のフレームは白で、読まない。9e1c）。
    inline constexpr std::uint32_t kEnvironmentHarmonicsTextureSlot = 13;
    /// @brief テクスチャの番号 14: Material の苔の基本色のテクスチャ（g_mossTextureIndex。色の絵。三平面で貼る。苔の印が立つ Material だけが読む。無ければ白で、苔の色だけ。
    ///        9e2n の続きの岩 R2）。
    inline constexpr std::uint32_t kMossTextureSlot = 14;
    // ルート定数の中の位置なので、0 から隙間なく並べる。材質（0〜3）、影（4）、ポスト（5〜6）、レイトレーシング（7〜8）、PBR の材質（9〜11。9e1b）、環境の光（12〜13。9e1c）の順
    static_assert(kBloomTextureSlot == kPostEffectSourceTextureSlot + 1 && kPostEffectSourceTextureSlot == kShadowMapSlot + 1 && kShadowMapSlot == kNormalTextureSlot + 1);
    static_assert(kSceneAccelerationStructureSlot == kBloomTextureSlot + 1 && kRaytracingGeometryTableSlot == kSceneAccelerationStructureSlot + 1);
    // 9e1 の PBR の材質の番号は、今の番号を動かさずに後ろへ足す（番号 3 の法線マップは、予約だった番号を使う）
    static_assert(kMetallicRoughnessTextureSlot == kRaytracingGeometryTableSlot + 1 && kOcclusionTextureSlot == kMetallicRoughnessTextureSlot + 1 &&
        kEmissiveTextureSlot == kOcclusionTextureSlot + 1);
    // 9e1c の環境の光の番号も、後ろへ足す
    static_assert(kEnvironmentMapTextureSlot == kEmissiveTextureSlot + 1 && kEnvironmentHarmonicsTextureSlot == kEnvironmentMapTextureSlot + 1);
    // 岩 R2 の苔の絵の番号も、後ろへ足す
    static_assert(kMossTextureSlot == kEnvironmentHarmonicsTextureSlot + 1);
    /// @brief b7: 空の値（SkyBuffer。SkyPass が、空が on の視点の Draw のたびに書き、SkyVS と SkyPS が読む。空から作る環境の光（9e1c）の
    ///        EnvironmentLighting も、作り直すフレームに自分の SkyCB を計算のルートシグネチャの同じ番号に置き、2 つの計算シェーダーが読む）。
    inline constexpr std::uint32_t kSkyBufferSlot = 7;
    /// @brief b8: 点光源とスポット（LightBuffer。RenderSystem が、フレームの始めに、視点ごとに書き（WritePunctualLights）、束の頭で、その視点の物を置く。
    ///        Lit・Toon・Pbr・MToon のピクセルシェーダー（PunctualLights.hlsli と LightClusters.hlsli）が読む）。
    inline constexpr std::uint32_t kLightBufferSlot = 8;
    /// @brief b9: テクスチャの番号（TextureIndexBuffer。32 ビットの値 kTextureIndexCount 個のルート定数。値の位置は k*TextureSlot と kShadowMapSlot）。
    inline constexpr std::uint32_t kTextureIndexBufferSlot = 9;
    /// @brief テクスチャの番号の数（b9 のルート定数の 32 ビットの値の数）。
    inline constexpr std::uint32_t kTextureIndexCount = kMossTextureSlot + 1;
    /// @brief b10: メッシュシェーダーが引く物（MeshletBuffer。メッシュレットの表と頂点などのバッファの枡の番号と、描くサブメッシュのメッシュレットの範囲。OutlinePass が
    ///        メッシュシェーダーの要求ごとに UploadRing に書いてルート CBV で置く。読むのはメッシュシェーダーだけ（visibility は ALL。MESH にすると、メッシュシェーダーの無い
    ///        GPU でルートシグネチャを作れない。RootSignature.cpp）。7b）。
    inline constexpr std::uint32_t kMeshletBufferSlot = 10;
    /// @brief 1 つの視点で使う点光源とスポットの数の上限（場面に置く数の上限は無い。RenderSystem が、視点ごとに、届く光だけに絞る。絞った後がこの数を
    ///        超えたら、カメラに近い光を残す。PunctualLightCulling.h。光の記録は UploadRing に並べるので、シェーダーの側に同じ数の定数は無い。
    ///        一番多いときの光の記録は 48 バイト × 4,096 = 約 192 KB。9e5a）。
    inline constexpr std::uint32_t kMaxVisiblePunctualLights = 4096;
    /// @brief 光の箱（クラスター）の格子の数の既定（横 × 縦 × 奥 = 8,064 個。視錐台を、画面の横と縦と、ビューの深さに切る。RenderSystem が、視点ごとに、
    ///        箱ごとの「届く光の番号の列」を作ってリングに書き、Lit・Toon・Pbr のピクセルシェーダーが、画素の箱の列の光だけを回す。LightClusterGrid.h と
    ///        LightClusters.hlsli。数は LightCB で渡すので、シェーダーの側に同じ数の定数は無い。9e5a）。
    /// @note  横 24 × 縦 14 は、16:9 の画面で、箱がほぼ正方形（1280 × 720 で約 53 画素）。測った値（小さい光 1,024 個の見本。内蔵の Intel の不透明のパス）:
    ///        16 × 9 で 11.6 ms、24 × 14 で 9.5 ms、32 × 18 で 8.4 ms（格子の数を比べた時の値。最後に測った値は、README の「たくさんの光」）。
    ///        細かいほど箱の列が短くなるが、列の長さの合計は増える（同じ見本の 4,096 個で、
    ///        32,132 → 52,280 → 74,684。32 × 18 は上限を超える）。光が大きくて多い場面で列が上限を超えるときは、その視点のフレームだけ、
    ///        格子を粗くして作り直す（BuildLightClusterLists。箱の表は 4 バイト × 8,064 = 約 32 KB）。
    inline constexpr std::uint32_t kLightClusterCountX = 24;
    inline constexpr std::uint32_t kLightClusterCountY = 14;
    inline constexpr std::uint32_t kLightClusterCountZ = 24;
    /// @brief 光の箱の奥の切り方の、手前の端の深さの下限（m）。奥は、見えている光がある深さの範囲（手前の端はこの値より近くせず、奥の端は遠い面より
    ///        遠くしない）を、同じ比で奥の数に分ける（FitLightClusterDepthRange。光の無い深さまで細かく切らない）。範囲より手前の位置は最初の 1 枚、
    ///        奥の位置は最後の 1 枚に入る。
    inline constexpr float kLightClusterNearDepth = 0.5f;
    /// @brief 光の箱の奥の切り方の、範囲の比（奥の端 ÷ 手前の端）の下限。光のある深さの範囲がこれより狭ければ、奥の端を広げる（枚を薄くしすぎると、
    ///        奥の番号を出す式（log2(深さ) × 掛け算の値 + 足し算の値）の掛け算の値が大きくなり、GPU と CPU の最後の桁の違いが、箱の範囲を広げる分
    ///        （LightClusterGrid.cpp の kClusterRangeMargin）を超える。比 2 なら、掛け算の値は奥の数（24）まで）。
    inline constexpr float kLightClusterMinDepthRatio = 2.0f;
    /// @brief 1 つの視点の、光の番号の列の長さの上限（箱ごとの列を全部つないだ長さ。超えるときは、格子を粗くして作り直す（光は外れない）。いちばん粗い
    ///        格子でも超えるとき（この値が、見えている光の数より小さい）だけ、カメラに近い光から先に入れて、入らなかった光を外す。
    ///        一番多いときは 4 バイト × 65,536 = 約 256 KB）。
    inline constexpr std::uint32_t kMaxLightClusterIndices = 65536;
    /// @brief 光の箱を作らない、見えている光の数の上限（この数以下の視点は、箱を作らずに、見えている光を全部回す。LightClusterGrid.h の
    ///        ShouldUseLightClusters）。箱の表を引く手間（画素ごとに、位置から箱の番号を出して、表と番号の列を読む）は、届かない光 1 個強の式と同じ
    ///        重さなので（内蔵の GPU で測った。README の「たくさんの光」）、光が 1〜2 個の場面（既定の場面など）は、全部回す方が軽い。3 個では差が
    ///        小さく、4 個からは箱の方が軽い。足す値は、どちらの形でも、ビットまで同じ。
    inline constexpr std::uint32_t kMaxUnclusteredPunctualLights = 2;
    /// @brief 光の箱の表の 1 つ分（uint 1 つ）の分け方: 下の kLightClusterCountShift ビットが列の頭の位置、その上が数（HLSL の LIGHT_CLUSTER_COUNT_SHIFT と
    ///        LIGHT_CLUSTER_OFFSET_MASK。LightClusters.hlsli）。
    inline constexpr std::uint32_t kLightClusterCountShift = 19;
    inline constexpr std::uint32_t kLightClusterOffsetMask = (1u << kLightClusterCountShift) - 1u;
    static_assert(kMaxLightClusterIndices <= kLightClusterOffsetMask && kMaxVisiblePunctualLights <= (0xFFFFFFFFu >> kLightClusterCountShift),
        "The light cluster table entry cannot hold the index offset or the light count.");
    /// @brief LightCB の g_lightClusterFlags の印: 箱を使わずに、見えている光を全部回す（HLSL の LIGHT_CLUSTER_FLAG_ALL_LIGHTS）。
    inline constexpr std::uint32_t kLightClusterFlagAllLights = 1u << 0;
    static_assert(kLightClusterCountShift == 19 && kLightClusterFlagAllLights == (1u << 0),
        "LightClusters.hlsli's LIGHT_CLUSTER_COUNT_SHIFT and LIGHT_CLUSTER_FLAG_ALL_LIGHTS must be updated together.");

    /// @brief 影の段の数の上限（HLSL の SHADOW_MAX_CASCADES）。
    inline constexpr std::uint32_t kMaxShadowCascades = 4;
    /// @brief 影の絵（アトラス）の 1 辺の画素の数と、1 行に並べる段の枠の数（Shadow.hlsli の SHADOW_ATLAS_SIZE と SHADOW_ATLAS_TILES_PER_ROW）。
    ///        枠は 2 × 2 で、1 枠 1024 × 1024。段 i の枠は、左上から (i % 2, i / 2)。
    inline constexpr std::uint32_t kShadowAtlasSize = 2048;
    inline constexpr std::uint32_t kShadowAtlasTilesPerRow = 2;
    inline constexpr std::uint32_t kShadowTileSize = kShadowAtlasSize / kShadowAtlasTilesPerRow;
    static_assert(kShadowAtlasTilesPerRow * kShadowAtlasTilesPerRow >= kMaxShadowCascades);
    /// @brief 受ける側が、段の終わりのこの割合の帯で次の段と混ぜる（Shadow.hlsli の SHADOW_CASCADE_BLEND_RATIO）。FitShadowCascades は、
    ///        次の段の範囲を、この帯の始まりから囲む（帯で次の段を読んでも、範囲の外にならないように）。
    inline constexpr float kShadowCascadeBlendRatio = 0.1f;

    // ルートシグネチャ（Engine で 1 本。RootSignature.cpp）のパラメーターの番号。b の番号 = ルートパラメーターの番号（0 と 2〜8 はルート CBV、1 は物の表の
    // ルート定数、9 はテクスチャの番号のルート定数）。RootSignature.cpp と、ここと、HLSL の register のどれかを変えたら、同じコミットで残りも直す
    /// @brief ルートパラメーター 0 と 2〜8: b0 と b2〜b8 のルート CBV（番号は b の番号と同じ。SetGraphicsRootConstantBufferView に渡す）。
    inline constexpr std::uint32_t kRootParameterFrameCB = kFrameBufferSlot;
    /// @brief ルートパラメーター 1: b1 の物の表のルート定数（kObjectConstantCount 個。表の枡の番号、表の頭、描く物の番号。DOD-1 の ③ で、要求ごとにリングに書く
    ///        ルート CBV の ObjectCB から替えた。RenderContext::BindObject が SetGraphicsRoot32BitConstants で置く）。
    inline constexpr std::uint32_t kRootParameterObjectConstants = kObjectBufferSlot;
    inline constexpr std::uint32_t kRootParameterMaterialCB = kMaterialBufferSlot;
    inline constexpr std::uint32_t kRootParameterOutlineCB = kOutlineBufferSlot;
    inline constexpr std::uint32_t kRootParameterSkinCB = kSkinBufferSlot;
    inline constexpr std::uint32_t kRootParameterShadowCasterCB = kShadowCasterBufferSlot;
    inline constexpr std::uint32_t kRootParameterPostEffectCB = kPostEffectBufferSlot;
    inline constexpr std::uint32_t kRootParameterSkyCB = kSkyBufferSlot;
    inline constexpr std::uint32_t kRootParameterLightCB = kLightBufferSlot;
    /// @brief b0〜b8 のルートパラメーターの数（ルート CBV 8 本と、b1 の物の表のルート定数 1 本）。
    inline constexpr std::uint32_t kRootCbvCount = kLightBufferSlot + 1;
    /// @brief b1 の物の表のルート定数の数と、値の位置（Common.hlsli の ObjectBuffer の並び。DOD-1 の ③）。
    inline constexpr std::uint32_t kObjectConstantCount = 3;
    inline constexpr std::uint32_t kObjectTableIndexConstant = 0;  ///< 物の表のバッファ（アップロードのリング全体の生の SRV）の枡の番号
    inline constexpr std::uint32_t kObjectTableOffsetConstant = 1; ///< 物の表の頭（リングのバッファの頭からのバイトの位置）
    inline constexpr std::uint32_t kObjectIndexConstant = 2;       ///< 描く物の番号（表の中の番号。RenderItem::m_objectIndex）
    /// @brief ルートパラメーター 9: b9 のテクスチャの番号のルート定数（SetGraphicsRoot32BitConstant に、Texture か的の枡の番号と、値の位置の
    ///        k*TextureSlot を渡す）。
    inline constexpr std::uint32_t kRootParameterTextureIndices = kTextureIndexBufferSlot;
    /// @brief ルートパラメーター 10: b10 のメッシュシェーダーが引く物のルート CBV（番号は b の番号と同じ。メッシュシェーダーだけが読む。7b）。
    inline constexpr std::uint32_t kRootParameterMeshletCB = kMeshletBufferSlot;
    /// @brief ルートパラメーターの数（ルート CBV 8 本 + 物の表のルート定数 1 本 + テクスチャの番号のルート定数 1 本 + メッシュシェーダーのルート CBV 1 本。
    ///        費用は 2 × 8 + 1 × 3 + 1 × 15 + 2 = 36 DWORD。上限 64。9e1b でテクスチャの番号を 12 個に、9e1c で 14 個に、岩 R2 で 15 個にし、DOD-1 の ③ で b1 を
    ///        ルート定数 3 個にした）。
    inline constexpr std::uint32_t kRootParameterCount = kRootParameterMeshletCB + 1;
    static_assert(kRootCbvCount == 9 && kRootParameterTextureIndices == kRootCbvCount && kTextureIndexCount == 15 && kRootParameterMeshletCB == kRootParameterTextureIndices + 1 && kRootParameterCount == 11);
    static_assert(kRootParameterObjectConstants == 1 && kObjectConstantCount == 3);
    static_assert(2 * (kRootCbvCount - 1) + kObjectConstantCount + kTextureIndexCount + 2 <= 64, "the root signature must stay within 64 DWORDs.");

    // 標準の計算のルートシグネチャ（Engine で 1 本。RootSignature.cpp の ComputeRootSignature。9e4）のパラメーターと register の番号。Engine のパス（草木のカリングなど）と
    // Game の計算シェーダー（GpuCompute）の CS が使う。HLSL は EngineAssets/Shaders/ComputeCommon.hlsli（b11 と b12）と Common.hlsli（b0 の FrameCB）。
    // ここと RootSignature.cpp と ComputeCommon.hlsli のどれかを変えたら、同じコミットで残りも直す。今の AO とスキンの CS は、自分のルートシグネチャのまま
    /// @brief b11: 計算の定数（ComputeCommon.hlsli の ENGINE_COMPUTE_CONSTANTS_REGISTER。CS が自分の cbuffer をこの register に書き、中身は CS ごとに決める。ルート CBV。UploadRing から kMaxComputeConstantsBytes まで）。
    inline constexpr std::uint32_t kComputeConstantsSlot = 11;
    /// @brief b12: 計算の資源の番号（ComputeCommon.hlsli の g_computeIndices。32 ビットの値 kComputeIndexCount 個のルート定数。GpuBuffer やテクスチャの枡の番号を置き、
    ///        CS が ResourceDescriptorHeap[番号] で引く）。
    inline constexpr std::uint32_t kComputeIndicesSlot = 12;
    /// @brief 計算の資源の番号の数（b12 のルート定数の数。HLSL の COMPUTE_INDEX_COUNT）。
    inline constexpr std::uint32_t kComputeIndexCount = 16;
    /// @brief 計算の定数（b11）の大きさの上限（バイト。R の水しぶきの r1 で 4096 から 8192 に。出どころ 64 個の WeatherEmitCS が 6,224 バイト）。
    inline constexpr std::uint32_t kMaxComputeConstantsBytes = 8192;
    /// @brief 計算のルートパラメーター 0: b0 の FrameCB（ルート CBV。その束の視点の物。RenderContext::BindComputePipeline が置く）。
    inline constexpr std::uint32_t kComputeRootParameterFrameCB = 0;
    /// @brief 計算のルートパラメーター 1: b11 の計算の定数（ルート CBV）。
    inline constexpr std::uint32_t kComputeRootParameterConstants = 1;
    /// @brief 計算のルートパラメーター 2: b12 の資源の番号（ルート定数 kComputeIndexCount 個）。
    inline constexpr std::uint32_t kComputeRootParameterIndices = 2;
    /// @brief 計算のルートパラメーターの数（費用は 2 + 2 + 16 = 20 DWORD。上限 64）。
    inline constexpr std::uint32_t kComputeRootParameterCount = 3;
    static_assert(kComputeConstantsSlot > kMeshletBufferSlot && kComputeIndicesSlot == kComputeConstantsSlot + 1 && kComputeIndexCount == 16 && kComputeRootParameterCount == 3);

    /// @brief 場面の TLAS のインスタンスのマスク（RaytracingScene が D3D12_RAYTRACING_INSTANCE_DESC::InstanceMask に立て、光線の InstanceInclusionMask と AND になる。
    ///        Common.hlsli の RAYTRACING_INSTANCE_MASK_* と同じ値。並びを変えたら、同じコミットで Common.hlsli も直す。7c）。
    inline constexpr std::uint32_t kRaytracingShadowInstanceMask = 0x01;    ///< 影を落とす物（影線（Shadow.hlsli）が当たる）
    inline constexpr std::uint32_t kRaytracingOcclusionInstanceMask = 0x02; ///< 不透明の列の全部の物（遮蔽（AO）の光線（AmbientOcclusionLib.hlsl）が当たる。7c-2）

    /// @brief 場面の幾何の表の 1 つの種類（Shadow.hlsli の RAYTRACING_GEOMETRY_*）。
    enum class RaytracingGeometryMode : std::uint32_t {
        Opaque = 0,   ///< 不透明（候補をそのまま当たりにする）
        Cutout = 1,   ///< 切り抜き（候補の UV で基本色のアルファを読み、境目以上なら当たり）
        NoShadow = 2, ///< 影を落とさない（不透明の列で描かないサブメッシュ。候補を当たりにしない）
    };

    /// @brief 場面の幾何の表の 1 つ（TLAS のインスタンスごとに、BLAS の幾何の数だけ並べる。インスタンスの InstanceID が、そのインスタンスの頭の番号。
    ///        Shadow.hlsli の IsShadowCandidateHitPS が ByteAddressBuffer で読む 32 バイト。並びを変えたら、同じコミットで Shadow.hlsli も直す。7c）。
    struct RaytracingGeometryEntry {
        RaytracingGeometryMode m_mode = RaytracingGeometryMode::Opaque;
        std::uint32_t m_baseColorTextureIndex = 0; ///< 基本色のテクスチャの枡の番号（テクスチャの無い Material は 1×1 の白）
        std::uint32_t m_vertexBufferSrvIndex = 0;  ///< 頂点バッファの生の SRV の枡の番号（MeshRaytracingResources）
        std::uint32_t m_indexBufferSrvIndex = 0;   ///< インデックスバッファの生の SRV の枡の番号
        std::uint32_t m_startIndex = 0;            ///< サブメッシュの最初のインデックス
        float m_baseColorAlpha = 1.0f;             ///< Material の基本色のアルファ（テクスチャのアルファに掛ける）
        float m_alphaCutoff = 0.0f;                ///< 切り抜きの境目
        std::uint32_t m_pad = 0;
    };
    static_assert(sizeof(RaytracingGeometryEntry) == 32);

    struct alignas(16) FrameCB {
        Matrix g_viewProjection;
        Vector3 g_cameraPosition;
        float g_time = 0.0f;
        Vector3 g_lightDirection;
        float g_pixelSizePerDepth = 0.0f; ///< 深さ 1 の所の 1 ピクセルのワールドの大きさ（輪郭線の最小の太さに使う。clip.w を掛けると、その深さの大きさ）
        Vector4 g_lightColor;
        Vector4 g_ambientColor;
        Matrix g_view; ///< ビュー行列（Toon のスフィアを、ビュー空間の法線で読むのに使う。影の段を、画素のビューの深さで選ぶのにも使う）
        // 影（Shadow.hlsli が読む）。g_shadowCascadeCount が 0 なら影なし（ShadowPass が無いか、光が影を落とさない）
        std::array<Matrix, kMaxShadowCascades> g_shadowViewProjections; ///< 段ごとの、ワールド → 光のクリップ空間（正射影。xy は段の枠の -1〜1（y は上が +）、深度は 0〜1）
        Vector4 g_shadowCascadeSplits;                                  ///< 段ごとの、受け持つビューの深さの終わり（x が 0 段）
        Vector4 g_shadowTexelSizes;                                     ///< 段ごとの、影の絵の 1 テクセルのワールドの大きさ（法線のずらしに掛ける）
        Vector4 g_shadowDepthBiases;                                    ///< 段ごとの、比べる深度から引くずらし（光のクリップ空間の深度の単位）
        std::uint32_t g_shadowCascadeCount = 0;                         ///< 使う段の数（0〜kMaxShadowCascades）
        float g_shadowStrength = 0.0f;                                  ///< 影の強さ（0〜1）
        float g_shadowDistance = 0.0f;                                  ///< 影の距離（ビューの深さ）
        float g_shadowNormalBias = 0.0f;                                ///< 法線のずらし（テクセルの大きさを単位にする）
        std::uint32_t g_shadowShowCascades = 0;                         ///< 1 なら段ごとに色を付ける（Debug の確かめ用）
        std::uint32_t g_materialDebugView = 0;                          ///< 材質の値を色で見る表示（Engine::MaterialDebugView の値。0 は通常。9e1b の ③）
        float g_environmentIntensity = 0.0f;                            ///< 空から作る環境の光の強さ（0 なら off で、環境光の色 g_ambientColor を使う。9e1c）
        float g_environmentMaxMipLevel = 0.0f;                          ///< 環境のキューブマップの一番下のミップの番号（粗さ 1 のミップ。9e1c）
        // 霞（9e2w の a⑤。追加の問 14）。空が off のフレームと、編集用の視点（追加の問 12）は全部 0 で、透明の物は霞を飛ばす
        std::uint32_t g_hazeScatterIndex = 0;       ///< 霞の散った光の 3D の表の SRV の枡の番号
        std::uint32_t g_hazeTransmittanceIndex = 0; ///< 霞の透過（RGB）の 3D の表の SRV の枡の番号
        float g_hazeDistanceScale = 0.0f;           ///< ワールドの 1 単位を、霞の表を引く距離（km）にする倍率（1 m = 0.001 km × 霞の距離の倍率）。0 なら霞を掛けない（on の印を兼ねる）
        float g_hazeExposure = 0.0f;                ///< 霞の散った光に掛ける露出（空の露出と同じ値。空の色と霞の色をそろえる）
        // 雲の影（9e2w の b③）。雲の量か強さが 0、空が off、模様の絵がまだ無い、太陽が地平線の下のフレームは全部 0 で、影に何も掛けない
        std::uint32_t g_cloudShadowNoiseIndex = 0;  ///< 雲の模様の絵の SRV の枡の番号
        float g_cloudShadowCoverage = 0.0f;         ///< 雲の量
        float g_cloudShadowHeight = 0.0f;           ///< 雲の層のワールドの高さ（m。大気の高さから、ワールドの y = 0 の高さ kAtmosphereBaseViewAltitudeKm を引いた値）
        float g_cloudShadowInvScale = 0.0f;         ///< 模様の 1 枚の幅の逆数（1/km）
        float g_cloudShadowOffsetX = 0.0f;          ///< 風で流れたずれ（km）
        float g_cloudShadowOffsetZ = 0.0f;
        float g_cloudShadowThickness = 0.0f;        ///< 雲の厚さ
        float g_cloudShadowStrength = 0.0f;         ///< 雲の影の強さ（0 なら雲の影は無い。on の印を兼ねる）
        // 霧（天気の見た目の w3。Fog.hlsli が読む）。高さの霧の濃さが 0 で箱が 0 個の視点（と編集用の視点）は全部 0 で、霧を掛けない
        float g_fogDensity = 0.0f;                 ///< 高さの霧の濃さ（基準の高さでの 1 m あたりの消える割合。0 なら高さの霧は無い）
        float g_fogBaseHeight = 0.0f;              ///< 高さの霧の基準の高さ（ワールドの y）
        float g_fogHeightFalloff = 0.0f;           ///< 高さの霧の上への落ち方（1/m）
        float g_fogMaxDistance = 0.0f;             ///< 空の画素に掛ける霧の距離（m）
        Vector3 g_fogColor = { 0.0f, 0.0f, 0.0f }; ///< 霧の散った光の色（シェーダーの値。露出の前。平行光源と環境光から RenderSystem が作る）
        std::uint32_t g_fogVolumeCount = 0;        ///< 霧の箱の数（0〜kMaxFogVolumes）
        std::uint32_t g_fogVolumeBufferIndex = 0;  ///< 霧の箱の記録（FogVolumeRecord）を読む生の SRV の枡の番号（UploadRing 全体）
        std::uint32_t g_fogVolumeByteOffset = 0;   ///< 霧の箱の記録の頭（その SRV の頭からのバイト。16 の倍数）
        /// レイの影のフレームで、レイの影に重ねる草木の影の絵の段の数（0 なら重ねない。段の値は g_shadowViewProjections などに書く。レイの版の Shadow.hlsli だけが読む。T1 の形 M）
        std::uint32_t g_vegetationShadowCascadeCount = 0;
        float g_vegetationShadowDistance = 0.0f;   ///< 草木の影の距離（ビューの深さ。これより遠い画素は草木の影なし。最後の 1 割で薄める。T1）
        Vector3 g_environmentAmbientBoost = { 0.0f, 0.0f, 0.0f }; ///< 空から作る環境の光が on のフレームに、環境の拡散へ足す色（雷の明るさ。シェーダーの値。off のフレームと雷の無いフレームは 0。天気の見た目の w4 の直し）
        float g_pad30 = 0.0f;
        /// 前のフレームの view-projection（モーションベクトル。TAA の t1。RenderSystem が視点ごとに覚えた物。前が無いフレーム（最初、描かなかったフレームの後、出力の大きさが
        /// 変わった）は g_viewProjection と同じで、カメラの動きは 0。ジッターは入れない）
        Matrix g_previousViewProjection;
        /// 今のクリップ空間（NDC の xy と深度、w = 1）→ 前のフレームのクリップ空間（逆の g_viewProjection × g_previousViewProjection。MotionVectorPass の全画面の段が、
        /// 深度から前の位置を求める。前が無いフレームは単位行列に近い）
        Matrix g_motionVectorReprojection;
        std::uint32_t g_previousWorldTableIndex = 0;  ///< 前の world の列（物の表と同じ番号で引く float4x3 の並び。RenderSystem::Draw が、頼まれたフレームだけ書く）を読む生の SRV の枡の番号
        std::uint32_t g_previousWorldTableOffset = 0; ///< 前の world の列の頭（その SRV の頭からのバイト）。頼まれていないフレームは 0 で、読まない
        float g_pad35 = 0.0f;                         ///< パディングの名前は、全部の cbuffer で重ねない（次は g_pad38 から）
        float g_pad36 = 0.0f;
    };
    static_assert(sizeof(FrameCB) == 784 && offsetof(FrameCB, g_fogDensity) == 576 && offsetof(FrameCB, g_fogColor) == 592 && offsetof(FrameCB, g_vegetationShadowCascadeCount) == 616 &&
            offsetof(FrameCB, g_vegetationShadowDistance) == 620 && offsetof(FrameCB, g_environmentAmbientBoost) == 624 && offsetof(FrameCB, g_previousViewProjection) == 640 &&
            offsetof(FrameCB, g_motionVectorReprojection) == 704 && offsetof(FrameCB, g_previousWorldTableIndex) == 768,
        "Common.hlsli's FrameBuffer must be updated together.");

    /// @brief 1 つの視点で描く霧の箱の数の上限（カメラに近い箱を選ぶ。天気の見た目の w3）。
    inline constexpr std::uint32_t kMaxFogVolumes = 16;

    /// @brief 霧の箱の記録 1 つ（64 バイト。RenderSystem が UploadRing に並べて書き、Fog.hlsli が生のバッファで読む。並びを変えたら Fog.hlsli も直す）。
    ///        ワールドの点 p を箱の単位の立方体（中心 0、各軸 -0.5〜0.5）へ移すのは、local.x = dot(float4(p, 1), m_toBoxX)（y と z も同じ）。
    struct FogVolumeRecord final {
        Vector4 m_toBoxX;             ///< ワールド → 箱の行列の 0 列
        Vector4 m_toBoxY;             ///< 1 列
        Vector4 m_toBoxZ;             ///< 2 列
        float m_density = 0.0f;       ///< 濃さ（箱の底での 1 m あたり）
        float m_edgeSoftness = 0.0f;  ///< 縁のやわらかさ（0〜1）
        float m_heightFalloff = 0.0f; ///< 上への落ち方（1/m）
        float m_bottomHeight = 0.0f;  ///< 箱の底の高さ（ワールドの y）
    };
    static_assert(sizeof(FogVolumeRecord) == 64);

    /// @brief 物の表の 1 つ（描く要求 1 つ分。RenderSystem::Draw が並べ替えの後に、全部の要求の分を 1 回でアップロードのリングに詰めて書く。DOD-1 の ③）。
    ///        Common.hlsli の LoadObjectWorld と LoadObjectReceiveShadows が、ByteAddressBuffer で OBJECT_DATA_STRIDE ごとに読む 96 バイト（行列は行優先の 64 バイト、
    ///        その後に影を受ける印、色分けの番号、LOD の替わり目、濡れ、頂点の水のバッファの番号、流れの下の向きのバッファの番号。色分けの番号は LoadObjectDebugColorKeys が読む。濡れの仕組みの wt2 で 80 から 96）。並びを変えたら、同じコミットで Common.hlsli も直す。
    struct ObjectData final {
        Matrix m_world;
        float m_receiveShadows = 0.0f;                ///< 1 なら影を受ける（MeshRenderer::SetShadowReceivingEnabled）。0 なら受けない
        std::uint32_t m_debugColorKeys = 0xFFFFFFFFu; ///< 色分けの番号（RenderItem::m_debugColorKeys。8 ビットずつ 4 つ。0xFF は塗り分けない。表示の形。m_pad0 だった所）
        float m_lodFade = 0.0f;                       ///< LOD の段の替わり目の値（RenderItem::m_lodFade。正は粗い側の段、負は細かい側の段、0 は帯の外。LodDither.hlsli。DOD-2a の ④。m_pad1 だった）
        float m_wetness = 0.0f;                       ///< 濡れ（RenderItem::m_wetness。0〜1。SurfaceWetness.hlsli。濡れの仕組みの wt0。m_pad2 だった）
        std::uint32_t m_vertexWaterSrvIndex = 0;      ///< 頂点の水のバッファ（float × 頂点の数）の SRV の枡の番号（0 なら頂点の水なし。濡れの仕組みの wt2）
        std::uint32_t m_flowDownSrvIndex = 0;         ///< 流れの下の向きのバッファ（float4 × 頂点の数。休みの姿勢のモデルの空間）の SRV の枡の番号（0 なら無し。濡れの仕組みの wt3。m_pad3 だった）
        std::uint32_t m_pad4 = 0;
        std::uint32_t m_pad5 = 0;
    };
    static_assert(sizeof(ObjectData) == 96 && offsetof(ObjectData, m_receiveShadows) == 64 && offsetof(ObjectData, m_debugColorKeys) == 68 &&
        offsetof(ObjectData, m_lodFade) == 72 && offsetof(ObjectData, m_wetness) == 76 && offsetof(ObjectData, m_vertexWaterSrvIndex) == 80 &&
        offsetof(ObjectData, m_flowDownSrvIndex) == 84);

    struct alignas(16) MaterialCB {
        Vector4 g_baseColor;
        float g_alphaCutoff = 0.0f;       ///< これより小さいアルファの画素を捨てる（AlphaMode::Cutout の Material だけ。ほかは 0 で、何も捨てない）
        std::uint32_t g_sphereMode = 0;   ///< スフィアの合わせ方（SphereMode の値。0 使わない、1 掛ける、2 足す）。スフィアのテクスチャの無い Material は 0
        float g_emissionStrength = 0.0f;  ///< 発光の強さ（Material::GetEmissionStrength。0 なら光らない。影の切り抜き（ShadowPass）は書かず 0 のまま）
        std::uint32_t g_emissionMask = 0; ///< 発光のマスク（EmissionMask の値。0 マスクなし、1 基本色のテクスチャのアルファ）
        Vector3 g_specularColor;          ///< 反射の色（Material::GetSpecularColor。印が off の Material と、影の切り抜き（ShadowPass）は 0）
        float g_specularPower = 0.0f;     ///< 反射の強さ（Material::GetSpecularPower。Highlight.hlsli が、0 より大きいときだけ反射を足す）
        Vector3 g_rimColor;               ///< リムの色（Material::GetRimColor。印が off の Material と、影の切り抜きは 0）
        float g_rimPower = 0.0f;          ///< リムの鋭さ（Material::GetRimPower）
        float g_specularSoftness = 0.0f;  ///< 反射のやわらかさ（Material::GetSpecularSoftness）
        float g_rimSoftness = 0.0f;       ///< リムのやわらかさ（Material::GetRimSoftness）
        float g_alphaToCoverage = 0.0f;   ///< 1 なら、切り抜きを clip でなく、アルファ・トゥ・カバレッジ用の A で出す（多重サンプルの的に描く、不透明の切り抜きの Material。
                                          ///< 描く部品が、PSO の鍵の m_isAlphaToCoverage と一緒に立てる。影の切り抜き（ShadowPass）は書かず 0 のまま。AlphaCutout.hlsli。9aa）
        // パディングの名前は、全部の cbuffer で重ねない（g_pad14 は、9aa で g_alphaToCoverage にした）
        float g_pad15 = 0.0f;
        Vector3 g_emissiveColor;                                       ///< PBR の発光の色（ToShaderColor した線形の値。Material::GetEmissiveColor。PBR と MToon のシェーダーが読む。9e1）
        float g_metallic = 0.0f;                                       ///< 金属の度合い（Material::GetMetallic）
        float g_roughness = 1.0f;                                      ///< 粗さ（Material::GetRoughness）
        float g_normalScale = 1.0f;                                    ///< 法線マップの強さ（Material::GetNormalScale）
        float g_occlusionStrength = 1.0f;                              ///< 遮蔽の強さ（Material::GetOcclusionStrength）
        std::uint32_t g_materialFlags = 0;                             ///< 印（kMaterialFlag* の OR。光を当てない、法線マップがある）
        std::array<Vector4, kMaterialCustomParameterCount> g_custom{}; ///< Game のシェーダー（AssetManager::LoadShader）が自由に使う値（Material::GetCustomParameters。標準のシェーダーで
                                                                       ///< 読むのは、地形と草木だけ（9e2n）。影の切り抜き（ShadowPass）は書かず 0 のまま。8h）
        // 岩 R2（9e2n の続き）: 三平面・苔・濡れ（g_materialFlags の kMaterialFlagTriplanar・Moss・Wet が立つ Material だけが読む。Pbr のシェーダーの PbrPixel.hlsli）
        float g_triplanarTileSize = 0.0f; ///< 三平面で貼る絵 1 枚ぶんの大きさ（m。Material::GetTriplanarTileSize）
        float g_mossAmount = 0.0f;        ///< 苔の量（0〜1。Material::GetMoss().m_amount）
        float g_mossUpStart = 0.0f;       ///< 苔が出始める上向きの度合い（面の法線の y）
        float g_mossUpFull = 0.0f;        ///< 苔が全部になる上向きの度合い（g_mossUpStart より大きい）
        Vector3 g_mossColor;              ///< 苔の色（ToShaderColor した線形の値。苔の絵に掛ける）
        float g_mossRoughness = 1.0f;     ///< 苔の粗さ
        float g_wetBelowY = 0.0f;         ///< これより低いワールドの高さを、全部濡れた色にする（m。Material::GetWetBelowHeight）
        float g_wetFade = 0.0f;           ///< 濡れが 0 になるまでの、上への帯の幅（m。0 より大きい）
        float g_mossNoiseScale = 1.0f;    ///< 苔のむらの大きさ（m）
        float g_mossNoiseStrength = 0.0f; ///< 苔のむらの強さ（0〜1。0 ならむらなし）
        // MToon（9m4。MToon のシェーダーだけが読む。岩 R2 の欄の後ろ）
        Vector3 g_shadeColor;                  ///< MToon の陰の色（ToShaderColor した線形の値。Material::GetShadeColor。MToon のシェーダーだけが読む。9m4）
        float g_shadeShift = 0.0f;             ///< MToon の陰の境目のずれ（−1〜1）
        float g_shadeToony = 0.0f;             ///< MToon の陰の境目の硬さ（0〜1。1 で段）
        float g_indirectLightIntensity = 0.0f; ///< MToon の環境の光の向きの強さ（0 で上と下の平均、1 で法線の向き）
        float g_pad24 = 0.0f;                  ///< パディングの名前は、全部の cbuffer で重ねない（次は g_pad38 から）
        float g_pad25 = 0.0f;
        // 濡れの見え方（Material::GetWetnessResponse。標準の Pbr・Lit・Toon のシェーダーが、物の表の濡れ（ObjectData::m_wetness）に合わせて掛ける。濡れ 0 の物の
        // 色は変わらない。SurfaceWetness.hlsli。濡れの仕組みの wt0）
        float g_wetPorosity = 1.0f;  ///< 吸い込み（0〜1）
        float g_wetRoughness = 0.3f; ///< 濡れ 1 のときの粗さの上限（0〜1）
        float g_wetPuddle = 0.5f;    ///< くぼみの水の強さ（0〜1）
        float g_wetStreak = 1.0f;    ///< 筋と水滴の強さ（0〜1。SurfaceWetness.hlsli の ComputeObjectStreakPatternPS が読む。wt3）
    };
    static_assert(sizeof(MaterialCB) == 272 && offsetof(MaterialCB, g_custom) == 112 && offsetof(MaterialCB, g_triplanarTileSize) == 176 &&
        offsetof(MaterialCB, g_shadeColor) == 224 && offsetof(MaterialCB, g_wetPorosity) == 256);
    /// @brief MaterialCB の g_materialFlags の印（Common.hlsli の MATERIAL_FLAG_* と同じ値。9e1）。
    inline constexpr std::uint32_t kMaterialFlagUnlit = 1u << 0;     ///< 光を当てない（Material::IsUnlit）
    inline constexpr std::uint32_t kMaterialFlagNormalMap = 1u << 1; ///< 法線マップがある（番号 3 に中身のある法線マップを置いた。無ければ白を置き、印を立てない）
    /// @brief 透明の物として描くので、自分のシェーダーで霞を掛ける（描く部品が、混ぜて描くパス（TransparentPass）のときだけ立てる。霞は FrameCB の g_hazeDistanceScale が
    ///        0 より大きいフレームだけ掛かる。不透明の物は霞のパス（AtmospherePass）が掛けるので立てない。9e2w の a⑤）。
    inline constexpr std::uint32_t kMaterialFlagAtmosphereHaze = 1u << 2;
    inline constexpr std::uint32_t kMaterialFlagTriplanar = 1u << 3; ///< 絵をワールドの位置で三平面に貼る（Material::GetTriplanarTileSize が 0 より大きい。岩 R2）
    inline constexpr std::uint32_t kMaterialFlagMoss = 1u << 4;      ///< 上向きの面に苔を混ぜる（Material::GetMoss の量が 0 より大きい。岩 R2）
    inline constexpr std::uint32_t kMaterialFlagWet = 1u << 5;       ///< ある高さより下を濡れた色にする（Material::IsWetBelowEnabled。岩 R2）
    inline constexpr std::uint32_t kMaterialFlagMToonVrm1 = 1u << 6; ///< MToon の陰を VRM 1.0 の式で出す（Material::GetMToonFormula が Vrm1。MToon のシェーダーだけが読む。9m8c）
    // 自由な値の数の正本は Graphics/Material.h（Graphics は Render を include できないため）。HLSL の MATERIAL_CUSTOM_PARAMETER_COUNT（Common.hlsli）と同じ値にする
    static_assert(kMaterialCustomParameterCount == 4, "Common.hlsli's MATERIAL_CUSTOM_PARAMETER_COUNT must be updated together.");

    struct alignas(16) OutlineCB {
        Vector4 g_outlineColor;                     ///< 輪郭線の色（Material::GetOutlineColor。A で後ろと混ぜる）
        float g_outlineSize = 0.0f;                 ///< 輪郭線の太さ（Material::GetOutlineSize）
        std::uint32_t g_outlineAveragedNormals = 0; ///< 1 なら、輪郭線用の平均した法線で押し出す（Material::IsOutlineAveragedNormalsEnabled）
        float g_outlineLightingMix = 0.0f;          ///< 輪郭線の色を光と混ぜる割合（Material::GetOutlineLightingMix。0 で決めた色のまま。9m4）
        /// @brief 画面の太さの形の輪郭線の、画面の上の太さ（ピクセル。太さ × kOutlineScreenHeightRatioPerSize × 出力の高さ。0 ならワールドの形。9m8c で g_pad6 から）
        float g_outlineScreenPixels = 0.0f;
    };
    static_assert(sizeof(OutlineCB) == 32);

    /// @brief 骨 1 本あたりの、スキンの行の数（スキンの行列の 0〜2 列を float4 で持つ。ModelPose::WriteSkinRows と Skinning.hlsli の形。HLSL の SKIN_ROWS_PER_BONE）。
    inline constexpr std::uint32_t kSkinRowsPerBone = 3;

    struct alignas(16) SkinCB {
        std::array<Vector4, kMaxSkinBones * kSkinRowsPerBone> g_skinRows; ///< 骨 i の行は [3i]〜[3i + 2]（HLSL の配列の大きさは Common.hlsli の SKIN_MAX_BONES × SKIN_ROWS_PER_BONE）
    };
    static_assert(sizeof(SkinCB) == 49152); // 定数バッファの上限（4,096 個の float4 = 65,536 B）に入る

    struct alignas(16) ShadowCasterCB {
        Matrix g_shadowCasterViewProjection; ///< ShadowPass が今描いている段の、ワールド → 光のクリップ空間（影の VS だけが読む）
    };
    static_assert(sizeof(ShadowCasterCB) == 64);

    /// @brief 前の world の列の 1 つ分（物の表と同じ番号で引く。行優先の行列の 0〜2 列を、列ごとに float4 で持つ。4 列目は (0, 0, 0, 1)。MotionVector.hlsli が読む。TAA の t1）
    struct PreviousWorldEntry {
        std::array<Vector4, 3> m_columns{};
    };
    static_assert(sizeof(PreviousWorldEntry) == 48);

    struct alignas(16) PostEffectCB {
        float g_bloomThreshold = 0.0f;                   ///< RGB の最大がこれを超えた分だけが光る（PostEffectSettings::m_bloomThreshold）
        float g_bloomIntensity = 0.0f;                   ///< 合成でブルームに掛ける強さ（ブルームを描かないフレームは 0）
        std::uint32_t g_bloomShowOnly = 0;               ///< 1 なら、合成でブルームだけを出す（Debug の確かめ用）
        std::uint32_t g_toneMappingMode = 0;             ///< 出口の曲線の方式（ToneMappingMode の番号。ToneMapping.hlsli の TONE_MAPPING_*。9e1）
        float g_exposure = 1.0f;                         ///< 露出（ブルームの抽出の比べと、出口の曲線の前に掛ける倍率。PostEffectSettings::m_exposure。9e1）
        float g_toneMappingShoulderStart = 1.0f;         ///< 肩の始まり（0〜1。これ以下の値は変えない。1 なら 1 で切るだけ。PostEffectSettings::m_toneMappingShoulderStart）
        std::uint32_t g_ditherEnabled = 0;               ///< 1 なら、合成の最後に画素の位置で決まる揺らぎを足す（PostEffectSettings::m_isDitherEnabled）
        float g_bloomSoftKnee = 0.0f;                    ///< ブルームの抽出のやわらかい膝の幅（閾値に掛ける割合。0 なら硬い閾値。PostEffectSettings::m_bloomSoftKnee）
        float g_saturation = 1.0f;                       ///< 合成の彩度（1 で元の色。PostEffectSettings::m_saturation）
        float g_filmGrain = 0.0f;                        ///< 合成の粒の強さ（0 で粒なし。PostEffectSettings::m_filmGrain）
        float g_outputGamma = 1.0f;                      ///< 合成の出口のガンマ（1 で変えない。PostEffectSettings::m_outputGamma）
        std::uint32_t g_autoExposureBufferIndex = 0;     ///< 自動の露出の値のバッファの SRV の枡の番号（StructuredBuffer<float>。0 番が倍率。g_autoExposureEnabled が 0 なら読まない。9e5c）
        std::uint32_t g_autoExposureEnabled = 0;         ///< 1 なら、露出に自動の露出の倍率を掛ける（9e5c。PostEffectExposure.hlsli）
        float g_nightTintStrength = 0.0f;                ///< 夜の青みの強さ（0〜1。0 なら色を変えない。PostEffectSettings::m_nightTintStrength。9e5c）
        float g_nightTintStart = 0.05f;                  ///< 夜の青みが始まる明るさ（露出の前の明るさ）
        float g_nightTintFull = 0.005f;                  ///< 全部青みになる明るさ
        Vector3 g_nightTintColor = { 1.0f, 1.0f, 1.0f }; ///< 青みの色（線形の値。PostEffectPass が ToShaderColor で直す。FW12-COL-001）
        float g_pad27 = 0.0f;                            ///< パディングの名前は、全部の cbuffer で重ねない（g_pad34 は SkyCB）
    };
    static_assert(sizeof(PostEffectCB) == 80 && offsetof(PostEffectCB, g_autoExposureBufferIndex) == 44 && offsetof(PostEffectCB, g_nightTintColor) == 64,
        "Common.hlsli's PostEffectBuffer must be updated together.");

    /// @note 空の値は、SkyPass が SkySettings（SkyComponent の値）と光（LightData）から、画素ごとに要らない分を前もって計算して入れ、AtmosphereTables が表の番号と
    ///       新しい空の欄を足す。並びは float4x4 1 つと、16 バイトの 10 組（9e2w の b② で雲の 2 組を、d で体積の雲の 1 組を足し、詰め物 g_pad34 を使った。前の詰め物 g_pad26 は d で欄にした。a⑥ で古い空の式の 4 つの欄と g_pad20・g_pad21 を消した。
    ///       詰め物の名前は全部の cbuffer で重ねない。g_pad31〜g_pad33 は LightCB（9e5b）が、g_pad34 は SkyCB（9e2w の d）が、g_pad27 は PostEffectCB（9e5c）が、g_pad28・g_pad29 は FrameCB（天気の w3。T1 で草木の影の欄にして空いた）が、g_pad30 は FrameCB（雷の環境の上乗せ）が、g_pad35・g_pad36 は FrameCB（TAA の t1）が、g_pad23 は AtmosphereBuildCB が、g_pad24・g_pad25 は
    ///       MaterialCB（9m4）が使っている（g_pad16〜g_pad18 は前に LightCB が、g_pad20・g_pad21 は前に SkyCB が、g_pad19 は 9e5c の前に PostEffectCB が使っていた名前。g_pad22 は 9e2w の a⑤ で、g_pad26 は d で欄にした）ので、
    ///       要るときは g_pad38 から使う）。
    ///       空から作る環境の光（9e1c）の計算シェーダーは、同じ SkyCB を b7 で受け、太陽の円の 4 つ（g_skyKmESun、g_skySunPhaseExponent、g_skySunColor、
    ///       g_skySunConvergence）と、星・月の円盤・暗い所の下限を読まない（作り直すかを決める IsSameSkyEnvironment が比べる欄は SkyPass.h に書く）。
    struct alignas(16) SkyCB {
        Matrix g_skyInverseViewProjection;  ///< ビューの回転と投影の逆（ビュー行列の平行移動を 0 にした行列 × 投影の、逆行列。SkyVS が視線の向きを作る）
        Vector3 g_skySunDirection;          ///< 太陽へ向かう向き（−光の向きを正規化した物）
        float g_skyExposure = 0.0f;         ///< 空と地面の色に掛ける露出（太陽には掛けない）
        Vector3 g_skySunColor;              ///< 太陽の色の係数（光の色から作る。画素ごとの散乱の量と位相を掛けて太陽の色にする）
        float g_skySunConvergence = 0.0f;   ///< 太陽の集まり（太陽との角の cos を、この値で累乗する。大きいほど太陽が小さい）
        float g_skyKmESun = 0.0f;           ///< Mie の散乱の定数 × 太陽の明るさ（太陽の円に掛ける）
        float g_skySunPhaseExponent = 0.0f; ///< 太陽の Mie の位相の分母の指数（太陽の大きさから作る）
        std::uint32_t g_skyAtmosphereEnabled = 0;            ///< 1 なら大気の表を読める（9e2w の a③）。既定の 0 は表がまだ無いフレームで、空は黒（a⑥）
        std::uint32_t g_skyAtmosphereViewIndex = 0;          ///< 空の見え方の表の SRV の枡の番号
        std::uint32_t g_skyAtmosphereTransmittanceIndex = 0; ///< 透過の表の SRV の枡の番号
        std::uint32_t g_skyAtmosphereRevision = 0;           ///< 表を作り直すたびに増える番号（シェーダーは読まない。IsSameSkyEnvironment が比べる）
        float g_skyMoonScatter = 0.0f;                       ///< 月の散乱の表に掛ける倍率（0 なら月の表を読まない。環境の光にも入る）
        float g_skyMoonDiskIntensity = 0.0f;                 ///< 月の円盤と光の輪の明るさ（0 なら描かない。環境の光には入れない）
        Vector3 g_skyMoonDirection;                          ///< 月へ向かう向き（長さ 1。月が off なら 0。9e2w の a④）
        float g_skyStarIntensity = 0.0f;                     ///< 星の明るさ（0 なら描かない。環境の光には入れない）
        float g_skyStarRotationSin = 0.0f;                   ///< 星の回りの角の sin
        float g_skyStarRotationCos = 1.0f;                   ///< 星の回りの角の cos
        std::uint32_t g_skyMoonViewIndex = 0;                ///< 月の向きの空の見え方の表の SRV の枡の番号
        float g_skyAtmosphereGroundRadius = 0.0f;            ///< 表を作ったときの地面の半径（km。変わると表の版が増える）
        Vector3 g_skyNightFloor;                             ///< 暗い所の下限の青み（線形。空のパスだけが読み、環境の光には入れない）
        float g_skyAtmosphereViewRadius = 0.0f;              ///< 表を作ったときの視点の半径（km。変わると表の版が増える）
        // 雲の層（9e2w の b②）。雲の量が 0 か、雲の模様の絵がまだ無いフレームは全部 0 で、雲を描かない
        std::uint32_t g_skyCloudNoiseIndex = 0;              ///< 雲の模様の絵の SRV の枡の番号
        float g_skyCloudCoverage = 0.0f;                     ///< 雲の量（0〜1）
        float g_skyCloudHeight = 0.0f;                       ///< 雲の層の高さ（km。大気の高さ）
        float g_skyCloudInvScale = 0.0f;                     ///< 模様の 1 枚の幅の逆数（1/km）
        float g_skyCloudOffsetX = 0.0f;                      ///< 模様のずれ（km。風で流れた分とカメラの水平の位置。環境の光の比べには入れない。問 b-1）
        float g_skyCloudOffsetZ = 0.0f;
        float g_skyCloudThickness = 0.0f;                    ///< 雲の厚さ
        // 体積の雲（9e2w の d）。空の体積の雲の版（SkyVolumetricPS）だけが読む（SkyPass の ApplyVolumetricCloudConstants が書く）。使わないときは全部 0 で、2D の層を描く
        std::uint32_t g_skyVolumetricCloudsEnabled = 0;      ///< 体積の雲の種類（0 は使わない、1 は積雲、2 は積乱雲）
        float g_skyVolumetricCloudOffsetX = 0.0f;            ///< カメラの水平の位置から、風で流れた分を引いたずれ（km。環境の光の比べには入れない）
        float g_skyVolumetricCloudOffsetZ = 0.0f;
        float g_skyCloudLayerDepth = 0.0f;                   ///< 体積の雲の、雲底から雲頂までの厚み（km）
        float g_pad34 = 0.0f;                                ///< パディングの名前は、全部の cbuffer で重ねない（g_pad31〜g_pad33 は LightCB。次は g_pad38 から）
    };
    static_assert(sizeof(SkyCB) == 224);

    /// @brief b13: 大気の表を作る計算シェーダーの定数（AtmosphereBuild.hlsli の AtmosphereBuildBuffer。AtmosphereTables の計算のルートシグネチャのルート CBV。9e2w の a③）。
    inline constexpr std::uint32_t kAtmosphereBuildBufferSlot = 13;
    /// @note 並びは AtmosphereBuild.hlsli と同じ。どちらかを変えたら、同じコミットでもう一方も直す（DX11-CB-001）。
    struct alignas(16) AtmosphereBuildCB {
        Matrix g_atmosphereInverseViewProjection;          ///< 霞の表: ビューの回転と投影の逆（空のパスと同じ行列）
        Vector3 g_atmosphereRayleighScattering;            ///< 地表の Rayleigh の散乱（1/km）
        float g_atmosphereMieScattering = 0.0f;            ///< 地表の Mie の散乱（1/km）
        Vector3 g_atmosphereOzoneAbsorption;               ///< オゾンの層の中心の吸収（1/km）
        float g_atmosphereMieAbsorption = 0.0f;            ///< 地表の Mie の吸収（1/km）
        Vector3 g_atmosphereGroundAlbedo;                  ///< 地面の反射率（線形）
        std::uint32_t g_atmosphereOutputIndex = 0;         ///< 書く先の UAV の枡の番号
        Vector3 g_atmosphereSunDirection;                  ///< 太陽へ向かう向き（長さ 1）
        std::uint32_t g_atmosphereTransmittanceIndex = 0;  ///< 透過の表の SRV の枡の番号
        std::uint32_t g_atmosphereMultiScatterIndex = 0;   ///< 多重散乱の表の SRV の枡の番号
        std::uint32_t g_atmosphereOutputWidth = 0;         ///< 書く先の幅
        std::uint32_t g_atmosphereOutputHeight = 0;        ///< 書く先の高さ
        std::uint32_t g_atmosphereOutputDepth = 0;         ///< 書く先の奥行き（3D だけ）
        float g_atmosphereGroundRadius = 0.0f;             ///< 地面の半径（km）
        float g_atmosphereViewRadius = 0.0f;               ///< 視点の半径（km。カメラの高さから作る）
        std::uint32_t g_atmosphereSecondOutputIndex = 0;   ///< 2 枚目の書く先の UAV の枡の番号（霞の透過（RGB）の 3D の表だけ。9e2w の a⑤。g_pad22 だった）
        float g_pad23 = 0.0f;                              ///< パディングの名前は、全部の cbuffer で重ねない
    };
    static_assert(sizeof(AtmosphereBuildCB) == 160);

    /// @brief 点光源かスポットの影の番号の「無い」の印（PunctualLightRecord::m_shadowIndex と、光の模様の 2 つの番号。HLSL の PUNCTUAL_SHADOW_NONE。9e5b）。
    inline constexpr std::uint32_t kPunctualShadowNone = 0xFFFFFFFFu;

    /// @brief 点光源かスポット 1 つの記録（64 バイト。RenderSystem が、フレームごと、視点ごとに UploadRing に並べて書く。Lit・Toon・Pbr のピクセルシェーダーが、
    ///        リング全体の生の SRV（GraphicsDevice::GetUploadRingSrvIndex）を ByteAddressBuffer で読む。形は PunctualLightMath.hlsli の PunctualLight と
    ///        PUNCTUAL_LIGHT_STRIDE、読む所は PunctualLights.hlsli の LoadPunctualLightPS と、パストレースの PathTraceLighting.hlsli の LoadPathTraceLight（PT2。
    ///        光の表に色 × π で書く）。並びを変えたら、同じコミットでこの 3 つも直す。9e5a）。
    struct PunctualLightRecord {
        Vector4 m_positionAndInvRangeSquared;              ///< xyz ワールドの位置、w 1 / 範囲²
        Vector4 m_colorAndSpotCosOuter;                    ///< xyz 色 × 強さ、w cos(外側の半角)。点光源は −2
        Vector4 m_directionAndSpotCosInner;                ///< xyz 光の進む向き（長さ 1）、w cos(内側の半角)。点光源は −1
        std::uint32_t m_shadowIndex = kPunctualShadowNone; ///< 影の記録（PunctualShadowRecord）の番号。影の無い光は kPunctualShadowNone（9e5b）
        std::uint32_t m_cookieTextureIndex = kPunctualShadowNone; ///< 光の模様のテクスチャの SRV の枡の番号（模様の無い光は kPunctualShadowNone。9e5b の b④）
        std::uint32_t m_cookieRecordIndex = kPunctualShadowNone;  ///< 模様を映す行列の、影の記録の番号（影のあるスポットは m_shadowIndex と同じ。模様だけの光は枠の後ろの記録）
        std::uint32_t m_reserved0 = 0;                            ///< 空き
    };
    static_assert(sizeof(PunctualLightRecord) == 64 && offsetof(PunctualLightRecord, m_colorAndSpotCosOuter) == 16 && offsetof(PunctualLightRecord, m_directionAndSpotCosInner) == 32 &&
            offsetof(PunctualLightRecord, m_shadowIndex) == 48,
        "PunctualLightMath.hlsli's PUNCTUAL_LIGHT_STRIDE and PunctualLight, LoadPunctualLightPS and LoadPathTraceLight must be updated together.");

    /// @brief 点光源とスポットの影の絵（アトラス）の 1 辺の画素の数と、1 行に並べる枠の数と、枠の数（PunctualShadow.hlsli の PUNCTUAL_SHADOW_*。9e5b）。
    ///        平行光源の段の影の絵とは別の資源。枠は 4 × 4 で、1 枠 512 × 512。枠 i は、左上から (i % 4, i / 4)。スポットは 1 枠、点光源は 6 枠を使う。
    inline constexpr std::uint32_t kPunctualShadowAtlasSize = 2048;
    inline constexpr std::uint32_t kPunctualShadowTilesPerRow = 4;
    inline constexpr std::uint32_t kPunctualShadowTileSize = kPunctualShadowAtlasSize / kPunctualShadowTilesPerRow;
    inline constexpr std::uint32_t kMaxPunctualShadowTiles = kPunctualShadowTilesPerRow * kPunctualShadowTilesPerRow;
    static_assert(kPunctualShadowAtlasSize == 2048 && kPunctualShadowTilesPerRow == 4 && kMaxPunctualShadowTiles <= 32,
        "PunctualShadow.hlsli's PUNCTUAL_SHADOW_* must be updated together (ShadowItemDrawer keeps one bit per tile).");
    /// @brief 点光源の影の面の数（+X、−X、+Y、−Y、+Z、−Z。続いた 6 枠を使い、光の記録の影の番号は最初の枠。PunctualShadow.hlsli の面の選び方と同じ順）。
    inline constexpr std::uint32_t kPointShadowFaceCount = 6;
    /// @brief 影を落とさない、模様だけのスポットの記録の数の上限（1 つの視点。記録の番号は kMaxPunctualShadowTiles から。枠は使わない。9e5b の b④）と、記録の数の上限。
    inline constexpr std::uint32_t kMaxPunctualCookieOnlyRecords = 16;
    inline constexpr std::uint32_t kMaxPunctualShadowRecords = kMaxPunctualShadowTiles + kMaxPunctualCookieOnlyRecords;

    /// @brief 影の枠 1 つの記録（80 バイト。RenderSystem が、視点ごとに、影を落とす光の枠を UploadRing に並べて書き、光の記録の m_shadowIndex が番号で指す。
    ///        読む所は PunctualShadow.hlsli の LoadPunctualShadowPS。9e5b）。
    struct PunctualShadowRecord {
        Matrix m_viewProjection;     ///< ワールド → 光のクリップ空間（行ベクトルに右から掛ける。xy は枠の -1〜1（y は上が +）、深度は 0〜1）
        Vector4 m_tileAndNormalBias; ///< xy 枠の左上の UV、z 1 テクセルのワールドの大きさを 1 m 先で表した値（法線のずらしに使う）、w 比べる深度から引くずらし
    };
    static_assert(sizeof(PunctualShadowRecord) == 80 && offsetof(PunctualShadowRecord, m_tileAndNormalBias) == 64, "PunctualShadow.hlsli's LoadPunctualShadowPS must be updated together.");

    /// @note 点光源とスポットの値そのものは、cbuffer に置かない（9e5a。その前は、float4 の配列 3 つ × 16 個を持つ 784 バイトだった）。光の記録
    ///       （PunctualLightRecord）を UploadRing に並べて書き、ここには、数と、読む SRV の枡の番号と、記録の頭の位置だけを書く（光の数を、cbuffer の
    ///       大きさで決めないため）。視点ごとに書く（その視点に届く光だけ。9e5a）。光が 0 個の視点は、番号と位置は 0 のままで、シェーダーは読まない。
    ///       光の箱（クラスター）の表と、光の番号の列も、同じ SRV の中の位置で渡す（格子の数と、奥の番号を出す 2 つの値も。C++ と HLSL が、同じ値で
    ///       箱の番号を出す）。箱を使わない視点（見えている光が kMaxUnclusteredPunctualLights 個以下の視点、透視投影でない視点、Debug の窓の確かめ用の
    ///       切り替え）は、印 kLightClusterFlagAllLights を立てる。
    ///       影を落とす光（9e5b）の枠の記録（PunctualShadowRecord）も、同じ SRV の中の位置で渡す。影の絵は、別の SRV の枡の番号で渡す。
    ///       詰め物は g_pad31〜g_pad33（g_pad16 は 9e5b で影の絵の番号にした。g_pad17 と g_pad18 は空いた。g_pad27 は PostEffectCB。g_pad28・g_pad29 は T1 で空いた。g_pad30・g_pad35・g_pad36 は FrameCB。g_pad37 は MeshletCB にあったが、DOD-2 の ⑫b で g_meshletDebugOffset にした。
    ///       g_pad34 は SkyCB。次の cbuffer の詰め物は g_pad38 から）。
    struct alignas(16) LightCB {
        std::uint32_t g_punctualLightCount = 0;          ///< この視点で使う光の数（0〜kMaxVisiblePunctualLights）
        std::uint32_t g_punctualLightBufferIndex = 0;    ///< 光の記録と、箱の表と、光の番号の列を読む生の SRV の枡の番号（リング全体の SRV）
        std::uint32_t g_punctualLightByteOffset = 0;     ///< 光の記録の頭（その SRV の頭からのバイト。4 の倍数）
        std::uint32_t g_lightClusterFlags = 0;           ///< 印（kLightClusterFlag* の OR）
        std::uint32_t g_lightClusterTableByteOffset = 0; ///< 箱の表の頭（箱 1 つに uint 1 つ。4 の倍数）
        std::uint32_t g_lightClusterIndexByteOffset = 0; ///< 光の番号の列の頭（1 個が uint 1 つ。4 の倍数）
        float g_lightClusterDepthScale = 0.0f;           ///< 奥の番号 = log2(ビューの深さ) × この値 + g_lightClusterDepthBias（LightClusterGrid::m_depthScale）
        float g_lightClusterDepthBias = 0.0f;            ///< LightClusterGrid::m_depthBias
        std::uint32_t g_lightClusterCountX = 0;          ///< 箱の数（横）
        std::uint32_t g_lightClusterCountY = 0;          ///< 箱の数（縦）
        std::uint32_t g_lightClusterCountZ = 0;          ///< 箱の数（奥）
        std::uint32_t g_punctualShadowMapIndex = 0;      ///< 点光源とスポットの影の絵（アトラス）の SRV の枡の番号（影を落とす光が無い視点は 0 で、読まない。9e5b）
        std::uint32_t g_punctualShadowByteOffset = 0;    ///< 影の枠の記録の頭（光の記録と同じ SRV の頭からのバイト。4 の倍数。9e5b）
        float g_pad31 = 0.0f;                            ///< パディングの名前は、全部の cbuffer で重ねない（FrameCB と同じ）
        float g_pad32 = 0.0f;
        float g_pad33 = 0.0f;
    };
    static_assert(sizeof(LightCB) == 64 && offsetof(LightCB, g_lightClusterFlags) == 12 && offsetof(LightCB, g_lightClusterDepthScale) == 24 && offsetof(LightCB, g_lightClusterCountX) == 32 &&
            offsetof(LightCB, g_punctualShadowMapIndex) == 44,
        "Common.hlsli's LightBuffer must be updated together.");

    // メッシュレット 1 つの上限（kMeshletMaxVertices、kMeshletMaxTriangles）と、番号の欄の「無い」の印（kMeshletNoBuffer）は Graphics/Meshlets.h にある（分け方の正本。
    // Graphics は Render を include できないため）。HLSL の MESHLET_MAX_VERTICES、MESHLET_MAX_TRIANGLES、MESHLET_NO_BUFFER（Common.hlsli）と同じ値にする
    static_assert(kMeshletMaxVertices == 64 && kMeshletMaxTriangles == 126 && kMeshletNoBuffer == 0xFFFFFFFFu, "Common.hlsli's MESHLET_* must be updated together.");

    /// @brief モデルのメッシュシェーダーの道の増幅シェーダー（ModelAS）のグループ 1 つが受け持つ塊の数（HLSL の MODEL_AS_GROUP_SIZE。ModelMeshlet.hlsli）。
    ///        RenderItemDrawer が DispatchMesh の x を、サブメッシュの塊の数をこれで割って切り上げた数にする（DOD-2 の ⑩）。
    inline constexpr std::uint32_t kModelMeshletsPerAmplificationGroup = 32;

    /// @brief MeshletCB::g_meshletCullFlags の印（HLSL の MESHLET_CULL_*。Common.hlsli）。増幅シェーダー（ModelAS。DOD-2 の ⑩）が塊を捨てる試し。
    inline constexpr std::uint32_t kMeshletCullFrustum = 1u; ///< 塊の囲む球を視錐台の 6 面で試す
    inline constexpr std::uint32_t kMeshletCullCone = 2u;    ///< 塊の法線の錐で、全部の三角形が裏を向く塊を捨てる（裏を消す Material だけ。鏡の物はシェーダーが外す）

    /// @note メッシュシェーダーが引く物（7b）。OutlinePass と RenderItemDrawer（モデルの道。DOD-2 の ⑩）が、メッシュシェーダーで描く要求ごとに書く（MaterialCB と同じく、
    ///       リングに書くルート CBV）。番号は GpuDescriptorHeap の枡の番号で、シェーダーは ResourceDescriptorHeap[番号] の ByteAddressBuffer で読む（Meshlet.hlsli）。
    ///       モデルの道の増幅シェーダーも読む（ルートの visibility は ALL）。
    struct alignas(16) MeshletCB {
        std::uint32_t g_meshletVertexBufferIndex = 0;                ///< 頂点バッファ（VertexPositionNormalTexture の並び）の生の SRV の枡の番号
        std::uint32_t g_meshletOutlineScaleIndex = kMeshletNoBuffer; ///< 頂点ごとの輪郭線の倍率（float の並び）の生の SRV（倍率を持たない Mesh は kMeshletNoBuffer で、1.0 を読む）
        std::uint32_t g_meshletOutlineNormalIndex = 0;               ///< 輪郭線の平均した法線（VertexOutlineNormal の並び）の生の SRV
        std::uint32_t g_meshletTableIndex = 0;                       ///< メッシュレットのバッファ（[メッシュレットの表 | 頂点の番号 | 三角形 | 境界]）の生の SRV
        std::uint32_t g_meshletVertexIndexOffset = 0;                ///< メッシュレットのバッファの中の、頂点の番号の表の頭（バイト）
        std::uint32_t g_meshletTriangleOffset = 0;                   ///< メッシュレットのバッファの中の、三角形の表の頭（バイト）
        std::uint32_t g_meshletFirst = 0;                            ///< 描くサブメッシュの最初のメッシュレットの番号（SV_GroupID に足す）
        std::uint32_t g_meshletCount = 0;                            ///< 描くサブメッシュのメッシュレットの数（DispatchMesh の x と同じ）
        std::uint32_t g_meshletSkinWeightIndex = kMeshletNoBuffer;   ///< スキンの重み（VertexSkinWeights の並び）の生の SRV（スキンの版だけが読む）
        std::uint32_t g_meshletMorphOffsetIndex = kMeshletNoBuffer;  ///< 頂点モーフの差分を写した UploadRing の生の SRV（差分の無い物は kMeshletNoBuffer で、0 を読む）
        std::uint32_t g_meshletMorphOffsetByteOffset = 0;            ///< リングの頭からの、差分の列の位置（バイト）
        std::uint32_t g_meshletMorphOffsetByteSize = 0;              ///< 差分の列の大きさ（バイト。頂点の数 × 12。シェーダーはこの外を 0 にする。差分の無い物は 0）
        std::uint32_t g_meshletBoundsOffset = 0;                     ///< メッシュレットのバッファの中の、境界の表（MeshletBounds の並び）の頭（バイト。DOD-2 の ⑩）
        std::uint32_t g_meshletCullFlags = 0;                        ///< 増幅シェーダーが塊を捨てる試し（kMeshletCullFrustum | kMeshletCullCone。0 なら全部の塊を描く）
        std::uint32_t g_meshletOcclusionIndex = kMeshletNoBuffer;    ///< 遮蔽の試しの値（MeshletOcclusionGpu）の、リング（物の表と同じバッファ）の頭からの位置（DOD-2 の ⑪。kMeshletNoBuffer なら試さない。影と輪郭線は試さない）
        std::uint32_t g_meshletDebugOffset = kMeshletNoBuffer;       ///< Debug の塊（MeshletDebugGpu。数え札と止めた視点）の、リング（物の表と同じバッファ）の頭からの位置（DOD-2 の ⑫b。Debug の構成のメインの視点だけ。ほかは kMeshletNoBuffer）
    };
    static_assert(sizeof(MeshletCB) == 64 && offsetof(MeshletCB, g_meshletBoundsOffset) == 48 && offsetof(MeshletCB, g_meshletOcclusionIndex) == 56 &&
                      offsetof(MeshletCB, g_meshletDebugOffset) == 60,
        "Common.hlsli's MeshletBuffer must be updated together.");
} // namespace Engine
