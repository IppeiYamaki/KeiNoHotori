#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "Engine/Graphics/Vegetation/VegetationInstances.h"

// 草木の GPU のバッファの並びの決まり（9 の段の 9e2n の b①・b②。D3D12 に触れない値）。草木の Component（バッファを持つ）と、草木のパス
// （カリングして描く）と、シェーダー（EngineAssets/Shaders/Vegetation.hlsli と VegetationCullCS.hlsl）が、同じ決まりで読む。
// - インスタンスのバッファ: VegetationInstance（32 バイト）の並び。要素の数は「容量」（ComputeVegetationInstanceCapacity）。
// - 群: 変種 × LOD（番号は 変種 × LOD の数 + LOD）。1 つの型で kVegetationMaxGroupCount まで。
// - 見える列のバッファ: 32 ビットの値の並び。群ごとに「容量」個の区画を持ち、群 g の区画は g × 容量 から。値の下の 24 ビットがインスタンスの番号。
// - 引数のバッファ: 群ごとに VegetationDrawArguments（20 バイト）。群 g の引数は g × 20 バイト目から。

namespace Engine {
    /// @brief 1 つの型の LOD の段の数の最大。
    inline constexpr std::uint32_t kVegetationMaxLodCount = 4;

    /// @brief 1 つの型の群（変種 × LOD）の数の最大。
    inline constexpr std::uint32_t kVegetationMaxGroupCount = 32;

    /// @brief GPU のインスタンスのバッファの容量の最小（要素の数）。
    inline constexpr std::uint32_t kVegetationMinInstanceCapacity = 256;

    /// @brief 1 つの型が 1 フレームに頼む写しの範囲の数の最大（これより多い範囲は、間の狭い物からまとめる）。
    inline constexpr std::uint32_t kVegetationMaxUploadRangeCount = 16;

    /// @brief 見える列の値のうち、インスタンスの番号のビット（下の 24 ビット。上の 8 ビットは、間引きの縮める量。VegetationCulling.h の決まり 3c）。
    inline constexpr std::uint32_t kVegetationVisibleIndexMask = 0x00FFFFFFu;
    static_assert(VegetationInstanceTable::kMaxInstances <= kVegetationVisibleIndexMask + 1, "the visible list entry must hold any instance index.");

    /// @brief ExecuteIndirect の 1 回の描画の引数（D3D12_DRAW_INDEXED_ARGUMENTS と同じ並びの 20 バイト。草木のパスが static_assert で合わせる）。
    struct VegetationDrawArguments final {
        std::uint32_t m_indexCount = 0;    ///< インデックスの数
        std::uint32_t m_instanceCount = 0; ///< 描く数（カリングの計算シェーダーが足す。計算の前は 0）
        std::uint32_t m_startIndex = 0;    ///< 最初のインデックスの位置
        std::int32_t m_baseVertex = 0;     ///< 頂点の番号に足す数
        std::uint32_t m_startInstance = 0; ///< 使わない（0。SV_InstanceID には足されないので、見える列の頭は定数で渡す）
    };
    static_assert(sizeof(VegetationDrawArguments) == 20, "VegetationDrawArguments must be 20 bytes (D3D12_DRAW_INDEXED_ARGUMENTS).");

    /// @brief 引数のうち、描く数（m_instanceCount）のバイトの位置（カリングの計算シェーダーが InterlockedAdd する所。HLSL の VEGETATION_DRAW_INSTANCE_COUNT_OFFSET）。
    inline constexpr std::uint32_t kVegetationDrawInstanceCountOffset = 4;

    /// @brief count 本を入れる GPU のバッファの容量（要素の数。kVegetationMinInstanceCapacity 以上の 2 のべき乗に切り上げる。数が増えるたびに作り直さないため）。
    /// @note  count が VegetationInstanceTable::kMaxInstances を超えるときは、kMaxInstances を返す（表が、それより多い数を受け付けない）。
    [[nodiscard]] std::uint32_t ComputeVegetationInstanceCapacity(std::uint32_t count);

    /// @brief 写す範囲の数を maxRangeCount 以下にまとめる（間のいちばん狭い隣どうしから 1 つにする。間の変わっていない所も写すことになるが、中身は同じ）。
    /// @param ranges        番号の順で、重なりも隣り合いも無い範囲（VegetationInstanceTable::TakeDirtyRanges の形）
    /// @param maxRangeCount 残す範囲の数の最大（0 は 1 として扱う）
    /// @return まとめた範囲（番号の順。同じ広さの間は、番号の小さい方を先にまとめる）
    [[nodiscard]] std::vector<VegetationInstanceRange> CoalesceVegetationInstanceRanges(std::span<const VegetationInstanceRange> ranges, std::uint32_t maxRangeCount);

    /// @brief ranges を 1 つずつ写すときに、アップロードの置き場から切り出す量（バイト。範囲ごとに alignment の倍数に切り上げた和）。
    /// @param alignment 切り出す境界（1 以上。GpuCompute は kGpuComputeUploadAlignment）
    [[nodiscard]] std::uint64_t ComputeVegetationUploadBytes(std::span<const VegetationInstanceRange> ranges, std::uint64_t alignment);
} // namespace Engine
