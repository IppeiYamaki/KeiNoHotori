#pragma once

#include <cstdint>

#include "Engine/Render/RenderContext.h"

namespace Engine {
    class GraphicsDevice;
    class RenderSystem;
    enum class RenderViewId : std::uint8_t; ///< 視点の番号（定義は RenderFrame.h。8c-2）

    /// @brief 記録の束（7d の ③）。パスをどのコマンドリストに記録するか。RenderSystem が、束ごとにリストと遷移の列を持ち、束の頭でフレームの結び付けを置く。
    /// @note  並びは Shadow → Scene → Main の順でなければならない（AddPass が確かめる）。影の束はワーカーのスレッドが、場面の束は主が、並べて記録する。
    ///        後の束は、全部の束がそろってから主が記録する（「入る分だけ切り出す」パス（区画の残りを RenderContext::GetUsableRingBytes で数える物。Debug で編集用の視点も描くフレームは、メインの視点のこのパスが
    ///        編集用の視点の分を残す。8c-2）と、枡を借りるパスはここ）。ただし、場面の束も主が記録するので、場面の束のパスも枡の借りと資源の作成をしてよい
    ///        （SceneTargetPass が、消す色の変わったフレームに場面の的を作り直す。FW12-GPU-010 が縛るのは、ワーカーが記録する影の束だけ）。場面の束をワーカーへ
    ///        移すときは、その作り直しを束の前（主のスレッドで、束を開く前）へ移す（8 の段の書き残し）。
    enum class RecordingBatch : std::uint8_t {
        Shadow, ///< 影の束（ShadowPass。自分の的（影の絵）に描き、終わりに読む状態へ遷移させる。ワーカーが記録する）
        Scene,  ///< 場面の束（SceneTargetPass から TransparentPass まで。場面の的か出力に描く。主が記録する）
        Main,   ///< 後の束（既定。ParticlePass からのパスと Game のパス、最後に ImGuiPass（IRenderPass::IsDrawnLast）。全部の束がそろってから主が記録する）
        Count,
    };

    /// @brief 描画の 1 段（不透明、透明、スプライト、デバッグの線など）。RenderSystem が順に Draw を呼ぶ。
    class IRenderPass {
    public:
        virtual ~IRenderPass() = default;

        /// @brief パスが使う資源を作る。
        /// @param device       描画のデバイス
        /// @param renderSystem 標準のシェーダーと PSO のキャッシュを借りるための RenderSystem
        /// @return 成功したら true
        [[nodiscard]] virtual bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem) = 0;

        /// @brief パスの資源を解放する。何度呼んでもよい。
        virtual void Finalize() = 0;

        /// @brief フレームを開く前に、主のスレッドで呼ばれる（既定は何もしない）。フレームの外でしか作れない資源を、要求を見てから作るパスが使う。
        /// @param frame このフレームの描画の要求（並べ替えの前）
        virtual void PrepareFrame([[maybe_unused]] const RenderFrame& frame) {}

        /// @brief 描画命令を出す（CPP-VOC-006）。
        /// @param context この束の描画に使う借用の束（デバイス、コマンドリスト、遷移の列、RenderFrame）
        /// @note  描画の状態（ラスタライザー、ブレンド、深度）は PSO に焼いてあるので、パスは自分の PSO を置くだけでよく、戻す物は無い（D3D11 の「既定へ戻す」は無い）。
        ///        ルートシグネチャと FrameCB（b0）と LightCB（b8）とテクスチャの番号（白、影の絵、TLAS）と描く先は、RenderSystem が束の頭で置く（パスは置かない。
        ///        ルートの引数と描く先はコマンドリストをまたいで残らないので、パスは同じ束の中の前のパスにだけ頼る。7d の ③）。
        ///        描く先は RenderContext::BindTarget / BindBackBuffer で替える（BindBackBuffer は出力に戻す。Debug の出力は最後の的。8c-1。
        ///        描く状態への遷移と、ためたバリアを出してから置く。PSO の鍵の形式は
        ///        RenderContext::GetTargetColorFormat / GetTargetDepthFormat から取る）。パスが context.m_stateTracker にためた遷移は、パスの中で出し切る
        ///        （描く先を替えずに読む状態へ替えたときは ResourceStateTracker::Flush。RenderSystem がパスの後にアサートで見る）。
        ///        自分のルートシグネチャと PSO と Viewport を置いて戻さない物を描いたパスは、終わりに RenderSystem::RestoreFrameBindings で置き直す（後のパスのため。
        ///        Initialize で受けた RenderSystem& を持っておく。今の描く先の置き直し（BindTarget か BindBackBuffer）と影の絵の番号も含む）。ImGui の DX12 のバックエンドを
        ///        描く ImGuiPass は、最後に描くので置き直さない（8c-1）。
        ///        ワーカーのスレッドが記録する束（Shadow）のパスは、枡を借りず（GpuDescriptorHeap、DescriptorAllocator）、資源を作らず、遅延解放に渡さない
        ///        （どれも主だけ。アサートで止まる）。UploadRing の切り出しと PipelineStateCache::FindOrCreate はどのスレッドからでもよい（FW12-GPU-010）。
        virtual void Draw(RenderContext& context) = 0;

        /// @brief このパスを記録する束（7d の ③）。既定は後の束（Main）。影のパスは Shadow、場面の物を描くパスは Scene を返す。
        [[nodiscard]] virtual RecordingBatch GetRecordingBatch() const { return RecordingBatch::Main; }

        /// @brief 後の束の最後に描くか（8c-1。既定は false。true を返すパスは後の束（Main）で 1 つだけ。ImGuiPass が true を返す）。
        /// @note  RenderSystem::AddPass は、後から足したパスをこのパスの前に入れる（Debug でも Game のパスが最後の的に描かれ、Game の窓に出るように）。
        [[nodiscard]] virtual bool IsDrawnLast() const { return false; }

        /// @brief 編集用の視点（Debug の Scene の窓。RenderViewId::Editor。8c-2）にも描くか（既定は false。メインの視点にだけ描く）。
        /// @note  true を返すパスの Draw は、編集用の視点を描くフレームに、視点ごとに 1 回ずつ呼ばれる（Debug の Game の窓が見えないフレームは、メインの視点を描かないので、編集用の視点の 1 回だけ。2 回目は、後の束のリストの、メインの視点のパスの後、
        ///        最後に描くパスの前。RenderContext の視点（m_viewFrame と GetView）と出力（m_outputWidth / m_outputHeight / m_outputTarget）が、編集用の物になっている。
        ///        束（GetRecordingBatch）によらず、主のスレッドが記録する）。出力の大きさに合わせる的を自分で持つパスは、的を視点の番号ごとに持ち（OnResize の view）、
        ///        「1 フレームに 1 回」を前提にした書き込み（定数、並べ替え）を、Draw のたびに行うこと。Engine の標準のパスは、SpritePass（画面の 2D の四角は
        ///        メインの視点だけ）と ImGuiPass 以外が true を返す。Game が足すパスは、上書きして true を返した物だけが、編集用の視点にも描かれる。
        ///        Release では呼ばれない（編集用の視点が無い）。
        [[nodiscard]] virtual bool IsDrawnInEditorView() const { return false; }

        /// @brief パストレースの視点（RenderViewFrame::m_isPathTraced。Debug の「表示」の描き方。PT0）で、描くのを飛ばすか（既定は false。いつも描く）。
        /// @note  true を返すのは、場面の物を描くパス（影、不透明、草木、空、輪郭線、透明、粒、AO、体積の火、Scene の窓の格子）。パストレースの絵は PathTracePass が
        ///        作り、PostEffectPass の入力を差し替える。RenderSystem が、視点ごとに記録の loop（影と場面の束、後の束、編集用の視点）で飛ばす。Game が足すパスは
        ///        既定の false のまま、パストレースの視点でも記録される（場面の的に描くパスは、PostEffectPass が差し替えた的を読むので絵に出ない）。Release ではパストレースの視点が無いので、どのパスも飛ばされない。
        [[nodiscard]] virtual bool IsReplacedByPathTrace() const { return false; }

        /// @brief 視点の出力の大きさ（メインの視点は RenderSystem::GetOutputWidth。8c-1）が変わったときに呼ばれる（RenderSystem::ResizeOutput）。
        /// @param view   大きさが変わった視点（8c-2。出力の大きさに合わせる的は、視点ごとに持つ。RenderViewId::Editor は、Debug の Scene の窓の中身の大きさで、
        ///               RenderSystem::ResizeEditorOutput から来る。最初の 1 回は、編集用の組を作る合図）
        /// @param width  新しい幅（1 以上）
        /// @param height 新しい高さ（1 以上）
        /// @note  画面の大きさに合わせる RenderTarget を持つパスは、ここで RenderTarget::Resize を呼ぶ（RenderTarget は画面を知らない）。
        ///        前の Resize に失敗した的（IsCreated が false）は、Resize でなく Create で作り直す。
        virtual void OnResize(RenderViewId view, int width, int height) = 0;

        /// @brief 場面の的の多重サンプル（MSAA）のサンプルの数が変わったときに呼ばれる（RenderSystem::SetMsaaSampleCount。フレームの外。9aa）。既定は何もしない。
        /// @param sampleCount 新しい数（1、2、4、8 のうち、この GPU が扱える数。1 は MSAA なし）
        /// @note  多重サンプルの的を持つパス（SceneTargetPass）が、ここで的を作り直す。ほかのパスは、PSO の鍵のサンプルの数を今の描く先
        ///        （RenderContext::GetTargetSampleCount）から取るので、何もしなくてよい。
        virtual void OnMsaaSampleCountChanged([[maybe_unused]] std::uint32_t sampleCount) {}

        /// @brief GPU のマーカーの区切りに付ける名前（RenderSystem が、Draw を GpuMarkerScope で囲むときに使う）。
        /// @return パスより長く生きる 0 終端の文字列（リテラル）。nullptr は返さない（CPP-VOC-015）。既定は L"RenderPass"
        /// @note  Game のパスは、上書きしてクラスの名前を返すと、RenderDoc などのツールで見分けられる。
        [[nodiscard]] virtual const wchar_t* GetMarkerName() const { return L"RenderPass"; }
    };
} // namespace Engine
