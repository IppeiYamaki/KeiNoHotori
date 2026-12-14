#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "Engine/Graphics/Terrain/RiverPath.h"
#include "Engine/Graphics/Terrain/TerrainChunkMesh.h"

namespace Engine {
    /// @brief 川で直した点の数（TryCarveTerrainRivers が返す）。
    struct TerrainRiverCarveStats final {
        std::uint32_t m_bedSampleCount = 0;    ///< 川床にした点の数（水面の幅の中）
        std::uint32_t m_bankSampleCount = 0;   ///< 岸として直した点の数（岸の幅の中）
        std::uint32_t m_raisedSampleCount = 0; ///< そのうち、元の高さより上げた点の数（盛った所。川の線の水位が、元の地形より高い所）
    };

    /// @brief 川の線に沿って、地形の高さを彫る（TerrainHeightField::TryCreate に渡す前の高さの配列を書き換える。9 の段の 9e2n。D3D12 に触れない）。
    /// @param heights      高さ（メートル。sampleCountX × sampleCountZ 個。z の行ごとに x の順。TerrainHeightField と同じ並び）。彫った値を書く
    /// @param sampleCountX x の向きの点の数（TerrainHeightField と同じ範囲）
    /// @param sampleCountZ z の向きの点の数（TerrainHeightField と同じ範囲）
    /// @param cellSize     枡の大きさ（メートル。TerrainHeightField と同じ範囲）
    /// @param rivers       川の線（地形のローカルの空間。0 本なら何もしない。地形の外へ出た所は数えない）
    /// @return 直した点の数。誤り（点の数か枡の大きさが範囲の外、高さの数が合わない）なら、Error を出して何も変えずに std::nullopt
    /// @note  点ごとに、川の線の区間までの水平の距離 d を見る。区間の端は丸く閉じる（端の点からの距離で測る）。滝の区間の上流の端だけは、区間に垂直な線で
    ///        平らに切る（滝の落ち口より上流は、滝つぼの値にしない）。
    ///        - 水面の幅の中（d が幅の半分以下）: 川床 = 水位 − 深さ × (1 − (d ÷ 幅の半分)²)。中心が一番深く、水際でちょうど水位。いくつかの区間の中に
    ///          ある点は、一番低い川床（合流、滝つぼ）。
    ///        - 岸の幅の中: 高さ = 元の高さ + (1 − u)² × (水位 − 元の高さ)（u = 水際からの距離 ÷ 岸の幅）。水際で水位、岸の外の縁で元の高さに、
    ///          傾きも元のまま戻る。いくつかの区間の岸にかかる点は、水位を、水際に近い区間ほど重く混ぜる。
    ///        元の地形が水位より低い所は盛る（m_raisedSampleCount に数える）。盛った岸は外の縁へ向かって元の高さへ下がるので、水際の外が水位より
    ///        低くなる。川の線は、元の地形が水位より高い所に引く。
    ///        高さの格子は、垂直の面と、えぐれた形を作れない（滝は 1 枡ぶんの急な斜面になる）。
    ///        本流と支流のように何本かあるときは、1 回で渡す（1 本ずつ呼ぶと、後の川の岸が、先の川の川床を埋める）。
    ///        一時のメモリは、川の線がかかる範囲（格子の四角）の点ごとに 24 バイト。
    [[nodiscard]] std::optional<TerrainRiverCarveStats> TryCarveTerrainRivers(std::span<float> heights, std::uint32_t sampleCountX, std::uint32_t sampleCountZ, float cellSize,
        std::span<const RiverPath> rivers);

    /// @brief 点ごとの川の値（TryComputeTerrainRiverField が返す。並びは TerrainHeightField と同じで、番号 = iz × x の点の数 + ix）。
    /// @note  水の深さは、ゲームが「m_waterLevels − 彫った後の高さ」で出す（水の中の点で 0 以上）。層の塗り分け（川床、濡れた岸）、草木を置く決まり
    ///        （川からの距離。水の中に生やさない）、歩ける範囲（深い所）に使う。
    struct TerrainRiverField final {
        std::uint32_t m_sampleCountX = 0;
        std::uint32_t m_sampleCountZ = 0;
        float m_maxDistance = 0.0f;          ///< 水際からの距離を測った範囲（メートル。これより遠い点の距離は、この値。0 なら、水際の上の点も遠い点も 0）
        std::vector<float> m_shoreDistances; ///< 一番近い水際までの水平の距離（メートル。水の中は 0 以下、外は正。m_maxDistance より遠い点は m_maxDistance）
        std::vector<float> m_waterLevels;    ///< その川の水位（メートル。水の中の点は、TryCarveTerrainRivers が川床に選ぶ区間の水位。m_maxDistance より遠い点は 0 で、使わない）
    };

    /// @brief 点ごとの、水際までの距離と水位を作る（川の線だけから作る。高さは要らない）。
    /// @param maxDistance 水際からの距離を測る範囲（メートル。0 以上 10,000 以下。0 なら水の中の点だけ）
    /// @return 誤り（点の数か枡の大きさが範囲の外、maxDistance が範囲の外か有限でない）なら、Error を出して std::nullopt
    /// @note  区間の端と滝の区間の扱いは、TryCarveTerrainRivers と同じ。メモリは、点ごとに 12 バイト（返す 8 バイトと、一時の 4 バイト）。
    [[nodiscard]] std::optional<TerrainRiverField> TryComputeTerrainRiverField(std::uint32_t sampleCountX, std::uint32_t sampleCountZ, float cellSize,
        std::span<const RiverPath> rivers, float maxDistance);

    /// @brief 川に近い塊の、LOD の段の上限を作る（TerrainComponent::SetChunkMaxLods に渡す。粗い段では、川の溝に点が当たらず、遠くの川が埋まるため）。
    /// @param field         川の値（塊の並びは、同じ点の数の TerrainHeightField と同じ）
    /// @param shoreDistance 水際までの距離がこの値以下の点のある塊を、川の塊とする（メートル。field の測った範囲より小さい値にする。水の中の点のある塊は、
    ///                      この値によらず川の塊）
    /// @param riverMaxLod   川の塊の段の上限（0〜kTerrainLodCount − 1。大きい値は収める）
    /// @param chunkCellCount 塊の 1 辺の枡の数（地形の Mesh の組を作ったときと同じ数。既定 kTerrainChunkCellCount。選べない値は、Error を出して空）
    /// @return 塊ごとの段の上限（川の塊は riverMaxLod、ほかは kTerrainLodCount − 1。番号 = chunkZ × x の塊の数 + chunkX）。field の中身の数が
    ///         合わなければ、Error を出して空
    [[nodiscard]] std::vector<std::uint8_t> ComputeTerrainRiverChunkMaxLods(const TerrainRiverField& field, float shoreDistance, std::uint32_t riverMaxLod,
        std::uint32_t chunkCellCount = kTerrainChunkCellCount);
} // namespace Engine
