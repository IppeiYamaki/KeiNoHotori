#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "Engine/Graphics/Terrain/TerrainLayers.h"
#include "Engine/Graphics/Terrain/TerrainTexelMap.h"
#include "Engine/Graphics/Texture.h"

namespace Engine {
    class GraphicsDevice;

    /// @brief 地形の表面に重ねる絵（層の重み 2 枚、重ね表示 1 枚、濡れ 1 枚。1 枡 1 画素の RGBA8）の、CPU の写しと GPU の絵（9 の段の 9e2n の a②。濡れの絵は
    ///        濡れの仕組みの wt1。R に濡れの値（TerrainComponent が書く。kTerrainWetnessLevelsPerUnit）を持つ）。
    /// @note  ゲームが読み込みのときに作って（Scene からは GraphicsDevice に届かない。TryCreateTerrainMeshSet と同じ）、TerrainComponent::SetSurfaceMaps に渡す。
    ///        - 書くのは CPU の写し（GetWeightMap と GetOverlayMap の Write と Fill。TerrainComponent の WriteLayerWeights などが呼ぶ）。
    ///        - 変わった四角は、描くフレームの前の束（影の束と場面の束の前。主のスレッド）で、RenderSystem::Draw が Upload を呼んで GPU の絵へ写す
    ///          （待たない。1 フレームに写す量は、kMaxUploadBytesPerFrame と、アップロードのリングの区画の残りの半分の、小さい方まで。残りは次のフレーム。
    ///          写るまでは、前の中身で描かれる）。絵の状態を書くのは前の束だけで、影の束と場面の束は読むだけ（FW12-GPU-010）。
    ///        - GPU の絵: 重みと濡れは Data の絵（UNORM のまま読む）、重ね表示は Color の絵（RGB が見た目の色で、読むと線形の値。A が濃さ）。ミップは無い。
    ///        - 初めの中身: 重みの絵 0 は (255, 0, 0, 0)（全部が層 0）、重みの絵 1 と重ね表示と濡れは 0。
    ///        - 画素は行ごとに x の順で、行 0 は z = 0 の側（TerrainChunkMesh の UV と同じ）。
    ///        device を渡さない Create（CPU の写しだけ）は、device の無い所（試し）のための物（Upload は何もしない）。主のスレッドだけで使う。
    class TerrainSurfaceMaps final {
    public:
        /// @brief 絵の数（重み kTerrainWeightMapCount 枚 + 重ね表示 1 枚 + 濡れ 1 枚）。
        static constexpr std::size_t kMapCount = kTerrainWeightMapCount + 2;
        /// @brief 1 フレームに、地形の表面の絵（その Scene の全部）のためにアップロードのリングから切り出す量の上限（バイト）。
        static constexpr std::uint64_t kMaxUploadBytesPerFrame = 512ull * 1024ull;

        TerrainSurfaceMaps();
        ~TerrainSurfaceMaps();
        TerrainSurfaceMaps(const TerrainSurfaceMaps&) = delete;
        TerrainSurfaceMaps& operator=(const TerrainSurfaceMaps&) = delete;

        /// @brief CPU の写しだけを作る（GPU の絵は持たない。device の無い所のための物）。作成済みなら作り直す。
        /// @param width  幅（画素 = 地形の x の枡の数。1〜TerrainTexelMap::kMaxSize）
        /// @param height 高さ（画素 = 地形の z の枡の数。同じ範囲）
        /// @return 大きさが範囲の外なら、Error を出して、中身の無い状態で false
        [[nodiscard]] bool Create(std::uint32_t width, std::uint32_t height);

        /// @brief CPU の写しと GPU の絵を作り、初めの中身を写す（読み込みのとき。写し終わるまで 1 回待つか、呼ぶ側の束に乗る。Texture::Create と同じ）。作成済みなら作り直す。
        /// @return 作れなければ（Error は作る所が出す）、中身の無い状態で false
        [[nodiscard]] bool Create(GraphicsDevice& device, std::uint32_t width, std::uint32_t height);

        /// @brief 手放す（GPU の絵は遅延解放の列へ）。何度呼んでもよい。
        void Destroy();

        /// @brief CPU の写しがあるか（Create に成功した後）。
        [[nodiscard]] bool IsCreated() const { return !m_texelMaps.empty(); }

        /// @brief GPU の絵があるか（device を渡した Create に成功した後。無ければ、シェーダーに渡せる絵が無い）。
        [[nodiscard]] bool HasTextures() const { return m_device != nullptr; }

        /// @brief 絵の幅（画素。作っていなければ 0）。
        [[nodiscard]] std::uint32_t GetWidth() const { return IsCreated() ? m_texelMaps.front().GetWidth() : 0; }

        /// @brief 絵の高さ（画素。作っていなければ 0）。
        [[nodiscard]] std::uint32_t GetHeight() const { return IsCreated() ? m_texelMaps.front().GetHeight() : 0; }

        /// @brief 重みの絵の CPU の写し（index は 0 か 1。0 の R・G・B・A が層 0〜3、1 が層 4〜7。作っていないか、外の番号は、アサートで止める）。
        [[nodiscard]] TerrainTexelMap& GetWeightMap(std::uint32_t index);
        [[nodiscard]] const TerrainTexelMap& GetWeightMap(std::uint32_t index) const;

        /// @brief 重ね表示の絵の CPU の写し（RGB が見た目の色、A が濃さ。作っていなければ、アサートで止める）。
        [[nodiscard]] TerrainTexelMap& GetOverlayMap();
        [[nodiscard]] const TerrainTexelMap& GetOverlayMap() const;

        /// @brief 濡れの絵の CPU の写し（R が濡れの値。作っていなければ、アサートで止める。濡れの仕組みの wt1）。
        [[nodiscard]] TerrainTexelMap& GetWetnessMap();
        [[nodiscard]] const TerrainTexelMap& GetWetnessMap() const;

        /// @brief 重みの絵の SRV の枡の番号（GPU の絵が無ければ 0）。
        [[nodiscard]] std::uint32_t GetWeightMapSrvIndex(std::uint32_t index) const;

        /// @brief 重ね表示の絵の SRV の枡の番号（読むと線形の値。GPU の絵が無ければ 0）。
        [[nodiscard]] std::uint32_t GetOverlayMapSrvIndex() const;

        /// @brief 濡れの絵の SRV の枡の番号（GPU の絵が無ければ 0。濡れの仕組みの wt1）。
        [[nodiscard]] std::uint32_t GetWetnessMapSrvIndex() const;

        /// @brief まだ GPU の絵へ写していない変わった四角があるか（GPU の絵が無ければ false）。
        [[nodiscard]] bool HasPendingUploads() const;

        /// @brief 変わった四角を GPU の絵へ写す（フレームの中で、主の今の束のコマンドリストに積む。前の束で、RenderSystem::Draw が呼ぶ）。
        /// @param budgetBytes この回に、アップロードのリングから切り出してよい量（バイト。呼ぶ側が、リングの残りから決める。FW12-GPU-004）
        /// @return 切り出した量（バイト。budgetBytes 以下。ComputeTerrainTexelUploadBytes の和）
        /// @note  予算に入らない四角は、変わった四角に戻して次のフレームに回す（PlanTerrainTexelUploads）。GPU の絵が無ければ、何もしない（変わった四角は残る）。
        ///        フレームの外で呼ぶのは誤り（アサート。写さずに 0 を返す）。
        std::uint64_t Upload(std::uint64_t budgetBytes);

    private:
        std::vector<TerrainTexelMap> m_texelMaps;   ///< CPU の写し（重み kTerrainWeightMapCount 枚、重ね表示、濡れの順。作っていなければ空）
        std::array<Texture, kMapCount> m_textures;  ///< GPU の絵（同じ順。device を渡した Create で作る）
        std::vector<std::uint8_t> m_uploadScratch;  ///< 写す四角の画素を、行の間に隙間なく並べる作業用の列（Upload が使い回す）
        GraphicsDevice* m_device = nullptr;         ///< 借用（GPU の絵を作ったデバイス。無ければ nullptr）
    };
} // namespace Engine
