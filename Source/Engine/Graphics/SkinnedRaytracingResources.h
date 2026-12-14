#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>

#include <wrl/client.h>

// <d3d12.h> を含まない（Scene の Animator.h が include するため。FW12-ARC-002。Mesh.h と同じ形）
struct ID3D12GraphicsCommandList4;
struct ID3D12Resource;

namespace Engine {
    class GraphicsDevice;
    class Mesh;

    /// @brief スキンの物（Animator）ごとのレイトレーシングの物（7c-1 の ③。7d の ② で組ごとに）。計算シェーダーがスキンした位置を書くバッファと、その位置から作る BLAS を、
    ///        フレームの組（GraphicsDevice::kFrameCount）ごとに持つ。
    /// @note  Animator が持ち、MeshRenderer が描く要求に借用で貸す（RenderItem::m_skinnedRaytracing）。RaytracingScene が、レイの影か遮蔽のフレームに、今の組の番号で
    ///        EnsurePositionBuffer → 計算シェーダー（SkinPositionsCS）→ 位置のバッファのバリア → BuildOrUpdate の順に使う（7d の ② からは、計算のキューのリストに記録する）。
    ///        組ごとに持つ理由: 計算のキューの仕事（組 N の位置と BLAS を書く）が、直接のキューの前のフレーム（組 N-1 の BLAS を TLAS から読む）と GPU で重なるため
    ///        （1 本だと、読んでいる途中の BLAS を書き直す。FW12-GPU-009）。BLAS は、その組で初めて（と、Mesh が替わったとき）は作り、以後は最後に作るか更新した組の
    ///        BLAS を元（SourceAccelerationStructureData）にして PERFORM_UPDATE で書く（元と先が別の番地の更新。元は読むだけなので、直接のキューが同時に読んでいてよい）。
    ///        作業用の領域は 1 本（同じキューの中で順に使う）。手放すのは Release か壊すとき（覚えた GraphicsDevice の遅延解放に渡す）。
    class SkinnedRaytracingResources final {
    public:
        /// @brief 組の数（GraphicsDevice::kFrameCount と同じ。<d3d12.h> を含まないためにここにも書き、.cpp の static_assert で合わせる）。
        static constexpr std::uint32_t kCopyCount = 3;

        SkinnedRaytracingResources();
        ~SkinnedRaytracingResources();
        SkinnedRaytracingResources(const SkinnedRaytracingResources&) = delete;
        SkinnedRaytracingResources& operator=(const SkinnedRaytracingResources&) = delete;

        /// @brief 組 frameIndex のスキンした位置のバッファ（float3 × 頂点の数。既定のヒープ。UAV を許す）を、mesh に合わせて持つ。Mesh が替わったら全部の組を作り直し、BLAS も作り直しにする。
        /// @param frameIndex 今の組の番号（GraphicsDevice::GetFrameIndex）
        /// @return 持てたら true（作れなければ Error を出して false）
        [[nodiscard]] bool EnsurePositionBuffer(GraphicsDevice& device, const Mesh& mesh, std::uint32_t frameIndex);

        /// @brief 組 frameIndex のスキンした位置のバッファ（借用。EnsurePositionBuffer の前は nullptr）。
        [[nodiscard]] ID3D12Resource* GetPositionBuffer(std::uint32_t frameIndex) const;

        /// @brief 組 frameIndex の BLAS を、その組のスキンした位置から作るか更新する命令を記録する（位置のバッファは、呼ぶ側が NON_PIXEL_SHADER_RESOURCE にしておく）。
        /// @param commandList       記録するリスト（直接か計算のキューの物。借用）
        /// @param geometrySubMeshes 幾何の番号ごとのサブメッシュの番号（MeshRaytracingResources::GetGeometrySubMeshes。TLAS の幾何の表と同じ並び）
        /// @param frameIndex        今の組の番号
        /// @return 記録できたら true（作れなければ Error を出して false）
        [[nodiscard]] bool BuildOrUpdate(GraphicsDevice& device, ID3D12GraphicsCommandList4* commandList, const Mesh& mesh, std::span<const std::uint32_t> geometrySubMeshes, std::uint32_t frameIndex);

        /// @brief 組 frameIndex の BLAS の GPU の番地（作っていなければ 0）。
        [[nodiscard]] std::uint64_t GetAccelerationStructureAddress(std::uint32_t frameIndex) const;

        /// @brief 持っている物を、GPU が使い終わってから手放す。何度呼んでもよい。
        void Release();

    private:
        /// @brief 1 つの組の物。
        struct FrameCopy {
            Microsoft::WRL::ComPtr<ID3D12Resource> m_positions;             ///< スキンした位置（float3）
            Microsoft::WRL::ComPtr<ID3D12Resource> m_accelerationStructure; ///< BLAS（ALLOW_UPDATE）
        };

        GraphicsDevice* m_device = nullptr;     ///< 借用（作った物を遅延解放に渡す）
        const Mesh* m_mesh = nullptr;           ///< 位置のバッファと BLAS を作ったときの Mesh（替わったら作り直す）
        std::uint64_t m_indexBufferAddress = 0; ///< 作ったときのインデックスバッファの番地（Mesh が作り直されたら変わる）
        std::uint32_t m_vertexCount = 0;
        std::array<FrameCopy, kCopyCount> m_copies;       ///< 組ごとの位置と BLAS
        Microsoft::WRL::ComPtr<ID3D12Resource> m_scratch; ///< 作るときと更新するときの作業用の領域（大きい方に合わせる。全部の組で 1 本）
        std::uint64_t m_accelerationStructureSize = 0;    ///< BLAS の大きさ（最初の prebuild で決める。全部の組で同じ）
        std::uint64_t m_scratchSize = 0;                  ///< 作業用の領域の大きさ
        std::optional<std::uint32_t> m_lastBuiltIndex;    ///< 最後に作るか更新した組（次の更新の元。無ければ作る）
    };
} // namespace Engine
