#pragma once

#include "Engine/Scene/Component.h"

namespace Engine {
    /// @brief 3D の音の聞き手。付けた GameObject の Transform のワールドの位置と向き（前 +Z、上 +Y）で聞く（ふつうは MainCamera に付ける）。
    /// @note  LateUpdate で、毎フレーム AudioSystem::SetListener に姿勢を渡す（AudioSystem::Update が、その後で 3D の音に当てる）。
    ///        Scene に 1 つだけ置く（2 つ以上が動いていると、AudioSystem が Warn を 1 回出し、後に置いた物を使う）。
    ///        無効にするか、無いフレームは、3D の音を 3D にせずに鳴らす。
    class AudioListener final : public Component {
    public:
        AudioListener();
        ~AudioListener() override;

    protected:
        void LateUpdate(float deltaTime) override;
    };
} // namespace Engine
