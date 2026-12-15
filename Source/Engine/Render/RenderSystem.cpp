#include "Engine/Render/RenderSystem.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <utility>

#include "Engine/Graphics/ComputeShader.h"
#include "Engine/Graphics/GpuBuffer.h"
#include "Engine/Graphics/GpuCompute.h"
#include "Engine/Graphics/GpuMarkerScope.h"
#include "Engine/Graphics/GpuReadback.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/MorphOffsetStream.h"
#include "Engine/Graphics/Resources/AssetManager.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Graphics/Terrain/TerrainSurfaceMaps.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Graphics/VertexTypes.h"
#include "Engine/Platform/Time.h"
#include "Engine/Render/LightClusterGrid.h"
#include "Engine/Render/ParticleItem.h"
#include "Engine/Render/PunctualLightCulling.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderItem.h"
#include "Engine/Render/RenderQueue.h"
#include "Engine/Render/ShadowCascadeFitting.h"
#include "Engine/Render/SpritePass.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/FileRead.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"
#if ENGINE_DEBUG_TOOLS
#include <map>
#include <numbers>
#include <set>
#include <vector>

#include "Engine/Graphics/ShaderCompiler.h"
#include "Engine/Render/EditorLinePass.h"
#include "Engine/Render/PathTracePass.h"
#include "Engine/Utility/FileRead.h"
#include "Engine/Utility/StringConvert.h"
#endif

namespace Engine {
    namespace {
        // スキンの重みと頂点モーフの差分の要素（kSkinBoneIndicesElement、kSkinWeightsElement、kMorphOffsetElement）と、Lit・Toon・Unlit・Shadow のスキンの版の入力レイアウト
        // （kSkinnedPositionNormalTextureInputLayout）は VertexTypes.h にある（Game のシェーダーの StandardVertexLayout も同じ物を使う。8h）

        /// @brief スロット 1 の頂点ごとの輪郭線の倍率（float。OutlinePass が Mesh::BindOutlineScales で置く。倍率を持たない Mesh には、リングに書いた 1.0 を
        ///        ストライド 0 で置く）。
        constexpr D3D12_INPUT_ELEMENT_DESC kOutlineScaleElement = { "OUTLINESCALE", 0, DXGI_FORMAT_R32_FLOAT, Mesh::kOutlineScaleSlot, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 };

        /// @brief スロット 4 の輪郭線の平均した法線（VertexOutlineNormal。OutlinePass が Mesh::BindOutlineNormals でストライド 16 で置く。xyz が押し出す向き、
        ///        w が太さの倍率。VS は Material の印が on のときだけ使う）。
        static_assert(offsetof(VertexOutlineNormal, m_normal) == 0 && offsetof(VertexOutlineNormal, m_widthScale) == 12, "VertexOutlineNormal must match the outline normal input element.");
        constexpr D3D12_INPUT_ELEMENT_DESC kOutlineNormalElement = { "OUTLINENORMAL", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, Mesh::kOutlineNormalSlot, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 };

        /// @brief Outline の入力レイアウト（OutlineVS.hlsl の VS_IN と対応する）。スロット 0 は Lit と同じ頂点、スロット 1 は頂点ごとの輪郭線の倍率
        ///        （kOutlineScaleElement）、スロット 4 は輪郭線の平均した法線（kOutlineNormalElement）。
        constexpr std::array<D3D12_INPUT_ELEMENT_DESC, 5> kOutlineInputLayout = { {
            VertexPositionNormalTexture::kInputLayout[0],
            VertexPositionNormalTexture::kInputLayout[1],
            VertexPositionNormalTexture::kInputLayout[2],
            kOutlineScaleElement,
            kOutlineNormalElement,
        } };

        /// @brief Outline のスキンの版の入力レイアウト（OutlineSkinnedVS.hlsl の VS_IN と対応する）。Outline の入力に、スロット 2 の骨の番号と重みと、
        ///        スロット 3 の頂点モーフの差分を足したもの（並びは FW11 と同じ）。
        constexpr std::array<D3D12_INPUT_ELEMENT_DESC, 8> kOutlineSkinnedInputLayout = { {
            VertexPositionNormalTexture::kInputLayout[0],
            VertexPositionNormalTexture::kInputLayout[1],
            VertexPositionNormalTexture::kInputLayout[2],
            kSkinBoneIndicesElement,
            kSkinWeightsElement,
            kOutlineScaleElement,
            kMorphOffsetElement,
            kOutlineNormalElement,
        } };

        /// @brief Particle の入力レイアウト（ParticleVS.hlsl の VS_IN と対応する）。スロット 0 の粒ごとの頂点（ParticleInstance。ParticlePass が UploadRing から
        ///        切り出し、粒ごとに 1 つ進める頂点のバッファで置く）だけ。板の 4 つの角は SV_VertexID から作るので、頂点ごとのバッファは無い。
        static_assert(offsetof(ParticleInstance, m_position) == 0 && offsetof(ParticleInstance, m_size) == 12 && offsetof(ParticleInstance, m_color) == 16,
            "ParticleInstance must match the particle input elements.");
        constexpr std::array<D3D12_INPUT_ELEMENT_DESC, 3> kParticleInputLayout = { {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 },
            { "SIZE", 0, DXGI_FORMAT_R32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 },
            { "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 },
        } };

        /// @brief Sprite の入力レイアウト（SpriteVS.hlsl の VS_IN と対応する）。スロット 0 の四角ごとの頂点（SpriteInstance。SpritePass が UploadRing から
        ///        切り出し、四角ごとに 1 つ進める頂点のバッファで置く）だけ。四角の 4 つの角は SV_VertexID で選ぶので、頂点ごとのバッファは無い。
        static_assert(offsetof(SpriteInstance, m_corners) == 0 && offsetof(SpriteInstance, m_uvRect) == 32 && offsetof(SpriteInstance, m_color) == 48 &&
                offsetof(SpriteInstance, m_outlineColor) == 64 && offsetof(SpriteInstance, m_textParams) == 80,
            "SpriteInstance must match the sprite input elements.");
        constexpr std::array<D3D12_INPUT_ELEMENT_DESC, 8> kSpriteInputLayout = { {
            { "CORNER", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 },
            { "CORNER", 1, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 },
            { "CORNER", 2, DXGI_FORMAT_R32G32_FLOAT, 0, 16, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 },
            { "CORNER", 3, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 },
            { "UVRECT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 },
            { "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 48, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 },
            { "OUTLINECOLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 64, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 },
            { "TEXTPARAMS", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 80, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 },
        } };

        /// @brief 標準のシェーダーの表の 1 行。
        struct StandardShaderEntry {
            StandardShader m_shader;                                        ///< 列挙（表の並びの確かめ用）
            const char* m_name;                                             ///< ログに出す名前
            const char* m_vertexShader;                                     ///< 頂点のシェーダーの .cso
            const char* m_pixelShader;                                      ///< ピクセルのシェーダーの .cso
            std::span<const D3D12_INPUT_ELEMENT_DESC> m_inputLayout;        ///< 入力レイアウト（空なら持たない）
            const char* m_skinnedVertexShader;                              ///< スキンの版の頂点のシェーダーの .cso（nullptr ならスキンの版は無い）
            std::span<const D3D12_INPUT_ELEMENT_DESC> m_skinnedInputLayout; ///< スキンの版の入力レイアウト（スキンの版のある行は空にしない）
            const char* m_rayTracedShadowPixelShader;                       ///< レイの影の版のピクセルのシェーダーの .cso（nullptr ならレイの影の版は無い。7c）
            const char* m_meshShader;                                       ///< メッシュシェーダーの版の .cso（nullptr なら版は無い。7b）
            const char* m_skinnedMeshShader;                                ///< スキンのメッシュシェーダーの版の .cso（同じ）
            const char* m_amplificationShader;                              ///< 増幅シェーダーの版の .cso（nullptr なら版は無い。メッシュシェーダーの版と組。DOD-2 の ⑩）
        };

        /// @brief 標準のシェーダーの表（並びは StandardShader と同じ。同じ頂点のシェーダーの .cso を複数の行で使ってよい）。スキンの版の入力は、それぞれの入力に、
        ///        スロット 2 の骨の番号と重み（BLENDINDICES、BLENDWEIGHT。Mesh::BindSkinWeights で置く）と、スロット 3 の頂点モーフの差分（MORPHOFFSET。
        ///        差分の無い物には 0）を足したもの。
        constexpr std::array<StandardShaderEntry, static_cast<std::size_t>(StandardShader::Count)> kStandardShaders = { {
            // Lit・Toon・Unlit・Pbr・MToon のメッシュシェーダーの版は、モデルの道の ModelMS（LitVS と同じ出力）と増幅シェーダーの ModelAS（塊を視錐台と法線の錐で選ぶ）。
            // 不透明でスキンの無い物を、設定 graphics.meshShaderPath が on のときに RenderItemDrawer が使う（DOD-2 の ⑩。スキンのメッシュシェーダーの版は持たない）。
            // Lit: 入力は VertexPositionNormalTexture。スキンの版は LitSkinnedVS（描く部品が、スキンの要求で使う）。レイの影の版は LitRtShadowPS
            // （Toon は ToonRtShadowPS。影だけを RayQuery で問い合わせる。DXR の段 1.1 以上の GPU で、影の方式が RayTraced のときに描く部品が使う。7c）。
            // Toon と Unlit と Pbr は Lit の頂点のシェーダー（LitVS とスキンの版の LitSkinnedVS）を使い、ピクセルのシェーダーだけを替える（頂点の形も Lit と同じ）。
            // Pbr のレイの影の版は PbrRtShadowPS（9e1b）
            { StandardShader::Lit, "Lit", "LitVS.cso", "LitPS.cso", VertexPositionNormalTexture::kInputLayout, "LitSkinnedVS.cso", kSkinnedPositionNormalTextureInputLayout, "LitRtShadowPS.cso", "ModelMS.cso", nullptr, "ModelAS.cso" },
            { StandardShader::Toon, "Toon", "LitVS.cso", "ToonPS.cso", VertexPositionNormalTexture::kInputLayout, "LitSkinnedVS.cso", kSkinnedPositionNormalTextureInputLayout, "ToonRtShadowPS.cso", "ModelMS.cso", nullptr, "ModelAS.cso" },
            { StandardShader::Unlit, "Unlit", "LitVS.cso", "UnlitPS.cso", VertexPositionNormalTexture::kInputLayout, "LitSkinnedVS.cso", kSkinnedPositionNormalTextureInputLayout, nullptr, "ModelMS.cso", nullptr, "ModelAS.cso" },
            { StandardShader::Pbr, "Pbr", "LitVS.cso", "PbrPS.cso", VertexPositionNormalTexture::kInputLayout, "LitSkinnedVS.cso", kSkinnedPositionNormalTextureInputLayout, "PbrRtShadowPS.cso", "ModelMS.cso", nullptr, "ModelAS.cso" },
            // Terrain: 地形の層の塗り分け（9e2n）。スキンの版は持たない（地形の塊だけに使う）。メッシュシェーダーの道（DOD-2 の ⑩c）は Lit と同じ ModelAS + ModelMS（出力が LitVS と同じ）
            { StandardShader::Terrain, "Terrain", "LitVS.cso", "TerrainPS.cso", VertexPositionNormalTexture::kInputLayout, nullptr, {}, "TerrainRtShadowPS.cso", "ModelMS.cso", nullptr, "ModelAS.cso" },
            // MToon: VRM の MToon（9m4）。頂点のシェーダーは Lit と同じ。レイの影の版は MToonRtShadowPS
            { StandardShader::MToon, "MToon", "LitVS.cso", "MToonPS.cso", VertexPositionNormalTexture::kInputLayout, "LitSkinnedVS.cso", kSkinnedPositionNormalTextureInputLayout, "MToonRtShadowPS.cso", "ModelMS.cso", nullptr, "ModelAS.cso" },
            // Outline: 入力は、スロット 0 の VertexPositionNormalTexture と、スロット 1 の頂点ごとの輪郭線の倍率（OUTLINESCALE。Mesh::BindOutlineScales で
            // 置く）と、スロット 4 の輪郭線の平均した法線（OUTLINENORMAL。Mesh::BindOutlineNormals で置く）。VS は位置、法線、倍率、輪郭線用の法線を読む。
            // スキンの版は OutlineSkinnedVS。メッシュシェーダーの版は OutlineMS とスキンの OutlineSkinnedMS（同じ殻を、入力アセンブラーを使わずにメッシュレットから作る。
            // メッシュシェーダーの段 1 以上の GPU で、Material の輪郭線の技法が MeshShader のときに OutlinePass が使う。無い GPU でも読む（バイトコードを持つだけ）。7b）
            { StandardShader::Outline, "Outline", "OutlineVS.cso", "OutlinePS.cso", kOutlineInputLayout, "OutlineSkinnedVS.cso", kOutlineSkinnedInputLayout, nullptr, "OutlineMS.cso", "OutlineSkinnedMS.cso", nullptr },
            // Shadow: 入力は VertexPositionNormalTexture（VS は位置と UV だけを読む）。PS（ShadowCutoutPS）は切り抜きの物だけに使い、ほかの物は PS を置かない PSO で描く。
            // スキンの版は ShadowSkinnedVS（入力は Lit のスキンの版と同じ）
            { StandardShader::Shadow, "Shadow", "ShadowVS.cso", "ShadowCutoutPS.cso", VertexPositionNormalTexture::kInputLayout, "ShadowSkinnedVS.cso", kSkinnedPositionNormalTextureInputLayout, nullptr, "ShadowMS.cso", nullptr, "ShadowAS.cso" },
            // Particle: 入力は、スロット 0 の粒ごとの頂点（ParticleInstance。D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA）だけで、板の 4 つの角は SV_VertexID から作る
            { StandardShader::Particle, "Particle", "ParticleVS.cso", "ParticlePS.cso", kParticleInputLayout, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            // Sky: 頂点のシェーダーは入力の無い SkyVS（SV_VertexID で全画面の三角形を遠い面に作る）で、入力レイアウトを持たない
            { StandardShader::Sky, "Sky", "SkyVS.cso", "SkyPS.cso", {}, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            // Vegetation: 頂点のシェーダーは VegetationVS（入力は VertexPositionNormalTexture と SV_InstanceID。出力は Lit と同じ）で、ピクセルのシェーダーは Pbr の物を
            // そのまま使う（レイの影の版も Pbr の物。草木は影を受ける）。スキンの版は無い（9e2n）
            { StandardShader::Vegetation, "Vegetation", "VegetationVS.cso", "PbrPS.cso", VertexPositionNormalTexture::kInputLayout, nullptr, {}, "PbrRtShadowPS.cso", nullptr, nullptr, nullptr },
            // VegetationShadow: 草木の影（b③）。頂点のシェーダーは VegetationShadowVS（入力は Vegetation と同じ）、PS は Shadow と同じ ShadowCutoutPS
            { StandardShader::VegetationShadow, "VegetationShadow", "VegetationShadowVS.cso", "ShadowCutoutPS.cso", VertexPositionNormalTexture::kInputLayout, nullptr, {}, nullptr, nullptr,
                nullptr, nullptr },
            // VegetationTree / VegetationTreeShadow: 木の版（b③ の風）。頂点のシェーダーは VegetationTreeVS / VegetationTreeShadowVS（入力はスロット 5 の風の重みを足した
            // kVegetationTreeInputLayout）。PS は Vegetation / VegetationShadow と同じ物
            { StandardShader::VegetationTree, "VegetationTree", "VegetationTreeVS.cso", "PbrPS.cso", kVegetationTreeInputLayout, nullptr, {}, "PbrRtShadowPS.cso", nullptr, nullptr, nullptr },
            { StandardShader::VegetationTreeShadow, "VegetationTreeShadow", "VegetationTreeShadowVS.cso", "ShadowCutoutPS.cso", kVegetationTreeInputLayout, nullptr, {}, nullptr,
                nullptr, nullptr, nullptr },
            // Sprite: 入力は、スロット 0 の四角ごとの頂点（SpriteInstance。D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA）だけで、四角の 4 つの角は SV_VertexID で選ぶ
            { StandardShader::Sprite, "Sprite", "SpriteVS.cso", "SpritePS.cso", kSpriteInputLayout, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            // SpriteText: 頂点のシェーダーと入力は Sprite と同じで、ピクセルのシェーダーが字のアトラスの SDF を読む
            { StandardShader::SpriteText, "SpriteText", "SpriteVS.cso", "SpriteTextPS.cso", kSpriteInputLayout, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            // WorldText: 頂点のシェーダーと入力は Sprite と同じで、ピクセルのシェーダーが場面の深度と比べて物の陰を捨てる（3D 空間の字。WorldTextPass）
            { StandardShader::WorldText, "WorldText", "SpriteVS.cso", "WorldTextPS.cso", kSpriteInputLayout, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            // ポストエフェクト: どれも FullScreenVS（入力レイアウトなし。SV_VertexID から全画面の三角形を作る）。スキンの版は無い
            { StandardShader::BloomPrefilter, "BloomPrefilter", "FullScreenVS.cso", "BloomPrefilterPS.cso", {}, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            { StandardShader::BloomDownsample, "BloomDownsample", "FullScreenVS.cso", "BloomDownsamplePS.cso", {}, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            { StandardShader::BloomUpsample, "BloomUpsample", "FullScreenVS.cso", "BloomUpsamplePS.cso", {}, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            { StandardShader::PostEffectComposite, "PostEffectComposite", "FullScreenVS.cso", "PostEffectCompositePS.cso", {}, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            { StandardShader::Fxaa, "Fxaa", "FullScreenVS.cso", "FxaaPS.cso", {}, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            // 遮蔽（AO）を場面の色に掛ける全画面の三角形（AmbientOcclusionPass。7c-2）。レイ生成とミスのライブラリ（lib_6_6）とぼかしの計算シェーダー（cs_6_6）は
            // 表に入れない（パスが自分で読み、F5 の読み直しには入れない）
            { StandardShader::AmbientOcclusion, "AmbientOcclusion", "FullScreenVS.cso", "AmbientOcclusionApplyPS.cso", {}, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            // 多重サンプル（MSAA）の場面の的を 1 サンプルへ解決する全画面の三角形（SceneTargetPass。9aa）。色は画面に出る色に合わせて平均し、深度はサンプル 0 を SV_Depth で写す
            { StandardShader::MsaaResolve, "MsaaResolve", "FullScreenVS.cso", "MsaaResolvePS.cso", {}, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            { StandardShader::MsaaDepthResolve, "MsaaDepthResolve", "FullScreenVS.cso", "MsaaDepthResolvePS.cso", {}, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            { StandardShader::DebugLine, "DebugLine", "DebugLineVS.cso", "DebugLinePS.cso", VertexPositionColor::kInputLayout, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            // 途中の的を表示用の的へ写す全画面の三角形（DebugTargetViewPass。Debug だけが描くが、表の行はどの構成にも置く。9e1 の a⑤）
            { StandardShader::DebugTargetView, "DebugTargetView", "FullScreenVS.cso", "DebugTargetViewPS.cso", {}, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            // 物の番号の的（EditorPickPass と EditorSelectionOutlinePass。Debug だけが描くが、表の行はどの構成にも置く。入力は Lit と同じ頂点で、VS は位置と UV だけを読む。
            // スキンの版は EditorPickSkinnedVS（入力は Lit のスキンの版と同じ。レーン E）
            { StandardShader::EditorPick, "EditorPick", "EditorPickVS.cso", "EditorPickPS.cso", VertexPositionNormalTexture::kInputLayout, "EditorPickSkinnedVS.cso", kSkinnedPositionNormalTextureInputLayout, nullptr, nullptr, nullptr, nullptr },
            // 選んだ物の縁を塗る全画面の三角形（EditorSelectionOutlinePass。Debug だけが描くが、表の行はどの構成にも置く。レーン E）
            { StandardShader::EditorSelectionOutline, "EditorSelectionOutline", "FullScreenVS.cso", "EditorSelectionOutlinePS.cso", {}, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            // 霞を不透明の物に掛ける全画面の三角形（AtmospherePass。2 つの出力で混ぜる。9e2w の a⑤）。PSO は、空が on で霞を掛ける最初のフレームに作る
            { StandardShader::AtmosphereHaze, "AtmosphereHaze", "FullScreenVS.cso", "AtmosphereHazePS.cso", {}, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            // 多重サンプルの場面の霞（深度のサンプル 0 を直に読む。追加の問 15）
            { StandardShader::AtmosphereHazeMs, "AtmosphereHazeMs", "FullScreenVS.cso", "AtmosphereHazeMsPS.cso", {}, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            // 体積の火の Debug の断面（FireVolumePass。頂点は SV_VertexID から作るので、入力は無い）
            { StandardShader::FireVolumeSlice, "FireVolumeSlice", "FireVolumeSliceVS.cso", "FireVolumeSlicePS.cso", {}, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            // 体積の火を、半分の解像度から全解像度へ戻して足す全画面の三角形（FireVolumePass。F2）
            { StandardShader::FireVolumeComposite, "FireVolumeComposite", "FullScreenVS.cso", "FireVolumeCompositePS.cso", {}, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            // 体積の火の火の粉（FireVolumePass。H5。頂点は SV_VertexID と SV_InstanceID から作るので、入力は無い）
            { StandardShader::FireVolumeSpark, "FireVolumeSpark", "FireVolumeSparkVS.cso", "FireVolumeSparkPS.cso", {}, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            // GPU の粒の土台の粒（GpuParticlePass。濡れの仕組みの wt4。頂点は SV_VertexID と SV_InstanceID から作るので、入力は無い）
            // 水面（WaterPass。頂点は SV_VertexID から水の高さ場の格子で作るので、入力は無い。9e2w の c③）
            { StandardShader::Water, "Water", "WaterVS.cso", "WaterPS.cso", {}, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            { StandardShader::WaterMs, "WaterMs", "WaterVS.cso", "WaterMsPS.cso", {}, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            { StandardShader::GpuParticle, "GpuParticle", "GpuParticleVS.cso", "GpuParticlePS.cso", {}, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            // 稲妻の帯（LightningPass。天気の見た目の w4。頂点は SV_VertexID と SV_InstanceID から作るので、入力は無い）
            { StandardShader::Lightning, "Lightning", "LightningVS.cso", "LightningPS.cso", {}, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            // 滝の幕（WaterPass。9e2w の c⑤。頂点は SV_VertexID と SV_InstanceID から作るので、入力は無い）
            { StandardShader::Waterfall, "Waterfall", "WaterfallVS.cso", "WaterfallPS.cso", {}, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            { StandardShader::WaterfallMs, "WaterfallMs", "WaterfallVS.cso", "WaterfallMsPS.cso", {}, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            // SkyVolumetric: 空の体積の雲の版（9e2w の d6）。頂点のシェーダーと入力は Sky と同じ
            { StandardShader::SkyVolumetric, "SkyVolumetric", "SkyVS.cso", "SkyVolumetricPS.cso", {}, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            // モーションベクトル（MotionVectorPass。TAA の t1）。カメラの段は全画面の三角形、物の段は Lit と同じ頂点（VS は位置だけを読む）。スキンの版は t2 で足す
            { StandardShader::MotionVectorCamera, "MotionVectorCamera", "FullScreenVS.cso", "MotionVectorCameraPS.cso", {}, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
            { StandardShader::MotionVectorObject, "MotionVectorObject", "MotionVectorObjectVS.cso", "MotionVectorObjectPS.cso", VertexPositionNormalTexture::kInputLayout, nullptr, {},
                nullptr, nullptr, nullptr, nullptr },
#if ENGINE_DEBUG_TOOLS
            // パストレースの蓄積の平均を書く全画面の三角形（PathTracePass。Debug と Development だけ。PT0）
            { StandardShader::PathTraceResolve, "PathTraceResolve", "FullScreenVS.cso", "PathTraceResolvePS.cso", {}, nullptr, {}, nullptr, nullptr, nullptr, nullptr },
#endif
        } };

        /// @brief 起動時に作る PSO（標準のシェーダーで、場面の物を描く的（裏のバッファと深度バッファ、場面の的の Rgba16Float + D24S8）に描く組）の 1 行。
        ///        OpaquePass の Lit / Toon / Unlit / Pbr の片面の組と、Lit / Toon / Pbr のスキンの版の片面の組（混ぜずに比べて書く）と、SkyPass の組（深度を比べるだけ）と、
        ///        OutlinePass の組と、そのスキンの版の組（表を消し、比べて書き、混ぜる）。
        ///        両面と透明の組は、最初に要るときに作る（Debug の Scene の窓の格子の組（8c-2c）は、EditorLinePass が描く先の形式ごとに、最初に描くときに作る）。
        ///        影とポストエフェクトの組は ShadowPass と PostEffectPass が、デバッグの線の組は DebugLinePass が、
        ///        画面の 2D の四角の組は SpritePass が、自分の Initialize で作る（自分の的か出力にだけ描く鍵。デバッグの線は Release には無い）。
        ///        粒の組は、ParticlePass が描く先の形式ごとに、最初に描くときに作る。
        struct StartupPipelineState {
            StandardShader m_shader;
            RasterizerStateType m_rasterizer;
            DepthStencilStateType m_depthStencil;
            BlendStateType m_blend;
            bool m_isSkinned; ///< スキンの版（PipelineStateKey::m_isSkinned）
        };

        /// @brief 場面の的の色と深度の形式（SceneTargetPass の的と同じ。起動時の PSO の組と、多重サンプルを扱えるかの問い合わせに使う）。
        constexpr DXGI_FORMAT kSceneTargetColorFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
        constexpr DXGI_FORMAT kSceneTargetDepthFormat = DXGI_FORMAT_D24_UNORM_S8_UINT;

        /// @brief 起動時の PSO を作る、描く先の形式とサンプルの数の組（裏のバッファと深度バッファ（1 サンプル）と、場面の的（今の多重サンプルの数））。
        struct StartupTarget {
            DXGI_FORMAT m_colorFormat;
            DXGI_FORMAT m_depthFormat;
            std::uint32_t m_sampleCount;
        };

        constexpr std::array<StartupPipelineState, 10> kStartupPipelineStates = { {
            { StandardShader::Lit, RasterizerStateType::CullBack, DepthStencilStateType::ReadWrite, BlendStateType::Opaque, false },
            { StandardShader::Toon, RasterizerStateType::CullBack, DepthStencilStateType::ReadWrite, BlendStateType::Opaque, false },
            { StandardShader::Unlit, RasterizerStateType::CullBack, DepthStencilStateType::ReadWrite, BlendStateType::Opaque, false },
            { StandardShader::Pbr, RasterizerStateType::CullBack, DepthStencilStateType::ReadWrite, BlendStateType::Opaque, false },
            { StandardShader::Lit, RasterizerStateType::CullBack, DepthStencilStateType::ReadWrite, BlendStateType::Opaque, true },
            { StandardShader::Toon, RasterizerStateType::CullBack, DepthStencilStateType::ReadWrite, BlendStateType::Opaque, true },
            { StandardShader::Pbr, RasterizerStateType::CullBack, DepthStencilStateType::ReadWrite, BlendStateType::Opaque, true },
            { StandardShader::Sky, RasterizerStateType::CullBack, DepthStencilStateType::ReadOnly, BlendStateType::Opaque, false },
            { StandardShader::Outline, RasterizerStateType::CullFront, DepthStencilStateType::ReadWrite, BlendStateType::AlphaBlend, false },
            { StandardShader::Outline, RasterizerStateType::CullFront, DepthStencilStateType::ReadWrite, BlendStateType::AlphaBlend, true },
        } };

        /// @brief 裏で作る頻出の PSO（12。場面の的に、今の多重サンプルの数で描く組。起動の後の初めての描画で作られていた鍵を測って選んだ（LT12 の
        ///        tests/logs/regress_qpso: 両面の切り抜き、透明、スキンの両面、粒の加算と半透明）。m_isCutout の行は、多重サンプルのときアルファ・トゥ・カバレッジを立てる）
        struct PrewarmPipelineState {
            StandardShader m_shader;
            RasterizerStateType m_rasterizer;
            DepthStencilStateType m_depthStencil;
            BlendStateType m_blend;
            bool m_isSkinned;
            bool m_isCutout;
        };

        constexpr std::array<PrewarmPipelineState, 9> kPrewarmPipelineStates = { {
            { StandardShader::Lit, RasterizerStateType::CullNone, DepthStencilStateType::ReadWrite, BlendStateType::Opaque, false, true },
            { StandardShader::Toon, RasterizerStateType::CullNone, DepthStencilStateType::ReadWrite, BlendStateType::Opaque, false, true },
            { StandardShader::Pbr, RasterizerStateType::CullNone, DepthStencilStateType::ReadWrite, BlendStateType::Opaque, false, true },
            { StandardShader::Toon, RasterizerStateType::CullNone, DepthStencilStateType::ReadWrite, BlendStateType::Opaque, true, false },
            { StandardShader::Lit, RasterizerStateType::CullBack, DepthStencilStateType::ReadOnly, BlendStateType::AlphaBlend, false, false },
            { StandardShader::Toon, RasterizerStateType::CullBack, DepthStencilStateType::ReadOnly, BlendStateType::AlphaBlend, false, false },
            { StandardShader::Pbr, RasterizerStateType::CullBack, DepthStencilStateType::ReadOnly, BlendStateType::AlphaBlend, false, false },
            { StandardShader::Particle, RasterizerStateType::CullNone, DepthStencilStateType::ReadOnly, BlendStateType::Additive, false, false },
            { StandardShader::Particle, RasterizerStateType::CullNone, DepthStencilStateType::ReadOnly, BlendStateType::AlphaBlend, false, false },
        } };

        /// @brief 1×1 の白の画素（RGBA）。
        constexpr std::array<std::uint8_t, 4> kWhitePixel = { 255, 255, 255, 255 };

        /// @brief 光の記録（PunctualLightRecord）を UploadRing から切り出すときの境界（シェーダーは生のバッファを 4 バイトの境界で読む。記録の中の
        ///        float4 に合わせて 16 にする）。
        constexpr std::uint32_t kPunctualLightRecordAlignment = 16;

        /// @brief 段の行列・境目・テクセルの大きさ・深度のずらしを FrameCB に書く（段は 1 個以上）。
        void WriteShadowCascadeValues(const ShadowCascades& cascades, FrameCB& outConstants) {
            // 使わない段は、最後の段と同じ値にしておく（受ける側は段の数より先を選ばないが、読んでも意味のある値になるように）
            std::array<float, kMaxShadowCascades> splits{};
            std::array<float, kMaxShadowCascades> texelSizes{};
            std::array<float, kMaxShadowCascades> depthBiases{};
            for (std::uint32_t i = 0; i < kMaxShadowCascades; ++i) {
                const std::uint32_t source = std::min(i, cascades.m_count - 1);
                outConstants.g_shadowViewProjections[i] = cascades.m_viewProjections[source];
                splits[i] = cascades.m_splitDepths[source];
                texelSizes[i] = cascades.m_texelSizes[source];
                depthBiases[i] = cascades.m_depthBiases[source];
            }
            outConstants.g_shadowCascadeSplits = Vector4(splits[0], splits[1], splits[2], splits[3]);
            outConstants.g_shadowTexelSizes = Vector4(texelSizes[0], texelSizes[1], texelSizes[2], texelSizes[3]);
            outConstants.g_shadowDepthBiases = Vector4(depthBiases[0], depthBiases[1], depthBiases[2], depthBiases[3]);
        }

        /// @brief 視点の影の段の値を FrameCB に書く（段 0 個なら段の数だけ 0 にする。FW11 と同じ）。
        void WriteShadowConstants(const RenderFrame& frame, const RenderViewFrame& viewFrame, FrameCB& outConstants) {
            const ShadowCascades& cascades = viewFrame.m_shadowCascades;
            if (frame.m_isRayTracedShadowActive) {
                // レイの影（7c）: 段は 0 個にし（影の絵の段を読まない。段を色で見る欄も効かない）、影の距離と強さと法線のずらしを書く
                outConstants.g_shadowCascadeCount = 0;
                outConstants.g_shadowDistance = viewFrame.m_rayTracedShadowDistance;
                outConstants.g_shadowStrength = frame.m_light.m_shadowStrength;
                outConstants.g_shadowNormalBias = frame.m_light.m_shadowNormalBias;
                // 草木の影の絵を重ねるフレームは、その段の値と数と距離を書く（レイの版の Shadow.hlsli が読む。T1 の形 M）
                if (viewFrame.m_isVegetationShadowMapActive && cascades.m_count > 0) {
                    WriteShadowCascadeValues(cascades, outConstants);
                    outConstants.g_vegetationShadowCascadeCount = cascades.m_count;
                    outConstants.g_vegetationShadowDistance = cascades.m_splitDepths[cascades.m_count - 1];
                }
                return;
            }
            outConstants.g_shadowCascadeCount = cascades.m_count;
            if (cascades.m_count == 0) {
                return; // 段 0 個: Lit と Toon は影を読まない（ほかの影の値は 0 のまま）
            }
            WriteShadowCascadeValues(cascades, outConstants);
            outConstants.g_shadowStrength = frame.m_light.m_shadowStrength;
            outConstants.g_shadowDistance = cascades.m_splitDepths[cascades.m_count - 1];
            outConstants.g_shadowNormalBias = frame.m_light.m_shadowNormalBias;
            // 段の色分けは、光の印か、この視点の表示（Game と Scene の窓の「表示」の「影の段の色分け」）のどちらかで付ける
            outConstants.g_shadowShowCascades = frame.m_light.m_shouldShowShadowCascades || viewFrame.m_materialDebugView == MaterialDebugView::ShadowCascades ? 1u : 0u;
        }

        /// @brief 視点 1 つ分のフレームごとの値（FrameCB。b0）を作る（8c-2）。view と projection とカメラの位置と影の段と 1 ピクセルの大きさは視点ごと、
        ///        時間と平行光源と環境光は、どの視点も同じ。
        /// @param frame        このフレームの値（光と、レイの影の印）
        /// @param viewFrame    視点の値（m_view は nullptr でないこと）
        /// @param outputHeight この視点の出力の高さ（画素。1 ピクセルの大きさに使う）
        /// @param environmentIntensity 空から作る環境の光の強さ（0 なら off。どの視点も同じ。9e1c）
        /// @note  材質の値を色で見る表示は、視点の値（viewFrame.m_materialDebugView）を書く
        [[nodiscard]] FrameCB MakeFrameConstants(const RenderFrame& frame, const RenderViewFrame& viewFrame, int outputHeight, float environmentIntensity) {
            const RenderView& view = *viewFrame.m_view;
            FrameCB frameConstants;
            frameConstants.g_viewProjection = view.m_view * view.m_projection;
            frameConstants.g_cameraPosition = view.m_position;
            frameConstants.g_time = static_cast<float>(Time::GetTotalTime());
            frameConstants.g_lightDirection = frame.m_light.m_direction.Normalized();
            frameConstants.g_lightColor = frame.m_light.m_color;
            frameConstants.g_ambientColor = frame.m_light.m_ambientColor;
            frameConstants.g_view = view.m_view;
            // 深さ 1 の所の 1 ピクセルのワールドの大きさ（輪郭線の最小の太さ。FW11 と同じ式。ピクセルは出力の画素）。高さが 0（最小化）か、縦の倍率が 0 以下なら 0
            const float projectionScaleY = view.m_projection.Get(1, 1);
            frameConstants.g_pixelSizePerDepth = outputHeight > 0 && projectionScaleY > 0.0f ? 2.0f / (projectionScaleY * static_cast<float>(outputHeight)) : 0.0f;
            // 影の段（段 0 個なら g_shadowCascadeCount = 0 で影なし）
            WriteShadowConstants(frame, viewFrame, frameConstants);
            frameConstants.g_materialDebugView = static_cast<std::uint32_t>(viewFrame.m_materialDebugView);
            frameConstants.g_environmentIntensity = environmentIntensity;
            frameConstants.g_environmentMaxMipLevel = EnvironmentLighting::kMaxMipLevel;
            // 環境光への上乗せ（雷）。環境の光が off のフレームは g_ambientColor に入っているので 0 にする（二重に足さない）
            const Vector4& ambientBoost = frame.m_light.m_ambientBoost;
            frameConstants.g_environmentAmbientBoost = environmentIntensity > 0.0f ? Vector3(ambientBoost.x, ambientBoost.y, ambientBoost.z) : Vector3(0.0f, 0.0f, 0.0f);
            return frameConstants;
        }

        /// @brief 霧の色の、平行光源の色に掛ける割合（霧の粒が平行光源の光を散らす分の簡易の値。環境光はそのまま足す。天気の見た目の w3）。
        constexpr float kFogSunScatter = 0.25f;

        /// @brief メインの視点の霧の値（FrameCB の霧の欄）を書き、霧の箱は、カメラに近い kMaxFogVolumes 個を記録にしてリングに書く（天気の見た目の w3）。
        /// @return リングが溢れたら false（霧の箱の数は 0 のまま。高さの霧の値は書いてある）
        [[nodiscard]] bool WriteFogConstants(GraphicsDevice& device, const RenderFrame& frame, const RenderView& view, FrameCB& outConstants) {
            const FogSettings& fog = frame.m_fog;
            if (!fog.IsActive()) {
                return true; // 霧の無いフレームは欄を 0 のまま（霞のパスも霧を掛けない）
            }
            outConstants.g_fogDensity = fog.m_density;
            outConstants.g_fogBaseHeight = fog.m_baseHeight;
            outConstants.g_fogHeightFalloff = fog.m_heightFalloff;
            outConstants.g_fogMaxDistance = fog.m_maxDistance;
            // 霧の色: 平行光源の一部と環境光（どちらもシェーダーの値）に、霧の色の掛け値（見た目の色を線形に直した値。FW12-COL-001）を掛ける
            const Vector3 tint = ToShaderColor(fog.m_tint);
            const Vector4& sun = frame.m_light.m_color;
            const Vector4& ambient = frame.m_light.m_ambientColor;
            outConstants.g_fogColor = Vector3((sun.x * kFogSunScatter + ambient.x) * tint.x, (sun.y * kFogSunScatter + ambient.y) * tint.y,
                (sun.z * kFogSunScatter + ambient.z) * tint.z);
            if (fog.m_volumes.empty()) {
                return true;
            }
            // 箱はカメラに近い順に選ぶ（中心までの距離。上限を超えた分は描かない）
            std::array<std::uint32_t, kMaxFogVolumes> chosen{};
            std::array<float, kMaxFogVolumes> chosenDistances{};
            std::uint32_t count = 0;
            for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(fog.m_volumes.size()); ++i) {
                const float distance = (fog.m_volumes[i].m_center - view.m_position).LengthSquared();
                std::uint32_t slot = count;
                if (count < kMaxFogVolumes) {
                    ++count;
                }
                else if (distance >= chosenDistances[kMaxFogVolumes - 1]) {
                    continue;
                }
                else {
                    slot = kMaxFogVolumes - 1;
                }
                // 距離の小さい順に並べたまま入れる
                while (slot > 0 && chosenDistances[slot - 1] > distance) {
                    chosen[slot] = chosen[slot - 1];
                    chosenDistances[slot] = chosenDistances[slot - 1];
                    --slot;
                }
                chosen[slot] = i;
                chosenDistances[slot] = distance;
            }
            UploadRing& ring = device.GetUploadRing();
            const std::optional<UploadAllocation> records = ring.TryAllocate(sizeof(FogVolumeRecord) * count, kPunctualLightRecordAlignment);
            if (!records) {
                return false;
            }
            auto* const out = static_cast<FogVolumeRecord*>(records->m_cpu);
            for (std::uint32_t i = 0; i < count; ++i) {
                const FogVolumeData& data = fog.m_volumes[chosen[i]];
                const Matrix& m = data.m_worldToUnitBox;
                FogVolumeRecord record;
                record.m_toBoxX = Vector4(m.Get(0, 0), m.Get(1, 0), m.Get(2, 0), m.Get(3, 0));
                record.m_toBoxY = Vector4(m.Get(0, 1), m.Get(1, 1), m.Get(2, 1), m.Get(3, 1));
                record.m_toBoxZ = Vector4(m.Get(0, 2), m.Get(1, 2), m.Get(2, 2), m.Get(3, 2));
                record.m_density = data.m_density;
                record.m_edgeSoftness = data.m_edgeSoftness;
                record.m_heightFalloff = data.m_heightFalloff;
                record.m_bottomHeight = data.m_bottomHeight;
                std::memcpy(out + i, &record, sizeof(record));
            }
            outConstants.g_fogVolumeCount = count;
            outConstants.g_fogVolumeBufferIndex = device.GetUploadRingSrvIndex();
            outConstants.g_fogVolumeByteOffset = device.GetUploadRingByteOffset(records->m_gpu);
            return true;
        }

        /// @brief 描けずに早く戻るフレームで、撮る頼み（RequestCapture）があれば Warn を出す（頼みは Draw の頭で受け取って消してある）。
        /// @note  描くのを止めた道（デバイスが落ちた、フレームの記録が壊れた）では出さない（Application::Run が周回を抜けるときに、撮る頼みを捨てる Warn を出すので、二重にしない）。
        void WarnIfCaptureDropped(bool isCaptureRequested, const GraphicsDevice& device) {
            if (isCaptureRequested && !device.IsRenderingStopped()) {
                ENGINE_LOG_WARN("The screenshot is not taken because the frame was not drawn.");
            }
        }

#if ENGINE_DEBUG_TOOLS
        /// @brief 最後の的（Debug の出力。8c-1）の大きさと形式。色と深度は裏のバッファと深度バッファと同じ形式（PSO の鍵が増えない）。表示用の SRV（A を 1）を持つ。
        [[nodiscard]] RenderTargetDesc MakeFinalTargetDesc(int width, int height, const std::array<float, 4>& clearColor) {
            return { static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), RenderTargetColorFormat::Rgba8Unorm, RenderTargetDepthFormat::Depth24Stencil8, clearColor, true };
        }

        constexpr const wchar_t* kFinalTargetName = L"FinalTarget";   ///< 最後の的の資源の名前の頭（PIX と RenderDoc で見分ける）
        constexpr const wchar_t* kEditorTargetName = L"EditorTarget"; ///< 編集用の的の資源の名前の頭（8c-2）

        /// @brief 編集用の視点を描くフレームに、メインの視点の後の束の「入る分だけ切り出す」パスが、影の束と場面の束で使った量に足して、リングの区画の終わりに
        ///        残す大きさ（8 枠。編集用の視点の空の SkyCB（メインの視点が空を off にしていても描けるように）、AO（残りを数えて 1 枠を切り出し、粒の 1 枠を残す）、
        ///        PostEffectCB、256 の境界への切り上げの余りの分。8c-2。FW12-GPU-004）。
        constexpr std::uint64_t kEditorViewTailRingBytes = 8 * UploadRing::kDefaultAlignment;

        /// @brief 途中の的の窓で、球面調和の係数の表示の露出に掛ける倍率（l = 0 の基底の値 1 / (2√π) ≈ 0.282。Environment.hlsli の 0.282095 と同じ値を、写した数でなく
        ///        式で書く。係数 0 は一様な空の明るさ L で約 3.54 L なので、これを掛けると L（空と同じ色）で出る。9e1c の c②）。
        constexpr float kEnvironmentHarmonicsDisplayScale = 0.5f * std::numbers::inv_sqrtpi_v<float>;
#endif

        /// @brief 描く要求に物の表の番号を置き（RenderQueue::AssignObjectIndices）、表（ObjectData の並び）をアップロードのリングに 1 回で書く（DOD-1 の ③）。
        /// @param device 表を切り出すリングと、リング全体の生の SRV を持つ物
        /// @param queue  並べ替えの済んだ描く要求（番号を置く）
        /// @return 表の場所。リングが溢れたら std::nullopt（Error は UploadRing が出す）
        [[nodiscard]] std::optional<ObjectTableLocation> TryWriteObjectTable(GraphicsDevice& device, RenderQueue& queue) {
            const std::uint32_t objectCount = queue.AssignObjectIndices();
            // 要求が無くても 1 つ分を取る（表の場所をいつも持つ。生の SRV の読みは 4 バイトの境界でよいので、リングの既定の境界で切り出す）
            const std::uint64_t tableBytes = static_cast<std::uint64_t>(std::max(objectCount, 1u)) * sizeof(ObjectData);
            // GPU Upload Heap のリングがあれば（Backlog 15）、そこから切り出す（GPU は VRAM から読む）。入らないフレームは今のリングへ（溢れの Error を出さない）
            UploadRing* const objectTableRing = device.FindObjectTableRing();
            const bool isInObjectTableRing = objectTableRing != nullptr && tableBytes <= objectTableRing->GetRemainingBytes();
            UploadRing& ring = isInObjectTableRing ? *objectTableRing : device.GetUploadRing();
            const std::optional<UploadAllocation> allocation = ring.TryAllocate(tableBytes);
            if (!allocation) {
                return std::nullopt;
            }
            auto* const objects = static_cast<ObjectData*>(allocation->m_cpu);
            for (const std::span<const RenderItem> items : { queue.GetOpaqueItems(), queue.GetTransparentItems() }) {
                for (const RenderItem& item : items) {
                    ObjectData object{};
                    object.m_world = item.m_world;
                    object.m_receiveShadows = item.m_shouldReceiveShadows ? 1.0f : 0.0f;
                    object.m_debugColorKeys = item.m_debugColorKeys;                    // 色分けの番号（Game と Scene の窓の「表示」の「色分け」。表示の形）
                    object.m_lodFade = item.m_lodFade;                                  // LOD の段の替わり目の値（DOD-2a の ④）
                    object.m_wetness = item.m_wetness;                                  // 濡れ（濡れの仕組みの wt0）
                    object.m_vertexWaterSrvIndex = item.m_vertexWaterSrvIndex;          // 頂点の水（濡れの仕組みの wt2）
                    object.m_flowDownSrvIndex = item.m_flowDownSrvIndex;                // 流れの下の向き（濡れの仕組みの wt3）
                    std::memcpy(&objects[item.m_objectIndex], &object, sizeof(object)); // アップロードヒープと GPU Upload Heap へは書くだけ（読まない）
                }
            }
            // 草木の要求（型ごとに 1 つ。インスタンスの位置は、この行列のローカル。9e2n）
            for (const VegetationItem& item : queue.GetVegetationItems()) {
                ObjectData object{};
                object.m_world = item.m_world;
                object.m_receiveShadows = item.m_shouldReceiveShadows ? 1.0f : 0.0f;
                std::memcpy(&objects[item.m_objectIndex], &object, sizeof(object));
            }
            if (isInObjectTableRing) {
                return ObjectTableLocation{ device.GetObjectTableRingSrvIndex(), device.GetObjectTableRingByteOffset(allocation->m_gpu) };
            }
            return ObjectTableLocation{ device.GetUploadRingSrvIndex(), device.GetUploadRingByteOffset(allocation->m_gpu) };
        }

        /// @brief start から今までの経過を ms にする（描画の時間の CPU の分）。
        [[nodiscard]] double ToMilliseconds(std::chrono::steady_clock::time_point start) {
            return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        }

        /// @brief 生きている間、描画の時間の 1 つの区切り（GPU のマーカー、GPU のタイムスタンプ、CPU の時計）を開く RAII の部品（Draw の中の区切り用。7d）。
        /// @note  3 つを同じ所で取るので、PIX の区切りと「描画の時間」の行が同じ名前で対応する。CPU の時間は束ごとの列（samples）にため、全部の束がそろってから
        ///        主が FrameTimings に足す（ワーカーのスレッドが記録する束からも使えるように。FrameTimings はスレッド安全ではない）。デストラクタで、GPU の
        ///        タイムスタンプを終えてから CPU の時間をため、最後にマーカーを閉じる（メンバの逆順）。
        class FrameSectionScope final {
        public:
            /// @param device      区切りを付けるデバイス（借用。この部品より長く生きること）
            /// @param commandList 区切りを積むコマンドリスト（借用。開いている束の物）
            /// @param samples     CPU の時間をためる列（借用。束ごと）
            /// @param name        区切りの名前（0 終端のリテラル。借用。同じ）
            [[nodiscard]] FrameSectionScope(GraphicsDevice& device, ID3D12GraphicsCommandList* commandList, std::vector<FrameTimingSample>& samples, const wchar_t* name)
                : m_device(device), m_commandList(commandList), m_samples(samples), m_name(name), m_marker(device, commandList, name), m_gpuSection(device.BeginGpuTiming(commandList, name)), m_start(std::chrono::steady_clock::now()) {}
            ~FrameSectionScope() {
                m_device.EndGpuTiming(m_commandList, m_gpuSection);
                m_samples.push_back(FrameTimingSample{ m_name, ToMilliseconds(m_start) });
            }
            FrameSectionScope(const FrameSectionScope&) = delete;
            FrameSectionScope& operator=(const FrameSectionScope&) = delete;

        private:
            GraphicsDevice& m_device;
            ID3D12GraphicsCommandList* m_commandList;
            std::vector<FrameTimingSample>& m_samples;
            const wchar_t* m_name;
            GpuMarkerScope m_marker;
            std::optional<std::uint32_t> m_gpuSection;
            std::chrono::steady_clock::time_point m_start;
        };

        /// @brief 束ごとの区切りの名前（RecordingBatch の順。GPU はその束のリストの頭から終わりまで、CPU は束の記録の時間）。
        constexpr std::array<const wchar_t*, static_cast<std::size_t>(RecordingBatch::Count)> kBatchTimingNames = { L"ShadowBatch", L"SceneBatch", L"MainBatch" };

        /// @brief パス 1 つを、区切り（GPU のマーカーとタイムスタンプ、CPU の時計）で囲んで Draw する（パスが早く return しても閉じる。名前はリテラルなので、毎フレームの確保は無い）。
        /// @param samples CPU の時間をためる列（束ごと）
        /// @note  パスがためた遷移は、パスの中で出し切る決まり（残すと、次のパスの描く先を置くときまで遅れて出て、その間の Draw が古い状態で読む）。後にアサートで見る。
        void DrawPassInSection(GraphicsDevice& device, IRenderPass& pass, RenderContext& context, std::vector<FrameTimingSample>& samples) {
            const FrameSectionScope section(device, context.m_commandList, samples, pass.GetMarkerName());
            pass.Draw(context);
            ENGINE_ASSERT(!context.m_stateTracker.HasPendingBarriers(), "A render pass left resource barriers pending (flush them inside the pass).");
        }

        /// @brief 生きている間、CPU の時計だけの区切りを開く RAII の部品（BeginFrame と EndFrame。GPU の区切りは GraphicsDevice が自分で記録する）。
        class CpuTimingScope final {
        public:
            [[nodiscard]] CpuTimingScope(FrameTimings& timings, const wchar_t* name) : m_timings(timings), m_name(name), m_start(std::chrono::steady_clock::now()) {}
            ~CpuTimingScope() { m_timings.AddCpu(m_name, ToMilliseconds(m_start)); }
            CpuTimingScope(const CpuTimingScope&) = delete;
            CpuTimingScope& operator=(const CpuTimingScope&) = delete;

        private:
            FrameTimings& m_timings;
            const wchar_t* m_name;
            std::chrono::steady_clock::time_point m_start;
        };

#if ENGINE_DEBUG_TOOLS
        /// @brief 表が使うシェーダーのファイル 1 本（名前（拡張子なし）と、頂点かピクセルか）。
        struct StandardShaderFile {
            std::string m_stem;
            ShaderStage m_stage;
        };

        /// @brief .cso の名前から、拡張子なしの名前にする（.hlsl の名前も同じ）。
        [[nodiscard]] std::string ToShaderFileStem(const char* fileName) { return std::filesystem::path(fileName).stem().string(); }

        /// @brief 表の行が使う .cso（.hlsl。スキンの版を含む）を、1 本 1 回ずつ並べる（同じ頂点のシェーダーを複数の行が使うので、重なりを除く）。
        [[nodiscard]] std::vector<StandardShaderFile> ListStandardShaderFiles() {
            std::vector<StandardShaderFile> files;
            const auto add = [&files](const char* fileName, ShaderStage stage) {
                const std::string stem = ToShaderFileStem(fileName);
                for (const StandardShaderFile& file : files) {
                    if (file.m_stem == stem) {
                        return;
                    }
                }
                files.push_back(StandardShaderFile{ stem, stage });
            };
            for (const StandardShaderEntry& entry : kStandardShaders) {
                add(entry.m_vertexShader, ShaderStage::Vertex);
                add(entry.m_pixelShader, ShaderStage::Pixel);
                if (entry.m_skinnedVertexShader != nullptr) {
                    add(entry.m_skinnedVertexShader, ShaderStage::Vertex);
                }
                if (entry.m_rayTracedShadowPixelShader != nullptr) {
                    add(entry.m_rayTracedShadowPixelShader, ShaderStage::Pixel);
                }
                if (entry.m_meshShader != nullptr) {
                    add(entry.m_meshShader, ShaderStage::Mesh);
                }
                if (entry.m_skinnedMeshShader != nullptr) {
                    add(entry.m_skinnedMeshShader, ShaderStage::Mesh);
                }
                if (entry.m_amplificationShader != nullptr) {
                    add(entry.m_amplificationShader, ShaderStage::Amplification);
                }
            }
            return files;
        }
#endif
    } // namespace

    RenderSystem::RenderSystem() = default;

    RenderSystem::~RenderSystem() { Finalize(); }

    bool RenderSystem::Initialize(GraphicsDevice& device, const std::filesystem::path& shaderDirectory, std::uint32_t msaaSampleCount, AssetManager* assetManager,
        const std::filesystem::path& pipelineCachePath) {
        if (m_device != nullptr) {
            return true;
        }
        m_device = &device;
        // 遮蔽のカリングの既定: 内蔵の GPU（ビデオメモリを共有する GPU）では切る（山を作る時間が草木の得より重いため。DOD-2 の ⑦ の H6）
        m_isOcclusionCullingEnabled = !device.IsUnifiedMemoryArchitecture();
#if ENGINE_DEBUG_TOOLS
        m_meshletCullDebug.Initialize(device); // メッシュシェーダーの道の塊の数え札（DOD-2 の ⑫b）
        m_debugReadback.Initialize(device); // Debug の値の読み戻し（RegisterDebugReadback。9e5c）。主のスレッドを覚える
#endif
        m_shaderDirectory = shaderDirectory;
        // 出力の大きさ（8c-1）は裏のバッファの大きさから始める（パスは AddPass の Initialize でこれを読んで的を作る）
        m_outputWidth = device.GetWidth();
        m_outputHeight = device.GetHeight();
        // 場面の的の多重サンプル（MSAA。9aa）: この GPU が扱える数を調べてから、頼まれた数を扱える数に収める（起動時の PSO の組と、SceneTargetPass の的が読む）
        DetectMsaaSampleCounts();
        m_requestedMsaaSampleCount = msaaSampleCount;
        m_msaaSampleCount = FindSupportedMsaaSampleCount(msaaSampleCount);
        // レイの影の場面（7c）は、RayQuery を使える GPU でだけ作る（無い GPU では、影はいつもシャドウマップ）
        // 標準の計算のルートシグネチャ（9e4。Engine のパスと Game の計算シェーダーの CS が使う）も、描画の物と一緒に作って PSO の表に渡す
        if (!m_rootSignature.Initialize(device.GetDevice()) || !m_computeRootSignature.Initialize(device.GetDevice()) ||
            !m_pipelineStates.Initialize(device.GetDevice(), m_rootSignature.Get(), m_computeRootSignature.Get())) {
            Finalize(); // 作った物を片付ける（CPP-ERR-003）
            return false;
        }
        // PSO のディスクのキャッシュ（12）は、起動時の PSO を作る前に開く（使えなければ Info を出して、キャッシュなしで続ける）
        if (!pipelineCachePath.empty()) {
            PipelineCacheIdentity identity;
            identity.m_vendorId = device.GetAdapterVendorId();
            identity.m_deviceId = device.GetAdapterDeviceId();
            Fnv1a64 driverHash;
            driverHash.AddText(device.GetAdapterDriverVersion());
            identity.m_driverHash = driverHash.GetValue();
            Fnv1a64 rootSignatureHash;
            rootSignatureHash.AddValue(m_rootSignature.GetSerializedHash());
            rootSignatureHash.AddValue(m_computeRootSignature.GetSerializedHash());
            identity.m_rootSignatureHash = rootSignatureHash.GetValue();
            m_pipelineStates.OpenDiskCache(pipelineCachePath, identity);
        }
        if (!LoadStandardShaders() || !CreateWhiteTexture() || !CreateStartupPipelineStates() || (device.IsRayQuerySupported() && !m_raytracingScene.Initialize(device, shaderDirectory)) || !m_environmentLighting.Initialize(device, shaderDirectory)) {
            Finalize(); // 作った物を片付ける（CPP-ERR-003）
            return false;
        }
        // 大気の表（9e2w の a③）は、デバイスとフォルダを覚えるだけ（空が on になるまで資源も PSO も作らない）
        m_atmosphereTables.Initialize(device, shaderDirectory);
        ENGINE_LOG_INFO(std::format("Created {} pipeline states at startup.", m_pipelineStates.GetCount()));
        {
            std::string supported;
            for (const std::uint32_t sampleCount : kMsaaSampleCounts) {
                if (IsMsaaSampleCountSupported(sampleCount)) {
                    supported += std::format("{}{}x", supported.empty() ? "" : ", ", sampleCount);
                }
            }
            ENGINE_LOG_INFO(std::format("MSAA: {}x for the scene target (this GPU supports {}).", m_msaaSampleCount, supported));
        }
        // 記録の束を並べて記録するワーカー（7d の ③。影の束の 1 本。CPU が 1 つしか無ければ作らず、主が順に記録する）
        const std::uint32_t workerCount = std::thread::hardware_concurrency() > 1 ? 1u : 0u;
        if (!m_workers.Initialize(workerCount, L"FW12 Worker")) {
            Finalize();
            return false;
        }
        ENGINE_LOG_INFO(std::format("Parallel recording: {} worker thread(s).", m_workers.GetThreadCount()));
        // 頻出の PSO を裏で作り始める（12。最初の描画で作っていた両面・透明・粒の鍵を、読み込みの間に作る）
        StartPipelinePrewarm();
        // 「物ごと」の色分けの枠（MeshRenderer が、物ごとに違う番号を入れる。ほかの仕組みが登録する枠は、この後ろに並ぶ）
        [[maybe_unused]] const std::optional<std::uint32_t> objectSlot = RegisterDebugColorKey("物ごと", "Per object");
        ENGINE_ASSERT(objectSlot == kObjectDebugColorKeySlot, "the per-object debug color key must be slot 0.");
        // 「LOD の段」の色分けの枠（LOD を選ぶ所が、選んだ段の番号を入れる。LodGroup の付いた MeshRenderer（DOD-2a の ③）と、地形の塊（9e2n）。
        // 同じ英語の名前で登録する仕組みは、この枠を受け取る）
        [[maybe_unused]] const std::optional<std::uint32_t> lodSlot = RegisterDebugColorKey("LOD の段", "LOD level");
        ENGINE_ASSERT(lodSlot == kLodDebugColorKeySlot, "the LOD level debug color key must be slot 1.");
#if ENGINE_DEBUG_TOOLS
        // 途中の的の窓の、環境の光の 2 行（9e1c の c②。全部を作れた後、パスを足す前なので、一覧の頭に並ぶ。前の束で作る物なので、GPU が流す順とも合う）
        RegisterEnvironmentDebugTargets();
        // 読み直しが比べる相手（読めなくても起動は続ける。読み直しを断るだけ）
        RememberBuiltShaderInterfaces();
#endif
        // Material に使う標準のシェーダーを、名前で AssetManager に渡す（Scene のファイルのシェーダーの参照 { "standard": "Lit" } を読み書きする。エンジン化の E2 ②）
        if (assetManager != nullptr) {
            assetManager->RegisterStandardShader("Lit", GetStandardShader(StandardShader::Lit));
            assetManager->RegisterStandardShader("Toon", GetStandardShader(StandardShader::Toon));
            assetManager->RegisterStandardShader("Unlit", GetStandardShader(StandardShader::Unlit));
            assetManager->RegisterStandardShader("Pbr", GetStandardShader(StandardShader::Pbr));
            assetManager->RegisterStandardShader("MToon", GetStandardShader(StandardShader::MToon));
        }
        return true;
    }

    void RenderSystem::ReportOcclusionStats(const OcclusionStats& stats) {
        m_occlusionStats = stats;
        m_occlusionStatsSums[0] += stats.m_candidateCount;
        m_occlusionStatsSums[1] += stats.m_phase1Count;
        m_occlusionStatsSums[2] += stats.m_phase2Count;
        m_occlusionStatsSums[3] += stats.m_occludedCount;
        ++m_occlusionStatsReports;
    }

    void RenderSystem::Finalize() {
        // 裏の事前生成を先に止める（作った PSO もディスクのキャッシュに書けるように、書く前に待つ。12）
        StopPipelinePrewarm();
        if (m_device != nullptr) {
            // 走らせた間の描画の時間の平均を 1 行で出す（両構成。並べる・移す変更の前後を比べる物差し。7d）
            const std::string frameTimings = m_frameTimings.DescribeRunAverages();
            if (!frameTimings.empty()) {
                ENGINE_LOG_INFO(frameTimings);
            }
#if ENGINE_DEBUG_TOOLS
            // メッシュシェーダーの道の塊の数（DOD-2 の ⑫b。メインの視点の最後に読み戻した 1 フレームの平均。読み戻せたときだけ）
            if (const MeshletCullStats& meshletStats = m_meshletCullDebug.GetStats(); meshletStats.m_isValid) {
                const auto& early = meshletStats.m_slots[static_cast<std::size_t>(MeshletCullSlot::OpaqueEarly)];
                const auto& late = meshletStats.m_slots[static_cast<std::size_t>(MeshletCullSlot::OpaqueLate)];
                const auto& shadow = meshletStats.m_slots[static_cast<std::size_t>(MeshletCullSlot::Shadow)];
                ENGINE_LOG_INFO(std::format("Meshlet culling (last readback, main view): phase 1 tested {}, drawn {}, frustum {}, cone {}, occluded {}; "
                                            "phase 2 drawn {}, occluded {}, drawn in phase 1 {}; shadows tested {}, drawn {}",
                    early.m_tested, early.m_drawn, early.m_frustum, early.m_cone, early.m_occluded, late.m_drawn, late.m_occluded, late.m_drawnEarlier,
                    shadow.m_tested, shadow.m_drawn));
            }
#endif
            // 遮蔽のカリングの数の平均（DOD-2 の ⑧'。メインの視点。読み戻せた回だけ）
            if (m_occlusionStatsReports > 0) {
                const auto average = [this](std::size_t index) { return static_cast<double>(m_occlusionStatsSums[index]) / static_cast<double>(m_occlusionStatsReports); };
                ENGINE_LOG_INFO(std::format("Occlusion culling (average over {} frames, main view): candidates {:.1f}, drawn in phase 1 {:.1f}, drawn in phase 2 {:.1f}, occluded {:.1f}.",
                    m_occlusionStatsReports, average(0), average(1), average(2), average(3)));
            }
            // GPU がまだ実行中のコマンドリストが参照する物（PSO、ルートシグネチャ、パスの資源）を手放すと、デバッグレイヤーが #921
            // （An ID3D12RootSignature object referenced in a command list was deleted prior to executing the command list）を出す。先に全部待つ
            m_device->WaitForGpu();
            // この回に使った PSO をディスクのキャッシュに書く（12。落ちたデバイスでは書かない。開いていなければ何もしない）
            if (!m_device->IsDeviceLost()) {
                static_cast<void>(m_pipelineStates.SaveDiskCache());
            }
        }
        m_workers.Finalize(); // 束の記録の途中で Finalize することは無いが、残っている仕事を待ってから止める
#if ENGINE_DEBUG_TOOLS
        // Debug の値の読み戻しの一覧も、登録したパスのバッファを指すので、パスを終える前に消す（9e5c）
        m_debugReadbacks.clear();
        m_meshletCullDebug.Finalize();
        m_debugReadback.Finalize();
        // 途中の的の一覧は、登録したパスと環境の光（m_environmentLighting）を指すので、パスと環境の光を終える前に消す（9e1 の a⑤、9e1c の c②）
        m_debugTargets.clear();
        m_debugTargetViewImages.fill(nullptr);
        m_debugTargetViewImageTargets.fill(-1);
        m_debugTargetViewRequests.fill(DebugTargetViewRequest{});
#endif
        for (auto it = m_passes.rbegin(); it != m_passes.rend(); ++it) {
            (*it)->Finalize();
        }
        m_passes.clear();
        for (std::vector<IRenderPass*>& passes : m_batchPasses) {
            passes.clear();
        }
        m_lastPass = nullptr;
        m_shadowMapSrvIndex.reset();
        m_frameRaytracingViews.reset();
        m_frameObjectTable.reset();
        for (std::shared_ptr<Shader>& shader : m_standardShaders) {
            shader.reset();
        }
        // 白と環境の光とレイの影の場面は遅延解放の列へ（GraphicsDevice::Finalize が GPU を待った後に手放す。落ちたデバイスでは AbandonResources が捨てる）。
        // 初期化の逆の順（環境の光 → レイの影の場面。CPP-VOC-002）
        m_environmentLighting.Finalize();
        m_atmosphereTables.Finalize();
        m_raytracingScene.Finalize();
        m_whiteTexture.Destroy();
#if ENGINE_DEBUG_TOOLS
        m_finalTarget.Destroy(); // 最後の的（8c-1）も遅延解放の列へ
        m_isFinalTargetEnabled = false;
        m_editorTarget.Destroy(); // 編集用の的（8c-2）も同じ
        m_editorOutputWidth = 0;
        m_editorOutputHeight = 0;
        m_displayTargets.fill(nullptr);
        m_displayTargetCount = 0;
#endif
        // 落ちたデバイスでは、実行されなかった命令が参照する PSO とルートシグネチャを Release せずに捨てる（GraphicsDevice::AbandonResources と同じ方針）
        const bool isDeviceLost = m_device != nullptr && m_device->IsDeviceLost();
        if (isDeviceLost) {
            m_pipelineStates.Abandon();
            m_computeRootSignature.Abandon();
            m_rootSignature.Abandon();
        }
        else {
            m_pipelineStates.Finalize(); // PSO はルートシグネチャを参照するので、先に手放す
            m_computeRootSignature.Finalize();
            m_rootSignature.Finalize();
        }
        // Engine のパスの計算シェーダー（9e4）は、PSO の表の鍵が無くなった後に手放す
        m_engineComputeShaders.clear();
        m_gpuCompute = nullptr;
        m_shaderDirectory.clear();
        m_isCaptureRequested = false;
        m_capturedImage.reset();
        m_frameTimings.Clear();
#if ENGINE_DEBUG_TOOLS
        m_builtShaderInterfaces.clear();
        m_isShaderReloadAvailable = false;
#endif
        m_outputWidth = 0;
        m_outputHeight = 0;
        m_msaaSampleCount = 1;
        m_requestedMsaaSampleCount = 1;
        m_isMsaaSampleCountSupported.fill(false);
        m_device = nullptr;
    }

    bool RenderSystem::AddPass(std::unique_ptr<IRenderPass> pass) {
        ENGINE_ASSERT(m_device != nullptr, "RenderSystem is not initialized.");
        ENGINE_ASSERT(pass != nullptr, "pass is null.");
        // 束の順（Shadow → Scene → Main）を守る（後の束のパスを足した後に、前の束のパスは足せない。束の間の順は ExecuteCommandLists の順で決まるので、
        // 足した順と描く順が食い違わないように。7d の ③）
        const RecordingBatch batch = pass->GetRecordingBatch();
        if (batch >= RecordingBatch::Count) {
            ENGINE_LOG_ERROR(std::format("failed: the render pass returns an invalid recording batch ({}).", static_cast<int>(batch)));
            return false;
        }
        // 比べる相手は、最後に描くパス（IsDrawnLast。ImGuiPass。8c-1）を除いた並びの最後（最後に描くパスより後ろには入れないため）
        const std::size_t ordinaryCount = m_passes.size() - (m_lastPass != nullptr ? std::size_t{ 1 } : std::size_t{ 0 });
        if (ordinaryCount > 0 && batch < m_passes[ordinaryCount - 1]->GetRecordingBatch()) {
            ENGINE_LOG_ERROR(std::format("failed: the render pass cannot be added because its recording batch ({}) comes before the previous pass's batch ({}). Add the passes in the order Shadow, Scene, Main.",
                static_cast<int>(batch), static_cast<int>(m_passes[ordinaryCount - 1]->GetRecordingBatch())));
            return false;
        }
        const bool isDrawnLast = pass->IsDrawnLast();
        if (isDrawnLast && (batch != RecordingBatch::Main || m_lastPass != nullptr)) {
            ENGINE_LOG_ERROR("failed: the render pass drawn last must be in the Main recording batch, and only one such pass can be added.");
            return false;
        }
#if ENGINE_DEBUG_TOOLS
        // Initialize の中で途中の的の一覧に足した行は、失敗したら外す（行の読み先は、ここで消えるパスを指す。9e1 の a⑤）
        const std::size_t debugTargetCount = m_debugTargets.size();
        const std::size_t debugReadbackCount = m_debugReadbacks.size();
#endif
        if (!pass->Initialize(*m_device, *this)) {
#if ENGINE_DEBUG_TOOLS
            m_debugTargets.resize(debugTargetCount);
            m_debugReadbacks.resize(debugReadbackCount);
#endif
            return false;
        }
        IRenderPass* const added = pass.get();
        std::vector<IRenderPass*>& batchPasses = m_batchPasses[static_cast<std::size_t>(batch)];
        if (m_lastPass != nullptr) {
            // 最後に描くパス（ImGuiPass）の前に入れる（Debug でも Game のパスが最後の的に描かれ、Game の窓に出る。8c-1 の問 3）。最後に描くパスは後の束にあるので、
            // 後の束のパスはその前、前の束のパスは束の終わり
            if (batch == RecordingBatch::Main) {
                batchPasses.insert(batchPasses.end() - 1, added);
            }
            else {
                batchPasses.push_back(added);
            }
            m_passes.insert(m_passes.end() - 1, std::move(pass));
            return true;
        }
        batchPasses.push_back(added);
        m_passes.push_back(std::move(pass));
        if (isDrawnLast) {
            m_lastPass = added;
        }
        return true;
    }

    void RenderSystem::Draw(RenderFrame& frame) {
        ENGINE_ASSERT(m_device != nullptr, "RenderSystem is not initialized.");
#if ENGINE_DEBUG_TOOLS
        ++m_drawIndex; // 途中の的の窓が、前のフレームに写したかを比べる（9e1 の a⑤）
#endif
        // 撮る頼みは、このフレームで受け取って消す（描けずに早く戻る道でも、1 回の頼みはこのフレームで終わる。残すと、描けるようになった後のフレームで、
        // 頼みの無い読み戻しが走る。FW11 の Draw には早く戻る道が無く、毎フレーム消していた）
        const bool isCaptureRequested = std::exchange(m_isCaptureRequested, false);
        // 描画の時間（7d）: CPU はこのフレームの Draw の中の区切りを時計で測り、GPU は同じ区切りのタイムスタンプを GraphicsDevice が組ごとの区画に記録して、
        // 同じ番号の組を次に使う BeginFrame で読む（FrameTimings。区切りの名前は GPU のマーカーと同じ）
        const std::chrono::steady_clock::time_point drawStart = std::chrono::steady_clock::now();
        // 大気の表（9e2w の a③）は、空が最初に on になったフレームの前に作る（資源と枡を借りるのはフレームの外。off なら何もしない）
        m_atmosphereTables.EnsureCreated(frame.m_mainView.m_sky);
        // フレームの外でしか作れない資源を、要求を見て作る（FireVolumePass の格子など）
        for (const std::unique_ptr<IRenderPass>& pass : m_passes) {
            pass->PrepareFrame(frame);
        }
        {
            // フレームの始め（コマンドリストを開き、裏のバッファを的にして消す）。D3D12 の区切り（マーカー）はコマンドリストが開いていないと置けないので、
            // 消去の区切り（と GPU の時間）は GraphicsDevice::BeginFrame の中にある。CPU の分（フェンスの待ちと Reset）はここで測る
            const CpuTimingScope beginFrameTiming(m_frameTimings, GraphicsDevice::kBeginFrameTimingName);
            m_device->BeginFrame(frame.m_mainView.m_clearColor);
        }
        if (!m_device->IsFrameOpen()) {
            WarnIfCaptureDropped(isCaptureRequested, *m_device);
            return; // 開けなかった（デバイスが落ちた後、Resize に失敗して裏のバッファが無いときなど。Error は出してある）
        }
        AddCompletedGpuTimings();
        for (BatchState& batch : m_batches) {
            // 束ごとの物をこのフレームの形に戻す（前のフレームのパスがためたままの遷移は無い決まり。RecordBatch が束の中のパスの後にアサートで見る）
            ENGINE_ASSERT(!batch.m_stateTracker.HasPendingBarriers(), "Resource barriers are left pending from the last frame.");
            batch.m_cpuSamples.clear();
            batch.m_endTarget = nullptr;
        }
        m_frameRaytracingViews.reset();
        m_frameObjectTable.reset();
        m_isFrameEnvironmentLightingActive = false;
        // 影の段は、光と視点のカメラから、視点ごとに毎フレーム作る（ShadowPass が描き、Lit と Toon が FrameCB の値で読む）。影のパスが無ければ 0 個。
        // CPU の計算だけ（リングを使わない）なので、FrameCB を書く前にそろっていればよい（BeginFrame の後。頂点モーフの差分の写しとは別の行）
        // 影の付け方（7c）: レイの影は、影を落とす光があり、GPU が RayQuery を使えるときだけ（無ければ Warn を 1 回出して、シャドウマップで描く）。
        // レイの影でも段は作る（影の距離をカメラの遠い面で切った値を、段の終わりから取る。ShadowPass は描かない）
        const bool isRayTracedShadowRequested = frame.m_light.m_shouldCastShadows && frame.m_light.m_shadowTechnique == ShadowTechnique::RayTraced;
        if (isRayTracedShadowRequested && !m_device->IsRayQuerySupported() && !m_hasWarnedRayTracedShadowUnsupported) {
            ENGINE_LOG_WARN("Ray-traced shadows are requested, but the GPU does not support RayQuery (raytracing tier 1.1); shadow maps are used instead.");
            m_hasWarnedRayTracedShadowUnsupported = true;
        }
        frame.m_isRayTracedShadowActive = isRayTracedShadowRequested && m_device->IsRayQuerySupported();
        // レイの影のフレームで、草木の影の絵を重ねるか（T1 の形 M）: ShadowPass があり、影の描き手のどれかに、このフレームに描く物がある時。
        // 段は、影の距離を草木の影の距離にした光の写しで作る（物の影はレイが付けるので、ShadowPass は草木だけを描く）
        const bool isVegetationShadowMapRequested = frame.m_isRayTracedShadowActive && m_isShadowPassAvailable &&
                                                    std::ranges::any_of(m_shadowCasterDrawers, [&frame](const IShadowCasterDrawer* drawer) { return drawer->HasShadowCasters(frame); });
        LightData vegetationShadowLight = frame.m_light;
        vegetationShadowLight.m_shadowDistance = ResolveVegetationShadowDistance(frame.m_light);
        // 視点ごとの値（8c-2）。メインの視点と、描くフレームは編集用の視点（Debug の Scene の窓）。パスは、視点で変わる値を RenderContext（m_viewFrame と GetView）から読む。
        // 遮蔽（AO。7c-2）は、その視点の AO が on で、GPU が対応しているフレームだけ。対応していなければ Warn を 1 回出して、このフレームの欄を off にする
        // （場面の的も AO のためには使わず、絵は off と同じ）。場面の TLAS を作れたかで、下で印を決め直す
        // 材質の値を色で見る表示（9e1b の ③）は視点ごと。メインの視点は SetMaterialDebugView の値、編集用の視点は RenderView の値（Scene の窓の「表示」）
        const auto prepareViewFrame = [this, &frame, isVegetationShadowMapRequested, &vegetationShadowLight](RenderViewId id, RenderView& view,
                                                                                                             MaterialDebugView materialDebugView) -> RenderViewFrame& {
            // 値を出す表示の間は、その視点にポストエフェクトと遮蔽（AO）を掛けない（露出 1、出口の曲線なしで sRGB に直すだけ。表示の値が光ったり暗くなったり
            // しないように。Debug の Scene の窓の「ポストエフェクト」を外したときと同じ）。光を残す表示（光だけ、段の色分け、色分け）は、いつものまま掛ける
            if (IsMaterialValueView(materialDebugView)) {
                view.m_postEffects = PostEffectSettings{};
            }
            if (view.m_postEffects.m_isAmbientOcclusionEnabled && !m_device->IsRayQuerySupported()) {
                if (!m_hasWarnedAmbientOcclusionUnsupported) {
                    ENGINE_LOG_WARN("Ambient occlusion is requested, but the GPU does not support raytracing; the scene is drawn without ambient occlusion.");
                    m_hasWarnedAmbientOcclusionUnsupported = true;
                }
                view.m_postEffects.m_isAmbientOcclusionEnabled = false;
            }
            RenderViewFrame& viewFrame = m_viewFrames[static_cast<std::size_t>(id)];
            viewFrame = RenderViewFrame{};
            viewFrame.m_id = id;
#if ENGINE_DEBUG_TOOLS
            // パストレースの視点（PT0）は、場面の物を描くパスを飛ばし、PathTracePass の平均の絵をポストエフェクトに通す。FXAA（ジッターで縁は収束する）と
            // AO（実際に遮る絵の上に重ねない）は、その視点だけ掛けない。ブルーム・露出・出口の曲線は、いつものまま掛ける
            if (m_pathTracedView == id && IsPathTraceAvailable()) {
                viewFrame.m_isPathTraced = true;
                view.m_postEffects.m_isFxaaEnabled = false;
                view.m_postEffects.m_isAmbientOcclusionEnabled = false;
                // 値を出す「出す物」（基本色・法線など。PT1）の間は、材質の値の表示と同じく、ポストエフェクトを掛けない（ラスターの表示と同じ値の色にする）
                if (IsPathTraceValueOutput(m_pathTracePass->GetOutput())) {
                    view.m_postEffects = PostEffectSettings{};
                }
            }
#endif
            viewFrame.m_view = &view;
            viewFrame.m_materialDebugView = materialDebugView;
            viewFrame.m_isAmbientOcclusionActive = view.m_postEffects.m_isAmbientOcclusionEnabled;
            viewFrame.m_shadowCascades = m_isShadowPassAvailable || frame.m_isRayTracedShadowActive ? FitShadowCascades(view, frame.m_light, kShadowTileSize) : ShadowCascades{};
            if (frame.m_isRayTracedShadowActive) {
                // レイの影の距離は、光の影の距離の段の終わり（カメラの遠い面で切った値）。草木の影の絵を重ねるなら、段を草木の影の距離で作り直す（T1 の形 M）
                const ShadowCascades& rayCascades = viewFrame.m_shadowCascades;
                viewFrame.m_rayTracedShadowDistance = rayCascades.m_count > 0 ? rayCascades.m_splitDepths[rayCascades.m_count - 1] : 0.0f;
                if (isVegetationShadowMapRequested && rayCascades.m_count > 0) {
                    viewFrame.m_shadowCascades = FitShadowCascades(view, vegetationShadowLight, kShadowTileSize);
                    viewFrame.m_isVegetationShadowMapActive = viewFrame.m_shadowCascades.m_count > 0;
                }
            }
            return viewFrame;
        };
        RenderViewFrame& mainViewFrame = prepareViewFrame(RenderViewId::Main, frame.m_mainView, m_materialDebugView);
#if ENGINE_DEBUG_TOOLS
        // 撮る頼み（F9）のフレームで、メインの視点がパストレースなら、PathTracePass が蓄積も読み戻しへ写す（PNG と一緒に PFM を書くため。PT0）
        if (isCaptureRequested) {
            m_capturedPathTraceImage.reset();
            mainViewFrame.m_shouldCapturePathTrace = mainViewFrame.m_isPathTraced;
        }
#endif
        RenderViewFrame* editorViewFrame = nullptr; // 編集用の視点を描くフレームだけ入る（Release は、いつも nullptr）
        // メインの視点を描くか（8c-2 の問 2。Debug の Game の窓の絵が見えないフレームは描かない。撮る頼みのあるフレームは、Game の窓の絵を撮るので描く。Release は、いつも描く）
        bool shouldDrawMainView = true;
#if ENGINE_DEBUG_TOOLS
        shouldDrawMainView = !frame.m_isMainViewHidden || isCaptureRequested;
        // メッシュシェーダーの道の塊の数え札と、カリングの視点を止める印（描くメインの視点だけ。DOD-2 の ⑫b）
        mainViewFrame.m_meshletCullDebug = shouldDrawMainView ? &m_meshletCullDebug : nullptr;
        if (shouldDrawMainView) {
            m_meshletCullDebug.BeginMainView(frame.m_mainView);
        }
        // Game の窓の上の帯の「デバッグの線」を外していれば、メインの視点に線を描かない（編集用の視点には描く）
        mainViewFrame.m_shouldDrawDebugLines = !frame.m_isMainViewDebugLinesHidden;
        // 編集用の視点（8c-2）は、RenderFrame に入っていて、編集用の的があるフレームだけ描く
        if (frame.m_editorView && m_editorTarget.IsCreated()) {
            editorViewFrame = &prepareViewFrame(RenderViewId::Editor, *frame.m_editorView, frame.m_editorView->m_materialDebugView < MaterialDebugView::Count ? frame.m_editorView->m_materialDebugView : MaterialDebugView::None);
            // Scene の窓の下の帯の「デバッグの線」を外していれば、編集用の視点に線を描かない（8c-2c）
            editorViewFrame->m_shouldDrawDebugLines = !frame.m_isEditorViewDebugLinesHidden;
        }
        // ImGui の窓に出す的（最後に描くパスが、読む状態にする。編集用の的は、このフレームに描かなくても、作ってあれば入れる）
        m_displayTargetCount = 0;
        for (RenderTarget* const target : { &m_finalTarget, &m_editorTarget }) {
            if (target->IsCreated()) {
                m_displayTargets[m_displayTargetCount++] = target;
            }
        }
#endif
        // 前の束（番号 kPreSlot。BeginFrame が消去を記録して開いた主のリスト）に、FrameCB と LightCB の書き込みと、計算のキューを使わないフレームの加速構造を記録する
        // （7d の ③）。ルートシグネチャはリストごとに置く（これを置かずに描くと、デバッグレイヤーが Draw で止める（guide の「壊して確かめる」）。ほかの束の頭は
        // BindFrameBindings が置く）。この束には描く命令は無い（Debug では、終わりに最後の的を描く状態にして消す。8c-1）
        const GraphicsDevice::CommandListHandle preList = m_device->GetCommandListHandle(kPreSlot);
        ID3D12GraphicsCommandList* const commandList = preList.m_list;
        commandList->SetGraphicsRootSignature(m_rootSignature.Get());
        // 空から作る環境の光（9e1c）: 場面の空（メインの視点の SkySettings）と環境の光が on で、空の値のうち環境の光に効く欄（IsSameSkyEnvironment）が前に作ったときと違うフレームは、ここで作り直す
        // （FrameCB の強さは、作ってあるかで決まるので、FrameCB を書く前。作り直せなかったフレーム（リングが足りない）は、前に作った物があればそれを使う。
        // 作る仕事は前の束の ResourceStateTracker で遷移させ、影と場面の束は読むだけ。FW12-GPU-010）
        const SkySettings& sky = mainViewFrame.m_view->m_sky;
        // 大気の表（9e2w の a③）は環境の光より先に作り直す（環境の光が同じ表を読む）。空が off なら何も記録しない
        if (AtmosphereTables::IsRequested(sky)) {
            const FrameSectionScope section(*m_device, commandList, m_batches[kPreSlot].m_cpuSamples, L"AtmosphereTables");
            m_atmosphereTables.Update(commandList, m_batches[kPreSlot].m_stateTracker, *mainViewFrame.m_view, frame.m_light);
        }
        const double environmentSeconds = Time::GetTotalTime();
        if (m_environmentLighting.ShouldBuild(sky, frame.m_light, m_atmosphereTables, environmentSeconds)) {
            const FrameSectionScope section(*m_device, commandList, m_batches[kPreSlot].m_cpuSamples, L"EnvironmentLight");
            (void)m_environmentLighting.Build(commandList, m_batches[kPreSlot].m_stateTracker, sky, frame.m_light, m_atmosphereTables, environmentSeconds);
        }
        m_isFrameEnvironmentLightingActive = EnvironmentLighting::IsRequested(sky) && m_environmentLighting.IsBuilt();
        const float environmentIntensity = m_isFrameEnvironmentLightingActive ? sky.m_environmentIntensity : 0.0f;
#if ENGINE_DEBUG_TOOLS
        m_frameEnvironmentIntensity = environmentIntensity; // パストレースが読む（PT3）
#endif
        bool isFrameConstantsWritten = false;
        {
            // フレームごとの値（b0）。リングに書いて、ルート CBV として置く（D3D11 の Map(WRITE_DISCARD) → VSSetConstantBuffers の代わり）
            const FrameSectionScope section(*m_device, commandList, m_batches[kPreSlot].m_cpuSamples, L"FrameConstants");
            // 前の world の列（TAA の t1。頼まれたフレームだけ）は、場所を FrameCB に書くので、ここで切り出す（中身は物の表の番号を振った後に書く）
            AllocatePreviousWorldTable(frame.m_queue);
            FrameCB frameConstants = MakeFrameConstants(frame, mainViewFrame, m_outputHeight, environmentIntensity);
            ApplyPreviousViewProjection(RenderViewId::Main, m_outputWidth, m_outputHeight, frameConstants);
            // 霞の値（9e2w の a⑤。追加の問 14）は、メインの視点にだけ書く（霞の表はメインの視点の錐台で作る。編集用の視点は 0 のままで霞を掛けない。追加の問 12）
            m_atmosphereTables.ApplyHazeToFrameConstants(sky, frameConstants);
            // 雲の影（9e2w の b③）は、どの視点にも書く
            m_atmosphereTables.ApplyCloudShadowToFrameConstants(sky, frame.m_light, frameConstants);
            // 霧（天気の見た目の w3）も、霞と同じく、メインの視点にだけ書く（霧を掛ける霞のパスは、メインの視点だけで描く）
            isFrameConstantsWritten = WriteFogConstants(*m_device, frame, *mainViewFrame.m_view, frameConstants);
            isFrameConstantsWritten = isFrameConstantsWritten && m_frameConstants[static_cast<std::size_t>(RenderViewId::Main)].WriteAndBind(m_device->GetUploadRing(), commandList, kRootParameterFrameCB, frameConstants);
#if ENGINE_DEBUG_TOOLS
            // 編集用の視点の FrameCB（8c-2。view、projection、カメラの位置、影の段、1 ピクセルの大きさが、メインの視点と違う）も、ここで書く
            // （置くのは、後の束で編集用の視点を記録するとき。BindFrameBindings）
            if (isFrameConstantsWritten && editorViewFrame != nullptr) {
                FrameCB editorConstants = MakeFrameConstants(frame, *editorViewFrame, m_editorOutputHeight, environmentIntensity);
                ApplyPreviousViewProjection(RenderViewId::Editor, m_editorOutputWidth, m_editorOutputHeight, editorConstants);
                m_atmosphereTables.ApplyCloudShadowToFrameConstants(sky, frame.m_light, editorConstants);
                isFrameConstantsWritten = m_frameConstants[static_cast<std::size_t>(RenderViewId::Editor)].Write(m_device->GetUploadRing(), editorConstants);
            }
#endif
        }
        // 点光源とスポット（b8。Lit・Toon・Pbr のピクセルシェーダーが読む。ほかのパスは b8 を使わないので、置いたまま残る）。視点ごとに、その視点に届く光だけを
        // GPU へ渡す（WritePunctualLights。9e5a）。描かない視点（Debug で Game の窓の絵が見えないフレームのメインの視点）は、0 個で書く（束の頭が置く番地は、
        // いつも有効にしておく）。CPU の時間は、区切り PunctualLights に出る（絞り込みと箱への振り分け。2 つの視点の分を足した値）
        m_punctualLightStats.fill(PunctualLightStats{}); // 描かなかった視点に、前に描いたときの数を残さない
        if (isFrameConstantsWritten) {
            const FrameSectionScope section(*m_device, commandList, m_batches[kPreSlot].m_cpuSamples, L"PunctualLights");
            const std::span<const PunctualLightData> lights(frame.m_punctualLights);
            isFrameConstantsWritten = WritePunctualLights(mainViewFrame, shouldDrawMainView ? lights : std::span<const PunctualLightData>());
            if (isFrameConstantsWritten) {
                m_lightConstants[static_cast<std::size_t>(RenderViewId::Main)].Bind(commandList, kRootParameterLightCB);
            }
#if ENGINE_DEBUG_TOOLS
            // 編集用の視点の LightCB（編集用のカメラで絞った光）も、ここで書く（置くのは、後の束で編集用の視点を記録するとき。BindFrameBindings）
            if (isFrameConstantsWritten && editorViewFrame != nullptr) {
                isFrameConstantsWritten = WritePunctualLights(*editorViewFrame, lights);
            }
#endif
            // 上限を超えた視点があれば、超えた最初のフレームに Warn を 1 回ずつ（超えなくなったら、また出せるように戻す）。
            // (1) 見えている光が 1 つの視点の上限を超えた。(2) 光の番号の列が上限を超えて、箱に入らない光が出た
            const PunctualLightStats* overLimit = nullptr;
            std::uint32_t droppedLightCount = 0;
            for (const PunctualLightStats& stats : m_punctualLightStats) {
                if (stats.m_overLimitCount > 0 && (overLimit == nullptr || stats.m_overLimitCount > overLimit->m_overLimitCount)) {
                    overLimit = &stats;
                }
                droppedLightCount = std::max(droppedLightCount, stats.m_droppedLightCount);
            }
            if (overLimit != nullptr) {
                if (!m_hasWarnedPunctualLightLimit) {
                    ENGINE_LOG_WARN(std::format("{} point and spot lights reach one view (the scene has {}); only the {} nearest to the camera are drawn.",
                        overLimit->m_overLimitCount + overLimit->m_visibleCount, overLimit->m_sceneCount, overLimit->m_visibleCount));
                    m_hasWarnedPunctualLightLimit = true;
                }
            }
            else {
                m_hasWarnedPunctualLightLimit = false;
            }
            if (droppedLightCount > 0) {
                if (!m_hasWarnedLightClusterIndexLimit) {
                    ENGINE_LOG_WARN(std::format("The light cluster lists are full ({} entries); {} point and spot lights far from the camera are not drawn in one view.", kMaxLightClusterIndices,
                        droppedLightCount));
                    m_hasWarnedLightClusterIndexLimit = true;
                }
            }
            else {
                m_hasWarnedLightClusterIndexLimit = false;
            }
            // 影を落とす印のある光が、影の絵の枠より多い視点があれば、Warn を 1 回（画面で小さい光から、影なしで照らす。9e5b）
            std::uint32_t unassignedShadowCount = 0;
            for (const PunctualLightStats& stats : m_punctualLightStats) {
                unassignedShadowCount = std::max(unassignedShadowCount, stats.m_unassignedShadowCount);
            }
            if (unassignedShadowCount > 0) {
                if (!m_hasWarnedPunctualShadowTiles) {
                    ENGINE_LOG_WARN(std::format("The point and spot light shadow map is full ({} tiles); {} shadow-casting lights that look small on screen are drawn without shadows.",
                        kMaxPunctualShadowTiles, unassignedShadowCount));
                    m_hasWarnedPunctualShadowTiles = true;
                }
            }
            else {
                m_hasWarnedPunctualShadowTiles = false;
            }
            // 模様のあるスポットのうち、影の枠も模様だけの記録ももらえなかった光があれば、Warn を 1 回（模様なしで照らす。9e5b の b④）
            std::uint32_t unassignedCookieCount = 0;
            for (const PunctualLightStats& stats : m_punctualLightStats) {
                unassignedCookieCount = std::max(unassignedCookieCount, stats.m_unassignedCookieCount);
            }
            if (unassignedCookieCount > 0) {
                if (!m_hasWarnedPunctualCookies) {
                    ENGINE_LOG_WARN(std::format("Too many spot lights with a cookie and no shadow ({} at most per view); {} lights that look small on screen are drawn without the cookie.",
                        kMaxPunctualCookieOnlyRecords, unassignedCookieCount));
                    m_hasWarnedPunctualCookies = true;
                }
            }
            else {
                m_hasWarnedPunctualCookies = false;
            }
        }
        if (!isFrameConstantsWritten) {
            EndFrameAndRecordTimings(drawStart, kPreSlotOnlyOrder); // リングが溢れた（Error は UploadRing が出す）。前の束だけを閉じて、描かずに表示だけする
            WarnIfCaptureDropped(isCaptureRequested, *m_device);
            return;
        }
        // 要求を並べ替える（不透明は層 → Material → 層の中の順、透明は層 → カメラから遠い順。FW11 と同じく Draw の中で行い、パスはこの順に描く）
        frame.m_queue.Sort(mainViewFrame.m_view->m_position);
        // 物の表（DOD-1 の ③）: 描く要求ごとのワールド行列と影を受ける印を、1 回でリングに詰めて書く（パスは b1 に番号を置くだけ。どの視点も同じ表を読む。
        // 書けなければ（リングが溢れた。Error は UploadRing が出す）、このフレームは描く要求を描かない）
        {
            const CpuTimingScope objectTableTiming(m_frameTimings, L"ObjectTable"); // 物の表を書く CPU の時間（GPU Upload Heap の比べ。Backlog 15）
            m_frameObjectTable = TryWriteObjectTable(*m_device, frame.m_queue);
            FillPreviousWorldTable(frame.m_queue);
        }
        // 視錐台のカリング（DOD-2a の ①）: 物の表の番号ごとの囲む球を作り、視点ごとの視錐台と、影の段ごとの箱で、見える印を作る（パスは視点の印を見て、
        // 見えない要求を飛ばす。どの視点も同じ番号で読む）。物の表を書けなかったフレームは、どのパスも要求を描かないので作らない。切ってよいのは、
        // 頂点を Mesh の境界の箱の外へ動かさない、材質の標準のシェーダーで描く物だけ（Game のシェーダーとスキンの物は切らない。MakeItemBoundingSphere）
        m_frustumCullingStats = FrustumCullingStats{};
        if (m_frameObjectTable && m_isFrustumCullingEnabled) {
            const std::array<const Shader*, 5> cullableShaders = { GetStandardShader(StandardShader::Lit).get(), GetStandardShader(StandardShader::Toon).get(),
                GetStandardShader(StandardShader::Unlit).get(), GetStandardShader(StandardShader::Pbr).get(), GetStandardShader(StandardShader::MToon).get() };
            const std::span<const RenderItem> opaqueItems = frame.m_queue.GetOpaqueItems();
            const std::span<const RenderItem> transparentItems = frame.m_queue.GetTransparentItems();
            // 不透明と透明の要求の番号の数（AssignObjectIndices は、その後ろに草木の要求の番号も振るが、草木は VegetationPass が GPU で 1 本ずつ切るので、
            // 球を作らない。9e2n）
            const auto objectCount = static_cast<std::uint32_t>(opaqueItems.size() + transparentItems.size());
            BuildObjectBoundingSpheres(opaqueItems, transparentItems, objectCount, cullableShaders, m_objectSpheres);
            m_frustumCullingStats = CullViewObjects(mainViewFrame);
            if (editorViewFrame != nullptr) {
                (void)CullViewObjects(*editorViewFrame);
            }
        }
        // 頂点モーフの差分を、このフレームのリングに 1 回だけ写す（スキンの要求を描くどのパスも、同じ番地を置く）。BeginFrame の後でないといけない
        // （リングの区画を戻す UploadRing::NewFrame が BeginFrame の中にある。前に写すと、前のフレームの番号で覚えて、モーフが文も無く消える）
        PrepareMorphOffsets(frame.m_queue);
        // Game の計算（9e4。GpuCompute にためた頼み）: 前の束で、影の束と場面の束の前に流す（結果を、このフレームの描画のシェーダーが読めるように）。
        // 視点が 2 つ（Debug の Scene の窓）でも 1 回だけ。計算のルートシグネチャはメインの視点の FrameCB で置く。頼みが切り出す量が区画の残りに
        // 入らないフレームは、記録せずに次のフレームへ持ち越す（RecordGameCompute。そのフレームの描画は、1 フレーム前の中身を読む）
        if (m_gpuCompute != nullptr && m_gpuCompute->GetPendingCommandCount() > 0) {
            const FrameSectionScope section(*m_device, commandList, m_batches[kPreSlot].m_cpuSamples, L"GameCompute");
            RenderContext preContext{ *m_device, preList.m_list, preList.m_list4, preList.m_list6, frame, mainViewFrame, m_batches[kPreSlot].m_stateTracker };
            preContext.m_computeRootSignature = m_computeRootSignature.Get();
            preContext.m_frameConstantsGpuAddress = m_frameConstants[static_cast<std::size_t>(RenderViewId::Main)].GetGpuAddress();
            RecordGameCompute(preContext);
        }
#if ENGINE_DEBUG_TOOLS
        // Debug の窓に出す GPU の値（自動の露出の倍率など。9e5c）: 前の束で、済んだ札を読み、間のフレームごとに次の写しを記録する
        if (!m_debugReadbacks.empty()) {
            RecordDebugReadbacks(commandList, m_batches[kPreSlot].m_stateTracker);
        }
#endif
        // 地形の表面の絵（層の重みと重ね表示。9e2n）: 変わった所を、前の束で GPU の絵へ写す（影の束と場面の束は、読むだけ。視点が 2 つでも 1 回だけ）。
        // 前の束は、切り出すのが主だけなので、区画の残りを数えてよい（FW12-GPU-004）。写す量は、決まった上限と、区画の残りの半分の、小さい方まで
        // （後の定数の分を残す）。入らない分は、次のフレームに回る（写るまでは、前の中身で描かれる）。写しは、主の今のリスト（前の束）に積まれる
        if (const std::span<TerrainSurfaceMaps* const> surfaceMaps = frame.m_queue.GetTerrainSurfaceMaps(); !surfaceMaps.empty()) {
            const FrameSectionScope section(*m_device, commandList, m_batches[kPreSlot].m_cpuSamples, L"TerrainMaps");
            ENGINE_ASSERT(m_device->GetCommandList() == commandList, "the terrain surface maps must be uploaded on the pre batch command list.");
            std::uint64_t budget = std::min(TerrainSurfaceMaps::kMaxUploadBytesPerFrame, m_device->GetUploadRing().GetRemainingBytes(UploadRing::kMaxAlignment) / 2);
            for (TerrainSurfaceMaps* const maps : surfaceMaps) {
                budget -= std::min(budget, maps->Upload(budget));
            }
        }
        // レイの影（7c）と遮蔽（AO。7c-2）: どちらかが on のフレームは場面の加速構造を作り、TLAS と幾何の表の番号を覚えて各束の頭で置く（作れなければ、このフレームは
        // レイの影も AO も無し。FrameCB の段は 0 個）
#if ENGINE_DEBUG_TOOLS
        // パストレースの視点を描くフレーム（PT1）も場面の加速構造を作り、材質の表と場面の指紋も作らせる（ほかのフレームの幾何の表は、PT1 の前と同じバイト列）
        const bool isPathTraceSceneRequested = (shouldDrawMainView && mainViewFrame.m_isPathTraced) || (editorViewFrame != nullptr && editorViewFrame->m_isPathTraced);
        if (m_device->IsRayQuerySupported()) {
            m_raytracingScene.SetPathTraceTablesRequested(isPathTraceSceneRequested);
        }
#else
        constexpr bool isPathTraceSceneRequested = false;
#endif
        if (frame.m_isRayTracedShadowActive || (shouldDrawMainView && mainViewFrame.m_isAmbientOcclusionActive) || (editorViewFrame != nullptr && editorViewFrame->m_isAmbientOcclusionActive) ||
            isPathTraceSceneRequested) {
            const FrameSectionScope section(*m_device, commandList, m_batches[kPreSlot].m_cpuSamples, L"RaytracingScene");
            // 7d の ②: 計算のキューを使うなら、計算のリストに記録して先に出す（GPU が計算（スキン、BLAS、TLAS）を始めている間に CPU はパスを記録し、直接のキューは
            // EndFrame で GPU 側に待たせる）。使わないなら（チェックを外した比べと、壊して確かめる用）、前の束のリストに記録する。
            // この区切りの GPU の時間は前の束のリストの分（計算のリストの分は「Compute」の行）
            ID3D12GraphicsCommandList4* const computeList = m_isAsyncComputeEnabled ? m_device->OpenComputeCommandList() : nullptr;
            std::optional<RaytracingSceneViews> views = m_raytracingScene.Build(frame.m_queue, m_whiteTexture.GetSrvIndex(), computeList != nullptr ? computeList : preList.m_list4);
            if (computeList != nullptr && !m_device->SubmitCompute()) {
                views.reset(); // 閉じられなかった（Error は出してある。描くのは止まる）
            }
            if (views) {
                m_frameRaytracingViews = views;
            }
            else {
                if (frame.m_isRayTracedShadowActive) {
                    // 作れなかったフレームは影なし（FrameCB の段はもう 0 個で書いてある）。段も 0 個にして、ShadowPass が誰も読まない影の絵を描かないようにする
                    frame.m_isRayTracedShadowActive = false;
                    mainViewFrame.m_shadowCascades = ShadowCascades{};
                    mainViewFrame.m_isVegetationShadowMapActive = false; // 草木の影の絵も描かない（T1。FrameCB の草木の段は、レイの版でないシェーダーは読まない）
                    if (editorViewFrame != nullptr) {
                        editorViewFrame->m_shadowCascades = ShadowCascades{};
                        editorViewFrame->m_isVegetationShadowMapActive = false;
                    }
                }
                mainViewFrame.m_isAmbientOcclusionActive = false; // AmbientOcclusionPass は描かない（場面の的には描くので、絵は AO が off の絵）
                if (editorViewFrame != nullptr) {
                    editorViewFrame->m_isAmbientOcclusionActive = false; // 加速構造は視点に依らないので、編集用の視点も同じ
                }
            }
        }
#if ENGINE_DEBUG_TOOLS
        if (m_finalTarget.IsCreated() || editorViewFrame != nullptr) {
            // 最後の的（Debug の出力。8c-1）を描く状態にして消す（消す色は SetFinalTargetClearColor で決めた、的の最適な消す値）。影の束と場面の束は、これを置くだけで
            // 遷移を積まない（並べて記録する束が、同じ資源の状態を書かないため。FW12-GPU-010。RenderContext::BindBackBuffer がアサートで見る）。ImGuiPass が読む状態にする。
            // 編集用の視点を描くフレームは、編集用の的（8c-2）も、ここで描く状態にして消す（描くのは後の束だけだが、出力の的を描く状態にする場所を 1 つにそろえる）
            const FrameSectionScope section(*m_device, commandList, m_batches[kPreSlot].m_cpuSamples, L"FinalTarget");
            ResourceStateTracker& tracker = m_batches[kPreSlot].m_stateTracker;
            const std::array<RenderTarget*, 2> targets = { m_finalTarget.IsCreated() ? &m_finalTarget : nullptr, editorViewFrame != nullptr ? &m_editorTarget : nullptr };
            for (RenderTarget* const target : targets) {
                if (target != nullptr) {
                    tracker.Transition(target->GetColor(), D3D12_RESOURCE_STATE_RENDER_TARGET);
                    tracker.Transition(target->GetDepth(), D3D12_RESOURCE_STATE_DEPTH_WRITE);
                }
            }
            tracker.Flush(commandList);
            for (RenderTarget* const target : targets) {
                if (target != nullptr) {
                    target->Clear(commandList);
                }
            }
        }
#endif
        // 前の束を閉じる（これより後は、束ごとのリストに記録する。7d の ③）
        m_device->CloseCommandList(kPreSlot);
#if ENGINE_DEBUG_TOOLS
        // 影の束と場面の束で使うリングの量を測る（8c-2）。編集用の視点は、同じ要求を同じパスで描き直すので、区画の残りを数えずに、ほぼ同じ量を切り出す
        const std::uint64_t ringBytesBeforeBatches = m_device->GetUploadRing().GetUsedBytes();
#endif
        // 影の束と場面の束を並べて記録する（影はワーカー、場面は主。チェックが off か、ワーカーが無ければ、主が順に記録する）。並べて記録している間、ワーカー（影の束）は
        // 枡・遅延解放・資源の作成・読み込みの写しに触らない（どれも主のスレッドだけ。アサートで止まる）。主は場面の束の中で触ってよい（SceneTargetPass が、消す色の
        // 変わったフレームに場面の的を作り直す）。同じ資源の状態を書く束は 1 つだけ（影の絵は影の束だけ、場面の的は場面の束だけが遷移させる。FW12-GPU-010）。
        // 場面の束をワーカーへ移すときは、その作り直しを束の前（主のスレッドで、束を開く前）へ移す（8 の段の書き残し）
        if (!shouldDrawMainView) {
            // メインの視点を描かないフレーム（8c-2 の問 2）は、影の束と場面の束を開かない（EndFrame は、このフレームに記録した束だけを出す）
        }
        else if (m_isParallelRecordingEnabled && m_workers.GetThreadCount() > 0) {
            m_workers.Run([this, &frame, &mainViewFrame] { RecordBatch(RecordingBatch::Shadow, kShadowSlot, frame, mainViewFrame, nullptr, false); });
            RecordBatch(RecordingBatch::Scene, kSceneSlot, frame, mainViewFrame, nullptr, true);
            // ワーカーの影の束を待つ（待ちの時間は場面の束の列に足す。並べた効きは、ShadowBatch の CPU からこの待ちを引いた分）
            const std::chrono::steady_clock::time_point waitStart = std::chrono::steady_clock::now();
            m_workers.WaitAll();
            m_batches[kSceneSlot].m_cpuSamples.push_back(FrameTimingSample{ L"WaitForWorkers", ToMilliseconds(waitStart) });
        }
        else {
            RecordBatch(RecordingBatch::Shadow, kShadowSlot, frame, mainViewFrame, nullptr, true);
            RecordBatch(RecordingBatch::Scene, kSceneSlot, frame, mainViewFrame, nullptr, true);
        }
        // 編集用の視点が区画の残りを数えずに切り出す量の見積もり（メインの視点も描くフレームだけ。影の束と場面の束で使った量。ワーカーを待った後なので、ほかに切り出す物は無い）
        std::uint64_t editorViewRingBytes = 0;
#if ENGINE_DEBUG_TOOLS
        if (editorViewFrame != nullptr && shouldDrawMainView) {
            editorViewRingBytes = m_device->GetUploadRing().GetUsedBytes() - ringBytesBeforeBatches;
        }
#endif
        // 後の束（主。全部の束がそろってから。頭の描く先は場面の束の終わりの描く先）。リストは開いたままにし、EndFrame が閉じて出す
        RecordMainBatch(frame, mainViewFrame, shouldDrawMainView, editorViewFrame, editorViewRingBytes, m_batches[kSceneSlot].m_endTarget);
        // 撮る頼みがあれば、全部のパスを描いた後、Present の前に出力を読み戻しのバッファへ写す（FLIP_DISCARD なので、Present の後の裏のバッファは中身が決まっていない）
        bool isReadbackRecorded = false;
        if (isCaptureRequested && m_device->IsCommandListOpen(kMainSlot)) {
            const FrameSectionScope section(*m_device, m_device->GetCommandList(), m_batches[kMainSlot].m_cpuSamples, L"Screenshot");
#if ENGINE_DEBUG_TOOLS
            // Debug の出力は最後の的（Game の窓の中身。ImGui の窓は入らない。8c-1）。ImGuiPass が読む状態にした後なので、写す間だけ COPY_SOURCE にして戻す。
            // Game の窓の「表示」で途中の的を出していて、このフレームに写せたなら、その表示用の的（窓に見えている絵）を撮る（表示の形の V8）
            RenderTarget* const gameViewImage = m_debugTargetViewImages[static_cast<std::size_t>(DebugTargetViewChannel::GameView)];
            const bool isGameViewImageDrawn = gameViewImage != nullptr && m_debugTargetViewDrawIndices[static_cast<std::size_t>(DebugTargetViewChannel::GameView)] == m_drawIndex;
            if (isGameViewImageDrawn) {
                isReadbackRecorded = m_device->RequestReadback(gameViewImage->GetColor());
            }
            else {
                isReadbackRecorded = m_finalTarget.IsCreated() ? m_device->RequestReadback(m_finalTarget.GetColor()) : m_device->RequestBackBufferReadback();
            }
#else
            isReadbackRecorded = m_device->RequestBackBufferReadback();
#endif
        }
        // 束ごとにためた CPU の時間を、束の順に足す（ワーカーの分も、そろった後に主が足す。FrameTimings はスレッド安全ではない）
        for (const BatchState& batch : m_batches) {
            m_frameTimings.AddCpu(batch.m_cpuSamples);
        }
        EndFrameAndRecordTimings(drawStart, kSlotOrder);
        // 写す命令を出した後に、GPU が終えるのを待って読む（撮るフレームは止まる）。EndFrame で描くのを止めた道（Close の失敗、Present でデバイスが落ちた）では
        // 読まない（Application::Run が周回を抜けるときに、撮る頼みを捨てる Warn を出すので、二重にしない。読み戻しのバッファは GraphicsDevice::Finalize が片付ける）
        if (isReadbackRecorded && !m_device->IsRenderingStopped()) {
            m_capturedImage = m_device->TryReadBackBuffer();
#if ENGINE_DEBUG_TOOLS
            // パストレースの蓄積の写しは、同じフレームの後の束に記録してあり、TryReadBackBuffer がこのフレームの GPU を待った後なので、そのまま読める（PT0）
            if (m_capturedImage && mainViewFrame.m_shouldCapturePathTrace && m_pathTracePass != nullptr) {
                m_capturedPathTraceImage = m_pathTracePass->TryTakeReadback();
            }
#endif
        }
    }

    void RenderSystem::ApplyPreviousViewProjection(RenderViewId view, int outputWidth, int outputHeight, FrameCB& frameConstants) {
        MotionVectorViewHistory& history = m_motionVectorHistories[static_cast<std::size_t>(view)];
        const std::uint64_t frameNumber = Time::GetFrameCount();
        frameConstants.g_previousViewProjection = SelectPreviousViewProjection(history, frameConstants.g_viewProjection, frameNumber, outputWidth, outputHeight);
        RememberViewProjection(history, frameConstants.g_viewProjection, frameNumber, outputWidth, outputHeight);
        // 今のクリップ空間 → 前のクリップ空間（逆行列が無い行列は単位行列にして、速度 0 にする）
        bool isInvertible = false;
        const Matrix inverseViewProjection = frameConstants.g_viewProjection.Inverse(&isInvertible);
        frameConstants.g_motionVectorReprojection = isInvertible ? inverseViewProjection * frameConstants.g_previousViewProjection : Matrix::Identity();
        if (m_previousWorldTable) {
            frameConstants.g_previousWorldTableIndex = m_device->GetUploadRingSrvIndex();
            frameConstants.g_previousWorldTableOffset = m_device->GetUploadRingByteOffset(m_previousWorldTable->m_gpu);
        }
    }

    void RenderSystem::AllocatePreviousWorldTable(const RenderQueue& queue) {
        m_previousWorldTable.reset();
        m_isPreviousWorldTableFilled = false;
        const bool isRequested = m_isPreviousWorldTableRequested;
        m_isPreviousWorldTableRequested = false;
        if (!isRequested) {
            return;
        }
        // 数は RenderQueue::AssignObjectIndices が振る番号の数と同じ（不透明・透明・草木の要求）
        const std::size_t count = queue.GetOpaqueItems().size() + queue.GetTransparentItems().size() + queue.GetVegetationItems().size();
        m_previousWorldTable = m_device->GetUploadRing().TryAllocate(static_cast<std::uint64_t>(std::max<std::size_t>(count, 1)) * sizeof(PreviousWorldEntry));
    }

    void RenderSystem::FillPreviousWorldTable(const RenderQueue& queue) {
        if (!m_previousWorldTable || !m_frameObjectTable) {
            return;
        }
        auto* const entries = static_cast<PreviousWorldEntry*>(m_previousWorldTable->m_cpu);
        const auto write = [entries](std::uint32_t objectIndex, const Matrix& world) {
            PreviousWorldEntry entry;
            for (int column = 0; column < 3; ++column) {
                entry.m_columns[static_cast<std::size_t>(column)] = Vector4(world.Get(0, column), world.Get(1, column), world.Get(2, column), world.Get(3, column));
            }
            std::memcpy(&entries[objectIndex], &entry, sizeof(entry)); // アップロードヒープへは書くだけ（読まない）
        };
        for (const std::span<const RenderItem> items : { queue.GetOpaqueItems(), queue.GetTransparentItems() }) {
            for (const RenderItem& item : items) {
                write(item.m_objectIndex, item.m_hasPreviousWorld ? item.m_previousWorld : item.m_world);
            }
        }
        for (const VegetationItem& item : queue.GetVegetationItems()) {
            write(item.m_objectIndex, item.m_world);
        }
        m_isPreviousWorldTableFilled = true;
    }

    bool RenderSystem::WritePunctualLights(RenderViewFrame& viewFrame, std::span<const PunctualLightData> lights) {
        const RenderView& view = *viewFrame.m_view;
        const std::size_t viewIndex = static_cast<std::size_t>(viewFrame.m_id);
        // 絞る（視錐台の外の光と、遠すぎる光を外す。上限を超えたら、カメラに近い光を残す）
        VisiblePunctualLights& visible = m_visibleLights[viewIndex];
        CullPunctualLights(lights, view, PunctualLightCullingSettings{}, visible);
        PunctualLightStats& stats = m_punctualLightStats[viewIndex];
        stats = PunctualLightStats{};
        stats.m_sceneCount = visible.m_sceneCount;
        stats.m_visibleCount = static_cast<std::uint32_t>(visible.m_records.size());
        stats.m_outsideCount = visible.m_outsideCount;
        stats.m_fadedOutCount = visible.m_fadedOutCount;
        stats.m_unusableCount = visible.m_unusableCount;
        stats.m_overLimitCount = visible.m_overLimitCount;
        // 光の値は、光の記録にしてリングに並べて書き、b8 には、数と、リング全体の生の SRV の枡の番号と、記録の頭の位置だけを書く（光の数を、cbuffer の
        // 大きさで決めないため）。見えている光が 0 個の視点は、記録を切り出さない（番号と位置は 0 のままで、シェーダーは読まない）
        UploadRing& ring = m_device->GetUploadRing();
        LightCB lightConstants;
        const std::uint32_t lightCount = stats.m_visibleCount;
        if (lightCount > 0) {
            // 影を落とす印のある光に、影の絵の枠を配る（光の記録の影の番号を書くので、記録をリングへ写す前。9e5b）。パスが無い組と、パストレースの視点（PunctualShadowPass が
            // 描かず、光のループも走らない）では配らない（枠ごとのカリングと、枠が足りない Warn も出ない。模様の記録も配らない）
            PunctualShadowAllocation& shadows = m_punctualShadowAllocations[viewIndex];
            shadows.m_shadows.m_count = 0;
            shadows.m_recordCount = 0;
            shadows.m_unassignedLightCount = 0;
            shadows.m_unassignedCookieCount = 0;
            if (m_isPunctualShadowPassAvailable && !viewFrame.m_isPathTraced) {
                AllocatePunctualShadows(lights, visible.m_sourceIndices, view.m_position, visible.m_records, shadows);
                viewFrame.m_punctualShadows = shadows.m_shadows;
                stats.m_shadowTileCount = shadows.m_shadows.m_count;
                stats.m_unassignedShadowCount = shadows.m_unassignedLightCount;
                stats.m_unassignedCookieCount = shadows.m_unassignedCookieCount;
            }
            // 記録は、枠ごとの物と、枠の後ろの模様だけのスポットの物（b④）を 1 つに並べて写す
            if (shadows.m_recordCount > 0) {
                const std::size_t shadowBytes = sizeof(PunctualShadowRecord) * shadows.m_recordCount;
                const std::optional<UploadAllocation> shadowRecords = ring.TryAllocate(shadowBytes, kPunctualLightRecordAlignment);
                if (!shadowRecords) {
                    return false;
                }
                std::memcpy(shadowRecords->m_cpu, shadows.m_records.data(), shadowBytes);
                lightConstants.g_punctualShadowMapIndex = m_punctualShadowMapSrvIndex;
                lightConstants.g_punctualShadowByteOffset = m_device->GetUploadRingByteOffset(shadowRecords->m_gpu);
            }
            const std::size_t recordBytes = sizeof(PunctualLightRecord) * lightCount;
            const std::optional<UploadAllocation> records = ring.TryAllocate(recordBytes, kPunctualLightRecordAlignment);
            if (!records) {
                return false;
            }
            std::memcpy(records->m_cpu, visible.m_records.data(), recordBytes);
            lightConstants.g_punctualLightCount = lightCount;
            lightConstants.g_punctualLightBufferIndex = m_device->GetUploadRingSrvIndex();
            lightConstants.g_punctualLightByteOffset = m_device->GetUploadRingByteOffset(records->m_gpu);
            // 光の箱（クラスター）: 見えている光を、視錐台を切った箱に振り分けて（BuildLightClusterLists。CPU だけ）、箱の表と光の番号の列を、同じリングに
            // 書く。シェーダーは、画素の箱の列の光だけを回す。見えている光が少ない視点（ShouldUseLightClusters。箱の表を引くより、全部回す方が軽い）、
            // 透視投影でない視点（カメラの無い場面など）、切り替えを外している間は、箱を使わずに、見えている光を全部回す印を立てる（表と列は書かない）
            std::optional<LightClusterGrid> grid = m_isLightClusteringEnabled && ShouldUseLightClusters(lightCount) ? TryMakeLightClusterGrid(view) : std::nullopt;
            if (grid) {
                // 奥の切り方を、見えている光がある深さの範囲に合わせる（遠い面までを分けるより枚が薄くなり、箱の列が短くなる）
                FitLightClusterDepthRange(*grid, view, visible.m_bounds);
                LightClusterLists& lists = m_lightClusterLists[viewIndex];
                BuildLightClusterLists(*grid, view, visible.m_bounds, kMaxLightClusterIndices, lists);
                stats.m_isClustered = true;
                stats.m_clusterCountX = grid->m_countX; // BuildLightClusterLists が粗くした後の数
                stats.m_clusterCountY = grid->m_countY;
                stats.m_clusterCountZ = grid->m_countZ;
                stats.m_clusterNearDepth = grid->m_sliceNearDepth;
                stats.m_clusterFarDepth = grid->m_sliceFarDepth;
                stats.m_clusterIndexCount = static_cast<std::uint32_t>(lists.m_indices.size());
                stats.m_maxCountPerCluster = lists.m_maxCountPerCluster;
                stats.m_droppedLightCount = lists.m_droppedLightCount;
                const std::size_t tableBytes = sizeof(std::uint32_t) * lists.m_table.size();
                const std::optional<UploadAllocation> table = ring.TryAllocate(tableBytes, kPunctualLightRecordAlignment);
                if (!table) {
                    return false;
                }
                std::memcpy(table->m_cpu, lists.m_table.data(), tableBytes);
                lightConstants.g_lightClusterTableByteOffset = m_device->GetUploadRingByteOffset(table->m_gpu);
                // 光の番号の列（どの箱にも光が入らなかった視点は、切り出さない。表の数が全部 0 なので、シェーダーは読まない）
                if (!lists.m_indices.empty()) {
                    const std::size_t indexBytes = sizeof(std::uint32_t) * lists.m_indices.size();
                    const std::optional<UploadAllocation> indices = ring.TryAllocate(indexBytes, kPunctualLightRecordAlignment);
                    if (!indices) {
                        return false;
                    }
                    std::memcpy(indices->m_cpu, lists.m_indices.data(), indexBytes);
                    lightConstants.g_lightClusterIndexByteOffset = m_device->GetUploadRingByteOffset(indices->m_gpu);
                }
                lightConstants.g_lightClusterDepthScale = grid->m_depthScale;
                lightConstants.g_lightClusterDepthBias = grid->m_depthBias;
                lightConstants.g_lightClusterCountX = grid->m_countX;
                lightConstants.g_lightClusterCountY = grid->m_countY;
                lightConstants.g_lightClusterCountZ = grid->m_countZ;
            }
            else {
                lightConstants.g_lightClusterFlags |= kLightClusterFlagAllLights;
            }
        }
        return m_lightConstants[viewIndex].Write(ring, lightConstants);
    }

    void RenderSystem::RecordBatch(RecordingBatch batch, std::uint32_t slot, const RenderFrame& frame, const RenderViewFrame& viewFrame, RenderTarget* initialTarget, bool isMainThread) {
        BatchState& state = m_batches[slot];
        const std::optional<GraphicsDevice::CommandListHandle> handle = m_device->OpenCommandList(slot, isMainThread);
        if (!handle) {
            return; // 開けなかった（Error は出してある。この束のパスは描かれない）
        }
        RenderContext context{ *m_device, handle->m_list, handle->m_list4, handle->m_list6, frame, viewFrame, state.m_stateTracker };
        {
            // 束全体の区切り（GPU はこのリストの頭から終わりまで、CPU は束の記録の時間）。中にパスごとの区切りが入る
            const FrameSectionScope batchSection(*m_device, handle->m_list, state.m_cpuSamples, kBatchTimingNames[static_cast<std::size_t>(batch)]);
            BindFrameBindings(context, initialTarget);
            for (IRenderPass* const pass : m_batchPasses[static_cast<std::size_t>(batch)]) {
                // パストレースの視点（PT0）では、場面の物を描くパスを飛ばす
                if (!(viewFrame.m_isPathTraced && pass->IsReplacedByPathTrace())) {
                    DrawPassInSection(*m_device, *pass, context, state.m_cpuSamples);
                }
            }
        }
        state.m_endTarget = context.m_target;
        m_device->CloseCommandList(slot);
    }

    void RenderSystem::RecordMainBatch(RenderFrame& frame, const RenderViewFrame& mainViewFrame, bool shouldDrawMainView, [[maybe_unused]] const RenderViewFrame* editorViewFrame,
        [[maybe_unused]] std::uint64_t editorViewRingBytes, RenderTarget* initialTarget) {
        BatchState& state = m_batches[kMainSlot];
        const std::optional<GraphicsDevice::CommandListHandle> handle = m_device->OpenCommandList(kMainSlot, true);
        if (!handle) {
            return; // 開けなかった（Error は出してある。後の束のパスは描かれず、EndFrame が描くのを止める）
        }
        RenderContext context{ *m_device, handle->m_list, handle->m_list4, handle->m_list6, frame, mainViewFrame, state.m_stateTracker };
#if ENGINE_DEBUG_TOOLS
        // 編集用の視点も描くフレームは、メインの視点の「入る分だけ切り出す」パス（粒、スプライト、デバッグの線）と AO が、編集用の視点の分（影の束と場面の束で
        // 使った量と、後のパスの枠と、編集用の線（格子。8c-2c）の頂点）を区画の終わりに残す（8c-2。FW12-GPU-004。残さないと、線や粒が区画を使い切り、編集用の
        // 視点の定数が溢れて、UploadRing が毎フレーム Error を出し、Scene の窓の物が欠ける）
        if (editorViewFrame != nullptr && shouldDrawMainView) {
            context.m_reservedRingBytes = editorViewRingBytes + kEditorViewTailRingBytes + EstimateEditorLineRingBytes(frame.m_editorLines.size());
        }
#endif
        {
            // 束全体の区切り（GPU はこのリストの頭から終わりまで、CPU は束の記録の時間）。中にパスごとの区切りと、編集用の視点の区切りが入る
            const FrameSectionScope batchSection(*m_device, handle->m_list, state.m_cpuSamples, kBatchTimingNames[static_cast<std::size_t>(RecordingBatch::Main)]);
            BindFrameBindings(context, initialTarget);
            // メインの視点のパス（最後に描くパスは、編集用の視点の後。メインの視点を描かないフレームは、どれも描かない。8c-2 の問 2）
            for (IRenderPass* const pass : m_batchPasses[static_cast<std::size_t>(RecordingBatch::Main)]) {
                if (shouldDrawMainView && pass != m_lastPass && !(mainViewFrame.m_isPathTraced && pass->IsReplacedByPathTrace())) {
                    DrawPassInSection(*m_device, *pass, context, state.m_cpuSamples);
                }
            }
#if ENGINE_DEBUG_TOOLS
            // 編集用の視点（8c-2）。メインの視点のパスを全部記録した後、ImGui の窓（編集用の的を Scene の窓に出す）を描く前
            if (editorViewFrame != nullptr) {
                RecordEditorView(*handle, frame, *editorViewFrame, editorViewRingBytes);
            }
#endif
            // 最後に描くパス（ImGuiPass）は、メインの視点の RenderContext で描く（編集用の視点を記録した後は、リストの結び付けと描く先が編集用の物のままだが、
            // このパスは、描く先もルートシグネチャも自分で置く）
            if (m_lastPass != nullptr) {
                DrawPassInSection(*m_device, *m_lastPass, context, state.m_cpuSamples);
            }
        }
        state.m_endTarget = context.m_target;
        // リストは閉じない（EndFrame が閉じて出す）
    }

    FrustumCullingStats RenderSystem::CullViewObjects(RenderViewFrame& viewFrame) {
        const auto view = static_cast<std::size_t>(viewFrame.m_id);
        FrustumCullingStats stats;
        stats.m_objectCount = static_cast<std::uint32_t>(m_objectSpheres.size());
        stats.m_visibleCount = stats.m_objectCount;
        // 視点の視錐台（ビュー × 射影。カメラの無い視点も、GPU と同じクリップの箱で試すので、描く絵は変わらない）
        Matrix viewProjection = viewFrame.m_view->m_view * viewFrame.m_view->m_projection;
#if ENGINE_DEBUG_TOOLS
        // カリングの視点を止めている間は、止めた視点で試す（メインの視点。DOD-2 の ⑫b）
        if (viewFrame.m_meshletCullDebug != nullptr && viewFrame.m_meshletCullDebug->GetFrozenViewProjection()) {
            viewProjection = *viewFrame.m_meshletCullDebug->GetFrozenViewProjection();
        }
#endif
        if (const std::optional<Frustum> frustum = Frustum::TryFromViewProjection(viewProjection)) {
            stats.m_visibleCount = CullObjects(m_objectSpheres, *frustum, false, m_visibleObjects[view]);
            viewFrame.m_visibleObjects = m_visibleObjects[view];
        }
        // 影の段ごとの箱（近い面は見ない。ShadowPass は深度をクリップしない（PSO の ShadowDepth）ので、光の側で近い面の手前にある物も、段の中へ影を落とす。
        // 遠い面の奥の物と、段の枠の外の物は、深度が 1 か枠の外で影の絵に残らないので外してよい）
        const ShadowCascades& cascades = viewFrame.m_shadowCascades;
        for (std::uint32_t cascade = 0; cascade < cascades.m_count; ++cascade) {
            if (const std::optional<Frustum> frustum = Frustum::TryFromViewProjection(cascades.m_viewProjections[cascade])) {
                (void)CullObjects(m_objectSpheres, *frustum, true, m_shadowCasterObjects[view][cascade]);
                viewFrame.m_shadowCasterObjects[cascade] = m_shadowCasterObjects[view][cascade];
            }
        }
        // 点の光の影の枠ごとの視錐台（近い面は見ない。段と同じく、影の絵の深度をクリップしないので、光の近い面より手前の物も影を落とす。9e5b）
        const PunctualShadows& punctualShadows = viewFrame.m_punctualShadows;
        for (std::uint32_t tile = 0; tile < punctualShadows.m_count; ++tile) {
            if (const std::optional<Frustum> frustum = Frustum::TryFromViewProjection(punctualShadows.m_viewProjections[tile])) {
                (void)CullObjects(m_objectSpheres, *frustum, true, m_punctualShadowCasterObjects[view][tile]);
                viewFrame.m_punctualShadowCasterObjects[tile] = m_punctualShadowCasterObjects[view][tile];
            }
        }
        // 影の段のどれかに入る数（数えるだけ。印の無い段には全部が入る）
        if (cascades.m_count > 0) {
            for (std::uint32_t object = 0; object < stats.m_objectCount; ++object) {
                bool isCaster = false;
                for (std::uint32_t cascade = 0; cascade < cascades.m_count && !isCaster; ++cascade) {
                    isCaster = IsObjectVisible(viewFrame.m_shadowCasterObjects[cascade], object);
                }
                stats.m_shadowCasterCount += isCaster ? 1u : 0u;
            }
        }
        return stats;
    }

#if ENGINE_DEBUG_TOOLS
    void RenderSystem::RecordEditorView(const GraphicsDevice::CommandListHandle& handle, RenderFrame& frame, const RenderViewFrame& viewFrame, std::uint64_t ringBytes) {
        // 区画の残りが、編集用の視点が残りを数えずに切り出す量の見積もり（メインの視点も描いたフレームは、影の束と場面の束で使った量。Draw が測る）に足りなければ、
        // このフレームは編集用の視点を描かない（Warn を 1 回。編集用の的は、前の束で消した色のまま）。メインの視点のパスが区画の終わりを残すので、ふつうは起きない
        // （場面が、2 つの視点の分を区画に入れられないほど大きいときの守り。描くと、定数が溢れて UploadRing が毎フレーム Error を出す。FW12-GPU-004）
        UploadRing& ring = m_device->GetUploadRing();
        if (ring.GetRemainingBytes() < ringBytes) {
            if (!m_hasWarnedEditorViewRingFull) {
                ENGINE_LOG_WARN(std::format("The Scene view is not drawn in the frames whose UploadRing segment has no room for it ({} bytes left, about {} bytes needed, {} bytes per frame).",
                    ring.GetRemainingBytes(), ringBytes, ring.GetBytesPerFrame()));
                m_hasWarnedEditorViewRingFull = true;
            }
            return;
        }
        BatchState& state = m_batches[kMainSlot];
        // 編集用の視点の全体を、1 つの区切りで測る（中のパスには GPU のマーカーだけを付ける。メインの視点の同じ名前の区切りに、時間を足さないため）
        const FrameSectionScope section(*m_device, handle.m_list, state.m_cpuSamples, L"EditorView");
        // 透明の物と粒の要求を、編集用のカメラから遠い順に並べ直す（メインの視点のパスは、もう記録し終えている。不透明の列の順は変わらない）
        frame.m_queue.Sort(viewFrame.m_view->m_position);
        // 束の頭と同じ結び付けを、編集用の視点の物で置く（b0 は編集用の FrameCB、b8 は編集用の LightCB、出力は編集用の的。テクスチャの番号は同じ）。視点ごとに RenderContext を
        // 作るので、パスは視点を知らずに描く（GetView、m_viewFrame、出力の大きさと的が、編集用の物になる）。これを置かないと、文も出ずに、メインの視点の向きで描かれる
        RenderContext context{ *m_device, handle.m_list, handle.m_list4, handle.m_list6, frame, viewFrame, state.m_stateTracker };
        BindFrameBindings(context, nullptr);
        // 編集用の視点にも描くパスを、足した順（影 → 場面 → 後）に描く。影の絵（1 枚）は、ShadowPass がこの視点の段で描き直す
        for (const std::unique_ptr<IRenderPass>& pass : m_passes) {
            if (!pass->IsDrawnInEditorView() || (viewFrame.m_isPathTraced && pass->IsReplacedByPathTrace())) {
                continue; // 編集用の視点に描かないパスと、パストレースの視点（PT0）で飛ばすパス
            }
            const GpuMarkerScope marker(*m_device, handle.m_list, pass->GetMarkerName());
            pass->Draw(context);
            ENGINE_ASSERT(!state.m_stateTracker.HasPendingBarriers(), "A render pass left resource barriers pending (flush them inside the pass).");
        }
    }
#endif

    void RenderSystem::BindFrameBindings(RenderContext& context, RenderTarget* initialTarget) {
        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        // ルートシグネチャはリストごとに置く（ルートの引数と描く先はリストをまたいで残らない）。置き直すと、ルートの引数は全部置き直しになるので、b0・b8 と番号も置く
        commandList->SetGraphicsRootSignature(m_rootSignature.Get());
        // FrameCB と LightCB は、このフレームの Draw の頭でリングに書いた区画（書けなかったフレームは束を記録しないので、ここには来ない）。どちらも、context の視点の物
        // （8c-2 と 9e5a。編集用の視点を記録するときは、編集用の FrameCB と LightCB。メインの視点の LightCB を置くと、編集用のカメラに届く光が欠ける）
        m_frameConstants[static_cast<std::size_t>(context.m_viewFrame.m_id)].Bind(commandList, kRootParameterFrameCB);
        m_lightConstants[static_cast<std::size_t>(context.m_viewFrame.m_id)].Bind(commandList, kRootParameterLightCB);
        // 計算を流すパス（9e4）のために、標準の計算のルートシグネチャと、この視点の FrameCB の番地を渡す（置くのは RenderContext::BindComputePipeline）
        context.m_computeRootSignature = m_computeRootSignature.Get();
        context.m_frameConstantsGpuAddress = m_frameConstants[static_cast<std::size_t>(context.m_viewFrame.m_id)].GetGpuAddress();
        // 出力の大きさ（8c-1。パスが画面の大きさとして読む。書くのは主が Initialize と ResizeOutput と Finalize（どれもフレームの外）でだけなので、ワーカーの束が読んでもよい）
        context.m_outputWidth = m_outputWidth;
        context.m_outputHeight = m_outputHeight;
        // テクスチャの番号は全部白にし、影の絵（ShadowPass があれば。段 0 個のフレームは Lit と Toon が読まない）と、レイの影か AO のフレームは TLAS と幾何の表の番号を置く
        BindWhiteTextureIndices(commandList);
        context.m_shadowMapSrvIndex = m_shadowMapSrvIndex;
        if (context.m_shadowMapSrvIndex) {
            commandList->SetGraphicsRoot32BitConstant(kRootParameterTextureIndices, *context.m_shadowMapSrvIndex, kShadowMapSlot);
        }
        // 物の表の場所（描く部品が、描く要求ごとに番号と一緒に b1 に置く。DOD-1 の ③）
        context.m_objectTable = m_frameObjectTable;
        if (m_frameRaytracingViews) {
            context.m_sceneAccelerationStructureSrvIndex = m_frameRaytracingViews->m_accelerationStructureIndex;
            context.m_raytracingGeometryTableSrvIndex = m_frameRaytracingViews->m_geometryTableIndex;
            commandList->SetGraphicsRoot32BitConstant(kRootParameterTextureIndices, *context.m_sceneAccelerationStructureSrvIndex, kSceneAccelerationStructureSlot);
            commandList->SetGraphicsRoot32BitConstant(kRootParameterTextureIndices, *context.m_raytracingGeometryTableSrvIndex, kRaytracingGeometryTableSlot);
        }
        // 空から作る環境の光（9e1c。使うフレームだけ。使わないフレームは白のままで、シェーダーは強さ 0 を見て読まない）
        if (m_isFrameEnvironmentLightingActive) {
            commandList->SetGraphicsRoot32BitConstant(kRootParameterTextureIndices, m_environmentLighting.GetMap().GetCubeSrvIndex(), kEnvironmentMapTextureSlot);
            commandList->SetGraphicsRoot32BitConstant(kRootParameterTextureIndices, m_environmentLighting.GetMap().GetHarmonicsSrvIndex(), kEnvironmentHarmonicsTextureSlot);
        }
#if ENGINE_DEBUG_TOOLS
        // 出力の的（Debug の最後の的。8c-1。作り直しに失敗して無ければ nullptr で、出力は裏のバッファ）。編集用の視点（8c-2）は、出力の大きさと的が編集用の物
        // （編集用の視点は、編集用の的があるフレームだけ記録する）
        context.m_outputTarget = m_finalTarget.IsCreated() ? &m_finalTarget : nullptr;
        if (context.m_viewFrame.m_id == RenderViewId::Editor) {
            context.m_outputWidth = m_editorOutputWidth;
            context.m_outputHeight = m_editorOutputHeight;
            context.m_outputTarget = &m_editorTarget;
        }
        // ImGui の窓に出す的の列（最後に描くパスが、読む状態にする。8c-2）
        context.m_displayTargets = std::span<RenderTarget* const>(m_displayTargets.data(), m_displayTargetCount);
#endif
        // 描く先と Viewport と Scissor（前の束の終わりの描く先か、出力）。裏のバッファは BeginFrame が、最後の的は前の束の終わりで、描く状態にしてあるので、束の頭の
        // BindBackBuffer は遷移をためない（状態を読むだけ。並べて記録する束の間で、出力の状態を書くことは無い）
        if (initialTarget != nullptr) {
            context.BindTarget(*initialTarget);
        }
        else {
            context.BindBackBuffer();
        }
    }

    void RenderSystem::PrepareMorphOffsets(const RenderQueue& queue) {
        UploadRing& ring = m_device->GetUploadRing();
        for (const std::span<const RenderItem> items : { queue.GetOpaqueItems(), queue.GetTransparentItems() }) {
            for (const RenderItem& item : items) {
                if (item.m_morphOffsets != nullptr && !item.m_morphOffsets->PrepareGpu(ring)) {
                    return; // リングが溢れた（Error は UploadRing が出す）。写せなかった物は 0 の差分で描かれる
                }
            }
        }
    }

    std::optional<ImageData> RenderSystem::TryTakeCapturedImage() {
        std::optional<ImageData> image = std::move(m_capturedImage);
        m_capturedImage.reset();
        return image;
    }

    void RenderSystem::AddCompletedGpuTimings() {
        for (const GpuTimingResult& result : m_device->GetCompletedGpuTimings()) {
            if (result.m_name != nullptr) {
                m_frameTimings.AddGpu(result.m_name, result.m_milliseconds);
            }
        }
    }

    void RenderSystem::EndFrameAndRecordTimings(std::chrono::steady_clock::time_point drawStart, std::span<const std::uint32_t> slotOrder) {
        {
            const CpuTimingScope endFrameTiming(m_frameTimings, GraphicsDevice::kEndFrameTimingName);
            m_device->EndFrame(slotOrder);
        }
        m_frameTimings.AddCpu(GraphicsDevice::kFrameTimingName, ToMilliseconds(drawStart));
        m_frameTimings.EndFrame();
    }

#if ENGINE_DEBUG_TOOLS
    void RenderSystem::RegisterEnvironmentDebugTargets() {
        static_assert(kDebugTargetCubeFaceCount == EnvironmentMap::kFaceCount, "the debug view's cube faces must follow EnvironmentMap's faces.");
        // キューブマップ: 6 面を並べた TEXTURE2DARRAY の SRV（TEXTURECUBE の SRV は配列の 1 枚として読めないので渡さない）。一度も作っていない間（作った直後の
        // UNORDERED_ACCESS で、中身が無い）は読まない。作った後は前の束の Build が PIXEL_SHADER_RESOURCE で終えているので、写すパスの遷移は何も積まない
        // （後の束で環境の資源の状態を変えない。FW12-GPU-010）。off にしても資源は残るので、最後に作った中身が出る
        DebugTargetEntry cube{ "EnvironmentCube", DebugTargetViewMode::LinearColor, [this] {
                                  EnvironmentMap& map = m_environmentLighting.GetMap();
                                  return m_environmentLighting.IsBuilt() ? DebugTargetSource{ &map.GetCube(), map.GetCubeArraySrvIndex(), EnvironmentMap::kCubeSize, EnvironmentMap::kCubeSize } : DebugTargetSource{};
                              } };
        cube.m_shape = DebugTargetShape::CubeFaces;
        cube.m_mipCount = EnvironmentMap::kMipCount;
        RegisterDebugTarget(std::move(cube));
        // 球面調和の 9 係数: 記述なしで作った TEXTURE2D の SRV（9 × 1。EnvironmentMap::CreateViews）。表示の露出に l = 0 の基底の値を掛ける
        DebugTargetEntry harmonics{ "EnvironmentHarmonics", DebugTargetViewMode::LinearColor, [this] {
                                       EnvironmentMap& map = m_environmentLighting.GetMap();
                                       return m_environmentLighting.IsBuilt() ? DebugTargetSource{ &map.GetHarmonics(), map.GetHarmonicsSrvIndex(), EnvironmentMap::kHarmonicsCount, 1u } : DebugTargetSource{};
                                   } };
        harmonics.m_exposureScale = kEnvironmentHarmonicsDisplayScale;
        RegisterDebugTarget(std::move(harmonics));
    }

    void RenderSystem::RememberBuiltShaderInterfaces() {
        m_builtShaderInterfaces.clear();
        m_isShaderReloadAvailable = false;
        for (const StandardShaderFile& file : ListStandardShaderFiles()) {
            const std::filesystem::path path = m_shaderDirectory / (file.m_stem + ".cso");
            const std::optional<std::string> code = TryReadFile(path);
            std::optional<ShaderInterface> shape = code ? TryReflectShaderInterface(std::as_bytes(std::span(*code))) : std::nullopt;
            if (!shape) {
                ENGINE_LOG_ERROR(std::format("The standard shaders cannot be reloaded because a built shader cannot be read or reflected ({}).", PathToUtf8(path)));
                m_builtShaderInterfaces.clear();
                return;
            }
            m_builtShaderInterfaces.emplace(file.m_stem, std::move(*shape));
        }
        m_isShaderReloadAvailable = true;
    }

    ShaderReloadResult RenderSystem::ReloadShaders(const std::filesystem::path& engineSourceDirectory, AssetManager& assetManager) {
        // 裏の事前生成（12）が Shader のバイトコードを読んでいる間に中身を差し替えないよう、先に止めて待つ（読み直しの後、新しい版で作り直す）
        StopPipelinePrewarm();
        ENGINE_ASSERT(m_device != nullptr, "RenderSystem is not initialized.");
        const auto startTime = std::chrono::steady_clock::now();
        ShaderReloadResult result;
        std::vector<ShaderCompileMessage> messages;
        std::size_t invalidatedCount = 0;
        std::size_t gameShaderCount = 0;
        // 1 本でも失敗したら、Engine の標準の物も Game の物も入れ替えずに false を返す（全部か無しか）
        const bool isReplaced = [&]() -> bool {
            if (!m_isShaderReloadAvailable) {
                messages.push_back({ true, "The shaders cannot be reloaded because the built standard shaders could not be reflected at startup." });
                return false;
            }
            std::error_code error;
            if (!std::filesystem::exists(engineSourceDirectory / "Common.hlsli", error)) {
                messages.push_back({ true, std::format("The shaders are not reloaded because the engine shader source folder is not found ({}).", PathToUtf8(engineSourceDirectory)) });
                return false;
            }
            // Game のシェーダーの材料（AssetManager が持つ物のうち、起動時の .cso の形を読めた物。元の .hlsl はリポジトリの Assets/Shaders。8h）
            const std::vector<GameShaderReloadEntry> gameEntries = assetManager.CollectShaderReloadEntries();
            // Game の計算シェーダー（LoadComputeShader。9e4）の材料。Engine のパスの計算シェーダー（LoadEngineComputeShader）は m_engineComputeShaders
            const std::vector<ComputeShaderReloadEntry> computeEntries = assetManager.CollectComputeShaderReloadEntries();
            const std::filesystem::path gameSourceDirectory = assetManager.GetAssetReloadRoot() / "Shaders";
            // Game の元の .hlsl はビルドが実行ファイルの隣に写さないので、読み直しのフォルダ（リポジトリの Assets）が決まっていなければ読めない
            // （空のときの戻り先の実行ファイルの隣の Assets/Shaders には .cso しか無く、理由の分からない読み込みの誤りになる）
            const bool hasGameSource = std::ranges::any_of(gameEntries, [](const GameShaderReloadEntry& entry) {
                return std::ranges::any_of(entry.m_sourceFiles, [](const GameShaderSourceFile& file) { return !file.m_isEngine; });
            }) || std::ranges::any_of(computeEntries, [](const ComputeShaderReloadEntry& entry) { return !entry.m_sourceFile.m_isEngine; });
            if (hasGameSource && !assetManager.HasAssetReloadRoot()) {
                messages.push_back({ true, "The shaders are not reloaded because ApplicationSettings::m_projectAssetSourceDirectory is empty; the game shader sources (Assets/Shaders) are not copied next to the executable." });
                return false;
            }
            if (hasGameSource && !std::filesystem::is_directory(gameSourceDirectory, error)) {
                messages.push_back({ true, std::format("The shaders are not reloaded because the game shader source folder is not found ({}).", PathToUtf8(gameSourceDirectory)) });
                return false;
            }
            gameShaderCount = gameEntries.size();
            // 元の .hlsl の絶対パス（表の物は Engine の元のフォルダ。Game の項目の物は、Engine の物なら同じフォルダ、Game の物なら Assets/Shaders）
            const auto standardSourcePathOf = [&](const std::string& stem) { return (engineSourceDirectory / (stem + ".hlsl")).lexically_normal(); };
            const auto gameSourcePathOf = [&](const GameShaderSourceFile& file) { return ((file.m_isEngine ? engineSourceDirectory : gameSourceDirectory) / file.m_relativePath).lexically_normal(); };

            // 1. .hlsl を元のパスごとに 1 回ずつコンパイルする（表の行と Game の項目の両方。同じ LitVS.hlsl を両方が使っても 1 回。誤りがあっても全部コンパイルしてから止め、
            //    誤りを 1 回で全部見せる）。Game のフォルダの物は、Engine の .hlsli を include できるように -I に Engine の元のフォルダを渡す（ビルドの規則と同じ並び）
            struct CompiledFile {
                std::filesystem::path m_sourcePath; ///< 元の .hlsl（誤りの文に出す）
                ShaderStage m_stage;
                std::vector<std::byte> m_bytecode;
                ShaderInterface m_shape;
            };
            // 鍵は元のパスの英字を小文字にした物（desc に書いた綴りと表の綴りが違っても、同じ .hlsl は 1 回）。失敗した .hlsl も std::nullopt で覚え、
            // 同じ .hlsl を指すほかの項目のたびにコンパイルし直さない（本数と誤りの行を、ファイルごとに 1 回にする）
            const auto keyOf = [](const std::filesystem::path& path) {
                std::wstring key = path.native();
                for (wchar_t& character : key) {
                    character = character >= L'A' && character <= L'Z' ? static_cast<wchar_t>(character - L'A' + L'a') : character;
                }
                return key;
            };
            std::map<std::wstring, std::optional<CompiledFile>> compiled;
            const auto compiledOf = [&](const std::filesystem::path& sourcePath) -> CompiledFile& { return *compiled.at(keyOf(sourcePath)); };
            bool hasError = false;
            const std::array<std::filesystem::path, 1> gameIncludeDirectories = { engineSourceDirectory };
            const auto compileOnce = [&](const std::filesystem::path& sourcePath, ShaderStage stage, std::span<const std::filesystem::path> includeDirectories) {
                std::wstring key = keyOf(sourcePath);
                if (compiled.contains(key)) {
                    return;
                }
                ShaderCompileOutput output = CompileShaderFile(sourcePath, stage, includeDirectories);
                ++result.m_compiledFileCount;
                messages.insert(messages.end(), output.m_messages.begin(), output.m_messages.end());
                if (!output.IsSucceeded()) {
                    hasError = true;
                    compiled.emplace(std::move(key), std::nullopt);
                    return;
                }
                compiled.emplace(std::move(key), CompiledFile{ sourcePath, stage, std::move(output.m_bytecode), {} });
            };
            const std::vector<StandardShaderFile> files = ListStandardShaderFiles();
            for (const StandardShaderFile& file : files) {
                compileOnce(standardSourcePathOf(file.m_stem), file.m_stage, {});
            }
            for (const GameShaderReloadEntry& entry : gameEntries) {
                for (const GameShaderSourceFile& file : entry.m_sourceFiles) {
                    compileOnce(gameSourcePathOf(file), file.m_stage, file.m_isEngine ? std::span<const std::filesystem::path>() : std::span<const std::filesystem::path>(gameIncludeDirectories));
                }
            }
            // 計算シェーダー（9e4）: Game の物は Game の項目と同じ include の並び、Engine のパスの物は表の物と同じ
            for (const ComputeShaderReloadEntry& entry : computeEntries) {
                compileOnce(gameSourcePathOf(entry.m_sourceFile), ShaderStage::Compute,
                    entry.m_sourceFile.m_isEngine ? std::span<const std::filesystem::path>() : std::span<const std::filesystem::path>(gameIncludeDirectories));
            }
            for (const EngineComputeShaderEntry& entry : m_engineComputeShaders) {
                if (entry.m_builtInterface) {
                    compileOnce(standardSourcePathOf(entry.m_stem), ShaderStage::Compute, {});
                }
            }
            if (hasError) {
                return false;
            }

            // 2. 起動したときの .cso の形に収まるか（C++ の側と食い違わないか。表の物は Initialize で読んだ形、Game の物は LoadShader が読んだ形と比べる）
            for (auto& [key, file] : compiled) {
                // 1 で失敗した物は、ここには来ない（1 の後で止めている）
                std::optional<ShaderInterface> shape = TryReflectShaderInterface(file->m_bytecode);
                if (!shape) {
                    messages.push_back({ true, std::format("{}: the reloaded shader cannot be reflected.", PathToUtf8(file->m_sourcePath.filename())) });
                    hasError = true;
                    continue;
                }
                file->m_shape = std::move(*shape);
            }
            if (hasError) {
                return false;
            }
            for (const StandardShaderFile& file : files) {
                const std::string conflict = DescribeShaderInterfaceConflict(m_builtShaderInterfaces.at(file.m_stem), compiledOf(standardSourcePathOf(file.m_stem)).m_shape, file.m_stage);
                if (!conflict.empty()) {
                    messages.push_back({ true, std::format("{}.hlsl: {}. This change does not match the C++ side; rebuild and restart the application.", file.m_stem, conflict) });
                    hasError = true;
                }
            }
            for (const GameShaderReloadEntry& entry : gameEntries) {
                for (const GameShaderSourceFile& file : entry.m_sourceFiles) {
                    const std::string conflict = DescribeShaderInterfaceConflict(file.m_builtInterface, compiledOf(gameSourcePathOf(file)).m_shape, file.m_stage);
                    if (!conflict.empty()) {
                        messages.push_back({ true, std::format("{}: {}. This change does not match the built .cso of {}; rebuild and restart the application.", PathToUtf8(file.m_relativePath), conflict, entry.m_name) });
                        hasError = true;
                    }
                }
            }
            // 計算シェーダー（9e4）も、起動したときの .cso の形（cbuffer、資源、[numthreads]）に収まるか
            for (const ComputeShaderReloadEntry& entry : computeEntries) {
                const std::string conflict = DescribeShaderInterfaceConflict(entry.m_sourceFile.m_builtInterface, compiledOf(gameSourcePathOf(entry.m_sourceFile)).m_shape, ShaderStage::Compute);
                if (!conflict.empty()) {
                    messages.push_back({ true, std::format("{}: {}. This change does not match the built .cso of {}; rebuild and restart the application.", PathToUtf8(entry.m_sourceFile.m_relativePath), conflict, entry.m_name) });
                    hasError = true;
                }
            }
            for (const EngineComputeShaderEntry& entry : m_engineComputeShaders) {
                if (!entry.m_builtInterface) {
                    continue;
                }
                const std::string conflict = DescribeShaderInterfaceConflict(*entry.m_builtInterface, compiledOf(standardSourcePathOf(entry.m_stem)).m_shape, ShaderStage::Compute);
                if (!conflict.empty()) {
                    messages.push_back({ true, std::format("{}.hlsl: {}. This change does not match the C++ side; rebuild and restart the application.", entry.m_stem, conflict) });
                    hasError = true;
                }
            }
            if (hasError) {
                return false;
            }

            // 3. 表の行ごとに、VS（とスキンの版。メッシュシェーダーの版とそのスキンの版も）の出力が PS（とレイの影の版）の入力を満たすか。Game の項目も同じ
            //    （VS とスキンの版の VS × PS とレイの影の版の PS）
            for (const StandardShaderEntry& entry : kStandardShaders) {
                for (const char* pixelShaderName : { entry.m_pixelShader, entry.m_rayTracedShadowPixelShader }) {
                    if (pixelShaderName == nullptr) {
                        continue;
                    }
                    const std::string pixelShader = ToShaderFileStem(pixelShaderName);
                    for (const char* vertexShaderName : { entry.m_vertexShader, entry.m_skinnedVertexShader, entry.m_meshShader, entry.m_skinnedMeshShader }) {
                        if (vertexShaderName == nullptr) {
                            continue;
                        }
                        const std::string vertexShader = ToShaderFileStem(vertexShaderName);
                        const std::string conflict = DescribeShaderLinkageConflict(compiledOf(standardSourcePathOf(vertexShader)).m_shape, compiledOf(standardSourcePathOf(pixelShader)).m_shape);
                        if (!conflict.empty()) {
                            messages.push_back({ true, std::format("{}.hlsl -> {}.hlsl: {}.", vertexShader, pixelShader, conflict) });
                            hasError = true;
                        }
                    }
                }
            }
            for (const GameShaderReloadEntry& entry : gameEntries) {
                for (const GameShaderSourceFile& pixelFile : entry.m_sourceFiles) {
                    if (pixelFile.m_stage != ShaderStage::Pixel) {
                        continue;
                    }
                    for (const GameShaderSourceFile& vertexFile : entry.m_sourceFiles) {
                        if (vertexFile.m_stage != ShaderStage::Vertex) {
                            continue;
                        }
                        const std::string conflict = DescribeShaderLinkageConflict(compiledOf(gameSourcePathOf(vertexFile)).m_shape, compiledOf(gameSourcePathOf(pixelFile)).m_shape);
                        if (!conflict.empty()) {
                            messages.push_back({ true, std::format("{} -> {}: {}.", PathToUtf8(vertexFile.m_relativePath), PathToUtf8(pixelFile.m_relativePath), conflict) });
                            hasError = true;
                        }
                    }
                }
            }
            if (hasError) {
                return false;
            }

            // 4. 全部の行と項目を一時の Shader に作る（D3D12 の Shader はバイトコードを持つだけなので、デバイスは要らない。空のバイトコードだけを断る）。
            //    スキンの版とレイの影の版とメッシュシェーダーの版のある行は、版も作れたときだけ作れたとする
            const auto standardBytecodeOf = [&](const char* fileName) -> const std::vector<std::byte>& { return compiledOf(standardSourcePathOf(ToShaderFileStem(fileName))).m_bytecode; };
            const auto loadStandard = [&](Shader& shader, const StandardShaderEntry& entry, const std::wstring& name) {
                return shader.LoadFromBytecode(standardBytecodeOf(entry.m_vertexShader), standardBytecodeOf(entry.m_pixelShader), entry.m_inputLayout, name) &&
                    (entry.m_skinnedVertexShader == nullptr || shader.LoadSkinnedVariantFromBytecode(standardBytecodeOf(entry.m_skinnedVertexShader), entry.m_skinnedInputLayout)) &&
                    (entry.m_rayTracedShadowPixelShader == nullptr || shader.LoadRayTracedShadowVariantFromBytecode(standardBytecodeOf(entry.m_rayTracedShadowPixelShader))) &&
                    (entry.m_meshShader == nullptr || shader.LoadMeshShaderVariantFromBytecode(standardBytecodeOf(entry.m_meshShader))) &&
                    (entry.m_skinnedMeshShader == nullptr || shader.LoadSkinnedMeshShaderVariantFromBytecode(standardBytecodeOf(entry.m_skinnedMeshShader))) &&
                    (entry.m_amplificationShader == nullptr || shader.LoadAmplificationShaderVariantFromBytecode(standardBytecodeOf(entry.m_amplificationShader)));
            };
            const auto findGameFile = [](const GameShaderReloadEntry& entry, GameShaderRole role) -> const GameShaderSourceFile* {
                for (const GameShaderSourceFile& file : entry.m_sourceFiles) {
                    if (file.m_role == role) {
                        return &file;
                    }
                }
                return nullptr;
            };
            const auto loadGame = [&](Shader& shader, const GameShaderReloadEntry& entry) {
                const GameShaderSourceFile* vertex = findGameFile(entry, GameShaderRole::Vertex);
                const GameShaderSourceFile* pixel = findGameFile(entry, GameShaderRole::Pixel);
                const GameShaderSourceFile* skinned = findGameFile(entry, GameShaderRole::SkinnedVertex);
                const GameShaderSourceFile* rayTracedShadow = findGameFile(entry, GameShaderRole::RayTracedShadowPixel);
                return vertex != nullptr && pixel != nullptr &&
                    shader.LoadFromBytecode(compiledOf(gameSourcePathOf(*vertex)).m_bytecode, compiledOf(gameSourcePathOf(*pixel)).m_bytecode, GetStandardInputLayout(entry.m_vertexLayout), entry.m_shader->GetWideName()) &&
                    (skinned == nullptr || shader.LoadSkinnedVariantFromBytecode(compiledOf(gameSourcePathOf(*skinned)).m_bytecode, GetStandardSkinnedInputLayout(entry.m_vertexLayout))) &&
                    (rayTracedShadow == nullptr || shader.LoadRayTracedShadowVariantFromBytecode(compiledOf(gameSourcePathOf(*rayTracedShadow)).m_bytecode));
            };
            std::array<Shader, kStandardShaders.size()> replacements;
            for (std::size_t row = 0; row < kStandardShaders.size(); ++row) {
                if (!loadStandard(replacements[row], kStandardShaders[row], m_standardShaders[row]->GetWideName())) {
                    messages.push_back({ true, std::format("failed: cannot create the reloaded standard shader ({}).", kStandardShaders[row].m_name) });
                    return false;
                }
            }
            for (const GameShaderReloadEntry& entry : gameEntries) {
                Shader replacement;
                if (!loadGame(replacement, entry)) {
                    messages.push_back({ true, std::format("failed: cannot create the reloaded game shader ({}).", entry.m_name) });
                    return false;
                }
            }
            // 計算シェーダー（9e4）も一時の物に作る（空のバイトコードだけを断る）
            for (const ComputeShaderReloadEntry& entry : computeEntries) {
                ComputeShader replacement;
                if (!replacement.LoadFromBytecode(compiledOf(gameSourcePathOf(entry.m_sourceFile)).m_bytecode, entry.m_shader->GetWideName())) {
                    messages.push_back({ true, std::format("failed: cannot create the reloaded compute shader ({}).", entry.m_name) });
                    return false;
                }
            }
            for (const EngineComputeShaderEntry& entry : m_engineComputeShaders) {
                ComputeShader replacement;
                if (entry.m_builtInterface && !replacement.LoadFromBytecode(compiledOf(standardSourcePathOf(entry.m_stem)).m_bytecode, entry.m_shader->GetWideName())) {
                    messages.push_back({ true, std::format("failed: cannot create the reloaded engine compute shader ({}).", entry.m_stem) });
                    return false;
                }
            }

            // 5. 全部を作れたときだけ、行と項目ごとに同じバイトコードで中身を差し替える（版が 1 進む。同じ Shader を共有する Material と描く部品には、次の鍵から届く。
            //    FW11 の Swap は使わない（版まで入れ替わると、起動時の版の古い PSO の鍵と重なる）。4 で同じバイトコードを読めているので、ここでは失敗しない）。
            //    差し替えた Shader の PSO は表から外して遅延解放の列へ（PSO はバイトコードを焼いた不変の物なので、作り直す。古い PSO は GPU がまだ使っているかもしれない）
            for (std::size_t row = 0; row < kStandardShaders.size(); ++row) {
                Shader& shader = *m_standardShaders[row];
                [[maybe_unused]] const bool isLoaded = loadStandard(shader, kStandardShaders[row], shader.GetWideName());
                ENGINE_ASSERT(isLoaded, "the bytecode that was loaded into the temporary shader must be loadable.");
                invalidatedCount += m_pipelineStates.Invalidate(shader, *m_device);
            }
            for (const GameShaderReloadEntry& entry : gameEntries) {
                [[maybe_unused]] const bool isLoaded = loadGame(*entry.m_shader, entry);
                ENGINE_ASSERT(isLoaded, "the bytecode that was loaded into the temporary shader must be loadable.");
                invalidatedCount += m_pipelineStates.Invalidate(*entry.m_shader, *m_device);
            }
            // 計算シェーダー（9e4）も差し替えて版を進め、古い計算の PSO を遅延解放の列へ（次の FindOrCreateCompute が新しい版で作る）
            for (const ComputeShaderReloadEntry& entry : computeEntries) {
                [[maybe_unused]] const bool isLoaded = entry.m_shader->LoadFromBytecode(compiledOf(gameSourcePathOf(entry.m_sourceFile)).m_bytecode, entry.m_shader->GetWideName());
                ENGINE_ASSERT(isLoaded, "the bytecode that was loaded into the temporary compute shader must be loadable.");
                invalidatedCount += m_pipelineStates.Invalidate(*entry.m_shader, *m_device);
            }
            for (const EngineComputeShaderEntry& entry : m_engineComputeShaders) {
                if (!entry.m_builtInterface) {
                    continue;
                }
                [[maybe_unused]] const bool isLoaded = entry.m_shader->LoadFromBytecode(compiledOf(standardSourcePathOf(entry.m_stem)).m_bytecode, entry.m_shader->GetWideName());
                ENGINE_ASSERT(isLoaded, "the bytecode that was loaded into the temporary compute shader must be loadable.");
                invalidatedCount += m_pipelineStates.Invalidate(*entry.m_shader, *m_device);
            }
            // 起動時の表（kStartupPipelineStates の行を、kStartupTargetFormats の描く先の形式ごとに）を新しい版で作り直す（最初の Draw の遅れを避ける。ほかの鍵は次の Draw で作る）。
            // 作れなかったとき（Error は PipelineStateCache が出す）は、Shader は差し替えたまま（結果は「入れ替えた」）にし、窓にも出るように警告の行を足す。
            // 作れなかった鍵は表が nullptr として覚えるので、次の Draw は作り直さず、その鍵で描く物を飛ばす（次に入れ替えまで進んだ読み直しの Invalidate まで）
            if (!CreateStartupPipelineStates()) {
                messages.push_back({ false, "The startup pipeline states could not be recreated after the reload (see the error above). The shaders are replaced, but a pipeline state that cannot be created is remembered as null, and the items that use it are not drawn until the next successful reload." });
            }
            return true;
        }();

        // 誤りと警告の行は、文字まで同じ行を 1 回だけ出し、1 つと数える（全部の .hlsl が Common.hlsli を include するので、その誤りが本数だけ並ばないように）
        std::set<std::string> seen;
        std::vector<std::string> shownErrors;
        std::vector<std::string> shownWarnings;
        for (const ShaderCompileMessage& message : messages) {
            if (!seen.insert(message.m_text).second) {
                continue;
            }
            if (message.m_isError) {
                ENGINE_LOG_ERROR(message.m_text);
                ++result.m_errorCount;
                if (shownErrors.size() < kMaxShownShaderMessages) {
                    shownErrors.push_back(message.m_text);
                }
            }
            else {
                ENGINE_LOG_WARN(message.m_text);
                ++result.m_warningCount;
                if (shownWarnings.size() < kMaxShownShaderMessages) {
                    shownWarnings.push_back(message.m_text);
                }
            }
        }
        result.m_isReplaced = isReplaced;
        result.m_shownMessages = isReplaced ? std::move(shownWarnings) : std::move(shownErrors);
        result.m_seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - startTime).count();
        if (isReplaced) {
            ENGINE_LOG_INFO(std::format("Reloaded the shaders ({} files, {} game shaders, {} pipeline states invalidated, {:.2f} s).", result.m_compiledFileCount, gameShaderCount, invalidatedCount, result.m_seconds));
        }
        else {
            ENGINE_LOG_ERROR(std::format("The shaders are not reloaded; the previous shaders are kept (errors: {}).", result.m_errorCount));
        }
        // 頻出の PSO を、今の版で裏で作り直す（12）
        StartPipelinePrewarm();
        return result;
    }
#endif

    void RenderSystem::ResizeOutput(int width, int height) {
        ENGINE_ASSERT(width > 0 && height > 0, "RenderSystem::ResizeOutput is called with a size of 0 or less.");
        if (width <= 0 || height <= 0) {
            return; // RenderTarget は 0 を受けると壊れる（Application は 0 × 0 の間は呼ばない）
        }
        m_outputWidth = width;
        m_outputHeight = height;
#if ENGINE_DEBUG_TOOLS
        if (m_isFinalTargetEnabled) {
            // 前の作り直しに失敗した的は、形式を忘れているので Create で作る（RenderTarget::Resize の決まり。SceneTargetPass と同じ形）。失敗したら、作り直せるまで
            // Game の窓は絵を出さず、メインの視点を描かない（撮る頼みのあるフレームだけ、出力の裏のバッファに描く。8c-2。Error は RenderTarget が出す）
            const bool isReady = m_finalTarget.IsCreated() ? m_finalTarget.Resize(*m_device, static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height))
                                                           : m_finalTarget.Create(*m_device, MakeFinalTargetDesc(width, height, m_finalTargetClearColor), kFinalTargetName);
            if (!isReady) {
                ENGINE_LOG_WARN(std::format("The final target cannot be resized to {} x {}; the Game view is not drawn until the size changes (screenshots are drawn to the back buffer).", width, height));
            }
        }
#endif
        for (const std::unique_ptr<IRenderPass>& pass : m_passes) {
            pass->OnResize(RenderViewId::Main, width, height);
        }
    }

#if ENGINE_DEBUG_TOOLS
    void RenderSystem::SetPathTracedView(std::optional<RenderViewId> view) {
        ENGINE_ASSERT(!view || *view < RenderViewId::Count, "RenderSystem::SetPathTracedView is given a view out of range.");
        m_pathTracedView = view && *view < RenderViewId::Count && IsPathTraceAvailable() ? view : std::nullopt;
    }

    bool RenderSystem::IsPathTraceAvailable() const { return m_pathTracePass != nullptr && m_pathTracePass->IsAvailable(); }

    std::optional<HdrImageData> RenderSystem::TryTakeCapturedPathTraceImage() {
        std::optional<HdrImageData> image = std::move(m_capturedPathTraceImage);
        m_capturedPathTraceImage.reset();
        return image;
    }
#endif

    void RenderSystem::SetMaterialDebugView(MaterialDebugView view) {
        static_assert(static_cast<std::uint32_t>(MaterialDebugView::Emissive) == 7u && static_cast<std::uint32_t>(MaterialDebugView::LightingOnly) == 8u &&
                          static_cast<std::uint32_t>(MaterialDebugView::ShadowCascades) == 11u && static_cast<std::uint32_t>(MaterialDebugView::DebugColorKey0) == 12u &&
                          static_cast<std::uint32_t>(MaterialDebugView::PunctualLightCount) == 16u && static_cast<std::uint32_t>(MaterialDebugView::Wetness) == 17u &&
                          static_cast<std::uint32_t>(MaterialDebugView::Meshlet) == 18u &&
                          static_cast<std::uint32_t>(MaterialDebugView::Count) == 19u,
            "MaterialDebugView must match MATERIAL_DEBUG_VIEW_* in MaterialDebugView.hlsli.");
        ENGINE_ASSERT(view < MaterialDebugView::Count, "invalid MaterialDebugView.");
        if (view < MaterialDebugView::Count) {
            m_materialDebugView = view;
        }
    }

    std::optional<std::uint32_t> RenderSystem::RegisterDebugColorKey(std::string_view japanese, std::string_view english) {
        for (std::size_t i = 0; i < m_debugColorKeys.size(); ++i) {
            if (m_debugColorKeys[i].m_english == english) {
                return static_cast<std::uint32_t>(i);
            }
        }
        if (m_debugColorKeys.size() >= kDebugColorKeyCount) {
            ENGINE_LOG_WARN(std::format("RenderSystem::RegisterDebugColorKey: all {} debug color key slots are used; '{}' is not registered.", kDebugColorKeyCount, english));
            return std::nullopt;
        }
        m_debugColorKeys.push_back(DebugColorKeyName{ std::string(japanese), std::string(english) });
        return static_cast<std::uint32_t>(m_debugColorKeys.size() - 1);
    }

    void RenderSystem::SetMsaaSampleCount(std::uint32_t sampleCount) {
        ENGINE_ASSERT(m_device != nullptr, "RenderSystem is not initialized.");
        if (m_device == nullptr) {
            return;
        }
        ENGINE_ASSERT(!m_device->IsFrameOpen(), "RenderSystem::SetMsaaSampleCount must be called outside a frame (the scene targets are recreated).");
        if (m_device->IsFrameOpen()) {
            return; // Release でも、フレームの中では替えない（記録の途中の束が、古い的と新しい数の PSO を混ぜる）
        }
        if (sampleCount == m_requestedMsaaSampleCount) {
            return; // 前と同じ頼み（扱えない数を毎フレーム頼まれても、下げた Warn を繰り返さない）
        }
        m_requestedMsaaSampleCount = sampleCount;
        const std::uint32_t supported = FindSupportedMsaaSampleCount(sampleCount);
        if (supported == m_msaaSampleCount) {
            return;
        }
        m_msaaSampleCount = supported;
        // 場面の的を持つパス（SceneTargetPass）が、的を新しい数で作り直す（古い的は遅延で手放す）。場面の物を描く PSO は、次に描くときに新しい数の鍵で作る
        for (const std::unique_ptr<IRenderPass>& pass : m_passes) {
            pass->OnMsaaSampleCountChanged(supported);
        }
        ENGINE_LOG_INFO(std::format("MSAA: {}x for the scene target.", supported));
        // 新しい数の頻出の PSO を裏で作る（12）
        StartPipelinePrewarm();
    }

    bool RenderSystem::IsMsaaSampleCountSupported(std::uint32_t sampleCount) const {
        for (std::size_t index = 0; index < kMsaaSampleCounts.size(); ++index) {
            if (kMsaaSampleCounts[index] == sampleCount) {
                return m_isMsaaSampleCountSupported[index];
            }
        }
        return false;
    }

    void RenderSystem::DetectMsaaSampleCounts() {
        // 場面の的の色と深度（DSV の形式）の両方で扱える数を、起動のときに 1 回だけ調べる（FW12-GPU-008 と同じ形。4x は機能の段 11 の GPU ならどれも扱え、8x は形式と GPU による）
        for (std::size_t index = 0; index < kMsaaSampleCounts.size(); ++index) {
            const std::uint32_t sampleCount = kMsaaSampleCounts[index];
            m_isMsaaSampleCountSupported[index] =
                m_device->IsMultisampleSupported(kSceneTargetColorFormat, sampleCount) && m_device->IsMultisampleSupported(kSceneTargetDepthFormat, sampleCount);
        }
    }

    std::uint32_t RenderSystem::FindSupportedMsaaSampleCount(std::uint32_t requested) const {
        std::uint32_t supported = 1;
        for (const std::uint32_t candidate : kMsaaSampleCounts) {
            if (candidate <= requested && IsMsaaSampleCountSupported(candidate)) {
                supported = candidate;
            }
        }
        if (supported != requested) {
            ENGINE_LOG_WARN(std::format("MSAA {}x is not available for the scene target (it must be 1, 2, 4 or 8, and this GPU must support it); {}x is used.", requested, supported));
        }
        return supported;
    }

#if ENGINE_DEBUG_TOOLS
    bool RenderSystem::CreateFinalTarget() {
        ENGINE_ASSERT(m_device != nullptr, "RenderSystem is not initialized.");
        if (m_finalTarget.IsCreated()) {
            return true;
        }
        // 消す色は RenderView の既定（カメラの消す色が違えば、SetFinalTargetClearColor で作り直す）。大きさは今の出力の大きさ（Initialize の裏のバッファの大きさ。
        // Game の窓の中身の大きさには、次のフレームの頭で ResizeOutput が合わせる）
        m_finalTargetClearColor = RenderView{}.m_clearColor;
        if (!m_finalTarget.Create(*m_device, MakeFinalTargetDesc(m_outputWidth, m_outputHeight, m_finalTargetClearColor), kFinalTargetName)) {
            return false;
        }
        m_isFinalTargetEnabled = true;
        return true;
    }

    void RenderSystem::SetFinalTargetClearColor(const std::array<float, 4>& clearColor) {
        m_finalTargetClearColor = clearColor;
        // 違う色で消すと #820 が出るので、色が変わったら、その色を最適な消す値にして作り直す（ビットで比べる。作り直しに失敗して的が無いときは、色だけ覚えて
        // 次の ResizeOutput で作る。毎フレーム Error を出さないように、ここでは作らない）
        const auto hasOtherClearColor = [&clearColor](const RenderTarget& target) {
            return target.IsCreated() && std::memcmp(clearColor.data(), target.GetDesc().m_clearColor.data(), sizeof(clearColor)) != 0;
        };
        if (hasOtherClearColor(m_finalTarget) && !m_finalTarget.Create(*m_device, MakeFinalTargetDesc(m_outputWidth, m_outputHeight, clearColor), kFinalTargetName)) {
            ENGINE_LOG_WARN("The final target cannot be recreated for the new clear color; the Game view is not drawn until the size changes (screenshots are drawn to the back buffer).");
        }
        // 編集用の的（8c-2）も同じ色で消すので、同じく作り直す（無いときは、次の ResizeEditorOutput が、覚えた色で作る）
        if (hasOtherClearColor(m_editorTarget) && !m_editorTarget.Create(*m_device, MakeFinalTargetDesc(m_editorOutputWidth, m_editorOutputHeight, clearColor), kEditorTargetName)) {
            ENGINE_LOG_WARN("The editor target cannot be recreated for the new clear color; the Scene view is not drawn until its size changes.");
        }
    }

    void RenderSystem::ResizeEditorOutput(int width, int height) {
        ENGINE_ASSERT(m_device != nullptr, "RenderSystem is not initialized.");
        ENGINE_ASSERT(width > 0 && height > 0, "RenderSystem::ResizeEditorOutput is called with a size of 0 or less.");
        if (m_device == nullptr || width <= 0 || height <= 0) {
            return; // RenderTarget は 0 を受けると壊れる（Application は 0 × 0 の間は呼ばない）
        }
        m_editorOutputWidth = width;
        m_editorOutputHeight = height;
        // 最初の呼び出しと、前の作り直しに失敗した後は Create で作る（RenderTarget::Resize の決まり。形式は最後の的と同じ）。失敗したら、作り直せるまで
        // 編集用の視点を描かない（Error は RenderTarget が出す）
        const bool isReady = m_editorTarget.IsCreated() ? m_editorTarget.Resize(*m_device, static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height))
                                                        : m_editorTarget.Create(*m_device, MakeFinalTargetDesc(width, height, m_finalTargetClearColor), kEditorTargetName);
        if (!isReady) {
            ENGINE_LOG_WARN(std::format("The editor target cannot be resized to {} x {}; the Scene view is not drawn until its size changes.", width, height));
        }
        // 出力の大きさに合わせる的を持つパスが、編集用の組を作る（最初の 1 回）か、作り直す
        for (const std::unique_ptr<IRenderPass>& pass : m_passes) {
            pass->OnResize(RenderViewId::Editor, width, height);
        }
    }
#endif

    void RenderSystem::BindWhiteTextureIndices(ID3D12GraphicsCommandList* commandList) const {
        std::array<std::uint32_t, kTextureIndexCount> indices{};
        indices.fill(m_whiteTexture.GetSrvIndex());
        commandList->SetGraphicsRoot32BitConstants(kRootParameterTextureIndices, kTextureIndexCount, indices.data(), 0);
    }

    void RenderSystem::RestoreFrameBindings(RenderContext& context) {
        ENGINE_ASSERT(m_device != nullptr && &context.m_device == m_device, "RenderSystem is not initialized, or the context belongs to another device.");
        // 本物の裏のバッファを置いた後（ImGuiPass の後）は、今の描く先が出力でないので置き直せない（ImGuiPass は後の束の最後で、後に描くパスは無い。8c-1）
        ENGINE_ASSERT(!context.m_isSwapChainBufferBound, "RenderSystem::RestoreFrameBindings is called after ImGuiPass bound the swap chain buffer.");
        // 束の頭と同じ結び付けを、今の描く先のまま置き直す（7d の ③ から、束の頭の結び付けと同じ関数。ふつうは出力）
        BindFrameBindings(context, context.m_target);
    }

    const std::shared_ptr<Shader>& RenderSystem::GetStandardShader(StandardShader shader) const {
        ENGINE_ASSERT(shader < StandardShader::Count, "invalid StandardShader.");
        return m_standardShaders[static_cast<std::size_t>(shader)];
    }

    // Game の計算の口（Graphics の GpuCompute）は ShaderConstants.h を知らないので、同じ値を自分で持つ。ここで食い違いを止める（9e4）
    static_assert(kGpuComputeIndexCount == kComputeIndexCount && kGpuComputeMaxConstantsBytes == kMaxComputeConstantsBytes && kGpuComputeConstantsSlot == kComputeConstantsSlot &&
                  kGpuComputeFrameConstantsSlot == kFrameBufferSlot && kGpuComputeIndicesSlot == kComputeIndicesSlot &&
                  kGpuComputeMaxGroupCount == D3D12_CS_DISPATCH_MAX_THREAD_GROUPS_PER_DIMENSION);

    std::shared_ptr<ComputeShader> RenderSystem::LoadEngineComputeShader(std::string_view stem) {
        ENGINE_ASSERT(m_device != nullptr, "RenderSystem is not initialized.");
        for (const EngineComputeShaderEntry& entry : m_engineComputeShaders) {
            if (entry.m_stem == stem) {
                return entry.m_shader;
            }
        }
        const std::filesystem::path path = m_shaderDirectory / (std::string(stem) + ".cso");
        const std::optional<std::string> code = TryReadFile(path);
        if (!code) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the engine compute shader ({}).", PathToUtf8(path)));
            return nullptr;
        }
        const std::span<const std::byte> bytecode = std::as_bytes(std::span<const char>(code->data(), code->size()));
        auto shader = std::make_shared<ComputeShader>();
        if (!shader->LoadFromBytecode(bytecode, path.stem().wstring())) {
            return nullptr; // Error は ComputeShader が出す
        }
        EngineComputeShaderEntry entry;
        entry.m_stem = std::string(stem);
        entry.m_shader = shader;
#if ENGINE_DEBUG_TOOLS
        // F5 の読み直しが比べる、起動したときの .cso の形（読めなければ Warn を出して、この CS は読み直さない）
        entry.m_builtInterface = TryReflectShaderInterface(bytecode);
        if (entry.m_builtInterface) {
            // b11 の定数の cbuffer の大きさを覚え、b0・b12 に重ねた cbuffer を Error で知らせる（ComputeShader::ApplyReflectedInterface）
            shader->ApplyReflectedInterface(*entry.m_builtInterface);
        }
        else {
            ENGINE_LOG_WARN(std::format("The engine compute shader cannot be reloaded because its built bytecode cannot be reflected ({}).", entry.m_stem));
        }
#endif
        m_engineComputeShaders.push_back(std::move(entry));
        return shader;
    }

#if ENGINE_DEBUG_TOOLS
    void RenderSystem::RegisterDebugReadback(std::string name, std::function<GpuBuffer*()> source) {
        m_debugReadbacks.push_back(DebugReadbackEntry{ std::move(name), std::move(source), {}, 0, {} });
    }

    std::span<const std::byte> RenderSystem::GetDebugReadbackBytes(std::string_view name) const {
        const auto found = std::ranges::find(m_debugReadbacks, name, &DebugReadbackEntry::m_name);
        return found != m_debugReadbacks.end() ? std::span<const std::byte>(found->m_bytes) : std::span<const std::byte>();
    }

    void RenderSystem::RecordDebugReadbacks(ID3D12GraphicsCommandList* commandList, ResourceStateTracker& tracker) {
        const bool shouldRecord = (m_debugReadbackFrame++ % kDebugReadbackInterval) == 0;
        for (DebugReadbackEntry& entry : m_debugReadbacks) {
            if (entry.m_ticket.IsValid()) {
                std::vector<std::byte> bytes(static_cast<std::size_t>(entry.m_pendingBytes));
                const GpuReadbackStatus status = m_debugReadback.Poll(entry.m_ticket, bytes);
                if (status == GpuReadbackStatus::Pending) {
                    continue; // まだ写し終えていない（次の写しは記録しない）
                }
                if (status == GpuReadbackStatus::Ready) {
                    entry.m_bytes = std::move(bytes);
                }
                entry.m_ticket = {};
            }
            if (!shouldRecord) {
                continue;
            }
            if (GpuBuffer* const buffer = entry.m_source(); buffer != nullptr) {
                entry.m_ticket = m_debugReadback.RecordCopy(commandList, tracker, *buffer);
                entry.m_pendingBytes = buffer->GetByteSize();
            }
        }
    }
#endif

    void RenderSystem::RecordGameCompute(RenderContext& context) {
        if (m_gpuCompute == nullptr || m_gpuCompute->GetPendingCommandCount() == 0) {
            return;
        }
        // 頼みが UploadRing から切り出す量（Upload の中身と Dispatch の定数。GpuCompute が、頼みのときに 256 の境界に切り上げて数えた和）が区画の残りに
        // 入らなければ、このフレームは記録せずに、全部を次のフレームへ持ち越す（途中の頼みだけが溢れて飛ぶと、後の頼みが古い中身で流れる）。量は GpuCompute が
        // 1 フレームの予算の内に抑えるので、ふつうは起きない（先に切り出す頂点モーフの差分が大きいときの守り）。前の束で切り出すのは主のスレッドだけなので、
        // ここで数えた残りは記録の間に減らず、下の切り出しは溢れない（FW12-GPU-004）
        const UploadRing& ring = m_device->GetUploadRing();
        if (ring.GetRemainingBytes() < m_gpuCompute->GetPendingUploadBytes()) {
            if (!m_hasWarnedGameComputeCarriedOver) {
                ENGINE_LOG_WARN(std::format("GPU compute requests are carried over to the next frame in the frames whose UploadRing segment has no room for them ({} bytes left, {} bytes needed, {} bytes per frame).",
                    ring.GetRemainingBytes(), m_gpuCompute->GetPendingUploadBytes(), ring.GetBytesPerFrame()));
                m_hasWarnedGameComputeCarriedOver = true;
            }
            return;
        }
        std::vector<GpuCompute::Command> commands = m_gpuCompute->TakeCommands();
        ResourceStateTracker& tracker = context.m_stateTracker;
        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        // 段の中で状態を移したバッファ（段の終わりに COMMON へ戻す。GpuBuffer の状態の決まり）
        std::vector<GpuBuffer*> touched;
        const auto touch = [&touched](GpuBuffer& buffer) {
            if (std::ranges::find(touched, &buffer) == touched.end()) {
                touched.push_back(&buffer);
            }
        };
        for (GpuCompute::Command& command : commands) {
            switch (command.m_kind) {
            case GpuCompute::Command::Kind::Upload:
                // 今の状態から COPY_DEST へ移して写し、元の状態へ戻す（範囲は頼みのときに、リングの残りは上で確かめたので、失敗しない）
                (void)command.m_buffer->RecordWrite(*m_device, commandList, tracker, command.m_bytes, command.m_offset);
                break;
            case GpuCompute::Command::Kind::Readback: {
                const GpuReadbackTicket ticket = m_gpuCompute->GetReadback().RecordCopy(commandList, tracker, *command.m_buffer);
                m_gpuCompute->BindReadbackTicket(command.m_readbackId, ticket);
                break;
            }
            case GpuCompute::Command::Kind::Dispatch: {
                const GpuComputeDispatch& dispatch = command.m_dispatch;
                ID3D12PipelineState* const pipelineState = m_pipelineStates.FindOrCreateCompute(*dispatch.m_shader);
                if (pipelineState == nullptr) {
                    break; // Error は PipelineStateCache が出す（同じ鍵の 2 回目からは出さない）
                }
                for (const std::shared_ptr<GpuBuffer>& buffer : dispatch.m_writeBuffers) {
                    tracker.Transition(buffer->GetTrackedResource(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                    touch(*buffer);
                }
                for (const std::shared_ptr<GpuBuffer>& buffer : dispatch.m_readBuffers) {
                    tracker.Transition(buffer->GetTrackedResource(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                    touch(*buffer);
                }
                // b11 は頼みごとに必ず置く（定数が空の頼みにも 0 を置く。置かないと、前の頼みの値か、置いていない番地を CS が読む）
                if (!context.BindComputePipeline(pipelineState) || !context.SetComputeConstants(dispatch.m_constants)) {
                    break;
                }
                context.SetComputeIndices(dispatch.m_indices);
                context.DispatchCompute(dispatch.m_groupCountX, dispatch.m_groupCountY, dispatch.m_groupCountZ);
                // 次の計算が同じバッファを読む・書く前に、この計算の書き込みを終える
                for (const std::shared_ptr<GpuBuffer>& buffer : dispatch.m_writeBuffers) {
                    tracker.UnorderedAccessBarrier(buffer->GetTrackedResource());
                }
                break;
            }
            }
        }
        for (GpuBuffer* buffer : touched) {
            tracker.Transition(buffer->GetTrackedResource(), D3D12_RESOURCE_STATE_COMMON);
        }
        tracker.Flush(commandList);
    }

    bool RenderSystem::LoadStandardShaders() {
        for (std::size_t index = 0; index < kStandardShaders.size(); ++index) {
            const StandardShaderEntry& entry = kStandardShaders[index];
            ENGINE_ASSERT(entry.m_shader == static_cast<StandardShader>(index), "the standard shader table is out of order.");
            // スキンの版とレイの影の版とメッシュシェーダーの版のある行は、Load の直後に版を読む（どれかが読めなければ起動を止める。スキンの版は FW11 と同じ。
            // レイの影の版とメッシュシェーダーの版は、使えない GPU でも読む（バイトコードを持つだけで、PSO は作らない））
            auto shader = std::make_shared<Shader>();
            if (!shader->Load(m_shaderDirectory / entry.m_vertexShader, m_shaderDirectory / entry.m_pixelShader, entry.m_inputLayout) ||
                (entry.m_skinnedVertexShader != nullptr && !shader->LoadSkinnedVariant(m_shaderDirectory / entry.m_skinnedVertexShader, entry.m_skinnedInputLayout)) ||
                (entry.m_rayTracedShadowPixelShader != nullptr && !shader->LoadRayTracedShadowVariant(m_shaderDirectory / entry.m_rayTracedShadowPixelShader)) ||
                (entry.m_meshShader != nullptr && !shader->LoadMeshShaderVariant(m_shaderDirectory / entry.m_meshShader)) ||
                (entry.m_skinnedMeshShader != nullptr && !shader->LoadSkinnedMeshShaderVariant(m_shaderDirectory / entry.m_skinnedMeshShader)) ||
                (entry.m_amplificationShader != nullptr && !shader->LoadAmplificationShaderVariant(m_shaderDirectory / entry.m_amplificationShader))) {
                ENGINE_LOG_ERROR(std::format("failed: cannot load the standard shader {}.", entry.m_name));
                return false;
            }
            // 標準の Toon は、見た目の色で計算する（MMD の式。テクスチャは見た目の値の SRV で読む。9e1）
            shader->SetDisplayColorShading(entry.m_shader == StandardShader::Toon);
            // 標準の Pbr は、Material の PBR の欄を読む（インスペクターの PBR の欄と、glTF の PBR のテクスチャを読むかと発光の写し方が見る。9e1b）。
            // 標準の Terrain も、層の数が 0 のときは同じ欄で描く（9e2n）
            shader->SetPbrShading(entry.m_shader == StandardShader::Pbr || entry.m_shader == StandardShader::Terrain);
            // 標準の MToon は、Material の MToon の欄を読む（LoadModel の VRM の値の写し方を分ける。線形の色で計算するので、見た目の色の印は立てない。9m4）
            shader->SetMToonShading(entry.m_shader == StandardShader::MToon);
            m_standardShaders[index] = std::move(shader);
        }
        return true;
    }

    bool RenderSystem::CreateWhiteTexture() {
        // テクスチャの無い Material には白を置く（基本色は白 × 基本色 = 基本色。トゥーンは白なら陰が付かない。スフィアは g_sphereMode が 0 で読んでも使わない）
        // 色の絵として作る（色のテクスチャの代わりに置くので。白はどちらの SRV で読んでも 1。9e1）
        return m_whiteTexture.Create(*m_device, 1, 1, kWhitePixel, false, L"WhiteTexture", TextureColorSpace::Color); // Error は Texture が出す
    }

    bool RenderSystem::CreateStartupPipelineStates() {
        for (const StartupPipelineState& startup : kStartupPipelineStates) {
            const std::shared_ptr<Shader>& shader = GetStandardShader(startup.m_shader);
            PipelineStateKey key{};
            key.m_shader = shader.get();
            key.m_shaderVersion = shader->GetVersion();
            key.m_isSkinned = startup.m_isSkinned;
            key.m_rasterizer = startup.m_rasterizer;
            key.m_depthStencil = startup.m_depthStencil;
            key.m_blend = startup.m_blend;
            key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            // 裏のバッファの組（1 サンプル）と、場面の的の組（DemoScene のカメラはブルームが on なので、場面の物はいつも場面の的に描く。形式は SceneTargetPass の的と同じで、
            // サンプルの数は今の多重サンプルの数。9aa）
            for (const StartupTarget& target : { StartupTarget{ GraphicsDevice::kBackBufferFormat, GraphicsDevice::kDepthFormat, 1 },
                     StartupTarget{ kSceneTargetColorFormat, kSceneTargetDepthFormat, m_msaaSampleCount } }) {
                key.m_renderTargetFormat = target.m_colorFormat;
                key.m_depthFormat = target.m_depthFormat;
                key.m_sampleCount = target.m_sampleCount;
                if (m_pipelineStates.FindOrCreate(key) == nullptr) {
                    return false; // Error は PipelineStateCache が出す
                }
            }
        }
        return true;
    }
    void RenderSystem::StartPipelinePrewarm() {
        StopPipelinePrewarm();
        // 作る鍵を主のスレッドで決める（Shader と版と多重サンプルの数は、裏のスレッドが読む間に替わらない値で渡す）
        std::vector<PipelineStateKey> keys;
        const auto addKey = [&](StandardShader standard, RasterizerStateType rasterizer, DepthStencilStateType depthStencil, BlendStateType blend, bool isSkinned, bool isCutout) {
            const std::shared_ptr<Shader>& shader = GetStandardShader(standard);
            if (!shader || !shader->IsLoaded() || (isSkinned && !shader->HasSkinnedVariant())) {
                return;
            }
            PipelineStateKey key{};
            key.m_shader = shader.get();
            key.m_shaderVersion = shader->GetVersion();
            key.m_isSkinned = isSkinned;
            key.m_rasterizer = rasterizer;
            key.m_depthStencil = depthStencil;
            key.m_blend = blend;
            key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            key.m_renderTargetFormat = kSceneTargetColorFormat;
            key.m_depthFormat = kSceneTargetDepthFormat;
            key.m_sampleCount = m_msaaSampleCount;
            key.m_isAlphaToCoverage = isCutout && m_msaaSampleCount > 1;
            keys.push_back(key);
        };
        // 起動時の表の、場面の的の行（多重サンプルの数を替えた後は、まだ無い）
        for (const StartupPipelineState& startup : kStartupPipelineStates) {
            addKey(startup.m_shader, startup.m_rasterizer, startup.m_depthStencil, startup.m_blend, startup.m_isSkinned, false);
        }
        for (const PrewarmPipelineState& prewarm : kPrewarmPipelineStates) {
            addKey(prewarm.m_shader, prewarm.m_rasterizer, prewarm.m_depthStencil, prewarm.m_blend, prewarm.m_isSkinned, prewarm.m_isCutout);
        }
        m_isPipelinePrewarmStopRequested = false;
        m_pipelinePrewarmThread = std::thread([this, keys = std::move(keys)] {
            const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
            const std::size_t before = m_pipelineStates.GetCount();
            std::size_t visited = 0;
            for (const PipelineStateKey& key : keys) {
                if (m_isPipelinePrewarmStopRequested) {
                    break;
                }
                static_cast<void>(m_pipelineStates.FindOrCreate(key));
                ++visited;
            }
            ENGINE_LOG_INFO(std::format("Pipeline prewarm: {} of {} keys checked, {} pipeline states created in the background in {:.1f} ms.", visited, keys.size(),
                m_pipelineStates.GetCount() - std::min(before, m_pipelineStates.GetCount()), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count()));
        });
    }

    void RenderSystem::StopPipelinePrewarm() {
        if (m_pipelinePrewarmThread.joinable()) {
            m_isPipelinePrewarmStopRequested = true;
            m_pipelinePrewarmThread.join();
        }
    }

    void RenderSystem::AddShadowCasterDrawer(const IShadowCasterDrawer* drawer) {
        ENGINE_ASSERT(drawer != nullptr, "drawer is null.");
        if (drawer != nullptr && std::ranges::find(m_shadowCasterDrawers, drawer) == m_shadowCasterDrawers.end()) {
            m_shadowCasterDrawers.push_back(drawer);
        }
    }

    void RenderSystem::RemoveShadowCasterDrawer(const IShadowCasterDrawer* drawer) { std::erase(m_shadowCasterDrawers, drawer); }
} // namespace Engine
