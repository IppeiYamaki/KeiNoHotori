#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <vector>

#include "Engine/Graphics/Resources/AssetPreload.h"
#include "Game/River/ValleyData.h"
#include "Game/Camp/CampFire.h"
#include "Game/Camp/CampTarp.h"
#include "Game/River/ValleyForest.h"
#include "Game/River/ValleyForestMeshes.h"
#include "Game/River/ValleyRocks.h"
#include "Game/River/ValleyTrails.h"
#include <optional>

struct SceneryTuning;

namespace Engine {
    class AssetManager;
    class Material;
    class GraphicsDevice;
    class Mesh;
    class MeshRenderer;
    class Shader;
    class Texture;
    class TerrainComponent;
    class TerrainHeightField;
    class TerrainSurfaceMaps;
    class TerrainValueLayer;
    struct TerrainMeshSet;
} // namespace Engine

/// @brief 谷の地形の材料（GameMain が読み込みのときに作り、SceneFlow が持つ。Scene からは GraphicsDevice に届かないため）。
struct ValleyTerrain final {
    /// @brief 地形の塊の 1 辺の枡の数（ユーザーの決め）。
    static constexpr std::uint32_t kChunkCellCount = 64;

    std::shared_ptr<const ValleyData> m_data;                     ///< 格子の値
    std::shared_ptr<const Engine::TerrainHeightField> m_field;    ///< 高さの格子
    std::shared_ptr<const Engine::TerrainMeshSet> m_meshes;       ///< 塊と段の Mesh
    std::shared_ptr<Engine::TerrainSurfaceMaps> m_surfaceMaps;    ///< 層の重みの絵（仮の塗り分け）
    std::shared_ptr<const Engine::TerrainValueLayer> m_walkLayer; ///< 歩ける範囲の層
    std::shared_ptr<Engine::Shader> m_shader;                     ///< 標準の Terrain のシェーダー
    std::vector<std::uint8_t> m_chunkMaxLods;                     ///< 塊ごとの段の上限（水のかかる塊は粗くしない）
    ValleyRocks m_rocks;                                          ///< 大岩と小石の場所（景色の段の s2a〜s2e。書き出しが読めなければ空）
    ValleyTrails m_trails;                                        ///< 獣道（森の段 h2b-7）
    ValleyForest m_forest;                                        ///< 森の置き方（森の段 h2）
    std::optional<CampFireVisuals> m_campFire;                    ///< 拠点のたき火の形と絵（作れなければ std::nullopt で、たき火を置かない）
    std::optional<CampTarpVisuals> m_campTarp;                    ///< 拠点のタープの形（作れなければ std::nullopt で、タープを置かない。天気の段の問 7）
    std::optional<ValleyForestMeshes> m_forestMeshes;             ///< 森の形と樹皮の絵（作れなければ std::nullopt で、森を置かない）
};

/// @brief 地形の層の写真の絵（景色の段 s1。Assets/Textures/Terrain/ の、層ごとの色・法線・詰めた絵）。
/// @note  RiverScene が OnLoad で読む。読めなかった絵は nullptr で、その層は色だけで描く。
struct ValleyGroundTextures final {
    /// @brief 絵のある層の数（森の床、土、川原の小石、明るい苔、濃い苔、岩肌、苔むした岩）。
    static constexpr std::size_t kLayerCount = 7;

    /// @brief 層ごとの 3 枚。
    struct Layer final {
        std::shared_ptr<Engine::Texture> m_color;   ///< 色（色の絵）
        std::shared_ptr<Engine::Texture> m_normal;  ///< 法線（データの絵。緑が上）
        std::shared_ptr<Engine::Texture> m_surface; ///< 詰めた絵（データの絵。R 遮蔽、G 粗さ、B 高さ）
    };
    std::array<Layer, kLayerCount> m_layers;

    /// @brief 裏読みの頼み（RiverScene::CollectPreloadRequests が足す）。
    [[nodiscard]] static std::vector<Engine::AssetRequest> CollectPreloadRequests();

    /// @brief 全部の絵を読む（裏読みが済んでいれば、すぐ返る）。
    [[nodiscard]] static ValleyGroundTextures Load(Engine::AssetManager& assetManager);
};

/// @brief 谷の地形の材料を作る。
/// @param device    GraphicsDevice
/// @param shader    標準の Terrain のシェーダー
/// @param directory 谷の書き出しのあるフォルダ（Assets/Valley）
/// @return 作れなければ（Error は作る所が出す）nullptr
[[nodiscard]] std::shared_ptr<const ValleyTerrain> TryCreateValleyTerrain(Engine::GraphicsDevice& device, std::shared_ptr<Engine::Shader> shader,
    const std::filesystem::path& directory);

/// @brief TerrainComponent に谷の地形と、層（森の床、土、川原の小石、明るい苔、遠くの霞、濃い苔、岩肌、苔むした岩）を置く。
/// @param component 置く先
/// @param valley    地形の材料
/// @param textures  層の写真の絵（読めなかった絵は、その層を色だけで描く）
void ApplyValleyTerrain(Engine::TerrainComponent& component, const ValleyTerrain& valley, const ValleyGroundTextures& textures);

