#pragma once

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "Engine/Graphics/Model.h"
#include "Engine/Platform/InputActions.h"
#include "Engine/Scene/Component.h"
#include "Engine/Scene/GameObjectHandle.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/Math/Vector4.h"
#include "Game/Camp/FishBasket.h"

namespace Engine {
    class Mesh;
    class Shader;
} // namespace Engine

struct GameSounds;

/// @brief たき火で魚を焼く（持ち帰った魚のかごと、たき火の串。カメラに付ける。計画 plan_cook.md）。
/// @note  たき火に kCookReach より近づいてたき火の方を向くと、E で、かごの魚を串に刺して石の輪の外に立てる（kMaxSkewers 本まで）。
///        串の魚は FishCookingRule::kCookSeconds で焼け、焼けるほど色が濃くなる。焼けた串があれば、E で一番先に焼けた魚を食べ、手帳に残す。
///        座っている間と、手帳を開いている間は何もしない。椅子の近くでも、焼く・食べるができる時は、そちらを先にする（CampRest が WantsInteract を見る）。
class FishCooking final : public Engine::Component {
public:
    /// @brief 焼く・食べるができる、たき火の真ん中からの距離（m）と、たき火の方を向いているとみなす向きの内積。
    static constexpr float kCookReach = 1.6f;
    static constexpr float kFacingDot = 0.6f;
    /// @brief 立てられる串の数。
    static constexpr std::size_t kMaxSkewers = 3;

    /// @brief たき火の真ん中（地面の高さ）と、魚の種のモデル（FishKind の順）と、串の形と材質のシェーダーと、かごの始めの中身を決める（AddComponent の直後に呼ぶ）。
    void Setup(const Engine::Vector3& fireCenter, std::array<Engine::Model, FishSpecies::kCount> fishModels, std::shared_ptr<Engine::Mesh> stickMesh,
        std::shared_ptr<Engine::Shader> shader, FishBasket basket);
    /// @brief 鳴らす音（借用。nullptr なら鳴らさない）。
    void SetSounds(const GameSounds* sounds) { m_sounds = sounds; }

    /// @brief かご（釣りの「持ち帰る」が入れる）。
    [[nodiscard]] FishBasket& GetBasket() { return m_basket; }
    /// @brief セーブに残すかご（串に刺している途中の魚も、かごに戻した形。c5）。
    [[nodiscard]] FishBasket GetBasketForSave() const;
    /// @brief 今の所と向きで、E が焼く・食べるになるか（CampRest が、椅子の案内より先にするかを決める）。
    [[nodiscard]] bool WantsInteract() const;
    /// @brief 撮りの道具（環境変数 G01_SHOT_COOK）だけが使う: 魚を串に刺して立て、焼いた秒を与える（見え方を撮るため）。
    void PlaceForShot(const KeptFish& fish, float cookedSeconds);
    /// @brief このフレームに焼く・食べるをしたか（CampRest が、同じ E の押下で椅子に座らないように見る。FishCooking は CampRest より先に Update される）。
    [[nodiscard]] bool HasInteractedThisFrame() const { return m_hasInteractedThisFrame; }
    /// @brief 案内の字（無ければ空）。
    [[nodiscard]] const std::wstring& GetGuideText() const { return m_guide; }
    /// @brief 案内の 3D の字を出す、たき火の真ん中の地面からの高さ（m。S5b。字は点の上に乗る）。
    static constexpr float kGuideHeight = 1.0f;
    /// @brief 今の案内を出す世界の点（たき火の上。案内が無ければ無し。S5b）。
    [[nodiscard]] std::optional<Engine::Vector3> GetGuideAnchor() const {
        if (m_guide.empty()) {
            return std::nullopt;
        }
        return Engine::Vector3(m_fireCenter.x, m_fireCenter.y + kGuideHeight, m_fireCenter.z);
    }

private:
    void OnStart() override;
    void Update(float deltaTime) override;

    struct Skewer final {
        KeptFish m_fish;
        float m_seconds = 0.0f;                                   ///< 焼いた秒
        std::size_t m_slot = 0;                                   ///< 立てた所の番号
        Engine::GameObjectHandle m_stick;
        Engine::GameObjectHandle m_fishObject;
        std::vector<std::shared_ptr<Engine::Material>> m_materials; ///< この魚だけの材質（焼けるほど暗くする）
        std::vector<Engine::Vector4> m_baseColors;                  ///< 生の色
    };

    /// @brief たき火の近くで、たき火の方を向いているか。
    [[nodiscard]] bool IsAtFire() const;
    /// @brief 魚を 1 匹、串に刺して立てる。
    void PlaceSkewer(const KeptFish& fish);
    /// @brief 一番先に焼けた串の魚を食べる。
    void EatDoneSkewer();

    Engine::Vector3 m_fireCenter;
    std::array<Engine::Model, FishSpecies::kCount> m_fishModels{};
    std::shared_ptr<Engine::Mesh> m_stickMesh;
    std::shared_ptr<Engine::Shader> m_shader;
    FishBasket m_basket;
    std::vector<Skewer> m_skewers;
    std::wstring m_guide;
    const GameSounds* m_sounds = nullptr;
    Engine::InputActionId m_interactAction;
    bool m_hasInteractedThisFrame = false;
};
