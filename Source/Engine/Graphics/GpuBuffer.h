#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>

#include <d3d12.h>

#include "Engine/Graphics/GpuBufferDesc.h"
#include "Engine/Graphics/GpuDescriptorHeap.h"
#include "Engine/Graphics/ResourceStateTracker.h"

namespace Engine {
    class GraphicsDevice;

    // GpuBufferKind、GpuBufferDesc、kMaxGpuBufferBytes、kMaxGpuBufferStructureSize、ValidateGpuBufferDesc は GpuBufferDesc.h（D3D12 のヘッダを読まない所）

    /// @brief desc の SRV の記述（構造化は形式 UNKNOWN と要素の大きさ、生は R32_TYPELESS と RAW の印。GpuBuffer::Create が書く。Tests12 が形を見る）。
    /// @note  desc は ValidateGpuBufferDesc を通った物であること。
    [[nodiscard]] D3D12_SHADER_RESOURCE_VIEW_DESC MakeGpuBufferSrvDesc(const GpuBufferDesc& desc);

    /// @brief desc の UAV の記述（数えの欄（カウンター）は使わない。形の決まりは SRV と同じ）。
    [[nodiscard]] D3D12_UNORDERED_ACCESS_VIEW_DESC MakeGpuBufferUavDesc(const GpuBufferDesc& desc);

    /// @brief 既定のヒープのバッファと、そのシェーダーから見える SRV（と UAV）の枡（9e4。Engine の計算の土台。レーン N の草木のパスと Game の計算の口が使う）。
    /// @note  シェーダーは、枡の番号（GetSrvIndex / GetUavIndex）を定数で受け、ResourceDescriptorHeap[番号] で引く（Bindless。FW12-GPU-001）。
    ///        **状態の決まり**: バッファは COMMON で作り、命令の区切り（パスや計算の段）の外では COMMON に置く。
    ///        - 書く（計算の UNORDERED_ACCESS、写しの COPY_DEST）・写しの元（COPY_SOURCE）・ExecuteIndirect の引数（INDIRECT_ARGUMENT）にするときは、
    ///          GetTrackedResource を ResourceStateTracker::Transition で明示に移し、その区切りの終わりに COMMON へ戻す。
    ///        - シェーダーで読むだけなら、COMMON のまま使ってよい（読む状態へは暗黙に昇格する。今のメッシュのバッファと同じ）。
    ///          ただし COMMON のまま読んだフレームの中で、同じバッファを後から書かない（暗黙に昇格した状態は Tracker が知らないので、書く前の遷移の
    ///          before が食い違う）。読んだ後に書くなら、読む前に明示に移す。
    ///        - バッファは、どのキューでもフレームの終わり（ExecuteCommandLists の終わり）に COMMON へ減衰する。明示に移した状態を COMMON へ戻さずに次のフレームへ
    ///          持ち越すと、TrackedResource の覚えている状態が実物と食い違うので、必ず区切りの終わりに戻す。COMMON のまま読んだ物が COMMON に戻るのは、この減衰に
    ///          任せる（描画が読んだバッファを、次のフレームの計算が before = COMMON で移す。内蔵の Intel の GPU ベースの検証でも Error が出ないことを確かめた。9e4a）。
    ///        作るのは主のスレッドで、フレームの外（枡を借りるのは主だけ。初めの中身の写しは ResourceUploader が GPU を待つ）。手放すのも主のスレッドで、
    ///        フレームの中でもよい（資源と枡は遅延解放の列へ渡り、そのフレームのフェンスの後に手放される。FW12-GPU-003。Game の計算の頼みが最後の参照を
    ///        持っていると、記録した前の束の終わりで手放される）。
    class GpuBuffer final {
    private:
        /// @brief Create だけがコンストラクタを呼べるようにする合鍵（private の型なので、外からは作れない。Create が std::make_unique で作るための形。CPP-OWN-001）。
        ///        既定のコンストラクタを explicit にしないと、外から GpuBuffer({}) で空の物を作れてしまう。
        struct ConstructKey {
            explicit ConstructKey() = default;
        };

    public:
        /// @brief 作る（初めの中身があれば ResourceUploader で写す。開いていなければ自分で開いて閉じる = 1 回待つ）。
        /// @param device      デバイス（借用。GpuBuffer より長く生きること）
        /// @param desc        形（ValidateGpuBufferDesc を通らなければ Error を出して nullptr）
        /// @param initialData 初めの中身（空なら中身は決まらない。空でなければ全体の大きさと同じ長さ）
        /// @return 作った物（失敗したら Error を出して nullptr。作りかけの資源と枡は遅延解放の列へ）
        [[nodiscard]] static std::unique_ptr<GpuBuffer> Create(GraphicsDevice& device, const GpuBufferDesc& desc, std::span<const std::byte> initialData = {});

        /// @brief Create が使う（合鍵が private なので、外からは呼べない。中身は Create が入れる。資源と SRV の無い GpuBuffer は作らせない）。
        explicit GpuBuffer(ConstructKey) {}

        ~GpuBuffer(); ///< 資源と枡を遅延解放の列へ渡す
        GpuBuffer(const GpuBuffer&) = delete;
        GpuBuffer& operator=(const GpuBuffer&) = delete;

        /// @brief SRV の枡の番号（シェーダーの ResourceDescriptorHeap[番号]。構造化なら StructuredBuffer<T>、生なら ByteAddressBuffer で読む）。
        [[nodiscard]] std::uint32_t GetSrvIndex() const { return m_srv.m_index; }

        /// @brief UAV の枡の番号（RWStructuredBuffer<T> / RWByteAddressBuffer）。UAV を許さない物に呼ぶのはアサート（Release では 0）。
        [[nodiscard]] std::uint32_t GetUavIndex() const;

        /// @brief UAV を許すか（作るときの GpuBufferDesc::m_isUnorderedAccess）。
        [[nodiscard]] bool IsUnorderedAccess() const { return m_uav.IsValid(); }

        [[nodiscard]] GpuBufferKind GetKind() const { return m_kind; }
        [[nodiscard]] std::uint32_t GetElementSize() const { return m_elementSize; }
        [[nodiscard]] std::uint32_t GetElementCount() const { return m_elementCount; }
        [[nodiscard]] std::uint64_t GetByteSize() const { return static_cast<std::uint64_t>(m_elementSize) * m_elementCount; }

        /// @brief 状態を追う資源（ResourceStateTracker::Transition と UnorderedAccessBarrier に渡す。状態の決まりはクラスの注）。
        [[nodiscard]] TrackedResource& GetTrackedResource() { return m_resource; }
        [[nodiscard]] const TrackedResource& GetTrackedResource() const { return m_resource; }

        /// @brief 資源（借用。ExecuteIndirect の引数や写しの命令に渡す）。
        [[nodiscard]] ID3D12Resource* GetResource() const { return m_resource.m_resource.Get(); }

        /// @brief フレームの中で、bytes を offset バイト目から写す命令を記録する（UploadRing から切り出して CopyBufferRegion）。
        ///        今の状態から COPY_DEST へ移して写し、元の状態へ戻す（ためていたバリアも、この中で出す）。どの記録のスレッドから呼んでもよい
        ///        （リングの切り出しはスレッド安全。同じバッファを 2 つの束で同時に触らないこと）。
        /// @param device      デバイス（リングを借りる）
        /// @param commandList 記録するリスト（この束の物）
        /// @param tracker     この束の遷移の列
        /// @param bytes       中身（空なら何もせず true）
        /// @param offset      写す先の頭（バイト。offset + bytes の長さが全体の大きさ以下）
        /// @return 範囲の外か、リングが溢れたら Error を出して false（何も記録しない。リングの溢れの Error は UploadRing が出す）
        [[nodiscard]] bool RecordWrite(GraphicsDevice& device, ID3D12GraphicsCommandList* commandList, ResourceStateTracker& tracker, std::span<const std::byte> bytes, std::uint64_t offset = 0);

    private:
        GraphicsDevice* m_device = nullptr; ///< 遅延解放の列を借りる（借用）
        TrackedResource m_resource;         ///< 資源と、記録の順の今の状態（区切りの外では COMMON）
        GpuDescriptor m_srv;                ///< SRV の枡
        GpuDescriptor m_uav;                ///< UAV の枡（UAV を許さない物は空）
        GpuBufferKind m_kind = GpuBufferKind::Structured;
        std::uint32_t m_elementSize = 0;
        std::uint32_t m_elementCount = 0;
    };
} // namespace Engine
