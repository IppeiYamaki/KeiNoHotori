#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>

#include <d3d12.h>
#include <wrl/client.h>

#include "Engine/Graphics/EnvironmentMap.h"
#include "Engine/Render/ShaderConstants.h"

namespace Engine {
    class AtmosphereTables;
    class GraphicsDevice;
    class ResourceStateTracker;
    struct LightData;
    struct SkySettings;

    /// @brief 環境の光を作る計算シェーダーの定数（EngineAssets/Shaders/EnvironmentBuild.hlsli の EnvironmentBuildBuffer（b12）と同じ並び。16 バイト。
    ///        EnvironmentLighting の計算のルートシグネチャのルート CBV で、EnvironmentPrefilterCS と EnvironmentHarmonicsCS が読む）。描画の表
    ///        （ShaderConstants.h の b0〜b10）とは別のルートシグネチャなので、ここに置く（番号は EnvironmentLighting.cpp の定数にだけ書く。AO の
    ///        AmbientOcclusionCB と同じ決まり。FW12-GPU-001）。どちらかを変えたら、同じコミットでもう一方も直す（DX11-CB-001）。
    struct alignas(16) EnvironmentBuildCB {
        std::uint32_t g_environmentOutputIndex = 0; ///< 書く先の UAV の枡の番号（キューブのミップの RWTexture2DArray か、球面調和の RWTexture2D）
        std::uint32_t g_environmentOutputSize = 0;  ///< キューブのミップの一辺の画素の数（球面調和では使わない）
        float g_environmentRoughness = 0.0f;        ///< キューブのミップの粗さ（ミップ / 一番下のミップの番号。0 なら向きそのものの 1 点）
        std::uint32_t g_environmentSampleCount = 0; ///< キューブのミップの GGX の点の数（粗さ 0 のミップは 1。球面調和では使わない）
    };
    static_assert(sizeof(EnvironmentBuildCB) == 16);

    /// @brief 空から作る環境の光（9e1c）を作る部品（RenderSystem が持つ。パスではない）。場面の空（SkyComponent の SkySettings）と平行光源から、
    ///        鏡面のキューブマップ（EnvironmentPrefilterCS。ミップ = 粗さ）と拡散の球面調和（EnvironmentHarmonicsCS）を、計算シェーダーで作る。
    /// @note  RenderSystem::Draw が前の束（FrameCB を書く前）で Build を呼ぶ。空の値のうち環境の光に効く欄（SkyCB の 7 つ。IsSameSkyEnvironment）が
    ///        前に作ったときと同じフレームは、何も記録しない（太陽が動かない場面では、作るのは最初の 1 回だけ。光の色か強さ、太陽の大きさか集まりだけが
    ///        変わったフレームも作り直さない）。作るフレームは、資源を UNORDERED_ACCESS へ遷移させ、
    ///        球面調和の 1 回と、7 回の Dispatch（ミップごと。小さいミップから）を流してから、PIXEL_SHADER_RESOURCE へ遷移させる（前の束の ResourceStateTracker。
    ///        影と場面の束は読むだけ。FW12-GPU-010）。
    ///        計算のルートシグネチャは自分で 1 本持つ（ルート CBV 2 本: b7 の空の値（描画と同じ番号 kSkyBufferSlot）と b12 の作る側の定数 +
    ///        CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED。AO と同じ形）。計算シェーダーの .cso は標準のシェーダーの表に入れず、Initialize で読む（Debug の F5 の
    ///        読み直しには入らない。AO と同じ）。主のスレッドだけで扱う。
    class EnvironmentLighting final {
    public:
        /// @brief ミップごとの GGX の点の数。ミップ 0（粗さ 0）は向きそのものの 1 点。ミップ 1（粗さ 1/6）は、反射の広がり（半分の点が約 3° の中）が
        ///        ミップ 1 の 1 画素（約 2.8°）と同じくらいで、点を増やしても効かないので 8 点。ミップ 2 以降は 32 点。
        ///        ミップ 1 は画素が多く（6,144）、内蔵の Intel（Iris Xe）で 32 点は 0.30 ms、8 点は 0.10 ms だった（9e1c の c③ で測った。FW12-GPU-011）。
        static constexpr std::array<std::uint32_t, EnvironmentMap::kMipCount> kPrefilterSampleCounts = { 1, 8, 32, 32, 32, 32, 32 };
        static_assert(kPrefilterSampleCounts[EnvironmentMap::kMipCount - 1] != 0, "EnvironmentMap::kMipCount を変えたら、kPrefilterSampleCounts の数も合わせる（足りない要素は 0 になり、シェーダーが 1 点として扱う）");
        /// @brief 一番下のミップの番号（FrameCB の g_environmentMaxMipLevel。粗さ 1 のミップ）。
        static constexpr float kMaxMipLevel = static_cast<float>(EnvironmentMap::kMipCount - 1);

        EnvironmentLighting() = default;
        ~EnvironmentLighting(); ///< Finalize を呼ぶ（CPP-OWN-004）
        EnvironmentLighting(const EnvironmentLighting&) = delete;
        EnvironmentLighting& operator=(const EnvironmentLighting&) = delete;

        /// @brief 資源、計算のルートシグネチャ、PSO 2 つを作る（shaderDirectory は Engine のシェーダーの .cso のフォルダ）。初期化済みなら何もせずに true を返す。
        /// @return 成功したら true（失敗したら Error を出し、作った物を手放して false。RenderSystem は起動を止める）
        [[nodiscard]] bool Initialize(GraphicsDevice& device, const std::filesystem::path& shaderDirectory);
        /// @brief 作った物を遅延解放の列へ渡す（作っていなければ何もしない）。
        void Finalize();

        /// @brief 空と環境の光が on か（SkySettings の m_isEnabled と m_isEnvironmentLightingEnabled が両方 true で、強さが 0 より大きい）。
        [[nodiscard]] static bool IsRequested(const SkySettings& sky);
        /// @brief 大気の表を読む空の、作り直しの最短の間隔（秒。9e2w の追加の問 6。問 7 の A の 0.25 秒と同じ）。
        static constexpr double kRebuildIntervalSeconds = 0.25;
        /// @brief このフレームに作り直すか（要る（IsRequested）のに、まだ作っていないか、空の値のうち環境の光に効く欄（IsSameSkyEnvironment）が前に作ったときと違う）。
        /// @param atmosphere 大気の表（表の版が変わったときも作り直す。9e2w の a③）
        /// @param nowSeconds 今の時刻（秒。Time::GetTotalTime）。空が on のときは、前に作ってから kRebuildIntervalSeconds たつまで作り直さない（待たせた変更は、たってから作り直して追いつく。9e2w の追加の問 6）
        [[nodiscard]] bool ShouldBuild(const SkySettings& sky, const LightData& light, const AtmosphereTables& atmosphere, double nowSeconds) const;
        /// @brief キューブマップと球面調和を作り直す（前の束で、ShouldBuild が true のフレームに呼ぶ）。
        /// @param nowSeconds 今の時刻（秒。ShouldBuild に渡した値。作れたら、間引きのために覚える）
        /// @return 作れたら true（リングから定数を切り出せなければ false で、何も記録せず、前に作った物（あれば）を残す）
        [[nodiscard]] bool Build(ID3D12GraphicsCommandList* commandList, ResourceStateTracker& tracker, const SkySettings& sky, const LightData& light, const AtmosphereTables& atmosphere, double nowSeconds);
        /// @brief 一度でも作ってあるか（作った後は、空が off になっても資源を残す）。
        [[nodiscard]] bool IsBuilt() const { return m_isBuilt; }
#if ENGINE_DEBUG_TOOLS
        /// @brief 作った回数（作り直すたびに増える。パストレースが場面の指紋に混ぜ、中身が替わったら蓄積をやり直す。Debug だけ。PT3）。
        [[nodiscard]] std::uint64_t GetBuildCount() const { return m_buildCount; }
#endif

        [[nodiscard]] EnvironmentMap& GetMap() { return m_map; }
        [[nodiscard]] const EnvironmentMap& GetMap() const { return m_map; }

    private:
        [[nodiscard]] bool CreateRootSignature();
        [[nodiscard]] bool CreatePipelineState(const std::filesystem::path& shaderDirectory, const char* fileName, const wchar_t* name, Microsoft::WRL::ComPtr<ID3D12PipelineState>& outState);

        GraphicsDevice* m_device = nullptr; ///< 借用（Initialize で受け取る）
        EnvironmentMap m_map;
        Microsoft::WRL::ComPtr<ID3D12RootSignature> m_rootSignature;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_prefilterPipelineState;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_harmonicsPipelineState;
        /// @brief 最後に作ったときの空の値（比べるのは環境の光に効く 7 つの欄。逆行列は使わない。Initialize で作る）。SkyCB は alignas(16) なので、値で持つとメンバーの並びによってクラスに詰め物が入り、
        ///        C4324 の警告になる（構成で並びが変わる）。別に持って、クラスの形に左右されないようにする
        std::unique_ptr<SkyCB> m_builtSky;
        double m_builtSeconds = 0.0; ///< 最後に作ったときの時刻（秒）
        bool m_isBuilt = false; ///< 一度でも作ったか
#if ENGINE_DEBUG_TOOLS
        std::uint64_t m_buildCount = 0; ///< 作った回数（GetBuildCount。Debug だけ）
#endif
    };
} // namespace Engine
