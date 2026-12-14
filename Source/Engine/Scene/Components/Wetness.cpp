#include "Engine/Scene/Components/Wetness.h"

#include "Engine/Graphics/Animation/ModelSkeleton.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/WetnessFlowResources.h"
#include "Engine/Render/RenderQueue.h"
#include "Engine/Scene/Components/Animator.h"
#include "Engine/Scene/Components/MeshRenderer.h"

#include <algorithm>
#include <cmath>
#include <optional>

#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Reflection/ComponentRegistration.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Scene/WetnessSystem.h"
#include "Engine/Utility/Assert.h"

namespace Engine {
    namespace {
        constexpr float kTimeDragSpeed = 0.5f;       ///< 秒の欄のドラッグの速さ
        constexpr float kTimeDragMax = 600.0f;       ///< 秒の欄のドラッグの上限（10 分）
        constexpr float kFactorDragSpeed = 0.01f;    ///< 0〜1 の欄のドラッグの速さ
        constexpr float kFlowRateDragMax = 20.0f;    ///< 流れの速さの欄のドラッグの上限
        constexpr float kWaterHeightNone = -1.0e30f; ///< 水面が無いときの水面の高さ（WetnessFlowItem の既定と同じ）

        /// @brief 0 より大きい有限の秒か。
        [[nodiscard]] bool IsValidTime(float seconds) { return std::isfinite(seconds) && seconds > 0.0f; }
    } // namespace

    Wetness::Wetness() = default;

    Wetness::~Wetness() = default;

    void Wetness::Describe(TypeBuilder<Wetness>& t) {
        ENGINE_PROPERTY(t, "wetness", GetWetness, SetWetness).Label("濡れ", "Wetness").Range(0.0, 1.0).Speed(kFactorDragSpeed);
        ENGINE_PROPERTY(t, "wettingTime", GetWettingTime, SetWettingTime).Label("雨で濡れきる秒", "Wetting time").MinExclusive(0.0).DragRange(0.1, kTimeDragMax).Speed(kTimeDragSpeed);
        ENGINE_PROPERTY(t, "dryingTime", GetDryingTime, SetDryingTime).Label("乾ききる秒", "Drying time").MinExclusive(0.0).DragRange(0.1, kTimeDragMax).Speed(kTimeDragSpeed);
        ENGINE_PROPERTY(t, "immersionTime", GetImmersionTime, SetImmersionTime).Label("浸かって濡れきる秒", "Immersion time").MinExclusive(0.0).DragRange(0.05, kTimeDragMax).Speed(kTimeDragSpeed);
        ENGINE_PROPERTY(t, "rainExposure", GetRainExposure, SetRainExposure).Label("雨の当たり方", "Rain exposure").Range(0.0, 1.0).Speed(kFactorDragSpeed);
        ENGINE_PROPERTY(t, "drying", IsDryingEnabled, SetDryingEnabled).Label("乾く", "Drying");
        ENGINE_PROPERTY(t, "flow", IsFlowEnabled, SetFlowEnabled).Label("頂点の水と流れ", "Vertex water flow");
        const auto isFlow = [](const Wetness& wetness) { return wetness.IsFlowEnabled(); };
        ENGINE_PROPERTY(t, "flowRate", GetFlowRate, SetFlowRate).Label("流れの速さ", "Flow rate").Min(0.0).DragRange(0.0, kFlowRateDragMax).Speed(kFactorDragSpeed).VisibleIf(isFlow);
    }

    void Wetness::SetWetness(float wetness) {
        const bool isValid = std::isfinite(wetness);
        ENGINE_ASSERT(isValid, "Wetness must be finite.");
        if (isValid) {
            m_wetness = std::clamp(wetness, 0.0f, 1.0f);
        }
    }

    void Wetness::AddWetness(float amount) {
        const bool isValid = std::isfinite(amount);
        ENGINE_ASSERT(isValid, "Wetness amount must be finite.");
        if (isValid) {
            m_wetness = std::clamp(m_wetness + amount, 0.0f, 1.0f);
        }
    }

    void Wetness::SetWettingTime(float seconds) {
        const bool isValid = IsValidTime(seconds);
        ENGINE_ASSERT(isValid, "Wetting time must be above 0.");
        if (isValid) {
            m_wettingTime = seconds;
        }
    }

    void Wetness::SetDryingTime(float seconds) {
        const bool isValid = IsValidTime(seconds);
        ENGINE_ASSERT(isValid, "Drying time must be above 0.");
        if (isValid) {
            m_dryingTime = seconds;
        }
    }

    void Wetness::SetRainExposure(float exposure) {
        const bool isValid = std::isfinite(exposure);
        ENGINE_ASSERT(isValid, "Rain exposure must be finite.");
        if (isValid) {
            m_rainExposure = std::clamp(exposure, 0.0f, 1.0f);
        }
    }

    void Wetness::SetImmersionTime(float seconds) {
        const bool isValid = IsValidTime(seconds);
        ENGINE_ASSERT(isValid, "Immersion time must be above 0.");
        if (isValid) {
            m_immersionTime = seconds;
        }
    }

    float Wetness::ComputeNextWetness(float rainIntensity, float volumeRate, bool isImmersed, float deltaTime) const {
        // 濡らす物があるフレームは濡れるだけ、無いフレームは乾くだけ（雨の中で同時に乾かす形にしない。小雨でもゆっくり濡れきる）
        const float rain = std::clamp(rainIntensity, 0.0f, 1.0f) * m_rainExposure;
        const float gainPerSecond = rain / m_wettingTime + std::max(volumeRate, 0.0f) + (isImmersed ? 1.0f / m_immersionTime : 0.0f);
        const float change = gainPerSecond > 0.0f ? gainPerSecond * deltaTime : (m_isDryingEnabled ? -deltaTime / m_dryingTime : 0.0f);
        return std::clamp(m_wetness + change, 0.0f, 1.0f);
    }

    float Wetness::FindWetnessFor(const GameObject& object) {
        // 自分から親へたどり、最初に見つかった Wetness を使う（人形の子の Mesh も、根の Wetness で濡れる）。無効か OnStart の前の物は 0 として描く
        for (const Transform* transform = &object.GetTransform(); transform != nullptr; transform = transform->FindParent()) {
            if (const Wetness* wetness = transform->GetGameObject().FindComponent<Wetness>(); wetness != nullptr) {
                return wetness->HasStarted() && wetness->IsActiveAndEnabled() ? wetness->m_wetness : 0.0f;
            }
        }
        return 0.0f;
    }

    void Wetness::LateUpdate(float deltaTime) {
        WetnessSystem& system = GetScene().GetWetness();
        const Vector3 position = GetTransform().GetWorldPosition();
        // 雨は自分の位置で問う（雨の降る場所がある間は、その円の中だけ。天気の見た目の w1）
        const float rain = system.IsRainSheltered(position) ? 0.0f : system.GetRainIntensityAt(position);
        const std::optional<float> waterHeight = system.FindWaterHeight(position);
        const float volumeRate = system.SumVolumeWettingRate(position);
        m_wetness = ComputeNextWetness(rain, volumeRate, waterHeight && position.y < *waterHeight, deltaTime);
        // 頂点の水の値（流れが on のときだけ。GPU の計算は、Submit が積む要求で行う。wt2）
        if (m_isFlowEnabled) {
            // 滴が当たった所を濡らす（読み戻しの済んだ当たり。同じフレームの 2 つ目の Wetness からは空。wt4）
            static_cast<void>(system.ApplyDripHits());
            if (m_flowResources == nullptr) {
                m_flowResources = std::make_unique<WetnessFlowResources>();
            }
            m_flowItem.m_deltaTime = deltaTime;
            m_flowItem.m_flowRate = m_flowRate;
            m_flowItem.m_dryRate = m_isDryingEnabled ? 1.0f / m_dryingTime : 0.0f;
            m_flowItem.m_rainRate = std::clamp(rain, 0.0f, 1.0f) * m_rainExposure / m_wettingTime;
            m_flowItem.m_volumeRate = volumeRate;
            m_flowItem.m_immersionRate = 1.0f / m_immersionTime;
            m_flowItem.m_waterHeight = waterHeight ? *waterHeight : kWaterHeightNone;
            m_flowItem.m_splashes = m_pendingSplashes;
            m_flowItem.m_splashAmounts = m_pendingSplashAmounts;
            m_flowItem.m_splashCount = m_pendingSplashCount;
        }
        else if (m_flowResources != nullptr) {
            m_flowResources.reset(); // 流れを off にしたら、GPU のバッファを手放す（遅延解放）
        }
        m_pendingSplashCount = 0;
    }

    void Wetness::SetFlowRate(float rate) {
        const bool isValid = std::isfinite(rate) && rate >= 0.0f;
        ENGINE_ASSERT(isValid, "Flow rate must be 0 or above.");
        if (isValid) {
            m_flowRate = rate;
        }
    }

    bool Wetness::ReceiveSplash(const Vector3& center, float radius, float amount) {
        if (m_isFlowEnabled && m_pendingSplashCount < kWetnessFlowMaxSplashes) {
            m_pendingSplashes[m_pendingSplashCount] = Vector4(center.x, center.y, center.z, radius);
            m_pendingSplashAmounts[m_pendingSplashCount] = amount;
            ++m_pendingSplashCount;
        }
        if ((GetTransform().GetWorldPosition() - center).LengthSquared() <= radius * radius) {
            AddWetness(amount);
            return true;
        }
        return false;
    }

    const Mesh* Wetness::FindFlowMesh() const {
        const MeshRenderer* renderer = GetGameObject().FindComponent<MeshRenderer>();
        return renderer != nullptr ? renderer->FindMesh() : nullptr;
    }

    std::uint32_t Wetness::GetVertexWaterSrvIndex() const {
        // 今の流れの Mesh のバッファのときだけ（Mesh を替えた後、作り直すまでのフレームは 0）
        const Mesh* const mesh = FindFlowMesh();
        const bool isCurrent = m_flowResources != nullptr && mesh != nullptr && m_flowResources->GetMeshId() == mesh->GetId();
        return m_isFlowEnabled && isCurrent && HasStarted() && IsActiveAndEnabled() ? m_flowResources->GetVertexWaterSrvIndex() : 0u;
    }

    std::uint32_t Wetness::GetFlowDownSrvIndex() const {
        // 頂点の水と同じ条件（頂点の水が 0 なら、向きも使わない）
        return GetVertexWaterSrvIndex() != 0 ? m_flowResources->GetFlowDownSrvIndex() : 0u;
    }

    void Wetness::Submit(RenderQueue& queue) const {
        const Mesh* const mesh = FindFlowMesh();
        if (!m_isFlowEnabled || m_flowResources == nullptr || mesh == nullptr) {
            return;
        }
        WetnessFlowItem item = m_flowItem;
        item.m_resources = m_flowResources.get();
        item.m_mesh = mesh;
        item.m_world = GetTransform().GetWorldMatrix();
        item.m_dripHits = GetScene().GetWetness().GetDripHitFeedback(); // 滴の当たりの入れ物（wt4）
        // スキンの行は、同じ GameObject の Animator の骨の表が Mesh と同じときだけ借りる（MeshRenderer と同じ決まり）
        if (const Animator* animator = GetGameObject().FindComponent<Animator>();
            animator != nullptr && mesh->FindSkeleton() != nullptr && animator->FindSkeleton() == mesh->FindSkeleton().get()) {
            item.m_skinRows = animator->GetSkinRows();
        }
        queue.SubmitWetnessFlow(item);
        // 同じ値で 2 度流さない（次の LateUpdate が書くまで、時間としぶきは 0）
        m_flowItem.m_deltaTime = 0.0f;
        m_flowItem.m_splashCount = 0;
    }

    void Wetness::OnStart() { GetScene().GetWetness().RegisterWetness(this); }

    void Wetness::OnEnable() { GetScene().GetWetness().RegisterWetness(this); }

    void Wetness::OnDisable() { GetScene().GetWetness().UnregisterWetness(this); }

    void Wetness::OnDestroy() { GetScene().GetWetness().UnregisterWetness(this); }

    ENGINE_REGISTER_COMPONENT(Wetness, "Rendering");
} // namespace Engine
