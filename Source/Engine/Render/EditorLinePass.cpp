#include "Engine/Render/EditorLinePass.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <vector>

#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/PipelineStateCache.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Graphics/VertexTypes.h"
#include "Engine/Render/DebugDraw.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Utility/Math/ColorSpace.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief 線 1 本の頂点の大きさ（頂点 2 つ）。
        constexpr std::uint64_t kBytesPerLine = sizeof(VertexPositionColor) * 2;

        /// @brief 頂点をリングから切り出すときの境界（DebugLinePass と同じ。頂点バッファに 256 の境界は要らない）。
        constexpr std::uint32_t kVertexAlignment = 16;

        /// @brief 区画の終わりに、線が必ず残す大きさ（定数の 1 枠。256 バイト）。線の後の PostEffectPass は、区画の残りを数えずに PostEffectCB を切り出す
        ///        （ParticlePass の kReservedTailBytes と同じ理由。区画の大きさは 512 の倍数なので、線の後の使用がこの大きさまでなら、256 の境界へ切り上げても入る）。
        constexpr std::uint64_t kReservedTailBytes = UploadRing::kDefaultAlignment;
        static_assert(sizeof(PostEffectCB) <= kReservedTailBytes, "The reserved tail must hold one PostEffectCB.");
    } // namespace

    EditorLinePass::~EditorLinePass() { Finalize(); }

    bool EditorLinePass::Initialize([[maybe_unused]] GraphicsDevice& device, RenderSystem& renderSystem) {
        if (m_pipelineStates != nullptr) {
            return true;
        }
        m_shader = renderSystem.GetStandardShader(StandardShader::DebugLine);
        if (m_shader == nullptr) {
            ENGINE_LOG_ERROR("failed: the standard DebugLine shader is not loaded.");
            Finalize();
            return false;
        }
        m_pipelineStates = &renderSystem.GetPipelineStateCache();
        m_hasWarnedOverflow = false;
        return true;
    }

    void EditorLinePass::Finalize() {
        m_pipelineStates = nullptr;
        m_shader.reset();
    }

    void EditorLinePass::Draw(RenderContext& context) {
        ENGINE_ASSERT(m_pipelineStates != nullptr && m_shader != nullptr, "EditorLinePass is not initialized.");
        const std::vector<DebugLine>& lines = context.m_frame.m_editorLines;
        // 編集用の視点だけに描く（メインの視点と、線の無いフレーム（Scene の窓の下の帯の「格子」を外している間）は何もしない）
        if (context.m_viewFrame.m_id != RenderViewId::Editor || lines.empty()) {
            return;
        }
        // PSO を先に取る（作れない鍵のフレームは、リングを使わずに戻る。描く先の形式ごとに、最初に描くときに作る。シェーダーの読み直しで版が進んだら、ここで新しい版の PSO を作る）
        ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreate(MakePipelineStateKey(context));
        if (pipelineState == nullptr) {
            return; // 作れない鍵（Error は PipelineStateCache が鍵ごとに 1 回出す）
        }
        // 区画の残り（後の物のために残す枠を除く。RenderContext::GetUsableRingBytes）から、後の PostEffectPass の定数の 1 枠を除いた分に入る線だけを書く
        // （GetRemainingBytes は TryAllocate と同じ切り上げで数えるので、切った本数は必ず切り出せ、溢れの Error は出ない）
        UploadRing& ring = context.m_device.GetUploadRing();
        const std::uint64_t remainingBytes = context.GetUsableRingBytes(kVertexAlignment);
        const std::uint64_t usableBytes = remainingBytes > kReservedTailBytes ? remainingBytes - kReservedTailBytes : 0;
        const std::size_t lineCount = static_cast<std::size_t>(std::min<std::uint64_t>(lines.size(), usableBytes / kBytesPerLine));
        if (lineCount < lines.size() && !m_hasWarnedOverflow) {
            ENGINE_LOG_WARN(std::format("EditorLinePass draws {} of {} lines: the rest do not fit in the UploadRing segment ({} bytes per frame).", lineCount, lines.size(),
                ring.GetBytesPerFrame()));
            m_hasWarnedOverflow = true;
        }
        if (lineCount == 0) {
            return;
        }
        const std::optional<UploadAllocation> allocation = ring.TryAllocate(lineCount * kBytesPerLine, kVertexAlignment);
        if (!allocation) {
            return; // 切り出せなかった（残りを数えてから切り出すので、ふつうは起きない。Error は UploadRing が出す）
        }
        // 頂点はこのフレームの区画に書く（この区画は、GraphicsDevice::BeginFrame がこの組のフェンスを待った後に頭に戻してあるので、GPU はもう読んでいない）
        VertexPositionColor* const vertices = static_cast<VertexPositionColor*>(allocation->m_cpu);
        for (std::size_t i = 0; i < lineCount; ++i) {
            // 線は場面の的（線形の色）に描くので、見た目の色を線形の値にして頂点に書く（9e1。DebugLinePass は合成の後の出力に描くので、見た目の色のまま）
            const auto color = ToShaderColor(lines[i].m_color);
            vertices[i * 2] = VertexPositionColor{ lines[i].m_start, color };
            vertices[i * 2 + 1] = VertexPositionColor{ lines[i].m_end, color };
        }

        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        commandList->SetPipelineState(pipelineState);
        commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_LINELIST);
        D3D12_VERTEX_BUFFER_VIEW vertexBufferView{};
        vertexBufferView.BufferLocation = allocation->m_gpu;
        vertexBufferView.SizeInBytes = static_cast<UINT>(lineCount * kBytesPerLine);
        vertexBufferView.StrideInBytes = sizeof(VertexPositionColor);
        commandList->IASetVertexBuffers(0, 1, &vertexBufferView);
        commandList->DrawInstanced(static_cast<UINT>(lineCount * 2), 1, 0, 0);
        // 深度の状態を戻す物は無い（PSO に焼いてある。次のパスは自分の PSO を置く）
    }

    PipelineStateKey EditorLinePass::MakePipelineStateKey(const RenderContext& context) const {
        PipelineStateKey key{};
        key.m_shader = m_shader.get();
        key.m_shaderVersion = m_shader->GetVersion();
        key.m_rasterizer = RasterizerStateType::CullNone;     // 線には表裏が無い
        key.m_depthStencil = DepthStencilStateType::ReadOnly; // 深度を比べるだけで書かない（手前の物に隠れる。線どうしは、後に描いた線が上に出る）
        key.m_blend = BlendStateType::Opaque;
        key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
        key.m_renderTargetFormat = context.GetTargetColorFormat();
        key.m_depthFormat = context.GetTargetDepthFormat();
        key.m_sampleCount = context.GetTargetSampleCount(); // 場面の的が多重サンプル（MSAA。9aa）なら 2 以上
        return key;
    }

    std::uint64_t EstimateEditorLineRingBytes(std::size_t lineCount) {
        // 頂点の分と、後の定数（PostEffectCB）を 256 の境界へ切り上げる余り（線の前は定数の後なので、16 の境界への切り上げは起きない）
        return lineCount == 0 ? 0 : static_cast<std::uint64_t>(lineCount) * kBytesPerLine + UploadRing::kDefaultAlignment;
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
