#include "Engine/Graphics/ShaderCompiler.h"

#if ENGINE_DEBUG_TOOLS

#include <array>
#include <format>
#include <string_view>
#include <system_error>

#include <Windows.h>
#include <d3d12shader.h>
#include <dxcapi.h>
#include <wrl/client.h>

#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

// 実行時のコンパイル（IDxcCompiler3）とリフレクション（IDxcUtils::CreateReflection）は、Windows SDK の DXC（dxcompiler.dll）を使う（FW12-GPU-007）。
// ENGINE_DEBUG_TOOLS の中だけに書くので、Release の exe は dxcompiler.dll を読み込まない（DLL は Directory.Build.targets が ENGINE_DEBUG_TOOLS の構成（Debug と Development）の出力に写す。
// DXIL の署名に dxil.dll も要る）。IID と CLSID は __uuidof と dxcapi.h の定義で渡すので、dxguid.lib はリンクしない。リフレクションの口は
// d3d12shader.h の ID3D12ShaderReflection
#pragma comment(lib, "dxcompiler.lib")

namespace Engine {
    namespace {
        /// @brief ビルド（Directory.Build.targets の DXC のコマンドの FrameworkDxcFlags）と同じ旗。命令がビルドの .cso と同じになる。
        ///        Debug は -Zi -Qembed_debug -Od、最適化ありで ENGINE_DEBUG_TOOLS の構成（Development。エンジン化の E0 ③）は -O3。
        ///        どちらかは Directory.Build.props が Debug だけに定義する ENGINE_SHADER_DEBUG_BUILD で選ぶ。-WX は付けない（ビルドに無いので、
        ///        ビルドで通る物が読み直しで落ちないように）。誤りの行は MSVC の形（<パス>(行,列) : error: …）で受け取る。
#if defined(ENGINE_SHADER_DEBUG_BUILD) && ENGINE_SHADER_DEBUG_BUILD
        constexpr std::array<const wchar_t*, 8> kShaderCompileArguments = { L"-HV", L"2021", L"-Zi", L"-Qembed_debug", L"-Od", L"-fdiagnostics-format=msvc", L"-E", L"main" };
#else
        constexpr std::array<const wchar_t*, 6> kShaderCompileArguments = { L"-HV", L"2021", L"-O3", L"-fdiagnostics-format=msvc", L"-E", L"main" };
#endif

        /// @brief DXC の口（初めて使うときに作り、プロセスの終わりまで持つ。シェーダーの読み直しは主のスレッドだけで行う）。
        struct DxcInstances {
            Microsoft::WRL::ComPtr<IDxcUtils> m_utils;
            Microsoft::WRL::ComPtr<IDxcCompiler3> m_compiler;
            Microsoft::WRL::ComPtr<IDxcIncludeHandler> m_includeHandler;
        };

        /// @brief DXC の口を返す。作れなければ Error（API の名前と hr）を出して nullptr（作り直しは試さない）。
        [[nodiscard]] const DxcInstances* TryGetDxc() {
            static const std::optional<DxcInstances> instances = []() -> std::optional<DxcInstances> {
                DxcInstances created;
                HRESULT result = ::DxcCreateInstance(CLSID_DxcUtils, IID_PPV_ARGS(created.m_utils.GetAddressOf()));
                if (FAILED(result)) {
                    ENGINE_LOG_ERROR(std::format("failed: DxcCreateInstance(CLSID_DxcUtils) (hr=0x{:08X}).", static_cast<unsigned int>(result)));
                    return std::nullopt;
                }
                result = ::DxcCreateInstance(CLSID_DxcCompiler, IID_PPV_ARGS(created.m_compiler.GetAddressOf()));
                if (FAILED(result)) {
                    ENGINE_LOG_ERROR(std::format("failed: DxcCreateInstance(CLSID_DxcCompiler) (hr=0x{:08X}).", static_cast<unsigned int>(result)));
                    return std::nullopt;
                }
                result = created.m_utils->CreateDefaultIncludeHandler(created.m_includeHandler.GetAddressOf());
                if (FAILED(result)) {
                    ENGINE_LOG_ERROR(std::format("failed: IDxcUtils::CreateDefaultIncludeHandler (hr=0x{:08X}).", static_cast<unsigned int>(result)));
                    return std::nullopt;
                }
                return created;
            }();
            return instances ? &*instances : nullptr;
        }

        /// @brief 署名の要素が SV_ でない（システムの値でない）ときの ShaderSignatureElementShape::m_systemValueType。
        constexpr std::uint32_t kNotSystemValue = static_cast<std::uint32_t>(D3D_NAME_UNDEFINED);

        /// @brief 資源の印のうち、比べる物（比べるサンプラーか）。テクスチャの成分の数は、読む成分を減らしても C++ の側は変わらないので見ない。
        ///        ほかの印は使い方で変わることがあるので見ない。
        constexpr std::uint32_t kComparedResourceFlags = static_cast<std::uint32_t>(D3D_SIF_COMPARISON_SAMPLER);

        /// @brief include の中の誤りの行は「Common.hlsli(行,列): …」の形でフォルダが付かないので、主のファイルのフォルダを前に付ける
        ///        （どのファイルの誤りかが、ログと窓で分かるように）。行の頭がパスでない行（「compilation failed; …」など）は、そのまま返す。
        [[nodiscard]] std::string PrefixIncludedFileFolder(const std::string& line, const std::filesystem::path& sourceFolder) {
            const std::size_t paren = line.find('(');
            if (paren == 0 || paren == std::string::npos) {
                return line;
            }
            const std::string_view head(line.data(), paren);
            // 絶対パス（主のファイル）と、空白を含む文（パスでない行）は、そのまま
            if (head.find(':') != std::string_view::npos || head.front() == '\\' || head.front() == '/' || head.find(' ') != std::string_view::npos) {
                return line;
            }
            const std::optional<std::filesystem::path> fileName = TryUtf8ToPath(head);
            if (!fileName) {
                return line;
            }
            return PathToUtf8(sourceFolder / *fileName) + line.substr(paren);
        }

        /// @brief 診断の 1 行の種類（「<パス>(行,列) : error: …」の error の所）。
        enum class DiagnosticKind : std::uint8_t {
            None,    ///< 診断の行でない（include の道筋、元の行、^ の印など）か、note
            Error,   ///< error と fatal error
            Warning, ///< warning
        };

        /// @brief DXC の 1 行が診断なら、その種類と「<パス>(行,列): error: …」の形に詰めた行を返す（MSVC の形の「) :  error:」の空白を詰める）。
        ///        位置の無い「error: …」と「warning: …」の行（検証の誤りなど）も診断にする。
        /// @note  パスに「)」が入ることがある（「DirectX12_Framework (2)」、「Program Files (x86)」）ので、位置の終わりは、後ろに「 : 」と診断の種類が
        ///        続く「)」にする（最初の「)」ではない）。
        [[nodiscard]] DiagnosticKind ParseDiagnosticLine(std::string_view line, std::string& outText) {
            struct Category {
                std::string_view m_name;
                DiagnosticKind m_kind;
            };
            static constexpr std::array<Category, 4> kCategories = { {
                { "fatal error:", DiagnosticKind::Error },
                { "error:", DiagnosticKind::Error },
                { "warning:", DiagnosticKind::Warning },
                { "note:", DiagnosticKind::None },
            } };
            const auto findCategory = [](std::string_view text) -> const Category* {
                for (const Category& category : kCategories) {
                    if (text.starts_with(category.m_name)) {
                        return &category;
                    }
                }
                return nullptr;
            };
            std::string_view location;
            std::string_view rest = line;
            const Category* found = findCategory(line);
            for (std::size_t closeParen = line.find(')'); found == nullptr && closeParen != std::string_view::npos; closeParen = line.find(')', closeParen + 1)) {
                // 「<パス>(行,列)」の後の「 : 」を飛ばし、診断の種類が続くかを見る
                std::size_t next = closeParen + 1;
                while (next < line.size() && line[next] == ' ') {
                    ++next;
                }
                if (next >= line.size() || line[next] != ':') {
                    continue;
                }
                ++next;
                while (next < line.size() && line[next] == ' ') {
                    ++next;
                }
                found = findCategory(line.substr(next));
                if (found != nullptr) {
                    location = line.substr(0, closeParen + 1);
                    rest = line.substr(next);
                }
            }
            if (found == nullptr || found->m_kind == DiagnosticKind::None) {
                return DiagnosticKind::None;
            }
            outText = location.empty() ? std::string(rest) : std::format("{}: {}", location, rest);
            return found->m_kind;
        }

        /// @brief DXC の誤りの文（UTF-8）を行に分け、診断の行だけを output に足す（元の行と ^ の印、include の道筋の行は足さない）。
        void AppendCompileMessages(std::string_view text, const std::filesystem::path& sourcePath, ShaderCompileOutput& output) {
            std::string_view all = text;
            // 終わりの NUL を除く
            while (!all.empty() && all.back() == '\0') {
                all.remove_suffix(1);
            }
            const std::filesystem::path sourceFolder = sourcePath.parent_path();
            std::size_t start = 0;
            while (start < all.size()) {
                std::size_t end = all.find('\n', start);
                if (end == std::string_view::npos) {
                    end = all.size();
                }
                std::string_view line = all.substr(start, end - start);
                while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) {
                    line.remove_suffix(1);
                }
                std::string diagnostic;
                const DiagnosticKind kind = ParseDiagnosticLine(line, diagnostic);
                if (kind != DiagnosticKind::None) {
                    ShaderCompileMessage message;
                    message.m_text = PrefixIncludedFileFolder(diagnostic, sourceFolder);
                    message.m_isError = kind == DiagnosticKind::Error;
                    output.m_messages.push_back(std::move(message));
                }
                start = end + 1;
            }
        }

        /// @brief 資源の種類の文字（b、t、s、u）。ログの「t3」のような番号の書き方に使う。
        [[nodiscard]] char ToRegisterLetter(std::uint32_t type) {
            switch (static_cast<D3D_SHADER_INPUT_TYPE>(type)) {
            case D3D_SIT_CBUFFER:
                return 'b';
            case D3D_SIT_SAMPLER:
                return 's';
            case D3D_SIT_UAV_RWTYPED:
            case D3D_SIT_UAV_RWSTRUCTURED:
            case D3D_SIT_UAV_RWBYTEADDRESS:
            case D3D_SIT_UAV_APPEND_STRUCTURED:
            case D3D_SIT_UAV_CONSUME_STRUCTURED:
            case D3D_SIT_UAV_RWSTRUCTURED_WITH_COUNTER:
                return 'u';
            default:
                return 't';
            }
        }

        /// @brief セマンティクスの名前を、英字の大文字小文字を区別せずに比べる（HLSL のセマンティクスは区別しない）。
        [[nodiscard]] bool IsSameSemanticName(std::string_view left, std::string_view right) {
            if (left.size() != right.size()) {
                return false;
            }
            for (std::size_t i = 0; i < left.size(); ++i) {
                const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
                if (lower(left[i]) != lower(right[i])) {
                    return false;
                }
            }
            return true;
        }

        [[nodiscard]] const ShaderSignatureElementShape* FindSignatureElement(const std::vector<ShaderSignatureElementShape>& elements, const ShaderSignatureElementShape& wanted) {
            for (const ShaderSignatureElementShape& element : elements) {
                if (IsSameSemanticName(element.m_semanticName, wanted.m_semanticName) && element.m_semanticIndex == wanted.m_semanticIndex) {
                    return &element;
                }
            }
            return nullptr;
        }

        /// @brief 署名を読む（入力か出力）。
        template <typename GetParameterDesc>
        [[nodiscard]] bool TryReadSignature(UINT count, GetParameterDesc getParameterDesc, std::vector<ShaderSignatureElementShape>& outElements) {
            for (UINT i = 0; i < count; ++i) {
                D3D12_SIGNATURE_PARAMETER_DESC desc{};
                const HRESULT result = getParameterDesc(i, &desc);
                if (FAILED(result)) {
                    ENGINE_LOG_ERROR(std::format("failed: ID3D12ShaderReflection::GetInputParameterDesc / GetOutputParameterDesc (hr=0x{:08X}).", static_cast<unsigned int>(result)));
                    return false;
                }
                ShaderSignatureElementShape element;
                element.m_semanticName = desc.SemanticName != nullptr ? desc.SemanticName : "";
                element.m_semanticIndex = desc.SemanticIndex;
                element.m_register = desc.Register;
                element.m_systemValueType = static_cast<std::uint32_t>(desc.SystemValueType);
                element.m_componentType = static_cast<std::uint32_t>(desc.ComponentType);
                element.m_mask = desc.Mask;
                outElements.push_back(std::move(element));
            }
            return true;
        }
    } // namespace

    ShaderCompileOutput CompileShaderFile(const std::filesystem::path& sourcePath, ShaderStage stage, std::span<const std::filesystem::path> includeDirectories) {
        ShaderCompileOutput output;
        // 主のファイルは絶対パスで渡す（相対パスだと、include を今のフォルダから探すことになる）
        std::error_code error;
        std::filesystem::path absolutePath = std::filesystem::absolute(sourcePath, error);
        if (error) {
            absolutePath = sourcePath;
        }
        const DxcInstances* dxc = TryGetDxc();
        if (dxc == nullptr) {
            output.m_messages.push_back({ true, "The shader compiler (dxcompiler.dll) is not available." });
            return output;
        }
        Microsoft::WRL::ComPtr<IDxcBlobEncoding> source;
        HRESULT result = dxc->m_utils->LoadFile(absolutePath.c_str(), nullptr, source.GetAddressOf());
        if (FAILED(result)) {
            // ファイルが無い、開けないなど（DX11-RES-008）
            output.m_messages.push_back({ true, std::format("failed: IDxcUtils::LoadFile (hr=0x{:08X}, {}).", static_cast<unsigned int>(result), PathToUtf8(absolutePath)) });
            return output;
        }
        const std::wstring sourceName = absolutePath.native();
        const std::wstring includeFolder = absolutePath.parent_path().native();
        // include は、自分のフォルダ → includeDirectories の順（-I を並べた順に探す。ビルドの規則（Directory.Build.targets）と同じ並び。8h）
        std::vector<std::wstring> includeFolders;
        includeFolders.reserve(includeDirectories.size());
        for (const std::filesystem::path& directory : includeDirectories) {
            includeFolders.push_back(directory.native());
        }
        std::vector<const wchar_t*> arguments(kShaderCompileArguments.begin(), kShaderCompileArguments.end());
        const wchar_t* target = L"ps_6_6";
        switch (stage) {
        case ShaderStage::Vertex:        target = L"vs_6_6"; break;
        case ShaderStage::Mesh:          target = L"ms_6_6"; break;
        case ShaderStage::Amplification: target = L"as_6_6"; break; // DOD-2 の ⑩
        case ShaderStage::Compute:       target = L"cs_6_6"; break; // 9e4
        case ShaderStage::Pixel:         break;
        }
        arguments.insert(arguments.end(), { L"-T", target, L"-I", includeFolder.c_str() });
        for (const std::wstring& folder : includeFolders) {
            arguments.insert(arguments.end(), { L"-I", folder.c_str() });
        }
        arguments.push_back(sourceName.c_str());
        const DxcBuffer buffer{ source->GetBufferPointer(), source->GetBufferSize(), DXC_CP_UTF8 };
        Microsoft::WRL::ComPtr<IDxcResult> compileResult;
        result = dxc->m_compiler->Compile(&buffer, arguments.data(), static_cast<UINT32>(arguments.size()), dxc->m_includeHandler.Get(), IID_PPV_ARGS(compileResult.GetAddressOf()));
        HRESULT status = result;
        if (SUCCEEDED(result)) {
            result = compileResult->GetStatus(&status);
        }
        if (FAILED(result)) {
            output.m_messages.push_back({ true, std::format("failed: IDxcCompiler3::Compile (hr=0x{:08X}, {}).", static_cast<unsigned int>(result), PathToUtf8(absolutePath)) });
            return output;
        }
        Microsoft::WRL::ComPtr<IDxcBlobUtf8> messages;
        if (SUCCEEDED(compileResult->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(messages.GetAddressOf()), nullptr)) && messages != nullptr && messages->GetStringLength() > 0) {
            AppendCompileMessages(std::string_view(messages->GetStringPointer(), messages->GetStringLength()), absolutePath, output);
        }
        Microsoft::WRL::ComPtr<IDxcBlob> code;
        const bool isCompiled = SUCCEEDED(status) && SUCCEEDED(compileResult->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(code.GetAddressOf()), nullptr)) && code != nullptr &&
            code->GetBufferSize() > 0;
        if (!isCompiled) {
            // 誤りの行の無い失敗は、API の名前と状態とパスの 1 行を誤りにする（DX11-RES-008）
            bool hasError = false;
            for (const ShaderCompileMessage& message : output.m_messages) {
                hasError = hasError || message.m_isError;
            }
            if (!hasError) {
                output.m_messages.push_back({ true, std::format("failed: IDxcCompiler3::Compile (status=0x{:08X}, {}).", static_cast<unsigned int>(status), PathToUtf8(absolutePath)) });
            }
            return output;
        }
        const auto* bytes = static_cast<const std::byte*>(code->GetBufferPointer());
        output.m_bytecode.assign(bytes, bytes + code->GetBufferSize());
        return output;
    }

    std::optional<ShaderInterface> TryReflectShaderInterface(std::span<const std::byte> bytecode) {
        const DxcInstances* dxc = TryGetDxc();
        if (dxc == nullptr) {
            return std::nullopt;
        }
        // .cso の DXIL のコンテナーを渡すと、その中のリフレクションの部分を読む
        const DxcBuffer buffer{ bytecode.data(), bytecode.size(), 0 };
        Microsoft::WRL::ComPtr<ID3D12ShaderReflection> reflection;
        HRESULT result = dxc->m_utils->CreateReflection(&buffer, IID_PPV_ARGS(reflection.GetAddressOf()));
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: IDxcUtils::CreateReflection (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            return std::nullopt;
        }
        D3D12_SHADER_DESC shaderDesc{};
        result = reflection->GetDesc(&shaderDesc);
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12ShaderReflection::GetDesc (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            return std::nullopt;
        }

        ShaderInterface shape;
        for (UINT i = 0; i < shaderDesc.ConstantBuffers; ++i) {
            ID3D12ShaderReflectionConstantBuffer* constantBuffer = reflection->GetConstantBufferByIndex(i);
            D3D12_SHADER_BUFFER_DESC bufferDesc{};
            result = constantBuffer->GetDesc(&bufferDesc);
            if (FAILED(result)) {
                ENGINE_LOG_ERROR(std::format("failed: ID3D12ShaderReflectionConstantBuffer::GetDesc (hr=0x{:08X}).", static_cast<unsigned int>(result)));
                return std::nullopt;
            }
            ShaderConstantBufferShape bufferShape;
            bufferShape.m_name = bufferDesc.Name != nullptr ? bufferDesc.Name : "";
            bufferShape.m_type = static_cast<std::uint32_t>(bufferDesc.Type);
            bufferShape.m_size = bufferDesc.Size;
            for (UINT v = 0; v < bufferDesc.Variables; ++v) {
                ID3D12ShaderReflectionVariable* variable = constantBuffer->GetVariableByIndex(v);
                D3D12_SHADER_VARIABLE_DESC variableDesc{};
                result = variable->GetDesc(&variableDesc);
                if (FAILED(result)) {
                    ENGINE_LOG_ERROR(std::format("failed: ID3D12ShaderReflectionVariable::GetDesc (hr=0x{:08X}).", static_cast<unsigned int>(result)));
                    return std::nullopt;
                }
                D3D12_SHADER_TYPE_DESC typeDesc{};
                result = variable->GetType()->GetDesc(&typeDesc);
                if (FAILED(result)) {
                    ENGINE_LOG_ERROR(std::format("failed: ID3D12ShaderReflectionType::GetDesc (hr=0x{:08X}).", static_cast<unsigned int>(result)));
                    return std::nullopt;
                }
                ShaderVariableShape variableShape;
                variableShape.m_name = variableDesc.Name != nullptr ? variableDesc.Name : "";
                variableShape.m_offset = variableDesc.StartOffset;
                variableShape.m_size = variableDesc.Size;
                variableShape.m_class = static_cast<std::uint32_t>(typeDesc.Class);
                variableShape.m_type = static_cast<std::uint32_t>(typeDesc.Type);
                variableShape.m_rows = typeDesc.Rows;
                variableShape.m_columns = typeDesc.Columns;
                variableShape.m_elements = typeDesc.Elements;
                bufferShape.m_variables.push_back(std::move(variableShape));
            }
            shape.m_constantBuffers.push_back(std::move(bufferShape));
        }
        for (UINT i = 0; i < shaderDesc.BoundResources; ++i) {
            D3D12_SHADER_INPUT_BIND_DESC bindDesc{};
            result = reflection->GetResourceBindingDesc(i, &bindDesc);
            if (FAILED(result)) {
                ENGINE_LOG_ERROR(std::format("failed: ID3D12ShaderReflection::GetResourceBindingDesc (hr=0x{:08X}).", static_cast<unsigned int>(result)));
                return std::nullopt;
            }
            shape.m_resources.push_back({
                bindDesc.Name != nullptr ? bindDesc.Name : "",
                static_cast<std::uint32_t>(bindDesc.Type),
                bindDesc.BindPoint,
                bindDesc.BindCount,
                static_cast<std::uint32_t>(bindDesc.Dimension),
                static_cast<std::uint32_t>(bindDesc.ReturnType),
                static_cast<std::uint32_t>(bindDesc.uFlags) & kComparedResourceFlags,
            });
        }
        const bool isSignatureRead =
            TryReadSignature(shaderDesc.InputParameters, [&](UINT index, D3D12_SIGNATURE_PARAMETER_DESC* desc) { return reflection->GetInputParameterDesc(index, desc); }, shape.m_inputs) && TryReadSignature(shaderDesc.OutputParameters, [&](UINT index, D3D12_SIGNATURE_PARAMETER_DESC* desc) { return reflection->GetOutputParameterDesc(index, desc); }, shape.m_outputs);
        if (!isSignatureRead) {
            return std::nullopt;
        }
        // 計算シェーダーの [numthreads]（ほかの種類は 0 が返る。9e4）
        UINT threadX = 0;
        UINT threadY = 0;
        UINT threadZ = 0;
        (void)reflection->GetThreadGroupSize(&threadX, &threadY, &threadZ);
        shape.m_threadGroupSize = { threadX, threadY, threadZ };
        return shape;
    }

    std::string DescribeShaderInterfaceConflict(const ShaderInterface& built, const ShaderInterface& reloaded, ShaderStage stage) {
        // 資源（cbuffer も入る）: 読み直した側の物は、起動したときの側にも同じ名前、種類、番号、数、次元、要素の型、印で無ければならない
        for (const ShaderResourceShape& resource : reloaded.m_resources) {
            const ShaderResourceShape* builtResource = nullptr;
            for (const ShaderResourceShape& candidate : built.m_resources) {
                if (candidate.m_name == resource.m_name) {
                    builtResource = &candidate;
                    break;
                }
            }
            if (builtResource == nullptr) {
                return std::format("resource {} ({}{}) is not used by the built shader", resource.m_name, ToRegisterLetter(resource.m_type), resource.m_bindPoint);
            }
            if (builtResource->m_bindPoint != resource.m_bindPoint || builtResource->m_bindCount != resource.m_bindCount) {
                return std::format("resource {}: {}{} x{} -> {}{} x{}", resource.m_name, ToRegisterLetter(builtResource->m_type), builtResource->m_bindPoint,
                    builtResource->m_bindCount, ToRegisterLetter(resource.m_type), resource.m_bindPoint, resource.m_bindCount);
            }
            if (builtResource->m_type != resource.m_type || builtResource->m_dimension != resource.m_dimension || builtResource->m_returnType != resource.m_returnType ||
                builtResource->m_flags != resource.m_flags) {
                return std::format("resource {}: the type changed (the kind, a comparison sampler or not, the dimension or the element type of a texture)", resource.m_name);
            }
        }
        // cbuffer: 両方にある物は、大きさが同じで、読み直した側の変数が全部、同じ名前、位置、大きさ、型で有ること
        for (const ShaderConstantBufferShape& buffer : reloaded.m_constantBuffers) {
            const ShaderConstantBufferShape* builtBuffer = nullptr;
            for (const ShaderConstantBufferShape& candidate : built.m_constantBuffers) {
                if (candidate.m_name == buffer.m_name) {
                    builtBuffer = &candidate;
                    break;
                }
            }
            if (builtBuffer == nullptr) {
                return std::format("cbuffer {} is not used by the built shader", buffer.m_name);
            }
            if (builtBuffer->m_type != buffer.m_type || builtBuffer->m_size != buffer.m_size) {
                return std::format("cbuffer {}: size {} -> {}", buffer.m_name, builtBuffer->m_size, buffer.m_size);
            }
            for (const ShaderVariableShape& variable : buffer.m_variables) {
                const ShaderVariableShape* builtVariable = nullptr;
                for (const ShaderVariableShape& candidate : builtBuffer->m_variables) {
                    if (candidate.m_name == variable.m_name) {
                        builtVariable = &candidate;
                        break;
                    }
                }
                if (builtVariable == nullptr) {
                    return std::format("cbuffer {}: variable {} is not in the built shader", buffer.m_name, variable.m_name);
                }
                if (builtVariable->m_offset != variable.m_offset || builtVariable->m_size != variable.m_size) {
                    return std::format("cbuffer {}: variable {} at {} ({} bytes) -> at {} ({} bytes)", buffer.m_name, variable.m_name, builtVariable->m_offset,
                        builtVariable->m_size, variable.m_offset, variable.m_size);
                }
                // 大きさの同じ型の変更（uint と float など）と、行列の向き（pragma pack_matrix）の変更も、C++ が書く値と食い違う
                if (builtVariable->m_class != variable.m_class || builtVariable->m_type != variable.m_type || builtVariable->m_rows != variable.m_rows ||
                    builtVariable->m_columns != variable.m_columns || builtVariable->m_elements != variable.m_elements) {
                    return std::format("cbuffer {}: the type of variable {} changed", buffer.m_name, variable.m_name);
                }
            }
        }
        // PS の出力（SV_TARGET の番号と成分、SV_DEPTH）: C++ が置く描く先と組になるので、起動したときの側にも同じ物で無ければならない。
        // PS の入力は VS の出力とのつなぎで決まり、C++ は受け持たないので、ここでは見ない（DescribeShaderLinkageConflict）
        if (stage == ShaderStage::Pixel) {
            for (const ShaderSignatureElementShape& output : reloaded.m_outputs) {
                const ShaderSignatureElementShape* builtOutput = FindSignatureElement(built.m_outputs, output);
                if (builtOutput == nullptr) {
                    return std::format("output {}{} is not in the built shader", output.m_semanticName, output.m_semanticIndex);
                }
                if (builtOutput->m_register != output.m_register || builtOutput->m_componentType != output.m_componentType || builtOutput->m_mask != output.m_mask) {
                    return std::format("output {}{}: register {} mask 0x{:X} -> register {} mask 0x{:X} (or its component type changed)", output.m_semanticName,
                        output.m_semanticIndex, builtOutput->m_register, builtOutput->m_mask, output.m_register, output.m_mask);
                }
            }
            return std::string();
        }
        // メッシュシェーダー（7b）は、入力アセンブラーの入力が無く（頂点は Bindless で読む）、出力は PS とのつなぎ（DescribeShaderLinkageConflict）で見るので、ここでは cbuffer と資源だけ
        // 増幅シェーダー（DOD-2 の ⑩）も署名が無い（payload は MS との組で、同じ .hlsli の構造体を両方が使う）ので、cbuffer と資源だけ
        if (stage == ShaderStage::Mesh || stage == ShaderStage::Amplification) {
            return std::string();
        }
        // 計算シェーダー（9e4）は署名が無いので、cbuffer と資源のほかは [numthreads] だけ（C++ が群の数をスレッドの数で割って決めるので、変われば C++ と食い違う）
        if (stage == ShaderStage::Compute) {
            if (built.m_threadGroupSize != reloaded.m_threadGroupSize) {
                return std::format("numthreads {}x{}x{} -> {}x{}x{}", built.m_threadGroupSize[0], built.m_threadGroupSize[1], built.m_threadGroupSize[2], reloaded.m_threadGroupSize[0],
                    reloaded.m_threadGroupSize[1], reloaded.m_threadGroupSize[2]);
            }
            return std::string();
        }
        // VS の入力（C++ の入力レイアウトの表が受け持つ）: SV_ でない要素は、起動したときの側にも同じレジスタ、成分の型、成分で無ければならない
        for (const ShaderSignatureElementShape& input : reloaded.m_inputs) {
            if (input.m_systemValueType != kNotSystemValue) {
                continue;
            }
            const ShaderSignatureElementShape* builtInput = FindSignatureElement(built.m_inputs, input);
            if (builtInput == nullptr) {
                return std::format("input {}{} is not in the built shader", input.m_semanticName, input.m_semanticIndex);
            }
            if (builtInput->m_register != input.m_register || builtInput->m_componentType != input.m_componentType || builtInput->m_mask != input.m_mask) {
                return std::format("input {}{}: register {} mask 0x{:X} -> register {} mask 0x{:X} (or its component type changed)", input.m_semanticName,
                    input.m_semanticIndex, builtInput->m_register, builtInput->m_mask, input.m_register, input.m_mask);
            }
        }
        return std::string();
    }

    std::string DescribeShaderLinkageConflict(const ShaderInterface& vertexShader, const ShaderInterface& pixelShader) {
        for (const ShaderSignatureElementShape& input : pixelShader.m_inputs) {
            // SV_Position、SV_IsFrontFace などは、VS の出力と組にならない（ラスタライザーが作る）
            if (input.m_systemValueType != kNotSystemValue) {
                continue;
            }
            const ShaderSignatureElementShape* output = FindSignatureElement(vertexShader.m_outputs, input);
            if (output == nullptr) {
                return std::format("pixel shader input {}{} is not written by the vertex shader", input.m_semanticName, input.m_semanticIndex);
            }
            if (output->m_register != input.m_register || output->m_componentType != input.m_componentType || (input.m_mask & ~output->m_mask) != 0) {
                return std::format("pixel shader input {}{} (register {} mask 0x{:X}) does not match the vertex shader output (register {} mask 0x{:X})",
                    input.m_semanticName, input.m_semanticIndex, input.m_register, input.m_mask, output->m_register, output->m_mask);
            }
        }
        return std::string();
    }
} // namespace Engine

#endif
