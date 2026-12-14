#pragma once

#include <cstdint>

#include <d3d12.h>
#include <wrl/client.h>

namespace Engine {
    /// @brief Engine で 1 本のルートシグネチャ（ShaderConstants.h のスロットの表に従う。全部のシェーダーが同じ表に従う）。
    /// @note  パラメーター 0〜8 は b0〜b8 のルート CBV（ShaderConstants.h の kRootParameter*。番号は b の番号と同じ）、9 は b9 のテクスチャの番号の
    ///        ルート定数（15 個。kRootParameterTextureIndices と kTextureIndexCount。値の位置 7 と 8（0 始まり）は場面の TLAS と幾何の表、9〜11 は PBR の材質のテクスチャ（金属と粗さ、遮蔽、発光。9e1b）、12〜13 は環境の光（9e1c）、14 は苔の絵（岩 R2）。描く側が Texture か的の枡の番号を置き、シェーダーが ResourceDescriptorHeap[番号] で引く。
    ///        D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED）、10 は b10 のメッシュシェーダーが引く物のルート CBV（kRootParameterMeshletCB。
    ///        読むのはメッシュシェーダーだけだが、visibility は ALL（MESH にすると、メッシュシェーダーの無い GPU でルートシグネチャを作れない）。7b）、
    ///        static sampler は s0 LinearWrap、s1 LinearClamp、s2 ShadowComparison（FW11 の StateCache のサンプラーと同じ値）。
    ///        費用はルート CBV が 2 DWORD × 9、ルート定数が 1 DWORD × 12、メッシュシェーダーのルート CBV が 2 DWORD で合計 32（上限 64）。
    ///        RenderSystem が持ち、Draw の頭で 1 回置く（パスは置かない）。PSO は作るときにこれを受け取る（PipelineStateCache）。
    class RootSignature final {
    public:
        RootSignature() = default;
        ~RootSignature(); ///< Finalize を呼ぶ（CPP-OWN-004）
        RootSignature(const RootSignature&) = delete;
        RootSignature& operator=(const RootSignature&) = delete;

        /// @brief ルートシグネチャを作る。作成済みなら何もせず true。
        /// @param device デバイス（借用）
        /// @return 成功したら true（失敗したら Error を出して false）
        [[nodiscard]] bool Initialize(ID3D12Device* device);

        /// @brief 手放す。何度呼んでもよい。
        void Finalize();

        /// @brief Release せずに捨てる（落ちたデバイスの片付け。RenderSystem::Finalize が IsDeviceLost のときに呼ぶ）。
        void Abandon();

        /// @brief 借用（保持し続けない）。Initialize の前は nullptr。
        [[nodiscard]] ID3D12RootSignature* Get() const { return m_rootSignature.Get(); }

        /// @brief 直列化した塊のハッシュ（Fnv1a64。PSO のディスクのキャッシュが、ルートシグネチャが変わったら捨てるのに使う。Initialize の前は 0。12）。
        [[nodiscard]] std::uint64_t GetSerializedHash() const { return m_serializedHash; }

        /// @brief Initialize に成功したか。
        [[nodiscard]] bool IsInitialized() const { return m_rootSignature != nullptr; }

    private:
        Microsoft::WRL::ComPtr<ID3D12RootSignature> m_rootSignature;
        std::uint64_t m_serializedHash = 0;
    };

    /// @brief Engine で 1 本の、標準の計算のルートシグネチャ（9e4。ShaderConstants.h の kComputeRootParameter* の表に従う）。
    /// @note  パラメーター 0 は b0 の FrameCB（ルート CBV）、1 は b11 の計算の定数（ルート CBV）、2 は b12 の資源の番号（ルート定数 16 個）。static sampler は
    ///        描画の物と同じ s0 LinearWrap と s1 LinearClamp（計算シェーダーは段ごとの visibility を持たないので ALL）。旗は直の索引（ResourceDescriptorHeap）だけ。
    ///        費用は 2 + 2 + 16 = 20 DWORD（上限 64）。Engine のパス（草木のカリングなど）と Game の計算シェーダー（GpuCompute）の CS が、どれもこの表に従う
    ///        （CS は ComputeCommon.hlsli を include する）。RenderSystem が持ち、計算の PSO（PipelineStateCache::FindOrCreateCompute）はこれで作る。
    ///        置くのは、計算を流す側（RenderContext::BindComputePipeline。描画のルートシグネチャとは別の欄なので、置いても描画の結び付けは崩れない）。
    ///        今の AO とスキンの CS は、自分のルートシグネチャのまま（動かさない）。
    class ComputeRootSignature final {
    public:
        ComputeRootSignature() = default;
        ~ComputeRootSignature(); ///< Finalize を呼ぶ（CPP-OWN-004）
        ComputeRootSignature(const ComputeRootSignature&) = delete;
        ComputeRootSignature& operator=(const ComputeRootSignature&) = delete;

        /// @brief ルートシグネチャを作る。作成済みなら何もせず true。
        /// @return 成功したら true（失敗したら Error を出して false）
        [[nodiscard]] bool Initialize(ID3D12Device* device);

        /// @brief 手放す。何度呼んでもよい。
        void Finalize();

        /// @brief Release せずに捨てる（落ちたデバイスの片付け）。
        void Abandon();

        /// @brief 借用（保持し続けない）。Initialize の前は nullptr。
        [[nodiscard]] ID3D12RootSignature* Get() const { return m_rootSignature.Get(); }

        /// @brief 直列化した塊のハッシュ（Fnv1a64。PSO のディスクのキャッシュが、ルートシグネチャが変わったら捨てるのに使う。Initialize の前は 0。12）。
        [[nodiscard]] std::uint64_t GetSerializedHash() const { return m_serializedHash; }

    private:
        Microsoft::WRL::ComPtr<ID3D12RootSignature> m_rootSignature;
        std::uint64_t m_serializedHash = 0;
    };
} // namespace Engine
