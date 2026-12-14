#pragma once

#include <array>
#include <memory>
#include <optional>
#include <vector>

#include "Game/River/ForestBarkTextures.h"
#include "Game/River/ValleyForest.h"

namespace Engine {
    class GraphicsDevice;
    class Mesh;
    class Texture;
} // namespace Engine

/// @brief 手続きの木 1 種類の形（変種ごとに 3 段の LOD。樹皮と葉は別の Mesh。森の段 h2-1）。
struct ValleyTreeMeshes final {
    static constexpr std::uint32_t kLodCount = 3;
    std::vector<std::array<std::shared_ptr<Engine::Mesh>, kLodCount>> m_bark;   ///< 変種ごとの樹皮
    std::vector<std::array<std::shared_ptr<Engine::Mesh>, kLodCount>> m_leaves; ///< 変種ごとの葉の板
};

/// @brief 谷の森の形と樹皮の絵（GameMain が読み込みのときに作り、ValleyTerrain が持つ。Scene からは GraphicsDevice に届かないため）。
struct ValleyForestMeshes final {
    ValleyTreeMeshes m_broadleaf;     ///< 広葉樹（若木も同じ形を小さくして使う）
    ValleyTreeMeshes m_sugi;          ///< 杉
    ValleyTreeMeshes m_shrub;         ///< 低木（ツツジの型の花を外した物）
    ValleyTreeMeshes m_understory;    ///< 目線の高さの葉の木（中低木 3 つ、低い枝の中くらいの木と細い木。h2b-12）
    std::vector<std::array<std::shared_ptr<Engine::Mesh>, ValleyTreeMeshes::kLodCount>> m_rocks; ///< 林床の岩の変種（N の岩 R1。底を y = 0 にそろえた。h2b-6）
    ForestBarkTextures m_bark;        ///< 樹皮の絵（h2-2）
    /// @brief 落ち葉の散らばりの変種（1 枚ずつの葉を積んだ網。段 0 は kLeafLitterLeafCount 枚、段 1 は kLeafLitterLodLeafCount 枚。底は y = 0。
    ///        葉の絵は Textures/Vegetation/LeafLitterAtlas.png の 4×4 の帳。手の確かめの指摘 5〜7 の L1）
    std::vector<std::array<std::shared_ptr<Engine::Mesh>, ValleyTreeMeshes::kLodCount>> m_leafLitter;
    /// @brief 落ち葉の散らばり 1 つの、葉の数（段 0 と段 1）と、散らばる半径（m）。
    static constexpr std::uint32_t kLeafLitterLeafCount = 70;
    static constexpr std::uint32_t kLeafLitterLodLeafCount = 20;
    static constexpr float kLeafLitterRadius = 0.6f;
};

/// @brief 森の形と樹皮の絵を作る。
/// @param device GraphicsDevice
/// @param forest 森の置き方（今は使わない。置き方から形を作る物のために残す）
/// @return 作れなければ std::nullopt（理由は Mesh と Texture が Error で出す）
[[nodiscard]] std::optional<ValleyForestMeshes> TryCreateValleyForestMeshes(Engine::GraphicsDevice& device, const ValleyForest& forest);
