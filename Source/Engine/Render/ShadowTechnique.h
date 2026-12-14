#pragma once

#include <cstdint>

namespace Engine {
    /// @brief 平行光源の影の付け方（LightComponent の欄と、RenderFrame の LightData。7c）。Scene の LightComponent.h が include するので、ほかの型を含まない。
    enum class ShadowTechnique : std::uint8_t {
        ShadowMap, ///< 段に分けたシャドウマップ（ShadowPass が描き、Lit・Toon・Pbr・MToon が読む。既定）
        RayTraced, ///< Lit・Toon・Pbr・MToon の PS が、光の向きへの影線を RayQuery で場面の TLAS に問い合わせる（DXR の段 1.1 以上の GPU だけ。無ければシャドウマップ）
    };
} // namespace Engine
