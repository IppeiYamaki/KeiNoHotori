#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

#include <d3d12.h>
#include <wrl/client.h>

#include "Engine/Graphics/GpuBuffer.h"
#include "Engine/Graphics/GpuReadback.h"
#include "Engine/Graphics/HiZOcclusion.h"
#include "Engine/Render/HiZPass.h"
#include "Engine/Render/OcclusionStats.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderItem.h"
#include "Engine/Render/RenderItemDrawer.h"
#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Vector3.h"

// ふつうの不透明の物の遮蔽のカリング（DOD-2 の ⑧'。頂点シェーダーの道。計画は LT12 の plan09/final_dod.md の「DOD-2 の続き」の P1〜P6）。
// 決まり:
// 1. 載せる組: 不透明のパスの、自動のインスタンス化の組（同じ Mesh・サブメッシュ・Material）のうち、どの要求も、鍵があり（RenderItem::m_occlusionKey）、
//    スキン・モーフが無く、LOD の段の替わり目の帯の外で、Material が切り抜きでない物（P2）。載せない組は、今までどおり描く。
// 2. 履歴: 視点ごとに、鍵（とサブメッシュの番号）の枠ごとに「前のフレームに見えた」の印を持つ（P4）。新しい鍵の枠は「見えた」扱い。履歴が使えない
//    （初め、窓の大きさ・MSAA の数が変わった、カメラが大きく動いた、枠の表を作り直した）視点は、全部「見えた」扱い（消しすぎない）。
// 3. 1 段目（不透明のパスの中）: 「見えた」の候補を描く。2 段目（深度の山の後の OpaqueLatePass）: 同じフレームの山で全部の候補を試し、見えた印を
//    履歴に書き、見えて 1 段目で描かなかった候補を描く。山の無い視点は、全部見えた扱い。描く命令は物 1 つに 1 つ（b1 の物の番号を入れる ExecuteIndirect。P3）。
// 4. MS の道の組（DOD-2 の ⑪）: 描く部品が 1 段目で塊ごとに AS で試し（前のフレームの山。履歴が使えない視点と、前のフレームの山の無い視点は試さず全部描く）、
//    組を覚える。2 段目で同じ組をもう 1 回起こし、AS が 1 段目の試しをやり直して、前のフレームの山で隠れていた塊だけを今のフレームの山で試して描く。
//    式は ModelMeshlet.hlsli の TestMeshletOcclusion。履歴のバッファは使わない。
// 計算シェーダーは EngineAssets/Shaders/OcclusionCullCS.hlsl（決まりを変えたら同じコミットで直す。CPU の写しは DecideOcclusionPhase1 と DecideOcclusionPhase2）。
namespace Engine {
    class ComputeShader;
    class GraphicsDevice;
    class HiZPass;
    class PipelineStateCache;
    class RenderSystem;
    class Shader;
    struct HiZFrame;
    struct RenderContext;

    /// @brief 計算シェーダーの 1 つの群のスレッドの数（OcclusionCullCS.hlsl の OCCLUSION_CULL_GROUP_SIZE と同じ）。
    inline constexpr std::uint32_t kOcclusionCullGroupSize = 64;
    /// @brief 候補の印: 新しい鍵の枠（1 段目で描く）。
    inline constexpr std::uint32_t kOcclusionCandidateFlagNew = 1;
    /// @brief 鍵の枠を、見なくなってから手放すまでの視点の回数。
    inline constexpr std::uint32_t kOcclusionSlotLifetime = 240;
    /// @brief 履歴を捨てるカメラの動き（1 フレームの位置の差 m と、向きの差の cos）。
    inline constexpr float kOcclusionCameraJumpDistance = 5.0f;
    inline constexpr float kOcclusionCameraJumpCosine = 0.866f; // 30°

    /// @brief 候補（GPU の並び。OcclusionCullCS.hlsl の OCCLUSION_CANDIDATE_BYTES）。
    struct OcclusionCandidateGpu final {
        std::uint32_t m_objectIndex = 0;
        std::uint32_t m_slot = 0;
        std::uint32_t m_flags = 0;
        std::uint32_t m_padding = 0;
        std::array<float, 4> m_sphere{}; ///< 囲む球（ワールドの中心と半径）
    };
    static_assert(sizeof(OcclusionCandidateGpu) == 32, "OcclusionCandidateGpu must match OCCLUSION_CANDIDATE_BYTES in OcclusionCullCS.hlsl.");

    /// @brief 組（GPU の並び。OcclusionCullCS.hlsl の OCCLUSION_GROUP_BYTES）。
    struct OcclusionGroupGpu final {
        std::uint32_t m_candidateStart = 0;
        std::uint32_t m_candidateCount = 0;
        std::uint32_t m_commandStart = 0; ///< 段の区画の中の命令の頭
        std::uint32_t m_indexCount = 0;
        std::uint32_t m_startIndex = 0;
        std::array<std::uint32_t, 3> m_padding{};
    };
    static_assert(sizeof(OcclusionGroupGpu) == 32, "OcclusionGroupGpu must match OCCLUSION_GROUP_BYTES in OcclusionCullCS.hlsl.");

    /// @brief 描く命令（ExecuteIndirect の 1 つ。b1 の物の番号と D3D12_DRAW_INDEXED_ARGUMENTS）。
    struct OcclusionDrawCommand final {
        std::uint32_t m_objectIndex = 0;
        D3D12_DRAW_INDEXED_ARGUMENTS m_draw{};
    };
    static_assert(sizeof(OcclusionDrawCommand) == 24, "OcclusionDrawCommand must match OCCLUSION_COMMAND_BYTES in OcclusionCullCS.hlsl.");

    /// @brief 計算シェーダーの定数（b11。OcclusionCullCS.hlsl の cbuffer OcclusionCullBuffer と同じ並び）。
    struct alignas(16) OcclusionCullCB final {
        std::uint32_t g_occCandidateOffset = 0;
        std::uint32_t g_occGroupOffset = 0;
        std::uint32_t g_occGroupCount = 0;
        std::uint32_t g_occPhase = 0;
        std::uint32_t g_occIsHistoryValid = 0;
        std::uint32_t g_occCommandBase = 0;
        std::uint32_t g_occCountBase = 0;
        std::uint32_t g_occCollectStats = 0;
        Matrix g_occHiZView;
        std::array<float, 4> g_occHiZProjection{};
        float g_occHiZScreenWidth = 0.0f;
        float g_occHiZScreenHeight = 0.0f;
        float g_occHiZNearZ = 0.0f;
        std::uint32_t g_occHiZMipCount = 0;
    };
    static_assert(sizeof(OcclusionCullCB) == 128, "OcclusionCullCB must match OcclusionCullBuffer in OcclusionCullCS.hlsl.");

    /// @brief 山の試しの値（GPU の並び。HiZ.hlsli の HiZTestParams。リングに書いて、MS の道の AS が読む。DOD-2 の ⑪）。
    struct HiZTestParamsGpu final {
        Matrix m_view;
        std::array<float, 4> m_projection{}; ///< 射影の (0,0)、(1,1)、(2,2)、(3,2)
        float m_screenWidth = 0.0f;
        float m_screenHeight = 0.0f;
        float m_nearZ = 0.0f;
        std::uint32_t m_mipCount = 0; ///< 0 なら試さない
    };
    static_assert(sizeof(HiZTestParamsGpu) == 96, "HiZTestParamsGpu must match LoadHiZTestParams in ModelMeshlet.hlsli.");

    /// @brief MS の道の遮蔽の段（MeshletOcclusionGpu::m_phase。ModelMeshlet.hlsli の MESHLET_OCCLUSION_PHASE_*）。
    inline constexpr std::uint32_t kMeshletOcclusionPhaseEarly = 1;
    inline constexpr std::uint32_t kMeshletOcclusionPhaseLate = 2;

    /// @brief MS の道の遮蔽の試しの値（GPU の並び。ModelMeshlet.hlsli の LoadMeshletOcclusion。視点と段ごとにリングへ 1 つ書き、MeshletCB の
    ///        g_meshletOcclusionIndex にリングの頭からの位置を入れる。DOD-2 の ⑪）。
    /// @note  1 段目: 前のフレームの山（m_previous）で隠れていない塊を描く。2 段目: 1 段目と同じ試しをやり直して、前のフレームの山で隠れていた塊だけを、
    ///        今のフレームの山（m_current。段の数が 0 なら試さず全部見えた扱い）で試して、見えた塊を描く。
    struct MeshletOcclusionGpu final {
        std::uint32_t m_phase = 0;           ///< kMeshletOcclusionPhaseEarly か kMeshletOcclusionPhaseLate
        std::uint32_t m_previousPyramid = 0; ///< 前のフレームの山の SRV
        std::uint32_t m_currentPyramid = 0;  ///< 今のフレームの山の SRV（2 段目だけ）
        std::uint32_t m_padding = 0;
        HiZTestParamsGpu m_previous;
        HiZTestParamsGpu m_current;
    };
    static_assert(sizeof(MeshletOcclusionGpu) == 208, "MeshletOcclusionGpu must match LoadMeshletOcclusion in ModelMeshlet.hlsli.");

    /// @brief CPU の試しの値を GPU の並びにする（params が nullptr なら段の数 0 の「試さない」）。
    [[nodiscard]] HiZTestParamsGpu MakeHiZTestParamsGpu(const HiZTestParams* params);

    /// @brief 1 段目で描くか（決まり 2・3。OcclusionCullCS.hlsl と同じ）。
    [[nodiscard]] constexpr bool DecideOcclusionPhase1(bool isHistoryValid, bool isNewSlot, bool wasVisible) { return !isHistoryValid || isNewSlot || wasVisible; }

    /// @brief 2 段目の結果（OcclusionCullCS.hlsl と同じ）。
    struct OcclusionPhase2Decision final {
        bool m_isVisibleNextHistory = false; ///< 履歴に書く「見えた」
        bool m_shouldDraw = false;           ///< 2 段目で描くか
    };
    [[nodiscard]] constexpr OcclusionPhase2Decision DecideOcclusionPhase2(bool drawnInPhase1, bool isOccluded) {
        return { !isOccluded, !isOccluded && !drawnInPhase1 };
    }

    /// @brief 鍵（と サブメッシュ）から枠の番号を引く表（CPU。視点の間で共有する。見なくなった枠は kOcclusionSlotLifetime の後に手放して使い回す）。
    class OcclusionSlotTable final {
    public:
        /// @brief 枠を引く（無ければ足す）。
        /// @return 枠の番号と、新しく足したか
        struct Result final {
            std::uint32_t m_slot = 0;
            bool m_isNew = false;
        };
        [[nodiscard]] Result FindOrAdd(std::uint64_t key, std::uint32_t subMeshIndex, std::uint64_t tick);
        /// @brief tick で見なくなって kOcclusionSlotLifetime を過ぎた枠を手放す。
        void Collect(std::uint64_t tick);
        /// @brief 枠の数（番号はこれより小さい）。
        [[nodiscard]] std::uint32_t GetSlotCount() const { return static_cast<std::uint32_t>(m_lastSeen.size()); }
        void Clear();

    private:
        std::unordered_map<std::uint64_t, std::uint32_t> m_slots; ///< 混ぜた鍵 → 枠
        std::vector<std::uint64_t> m_keys;                        ///< 枠 → 混ぜた鍵（手放すとき用）
        std::vector<std::uint64_t> m_lastSeen;                    ///< 枠ごとの、最後に見た tick
        std::vector<std::uint32_t> m_freeSlots;                   ///< 手放した枠
    };

    /// @brief ふつうの不透明の物の遮蔽のカリング（DOD-2 の ⑧'。OpaquePass が持ち、HiZPass と OpaqueLatePass が借りる）。
    class OcclusionCulling final {
    public:
        OcclusionCulling() = default;
        ~OcclusionCulling(); ///< Finalize を呼ぶ（CPP-OWN-004）
        OcclusionCulling(const OcclusionCulling&) = delete;
        OcclusionCulling& operator=(const OcclusionCulling&) = delete;

        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem);
        void Finalize();

        /// @brief フレームの前（フレームの外）。不透明の列の数から、命令・数・視点ごとの履歴のバッファを、このフレームに足りる大きさに作っておく
        ///        （GpuBuffer::Create はフレームの中で呼べない）。遮蔽が切ってあれば何もしない。
        void PrepareFrame(const RenderFrame& frame);

        /// @brief 視点の頭（不透明のパスの頭）。組を空にし、履歴が使えるかを決める。遮蔽が切ってあれば、この視点では組を受けない。
        void BeginView(RenderContext& context);

        /// @brief 描く部品の組（自動のインスタンス化の組）を受ける（決まり 1）。受けたら true（描く部品は描かない）。
        ///        PrepareFrame で作ったバッファに入りきらない組は受けない（描く部品がふつうに描く）。
        [[nodiscard]] bool TryAddRun(const RenderContext& context, std::span<const RenderItem> run);

        /// @brief 1 段目（候補を試し、前のフレームに見えた物を描く）。不透明のパスの終わりに呼ぶ。
        void RecordPhase1(RenderContext& context, RenderItemDrawer& drawer);

        /// @brief 2 段目（同じフレームの山で試し、履歴を書き、新しく見えた物を描く）。hiZ が nullptr なら全部見えた扱い。
        void RecordPhase2(RenderContext& context, RenderItemDrawer& drawer, const HiZFrame* hiZ);

        /// @brief context の視点に、このフレームの候補（MS の道の組も）があるか（HiZPass が山を作るかを決める）。
        [[nodiscard]] bool HasCandidates(const RenderContext& context) const;

        /// @brief 前のフレームの山を引くパス（借用。MS の道の遮蔽。DOD-2 の ⑪）。StandardRenderPasses が HiZPass を作った後に置く。
        void SetHiZPass(const HiZPass* hiZPass) { m_hiZPass = hiZPass; }

        /// @brief MS の道の組を 1 段目で描く前に呼ぶ（DOD-2 の ⑪）。遮蔽で試すなら、試しの値（MeshletOcclusionGpu）のリングの位置を返し、組を 2 段目のために覚える。
        /// @return 試さない（遮蔽が切ってある、前のフレームの山が無い、履歴が使えない（決まり 2）、リングが溢れた）なら std::nullopt（組は全部描く）
        [[nodiscard]] std::optional<std::uint32_t> AddMeshShaderRun(RenderContext& context, std::span<const RenderItem> run);

        /// @brief メインの視点の、数フレーム前の数。
        [[nodiscard]] const OcclusionStats& GetStats() const { return m_stats; }

    private:
        /// @brief 視点ごとの値。
        struct ViewState final {
            std::unique_ptr<GpuBuffer> m_history; ///< 枠ごとの「見えた」（生の UAV）
            std::uint32_t m_historyCapacity = 0;  ///< 履歴の枠の数
            Matrix m_lastView;                    ///< 前の視点のビュー
            int m_lastWidth = 0;
            int m_lastHeight = 0;
            std::uint32_t m_lastSampleCount = 0;
            bool m_hasFrame = false;                     ///< 前に描いたか
            bool m_isHistoryValid = false;               ///< この視点の今のフレームの履歴が使えるか
            bool m_isActive = false;                     ///< この視点で、このフレームに組を受けているか
            std::vector<const RenderItem*> m_groupItems; ///< 組の頭の要求（描く部品が状態を置く）
            std::vector<OcclusionGroupGpu> m_groups;
            std::vector<OcclusionCandidateGpu> m_candidates;
            std::uint32_t m_candidateOffset = 0; ///< リングに書いた候補の頭（1 段目で書き、2 段目も読む）
            std::uint32_t m_groupOffset = 0;
            bool m_isUploaded = false;
            // MS の道の遮蔽（DOD-2 の ⑪）
            std::optional<HiZFrame> m_meshShaderHistory;                    ///< 1 段目で試した前のフレームの山（2 段目も同じ物で試し直す。無ければ試さない）
            std::optional<std::uint32_t> m_meshShaderEarlyOffset;           ///< 1 段目の試しの値のリングの位置（最初の組で書く）
            std::vector<std::span<const RenderItem>> m_meshShaderRuns;      ///< 1 段目で試した組（2 段目でもう 1 回起こす）
            bool m_hasMeshShaderRuns = false;                               ///< この視点で MS の道の組を描いたか（試さなかった組も。山を作るかを決める）
        };

        [[nodiscard]] ViewState* FindView(const RenderContext& context);
        [[nodiscard]] const ViewState* FindView(const RenderContext& context) const;
        /// @brief 命令と数のバッファを、候補の数と組の数に足りる大きさにする（足りなければ作り直す。フレームの外で呼ぶ）。
        void EnsureBuffers(std::uint32_t candidateCount, std::uint32_t groupCount);
        /// @brief 視点の履歴のバッファを、枠の数に足りる大きさにする（作り直したら、その視点の履歴は使えない。フレームの外で呼ぶ）。
        void EnsureHistory(ViewState& view, std::uint32_t slotCount);
        /// @brief 段を記録する（計算シェーダーを流し、組ごとに ExecuteIndirect で描く）。
        void RecordPhase(RenderContext& context, RenderItemDrawer& drawer, ViewState& view, std::uint32_t phase, const HiZFrame* hiZ);
        /// @brief 読み戻しの済んだ数を受け取る。
        void PollStats();

        /// @brief MS の道の 2 段目（同じ組をもう 1 回起こす。DOD-2 の ⑪）。
        void RecordMeshShaderLate(RenderContext& context, RenderItemDrawer& drawer, ViewState& view, const HiZFrame* hiZ);

        GraphicsDevice* m_device = nullptr;             ///< 借用
        RenderSystem* m_renderSystem = nullptr;         ///< 借用
        const HiZPass* m_hiZPass = nullptr;             ///< 借用（MS の道の遮蔽の前のフレームの山。DOD-2 の ⑪）
        PipelineStateCache* m_pipelineStates = nullptr; ///< 借用
        std::shared_ptr<ComputeShader> m_cullShader;
        Microsoft::WRL::ComPtr<ID3D12CommandSignature> m_commandSignature;
        std::unique_ptr<GpuBuffer> m_commands;                       ///< 命令（2 段分の区画。生の UAV）
        std::unique_ptr<GpuBuffer> m_counts;                         ///< 組ごとの命令の数（2 段分。生の UAV）
        std::unique_ptr<GpuBuffer> m_statsBuffer;                    ///< メインの視点の数え札（生の UAV。4 つ）
        std::uint32_t m_commandCapacity = 0;                         ///< 1 段の命令の数の上限
        std::vector<RenderItemDrawer::IndirectDraw> m_indirectDraws; ///< 段ごとの間接の描画の組（毎回使い回す）
        std::uint32_t m_groupCapacity = 0;                           ///< 1 段の組の数の上限
        std::array<ViewState, static_cast<std::size_t>(RenderViewId::Count)> m_views;
        OcclusionSlotTable m_slots;
        std::uint64_t m_tick = 0; ///< BeginView の回数（枠の手放しに使う）
        GpuReadback m_readback;
        std::vector<GpuReadbackTicket> m_statsTickets;
        std::uint64_t m_statsFrame = 0; ///< メインの視点の 2 段目の回数（数の読み戻しを間引く）
        OcclusionStats m_stats;
    };
} // namespace Engine
