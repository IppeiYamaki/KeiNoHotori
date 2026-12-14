#pragma once

#include <cstdint>

#include "Engine/Scene/Component.h"
#include "Engine/Scene/Reflection/TypeBuilderFwd.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    /// @brief 濡れの場所の箱の働き（WetnessVolume::SetMode）。
    enum class WetnessVolumeMode : std::uint8_t {
        Wet = 0,     ///< 中の物を濡らす（滝のしぶき、シャワー、水の中。毎秒 GetWettingRate だけ濡れを上げる）
        RainShelter, ///< 中の物に雨を当てない（屋根の下、洞窟）
    };

    /// @brief 場所ごとの濡れの箱（濡れの仕組みの wt1）。GameObject の Transform の箱（ローカルの中心 0、大きさ GetSize）の中にある Wetness の物を、
    ///        濡らすか、雨から守る。
    /// @note  動いている間（OnStart の後、無効にするまで）だけ、Scene の WetnessSystem に登録する。中かどうかは、Wetness の GameObject のワールドの位置（Transform の原点）
    ///        で決める（大きな物は、原点が箱に入ったときだけ効く）。箱は Transform の回転と大きさに従う。
    class WetnessVolume final : public Component {
    public:
        WetnessVolume();
        ~WetnessVolume() override;

        /// @brief 欄の表（働き、大きさ、濡らす速さ。インスペクター、コードとしてコピー、保存に使う。エンジン化の E1）。
        static void Describe(TypeBuilder<WetnessVolume>& t);

        /// @brief 働き（既定 Wet）。
        void SetMode(WetnessVolumeMode mode) { m_mode = mode; }
        [[nodiscard]] WetnessVolumeMode GetMode() const { return m_mode; }

        /// @brief 箱のローカルの大きさ（m。各軸 0 より大きい有限の値。既定 1 × 1 × 1。Transform の大きさを、さらに掛ける）。
        void SetSize(const Vector3& size);
        [[nodiscard]] const Vector3& GetSize() const { return m_size; }

        /// @brief Wet の箱の中で、毎秒上げる濡れ（0 以上の有限の値。既定 1 で、1 秒で濡れきる）。
        void SetWettingRate(float ratePerSecond);
        [[nodiscard]] float GetWettingRate() const { return m_wettingRate; }

        /// @brief ワールドの点が箱の中にあるか（面の上は中）。Transform の行列が逆にできなければ false。
        [[nodiscard]] bool Contains(const Vector3& worldPoint) const;

#if ENGINE_DEBUG_TOOLS
        /// @brief 箱の辺を描く（Wet は水色、RainShelter は灰色）。
        void OnDebugDraw(DebugDraw& draw) const override;
#endif

    protected:
        /// @brief Scene の WetnessSystem に登録する・外す（初めて動くときは OnEnable が呼ばれないので OnStart でも登録し、Scene を下ろすときは OnDisable が呼ばれない
        ///        ので OnDestroy でも外す）。
        void OnStart() override;
        void OnEnable() override;
        void OnDisable() override;
        void OnDestroy() override;

    private:
        WetnessVolumeMode m_mode = WetnessVolumeMode::Wet; ///< 働き
        Vector3 m_size = Vector3(1.0f, 1.0f, 1.0f);        ///< 箱のローカルの大きさ（m）
        float m_wettingRate = 1.0f;                        ///< Wet の箱の、毎秒の濡れ
    };
} // namespace Engine
