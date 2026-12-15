#include "Engine/Graphics/Shader.h"

#include <cstring>
#include <format>
#include <optional>
#include <utility>

#include "Engine/Utility/Assert.h"
#include "Engine/Utility/FileRead.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        /// @brief 読んだファイルの中身（文字列）を、バイトの列として見る。
        [[nodiscard]] std::span<const std::byte> AsBytes(const std::string& text) { return std::as_bytes(std::span<const char>(text.data(), text.size())); }
    } // namespace

    bool Shader::Load(const std::filesystem::path& vertexShaderPath, const std::filesystem::path& pixelShaderPath, std::span<const D3D12_INPUT_ELEMENT_DESC> inputLayout) {
        const std::optional<std::string> vertexShaderCode = TryReadFile(vertexShaderPath);
        if (!vertexShaderCode) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the vertex shader ({}).", PathToUtf8(vertexShaderPath)));
            Unload();
            return false;
        }
        const std::optional<std::string> pixelShaderCode = TryReadFile(pixelShaderPath);
        if (!pixelShaderCode) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the pixel shader ({}).", PathToUtf8(pixelShaderPath)));
            Unload();
            return false;
        }
        std::wstring name = vertexShaderPath.stem().wstring();
        name += L"+";
        name += pixelShaderPath.stem().wstring();
        return LoadFromBytecode(AsBytes(*vertexShaderCode), AsBytes(*pixelShaderCode), inputLayout, std::move(name));
    }

    bool Shader::LoadFromBytecode(std::span<const std::byte> vertexShaderCode, std::span<const std::byte> pixelShaderCode, std::span<const D3D12_INPUT_ELEMENT_DESC> inputLayout, std::wstring name) {
        if (vertexShaderCode.empty() || pixelShaderCode.empty()) {
            ENGINE_LOG_ERROR(std::format("failed: the shader bytecode is empty ({}).", WideToUtf8(name)));
            Unload();
            return false;
        }
        m_vertexShaderCode.assign(vertexShaderCode.begin(), vertexShaderCode.end());
        m_pixelShaderCode.assign(pixelShaderCode.begin(), pixelShaderCode.end());
        m_inputLayout.assign(inputLayout.begin(), inputLayout.end());
        // スキンの版、レイの影の版、メッシュシェーダーの版、増幅シェーダーの版は、前の中身に合わせた物なので手放す（持ち主が LoadSkinnedVariant などで足し直す。FW11 と同じ）
        m_skinnedVertexShaderCode.clear();
        m_skinnedInputLayout.clear();
        m_rayTracedShadowPixelShaderCode.clear();
        m_meshShaderCode.clear();
        m_skinnedMeshShaderCode.clear();
        m_amplificationShaderCode.clear();
        m_name = WideToUtf8(name);
        m_wideName = std::move(name);
        ++m_version;
        return true;
    }

    bool Shader::LoadSkinnedVariant(const std::filesystem::path& vertexShaderPath, std::span<const D3D12_INPUT_ELEMENT_DESC> inputLayout) {
        ENGINE_ASSERT(IsLoaded(), "Shader::LoadSkinnedVariant needs Load first.");
        ENGINE_ASSERT(!inputLayout.empty(), "Shader::LoadSkinnedVariant needs an input layout with the skin weights.");
        m_skinnedVertexShaderCode.clear();
        m_skinnedInputLayout.clear();
        const std::optional<std::string> vertexShaderCode = TryReadFile(vertexShaderPath);
        if (!vertexShaderCode) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the skinned vertex shader ({}).", PathToUtf8(vertexShaderPath)));
            return false;
        }
        return LoadSkinnedVariantFromBytecode(AsBytes(*vertexShaderCode), inputLayout);
    }

    bool Shader::LoadSkinnedVariantFromBytecode(std::span<const std::byte> vertexShaderCode, std::span<const D3D12_INPUT_ELEMENT_DESC> inputLayout) {
        ENGINE_ASSERT(IsLoaded(), "Shader::LoadSkinnedVariantFromBytecode needs Load first.");
        ENGINE_ASSERT(!inputLayout.empty(), "Shader::LoadSkinnedVariantFromBytecode needs an input layout with the skin weights.");
        m_skinnedVertexShaderCode.clear();
        m_skinnedInputLayout.clear();
        if (vertexShaderCode.empty()) {
            ENGINE_LOG_ERROR(std::format("failed: the skinned vertex shader bytecode is empty ({}).", m_name));
            return false;
        }
        m_skinnedVertexShaderCode.assign(vertexShaderCode.begin(), vertexShaderCode.end());
        m_skinnedInputLayout.assign(inputLayout.begin(), inputLayout.end());
        // PSO はバイトコードを焼くので、スキンの版が変わったら鍵の版も変える（読み直しで、スキンの版だけが変わったときも古い PSO と区別する）
        ++m_version;
        return true;
    }

    bool Shader::LoadRayTracedShadowVariant(const std::filesystem::path& pixelShaderPath) {
        ENGINE_ASSERT(IsLoaded(), "Shader::LoadRayTracedShadowVariant needs Load first.");
        m_rayTracedShadowPixelShaderCode.clear();
        const std::optional<std::string> pixelShaderCode = TryReadFile(pixelShaderPath);
        if (!pixelShaderCode) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the ray-traced shadow pixel shader ({}).", PathToUtf8(pixelShaderPath)));
            return false;
        }
        return LoadRayTracedShadowVariantFromBytecode(AsBytes(*pixelShaderCode));
    }

    bool Shader::LoadRayTracedShadowVariantFromBytecode(std::span<const std::byte> pixelShaderCode) {
        ENGINE_ASSERT(IsLoaded(), "Shader::LoadRayTracedShadowVariantFromBytecode needs Load first.");
        m_rayTracedShadowPixelShaderCode.clear();
        if (pixelShaderCode.empty()) {
            ENGINE_LOG_ERROR(std::format("failed: the ray-traced shadow pixel shader bytecode is empty ({}).", m_name));
            return false;
        }
        m_rayTracedShadowPixelShaderCode.assign(pixelShaderCode.begin(), pixelShaderCode.end());
        // スキンの版と同じく、版の中身が変わったら鍵の版も変える
        ++m_version;
        return true;
    }

    bool Shader::LoadMeshShaderVariant(const std::filesystem::path& meshShaderPath) {
        ENGINE_ASSERT(IsLoaded(), "Shader::LoadMeshShaderVariant needs Load first.");
        m_meshShaderCode.clear();
        const std::optional<std::string> meshShaderCode = TryReadFile(meshShaderPath);
        if (!meshShaderCode) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the mesh shader ({}).", PathToUtf8(meshShaderPath)));
            return false;
        }
        return LoadMeshShaderVariantFromBytecode(AsBytes(*meshShaderCode));
    }

    bool Shader::LoadMeshShaderVariantFromBytecode(std::span<const std::byte> meshShaderCode) {
        ENGINE_ASSERT(IsLoaded(), "Shader::LoadMeshShaderVariantFromBytecode needs Load first.");
        m_meshShaderCode.clear();
        if (meshShaderCode.empty()) {
            ENGINE_LOG_ERROR(std::format("failed: the mesh shader bytecode is empty ({}).", m_name));
            return false;
        }
        m_meshShaderCode.assign(meshShaderCode.begin(), meshShaderCode.end());
        // スキンの版と同じく、版の中身が変わったら鍵の版も変える（メッシュシェーダーの PSO もバイトコードを焼く）
        ++m_version;
        return true;
    }

    bool Shader::LoadSkinnedMeshShaderVariant(const std::filesystem::path& meshShaderPath) {
        ENGINE_ASSERT(IsLoaded(), "Shader::LoadSkinnedMeshShaderVariant needs Load first.");
        m_skinnedMeshShaderCode.clear();
        const std::optional<std::string> meshShaderCode = TryReadFile(meshShaderPath);
        if (!meshShaderCode) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the skinned mesh shader ({}).", PathToUtf8(meshShaderPath)));
            return false;
        }
        return LoadSkinnedMeshShaderVariantFromBytecode(AsBytes(*meshShaderCode));
    }

    bool Shader::LoadSkinnedMeshShaderVariantFromBytecode(std::span<const std::byte> meshShaderCode) {
        ENGINE_ASSERT(IsLoaded(), "Shader::LoadSkinnedMeshShaderVariantFromBytecode needs Load first.");
        m_skinnedMeshShaderCode.clear();
        if (meshShaderCode.empty()) {
            ENGINE_LOG_ERROR(std::format("failed: the skinned mesh shader bytecode is empty ({}).", m_name));
            return false;
        }
        m_skinnedMeshShaderCode.assign(meshShaderCode.begin(), meshShaderCode.end());
        ++m_version;
        return true;
    }

    bool Shader::LoadAmplificationShaderVariant(const std::filesystem::path& amplificationShaderPath) {
        ENGINE_ASSERT(IsLoaded(), "Shader::LoadAmplificationShaderVariant needs Load first.");
        m_amplificationShaderCode.clear();
        const std::optional<std::string> amplificationShaderCode = TryReadFile(amplificationShaderPath);
        if (!amplificationShaderCode) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the amplification shader ({}).", PathToUtf8(amplificationShaderPath)));
            return false;
        }
        return LoadAmplificationShaderVariantFromBytecode(AsBytes(*amplificationShaderCode));
    }

    bool Shader::LoadAmplificationShaderVariantFromBytecode(std::span<const std::byte> amplificationShaderCode) {
        ENGINE_ASSERT(IsLoaded(), "Shader::LoadAmplificationShaderVariantFromBytecode needs Load first.");
        m_amplificationShaderCode.clear();
        if (amplificationShaderCode.empty()) {
            ENGINE_LOG_ERROR(std::format("failed: the amplification shader bytecode is empty ({}).", m_name));
            return false;
        }
        m_amplificationShaderCode.assign(amplificationShaderCode.begin(), amplificationShaderCode.end());
        ++m_version;
        return true;
    }

    void Shader::Unload() {
        m_amplificationShaderCode.clear();
        m_skinnedMeshShaderCode.clear();
        m_meshShaderCode.clear();
        m_rayTracedShadowPixelShaderCode.clear();
        m_skinnedVertexShaderCode.clear();
        m_skinnedInputLayout.clear();
        m_vertexShaderCode.clear();
        m_pixelShaderCode.clear();
        m_inputLayout.clear();
        m_name.clear();
        m_wideName.clear();
    }
} // namespace Engine
