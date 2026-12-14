#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <span>

#include "Engine/Render/GpuParticleHits.h"
#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    class Mesh;
    class WetnessFlowResources;

    /// @brief 1 フレームに渡せるしぶきの数（WetnessFlowCommon.hlsli の WETNESS_MAX_SPLASHES と同じ）。
    inline constexpr std::uint32_t kWetnessFlowMaxSplashes = 4;

    /// @brief 頂点の水と流れ（濡れの仕組みの wt2）を 1 フレーム進める要求（流れを on にした Wetness が積み、WetnessFlowPass が計算する）。1 フレームだけ生きる値型。
    /// @note  ポインタの先（資源と Mesh）と、スキンの行は、積んだ Component が、そのフレームの描画まで持っている前提（借用。RenderItem と同じ）。
    struct WetnessFlowItem final {
        WetnessFlowResources* m_resources = nullptr;                  ///< 物のバッファ（借用。Wetness が持つ）
        const Mesh* m_mesh = nullptr;                                 ///< 水を流す形（借用。同じ GameObject の MeshRenderer の Mesh）
        std::span<const Vector4> m_skinRows;                          ///< スキンの行（借用。空ならスキンしない。Animator::GetSkinRows）
        Matrix m_world;                                               ///< モデルの空間 → ワールド
        float m_deltaTime = 0.0f;                                     ///< 進める秒
        float m_flowRate = 0.0f;                                      ///< 傾き 1 の辺で、1 秒に渡す水の割合
        float m_dryRate = 0.0f;                                       ///< 濡らす物の無い頂点が、1 秒に乾く量
        float m_rainRate = 0.0f;                                      ///< 上を向いた頂点が、雨で 1 秒に濡れる量
        float m_volumeRate = 0.0f;                                    ///< 濡らす箱で、1 秒に濡れる量
        float m_immersionRate = 0.0f;                                 ///< 水面より下の頂点が、1 秒に濡れる量
        float m_waterHeight = -1.0e30f;                               ///< 水面のワールドの高さ（無ければ、とても低い値）
        float m_weldCellSize = 1.0e-4f;                               ///< 同じ位置とみなす格子の大きさ（モデルの空間）
        std::array<Vector4, kWetnessFlowMaxSplashes> m_splashes{};    ///< しぶきの中心（ワールド。xyz）と半径（w）
        std::array<float, kWetnessFlowMaxSplashes> m_splashAmounts{}; ///< しぶきの量
        std::uint32_t m_splashCount = 0;                              ///< しぶきの数
        std::shared_ptr<GpuParticleHitFeedback> m_dripHits;           ///< 滴が当たった点を書く入れ物（Scene の WetnessSystem が持ち、AddWetnessAt で濡らす。wt4）
    };
} // namespace Engine
