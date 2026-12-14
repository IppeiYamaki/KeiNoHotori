#pragma once

#include <array>
#include <cstdint>

#include <d3d12.h>

#include "Engine/Graphics/GpuDescriptorHeap.h"
#include "Engine/Graphics/ResourceStateTracker.h"

namespace Engine {
    class GraphicsDevice;

    /// @brief 空から作る環境の光の資源（9e1c）: 鏡面のキューブマップ（6 面の配列。一辺 kCubeSize、ミップ kMipCount、kFormat）と、拡散の球面調和の
    ///        係数（kHarmonicsCount × 1、kFormat）。どちらも計算シェーダーが UAV で書き、ピクセルシェーダーが SRV で読む。
    /// @note  資源とビュー（枡）だけを持つ。書く仕事は Render 層の EnvironmentLighting が行う（Graphics は Render を知らない。FW12-ARC-001）。
    ///        キューブの SRV は TEXTURECUBE（全部のミップ）、UAV はミップごとの TEXTURE2DARRAY（6 面）。Debug の途中の的の窓が面とミップを 1 枚ずつ
    ///        読むための TEXTURE2DARRAY の SRV も持つ（キューブの SRV は配列として読めない）。資源の状態は TrackedResource で追う（テクスチャは COMMON へ
    ///        減衰しない。FW12-GPU-005）。作った直後は UNORDERED_ACCESS。手放すときは、資源を遅延解放の列に、枡を返す予約に渡す（GPU が使い終わってから。
    ///        FW12-GPU-003）。枡は 11 個（キューブの SRV 2 つと、ミップの UAV 7 つ、球面調和の SRV と UAV。Release は Debug の窓の配列の SRV を作らないので 10 個）。メモリは約 0.26 MB。主のスレッドだけで扱う。
    class EnvironmentMap final {
    public:
        static constexpr std::uint32_t kCubeSize = 64;      ///< キューブの面の一辺の画素の数（ミップ 0）
        static constexpr std::uint32_t kMipCount = 7;       ///< ミップの数（64、32、16、8、4、2、1。ミップ = 粗さ ×（kMipCount − 1））
        static constexpr std::uint32_t kFaceCount = 6;      ///< 面の数（D3D の並び: +X、−X、+Y、−Y、+Z、−Z）
        static constexpr std::uint32_t kHarmonicsCount = 9; ///< 球面調和の係数の数（l ≦ 2）
        static constexpr DXGI_FORMAT kFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
        static_assert((kCubeSize >> (kMipCount - 1)) == 1, "the last mip of the cube must be 1 x 1");

        EnvironmentMap() = default;
        ~EnvironmentMap(); ///< Destroy を呼ぶ（CPP-OWN-004）
        EnvironmentMap(const EnvironmentMap&) = delete;
        EnvironmentMap& operator=(const EnvironmentMap&) = delete;

        /// @brief 資源とビューを作る（作ってあれば、前の物を手放してから作り直す）。
        /// @return 成功したら true（作れなければ Error を出し、作りかけの物を手放して false）
        [[nodiscard]] bool Create(GraphicsDevice& device);
        /// @brief 資源を遅延解放の列に、枡を返す予約に渡す（作っていなければ何もしない）。
        void Destroy();
        [[nodiscard]] bool IsCreated() const { return m_cube.m_resource != nullptr && m_harmonics.m_resource != nullptr; }

        [[nodiscard]] TrackedResource& GetCube() { return m_cube; }
        [[nodiscard]] TrackedResource& GetHarmonics() { return m_harmonics; }
        [[nodiscard]] std::uint32_t GetCubeSrvIndex() const { return m_cubeSrv.m_index; } ///< TEXTURECUBE の SRV（読む側）
#if ENGINE_DEBUG_TOOLS
        [[nodiscard]] std::uint32_t GetCubeArraySrvIndex() const { return m_cubeArraySrv.m_index; } ///< TEXTURE2DARRAY の SRV（Debug の途中の的の窓だけが読む）
#endif
        /// @brief ミップ mip（0〜kMipCount − 1）の TEXTURE2DARRAY の UAV の枡の番号（範囲の外はアサートで 0 番のミップ）。
        [[nodiscard]] std::uint32_t GetCubeMipUavIndex(std::uint32_t mip) const;
        [[nodiscard]] std::uint32_t GetHarmonicsSrvIndex() const { return m_harmonicsSrv.m_index; }
        [[nodiscard]] std::uint32_t GetHarmonicsUavIndex() const { return m_harmonicsUav.m_index; }

    private:
        /// @brief 枡を 11 個借りる。足りなければ、借りた物を返して false（Error は GpuDescriptorHeap が出す）。
        [[nodiscard]] bool AllocateDescriptors(GraphicsDevice& device);
        void CreateViews(GraphicsDevice& device);

        GraphicsDevice* m_device = nullptr; ///< 借用（Create で受け取る。手放すときに使う）
        TrackedResource m_cube;
        TrackedResource m_harmonics;
        GpuDescriptor m_cubeSrv;
#if ENGINE_DEBUG_TOOLS
        GpuDescriptor m_cubeArraySrv; ///< Debug の途中の的の窓が面とミップを読む TEXTURE2DARRAY の SRV（FW12-DBG-001。Release では作らない）
#endif
        std::array<GpuDescriptor, kMipCount> m_cubeMipUavs{};
        GpuDescriptor m_harmonicsSrv;
        GpuDescriptor m_harmonicsUav;
    };
} // namespace Engine
