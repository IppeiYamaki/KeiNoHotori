#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <d3d12.h>
#include <wrl/client.h>

#include "Engine/Graphics/GpuDescriptorHeap.h"
#include "Engine/Graphics/Meshlets.h"

namespace Engine {
    class GraphicsDevice;
    class ResourceUploader;

    /// @brief MeshletResources::Create に渡す、Mesh のバッファ（借用。Mesh::CreateBuffers が作った直後の物。生の SRV を書く元）。
    struct MeshletSourceBuffers {
        ID3D12Resource* m_vertexBuffer = nullptr;        ///< 頂点（VertexPositionNormalTexture の並び）
        ID3D12Resource* m_outlineScaleBuffer = nullptr;  ///< 頂点ごとの輪郭線の倍率（float の並び。倍率を持たない Mesh は nullptr）
        ID3D12Resource* m_outlineNormalBuffer = nullptr; ///< 輪郭線の平均した法線（VertexOutlineNormal の並び）
        ID3D12Resource* m_skinWeightBuffer = nullptr;    ///< スキンの重み（VertexSkinWeights の並び。重みを持たない Mesh は nullptr）
        std::uint32_t m_vertexCount = 0;                 ///< 頂点の数（4 つのバッファとも、この数の並び）
    };

    /// @brief メッシュレットのバッファの並び（バイト。どの表も 16 の境界から始まる。DOD-2 の ⑩ で境界の表を後ろに足した）。
    struct MeshletBufferLayout {
        std::uint64_t m_vertexIndexOffset = 0; ///< 頂点の番号の表の頭（メッシュレットの表は 0 から）
        std::uint64_t m_triangleOffset = 0;    ///< 三角形の表の頭
        std::uint64_t m_boundsOffset = 0;      ///< 境界の表（MeshletBounds の並び。メッシュレットと同じ数）の頭
        std::uint64_t m_totalBytes = 0;        ///< バッファの大きさ（16 の倍数）
    };

    /// @brief data のメッシュレットのバッファの並びを決める（境界はメッシュレットと同じ数が要る。MeshletResources::Create と試しが使う）。
    [[nodiscard]] MeshletBufferLayout ComputeMeshletBufferLayout(const MeshletData& data);

    /// @brief data を layout の並びのバイトの列にする（隙間は 0。GPU に写す中身）。
    [[nodiscard]] std::vector<std::byte> PackMeshletBuffer(const MeshletData& data, const MeshletBufferLayout& layout);

    /// @brief Mesh ごとのメッシュシェーダーの物（7b）。メッシュレット（BuildMeshlets）を 1 本の既定のヒープのバッファ（[メッシュレットの表 | 頂点の番号 | 三角形 | 境界]。
    ///        それぞれ 16 の境界）に写した物と、その生の SRV（ByteAddressBuffer）の枡、Mesh の頂点・倍率・平均した法線・重みのバッファの生の SRV の枡、サブメッシュごとの
    ///        メッシュレットの範囲。
    /// @note  Mesh::Create（CreateBuffers の同じ Begin / End）が、メッシュシェーダーのある GPU（GraphicsDevice::IsMeshShaderSupported）でだけ作り、Mesh が持って
    ///        Destroy で遅延して手放す（FW12-GPU-003）。Material によらず全部の Mesh に作る（輪郭線の平均した法線と同じ考え。使うかは Material の技法で決まる）。
    ///        OutlinePass が、メッシュシェーダーで描く要求ごとに枡の番号と範囲を MeshletCB（b10）に書き、OutlineMS が ResourceDescriptorHeap[番号] で読む。
    ///        バッファは COMMON で作ってあり、メッシュシェーダーの読み（NON_PIXEL_SHADER_RESOURCE）へは暗黙に昇格するので、バリアは要らない。
    ///        頂点の生の SRV は、7c-1 の MeshRaytracingResources（レイの影）とは別に持つ（同じ頂点バッファに枡が 2 つになることがある。1 つにまとめるのは後の候補）。
    class MeshletResources final {
    public:
        MeshletResources() = default;
        ~MeshletResources() = default; ///< 手放すのは Release（device が要るので、持ち主の Mesh::Destroy が呼ぶ。MeshRaytracingResources と同じ）
        MeshletResources(const MeshletResources&) = delete;
        MeshletResources& operator=(const MeshletResources&) = delete;

        /// @brief 分けてあるメッシュレット（BuildMeshlets の結果。CPU の段の TryPrepareMeshData か Mesh::Create が作った物）を、1 本のバッファに写し
        ///        （uploader の今の Begin / End に乗る）、生の SRV を書く。インデックスから分ける版は、DOD-2 の ⑨ で無くした（分けるとインデックスを並べ替えるので、
        ///        インデックスのバッファより前に Mesh が作る）。
        /// @param device   デバイス（枡を借りる。失敗したときの手放しにも使う）
        /// @param uploader 既定のヒープへ写す部品（Begin の後。Mesh::CreateBuffers が開いている物）
        /// @param sources  Mesh のバッファ（借用。作った直後の物）
        /// @param data     分けたメッシュレット（受け取る。サブメッシュごとの範囲は持ち続ける）
        /// @return 作れたら true。三角形が 1 つも無ければ、何も作らずに true（IsCreated は false のまま）。失敗したら Error を出し、作りかけの物を手放して false
        [[nodiscard]] bool Create(GraphicsDevice& device, ResourceUploader& uploader, const MeshletSourceBuffers& sources, MeshletData data);

        /// @brief 持っている物を、GPU が使い終わってから手放す（バッファは遅延解放、枡は FreeDescriptorLater）。何度呼んでもよい。
        void Release(GraphicsDevice& device);

        /// @brief Create で作れたか（メッシュレットのバッファと枡を持つか）。
        [[nodiscard]] bool IsCreated() const { return m_tableSrv.IsValid(); }

        /// @brief 生の SRV の枡の番号（MeshletCB の欄に書く。倍率と重みは、無い Mesh では kMeshletNoBuffer）。
        [[nodiscard]] std::uint32_t GetVertexBufferSrvIndex() const { return m_vertexBufferSrv.m_index; }
        [[nodiscard]] std::uint32_t GetOutlineScaleSrvIndex() const { return m_outlineScaleSrv.IsValid() ? m_outlineScaleSrv.m_index : kMeshletNoBuffer; }
        [[nodiscard]] std::uint32_t GetOutlineNormalSrvIndex() const { return m_outlineNormalSrv.m_index; }
        [[nodiscard]] std::uint32_t GetSkinWeightSrvIndex() const { return m_skinWeightSrv.IsValid() ? m_skinWeightSrv.m_index : kMeshletNoBuffer; }
        [[nodiscard]] std::uint32_t GetTableSrvIndex() const { return m_tableSrv.m_index; }

        /// @brief メッシュレットのバッファの中の、頂点の番号の表と三角形の表の頭（バイト。MeshletCB の欄に書く）。
        [[nodiscard]] std::uint32_t GetVertexIndexOffset() const { return m_vertexIndexOffset; }
        [[nodiscard]] std::uint32_t GetTriangleOffset() const { return m_triangleOffset; }
        /// @brief メッシュレットのバッファの中の、境界の表（MeshletBounds の並び。DOD-2 の ⑩）の頭（バイト）。
        [[nodiscard]] std::uint32_t GetBoundsOffset() const { return m_boundsOffset; }

        /// @brief サブメッシュごとのメッシュレットの範囲（表の番号 = サブメッシュの番号。三角形の無いサブメッシュは数 0）。
        [[nodiscard]] std::span<const MeshletRange> GetSubMeshRanges() const { return m_subMeshRanges; }

        /// @brief メッシュレットの数（全部のサブメッシュの合計。Debug の表示用）。
        [[nodiscard]] std::uint32_t GetMeshletCount() const { return m_meshletCount; }
#if ENGINE_DEBUG_TOOLS
        /// @brief メッシュレットごとの境界の写し（CPU。メッシュレットの表と同じ順。Debug の選んだ物の塊の球の線だけが読む。DOD-2 の ⑫b）。
        [[nodiscard]] std::span<const MeshletBounds> GetDebugBounds() const { return m_debugBounds; }
#endif

    private:
        Microsoft::WRL::ComPtr<ID3D12Resource> m_buffer; ///< [メッシュレットの表 | 頂点の番号 | 三角形 | 境界]（既定のヒープ。COMMON）
        GpuDescriptor m_vertexBufferSrv;                 ///< 頂点バッファの生の SRV
        GpuDescriptor m_outlineScaleSrv;                 ///< 倍率のバッファの生の SRV（無い Mesh は空）
        GpuDescriptor m_outlineNormalSrv;                ///< 平均した法線のバッファの生の SRV
        GpuDescriptor m_skinWeightSrv;                   ///< 重みのバッファの生の SRV（無い Mesh は空）
        GpuDescriptor m_tableSrv;                        ///< m_buffer の生の SRV
        std::uint32_t m_vertexIndexOffset = 0;           ///< m_buffer の中の頂点の番号の表の頭（バイト）
        std::uint32_t m_triangleOffset = 0;              ///< m_buffer の中の三角形の表の頭（バイト）
        std::uint32_t m_boundsOffset = 0;                ///< m_buffer の中の境界の表の頭（バイト。DOD-2 の ⑩）
        std::uint32_t m_meshletCount = 0;
        std::vector<MeshletRange> m_subMeshRanges;
#if ENGINE_DEBUG_TOOLS
        std::vector<MeshletBounds> m_debugBounds; ///< GetDebugBounds
#endif
    };
} // namespace Engine
