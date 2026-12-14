#pragma once

#include <cstdint>
#include <span>

#include <d3d12.h>

#include "Engine/Graphics/ConstantBuffer.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Utility/Math/Matrix.h"

namespace Engine {
    struct RenderContext;
    struct RenderFrame;

    /// @brief 影の段ごとの描く先（ShadowPass が IShadowCasterDrawer::DrawShadowCasters に渡す。9 の段の 9e2n の b③）。
    /// @note  どの並びも段の数（m_cascadeCount）だけ使う。段の行列の定数は、ShadowPass がこのフレームのこの視点の分を書き終えた物（置くだけにする）。
    struct ShadowCasterTargets final {
        std::uint32_t m_cascadeCount = 0;                                  ///< 段の数（1〜kMaxShadowCascades）
        std::span<const D3D12_VIEWPORT> m_viewports;                       ///< 段の枠（影の絵のアトラスの中の矩形）
        std::span<const D3D12_RECT> m_scissors;                            ///< 段のシザー（枠と同じ矩形）
        std::span<const ConstantBuffer<ShadowCasterCB>> m_casterConstants; ///< 段の行列の定数（b5。kRootParameterShadowCasterCB に Bind で置く）
        std::span<const Matrix> m_viewProjections;                         ///< 段の、ワールド → 光のクリップ空間（カリングに使う）
    };

    /// @brief 物の表の要求のほかに、影の絵へ影を落とす物を描く口（草木など。RenderSystem::AddShadowCasterDrawer で登録し、ShadowPass が物の要求の後に呼ぶ。b③）。
    /// @note  影の束（ワーカーのスレッド）で呼ばれるので、DrawShadowCasters は描き手の持ち物を書き換えない（const。主のスレッドの場面の束と同時に走る）。
    ///        枡を借りず、資源を作らない（FW12-GPU-010）。使うバッファは、前もって主のスレッドが作った物。描いた後は、使ったバッファの状態を COMMON へ戻す。
    ///        描く先（影の絵）と深度の状態、ルートシグネチャと束の頭の結び付けは、ShadowPass が置いたまま渡す。PSO と、b1・b2・b5 とテクスチャの番号 0 は、
    ///        描き手が置き直す（呼んだ後に ShadowPass は描かない）。
    class IShadowCasterDrawer {
    public:
        virtual ~IShadowCasterDrawer() = default;
        /// @brief 今の視点（RenderContext::GetView）の、段ごとの影を描く。
        virtual void DrawShadowCasters(RenderContext& context, const ShadowCasterTargets& targets) const = 0;
        /// @brief このフレームに影の絵へ描く物があるか（RenderSystem::Draw が主のスレッドで、フレームの頭に呼ぶ。レイの影のフレームで、草木の影の絵を
        ///        作って重ねるかを決める。T1 の形 M）。D3D12 を呼ばない。
        [[nodiscard]] virtual bool HasShadowCasters(const RenderFrame& frame) const = 0;
    };
} // namespace Engine
