#pragma once

#include <cstdint>
#include <cstring>
#include <optional>
#include <type_traits>

#include <d3d12.h>

#include "Engine/Graphics/UploadRing.h"
#include "Engine/Utility/Assert.h"

namespace Engine {
    /// @brief 型付きの定数（ルート CBV）。T は 16 バイト境界にそろえた構造体（DX11-CB-002。HLSL の cbuffer と同じ並び）。
    /// @note  D3D11 の ConstantBuffer は資源を持って Map(WRITE_DISCARD) で書いていたが、D3D12 では資源を持たず、毎フレーム UploadRing から 256 バイト境界で
    ///        切り出して書き（Write）、その GPU の番地をルート CBV として置く（Bind。SetGraphicsRootConstantBufferView）。前のフレームの番地はもう
    ///        上書きされているかもしれないので、書いたフレームと違うフレームで Bind するのはアサート。資源を持たないので Create / Destroy は無い。
    template <class T>
    class ConstantBuffer final {
        static_assert(sizeof(T) % 16 == 0, "定数バッファの構造体の大きさは 16 の倍数にする（DX11-CB-002）");
        static_assert(std::is_trivially_copyable_v<T>, "定数バッファの構造体はそのままコピーできる型にする");

    public:
        ConstantBuffer() = default;
        ConstantBuffer(const ConstantBuffer&) = delete;
        ConstantBuffer& operator=(const ConstantBuffer&) = delete;

        /// @brief リングから切り出して書く（このフレームの間だけ有効）。
        /// @return 切り出せなければ false（Error は UploadRing が出す。その後の Bind は何も置かない）
        [[nodiscard]] bool Write(UploadRing& ring, const T& value) {
            const std::optional<UploadAllocation> allocation = ring.TryAllocate(sizeof(T), UploadRing::kDefaultAlignment);
            if (!allocation) {
                m_ring = nullptr;
                m_gpu = 0;
                return false;
            }
            std::memcpy(allocation->m_cpu, &value, sizeof(T));
            m_ring = &ring;
            m_gpu = allocation->m_gpu;
            m_frameNumber = ring.GetFrameNumber();
            return true;
        }

        /// @brief ルート CBV として置く（VS と PS の両方から読める。RootSignature の visibility は ALL）。Write に失敗していれば何もしない。
        /// @param rootParameterIndex ルートパラメーターの番号（ShaderConstants.h の kRootParameter*。b の番号と同じ）
        void Bind(ID3D12GraphicsCommandList* commandList, std::uint32_t rootParameterIndex) const {
            if (m_gpu == 0) {
                return;
            }
            ENGINE_ASSERT(m_ring != nullptr && m_ring->GetFrameNumber() == m_frameNumber, "ConstantBuffer::Bind is called in a frame other than the one it was written in.");
            commandList->SetGraphicsRootConstantBufferView(rootParameterIndex, m_gpu);
        }

        /// @brief 書いて、その場で置く（Material ごとの MaterialCB の書き方）。
        /// @return Write に失敗したら false（置かない）
        [[nodiscard]] bool WriteAndBind(UploadRing& ring, ID3D12GraphicsCommandList* commandList, std::uint32_t rootParameterIndex, const T& value) {
            if (!Write(ring, value)) {
                return false;
            }
            Bind(commandList, rootParameterIndex);
            return true;
        }

        /// @brief 直前の Write に成功しているか。
        [[nodiscard]] bool IsWritten() const { return m_gpu != 0; }

        /// @brief 最後に書いた区画の GPU の番地（0 なら書いていない。計算のルートシグネチャの b0 に同じ FrameCB を置くのに使う。9e4）。
        [[nodiscard]] D3D12_GPU_VIRTUAL_ADDRESS GetGpuAddress() const { return m_gpu; }

    private:
        const UploadRing* m_ring = nullptr;  ///< 借用（最後に書いたリング。フレームの一致の確かめ用）
        D3D12_GPU_VIRTUAL_ADDRESS m_gpu = 0; ///< 最後に書いた区画の GPU の番地（0 なら書いていない）
        std::uint64_t m_frameNumber = 0;     ///< 書いたときのリングの通し番号
    };
} // namespace Engine
