#pragma once

#include <array>
#include <cstdint>
#include <optional>

#include "Engine/Graphics/MeshPrimitives.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief 岩の形の LOD の段の数。
    inline constexpr std::uint32_t kRockLodCount = 3;
    /// @brief 段ごとの、正二十面体の辺を分ける数（三角形の数は 20 × 分ける数の 2 乗: 2,420 / 720 / 180）。
    inline constexpr std::array<std::uint32_t, kRockLodCount> kRockLodSubdivisions{ 11, 6, 3 };

    /// @brief 岩の形の決め（9 の段の 9e2n の続きの岩 R1。DemoScene の石と、Game が写して置く岩が同じ口を使う）。
    struct RockShapeDesc final {
        std::uint32_t m_seed = 1;                     ///< 種（同じ決めと種なら同じ形。変種ごとに変える）
        Vector3 m_size = Vector3(0.5f, 0.35f, 0.45f); ///< 軸ごとの半径（m。0 より大きく 100 以下。凹凸の前の楕円体の大きさ）
        float m_noiseAmount = 0.18f;                  ///< 凹凸の強さ（半径に対する割合。0〜0.6）
        float m_noiseFrequency = 2.2f;                ///< 凹凸の細かさ（半径 1 の球の上の周波数。0 より大きく 16 以下）
        std::uint32_t m_noiseOctaves = 4;             ///< 凹凸を重ねる回数（1〜6。回ごとに周波数 2 倍・強さ半分）
        std::uint32_t m_cutCount = 3;                 ///< 平らな切り口（割れ面）の数（0〜8）
        float m_cutDepth = 0.22f;                     ///< 切り口の深さ（その向きの広がりに対する割合。0〜0.6。切り口ごとに 0.5〜1 倍にゆらぐ）
        float m_bottomFlatten = 0.35f;                ///< 底を平らにする割合（下の半径に対する割合。0 = 切らない。0〜0.9）
        float m_topFlatten = 0.0f;                    ///< 上を平らにする割合（上の半径に対する割合。0 = 切らない。0〜0.9。平たい大きさと合わせて岩棚にする）
    };

    /// @brief 岩の形を作る（手続き。D3D12 に触れないので、どのスレッドから呼んでもよい）。
    /// @param desc 決め
    /// @param lod  LOD の段（0〜kRockLodCount − 1。0 がいちばん細かい）
    /// @return 決めか段が範囲の外なら、Error を出して std::nullopt
    /// @note  作り方: 正二十面体の辺を kRockLodSubdivisions[lod] に分けて球にし、各点を 3D のノイズ（ProceduralNoise）で外か内へ動かして楕円体の大きさに
    ///        伸ばし、平らな切り口（向きと深さは種から。真下は向かない）と底と上の平らな面へ押し込み、法線を面の向きの和で作り直す。
    ///        ノイズと切り口は段によらず同じなので、どの段も同じ輪郭の近く（段で変わるのは分ける細かさだけ）。中心は原点（底の面は y が負の所）。
    ///        閉じた形で、三角形は外から見て時計回りが表（MeshGeometry の約束）。面積 0 の三角形は入れない。
    ///        UV は上から見た xz（u は +X へ、v は −Z へ 0〜1 の近く。岩肌を三平面で貼るまでの仮。R2）。
    [[nodiscard]] std::optional<MeshGeometry> TryGenerateRockGeometry(const RockShapeDesc& desc, std::uint32_t lod);
} // namespace Engine
