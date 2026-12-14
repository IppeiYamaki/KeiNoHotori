#pragma once

#include <cstdint>
#include <memory>

#include "Engine/Graphics/GpuDescriptorHeap.h"

namespace Engine {
    class GpuBuffer;
    class GraphicsDevice;
    class Mesh;

    /// @brief 頂点ごとの水と流れ（濡れの仕組みの wt2）の、物 1 つぶんの GPU のバッファ。
    /// @note  Wetness の Component が持ち（流れを on にした物）、描く要求（WetnessFlowItem）に借用で貸す。WetnessFlowPass が、その Mesh で初めて流すフレームの
    ///        前（PrepareFrame）に EnsureCreated で作り、Mesh が替わったら作り直す。持ち主が先に壊れても、バッファは GpuBuffer の遅延解放、スキンの重みの枡は
    ///        FreeDescriptorLater で、GPU が使い終わってから手放す（FW12-GPU-003）。どの物も主のスレッドだけで使う。
    ///        バッファ（全部、計算シェーダーで書く生のバッファ）: 位置と法線（32 バイト × 頂点）、代表の番号・触れる数・水・渡す水・描く水（4 バイト × 頂点）、
///        流れの下の向き（16 バイト × 頂点。休みの姿勢のモデルの空間。wt3）、今の速さと滴の溜まり（16 バイト × 頂点。xyz が速さ、w が溜まり。wt4）、
    ///        同じ位置をまとめる表（8 バイト × 枠。頂点の数の 2 倍以上の 2 の累乗）。
    class WetnessFlowResources final {
    public:
        WetnessFlowResources();
        ~WetnessFlowResources();
        WetnessFlowResources(const WetnessFlowResources&) = delete;
        WetnessFlowResources& operator=(const WetnessFlowResources&) = delete;

        /// @brief mesh の頂点の数のバッファを作る（作り済みで同じ Mesh なら何もしない。替わっていれば手放して作り直し、初めの 1 回の計算をやり直す印を立てる）。
        /// @return 作れていれば true（作れなければ、Error を GpuBuffer が出して false。次のフレームにもう 1 回試す）
        [[nodiscard]] bool EnsureCreated(GraphicsDevice& device, const Mesh& mesh);

        /// @brief 持っている物を手放す（GPU が使い終わってから）。何度呼んでもよい。
        void Destroy();

        /// @brief バッファを作ったか。
        [[nodiscard]] bool IsCreated() const { return m_renderWater != nullptr; }

        /// @brief 初めの 1 回の計算（表と代表と触れる数）が済んだか。
        [[nodiscard]] bool IsWelded() const { return m_isWelded; }
        void MarkWelded() { m_isWelded = true; }

        /// @brief 最後に流したフレームの番号（同じフレームの 2 つ目の視点で、もう 1 回流さないため）。
        [[nodiscard]] std::uint64_t GetLastStepFrame() const { return m_lastStepFrame; }
        void SetLastStepFrame(std::uint64_t frame) { m_lastStepFrame = frame; }

        /// @brief 描く水のバッファの SRV の枡の番号（物の表の ObjectData::m_vertexWaterSrvIndex に入れる。作る前と、初めの 1 回の前は 0 = 頂点の水なし）。
        [[nodiscard]] std::uint32_t GetVertexWaterSrvIndex() const;

        /// @brief 流れの下の向きのバッファの SRV の枡の番号（物の表の ObjectData::m_flowDownSrvIndex に入れる。描く水と同じく、初めの 1 回の前は 0。wt3）。
        [[nodiscard]] std::uint32_t GetFlowDownSrvIndex() const;

        /// @brief スキンの重みの生の SRV の枡の番号（スキンの無い Mesh か、作る前は 0）。
        [[nodiscard]] std::uint32_t GetSkinWeightSrvIndex() const { return m_skinWeightSrv.IsValid() ? m_skinWeightSrv.m_index : 0u; }

        /// @brief 表の枠の数（2 の累乗。作る前は 0）。
        [[nodiscard]] std::uint32_t GetHashCapacity() const { return m_hashCapacity; }

        /// @brief 作ったときの Mesh の番号（Mesh::GetId。作る前は 0。描く側が、今の Mesh のバッファかを見る）。
        [[nodiscard]] std::uint32_t GetMeshId() const { return m_meshId; }

        /// @brief 頂点の数の上限（表の枠の数 × 計算の 1 群の数が、群の数の上限 65535 に入る数）。超える Mesh には作らない。
        static constexpr std::uint32_t kMaxVertexCount = 1u << 20;

        /// @brief 頂点の数（作る前は 0）。
        [[nodiscard]] std::uint32_t GetVertexCount() const { return m_vertexCount; }

        [[nodiscard]] GpuBuffer& GetPositions() const { return *m_positions; }
        [[nodiscard]] GpuBuffer& GetRepresentatives() const { return *m_representatives; }
        [[nodiscard]] GpuBuffer& GetValences() const { return *m_valences; }
        [[nodiscard]] GpuBuffer& GetWater() const { return *m_water; }
        [[nodiscard]] GpuBuffer& GetDelta() const { return *m_delta; }
        [[nodiscard]] GpuBuffer& GetRenderWater() const { return *m_renderWater; }
        [[nodiscard]] GpuBuffer& GetHash() const { return *m_hash; }
        [[nodiscard]] GpuBuffer& GetFlowDown() const { return *m_flowDown; }
        [[nodiscard]] GpuBuffer& GetVelocities() const { return *m_velocities; }

        /// @brief 位置のバッファに、前のフレームの位置が入っているか（初めて位置を書くフレームは、速さを 0 にする。wt4）。
        [[nodiscard]] bool HasPreviousPositions() const { return m_hasPreviousPositions; }
        void MarkPreviousPositions() { m_hasPreviousPositions = true; }

    private:
        std::unique_ptr<GpuBuffer> m_positions;
        std::unique_ptr<GpuBuffer> m_representatives;
        std::unique_ptr<GpuBuffer> m_valences;
        std::unique_ptr<GpuBuffer> m_water;
        std::unique_ptr<GpuBuffer> m_delta;
        std::unique_ptr<GpuBuffer> m_renderWater;
        std::unique_ptr<GpuBuffer> m_hash;
        std::unique_ptr<GpuBuffer> m_flowDown;
        std::unique_ptr<GpuBuffer> m_velocities;
        GpuDescriptor m_skinWeightSrv;      ///< スキンの重みの生の SRV（スキンの Mesh だけ）
        GraphicsDevice* m_device = nullptr; ///< 借用（作ったデバイス。枡を手放すのに使う）
        std::uint32_t m_meshId = 0;         ///< 作ったときの Mesh の番号（Mesh::GetId。替わったら作り直す）
        std::uint32_t m_vertexCount = 0;
        std::uint32_t m_hashCapacity = 0;
        std::uint64_t m_lastStepFrame = 0;
        bool m_isWelded = false;
        bool m_hasPreviousPositions = false;
        std::uint32_t m_rejectedMeshId = 0; ///< 頂点の数が上限を超えて断った Mesh の番号（Error を 1 回だけ出す）
    };
} // namespace Engine
