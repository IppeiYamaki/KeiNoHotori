#pragma once

#include <memory>
#include <optional>

namespace Engine {
    class GraphicsDevice;
    class Texture;
} // namespace Engine

/// @brief 手続きで作った樹皮の絵 1 組（どれも継ぎ目なく並ぶ。森の段 h2-2。FW12 の写真の場面の樹皮の絵の作りを写した物）。
struct ForestBarkTextures {
    std::shared_ptr<Engine::Texture> m_baseColor; ///< 基本色（色の絵）
    std::shared_ptr<Engine::Texture> m_normal;    ///< 法線（データの絵。G が上）
    std::shared_ptr<Engine::Texture> m_surface;   ///< 詰めた絵（データの絵。R 遮蔽、G 粗さ、B 高さ）
};

/// @brief 樹皮の絵を作る（1 本ずつ途切れる縦の割れ目、細かい筋、皮目。2048×2048）。
/// @return 作れなければ std::nullopt（理由は Texture が Error で出す）
[[nodiscard]] std::optional<ForestBarkTextures> TryCreateForestBarkTextures(Engine::GraphicsDevice& device);
