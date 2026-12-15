// Engine の標準シェーダーが共有する定義。cbuffer はここに 1 回だけ書く（DX11-HLSL-013）。
// C++ 側の構造体とスロット番号は Source/Engine/Render/ShaderConstants.h。どちらかを変えたら、同じコミットでもう一方も直す。
#ifndef ENGINE_COMMON_HLSLI
#define ENGINE_COMMON_HLSLI

// 行列は行優先で扱い、mul(ベクトル, 行列) の順で掛ける（DX11-HLSL-009）
#pragma pack_matrix(row_major)

// 影の段の数の上限（C++ の kMaxShadowCascades と同じ。ShaderConstants.h）
static const uint SHADOW_MAX_CASCADES = 4;

cbuffer FrameBuffer : register(b0)
{
    float4x4 g_viewProjection;
    float3 g_cameraPosition;
    float g_time;
    float3 g_lightDirection;
    float g_pixelSizePerDepth; // 深さ 1 の所の 1 ピクセルのワールドの大きさ（輪郭線の最小の太さに使う。clip.w を掛けると、その深さの大きさ）
    float4 g_lightColor;
    float4 g_ambientColor;
    float4x4 g_view; // ビュー行列（Toon のスフィアを、ビュー空間の法線で読むのに使う。影の段を、画素のビューの深さで選ぶのにも使う）
    // 影（Shadow.hlsli が読む）。g_shadowCascadeCount が 0 なら影なし（ShadowPass が無いか、光が影を落とさない）
    float4x4 g_shadowViewProjections[SHADOW_MAX_CASCADES]; // 段ごとの、ワールド → 光のクリップ空間（正射影。xy は段の枠の -1〜1（y は上が +）、深度は 0〜1。枠の UV へは Shadow.hlsli が移す）
    float4 g_shadowCascadeSplits;   // 段ごとの、受け持つビューの深さの終わり（x が 0 段）
    float4 g_shadowTexelSizes;      // 段ごとの、影の絵の 1 テクセルのワールドの大きさ（法線のずらしに掛ける）
    float4 g_shadowDepthBiases;     // 段ごとの、比べる深度から引くずらし（光のクリップ空間の深度の単位）
    uint g_shadowCascadeCount;      // 使う段の数（0〜SHADOW_MAX_CASCADES）
    float g_shadowStrength;         // 影の強さ（0〜1。影の所の光を 1 − 強さ まで下げる）
    float g_shadowDistance;         // 影の距離（ビューの深さ。これより遠い画素は影なし。最後の 1 割で薄める）
    float g_shadowNormalBias;       // 法線のずらし（テクセルの大きさを単位にする）
    uint g_shadowShowCascades;      // 1 なら段ごとに色を付ける（Debug の確かめ用）
    uint g_materialDebugView;       // 材質の値を色で見る表示（MaterialDebugView.hlsli の MATERIAL_DEBUG_VIEW_*。0 は通常。9e1b の ③）
    float g_environmentIntensity;   // 空から作る環境の光の強さ（0 なら off で、環境光の色を使い、番号 12・13 は読まない。9e1c）
    float g_environmentMaxMipLevel; // 環境のキューブマップの一番下のミップの番号（粗さ 1 のミップ。9e1c）
    // 霞（9e2w の a⑤）。空が off のフレームと編集用の視点は全部 0（AtmosphereHaze.hlsli が読む）
    uint g_hazeScatterIndex;        // 霞の散った光の 3D の表の SRV の枡の番号
    uint g_hazeTransmittanceIndex;  // 霞の透過（RGB）の 3D の表の SRV の枡の番号
    float g_hazeDistanceScale;      // ワールドの 1 単位を、霞の表を引く距離（km）にする倍率。0 なら霞を掛けない
    float g_hazeExposure;           // 霞の散った光に掛ける露出（空の露出と同じ値）
    // 雲の影（9e2w の b③）。雲の量か強さが 0、空が off、太陽が地平線の下のフレームは全部 0（CloudShadow.hlsli が読む）
    uint g_cloudShadowNoiseIndex;   // 雲の模様の絵の SRV の枡の番号
    float g_cloudShadowCoverage;    // 雲の量
    float g_cloudShadowHeight;      // 雲の層のワールドの高さ（m）
    float g_cloudShadowInvScale;    // 模様の 1 枚の幅の逆数（1/km）
    float2 g_cloudShadowOffset;     // 風で流れたずれ（km）
    float g_cloudShadowThickness;   // 雲の厚さ
    float g_cloudShadowStrength;    // 雲の影の強さ（0 なら雲の影は無い）
    // 霧（天気の見た目の w3。Fog.hlsli が読む）。霧の無い視点は全部 0
    float g_fogDensity;             // 高さの霧の濃さ（基準の高さでの 1 m あたり。0 なら高さの霧は無い）
    float g_fogBaseHeight;          // 高さの霧の基準の高さ（ワールドの y）
    float g_fogHeightFalloff;       // 高さの霧の上への落ち方（1/m）
    float g_fogMaxDistance;         // 空の画素に掛ける霧の距離（m）
    float3 g_fogColor;              // 霧の散った光の色（露出の前）
    uint g_fogVolumeCount;          // 霧の箱の数
    uint g_fogVolumeBufferIndex;    // 霧の箱の記録を読む生の SRV の枡の番号
    uint g_fogVolumeByteOffset;     // 霧の箱の記録の頭（バイト）
    // レイの影に重ねる草木の影の絵（T1 の形 M。レイの版の Shadow.hlsli だけが読む）。段の値は g_shadowViewProjections などを使う（レイの影のフレームの g_shadowCascadeCount は 0）
    uint g_vegetationShadowCascadeCount; // 草木の影の絵の段の数（0 なら重ねない）
    float g_vegetationShadowDistance;    // 草木の影の距離（ビューの深さ。最後の 1 割で薄める）
    float3 g_environmentAmbientBoost; // 空から作る環境の光が on のフレームに、環境の拡散へ足す色（雷の明るさ。off のフレームと雷の無いフレームは 0）
    float g_pad30;
    float4x4 g_previousViewProjection; // 前のフレームの view-projection（モーションベクトル。TAA の t1。前が無いフレームは g_viewProjection と同じ）
    float4x4 g_motionVectorReprojection; // 今のクリップ空間（NDC と深度、w = 1）→ 前のフレームのクリップ空間（MotionVectorCameraPS が読む）
    uint g_previousWorldTableIndex;    // 前の world の列（物の表と同じ番号で引く float4x3）を読む生の SRV の枡の番号（MotionVector.hlsli が読む）
    uint g_previousWorldTableOffset;   // 前の world の列の頭（バイト）。頼まれていないフレームは 0
    float g_pad35;                     // パディングの名前は、全部の cbuffer で重ねない（次は g_pad38 から）
    float g_pad36;
};

// 物の表（DOD-1 の ③）: 描く要求ごとのワールド行列と影を受ける印は、RenderSystem::Draw が 1 フレームに 1 回、アップロードのリングに詰めて書く
// （1 つ OBJECT_DATA_STRIDE バイト。C++ の ObjectData。ShaderConstants.h）。描く物は b1 のルート定数に表の場所と自分の番号を置き、シェーダーはリング全体の
// 生の SRV から番号で読む（前は要求ごとにリングへ書くルート CBV で、物が多いとリングが溢れた）。並びを変えたら、同じコミットで ShaderConstants.h も直す
cbuffer ObjectBuffer : register(b1)
{
    uint g_objectTableIndex;  // 物の表のバッファ（アップロードのリング全体の生の SRV）の枡の番号
    uint g_objectTableOffset; // 物の表の頭（リングのバッファの頭からのバイトの位置）
    uint g_objectIndex;       // 描く物の番号（表の中の番号）
};

static const uint OBJECT_DATA_STRIDE = 96;                  // 物の表の 1 つの大きさ（バイト。C++ の sizeof(ObjectData)。濡れの仕組みの wt2 で 80 から 96）
static const uint OBJECT_DATA_RECEIVE_SHADOWS_OFFSET = 64; // 影を受ける印の位置（行列の後。C++ の offsetof(ObjectData, m_receiveShadows)）
static const uint OBJECT_DATA_DEBUG_COLOR_KEYS_OFFSET = 68; // 色分けの番号の位置（C++ の offsetof(ObjectData, m_debugColorKeys)。表示の形）
static const uint OBJECT_DATA_LOD_FADE_OFFSET = 72;         // LOD の段の替わり目の値の位置（C++ の offsetof(ObjectData, m_lodFade)。DOD-2a の ④）
static const uint OBJECT_DATA_WETNESS_OFFSET = 76;          // 濡れの位置（C++ の offsetof(ObjectData, m_wetness)。濡れの仕組みの wt0）
static const uint OBJECT_DATA_VERTEX_WATER_OFFSET = 80;     // 頂点の水のバッファの枡の番号の位置（C++ の offsetof(ObjectData, m_vertexWaterSrvIndex)。濡れの仕組みの wt2）
static const uint OBJECT_DATA_FLOW_DOWN_OFFSET = 84;       // 流れの下の向きのバッファの枡の番号の位置（C++ の offsetof(ObjectData, m_flowDownSrvIndex)。濡れの仕組みの wt3）

// 描く物の番号に足すインスタンスの番号（自動のインスタンス化。DOD-2a の ②。cbuffer でなく、シェーダーが入口で入れる static の値）。RenderItemDrawer と
// ShadowPass は、同じ Mesh のサブメッシュと Material の、物の番号が続く要求を、頭の番号（g_objectIndex）を置いた 1 回の DrawIndexedInstanced で描くので、
// インスタンス k は g_objectIndex + k の物を読む。頂点のシェーダーは入口で SV_InstanceID を入れ（LitVS と ShadowVS）、ModelVertex.hlsli の VS_OUT の
// ObjectInstance でピクセルのシェーダーへ渡す。ピクセルのシェーダーは、物の表を読む前に、入口で PS_IN の ObjectInstance を入れる（LitPixel・ToonPixel・
// PbrPixel の main）。入れないシェーダー（Game のシェーダーなど）は 0 のまま（RenderItemDrawer は、標準のシェーダーの要求だけをまとめる）
static uint g_objectInstance = 0;

// 描く物の表の頭のバイトの位置
uint GetObjectDataAddress()
{
    return g_objectTableOffset + (g_objectIndex + g_objectInstance) * OBJECT_DATA_STRIDE;
}

// 描く物のワールド行列（行優先の 4 行を、行ごとに読む）
float4x4 LoadObjectWorld()
{
    ByteAddressBuffer table = ResourceDescriptorHeap[g_objectTableIndex];
    const uint address = GetObjectDataAddress();
    return float4x4(table.Load<float4>(address), table.Load<float4>(address + 16), table.Load<float4>(address + 32), table.Load<float4>(address + 48));
}

// 描く物が影を受けるか（1 なら受ける。MeshRenderer::SetShadowReceivingEnabled）
float LoadObjectReceiveShadows()
{
    ByteAddressBuffer table = ResourceDescriptorHeap[g_objectTableIndex];
    return table.Load<float>(GetObjectDataAddress() + OBJECT_DATA_RECEIVE_SHADOWS_OFFSET);
}

// 描く物の色分けの番号（8 ビットずつ 4 つ。0xFF は塗り分けない。Game と Scene の窓の「表示」の「色分け」のときだけ、MaterialDebugView.hlsli が読む）
uint LoadObjectDebugColorKeys()
{
    ByteAddressBuffer table = ResourceDescriptorHeap[g_objectTableIndex];
    return table.Load(GetObjectDataAddress() + OBJECT_DATA_DEBUG_COLOR_KEYS_OFFSET);
}

// 描く物の LOD の段の替わり目の値（RenderItem::m_lodFade。正は粗い側の段、負は細かい側の段、0 は帯の外。LodDither.hlsli の ApplyLodDitherPS が読む。DOD-2a の ④）
float LoadObjectLodFade()
{
    ByteAddressBuffer table = ResourceDescriptorHeap[g_objectTableIndex];
    return table.Load<float>(GetObjectDataAddress() + OBJECT_DATA_LOD_FADE_OFFSET);
}

// 描く物の濡れ（0〜1。RenderItem::m_wetness。Wetness の Component の値。SurfaceWetness.hlsli の式が読む。濡れの仕組みの wt0）
float LoadObjectWetness()
{
    ByteAddressBuffer table = ResourceDescriptorHeap[g_objectTableIndex];
    return table.Load<float>(GetObjectDataAddress() + OBJECT_DATA_WETNESS_OFFSET);
}

// 描く物の頂点の水のバッファ（float × 頂点の数の生のバッファ）の SRV の枡の番号（0 なら頂点の水なし。濡れの仕組みの wt2）
uint LoadObjectVertexWaterIndex()
{
    ByteAddressBuffer table = ResourceDescriptorHeap[g_objectTableIndex];
    return table.Load(GetObjectDataAddress() + OBJECT_DATA_VERTEX_WATER_OFFSET);
}

// 描く物の流れの下の向きのバッファ（float4 × 頂点の数の生のバッファ。休みの姿勢のモデルの空間）の SRV の枡の番号（0 なら無し。筋と水滴の模様の向き。濡れの仕組みの wt3）
uint LoadObjectFlowDownIndex()
{
    ByteAddressBuffer table = ResourceDescriptorHeap[g_objectTableIndex];
    return table.Load(GetObjectDataAddress() + OBJECT_DATA_FLOW_DOWN_OFFSET);
}

// 前の ObjectBuffer の名前でも読めるように残す（Game のシェーダーが g_world と g_receiveShadows を読んでもよい。読むたびに表を読むので、何度も使うときは
// LoadObjectWorld の値を変数に取る）。規範の外れ（FW12-NAM-002 の接頭辞と、DX11-HLSL-007 の「#define はインクルードガードだけ」）: DOD-1 の ③ より前の
// Game のシェーダーのための互換の名前で、この 2 つだけ。新しいシェーダーは LoadObjectWorld と LoadObjectReceiveShadows を呼び、互換の名前を新しく足さない
#define g_world LoadObjectWorld()
#define g_receiveShadows LoadObjectReceiveShadows()

// Material の自由な値（g_custom）の数（C++ の kMaterialCustomParameterCount と同じ。Material.h。ShaderConstants.h の static_assert が合わせる。8h）
static const uint MATERIAL_CUSTOM_PARAMETER_COUNT = 4;

cbuffer MaterialBuffer : register(b2)
{
    float4 g_baseColor;
    float g_alphaCutoff; // 切り抜きの境目（これより小さいアルファの画素を捨てる。Cutout でない Material は 0 で、何も捨てない。AlphaCutout.hlsli と ShadowCutoutPS.hlsl が読む）
    uint g_sphereMode;   // スフィアの合わせ方（0 使わない、1 掛ける、2 足す。スフィアのテクスチャの無い Material は 0）
    float g_emissionStrength; // 発光の強さ（0 なら光らない。Emission.hlsli（Lit と Toon）と PbrPixel.hlsli と MToonPixel.hlsli が読む）
    uint g_emissionMask;      // 発光のマスク（0 マスクなし、1 基本色のテクスチャのアルファ。Emission.hlsli の EMISSION_MASK_BASE_COLOR_ALPHA）
    float3 g_specularColor;   // 反射の色（印が off の Material は 0。Highlight.hlsli が、色のどれかが 0 より大きく、強さが 0 より大きいときだけ足す）
    float g_specularPower;    // 反射の強さ（Blinn-Phong の指数）
    float3 g_rimColor;        // リムの色（印が off の Material は 0。色のどれかが 0 より大きいときだけ足す）
    float g_rimPower;         // リムの鋭さ（0 より大きい）
    float g_specularSoftness; // 反射のやわらかさ（0〜1）
    float g_rimSoftness;      // リムのやわらかさ（0〜1）
    float g_alphaToCoverage;  // 1 なら、切り抜きを clip でなく、アルファ・トゥ・カバレッジ用の A で出す（多重サンプルの的に描く、不透明の切り抜きの Material。0 なら clip。
                              // AlphaCutout.hlsli。9aa）
    float g_pad15;            // パディングの名前は、全部の cbuffer で重ねない（g_pad14 は、9aa で g_alphaToCoverage にした）
    float3 g_emissiveColor;     // PBR の発光の色（線形の値。発光の色 × 発光のテクスチャ × g_emissionStrength を足す。PBR と MToon のシェーダーが読む。9e1）
    float g_metallic;           // 金属の度合い（0〜1。金属と粗さのテクスチャの B に掛ける）
    float g_roughness;          // 粗さ（0〜1。金属と粗さのテクスチャの G に掛ける）
    float g_normalScale;        // 法線マップの強さ（XY に掛ける）
    float g_occlusionStrength;  // 遮蔽の強さ（0〜1）
    uint g_materialFlags;       // 印（MATERIAL_FLAG_* の OR）
    float4 g_custom[MATERIAL_CUSTOM_PARAMETER_COUNT]; // Game のシェーダー（Assets/Shaders。AssetManager::LoadShader）が自由に使う値（Material::SetCustomParameter。意味は Game の
                                                      // シェーダーが決める。8h。標準のシェーダーで読むのは、地形（TerrainPixel.hlsli）と草木（VegetationVS.hlsl）
                                                      // だけ。9e2n）
    // 岩 R2（9e2n の続き）: 三平面・苔・濡れ（MATERIAL_FLAG_TRIPLANAR・MOSS・WET が立つ Material だけが読む。PbrPixel.hlsli）
    float g_triplanarTileSize; // 三平面で貼る絵 1 枚ぶんの大きさ（m）
    float g_mossAmount;        // 苔の量（0〜1）
    float g_mossUpStart;       // 苔が出始める上向きの度合い（面の法線の y）
    float g_mossUpFull;        // 苔が全部になる上向きの度合い
    float3 g_mossColor;        // 苔の色（線形の値。苔の絵に掛ける）
    float g_mossRoughness;     // 苔の粗さ
    float g_wetBelowY;         // これより低いワールドの高さを、全部濡れた色にする（m）
    float g_wetFade;           // 濡れが 0 になるまでの、上への帯の幅（m。0 より大きい）
    float g_mossNoiseScale;    // 苔のむらの大きさ（m）
    float g_mossNoiseStrength; // 苔のむらの強さ（0〜1）
    // MToon（9m4。MToon のシェーダーだけが読む。岩 R2 の欄の後ろ）
    float3 g_shadeColor;            // MToon の陰の色（線形の値。MToon のシェーダーだけが読む。9m4）
    float g_shadeShift;             // MToon の陰の境目のずれ（−1〜1）
    float g_shadeToony;             // MToon の陰の境目の硬さ（0〜1。1 で段）
    float g_indirectLightIntensity; // MToon の環境の光の向きの強さ（0 で上と下の平均、1 で法線の向き）
    float g_pad24;                  // パディングの名前は、全部の cbuffer で重ねない（次は g_pad38 から）
    float g_pad25;
    // 濡れの見え方（標準の Pbr・Lit・Toon が、物の表の濡れ（LoadObjectWetness）に合わせて掛ける。濡れ 0 の物の色は変わらない。SurfaceWetness.hlsli。濡れの仕組みの wt0）
    float g_wetPorosity;  // 吸い込み（0〜1。暗くなる度合い）
    float g_wetRoughness; // 濡れ 1 のときの粗さの上限（0〜1）
    float g_wetPuddle;    // くぼみの水の強さ（0〜1）
    float g_wetStreak;    // 筋と水滴の強さ（0〜1。SurfaceWetness.hlsli の ComputeObjectStreakPatternPS が読む。wt3）
};

cbuffer OutlineBuffer : register(b3)
{
    float4 g_outlineColor; // 輪郭線の色（A で後ろと混ぜる）
    float g_outlineSize;   // 輪郭線の太さ（Material の値。OutlineVS が、ワールドの長さと最小のピクセル数に掛ける）
    uint g_outlineAveragedNormals; // 1 なら、輪郭線用の平均した法線（スロット 4）で押し出す（ModelVertex.hlsli の SelectOutlineNormal）
    float g_outlineLightingMix;    // 輪郭線の色を光と混ぜる割合（0 で決めた色のまま。OutlinePS。9m4）
    float g_outlineScreenPixels;   // 画面の太さの形の、画面の上の太さ（ピクセル。0 ならワールドの形。ModelVertex.hlsli の MakeOutlinePosition。9m8c）
};

// スキンできる骨の数の上限（C++ の kMaxSkinBones と同じ。ModelSkeleton.h）
static const uint SKIN_MAX_BONES = 1024;
// 骨 1 本あたりのスキンの行の数（C++ の kSkinRowsPerBone と同じ。ShaderConstants.h）
static const uint SKIN_ROWS_PER_BONE = 3;

cbuffer SkinBuffer : register(b4)
{
    // 骨 i のスキンの行列（モデルの空間の休みの位置 → ポーズの位置。行ベクトルの形）の 0〜2 列が、[3i]〜[3i + 2]（Skinning.hlsli が読む）
    float4 g_skinRows[SKIN_MAX_BONES * SKIN_ROWS_PER_BONE];
};

cbuffer ShadowCasterBuffer : register(b5)
{
    float4x4 g_shadowCasterViewProjection; // ShadowPass が今描いている段の、ワールド → 光のクリップ空間（影の VS だけが読む）
};

cbuffer PostEffectBuffer : register(b6)
{
    float g_bloomThreshold;           // RGB の最大がこれを超えた分だけが光る（ブルームの抽出が読む）
    float g_bloomIntensity;           // 合成でブルームに掛ける強さ（ブルームを描かないフレームは 0）
    uint g_bloomShowOnly;             // 1 なら、合成でブルームだけを出す（Debug の確かめ用）
    uint g_toneMappingMode;           // 出口の曲線の方式（ToneMapping.hlsli の TONE_MAPPING_*。9e1）
    float g_exposure;                 // 露出（ブルームの抽出の比べと、合成の出口の曲線の前に、場面の色に掛ける倍率。9e1）
    float g_toneMappingShoulderStart; // 肩の始まり（0〜1。これ以下の値は変えない。1 なら 1 で切るだけ）
    uint g_ditherEnabled;             // 1 なら、合成の最後に画素の位置で決まる揺らぎを足す（8 ビットの縞を消す。FullScreen.hlsli の ApplyOutputDitherPS）
    float g_bloomSoftKnee;            // ブルームの抽出のやわらかい膝の幅（閾値に掛ける割合。0 なら硬い閾値）
    float g_saturation;               // 合成の彩度（1 で元の色、0 で灰色）
    float g_filmGrain;                // 合成の粒の強さ（0 で粒なし）
    float g_outputGamma;              // 合成の出口のガンマ（1 で変えない。1 / ガンマ 乗する）
    uint g_autoExposureBufferIndex;   // 自動の露出の値のバッファの SRV の枡の番号（StructuredBuffer<float>。0 番が倍率。9e5c。PostEffectExposure.hlsli）
    uint g_autoExposureEnabled;       // 1 なら、露出に自動の露出の倍率を掛ける（0 ならバッファを読まない）
    float g_nightTintStrength;        // 夜の青みの強さ（0〜1。0 なら色を変えない。9e5c）
    float g_nightTintStart;           // 夜の青みが始まる明るさ（露出の前の明るさ）
    float g_nightTintFull;            // 全部青みになる明るさ
    float3 g_nightTintColor;          // 青みの色（線形の値）
    float g_pad27;                    // パディングの名前は、全部の cbuffer で重ねない（g_pad34 は SkyBuffer）
};

// 空の値（SkyPass が空の on のフレームに 1 回書き、SkyVS と SkyPS が読む）。画素ごとに要らない値は、SkyPass が前もって計算して入れる。
// 空から作る環境の光（9e1c）の計算シェーダーも、EnvironmentLighting が計算のルートシグネチャの同じ番号に置いた値を読む（逆行列と太陽の円の値は読まない）
cbuffer SkyBuffer : register(b7)
{
    float4x4 g_skyInverseViewProjection; // ビューの回転と投影の逆（ビュー行列の平行移動を 0 にした行列 × 投影の、逆行列）
    float3 g_skySunDirection;            // 太陽へ向かう向き（−光の向きを正規化した物）
    float g_skyExposure;                 // 空と地面の色に掛ける露出（太陽には掛けない）
    float3 g_skySunColor;                // 太陽の色の係数（画素ごとの散乱の量と位相を掛けて太陽の色にする）
    float g_skySunConvergence;           // 太陽の集まり（太陽との角の cos を、この値で累乗する）
    float g_skyKmESun;                   // Mie の散乱の定数 × 太陽の明るさ（太陽の円に掛ける）
    float g_skySunPhaseExponent;         // 太陽の Mie の位相の分母の指数
    uint g_skyAtmosphereEnabled;         // 1 なら大気の表を読める（9e2w の a③）。0 は表がまだ無いフレームで、空は黒（a⑥）
    uint g_skyAtmosphereViewIndex;       // 空の見え方の表の SRV の枡の番号
    uint g_skyAtmosphereTransmittanceIndex; // 透過の表の SRV の枡の番号
    uint g_skyAtmosphereRevision;        // 表を作り直すたびに増える番号（シェーダーは読まない。環境の光の作り直しを C++ が決める）
    float g_skyMoonScatter;              // 月の散乱の表に掛ける倍率（0 なら月の表を読まない）
    float g_skyMoonDiskIntensity;        // 月の円盤と光の輪の明るさ（0 なら描かない）
    float3 g_skyMoonDirection;           // 月へ向かう向き（長さ 1。月が off なら 0。9e2w の a④）
    float g_skyStarIntensity;            // 星の明るさ（0 なら描かない）
    float g_skyStarRotationSin;          // 星の回りの角の sin
    float g_skyStarRotationCos;          // 星の回りの角の cos
    uint g_skyMoonViewIndex;             // 月の向きの空の見え方の表の SRV の枡の番号
    float g_skyAtmosphereGroundRadius;   // 表を作ったときの地面の半径（km）
    float3 g_skyNightFloor;              // 暗い所の下限の青み（線形。空のパスだけが読む）
    float g_skyAtmosphereViewRadius;     // 表を作ったときの視点の半径（km）
    uint g_skyCloudNoiseIndex;           // 雲の模様の絵の SRV の枡の番号（9e2w の b）
    float g_skyCloudCoverage;            // 雲の量（0 なら雲の層を飛ばす）
    float g_skyCloudHeight;              // 雲の層の高さ（km。大気の高さ）
    float g_skyCloudInvScale;            // 模様の 1 枚の幅の逆数（1/km）
    float2 g_skyCloudOffset;             // 模様のずれ（km。風で流れた分とカメラの水平の位置）
    float g_skyCloudThickness;           // 雲の厚さ
    uint g_skyVolumetricCloudsEnabled;   // 体積の雲の種類（0 は使わない、1 は積雲、2 は積乱雲。空の体積の雲の版（SkyVolumetricPS）だけが読む。9e2w の d）
    float2 g_skyVolumetricCloudOffset;   // カメラの水平の位置から、風で流れた分を引いたずれ（km）
    float g_skyCloudLayerDepth;          // 体積の雲の、雲底から雲頂までの厚み（km）
    float g_pad34;                       // パディングの名前は、全部の cbuffer で重ねない（g_pad31〜g_pad33 は LightBuffer。次は g_pad38 から）
};

// 点光源とスポット（RenderSystem が、視点ごとに、フレームの始めに書いて置き、PunctualLights.hlsli と LightClusters.hlsli が読む）。光の値そのものは cbuffer に置かず、
// 光の記録（1 つ 64 バイト。C++ の PunctualLightRecord）と、光の箱の表と、光の番号の列を並べたバッファを、枡の番号と頭の位置で読む（光の数を、cbuffer の
// 大きさで決めないため。9e5a）。見えている光が 0 個の視点は、番号と位置は 0 のままなので、数が 0 より大きいときだけ読む
cbuffer LightBuffer : register(b8)
{
    uint g_punctualLightCount;          // この視点で見えている光の数（光の記録の数）
    uint g_punctualLightBufferIndex;    // 光の記録と、箱の表と、光の番号の列を読む生の SRV の枡の番号（ResourceDescriptorHeap の ByteAddressBuffer）
    uint g_punctualLightByteOffset;     // 光の記録の頭（その SRV の頭からのバイト。4 の倍数）
    uint g_lightClusterFlags;           // 印（LightClusters.hlsli の LIGHT_CLUSTER_FLAG_*。箱を使わずに、見えている光を全部回す、など）
    uint g_lightClusterTableByteOffset; // 箱の表の頭（箱 1 つに uint 1 つ。列の頭の位置と数。4 の倍数）
    uint g_lightClusterIndexByteOffset; // 光の番号の列の頭（1 個が uint 1 つ。4 の倍数）
    float g_lightClusterDepthScale;     // 奥の番号 = log2(ビューの深さ) × この値 + g_lightClusterDepthBias（切り捨てて、0〜奥の数 − 1 に収める）
    float g_lightClusterDepthBias;
    uint g_lightClusterCountX;          // 箱の数（横）
    uint g_lightClusterCountY;          // 箱の数（縦）
    uint g_lightClusterCountZ;          // 箱の数（奥）
    uint g_punctualShadowMapIndex;      // 点光源とスポットの影の絵（アトラス）の SRV の枡の番号（影を落とす光が無い視点は 0 で、読まない。9e5b）
    uint g_punctualShadowByteOffset;    // 影の枠の記録の頭（光の記録と同じ SRV の頭からのバイト。PunctualShadow.hlsli。9e5b）
    float g_pad31;                      // パディングの名前は、全部の cbuffer で重ねない
    float g_pad32;
    float g_pad33;
};

// テクスチャは、ルート定数 b9（TextureIndexBuffer）の番号で、シェーダーから見えるヒープ（ResourceDescriptorHeap）から引く（Bindless。SM 6.6。FW12-GPU-001）。
// C++ 側は Texture の枡の番号を、ShaderConstants.h の k*TextureSlot の位置に SetGraphicsRoot32BitConstant で置く（位置は FW11 の t の番号と同じ）。
// 番号は描く物ごとに同じ値なので、NonUniformResourceIndex は要らない。読む側は Get*Texture() でテクスチャを受け取る。
// サンプラー（s）は static sampler で、ルートシグネチャに焼いてある（RootSignature.cpp）。C++ 側のスロット番号は ShaderConstants.h
cbuffer TextureIndexBuffer : register(b9)
{
    uint g_baseColorTextureIndex;        // 0: Material の基本色のテクスチャ（s0 で読む）
    uint g_toonTextureIndex;             // 1: Material のトゥーンのテクスチャ（Toon は s1 で読む。MToon は陰の色の絵として s0 で読む）
    uint g_sphereTextureIndex;           // 2: Material のスフィアのテクスチャ（s1 で読む。Toon と MToon が使う）
    uint g_normalTextureIndex;           // 3: Material の法線マップ（データの絵。glTF の形で緑が上。PBR と MToon のシェーダーが s0 で読む。無い Material は白で、MATERIAL_FLAG_NORMAL_MAP が立たない。9e1）
    uint g_shadowMapIndex;               // 4: 影の絵（段ごとの枠を並べた深度のアトラス。ShadowPass が描いた後に置く。s2 で比べて読む。Shadow.hlsli が読む）
    uint g_postEffectSourceTextureIndex; // 5: ポストエフェクトの入力（場面の的の色か、1 つ前のブルームの段か、FXAA の中間の的。遮蔽（AO。7c-2）を掛ける全画面の段では、ぼかした AO の的。多重サンプルの解決（9aa）では、多重サンプルの色か深度。Debug の途中の的の窓（9e1a）では、写す的。3D 空間の字（WorldTextPS）では、場面の 1 サンプルの深度）
    uint g_bloomTextureIndex;            // 6: 合成が読むブルームの 0 段（ブルームを描かないフレームは RenderSystem の 1×1 の白で、強さ 0 で足す）
    uint g_sceneAccelerationStructureIndex; // 7: 場面の TLAS（レイの影の版の PS だけが読む。7c。ほかのときは白の番号で、読まない。遮蔽（AO。7c-2）のレイ生成は、同じ枡の番号を自分の定数で受ける）
    uint g_raytracingGeometryTableIndex;    // 8: 場面の幾何の表（RaytracingGeometryEntry の並び。レイの影の版の PS が、切り抜きの候補で読む。7c）
    uint g_metallicRoughnessTextureIndex;   // 9: Material の金属と粗さのテクスチャ（G が粗さ、B が金属。データの絵。無ければ白。9e1）
    uint g_occlusionTextureIndex;           // 10: Material の遮蔽のテクスチャ（R。データの絵。無ければ白。9e1）
    uint g_emissiveTextureIndex;            // 11: Material の PBR の発光のテクスチャ（色の絵。無ければ白。9e1）
    uint g_environmentMapIndex;             // 12: 空から作る環境のキューブマップ（環境の光の鏡面。ミップ = 粗さ。g_environmentIntensity が 0 のフレームは白の 2D。9e1c）
    uint g_environmentHarmonicsIndex;       // 13: 空から作る環境の球面調和の係数（9 × 1。環境の光の拡散。強さ 0 のフレームは白。9e1c）
    uint g_mossTextureIndex;                // 14: Material の苔の基本色のテクスチャ（色の絵。三平面で貼る。苔の印が立つ Material だけが読む。無ければ白。岩 R2）
};
// ポストエフェクトの入力は、抽出・縮小・拡大では s1 の端を伸ばすサンプラーで読み、合成では Load で画素どおりに読み、FXAA では近くの画素を Load で、
// 縁に沿った所を s1 で読む。ブルームの 0 段は、合成が s1 で読む。どちらも PostEffectPass が置く
Texture2D GetBaseColorTexture() { return ResourceDescriptorHeap[g_baseColorTextureIndex]; }
Texture2D GetToonTexture() { return ResourceDescriptorHeap[g_toonTextureIndex]; }
Texture2D GetSphereTexture() { return ResourceDescriptorHeap[g_sphereTextureIndex]; }
Texture2D GetNormalTexture() { return ResourceDescriptorHeap[g_normalTextureIndex]; }
Texture2D GetMetallicRoughnessTexture() { return ResourceDescriptorHeap[g_metallicRoughnessTextureIndex]; }
Texture2D GetOcclusionTexture() { return ResourceDescriptorHeap[g_occlusionTextureIndex]; }
Texture2D GetEmissiveTexture() { return ResourceDescriptorHeap[g_emissiveTextureIndex]; }
// 環境の光（9e1c）。g_environmentIntensity が 0 より大きいフレームだけ引く（0 のフレームは、番号 12 と 13 に白の 2D が置いてあり、TextureCube では引けない）
TextureCube GetEnvironmentMap() { return ResourceDescriptorHeap[g_environmentMapIndex]; }
Texture2D GetEnvironmentHarmonics() { return ResourceDescriptorHeap[g_environmentHarmonicsIndex]; }
Texture2D GetMossTexture() { return ResourceDescriptorHeap[g_mossTextureIndex]; }
// MaterialBuffer の g_materialFlags の印（C++ の kMaterialFlag* と同じ値。ShaderConstants.h。9e1）
static const uint MATERIAL_FLAG_UNLIT = 1u;      // 光を当てない（基本色 × テクスチャをそのまま出す）
static const uint MATERIAL_FLAG_NORMAL_MAP = 2u; // 法線マップがある
static const uint MATERIAL_FLAG_ATMOSPHERE_HAZE = 4u; // 透明の物として描くので、自分のシェーダーで霞を掛ける（9e2w の a⑤。AtmosphereHaze.hlsli）
static const uint MATERIAL_FLAG_TRIPLANAR = 8u;   // 絵をワールドの位置で三平面に貼る（岩 R2）
static const uint MATERIAL_FLAG_MOSS = 16u;       // 上向きの面に苔を混ぜる（岩 R2）
static const uint MATERIAL_FLAG_WET = 32u;        // ある高さより下を濡れた色にする（岩 R2）
static const uint MATERIAL_FLAG_MTOON_VRM1 = 64u; // MToon の陰を VRM 1.0 の式で出す（MToonPixel.hlsli。9m8c）
Texture2D GetShadowMap() { return ResourceDescriptorHeap[g_shadowMapIndex]; }
Texture2D GetPostEffectSourceTexture() { return ResourceDescriptorHeap[g_postEffectSourceTextureIndex]; }
Texture2D GetBloomTexture() { return ResourceDescriptorHeap[g_bloomTextureIndex]; }
// 多重サンプル（MSAA）の場面の的を 1 サンプルへ解決する段（MsaaResolvePS と MsaaDepthResolvePS。9aa）は、番号 5 に多重サンプルの色か深度の SRV（TEXTURE2DMS）を
// 置いて、Texture2DMS として引く（サンプルごとに Load で読む。サンプラーでは読めない）。SceneTargetPass が置く
Texture2DMS<float4> GetPostEffectSourceMultisampleTexture() { return ResourceDescriptorHeap[g_postEffectSourceTextureIndex]; }
Texture2DMS<float> GetPostEffectSourceMultisampleDepth() { return ResourceDescriptorHeap[g_postEffectSourceTextureIndex]; }
// Debug の途中の的の窓（DebugTargetViewPS。9e1a）は、番号 5 に写す的の SRV を置く。TEXTURE2D の的は GetPostEffectSourceTexture で、環境のキューブマップ（9e1c）は
// 6 面を並べた TEXTURE2DARRAY の SRV を Texture2DArray として引く（引く関数は DebugTargetViewPS.hlsl の GetDebugTargetCubeFaces。置いた SRV と違う型では引かない）。
// DebugTargetViewPass が置く
// 場面の TLAS のインスタンスのマスク（RaytracingScene が InstanceMask に立て、光線の InstanceInclusionMask と AND になる。C++ の kRaytracingShadowInstanceMask と
// kRaytracingOcclusionInstanceMask（ShaderConstants.h）と同じ値。7c）
static const uint RAYTRACING_INSTANCE_MASK_SHADOW = 0x01;    // 影を落とす物（影線（Shadow.hlsli）が当たる）
static const uint RAYTRACING_INSTANCE_MASK_OCCLUSION = 0x02; // 不透明の列の全部の物（遮蔽（AO）の光線（AmbientOcclusionLib.hlsl）が当たる。7c-2）
RaytracingAccelerationStructure GetSceneAccelerationStructure() { return ResourceDescriptorHeap[g_sceneAccelerationStructureIndex]; }
ByteAddressBuffer GetRaytracingGeometryTable() { return ResourceDescriptorHeap[g_raytracingGeometryTableIndex]; }

// メッシュシェーダーが引く物の「無い」の印と、メッシュレット 1 つの上限（C++ の kMeshletNoBuffer、kMeshletMaxVertices、kMeshletMaxTriangles と同じ値にする。正本は
// Graphics/Meshlets.h で、ShaderConstants.h の static_assert が合わせる）
static const uint MESHLET_NO_BUFFER = 0xFFFFFFFF;
static const uint MESHLET_MAX_VERTICES = 64;
static const uint MESHLET_MAX_TRIANGLES = 126;
// g_meshletCullFlags の印（C++ の kMeshletCullFrustum、kMeshletCullCone。ShaderConstants.h）
static const uint MESHLET_CULL_FRUSTUM = 1;
static const uint MESHLET_CULL_CONE = 2;

// メッシュシェーダーが引く物（7b）。OutlinePass がメッシュシェーダーで描く要求ごとに 1 回書き、OutlineMS と OutlineSkinnedMS だけが読む（ルートシグネチャの
// visibility は ALL。MESH にすると、メッシュシェーダーの無い GPU でルートシグネチャを作れない）。番号は GpuDescriptorHeap の枡の番号で、Meshlet.hlsli の Load* が
// ResourceDescriptorHeap[番号] の ByteAddressBuffer で読む
cbuffer MeshletBuffer : register(b10)
{
    uint g_meshletVertexBufferIndex;     // 頂点バッファ（32 バイトの VertexPositionNormalTexture の並び）の生の SRV の枡の番号
    uint g_meshletOutlineScaleIndex;     // 頂点ごとの輪郭線の倍率（float の並び）の生の SRV（倍率を持たない Mesh は MESHLET_NO_BUFFER で、1.0 を読む）
    uint g_meshletOutlineNormalIndex;    // 輪郭線の平均した法線（16 バイトの VertexOutlineNormal の並び）の生の SRV
    uint g_meshletTableIndex;            // メッシュレットのバッファ（[メッシュレットの表 | 頂点の番号 | 三角形 | 境界]）の生の SRV
    uint g_meshletVertexIndexOffset;     // メッシュレットのバッファの中の、頂点の番号の表の頭（バイト）
    uint g_meshletTriangleOffset;        // メッシュレットのバッファの中の、三角形の表の頭（バイト）
    uint g_meshletFirst;                 // 描くサブメッシュの最初のメッシュレットの番号（SV_GroupID に足す）
    uint g_meshletCount;                 // 描くサブメッシュのメッシュレットの数
    uint g_meshletSkinWeightIndex;       // スキンの重み（24 バイトの VertexSkinWeights の並び）の生の SRV（スキンの版だけが読む）
    uint g_meshletMorphOffsetIndex;      // 頂点モーフの差分を写した UploadRing の生の SRV（差分の無い物は MESHLET_NO_BUFFER で、0 を読む）
    uint g_meshletMorphOffsetByteOffset; // リングの頭からの、差分の列の位置（バイト）
    uint g_meshletMorphOffsetByteSize;   // 差分の列の大きさ（バイト。頂点の数 × 12。Meshlet.hlsli はこの外を 0 にする。差分の無い物は 0）
    uint g_meshletBoundsOffset;          // メッシュレットのバッファの中の、境界の表（32 バイトの MeshletBounds の並び）の頭（バイト。DOD-2 の ⑩）
    uint g_meshletCullFlags;             // 増幅シェーダーが塊を捨てる試し（MESHLET_CULL_*。0 なら全部の塊を描く）
    uint g_meshletOcclusionIndex;        // 遮蔽の試しの値（ModelMeshlet.hlsli の MeshletOcclusion）の、リング（物の表と同じバッファ）の頭からの位置（DOD-2 の ⑪。MESHLET_NO_BUFFER なら試さない）
    uint g_meshletDebugOffset;           // Debug の塊（ModelMeshlet.hlsli の MeshletDebug。数え札と止めた視点）の、リングの頭からの位置（DOD-2 の ⑫b。無いときは MESHLET_NO_BUFFER）
};

SamplerState g_LinearWrapSampler : register(s0);
SamplerState g_LinearClampSampler : register(s1);
SamplerComparisonState g_ShadowComparisonSampler : register(s2);

#endif // ENGINE_COMMON_HLSLI
