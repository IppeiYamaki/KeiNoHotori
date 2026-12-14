#include "Engine/Graphics/ComputeShader.h"

#include <format>
#include <optional>
#include <utility>

#if ENGINE_DEBUG_TOOLS
#include <array>
#include <string_view>

#include "Engine/Graphics/GpuCompute.h"
#include "Engine/Graphics/ShaderCompiler.h"
#endif
#include "Engine/Utility/FileRead.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    bool ComputeShader::Load(const std::filesystem::path& computeShaderPath) {
        const std::optional<std::string> code = TryReadFile(computeShaderPath);
        if (!code) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the compute shader ({}).", PathToUtf8(computeShaderPath)));
            Unload();
            return false;
        }
        return LoadFromBytecode(std::as_bytes(std::span<const char>(code->data(), code->size())), computeShaderPath.stem().wstring());
    }

    bool ComputeShader::LoadFromBytecode(std::span<const std::byte> computeShaderCode, std::wstring name) {
        if (computeShaderCode.empty()) {
            ENGINE_LOG_ERROR(std::format("failed: the compute shader bytecode is empty ({}).", WideToUtf8(name)));
            Unload();
            return false;
        }
        m_code.assign(computeShaderCode.begin(), computeShaderCode.end());
        m_name = WideToUtf8(name);
        m_wideName = std::move(name);
        ++m_version;
        return true;
    }

    void ComputeShader::Unload() { m_code.clear(); }

#if ENGINE_DEBUG_TOOLS
    namespace {
        /// @brief 標準の計算のルートシグネチャで、Engine の cbuffer が置いてある register の番号と、その HLSL の名前。
        struct EngineConstantBufferSlot {
            std::uint32_t m_bindPoint = 0;
            std::string_view m_name;
        };
        /// @brief b0 は Common.hlsli の FrameBuffer、b12 は ComputeCommon.hlsli の ComputeIndexBuffer（HLSL の名前を変えたら、ここも直す）。
        constexpr std::array<EngineConstantBufferSlot, 2> kEngineConstantBufferSlots = { {
            { kGpuComputeFrameConstantsSlot, "FrameBuffer" },
            { kGpuComputeIndicesSlot, "ComputeIndexBuffer" },
        } };
    } // namespace

    void ComputeShader::ApplyReflectedInterface(const ShaderInterface& shape) {
        std::uint32_t constantsByteSize = 0;
        for (const ShaderResourceShape& resource : shape.m_resources) {
            if (resource.m_type != static_cast<std::uint32_t>(D3D_SIT_CBUFFER)) {
                continue;
            }
            if (resource.m_bindPoint == kGpuComputeConstantsSlot) {
                // 資源の行は名前と番号、cbuffer の行は名前と大きさを持つので、名前で引く
                for (const ShaderConstantBufferShape& constantBuffer : shape.m_constantBuffers) {
                    if (constantBuffer.m_name == resource.m_name) {
                        constantsByteSize = constantBuffer.m_size;
                    }
                }
                continue;
            }
            for (const EngineConstantBufferSlot& slot : kEngineConstantBufferSlots) {
                if (resource.m_bindPoint == slot.m_bindPoint && resource.m_name != slot.m_name) {
                    ENGINE_LOG_ERROR(std::format("The compute shader {} declares the constant buffer {} at b{}, where the standard compute root signature binds {}. The shader reads "
                                                 "those values instead of its own; declare its constant buffer with register(ENGINE_COMPUTE_CONSTANTS_REGISTER).",
                        m_name, resource.m_name, resource.m_bindPoint, slot.m_name));
                }
            }
        }
        m_constantsByteSize = constantsByteSize;
    }
#endif
} // namespace Engine
