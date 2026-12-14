#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include <wrl/client.h>

#include "Engine/Graphics/ConstantBuffer.h"
#include "Engine/Graphics/ResourceStateTracker.h"
#include "Engine/Graphics/Vegetation/VegetationCulling.h"
#include "Engine/Render/IRenderPass.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Render/ShadowCasterDrawer.h"
#include "Engine/Render/VegetationItem.h"

struct ID3D12CommandSignature;

namespace Engine {
    class ComputeShader;
    class HiZPass;
    class PipelineStateCache;
    class Shader;
    class Texture;

    /// @brief 草木の型の要求（RenderQueue::GetVegetationItems）を、視点ごとに GPU でカリングして描くパス（9 の段の 9e2n の b②）。OpaquePass の後、SkyPass の前
    ///        （標準のパスの並びと理由は StandardRenderPasses.h）。
    /// @note  要求が無いフレームは、D3D12 を 1 回も呼ばない。あるフレームは、今の視点（RenderContext::GetView）で、次の順に記録する:
    ///        1. 型ごとの引数のバッファを「描く数 0」の引数に戻す（引数のひな形のバッファから、GPU の中で写す。リングを使わない。FW12-GPU-004）。
    ///        2. 計算シェーダー（VegetationCullCS。標準の計算のルートシグネチャ）を型ごとに 1 回流す。見える 1 本の番号を群（変種 × LOD）の見える列に書き、
    ///           その群の引数の「描く数」を足す（決まりは Graphics/Vegetation/VegetationCulling.h）。
    ///        3. 見える列を読む状態へ、引数を INDIRECT_ARGUMENT へ移し、群ごとに ExecuteIndirect（引数は DrawIndexedInstanced だけ）で描く。CPU は、見える数を知らない。
    ///        4. 見える列と引数とひな形を COMMON へ戻す（GpuBuffer の状態の決まり）。
    ///        描くシェーダーは標準の Vegetation（頂点は VegetationVS、ピクセルは Pbr と同じ物。レイの影のフレームは、その版）。Material は値とテクスチャだけを使う
    ///        （Material のシェーダーは使わない）。深度は比べて書き、混ぜない（混ぜて描く Material も、不透明として描く。切り抜きは効く）。両面の Material は裏も描く。
    ///        バッファの番号と群は、MaterialCB の写しの g_custom[0] に、群の LOD の段（「色分け: LOD の段」）は [1].x に書く（Material の自由な値のこの 2 か所は、草木では Engine が上書きする）。物の行列と影を受ける印は、物の表（b1 に、要求の番号を置く。DOD-1 の ③）。
    ///        視点が 2 つ（Debug の Scene の窓）のフレームは、視点ごとに 1〜4 を記録する（同じバッファを使い回す。主のスレッドが順に記録し、GPU も順に流す）。
    ///        草木は影を受ける。レイの影と遮蔽（AO）の加速構造には入らない（計画の問 9。レイの影のフレームの草木の影は、影の絵を重ねる。T1 の形 M）。
    ///        メインの視点で HiZPass がこのフレームの深度の山を作ってあれば、2 の計算シェーダーが山で隠れた 1 本も外す（遮蔽のカリング。DOD-2 の ⑦。
    ///        編集用の視点と、山の無いフレームは試さない）。
    ///        定数の切り出しでリングが溢れた要求は描かない（Error は UploadRing が出す。引数は「描く数 0」のままなので、状態は COMMON へ戻して終える）。
    ///        影を落とす印の型（VegetationItem::m_shouldCastShadows）は、影の束で、段ごとに光の箱（近い面では切らない）でカリングし直し、標準の
    ///        VegetationShadow（頂点 VegetationShadowVS、切り抜きの Material だけ ShadowCutoutPS）で深度だけを描く（IShadowCasterDrawer。ShadowPass が呼ぶ。
    ///        LOD はメインの視点のカメラの位置で選び、型の m_shadowLodShift だけ粗くする。ワーカーのスレッドで呼ばれるので、パスの持ち物を書き換えない。b③）。
    ///        レイの影のフレームも、同じ形で影の絵に描く（ShadowPass は物の要求を描かず、草木だけを描く。T1 の形 M）。
    ///        風（b③ の風）: 木の型（VegetationItem::m_hasTreeWind。形が風の重みの流れを持つ）は標準の VegetationTree / VegetationTreeShadow で描き、
    ///        スロット 5 に風の重みを置く。風の値と流れるノイズの絵の番号は、MaterialCB の写しの g_custom[1].yzw・[2]・[3].x に書く（WriteWindConstants）。
    class VegetationPass final : public IRenderPass, public IShadowCasterDrawer {
    public:
        /// @param hiZPass 深度の山のパス（借用。nullptr なら遮蔽で試さない。標準のパスの並びでは、このパスより先に足し、後に終える）
        explicit VegetationPass(const HiZPass* hiZPass = nullptr) : m_hiZPass(hiZPass) {}
        ~VegetationPass() override; ///< Finalize を呼ぶ（CPP-OWN-004）
        VegetationPass(const VegetationPass&) = delete;
        VegetationPass& operator=(const VegetationPass&) = delete;

        /// @brief 標準の Vegetation のシェーダーと PSO の表と 1×1 の白を借り、カリングの計算シェーダーを読み、ExecuteIndirect のコマンドシグネチャを作る。
        /// @return 成功したら true（どれかが無いか作れなければ Error を出して false）
        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) override;
        void Finalize() override;
        void Draw(RenderContext& context) override;
        void OnResize([[maybe_unused]] RenderViewId view, [[maybe_unused]] int width, [[maybe_unused]] int height) override {}
        [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"VegetationPass"; }
        /// @brief 編集用の視点（Debug の Scene の窓）にも描く（8c-2。視点ごとにカリングし直す）。
        [[nodiscard]] bool IsDrawnInEditorView() const override { return true; }
        [[nodiscard]] bool IsReplacedByPathTrace() const override { return true; } ///< パストレースの視点では描かない（PT0）
        [[nodiscard]] RecordingBatch GetRecordingBatch() const override { return RecordingBatch::Scene; } ///< 場面の束（7d の ③）

        /// @brief 影を落とす印の型を、段ごとにカリングして影の絵へ深度で描く（ShadowPass が影の束で呼ぶ。IShadowCasterDrawer。b③）。
        void DrawShadowCasters(RenderContext& context, const ShadowCasterTargets& targets) const override;
        /// @brief 影を落とす印の型の要求が、このフレームにあるか（影の束を描けるパスの時だけ。IShadowCasterDrawer。T1）。
        [[nodiscard]] bool HasShadowCasters(const RenderFrame& frame) const override;

    private:
        /// @brief この視点でカリングして描く 1 つの要求。
        /// @note  定数（16 バイト境界の構造体）を先頭に置く（後ろに置くと、前に詰め物が入って C4324 の警告になる）。
        struct PreparedItem {
            VegetationCullCB m_constants;           ///< この視点の、カリングの定数
            const VegetationItem* m_item = nullptr; ///< 借用（RenderQueue の列。Draw の間だけ）
            std::uint32_t m_groupCount = 0;         ///< 群の数（変種 × LOD）
            bool m_isReady = false;                 ///< カリングを流せたか（流せなかった要求は、描かない）
            /// 見える列・引数・ひな形の状態（場面の束は各バッファの物。影の束は、その束の中だけの写し。並べて記録する束の間では、
            /// 同じ資源の状態を 1 つの束だけが書く決まりなので（ResourceStateTracker.h）、影の束はバッファの状態を書かない。b③）
            TrackedResource* m_visibleState = nullptr;
            TrackedResource* m_argumentsState = nullptr;
            TrackedResource* m_templateState = nullptr;
        };

        /// @brief 引数を「描く数 0」に戻し、カリングの計算を流し、見える列と引数を読む状態へ移す（prepared の全部。状態は、どの道でも読む状態で終える）。
        ///        パスの持ち物を書き換えない（影の束のワーカーからも呼ぶ。状態は PreparedItem の 3 つを移す。b③）。hiZSrvIndex は深度の山の SRV（0 なら置かない）。
        static void RecordCulling(RenderContext& context, ID3D12PipelineState* cullPipelineState, std::uint32_t hiZSrvIndex, std::span<PreparedItem> prepared);
        /// @brief 要求のバッファ（見える列と引数とひな形）を COMMON へ戻す（GpuBuffer の状態の決まり）。
        static void ReturnBuffersToCommon(RenderContext& context, std::span<const PreparedItem> prepared);

        /// @brief 風の値を MaterialCB の写しの自由欄に書く（g_custom[1].yzw・[2]・[3].x。VegetationWind.hlsli の LoadVegetationWind と同じ並び。b③ の風）。
        static void WriteWindConstants(MaterialCB& constants, const VegetationItem& item, std::uint32_t noiseSrvIndex);

        /// @brief カリングの済んだ要求（m_isReady）を、群ごとに ExecuteIndirect で描く（リングが溢れたら、そこで止める）。
        void RecordDraws(RenderContext& context);

        const HiZPass* m_hiZPass = nullptr;                                  ///< 深度の山のパス（借用。nullptr なら遮蔽で試さない。DOD-2 の ⑦）
        GraphicsDevice* m_device = nullptr;                                  ///< 借用（Application が所有し、パスより後に解放する。コマンドシグネチャの遅延解放に使う）
        std::shared_ptr<Shader> m_shader;                                    ///< 標準の Vegetation のシェーダー（RenderSystem と共有する。PSO の鍵が指す）
        std::shared_ptr<Shader> m_shadowShader;                              ///< 標準の VegetationShadow のシェーダー（影の深度。b③）
        std::shared_ptr<Shader> m_treeShader;                                ///< 標準の VegetationTree のシェーダー（木の型。風の重みの流れを読む。b③ の風）
        std::shared_ptr<Shader> m_treeShadowShader;                          ///< 標準の VegetationTreeShadow のシェーダー（木の型の影）
        std::unique_ptr<Texture> m_windNoise;                                ///< 流れるノイズの絵（BuildVegetationWindNoise。Initialize で作る。無ければ波なし）
        RenderSystem* m_renderSystem = nullptr;                              ///< 借用（Finalize で影の描き手の登録を外す。b③）
        std::shared_ptr<ComputeShader> m_cullShader;                         ///< カリングの計算シェーダー（RenderSystem が Finalize まで持つ物を共有する）
        PipelineStateCache* m_pipelineStates = nullptr;                      ///< 借用（RenderSystem が持つ。パスを終えた後に手放す）
        const Texture* m_whiteTexture = nullptr;                             ///< 借用（テクスチャの無い Material の番号に置く 1×1 の白。同じ）
        Microsoft::WRL::ComPtr<ID3D12CommandSignature> m_commandSignature;   ///< ExecuteIndirect の形（DrawIndexedInstanced の引数だけ。ルートシグネチャは要らない）
        ConstantBuffer<MaterialCB> m_materialConstants;                      ///< b2（群ごとにリングに書いて置く。資源は持たない）
        std::uint32_t m_hiZSrvIndex = 0;                                     ///< この視点の深度の山の SRV の枡の番号（Draw が置く。山が無ければ 0）
        std::vector<PreparedItem> m_prepared;                                ///< この視点で描く要求（Draw のたびに作り直す。メモリは使い回す）
    };
} // namespace Engine
