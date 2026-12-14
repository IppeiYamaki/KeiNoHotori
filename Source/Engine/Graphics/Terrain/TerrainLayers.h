#pragma once

#include <array>
#include <cstdint>
#include <memory>

#include "Engine/Graphics/Material.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"

// 地形の層（表面の材質の塗り分け）の値の決まり（9 の段の 9e2n の a②。GPU の命令を出さない値）。地形の Component（層と重みを持つ）と、
// シェーダー（EngineAssets/Shaders/TerrainPixel.hlsli）が、同じ決まりで読む。
// - 層: kTerrainMaxLayerCount（8）まで。層ごとに、絵 3 枚（基本色、法線、詰めた絵 = R 遮蔽・G 粗さ・B 高さ）と、絵 1 枚ぶんの大きさ、高さの混ぜの強さ、
//   三平面で貼るかを持つ（TerrainLayerDesc）。絵は無くてもよい（基本色と粗さの値だけの層になる）。
// - 重み: 1 枡 1 画素の RGBA8 が 2 枚（1 枚目の R・G・B・A が層 0〜3、2 枚目が層 4〜7）。画素ごとに、重みの大きい kTerrainBlendLayerCount（4）層を混ぜる。
// - GPU の層のバッファ: TerrainLayerGpuValues（48 バイト）が kTerrainMaxLayerCount 個（使わない層は 0 で埋める）。
// - 地形の Material の自由欄（g_custom）: 地形 1 つぶんの値（MakeTerrainCustomParameters）。地形のシェーダーの Material の自由欄は、Engine（地形の Component）が書く。

namespace Engine {
    class Texture;

    /// @brief 層の数の最大（重みの絵 2 枚 × 4 成分）。シェーダーの TERRAIN_MAX_LAYER_COUNT と同じ。
    inline constexpr std::uint32_t kTerrainMaxLayerCount = 8;

    /// @brief 重みの絵の数。
    inline constexpr std::uint32_t kTerrainWeightMapCount = 2;

    /// @brief 重みの絵 1 枚が持つ層の数（R・G・B・A）。
    inline constexpr std::uint32_t kTerrainLayersPerWeightMap = 4;
    static_assert(kTerrainWeightMapCount * kTerrainLayersPerWeightMap == kTerrainMaxLayerCount, "the weight maps must hold every layer.");

    /// @brief 1 つの画素で混ぜる層の数の最大（重みの大きい順に選ぶ）。シェーダーの TERRAIN_BLEND_LAYER_COUNT と同じ。
    inline constexpr std::uint32_t kTerrainBlendLayerCount = 4;

    /// @brief 絵 1 枚ぶんの大きさ（TerrainLayerDesc::m_tileSize）の最小（m）。
    inline constexpr float kTerrainMinLayerTileSize = 0.01f;

    /// @brief 絵 1 枚ぶんの大きさ（TerrainLayerDesc::m_tileSize）の最大（m）。
    inline constexpr float kTerrainMaxLayerTileSize = 4096.0f;

    /// @brief 法線マップの強さ（TerrainLayerDesc::m_normalStrength）の最大。
    inline constexpr float kTerrainMaxLayerNormalStrength = 8.0f;

    /// @brief GPU の層の値の印: 基本色の絵がある（TerrainLayerGpuValues::m_flags。シェーダーの TERRAIN_LAYER_FLAG_* と同じ値）。
    inline constexpr std::uint32_t kTerrainLayerFlagBaseColorTexture = 1u << 0;

    /// @brief GPU の層の値の印: 法線マップがある。
    inline constexpr std::uint32_t kTerrainLayerFlagNormalTexture = 1u << 1;

    /// @brief GPU の層の値の印: 詰めた絵（遮蔽・粗さ・高さ）がある。
    inline constexpr std::uint32_t kTerrainLayerFlagSurfaceTexture = 1u << 2;

    /// @brief GPU の層の値の印: 三平面で貼る。
    inline constexpr std::uint32_t kTerrainLayerFlagTriplanar = 1u << 3;

    /// @brief 地形の層 1 つ（TerrainComponent::SetLayer に渡す）。
    /// @note  絵は、どれも無くてよい（nullptr か、作られていない Texture）。基本色の絵は色の絵（TextureColorSpace::Color）、法線マップと詰めた絵はデータの絵
    ///        （TextureColorSpace::Data）で読み込む。絵は、絵 1 枚ぶんの大きさ（m_tileSize）ごとに繰り返す（ワールドの xz。三平面の層は、面の向きで
    ///        xz・zy・xy の 3 つを混ぜる）。
    struct TerrainLayerDesc final {
        std::shared_ptr<Texture> m_baseColorTexture;     ///< 基本色の絵（色の絵。無ければ m_baseColor だけ）
        std::shared_ptr<Texture> m_normalTexture;        ///< 法線マップ（データの絵。緑が上。glTF の決まり。無ければ平ら）
        std::shared_ptr<Texture> m_surfaceTexture;       ///< 詰めた絵（データの絵。R 遮蔽、G 粗さ、B 高さ。無ければ、遮蔽 1、粗さ m_roughness、高さ 0.5）
        Vector3 m_baseColor = Vector3(1.0f, 1.0f, 1.0f); ///< 基本色（見た目の色。0〜1。基本色の絵があれば掛ける）
        float m_tileSize = 4.0f;                         ///< 絵 1 枚ぶんの大きさ（m。kTerrainMinLayerTileSize〜kTerrainMaxLayerTileSize）
        float m_normalStrength = 1.0f;                   ///< 法線マップの強さ（0〜kTerrainMaxLayerNormalStrength）
        float m_roughness = 1.0f;                        ///< 粗さ（0〜1。詰めた絵があれば、その G に掛ける）
        float m_metallic = 0.0f;                         ///< 金属（0〜1）
        float m_heightBlend = 0.5f;                      ///< 高さの混ぜの強さ（0〜1。0 なら重みだけで混ぜる。大きいほど、詰めた絵の高さの高い所が、隣の層の上に出る）
        bool m_isTriplanar = false;                      ///< 三平面で貼るか（崖の岩など。斜面で絵が伸びない。読む絵が増えるので、要る層だけ）
    };

    /// @brief GPU の層の値（層のバッファの 1 要素。48 バイト。シェーダーの TerrainLayerValues と同じ並び）。
    struct TerrainLayerGpuValues final {
        std::array<float, 3> m_baseColor{};        ///< 基本色（線形の色）
        float m_uvScale = 0.0f;                    ///< 1 ÷ 絵 1 枚ぶんの大きさ（ワールドの長さに掛けると UV）
        std::uint32_t m_baseColorTextureIndex = 0; ///< 基本色の絵の SRV の枡の番号（印が立っているときだけ読む）
        std::uint32_t m_normalTextureIndex = 0;    ///< 法線マップの SRV の枡の番号（同じ）
        std::uint32_t m_surfaceTextureIndex = 0;   ///< 詰めた絵の SRV の枡の番号（同じ）
        std::uint32_t m_flags = 0;                 ///< kTerrainLayerFlag* の OR
        float m_normalScale = 0.0f;                ///< 法線マップの強さ
        float m_roughness = 0.0f;                  ///< 粗さ
        float m_metallic = 0.0f;                   ///< 金属
        float m_heightBlend = 0.0f;                ///< 高さの混ぜの強さ
    };
    static_assert(sizeof(TerrainLayerGpuValues) == 48 && alignof(TerrainLayerGpuValues) == 4, "TerrainLayerGpuValues must match TerrainLayerValues in TerrainPixel.hlsli.");

    /// @brief 層の値を、範囲に収めた GPU の値にする（色は線形に直す。FW12-COL-001。NaN と無限は、その欄の既定の値にする）。
    /// @note  絵は、作られている物（Texture::IsCreated）だけを使い、印を立てる。
    [[nodiscard]] TerrainLayerGpuValues MakeTerrainLayerGpuValues(const TerrainLayerDesc& layer);

    /// @brief 地形 1 つぶんの、シェーダーに渡す値（地形の Material の自由欄に書く）。
    struct TerrainSurfaceParameters final {
        std::uint32_t m_layerBufferSrvIndex = 0;                                   ///< 層のバッファの SRV の枡の番号
        std::array<std::uint32_t, kTerrainWeightMapCount> m_weightMapSrvIndices{}; ///< 重みの絵の SRV の枡の番号（層の数が 4 以下なら、2 枚目は読まれない）
        std::uint32_t m_overlaySrvIndex = 0;                                       ///< 重ね表示の絵の SRV の枡の番号（重ね表示の濃さが 0 なら読まれない）
        std::uint32_t m_layerCount = 0;                                            ///< 層の数（0 なら層を使わず、Material の PBR の欄で描く）
        float m_overlayStrength = 0.0f;                                            ///< 重ね表示の全体の濃さ（0〜1）
        float m_detailDistance = 0.0f;                                             ///< 高さの混ぜと三平面を切る距離（m。視点からこれより遠い画素は、軽い形で貼る。0 なら切らない）
        float m_wetness = 0.0f;                                                    ///< 濡れ（0〜1。層を混ぜた表面の色を暗くし、粗さを下げる）
        float m_snow = 0.0f;                                                       ///< 雪の白さ（0〜1。上を向いた面ほど白くなる）
        float m_colorVariation = 0.0f;                                             ///< 遠景の色むらの強さ（0〜1。0 なら出さない。9e2n の続きの R3）
        float m_colorVariationSize = 0.0f;                                         ///< 遠景の色むらの大きさ（m。0 以上）
        float m_grain = 0.0f;                                                      ///< 近景の粒の強さ（0〜1。0 なら出さない。R3）
        float m_grainSize = 0.0f;                                                  ///< 近景の粒の大きさ（m。0 以上）
        std::uint32_t m_wetnessMapSrvIndex = 0;                                    ///< 濡れの絵の SRV の枡の番号（0 なら読まれない。濡れの仕組みの wt1）
        float m_wetnessDryOffset = 0.0f;                                           ///< 濡れの絵の値から引く、乾いた分（0〜1。濡れの仕組みの wt1）
    };

    /// @brief 地形 1 つぶんの値を、Material の自由欄（g_custom）の並びにする（番号と数は float で持つ。2^24 より小さい整数は float で正確に表せる）。
    /// @note  並び: [0] = (層のバッファ, 重みの絵 0, 重みの絵 1, 重ね表示の絵) の SRV の枡の番号、[1] = (層の数, 重ね表示の濃さ, 切る距離, 0)、
    ///        [2] = (濡れ, 雪, 遠景の色むらの強さ, 近景の粒の強さ)、[3] = (色むらの大きさ, 粒の大きさ, 濡れの絵の乾いた分, 0)。[1].w = 濡れの絵の SRV の枡の番号
    ///        （濡れの仕組みの wt1）。層の数は kTerrainMaxLayerCount まで、濃さと濡れと雪と色むらと粒の強さと乾いた分は 0〜1、距離と大きさは 0 以上に収める
    ///        （NaN と無限は 0）。
    ///        シェーダーの TerrainPixel.hlsli が同じ並びで読む。
    [[nodiscard]] std::array<Vector4, kMaterialCustomParameterCount> MakeTerrainCustomParameters(const TerrainSurfaceParameters& parameters);

    /// @brief 地形の濡れの絵の R の 1 あたりの段（濡れの仕組みの wt1）。絵の値は「濡れ + 乾いた分」を R / kTerrainWetnessLevelsPerUnit で持ち（0〜255 で 0〜2.125）、
    ///        シェーダーの TerrainPixel.hlsli が saturate(R / 段 − 乾いた分) で読む（乾くのに毎フレーム絵を書き直さない）。乾いた分が 1 に着いたら、地形の Component が
    ///        全部の画素から 1（この段）を引いて、乾いた分を 0 に戻す。シェーダーの TERRAIN_WETNESS_LEVELS_PER_UNIT と同じ値。
    inline constexpr float kTerrainWetnessLevelsPerUnit = 120.0f;
} // namespace Engine
