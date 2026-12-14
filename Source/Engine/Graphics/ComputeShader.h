#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <d3d12.h>

namespace Engine {
#if ENGINE_DEBUG_TOOLS
    struct ShaderInterface; // ShaderCompiler.h（Debug の道具のリフレクションで読んだ形）
#endif

    /// @brief 計算シェーダー 1 本（DXC の .cso の DXIL）と版（9e4。Engine の計算の土台）。
    /// @note  描画の Shader と同じく、バイトコードを持つだけで、デバイスも Bind も無い（PipelineStateCache::FindOrCreateCompute が、標準の計算のルートシグネチャ
    ///        （ComputeRootSignature）で PSO を作る）。読み込みのたびに版（GetVersion）が進み、PSO の鍵が古い PSO と区別する。
    ///        CS は ComputeCommon.hlsli を include し、標準の計算のルートシグネチャ（b0 の FrameCB、b11 の定数、b12 の資源の番号）に従う（FW12-GPU-001・007）。
    ///        PSO の鍵は ComputeShader の番地と版なので、PSO の表に鍵が残っている間は手放さない（持ち主が RenderSystem か AssetManager の Finalize まで持つ）。
    class ComputeShader final {
    public:
        ComputeShader() = default;
        ~ComputeShader() = default;
        ComputeShader(const ComputeShader&) = delete;
        ComputeShader& operator=(const ComputeShader&) = delete;

        /// @brief .cso を読んで持つ。読み込み済みなら作り直す（版が進む）。
        /// @return 成功したら true（失敗したら Error を出し、Unload した空のシェーダーにして false）
        [[nodiscard]] bool Load(const std::filesystem::path& computeShaderPath);

        /// @brief コンパイル済みのバイトコードから持つ（Load の .cso を読んだ後の所。シェーダーの読み直しも使う）。
        /// @param name 名前（PSO の名前とログに出す。Load では .cso の名前（拡張子なし））
        /// @return 空のバイトコードは Error を出して false（Unload する）
        [[nodiscard]] bool LoadFromBytecode(std::span<const std::byte> computeShaderCode, std::wstring name);

        /// @brief 中身を手放す（版は戻さない）。
        void Unload();

        /// @brief 読み込み済みか。
        [[nodiscard]] bool IsLoaded() const { return !m_code.empty(); }

        /// @brief バイトコード（PSO の記述に渡す。この ComputeShader より長く持たない）。
        [[nodiscard]] D3D12_SHADER_BYTECODE GetBytecode() const { return { m_code.data(), m_code.size() }; }

        /// @brief 版（読み込みに成功するたびに 1 進む。最初は 0。PSO の鍵に入る）。
        [[nodiscard]] std::uint32_t GetVersion() const { return m_version; }

        /// @brief b11 の定数の cbuffer の大きさ（バイト。CS が b11 を使わなければ 0。分からなければ std::nullopt。リフレクションは Debug の道具だけなので、
        ///        Release ではいつも std::nullopt）。GpuCompute::Dispatch が、渡された定数がこれより短くないかを確かめる（短いと、CS がリングの後ろの値を読む）。
        [[nodiscard]] std::optional<std::uint32_t> GetConstantsByteSize() const { return m_constantsByteSize; }

#if ENGINE_DEBUG_TOOLS
        /// @brief リフレクションで読んだ形（TryReflectShaderInterface）を当てる。読み込んだ所（AssetManager::LoadComputeShader と
        ///        RenderSystem::LoadEngineComputeShader）が、起動時の .cso の形で呼ぶ。
        ///        - b11 の定数の cbuffer の大きさを覚える（GetConstantsByteSize。読み直しは cbuffer の大きさの違う物を断るので、読み直した後も同じ値でよい。Unload でも消さない）。
        ///        - 標準の計算のルートシグネチャが Engine の cbuffer を置く番号（b0 の FrameBuffer、b12 の ComputeIndexBuffer）に、別の名前の cbuffer が置いてあれば Error を出す
        ///          （どちらもルートシグネチャにある番号なので PSO は作れ、CS は FrameCB か資源の番号を、自分の定数として文も無く読む。register を書かない cbuffer にも、
        ///          DXC が空いている b0 を振る。ほかの番号の食い違いは、PSO の作成が Error で止める）。
        void ApplyReflectedInterface(const ShaderInterface& shape);
#endif

        /// @brief 名前（UTF-8。ログ用）。
        [[nodiscard]] const std::string& GetName() const { return m_name; }

        /// @brief 名前（ワイド。PSO の SetName 用）。
        [[nodiscard]] const std::wstring& GetWideName() const { return m_wideName; }

    private:
        std::vector<std::byte> m_code;
        std::uint32_t m_version = 0;
        std::optional<std::uint32_t> m_constantsByteSize; ///< b11 の定数の cbuffer の大きさ（分からなければ空）
        std::string m_name;
        std::wstring m_wideName;
    };
} // namespace Engine
