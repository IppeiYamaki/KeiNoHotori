#pragma once

// シェーダーの読み直し（Debug だけ。FW12-DBG-001 の「囲む物」）の部品。元の .hlsl を実行中にコンパイルし、リフレクションで外から見える形を読む。
// D3D12 と DXC の型はヘッダに出さない（ShaderCompiler.cpp だけが include する。FW12-ARC-002 の趣旨）。そのため、Core の Application.h は
// ShaderReloadResult のためにこのヘッダを include してよい（D3D12 を含む RenderSystem.h は include しない）。
// シェーダーは DXC の SM 6.6 の DXIL なので、コンパイルとリフレクションは DXC（IDxcCompiler3、IDxcUtils::CreateReflection。リフレクションの口は
// ID3D12ShaderReflection）で行う（FW12-GPU-007）。
#if ENGINE_DEBUG_TOOLS

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Engine {
    /// @brief コンパイルするシェーダーの種類（ターゲットは vs_6_6、ps_6_6、ms_6_6、as_6_6、cs_6_6。FW12-GPU-007）。
    enum class ShaderStage : std::uint8_t {
        Vertex,
        Pixel,
        Mesh,          ///< メッシュシェーダー（7b。入力の署名は無く、出力は頂点シェーダーと同じく PS とのつなぎで見る）
        Amplification, ///< 増幅シェーダー（DOD-2 の ⑩。メッシュシェーダーの前に塊を選ぶ。署名は無く、cbuffer と資源だけを見る）
        Compute,       ///< 計算シェーダー（9e4。標準の計算のルートシグネチャの CS。署名は無く、cbuffer と資源とスレッドの数（[numthreads]）を見る）
    };

    /// @brief コンパイラーが出した 1 行（誤りか警告。UTF-8）。
    struct ShaderCompileMessage {
        bool m_isError = false; ///< 誤り（false なら警告）
        std::string m_text;     ///< 「<パス>(行,列): error: …」の形の 1 行（include の中の行は、主のファイルのフォルダを前に付ける）
    };

    /// @brief CompileShaderFile の結果。
    struct ShaderCompileOutput {
        std::vector<std::byte> m_bytecode;            ///< コンパイルしたバイトコード（失敗なら空）
        std::vector<ShaderCompileMessage> m_messages; ///< 誤りと警告の行（成功しても警告があれば入る）

        /// @brief コンパイルできたか。
        [[nodiscard]] bool IsSucceeded() const { return !m_bytecode.empty(); }
    };

    /// @brief cbuffer の変数 1 つ（名前、cbuffer の先頭からの位置と大きさ（バイト）、型）。
    struct ShaderVariableShape {
        std::string m_name;
        std::uint32_t m_offset = 0;
        std::uint32_t m_size = 0;
        std::uint32_t m_class = 0;    ///< D3D_SHADER_VARIABLE_CLASS の値（行列の行優先と列優先も分かれる）
        std::uint32_t m_type = 0;     ///< D3D_SHADER_VARIABLE_TYPE の値（float、int、uint など）
        std::uint32_t m_rows = 0;     ///< 行の数
        std::uint32_t m_columns = 0;  ///< 列の数
        std::uint32_t m_elements = 0; ///< 配列の要素の数（配列でなければ 0）
    };

    /// @brief cbuffer 1 つ（名前、種類、大きさ、変数の列）。使ったかの印（D3D_SVF_USED）は持たない（使い方で変わるため）。
    struct ShaderConstantBufferShape {
        std::string m_name;
        std::uint32_t m_type = 0; ///< D3D_CBUFFER_TYPE の値
        std::uint32_t m_size = 0;
        std::vector<ShaderVariableShape> m_variables;
    };

    /// @brief シェーダーに置く資源 1 つ（cbuffer、テクスチャ、サンプラーなど）。
    struct ShaderResourceShape {
        std::string m_name;
        std::uint32_t m_type = 0;      ///< D3D_SHADER_INPUT_TYPE の値
        std::uint32_t m_bindPoint = 0; ///< b・t・s の番号
        std::uint32_t m_bindCount = 0;
        std::uint32_t m_dimension = 0;  ///< D3D_SRV_DIMENSION の値
        std::uint32_t m_returnType = 0; ///< D3D_RESOURCE_RETURN_TYPE の値（テクスチャの要素の型）
        std::uint32_t m_flags = 0;      ///< D3D_SHADER_INPUT_FLAGS のうち、比べるサンプラーの印だけ（テクスチャの成分の数と、使い方で変わる印は持たない）
    };

    /// @brief 入力か出力の署名の要素 1 つ。署名の ReadWriteMask は持たない（使い方で変わるため）。
    struct ShaderSignatureElementShape {
        std::string m_semanticName;
        std::uint32_t m_semanticIndex = 0;
        std::uint32_t m_register = 0;
        std::uint32_t m_systemValueType = 0; ///< D3D_NAME の値（0 は SV_ でない要素）
        std::uint32_t m_componentType = 0;   ///< D3D_REGISTER_COMPONENT_TYPE の値
        std::uint8_t m_mask = 0;             ///< 要素の成分（x = 1、y = 2、z = 4、w = 8）
    };

    /// @brief シェーダーの外から見える形（C++ の側と食い違うかを確かめるのに使う）。
    struct ShaderInterface {
        std::vector<ShaderConstantBufferShape> m_constantBuffers;
        std::vector<ShaderResourceShape> m_resources;
        std::vector<ShaderSignatureElementShape> m_inputs;
        std::vector<ShaderSignatureElementShape> m_outputs;
        std::array<std::uint32_t, 3> m_threadGroupSize{}; ///< 計算シェーダーの [numthreads] の x、y、z（ほかの種類は 0。C++ が群の数をこれで割って決めるので、変われば読み直さない。9e4）
    };

    /// @brief シェーダーの読み直し（RenderSystem::ReloadShaders。Engine の標準の物と Game の物（8h））の結果。
    struct ShaderReloadResult {
        bool m_isReplaced = false;                ///< 全部を入れ替えたか（false なら、全部前のまま）
        int m_compiledFileCount = 0;              ///< コンパイルした .hlsl の数
        int m_errorCount = 0;                     ///< 誤りの数（同じ行は 1 つと数える）
        int m_warningCount = 0;                   ///< 警告の数（同じ行は 1 つと数える）
        double m_seconds = 0.0;                   ///< かかった秒
        std::vector<std::string> m_shownMessages; ///< 窓に出す最初の数行（失敗なら誤り、成功なら警告。kMaxShownShaderMessages 行まで）
    };

    /// @brief ShaderReloadResult::m_shownMessages に入れる行の数の上限。
    inline constexpr std::size_t kMaxShownShaderMessages = 8;

    /// @brief 元の .hlsl を、入口 main、シェーダーモデル 6.6、HLSL 2021 でコンパイルする（IDxcCompiler3。include は、自分のフォルダ → includeDirectories の順に探す）。
    /// @param sourcePath         .hlsl のパス（絶対パスにしてから渡す。誤りの行に、このパスが付く）
    /// @param stage              頂点かピクセルかメッシュか
    /// @param includeDirectories 自分のフォルダの次に include を探すフォルダ（-I。Game のシェーダー（8h）は Engine の元のフォルダ（EngineAssets/Shaders）を渡す。ビルドの規則と同じ並び）
    /// @return バイトコードと、誤りと警告の行。旗は Debug のビルドの DXC（-Od -Zi -Qembed_debug）と同じで、命令がビルドの .cso と同じになる。警告では失敗にしない
    [[nodiscard]] ShaderCompileOutput CompileShaderFile(const std::filesystem::path& sourcePath, ShaderStage stage, std::span<const std::filesystem::path> includeDirectories = {});

    /// @brief バイトコードの外から見える形を、リフレクション（IDxcUtils::CreateReflection）で読む。
    /// @return 読めなければ Error（API の名前と hr）を出して std::nullopt
    [[nodiscard]] std::optional<ShaderInterface> TryReflectShaderInterface(std::span<const std::byte> bytecode);

    /// @brief 読み直したシェーダーの形が、起動したときに読んだ .cso の形に収まるかを確かめる（C++ の側と食い違わないか）。
    /// @param built    起動したときに読んだ .cso の形
    /// @param reloaded 読み直したシェーダーの形
    /// @param stage    頂点かピクセルかメッシュか（頂点なら入力の署名（C++ の入力レイアウトの表が受け持つ）を、ピクセルなら出力の署名（C++ が置く描く先と組になる）を比べる。
    ///                 メッシュは cbuffer と資源だけ（入力の署名は無く、出力は PS とのつなぎで見る））
    /// @return 収まれば空。収まらなければ、何がどう違うかの 1 行の英文
    /// @note  使わなくなった cbuffer と資源は許す（コンパイラーは、使わない物をリフレクションから外すことがある）。新しく使い始めた cbuffer と資源、
    ///        cbuffer の大きさと変数の位置と型（行列の向きも）の変更、資源の番号と種類（比べるサンプラーか、テクスチャの要素の型）の変更、VS の入力
    ///        （SV_ でない要素）の変更、PS の出力（SV_TARGET の番号と成分、SV_DEPTH）の変更は断る。VS の出力と PS の入力は見ない（シェーダーの中だけで
    ///        決まるので、DescribeShaderLinkageConflict で行ごとに確かめる）。テクスチャの成分の数（Texture2D と Texture2D<float>）は見ない。
    [[nodiscard]] std::string DescribeShaderInterfaceConflict(const ShaderInterface& built, const ShaderInterface& reloaded, ShaderStage stage);

    /// @brief PS の入力（SV_ でない要素）が、VS（かメッシュシェーダー）の出力に収まるか（同じセマンティクス、番号、レジスタ、成分の型で、PS の成分を VS が出しているか）を確かめる。
    /// @return 収まれば空。収まらなければ、何が合わないかの 1 行の英文
    [[nodiscard]] std::string DescribeShaderLinkageConflict(const ShaderInterface& vertexShader, const ShaderInterface& pixelShader);
} // namespace Engine

#endif
