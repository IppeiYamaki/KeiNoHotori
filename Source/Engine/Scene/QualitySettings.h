#pragma once

namespace Engine {
    /// @brief 描画の品質の設定（Application が持ち、EngineServices::GetQualitySettings で Scene 層に貸す。settings.json の graphics に残る。DOD-2a の ③）。
    /// @note  画面の大きさ（ViewportInfo）と同じく、プロセスに 1 つの値で、Scene 層は読むだけ（値を変えるのは Application::SetLodBias。FW12-ARC-005）。
    struct QualitySettings final {
        static constexpr float kMinLodBias = 0.1f; ///< LOD の品質の偏りの下限（収める）
        static constexpr float kMaxLodBias = 4.0f; ///< LOD の品質の偏りの上限（収める）

        /// LOD の品質の偏り（settings.json の graphics.lodBias。LodGroup の画面の大きさに掛ける。1 が既定で、小さいほど早く粗い段になり、大きいほど遠くまで細かい。
        /// 地形の段の距離などのほかの LOD にも同じ値を掛ける。Application::SetLodBias と EngineSettings::FromJson が kMinLodBias〜kMaxLodBias に収める）
        float m_lodBias = 1.0f;
    };
} // namespace Engine
