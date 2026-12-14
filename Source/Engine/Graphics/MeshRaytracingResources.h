#pragma once

#include <cstdint>
#include <vector>

#include <d3d12.h>
#include <wrl/client.h>

#include "Engine/Graphics/GpuDescriptorHeap.h"

namespace Engine {
    class GraphicsDevice;
    class Mesh;

    /// @brief 加速構造か、その作業用の領域にする既定のヒープのバッファを作る（UAV を許す。大きさは 256 の倍数に切り上げる）。
    /// @param initialState 加速構造なら D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE、作業用の領域なら D3D12_RESOURCE_STATE_COMMON
    ///                     （バッファの初期の状態は、加速構造のほかは COMMON にする。ほかを書くと無視され、デバッグレイヤーが警告する）
    /// @return 作れなければ Error（API の名前と大きさと hr）を出して空
    [[nodiscard]] Microsoft::WRL::ComPtr<ID3D12Resource> CreateRaytracingBuffer(ID3D12Device* device, std::uint64_t size, D3D12_RESOURCE_STATES initialState, const wchar_t* name);

    /// @brief Mesh のレイトレーシングの物（7c）。動かない形の BLAS（下の段の加速構造。サブメッシュごとに 1 つの幾何）と、切り抜きの影で候補の三角形の
    ///        UV を読むための、頂点とインデックスの生の SRV（ByteAddressBuffer）の枡。
    /// @note  RaytracingScene が、その Mesh を初めてレイの影で使うフレームに Build で作り（Mesh::GetRaytracingResources）、Mesh が持って、Destroy で
    ///        遅延して手放す（FW12-GPU-003）。使わない GPU と設定では作らない。BLAS の幾何は全部 OPAQUE で作る（切り抜きの物は、TLAS のインスタンスの
    ///        FORCE_NON_OPAQUE で候補の loop に回す）。インデックスの無いサブメッシュは幾何にしない（GetGeometrySubMeshes が、幾何の番号からサブメッシュの
    ///        番号を引く表）。頂点とインデックスのバッファは COMMON で作ってあり、BLAS の入力と SRV の読みへは暗黙に昇格するので、バリアは要らない。
    class MeshRaytracingResources final {
    public:
        MeshRaytracingResources() = default;
        ~MeshRaytracingResources() = default;
        MeshRaytracingResources(const MeshRaytracingResources&) = delete;
        MeshRaytracingResources& operator=(const MeshRaytracingResources&) = delete;

        /// @brief 頂点とインデックスの生の SRV を書き、幾何の番号 → サブメッシュの番号の表を作る（BLAS は作らない。スキンの物は、Mesh の BLAS を作らずに
        ///        これだけを使う。7c-1 の ③）。作り済みなら何もせず true。
        /// @return 作れたら true（失敗したら Error を出して false）
        [[nodiscard]] bool EnsureViews(GraphicsDevice& device, const Mesh& mesh);

        /// @brief 頂点とインデックスの生の SRV を書いたか。
        [[nodiscard]] bool HasViews() const { return m_indexBufferSrv.IsValid(); }

        /// @brief BLAS を作る命令を、渡されたリスト（計算のキューのリストか、前の束のリスト。7d の ②）に記録し、頂点とインデックスの生の SRV を書く（EnsureViews）。作業用の領域は、記録した後に遅延解放へ渡す。
        ///        作った後は、TLAS を作る前に UAV のバリアが要る（呼ぶ側がまとめて張る）。作り済みなら何もせず true。
        /// @return 作れたら true（失敗したら Error を出し、作りかけの物を手放して false）
        [[nodiscard]] bool Build(GraphicsDevice& device, ID3D12GraphicsCommandList4* commandList, const Mesh& mesh);

        /// @brief 持っている物を、GPU が使い終わってから手放す（BLAS は遅延解放、枡は FreeDescriptorLater）。何度呼んでもよい。
        void Release(GraphicsDevice& device);

        /// @brief BLAS を作ったか。
        [[nodiscard]] bool IsBuilt() const { return m_accelerationStructure != nullptr; }

        /// @brief BLAS の GPU の番地（TLAS のインスタンスに置く。作っていなければ 0）。
        [[nodiscard]] D3D12_GPU_VIRTUAL_ADDRESS GetAccelerationStructureAddress() const { return m_accelerationStructure ? m_accelerationStructure->GetGPUVirtualAddress() : 0; }

        /// @brief 幾何の番号ごとの、サブメッシュの番号（Mesh::GetSubMeshes の番号）。
        [[nodiscard]] const std::vector<std::uint32_t>& GetGeometrySubMeshes() const { return m_geometrySubMeshes; }

        /// @brief 頂点とインデックスの生の SRV の枡の番号（幾何の表に書き、シェーダーが ResourceDescriptorHeap で引く）。
        [[nodiscard]] std::uint32_t GetVertexBufferSrvIndex() const { return m_vertexBufferSrv.m_index; }
        [[nodiscard]] std::uint32_t GetIndexBufferSrvIndex() const { return m_indexBufferSrv.m_index; }

    private:
        Microsoft::WRL::ComPtr<ID3D12Resource> m_accelerationStructure; ///< BLAS（既定のヒープ。RAYTRACING_ACCELERATION_STRUCTURE の状態のまま）
        GpuDescriptor m_vertexBufferSrv;                                ///< 頂点バッファの生の SRV
        GpuDescriptor m_indexBufferSrv;                                 ///< インデックスバッファの生の SRV
        std::vector<std::uint32_t> m_geometrySubMeshes;                 ///< 幾何の番号 → サブメッシュの番号
    };
} // namespace Engine
