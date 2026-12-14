#pragma once

#include <cstdint>
#include <memory>

#include <d3d12.h>

#include "Engine/Graphics/ComputeTextureDesc.h"
#include "Engine/Graphics/GpuDescriptorHeap.h"
#include "Engine/Graphics/ResourceStateTracker.h"

namespace Engine {
    class GraphicsDevice;

    // ComputeTextureDimension、ComputeTextureFormat、ComputeTextureDesc、上限、ValidateComputeTextureDesc は ComputeTextureDesc.h（D3D12 のヘッダを読まない所）

    /// @brief 形式の DXGI の形式（知らない形式は UNKNOWN）。
    [[nodiscard]] DXGI_FORMAT ToComputeTextureDxgiFormat(ComputeTextureFormat format);

    /// @brief desc の資源の記述（既定のヒープ、ミップ 1 段、ALLOW_UNORDERED_ACCESS）。desc は ValidateComputeTextureDesc を通った物であること。
    [[nodiscard]] D3D12_RESOURCE_DESC MakeComputeTextureResourceDesc(const ComputeTextureDesc& desc);

    /// @brief desc の SRV の記述（TEXTURE2D か TEXTURE3D。ミップ 1 段）。Tests12 が形を見る。
    [[nodiscard]] D3D12_SHADER_RESOURCE_VIEW_DESC MakeComputeTextureSrvDesc(const ComputeTextureDesc& desc);

    /// @brief desc の UAV の記述（TEXTURE2D か、全部の層の TEXTURE3D）。
    [[nodiscard]] D3D12_UNORDERED_ACCESS_VIEW_DESC MakeComputeTextureUavDesc(const ComputeTextureDesc& desc);

    /// @brief 計算シェーダーが書き、シェーダーが読む 2D か 3D のテクスチャと、そのシェーダーから見える SRV と UAV の枡（9e2w の a①。memo09e の候補 14 の土台。
    ///        大気の表、雲と体積のノイズ）。EnvironmentMap が手で作っている形を、ほかのパスでも使える形にした物。
    /// @note  シェーダーは、枡の番号（GetSrvIndex / GetUavIndex）を定数で受け、ResourceDescriptorHeap[番号] で引く（Bindless。FW12-GPU-001）。
    ///        **状態の決まり**: 作った直後は UNORDERED_ACCESS。状態は TrackedResource で追い、使う側が ResourceStateTracker::Transition で移す
    ///        （書く前に UNORDERED_ACCESS、読む前に NON_PIXEL_SHADER_RESOURCE か PIXEL_SHADER_RESOURCE。FW12-GPU-005）。テクスチャはフレームの終わりに
    ///        COMMON へ減衰しないので、移した状態のまま次のフレームへ持ち越してよい（EnvironmentMap と同じ）。同じフレームの中で、書いた後に読む前は、
    ///        遷移の前に UAV のバリア（Tracker の UnorderedAccessBarrier）は要らない（遷移が書き終わりを待つ）。書いて続けて書く（前の結果を読む）ときは、
    ///        UAV のバリアを張る。
    ///        作るのは主のスレッドで、フレームの外（枡を借りるのは主だけ）。手放すのも主のスレッドで、フレームの中でもよい（資源と枡は遅延解放の列へ渡る。
    ///        FW12-GPU-003）。今は Engine の中（Render のパス）だけが使う（Game の口は、要る段で足す）。
    class ComputeTexture final {
    private:
        /// @brief Create だけがコンストラクタを呼べるようにする合鍵（GpuBuffer と同じ形。CPP-OWN-001）。
        struct ConstructKey {
            explicit ConstructKey() = default;
        };

    public:
        /// @brief 作る（中身は決まらない。計算シェーダーで書いてから読む）。
        /// @param device デバイス（借用。ComputeTexture より長く生きること）
        /// @param desc   形（ValidateComputeTextureDesc を通らなければ Error を出して nullptr）
        /// @return 作った物（失敗したら Error を出して nullptr。作りかけの資源と枡は遅延解放の列へ）
        [[nodiscard]] static std::unique_ptr<ComputeTexture> Create(GraphicsDevice& device, const ComputeTextureDesc& desc);

        /// @brief Create が使う（合鍵が private なので、外からは呼べない）。
        explicit ComputeTexture(ConstructKey) {}
        ~ComputeTexture(); ///< 資源と枡を遅延解放の列へ渡す

        ComputeTexture(const ComputeTexture&) = delete;
        ComputeTexture& operator=(const ComputeTexture&) = delete;

        /// @brief SRV の枡の番号（シェーダーの ResourceDescriptorHeap[番号]。Texture2D<T> か Texture3D<T> で読む）。
        [[nodiscard]] std::uint32_t GetSrvIndex() const { return m_srv.m_index; }
        /// @brief UAV の枡の番号（RWTexture2D<T> か RWTexture3D<T> で書く）。
        [[nodiscard]] std::uint32_t GetUavIndex() const { return m_uav.m_index; }

        /// @brief 作った形（名前も含む）。
        [[nodiscard]] const ComputeTextureDesc& GetDesc() const { return m_desc; }

        /// @brief 状態を追う資源（ResourceStateTracker::Transition に渡す）。
        [[nodiscard]] TrackedResource& GetTrackedResource() { return m_resource; }
        [[nodiscard]] const TrackedResource& GetTrackedResource() const { return m_resource; }

        /// @brief D3D12 の資源（PIX の名前の確かめなど）。
        [[nodiscard]] ID3D12Resource* GetResource() const { return m_resource.m_resource.Get(); }

    private:
        GraphicsDevice* m_device = nullptr; ///< 借用（手放すときに使う）
        ComputeTextureDesc m_desc;
        TrackedResource m_resource;
        GpuDescriptor m_srv;
        GpuDescriptor m_uav;
    };
} // namespace Engine
