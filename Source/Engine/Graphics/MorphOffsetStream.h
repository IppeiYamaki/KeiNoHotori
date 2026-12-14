#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "Engine/Utility/Math/Vector3.h"

// <d3d12.h> を含まない（Scene の Animator.cpp と RenderQueue.cpp が include するため。FW12-ARC-002。GPU の番地は D3D12_GPU_VIRTUAL_ADDRESS と同じ std::uint64_t で持つ）

namespace Engine {
    class UploadRing;

    /// @brief 物ごとの頂点モーフの差分（頂点ごとの位置の差分。このフレームワークの座標、m）の CPU の列と、このフレームに UploadRing へ写した番地。
    ///        Animator が unique_ptr で持ち、モーフの表の頂点の数で作る（差分は全部 0 で始まる）。
    /// @note  Animator は重みが変わったときだけ EditOffsets で書いて MarkChanged で版を 1 進める。描く側は、RenderSystem::Draw の BeginFrame の後（パスの前）の
    ///        1 か所で PrepareGpu を呼んで列をリングに写し、スキンの要求を描くパスの SkinnedDrawBindings が、FindGpuAddress の番地をスロット 3（kMorphOffsetSlot）の
    ///        頂点バッファとして置く。
    ///        D3D11 では GPU の写し（DYNAMIC の頂点バッファ）を持ち、版が進んだときだけ Map で写し直していた。D3D12 では GPU の写しを持たず、版が進んでいない
    ///        フレームも毎フレーム写す（リングの区画は数フレームの後に上書きされるので、前のフレームに写した番地は使えない）。写した番地とフレームの通し番号は、
    ///        観測できる中身（列と版）を変えない覚えなので、const の関数から書き換える（mutable。CPP-CON-002）。
    class MorphOffsetStream final {
    public:
        /// @brief スキンの版の入力レイアウトで、差分の頂点バッファを置くスロット（スロット 0〜2 と 4 は Mesh）。
        static constexpr std::uint32_t kMorphOffsetSlot = 3;

        /// @param vertexCount 頂点の数（Mesh の頂点の数と同じ。モーフの表の頂点の数）
        explicit MorphOffsetStream(std::uint32_t vertexCount);
        ~MorphOffsetStream() = default;
        MorphOffsetStream(const MorphOffsetStream&) = delete;
        MorphOffsetStream& operator=(const MorphOffsetStream&) = delete;

        /// @brief 書き換える列（Animator が重みを掛けた差分を書く。書いたら MarkChanged を呼ぶ）。
        [[nodiscard]] std::span<Vector3> EditOffsets() { return m_offsets; }

        /// @brief 列を書き換えたことを知らせる（版が 1 進む）。
        void MarkChanged() { ++m_version; }

        [[nodiscard]] std::span<const Vector3> GetOffsets() const { return m_offsets; }

        /// @brief 列の版（MarkChanged のたびに 1 進む。作ったときは 0）。
        [[nodiscard]] std::uint64_t GetVersion() const { return m_version; }
        [[nodiscard]] std::uint32_t GetVertexCount() const { return static_cast<std::uint32_t>(m_offsets.size()); }

        /// @brief このフレームでまだなら、差分の列（頂点の数 × 12 バイト）をリングから切り出して写し、その番地とリングの通し番号を覚える。
        ///        同じフレームの 2 回目は何もしない（1 つの物のサブメッシュは同じ差分を借りる）。
        /// @param ring 写す先（GraphicsDevice の物）
        /// @return このフレームに写してあれば true。リングが溢れたら false（Error は UploadRing が 1 フレームに 1 回出す。描く側は 0 の差分を置く）
        /// @note  RenderSystem::Draw の、BeginFrame（リングの区画を戻す UploadRing::NewFrame が中にある）の後でだけ呼ぶ。前に呼ぶと、前のフレームの通し番号で
        ///        覚え、FindGpuAddress が今のフレームで 0 を返して、文も出ずにモーフだけが消える。版が進んだときだけ写して前の番地を置き続ける形（D3D11 の癖）にすると、
        ///        上書きされた区画の値を差分として読み、文も出ずに頂点が飛び散る（upload-ring の guide の「壊して確かめる」）。
        [[nodiscard]] bool PrepareGpu(UploadRing& ring) const;

        /// @brief frameNumber のフレームに PrepareGpu で写した差分の GPU の番地。
        /// @param frameNumber 今のフレームの通し番号（UploadRing::GetFrameNumber）
        /// @return 写した番地。そのフレームに写していなければ 0（描く側は 0 の差分を置く）
        [[nodiscard]] std::uint64_t FindGpuAddress(std::uint64_t frameNumber) const { return m_gpuFrameNumber == frameNumber ? m_gpuAddress : 0; }

    private:
        std::vector<Vector3> m_offsets;             ///< 頂点ごとの差分（Animator が書く）
        std::uint64_t m_version = 0;                ///< 列の版（MarkChanged で 1 進む）
        mutable std::uint64_t m_gpuAddress = 0;     ///< 最後に写したリングの区画の GPU の番地（0 なら写していない。PrepareGpu で書く覚え）
        mutable std::uint64_t m_gpuFrameNumber = 0; ///< m_gpuAddress を写したフレームの通し番号
    };
} // namespace Engine
