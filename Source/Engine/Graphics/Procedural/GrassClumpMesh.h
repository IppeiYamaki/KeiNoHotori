#pragma once

#include <cstdint>
#include <optional>

#include "Engine/Graphics/Procedural/TreeGenerator.h"

namespace Engine {
    /// @brief 草の株の形の決め（9 の段の 9e2n の b④。細い葉を 3〜7 枚）。
    struct GrassClumpDesc final {
        std::uint32_t m_minBlades = 3;  ///< 葉の枚数の最小（1 以上）
        std::uint32_t m_maxBlades = 7;  ///< 葉の枚数の最大（最小以上、32 以下）
        float m_radius = 0.12f;         ///< 株の広がり（m。葉の根元が置かれる円の半径。0 以上）
        float m_minHeight = 0.25f;      ///< 葉の高さの最小（m。0 より大きい）
        float m_maxHeight = 0.6f;       ///< 葉の高さの最大（m。最小以上）
        float m_width = 0.025f;         ///< 葉の根元の幅（m。0 より大きい。先へ向かって細くなり、先で 0）
        float m_bend = 0.35f;           ///< 先の倒れ（高さに対する横のずれの割合。0〜2。葉ごとに 0.5〜1.5 倍にゆらぐ）
        std::uint32_t m_segments = 4;   ///< 1 枚の葉の節の数（2〜8。先は 1 点に閉じる）
    };

    /// @brief 草の株の形を作る（手続き。同じ決めと種なら同じ形。D3D12 に触れないので、どのスレッドから呼んでもよい）。
    /// @return 決めが範囲の外（枚数、高さ、幅、倒れ、節の数、有限でない値）なら Error を出して std::nullopt
    /// @note  頂点は木と同じ形（TreeVertex。種類は葉）。どの頂点も「育ちきって枯れない」（t0 = t1 = 0、枯れる年齢 = kTreeNeverDies）。
    ///        中心は葉の真ん中の線の上、ずれは幅の向き、縮む先は葉の根元。葉のはためきの重みは、根元 0 から先 1（草の揺れはこの重みで曲げる）。
    ///        陰は根元 0.55 から先 1。UV は u が幅（左 0、右 1、先 0.5）、v が高さ（根元 1、先 0。絵の上が先）。
    ///        添字は全部「板のうち年齢 1 でも生きている物」の区画（m_cardIndexCount = m_cardAliveIndexCount）。表は葉の面の向き（両面で描く見込み）。
    [[nodiscard]] std::optional<TreeMeshLod> TryGenerateGrassClump(const GrassClumpDesc& desc, std::uint32_t seed);
} // namespace Engine
