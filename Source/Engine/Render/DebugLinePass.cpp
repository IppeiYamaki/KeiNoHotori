#include "Engine/Render/DebugLinePass.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>

#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/PipelineStateCache.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Graphics/VertexTypes.h"
#include "Engine/Render/DebugDraw.h"
#include "Engine/Render/RenderFrame.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief 線 1 本の頂点の大きさ（頂点 2 つ）。
        constexpr std::uint64_t kBytesPerLine = sizeof(VertexPositionColor) * 2;

        /// @brief 頂点をリングから切り出すときの境界（頂点バッファに 256 の境界は要らない）。
        constexpr std::uint32_t kVertexAlignment = 16;
    } // namespace

    DebugLinePass::DebugLinePass(const DebugDraw& debugDraw) : m_debugDraw(&debugDraw) {}

    DebugLinePass::~DebugLinePass() { Finalize(); }

    bool DebugLinePass::Initialize([[maybe_unused]] GraphicsDevice& device, RenderSystem& renderSystem) {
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
        // 線の PSO は起動時に作っておく（最初に線を描くフレームの遅れを避ける。シェーダーの読み直しで版が進んだら、Draw が新しい鍵で作り直す）
        if (m_pipelineStates->FindOrCreate(MakePipelineStateKey()) == nullptr) {
            Finalize(); // Error は PipelineStateCache が出す
            return false;
        }
        m_hasWarnedOverflow = false;
        m_vertexFrameNumber = 0;
        return true;
    }

    void DebugLinePass::Finalize() {
        m_pipelineStates = nullptr;
        m_shader.reset();
        m_vertexFrameNumber = 0;
    }

    void DebugLinePass::Draw(RenderContext& context) {
        ENGINE_ASSERT(m_pipelineStates != nullptr && m_shader != nullptr, "DebugLinePass is not initialized.");
        const std::span<const DebugLine> lines = m_debugDraw->GetLines();
        // 線が無いか、今の視点に線を描かない（Game の窓の上の帯の「デバッグの線」を外したメインの視点。8c-2）なら、何もしない
        if (lines.empty() || !context.m_viewFrame.m_shouldDrawDebugLines) {
            return;
        }
        // PSO を先に取る（作れない鍵のフレームは、リングを使わずに戻る。シェーダーの読み直しで版が進んだら、ここで新しい版の PSO を作る）
        ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreate(MakePipelineStateKey());
        if (pipelineState == nullptr) {
            return; // 作れない鍵（Error は PipelineStateCache が鍵ごとに 1 回出す）
        }
        // 線の頂点は、このフレームに初めて描く視点が書き、後の視点（Debug の編集用の視点。8c-2）は同じ番地を使う（線は world の値で、視点に依らない。
        // 2 回書くと、区画を線の分だけ 2 回使い、後の視点の定数が溢れる）
        UploadRing& ring = context.m_device.GetUploadRing();
        if (m_vertexFrameNumber != ring.GetFrameNumber()) {
            // 区画の残り（後の物のために残す枠を除く。RenderContext::GetUsableRingBytes）に入る分だけ書く（GetRemainingBytes は TryAllocate と同じ切り上げで数えるので、
            // 切った本数は必ず切り出せ、溢れの Error は出ない）
            const std::size_t lineCount = static_cast<std::size_t>(std::min<std::uint64_t>(lines.size(), context.GetUsableRingBytes(kVertexAlignment) / kBytesPerLine));
            if (lineCount < lines.size() && !m_hasWarnedOverflow) {
                ENGINE_LOG_WARN(std::format("DebugLinePass draws {} of {} lines: the rest do not fit in the UploadRing segment ({} bytes per frame, {} bytes kept for the later passes).",
                    lineCount, lines.size(), ring.GetBytesPerFrame(), context.m_reservedRingBytes));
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
                vertices[i * 2] = VertexPositionColor{ lines[i].m_start, lines[i].m_color };
                vertices[i * 2 + 1] = VertexPositionColor{ lines[i].m_end, lines[i].m_color };
            }
            m_vertexFrameNumber = ring.GetFrameNumber();
            m_vertexGpu = allocation->m_gpu;
            m_vertexLineCount = lineCount;
        }

        ID3D12GraphicsCommandList* const commandList = context.m_commandList;
        commandList->SetPipelineState(pipelineState);
        commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_LINELIST);
        D3D12_VERTEX_BUFFER_VIEW vertexBufferView{};
        vertexBufferView.BufferLocation = m_vertexGpu;
        vertexBufferView.SizeInBytes = static_cast<UINT>(m_vertexLineCount * kBytesPerLine);
        vertexBufferView.StrideInBytes = sizeof(VertexPositionColor);
        commandList->IASetVertexBuffers(0, 1, &vertexBufferView);
        commandList->DrawInstanced(static_cast<UINT>(m_vertexLineCount * 2), 1, 0, 0);
        // 深度の状態を戻す物は無い（PSO に焼いてある。次のパスは自分の PSO を置く）
    }

    PipelineStateKey DebugLinePass::MakePipelineStateKey() const {
        PipelineStateKey key{};
        key.m_shader = m_shader.get();
        key.m_shaderVersion = m_shader->GetVersion();
        key.m_rasterizer = RasterizerStateType::CullNone;     // 線には表裏が無い
        key.m_depthStencil = DepthStencilStateType::Disabled; // 深度を見ずに、いつも手前に描く
        key.m_blend = BlendStateType::Opaque;
        key.m_topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
        key.m_renderTargetFormat = GraphicsDevice::kBackBufferFormat;
        key.m_depthFormat = GraphicsDevice::kDepthFormat;
        key.m_sampleCount = 1; // 描く先はいつも出力（裏のバッファか、Debug の最後の的。どちらも 1 サンプル。9aa）
        return key;
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
