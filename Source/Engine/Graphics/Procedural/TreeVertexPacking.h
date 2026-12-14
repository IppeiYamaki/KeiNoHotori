#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include "Engine/Graphics/Procedural/TreeGenerator.h"

namespace Engine {
    /// @brief 枝の揺れの重みの上限（TreeVertex::m_branchWeight は 0〜2.5。詰めるときに 2.5 で割って 8 ビットにする）。
    inline constexpr float kTreeMaxBranchWeight = 2.5f;

    /// @brief GPU へ送る木の頂点（56 バイト。9e2n の問 8 の A。試作の 104 バイトの TreeVertex を詰めた物。頂点シェーダーが構造化バッファから読んで解く）。
    /// @note  並び（バイト）: 0 中心 float3、12 ずれ half3、18 先の太さの割合 half、20 法線 10:10:10（各 (n × 0.5 + 0.5) × 1023）+ 種類 2 ビット、
    ///        24 縮む先 − 中心 half3、30 色の値 half、32 t0・t1・枯れる年齢・乱数 half4、40 枝の重み ÷ 2.5・位相・葉の重み・陰 unorm8 × 4、
    ///        44 UV float2（樹皮の v は長い枝で 100 を超えるので half にしない）、52 幹の重み half（(高さ ÷ 木の高さ)²。木の高さより上の葉で 1 を超えるので
    ///        unorm8 にしない）、54〜55 空き。
    ///        接ベクトルは持たない（9e1b の法線マップは画素の導関数から作る）。half は IEEE 754 の 16 ビット（最近接の偶数への丸め）。
    struct TreePackedVertex final {
        std::array<float, 3> m_center{};            ///< 0: 中心（年齢 1）
        std::array<std::uint16_t, 3> m_offset{};    ///< 12: ずれ（half）
        std::uint16_t m_tipFraction = 0;            ///< 18: 先の太さの割合（half）
        std::uint32_t m_normalKind = 0;             ///< 20: 法線 10:10:10 と種類 2 ビット
        std::array<std::uint16_t, 3> m_anchorDelta{}; ///< 24: 縮む先 − 中心（half）
        std::uint16_t m_colorValue = 0;             ///< 30: 色の値（half）
        std::array<std::uint16_t, 4> m_life{};      ///< 32: t0、t1、枯れる年齢、乱数（half）
        std::array<std::uint8_t, 4> m_wind{};       ///< 40: 枝の重み ÷ 2.5、位相、葉の重み、陰（unorm8）
        std::array<float, 2> m_texCoord{};          ///< 44: UV
        std::uint16_t m_trunkWeight = 0;            ///< 52: 幹の重み（half）
        std::array<std::uint8_t, 2> m_padding{};    ///< 54: 空き（0）
    };
    static_assert(sizeof(TreePackedVertex) == 56, "TreePackedVertex must be 56 bytes.");

    /// @brief float を half（IEEE 754 の 16 ビット）にする（最近接の偶数への丸め。範囲の外は無限大、NaN は NaN）。
    [[nodiscard]] std::uint16_t FloatToHalf(float value);

    /// @brief half を float にする（ちょうど戻る）。
    [[nodiscard]] float HalfToFloat(std::uint16_t half);

    /// @brief 頂点を詰める。
    [[nodiscard]] TreePackedVertex PackTreeVertex(const TreeVertex& vertex);

    /// @brief 詰めた頂点を戻す（頂点シェーダーと同じ解き方。確かめ用）。
    [[nodiscard]] TreeVertex UnpackTreeVertex(const TreePackedVertex& packed);

    /// @brief 頂点の列を詰める。
    [[nodiscard]] std::vector<TreePackedVertex> PackTreeVertices(std::span<const TreeVertex> vertices);
} // namespace Engine
