#pragma once

#include <array>
#include <cstdint>
#include <span>

#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief 影の枠を光に配った結果（AllocatePunctualShadows が書く。9e5b）。
    struct PunctualShadowAllocation {
        PunctualShadows m_shadows;                                               ///< 枠ごとの行列（PunctualShadowPass が描く）
        std::array<PunctualShadowRecord, kMaxPunctualShadowRecords> m_records{}; ///< シェーダーが読む記録（0〜15 は枠ごと、16 からは模様だけのスポット。m_recordCount 個を写す）
        std::uint32_t m_recordCount = 0;                                         ///< リングへ写す記録の数（模様だけの光が無ければ枠の数、あれば kMaxPunctualShadowTiles + 模様だけの光の数）
        std::uint32_t m_unassignedLightCount = 0;                                ///< 影を落とす印があるのに、枠が足りなくて影なしにした光の数（RenderSystem が Warn を 1 回出す）
        std::uint32_t m_unassignedCookieCount = 0;                               ///< 模様のあるスポットのうち、模様だけの記録が足りなくて模様なしにした光の数（Warn を 1 回。b④）
    };

    /// @brief スポットの影の、ワールド → 光のクリップ空間の行列（透視投影。外側の角度に少しの余裕を足した視野で、近い面は範囲の 1/100（2 cm〜0.5 m）、遠い面は範囲）。
    /// @param light スポット（m_spotCosOuter が −1 より大きい光）。向きは長さが 0 でないこと（0 なら下向きにする）。
    [[nodiscard]] Matrix MakeSpotShadowViewProjection(const PunctualLightData& light);

    /// @brief スポットの影の視野（全角。ラジアン）。外側の角度に余裕を足し、1 度〜170 度に収める。
    [[nodiscard]] float ComputeSpotShadowFieldOfView(float spotCosOuter);

    /// @brief 点光源の面の視野（全角。ラジアン）。90 度に、枠の縁の 4 テクセルの余裕を足した物（面の継ぎ目で隣の面へはみ出さない）。
    [[nodiscard]] float ComputePointShadowFieldOfView();

    /// @brief 点光源の面 face（0〜5。+X、−X、+Y、−Y、+Z、−Z の順。シェーダーの面の選び方と同じ順）の、ワールド → 光のクリップ空間の行列（近い面・遠い面はスポットと同じ）。
    [[nodiscard]] Matrix MakePointShadowViewProjection(const PunctualLightData& light, std::uint32_t face);

    /// @brief 見えている光のうち、影を落とす印のある光に、影の絵の枠を配る（9e5b。スポットは 1 枠、点光源は続いた 6 枠で、光の記録の影の番号は最初の枠）。
    ///        枠が足りない光は飛ばし（m_unassignedLightCount に数える）、後の小さな光に残りを配る。
    ///        模様（PunctualLightData::m_cookieTextureIndex）のあるスポットには、光の記録に模様の番号と行列の記録の番号を書く。影の枠をもらったスポットは、
    ///        その枠の記録を使う。もらわなかったスポットは、枠の後ろに行列だけの記録をもらう（画面での大きさの順に 16 個まで。b④）。
    /// @param lights 場面の光の列（RenderFrame::m_punctualLights）。
    /// @param sourceIndices 見えている光ごとの、lights の中の番号（VisiblePunctualLights::m_sourceIndices。records と同じ並び）。
    /// @param cameraPosition 視点のカメラの位置（画面での大きさ「範囲 ÷ カメラからの距離」の大きい順に配る。同じなら登録の順）。
    /// @param records 見えている光の記録。枠をもらえた光の m_shadowIndex に枠の番号を書く（ほかは kPunctualShadowNone のまま）。
    /// @param out 結果（前の中身は消す）。
    void AllocatePunctualShadows(std::span<const PunctualLightData> lights, std::span<const std::uint32_t> sourceIndices, const Vector3& cameraPosition,
        std::span<PunctualLightRecord> records, PunctualShadowAllocation& out);
} // namespace Engine
