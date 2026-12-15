#pragma once

#if ENGINE_DEBUG_TOOLS

#include <cstddef>
#include <cstdint>

#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    /// @brief パストレースの帯の「出す物」（PathTraceCS が蓄積に足す値。計画の問 T10）。絵のほかは、1 回目の当たりの値をラスターの材質の表示（MaterialDebugView）と
    ///        同じ式で出し、その視点のポストエフェクトを外す（RenderSystem の prepareViewFrame）。値は PathTrace.hlsli の PATH_TRACE_OUTPUT_* と同じ。
    enum class PathTraceOutput : std::uint32_t {
        Image = 0,    ///< 絵（PT3: 経路。太陽・点・スポットの次イベント推定（影のレイ）+ 照り返し + 環境の光 + 発光。外れたカメラのレイは空か消す色。計画の問 T28）
        BaseColor,    ///< 基本色（テクスチャ × 基本色。線形）
        Normal,       ///< 法線（法線マップを当てた後のワールドの向き × 0.5 + 0.5 を SrgbToLinear。Pbr の裏の面は裏返す）
        VertexNormal, ///< 頂点の法線（法線マップの前。同じ式）
        Emissive,     ///< 発光（線形。Lit と Toon の発光も出す（ラスターの表示は黒））
        Metallic,     ///< 金属（灰色。SrgbToLinear）
        Roughness,    ///< 粗さ（灰色。SrgbToLinear）
        /// 光だけ（影なし）: 基本色を灰色 0.5 にし、発光を足さず、影のレイを飛ばさない直接光（ラスターの「光だけ」（MaterialDebugView::LightingOnly）の形。
        /// 影なしのラスターと数で比べる。絵と同じにポストエフェクトを掛ける。計画の問 T20・T22）
        LightingOnlyNoShadow,
        Count,
    };

    /// @brief 値を出す「出す物」か（絵でない。ポストエフェクトを外す）。
    [[nodiscard]] constexpr bool IsPathTraceValueOutput(PathTraceOutput output) { return output != PathTraceOutput::Image && output != PathTraceOutput::LightingOnlyNoShadow; }

    /// @brief パストレースの帯の「環境の引き方」（絵の経路が、空から作る環境の光をどう数えるか。PT4。計画の問 T32）。値は PathTrace.hlsli の PATH_TRACE_ENVIRONMENT_* と同じ。
    /// @note  3 つとも期待値は同じで、ノイズだけが違う（済みの条件「次イベント推定だけ・BSDF だけ・MIS の 3 つの平均が許容差で一致する」の比べに使う）。
    ///        環境の光が off（環境光の色の一様な空）のフレームは、どれでも BSDF のレイだけで数える（計画の問 T30）。
    enum class PathTraceEnvironmentSampling : std::uint32_t {
        Mis = 0,       ///< 環境の次イベント推定（累積和で向きを引き、影のレイ）と BSDF のレイを、2 乗の重みで混ぜる（既定）
        NextEventOnly, ///< 環境の次イベント推定だけ（BSDF のレイが外れても環境を足さない）
        BsdfOnly,      ///< BSDF のレイが外れたときだけ（PT3 と同じ）
        Count,
    };

    /// @brief パストレースの計算の定数（EngineAssets/Shaders/PathTrace.hlsli の PathTraceBuffer（b13）と同じ並び。PathTracePass の計算のルートシグネチャのルート CBV で、
    ///        PathTraceCS が読む。PT0〜）。描画の表（ShaderConstants.h の b0〜b10）とは別のルートシグネチャなので、ここに置く（R が触る ShaderConstants.h と分ける。計画の問 T8）。
    ///        どちらかを変えたら、同じコミットでもう一方も直す（DX11-CB-001）。
    struct alignas(16) PathTraceCB {
        Matrix g_ptInverseView;                     ///< ビュー → ワールド（カメラのレイの原点と向きを、ワールドへ移す）
        Matrix g_ptInverseProjection;               ///< クリップ空間 → ビュー（射影の逆とビューの逆は別々に持つ。まとめて逆にすると、遠い面ほど float の桁が落ちる）
        std::uint32_t g_ptWidth = 0;                ///< 蓄積の大きさ（画素。その視点の出力と同じ）
        std::uint32_t g_ptHeight = 0;
        std::uint32_t g_ptSampleIndex = 0;          ///< このフレームに足すサンプルの番号（0 なら、前の中身を読まずに上書きする = リセット）
        std::uint32_t g_ptAccumulationUavIndex = 0; ///< 蓄積（RWStructuredBuffer<float4>。RGB の和と、w にサンプルの数）の UAV の枡の番号
        std::uint32_t g_ptSceneIndex = 0;           ///< 場面の TLAS の SRV の枡の番号（RaytracingSceneViews。PT1）
        std::uint32_t g_ptGeometryTableIndex = 0;   ///< 幾何の表（RaytracingGeometryEntry の 32 バイトの並び。m_pad が材質の表の番号）の SRV の枡の番号
        std::uint32_t g_ptUploadRingIndex = 0;      ///< アップロードのリング全体の生の SRV の枡の番号（材質の表と光の表とエネルギーの表を読む）
        std::uint32_t g_ptMaterialTableOffset = 0;  ///< 材質の表（PathTraceMaterial の並び）の、リングの頭からのバイトの位置
        std::uint32_t g_ptOutput = 0;               ///< 出す物（PathTraceOutput）
        std::uint32_t g_ptMaterialCount = 0;        ///< 材質の表の行の数（番号が外れた行を読まないため）
        std::uint32_t g_ptLightCount = 0;           ///< 光の表（PunctualLightRecord の並び。色は × π。PT2）の行の数
        std::uint32_t g_ptLightTableOffset = 0;     ///< 光の表の、リングの頭からのバイトの位置
        Vector3 g_ptBackground;                     ///< 外れたレイの色（空の無い視点のカメラのレイ。線形。その視点の消す色）
        std::uint32_t g_ptSkyEnabled = 0;           ///< 1 ならカメラのレイが外れたら空の式（b7 の SkyCB）を読む（その視点の空が on。PT3。計画の問 T23）
        Vector3 g_ptSunToLight;                     ///< 太陽（平行光源）への向き（長さ 1。光の進む向きの逆。PT2）
        std::uint32_t g_ptMaxBounceCount = 0;       ///< 反射の上限（1〜。絵の経路が BSDF で向きを引く回数。PT3。計画の問 T26）
        Vector3 g_ptSunIrradiance;                  ///< 太陽の色 × 強さ × π（光に正対した面の照度。ラスターの g_lightColor の π 倍。計画の問 T17）
        std::uint32_t g_ptEnergyTableOffset = 0;    ///< エネルギーの表（PathTraceEnergyTable）の、リングの頭からのバイトの位置（PT3）
        Vector3 g_ptAmbientColor;                   ///< 環境光の色（ラスターの g_ambientColor。環境の光が off のフレームの一様な空。PT3。計画の問 T24）
        float g_ptEnvironmentIntensity = 0.0f;      ///< 空から作る環境の光の強さ（0 なら off で、環境光の色を使う。ラスターの g_environmentIntensity）
        std::uint32_t g_ptEnvironmentMapIndex = 0;  ///< 環境のキューブマップの SRV の枡の番号（強さが 0 のフレームは読まない）
        std::uint32_t g_ptWetnessTableOffset = 0;   ///< 幾何ごとの濡れの表（float4 × 幾何の数。濡れ・吸い込み・濡れの粗さ・くぼみの水）の、リングの頭からのバイトの位置（濡れの仕組みの wt5）
        std::uint32_t g_ptWetnessCount = 0;         ///< 幾何ごとの濡れの表の行の数（0 なら読まない。濡れの仕組みの wt5）
        std::uint32_t g_ptEnvironmentTableIndex = 0; ///< 環境の累積和（PathTraceEnvironmentTableCS が書く float の並び）の SRV の枡の番号（PT4。計画の問 T29）
        std::uint32_t g_ptEnvironmentSampling = 0;   ///< 環境の引き方（PathTraceEnvironmentSampling。PT4。計画の問 T32）
        std::uint32_t g_ptLightAliasOffset = 0;      ///< 点とスポットの別名の表（PathTraceLightAlias の並び。光の表と同じ数）の、リングの頭からのバイトの位置（PT4。計画の問 T31）
        std::uint32_t g_ptEnvironmentTableEnabled = 0; ///< 1 なら環境の累積和がある（環境の光が on で、表を作れた。0 なら環境は BSDF のレイだけ。PT4。計画の問 T30）
        std::uint32_t g_ptPad3 = 0;
    };
    static_assert(sizeof(PathTraceCB) == 272 && offsetof(PathTraceCB, g_ptWidth) == 128 && offsetof(PathTraceCB, g_ptSceneIndex) == 144 &&
            offsetof(PathTraceCB, g_ptOutput) == 160 && offsetof(PathTraceCB, g_ptBackground) == 176 && offsetof(PathTraceCB, g_ptSunToLight) == 192 &&
            offsetof(PathTraceCB, g_ptSunIrradiance) == 208 && offsetof(PathTraceCB, g_ptAmbientColor) == 224 && offsetof(PathTraceCB, g_ptEnvironmentMapIndex) == 240 &&
            offsetof(PathTraceCB, g_ptEnvironmentSampling) == 256,
        "PathTrace.hlsli's PathTraceBuffer must be updated together.");

    /// @brief パストレースの平均を書く全画面の三角形の定数（PathTraceResolvePS.hlsl の PathTraceResolveBuffer（b6）と同じ並び。PT0）。
    ///        描画のルートシグネチャの b6（ポストエフェクトの定数の欄）を借りる（PostEffectPass は、後で自分の定数を置き直す）。
    struct alignas(16) PathTraceResolveCB {
        std::uint32_t g_ptResolveAccumulationIndex = 0; ///< 蓄積（StructuredBuffer<float4>）の SRV の枡の番号
        std::uint32_t g_ptResolveWidth = 0;             ///< 蓄積の幅（画素。行の頭の番号を出す）
        std::uint32_t g_ptResolvePad0 = 0;
        std::uint32_t g_ptResolvePad1 = 0;
    };
    static_assert(sizeof(PathTraceResolveCB) == 16, "PathTraceResolvePS.hlsl's PathTraceResolveBuffer must be updated together.");

    /// @brief 材質の表の材質の形（PathTraceMaterial::m_kind。PathTraceScene.hlsli の PATH_TRACE_MATERIAL_KIND_* と同じ値。計画の「材質の写し方」）。
    enum class PathTraceMaterialKind : std::uint32_t {
        Pbr = 0,     ///< 金属と粗さの材質（Material::IsPbrShading。法線マップ・金属と粗さ・発光の絵・岩肌を読む）
        Diffuse = 1, ///< 拡散だけ（Lit、Toon、Game のシェーダー、地形。基本色と発光だけ）
    };

    /// @brief 材質の表の印（PathTraceMaterial::m_flags。PathTraceScene.hlsli の PATH_TRACE_MATERIAL_FLAG_* と同じ値）。
    inline constexpr std::uint32_t kPathTraceMaterialFlagUnlit = 1u << 0;             ///< 光を当てない（Material::IsUnlit。基本色 × 絵をそのまま返し、経路を終える）
    inline constexpr std::uint32_t kPathTraceMaterialFlagNormalMap = 1u << 1;         ///< 中身のある法線マップがある（Pbr だけ）
    inline constexpr std::uint32_t kPathTraceMaterialFlagDoubleSided = 1u << 2;       ///< 裏の面にも当たる（Material::IsDoubleSided。無ければ、ラスターが裏を消すのと同じに裏の面を通り抜ける）
    inline constexpr std::uint32_t kPathTraceMaterialFlagTriplanar = 1u << 3;         ///< 絵をワールドの位置で三平面に貼る（MaterialCB の印と同じ番号。岩 R2）
    inline constexpr std::uint32_t kPathTraceMaterialFlagMoss = 1u << 4;              ///< 上向きの面に苔を混ぜる
    inline constexpr std::uint32_t kPathTraceMaterialFlagWet = 1u << 5;               ///< ある高さより下を濡れた色にする
    inline constexpr std::uint32_t kPathTraceMaterialFlagEmissionAlphaMask = 1u << 6; ///< Lit と Toon の発光の強さに、基本色の絵のアルファを掛ける（EmissionMask::BaseColorAlpha）

    /// @brief パストレースの材質の表の 1 行（Material ごとに 1 行。RaytracingScene がパストレースのフレームだけアップロードのリングに書き、PathTraceCS が
    ///        リング全体の生の SRV からバイトの位置で読む。PathTraceScene.hlsli の PATH_TRACE_MATERIAL_* の位置と同じ並び。どちらかを変えたら、同じコミットで
    ///        もう一方も直す。PT1）。色は線形（ToShaderColor）。テクスチャの番号は線形の SRV（無ければ 1×1 の白）。
    struct PathTraceMaterial {
        std::uint32_t m_kind = 0;                          ///< PathTraceMaterialKind
        std::uint32_t m_flags = 0;                         ///< kPathTraceMaterialFlag*
        std::uint32_t m_baseColorTextureIndex = 0;
        std::uint32_t m_normalTextureIndex = 0;
        std::uint32_t m_metallicRoughnessTextureIndex = 0;
        std::uint32_t m_emissiveTextureIndex = 0;
        std::uint32_t m_mossTextureIndex = 0;
        float m_alphaCutoff = 0.0f;                        ///< 切り抜きの境目（Cutout の Material だけ。ほかは 0）
        Vector4 m_baseColor;                               ///< 基本色（線形。A はアルファ）
        Vector3 m_emissive;                                ///< Pbr: 発光の色 × 強さ。Lit と Toon: x に強さ（基本色 × 絵 × 強さで出す）
        float m_normalScale = 1.0f;
        float m_metallic = 0.0f;
        float m_roughness = 1.0f;
        float m_triplanarTileSize = 0.0f;                  ///< 三平面の絵 1 枚の大きさ（m。印の無い Material は 0）
        float m_mossAmount = 0.0f;
        Vector3 m_mossColor;                               ///< 苔の色（線形）
        float m_mossRoughness = 0.0f;
        float m_mossUpStart = 0.0f;
        float m_mossUpFull = 0.0f;
        float m_mossNoiseScale = 1.0f;
        float m_mossNoiseStrength = 0.0f;
        float m_wetBelowY = 0.0f;
        float m_wetFade = 1.0f;
        float m_pad0 = 0.0f;
        float m_pad1 = 0.0f;
    };
    static_assert(sizeof(PathTraceMaterial) == 128 && offsetof(PathTraceMaterial, m_baseColor) == 32 && offsetof(PathTraceMaterial, m_emissive) == 48 &&
            offsetof(PathTraceMaterial, m_metallic) == 64 && offsetof(PathTraceMaterial, m_mossColor) == 80 && offsetof(PathTraceMaterial, m_mossUpStart) == 96 &&
            offsetof(PathTraceMaterial, m_wetBelowY) == 112,
        "PathTraceScene.hlsli's PATH_TRACE_MATERIAL_* offsets must be updated together.");

    /// @brief パストレースの場面の表（RaytracingScene::Build が、パストレースを頼まれたフレームだけ作る。PT1）。
    /// @brief 幾何ごとの濡れの表の 1 行（濡れの仕組みの wt5。問 W5-1 の A'。PathTraceScene.hlsli の LoadPathTraceWetness と同じ並び）。幾何の表（RaytracingGeometryEntry の
    ///        32 バイト。影と遮蔽のレイも読む）は変えず、パストレースの表を作るフレームだけ、材質の表の隣に幾何の数だけ書く。
    struct PathTraceWetness {
        float m_wetness = 0.0f;      ///< 物の濡れ（RenderItem::m_wetness。0〜1）
        float m_porosity = 0.0f;     ///< 材質の吸い込み（MaterialWetnessResponse）
        float m_wetRoughness = 0.0f; ///< 材質の濡れの粗さ
        float m_puddle = 0.0f;       ///< 材質のくぼみの水の強さ（パストレースは遮蔽の絵を持たないので、くぼみの水は出ない。値は写すだけ）
    };
    static_assert(sizeof(PathTraceWetness) == 16, "PathTraceScene.hlsli's LoadPathTraceWetness must be updated together.");

    struct PathTraceSceneTables {
        std::uint32_t m_materialTableOffset = 0; ///< 材質の表の、リングの頭からのバイトの位置
        std::uint32_t m_materialCount = 0;       ///< 材質の表の行の数
        std::uint32_t m_wetnessTableOffset = 0;  ///< 幾何ごとの濡れの表（PathTraceWetness の並び。幾何の表と同じ番号）の、リングの頭からのバイトの位置（濡れの仕組みの wt5）
        std::uint32_t m_wetnessCount = 0;        ///< 幾何ごとの濡れの表の行の数（0 なら無い）
        std::uint64_t m_fingerprint = 0;         ///< 場面の指紋（幾何の表・材質の表・インスタンスの行列とマスク（BLAS の番地は入れない）・スキンの骨の行・モーフの版の
                                                 ///< 64 ビットのハッシュ。変わったらやり直す。計画の問 T14）
    };

    inline constexpr std::uint64_t kPathTraceFingerprintSeed = 0xCBF29CE484222325ull; ///< FNV-1a の 64 ビットの始めの値

    /// @brief 64 ビットの FNV-1a で、バイト列をハッシュに混ぜる（場面の指紋。PT1）。
    /// @param hash  混ぜる前の値（最初は kPathTraceFingerprintSeed）
    /// @param bytes 混ぜるバイト列の頭（size が 0 なら読まない）
    /// @param size  バイトの数
    /// @return 混ぜた後の値
    [[nodiscard]] inline std::uint64_t MixPathTraceFingerprint(std::uint64_t hash, const void* bytes, std::size_t size) {
        const auto* const data = static_cast<const unsigned char*>(bytes);
        for (std::size_t index = 0; index < size; ++index) {
            hash ^= data[index];
            hash *= 0x100000001B3ull;
        }
        return hash;
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
