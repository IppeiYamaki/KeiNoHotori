#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <vector>

#include "Engine/Graphics/GpuCompute.h"
#include "Engine/Scene/Component.h"
#include "Engine/Scene/GameObjectHandle.h"
#include "Game/River/RiverShallowWater.h"

namespace Engine {
    class ComputeShader;
    class GpuBuffer;
} // namespace Engine

struct ValleyData;

/// @brief 浅い水の計算シェーダー（Assets/Shaders/River/RiverShallowWaterCS.hlsl）の b11 の定数（HLSL の RiverShallowWaterBuffer と同じ並びと名前）。
struct alignas(16) RiverShallowWaterCB {
    std::uint32_t g_waterWidth = 0;
    std::uint32_t g_waterHeight = 0;
    float g_waterCellSize = 0.5f;
    float g_waterTimeStep = 0.01f;
    float g_waterGravity = RiverShallowWater::kGravity;
    float g_waterDryDepth = RiverShallowWater::kDryDepth;
    float g_waterMaxSpeed = RiverShallowWater::kMaxSpeed;
    float g_waterManning = RiverShallowWater::kManning;
    std::uint32_t g_waterHasOutflow = 1;
    float g_waterPad0 = 0.0f;
    float g_waterPad1 = 0.0f;
    float g_waterPad2 = 0.0f;
};
static_assert(sizeof(RiverShallowWaterCB) == 48);

/// @brief 計算シェーダーの 1 つの群のスレッドの数（1 辺。HLSL の RIVER_WATER_GROUP_SIZE と同じ）。
inline constexpr std::uint32_t kRiverShallowWaterGroupSize = 8;

/// @brief 渓流の水を、GPU の浅い水の計算で毎フレーム動かす（水の作り方の見直しの ws1。空の GameObject に付ける）。
/// @note  状態（深さ・運動量）は 2 本の GPU のバッファを交互に使い、毎フレーム、そのフレームの時間を kTimeStep 以下の同じ長さの歩に分けて進める
///        （決まった刻みでためて進めると、画面の更新の速さによって、水が進むフレームと止まるフレームが混ざり、かくかくして見える。手の確かめの問 8 の A）。
///        水面は ws2: 1 歩ごとに水面の点（GetSurfaceSamples）も書き、Engine の WaterSurface が GPU のまま読む。
///        環境変数 G01_WATER_CHECK があれば、CPU の版（RiverShallowWater）と同じ刻みで kCheckSteps 歩を進め、GPU の結果を読み戻して比べ、Info に出す（答え合わせ）。
class RiverWaterSimulation final : public Engine::Component {
public:
    /// @brief 1 歩の時間の上限（秒。クーラン数 0.45・格子 0.5 m で、波の速さ 18 m/s まで安全）。
    static constexpr float kTimeStep = 0.0125f;
    /// @brief 1 フレームに進める歩の上限（フレームが長いときは、ゆっくり流れる）。
    static constexpr std::uint32_t kMaxStepsPerFrame = 4;
    /// @brief 答え合わせの歩の数。
    static constexpr std::uint32_t kCheckSteps = 240;
    /// @brief 1 フレームの時間を、kTimeStep 以下の同じ長さの何歩に分けるか（0 秒なら 0 歩。長いフレームは kTimeStep × kMaxStepsPerFrame で切る）。
    [[nodiscard]] static std::uint32_t ComputeStepCount(float frameSeconds) {
        if (!(frameSeconds > 0.0f)) {
            return 0;
        }
        const float clamped = std::min(frameSeconds, kTimeStep * static_cast<float>(kMaxStepsPerFrame));
        return std::clamp(static_cast<std::uint32_t>(std::ceil(clamped / kTimeStep - 1.0e-4f)), 1u, kMaxStepsPerFrame);
    }

    /// @brief 谷から計算の初めの値を作る（AddComponent の直後に呼ぶ。作れなければ何もしない）。
    /// @param settledPath 落ち着いた水のファイル（plan_river_settled_water.md の ②。空なら読まない）。読めて、格子と照らし値が今の谷と合えば、
    ///                    その水から始める。無い・合わない時は、谷から作った水から始め、Warn を 1 つ出す
    void Setup(const ValleyData& data, const std::filesystem::path& settledPath = {});

    /// @brief 今の状態のバッファ（float4 = 深さ、深さ × x の速さ、深さ × z の速さ、0。まだ作っていなければ nullptr）。
    [[nodiscard]] const std::shared_ptr<Engine::GpuBuffer>& GetStateBuffer() const { return m_states[m_current]; }
    /// @brief 水面の点のバッファ（Engine の WaterSample の並び。枡ごとに 1 つ。WaterSurface::SetGpuSamples に SRV の番号を渡す。まだ作っていなければ nullptr。ws2）。
    [[nodiscard]] const std::shared_ptr<Engine::GpuBuffer>& GetSurfaceSamples() const { return m_surfaceSamples; }
    /// @brief 水面の点を渡す WaterSurface（ws2。OnStart でバッファを作った後に SetGpuSamples で渡す）。
    void SetWaterSurface(Engine::GameObjectHandle waterSurface) { m_waterSurface = waterSurface; }
    /// @brief 計算の格子（大きさと置き場所。Setup の後）。
    [[nodiscard]] const RiverShallowWater& GetGrid() const { return m_initial; }
    /// @brief 読み戻した今の水（kReadbackInterval 秒ごとに新しくなる。まだ 1 回も読めていなければ nullptr。釣りの浮きを流す。釣りを戻す段の問 1）。
    [[nodiscard]] const RiverShallowWater* GetLiveWater() const { return m_hasLive ? &m_live : nullptr; }

    /// @brief GPU の状態を CPU へ読み戻す間（秒）。
    static constexpr float kReadbackInterval = 0.25f;

private:
    void OnStart() override;
    void Update(float deltaTime) override;

    /// @brief 1 歩の頼みを積む。
    [[nodiscard]] bool DispatchStep(float timeStep);
    /// @brief 答え合わせを進める（GPU の歩が済んだら読み戻し、CPU と比べる）。
    void UpdateCheck();
    /// @brief 読み戻しを頼み、届いたら CPU の写しに入れる。
    void UpdateReadback(float deltaTime);

    RiverShallowWater m_initial;                                 ///< 初めの値（CPU。格子の大きさと置き場所も持つ）
    std::unique_ptr<RiverShallowWater> m_check;                  ///< 答え合わせの CPU の版（G01_WATER_CHECK のときだけ）
    std::shared_ptr<const Engine::ComputeShader> m_shader;
    std::array<std::shared_ptr<Engine::GpuBuffer>, 2> m_states;  ///< 状態（交互に使う）
    std::shared_ptr<Engine::GpuBuffer> m_fixed;                  ///< 川床と入口
    std::shared_ptr<Engine::GpuBuffer> m_surfaceSamples;         ///< 水面の点（計算の 1 歩ごとに書く。ws2）
    Engine::GameObjectHandle m_waterSurface;                     ///< 水面の点を渡す WaterSurface（ws2）
    std::uint32_t m_current = 0;
    std::uint32_t m_checkStepsDone = 0;
    Engine::GpuComputeReadbackHandle m_checkReadback;
    bool m_isCheckDone = false;
    RiverShallowWater m_live;                                    ///< 読み戻した今の水（CPU の写し）
    bool m_hasLive = false;
    Engine::GpuComputeReadbackHandle m_readback;
    bool m_isReadbackPending = false;
    float m_readbackTimer = 0.0f;
    std::vector<float> m_readbackBytes;                          ///< 読み戻しの受け皿（枡ごとに 4 つの float）
};
