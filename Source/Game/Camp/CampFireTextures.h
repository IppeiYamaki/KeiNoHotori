#pragma once

#include <memory>
#include <optional>

namespace Engine {
    class GraphicsDevice;
    class Texture;
} // namespace Engine

/// @brief 手続きで作ったたき火の絵（熾きと焦げた薪。FW12 の撮影用の Scene の PhotoFireTextures を写した物）。
struct CampFireTextures {
    std::shared_ptr<Engine::Texture> m_emberBaseColor; ///< 熾きの基本色（炭の色）
    std::shared_ptr<Engine::Texture> m_emberEmissive;  ///< 熾きの発光（炭の割れ目が光る）
    std::shared_ptr<Engine::Texture> m_charBaseColor;  ///< 焦げた薪の基本色（円柱の v = 0（上の端）が黒い炭、v = 1 へ樹皮の茶へ戻る）
    std::shared_ptr<Engine::Texture> m_charEmissive;   ///< 焦げた薪の割れ目の発光（v = 0 の端ほど強い。薪の上の端を火に向けて置く）
};

/// @brief たき火の絵を作る（熾きと焦げた薪。どちらも 512×512）。
/// @return 作れなければ std::nullopt（理由は Texture が Error で出す）
[[nodiscard]] std::optional<CampFireTextures> TryCreateCampFireTextures(Engine::GraphicsDevice& device);
