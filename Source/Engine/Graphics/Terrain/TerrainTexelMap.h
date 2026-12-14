#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Engine {
    /// @brief 地形に重ねる絵の 1 画素（R8G8B8A8_UNORM。メモリの上で R、G、B、A の順の 4 バイト）。
    struct TerrainTexel final {
        std::uint8_t m_r = 0;
        std::uint8_t m_g = 0;
        std::uint8_t m_b = 0;
        std::uint8_t m_a = 0;

        [[nodiscard]] bool operator==(const TerrainTexel& other) const = default;
    };
    static_assert(sizeof(TerrainTexel) == 4, "TerrainTexel must be 4 bytes (R8G8B8A8_UNORM).");

    /// @brief 絵の中の四角（画素。左上の角が (m_x, m_y)）。
    struct TerrainTexelRect final {
        std::uint32_t m_x = 0;
        std::uint32_t m_y = 0;
        std::uint32_t m_width = 0;
        std::uint32_t m_height = 0;

        [[nodiscard]] bool operator==(const TerrainTexelRect& other) const = default;
    };

    /// @brief 地形に重ねる RGBA8 の絵（層の重み、重ね表示）の CPU の写しと、変わった四角（9 の段の 9e2n の a② の CPU の所）。
    /// @note  D3D12 に触れない値（主のスレッドで使う）。変わった四角だけが、GPU の絵へ写る（GPU の絵は TerrainSurfaceMaps が持ち、RenderSystem::Draw が前の束で写す）。
    ///        画素は行ごとに x の順（番号 = y × 幅 + x）。地形に使うときは 1 枡 1 画素で、行 0 は z = 0 の側（TerrainChunkMesh の UV と同じ）。
    ///        作った直後は、全部が変わった四角（GPU の絵へ最初に全部を写すため）。
    ///        変わった四角は、足すたびに、2 つを包む四角の画素の数が 2 つの画素の数の和以下なら（別々に写すより増えないなら）1 つにまとめる
    ///        （重なる物、中に入る物、同じ幅か高さで隣り合う物）。数が kMaxDirtyRects を超えたら、全部を包む 1 つの四角にする。
    ///        残った四角どうしは重なることがある（同じ画素を 2 回写すだけ）。
    class TerrainTexelMap final {
    public:
        /// @brief 1 つの軸の画素の数の最大（地形の 1 つの軸の枡の数の最大と同じ）。
        static constexpr std::uint32_t kMaxSize = 4096;
        /// @brief 持っておく変わった四角の数の最大（超えたら、全部を包む 1 つの四角にまとめる）。
        static constexpr std::size_t kMaxDirtyRects = 16;

        /// @brief 絵を作る（全部の画素が fill）。
        /// @param width  幅（画素。1〜kMaxSize）
        /// @param height 高さ（画素。1〜kMaxSize）
        /// @return 大きさが範囲の外なら、Error を出して std::nullopt
        [[nodiscard]] static std::optional<TerrainTexelMap> TryCreate(std::uint32_t width, std::uint32_t height, TerrainTexel fill = {});

        [[nodiscard]] std::uint32_t GetWidth() const { return m_width; }
        [[nodiscard]] std::uint32_t GetHeight() const { return m_height; }
        /// @brief 全部の画素（行ごとに x の順）。
        [[nodiscard]] std::span<const TerrainTexel> GetTexels() const { return m_texels; }
        /// @brief 画素 (x, y)（範囲の外ならアサートで止め、Release では端に収めて読む）。
        [[nodiscard]] TerrainTexel GetTexel(std::uint32_t x, std::uint32_t y) const;

        /// @brief 四角の範囲を書く。
        /// @param rect   書く範囲（幅と高さは 1 以上で、絵の中）
        /// @param texels 書く画素（rect の行ごとに x の順。幅 × 高さ個）
        /// @return 範囲が空か絵の外、画素の数が合わないときは、Error を出して何も変えずに false
        /// @note  前と値が変わった画素を包む四角だけを、変わった四角に足す（同じ値を書いただけなら足さない。毎フレーム全部を書き直しても、
        ///        写すのは変わった所だけ）。
        bool Write(const TerrainTexelRect& rect, std::span<const TerrainTexel> texels);

        /// @brief 四角の範囲を 1 つの値で埋める（返す値と、変わった四角の決まりは Write と同じ）。
        bool Fill(const TerrainTexelRect& rect, TerrainTexel texel);

        /// @brief 全部を変わった四角にする（描画の側が GPU の絵を作り直したときに呼ぶ）。
        void MarkAllDirty();

        /// @brief 四角の範囲を、変わった四角に足す（描画の側が、このフレームに写し切れなかった範囲を戻すときに呼ぶ。まとめ方はクラスの説明）。
        /// @return 範囲が空か絵の外なら、Error を出して何も変えずに false
        bool MarkDirty(const TerrainTexelRect& rect);

        /// @brief まだ写していない変わった四角があるか。
        [[nodiscard]] bool HasDirtyRects() const { return !m_dirtyRects.empty(); }

        /// @brief 変わった四角を、上の行から（同じ行なら左から）の順で返し、空にする。
        [[nodiscard]] std::vector<TerrainTexelRect> TakeDirtyRects();

    private:
        TerrainTexelMap() = default;

        /// @brief rect が空でなく、絵の中に収まっているか。
        [[nodiscard]] bool IsInside(const TerrainTexelRect& rect) const;

        /// @brief rect の範囲を書く（isSingle なら全部を texels[0] で、そうでなければ texels の rect の行ごとの値で）。変わった画素を包む四角を、変わった四角に足す。
        void WriteTexels(const TerrainTexelRect& rect, const TerrainTexel* texels, bool isSingle);

        /// @brief 変わった四角を 1 つ足す（まとめ方はクラスの説明）。
        void AddDirtyRect(TerrainTexelRect rect);

        std::vector<TerrainTexel> m_texels;
        std::vector<TerrainTexelRect> m_dirtyRects;
        std::uint32_t m_width = 0;
        std::uint32_t m_height = 0;
    };

    /// @brief GPU の絵へ写すときの、元の行の間隔の境界（バイト。D3D12 の決まりの 256。TerrainSurfaceMaps が static_assert で合わせる）。
    inline constexpr std::uint64_t kTerrainTexelUploadRowAlignment = 256;

    /// @brief GPU の絵へ写すときの、元の置き場所の境界（バイト。D3D12 の決まりの 512。同じ）。
    inline constexpr std::uint64_t kTerrainTexelUploadPlacementAlignment = 512;

    /// @brief 四角 1 つを GPU の絵へ写すときに、アップロードのリングから切り出す量（バイト。行の間隔を境界に切り上げて高さを掛け、置き場所の境界に切り上げた数）。
    ///        幅か高さが 0 の四角は 0。
    [[nodiscard]] std::uint64_t ComputeTerrainTexelUploadBytes(const TerrainTexelRect& rect);

    /// @brief このフレームに写す四角と、次のフレームに回す四角。
    struct TerrainTexelUploadPlan final {
        std::vector<TerrainTexelRect> m_uploads;   ///< このフレームに写す四角（渡した順）
        std::vector<TerrainTexelRect> m_deferred;  ///< 次のフレームに回す四角（渡した順）
        std::uint64_t m_uploadBytes = 0;           ///< m_uploads が切り出す量の和（ComputeTerrainTexelUploadBytes の和。budgetBytes 以下）
    };

    /// @brief 変わった四角のうち、予算に入る分を、このフレームに写す四角に選ぶ（描画の側が、1 フレームに写す量を抑えるために使う）。
    /// @param dirtyRects  変わった四角（TerrainTexelMap::TakeDirtyRects の順）
    /// @param budgetBytes このフレームに切り出してよい量（バイト）
    /// @note  渡した順に、全部が入る四角は丸ごと選ぶ。入らない四角は、上から入る行だけを選び、残りの行を次のフレームに回す（1 行も入らなければ丸ごと回す）。
    ///        1 つでも回した後の四角は、全部回す（上の行から順に写るように、順を変えない）。
    [[nodiscard]] TerrainTexelUploadPlan PlanTerrainTexelUploads(std::span<const TerrainTexelRect> dirtyRects, std::uint64_t budgetBytes);
} // namespace Engine
