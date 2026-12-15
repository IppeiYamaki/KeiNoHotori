#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Vector3.h"

#if ENGINE_DEBUG_TOOLS
#include "Engine/Graphics/GpuReadback.h"
#endif

namespace Engine {
    class GpuBuffer;
    class GraphicsDevice;
    struct RenderContext;
    struct RenderView;

    /// @brief メッシュシェーダーの道の塊の数を数えるパスと段（DOD-2 の ⑫b。数え札の区画の番号）。
    enum class MeshletCullSlot : std::uint32_t {
        OpaqueEarly, ///< 不透明の 1 段目（OpaquePass。遮蔽を試さない視点も、ここに入る）
        OpaqueLate,  ///< 不透明の 2 段目（OpaqueLatePass。⑪）
        Shadow,      ///< 影の絵（ShadowPass。段と枠ごとに数えた合計）
        Count,
    };

    /// @brief 1 つのパスと段の、1 フレームあたりの塊の数（GPU の数え札の、読み戻しの間の増えを、間のフレームの数で割った平均。DOD-2 の ⑫b）。
    struct MeshletCullCounts final {
        std::uint32_t m_tested = 0;       ///< 試した塊（描く組のサブメッシュの塊の数 × インスタンスの数。影は枠ごと）
        std::uint32_t m_drawn = 0;        ///< 描いた塊
        std::uint32_t m_frustum = 0;      ///< 視錐台で捨てた塊
        std::uint32_t m_cone = 0;         ///< 法線の錐で捨てた塊
        std::uint32_t m_occluded = 0;     ///< 遮蔽で捨てた塊
        std::uint32_t m_drawnEarlier = 0; ///< 2 段目で、1 段目に描いたので描かなかった塊（2 段目だけ）
    };

    /// @brief GPU の塊の数（メインの視点。CPU の視錐台の数 FrustumCullingStats とは別。RenderSystem::GetMeshletCullStats。DOD-2 の ⑫b）。
    struct MeshletCullStats final {
        std::array<MeshletCullCounts, static_cast<std::size_t>(MeshletCullSlot::Count)> m_slots{};
        bool m_isValid = false; ///< 1 回でも読み戻せたか（メッシュシェーダーの道で描いていないと、数は全部 0）
    };

    /// @brief AS が読む Debug の塊（HLSL の ModelMeshlet.hlsli の MeshletDebug。リングに描く組ごとに書き、MeshletCB::g_meshletDebugOffset に位置を入れる）。
    struct MeshletDebugGpu final {
        std::uint32_t m_statsBuffer = 0;     ///< 数え札の生の UAV の枡の番号
        std::uint32_t m_statsByteOffset = 0; ///< パスと段の区画の頭（バイト。MeshletCullSlot × kMeshletCullStatsSlotBytes）
        std::uint32_t m_flags = 0;           ///< kMeshletDebugFlagFrozen
        std::uint32_t m_pad = 0;
        Matrix m_frozenViewProjection;        ///< 止めた視点のビュー × 射影（m_flags が kMeshletDebugFlagFrozen のときだけ読む）
        float m_frozenCameraPosition[3] = {}; ///< 止めた視点の目の位置（法線の錐の試し）
        float m_pad2 = 0.0f;
    };
    static_assert(sizeof(MeshletDebugGpu) == 96, "ModelMeshlet.hlsli's LoadMeshletDebug must be updated together.");
    inline constexpr std::uint32_t kMeshletDebugFlagFrozen = 1u; ///< HLSL の MESHLET_DEBUG_FLAG_FROZEN
    /// @brief 数え札の区画 1 つの大きさ（uint 8 つ。HLSL の MESHLET_CULL_STATS_TESTED（0）と MESHLET_CULL_STATS_OUTCOME + 行き先（1〜5））。
    inline constexpr std::uint32_t kMeshletCullStatsSlotWords = 8;
    inline constexpr std::uint32_t kMeshletCullStatsSlotBytes = kMeshletCullStatsSlotWords * 4;

#if ENGINE_DEBUG_TOOLS
    /// @brief メッシュシェーダーの道の塊の数え札と、カリングの視点を止める印（Debug だけ。DOD-2 の ⑫b。RenderSystem が持ち、メインの視点の RenderViewFrame に
    ///        置く。描く側（RenderItemDrawer と ShadowItemDrawer）は、置かれた視点だけ WriteBlock でリングに Debug の塊を書き、AS が数を足す）。
    /// @note  数え札は毎フレーム消さず足し続け、kReadbackInterval フレームごとに読み戻して、前に読んだ値との差を間のフレームの数で割る（影と不透明の束の
    ///        順によらず、区画を消す場所が要らない。数は 1 フレームの平均で、数十フレーム遅れる）。数え札の状態は、描く側が Scope で UNORDERED_ACCESS へ
    ///        移し、終わりに COMMON へ戻す（GpuBuffer の決まり。影の束と場面の束が並べて記録するので、バリアは ResourceStateTracker を通さずに直に出す。記録の順の状態は、
    ///        場面の束の読み戻しだけが動かす）。
    class MeshletCullDebug final {
    public:
        /// @brief 読み戻す間隔（メインの視点のフレームの数）。
        static constexpr std::uint32_t kReadbackInterval = 30;

        /// @brief 描く側の 1 回の呼び出しの間、数え札を UNORDERED_ACCESS に置き、終わりに COMMON へ戻す（WriteBlock を 1 回でも呼んだときだけ）。
        class Scope final {
        public:
            explicit Scope(RenderContext& context);
            ~Scope();
            Scope(const Scope&) = delete;
            Scope& operator=(const Scope&) = delete;
            /// @brief 組 1 つの Debug の塊をリングに書き、位置を返す（数え札が無い視点・作れない時は kMeshletNoBuffer）。
            [[nodiscard]] std::uint32_t WriteBlock(MeshletCullSlot slot);

        private:
            RenderContext& m_context;
            MeshletCullDebug* m_owner = nullptr; ///< 今の視点の数え札（メインの視点の Debug の構成だけ。無ければ nullptr）
            bool m_isUsed = false;
        };

        MeshletCullDebug() = default;
        ~MeshletCullDebug(); ///< Finalize を呼ぶ（CPP-OWN-004）
        MeshletCullDebug(const MeshletCullDebug&) = delete;
        MeshletCullDebug& operator=(const MeshletCullDebug&) = delete;

        /// @brief 数え札を作る（作れなければ数えない。Error は GpuBuffer が出す）。
        void Initialize(GraphicsDevice& device);
        void Finalize();

        /// @brief メインの視点の記録の頭で呼ぶ（読み戻した札を読み、止める印の値を、止めた瞬間の視点で覚える）。
        void BeginMainView(const RenderView& view);
        /// @brief 数え札を読み戻す命令を、間隔ごとに記録する（メインの視点の 2 段目のパスから。数を足すパスより後ならどこでもよい）。
        void RecordReadback(RenderContext& context);

        /// @brief カリングの視点を止めるか（止めた次のフレームの視点で止まる。外すと今の視点に戻る）。
        void SetViewFrozen(bool isFrozen);
        [[nodiscard]] bool IsViewFrozen() const { return m_isFrozenRequested; }
        /// @brief 止めた視点のビュー × 射影（止めていない・まだ覚えていないときは空。CPU の視錐台も、これで試す）。
        [[nodiscard]] const std::optional<Matrix>& GetFrozenViewProjection() const { return m_frozenViewProjection; }

        /// @brief メッシュシェーダーの道の不透明の塊の、視錐台と法線の錐の試しを切るか（前後の絵と数を比べる。メインの視点だけ。遮蔽の切りは、プロファイラーの窓の
        ///        「遮蔽のカリング」）。
        void SetFrustumTestEnabled(bool isEnabled) { m_isFrustumTestEnabled = isEnabled; }
        [[nodiscard]] bool IsFrustumTestEnabled() const { return m_isFrustumTestEnabled; }
        void SetConeTestEnabled(bool isEnabled) { m_isConeTestEnabled = isEnabled; }
        [[nodiscard]] bool IsConeTestEnabled() const { return m_isConeTestEnabled; }
        /// @brief 描く側が MeshletCB::g_meshletCullFlags に掛ける印（切った試しの印を落とす）。
        [[nodiscard]] std::uint32_t GetCullFlagMask() const;
        /// @brief LOD の段を選ぶ視点を止めるか（Application が RenderFrame::m_isLodViewFrozen に写し、Scene が前の視点を使い続ける。カリングの視点とは別の印）。
        void SetLodViewFrozen(bool isFrozen) { m_isLodViewFrozen = isFrozen; }
        [[nodiscard]] bool IsLodViewFrozen() const { return m_isLodViewFrozen; }
        /// @brief 選んだ物の Mesh の塊の囲む球を線で描くか（Application が描く。多くて 512 個）。
        void SetSelectedMeshletSpheresShown(bool isShown) { m_isSelectedMeshletSpheresShown = isShown; }
        [[nodiscard]] bool IsSelectedMeshletSpheresShown() const { return m_isSelectedMeshletSpheresShown; }

        [[nodiscard]] const MeshletCullStats& GetStats() const { return m_stats; }

    private:
        void PollReadback();

        GraphicsDevice* m_device = nullptr;
        std::unique_ptr<GpuBuffer> m_statsBuffer;
        GpuReadback m_readback;
        /// @brief 読み戻しの札と、その時のメインの視点のフレームの番号。
        struct Ticket final {
            GpuReadbackTicket m_ticket;
            std::uint64_t m_frame = 0;
        };
        std::vector<Ticket> m_tickets;
        std::uint64_t m_frame = 0; ///< メインの視点のフレームの数（BeginMainView ごとに 1 つ）
        std::array<std::uint32_t, static_cast<std::size_t>(MeshletCullSlot::Count) * kMeshletCullStatsSlotWords> m_lastValues{};
        std::uint64_t m_lastFrame = 0;
        bool m_hasLastValues = false;
        MeshletCullStats m_stats;
        bool m_isFrozenRequested = false;
        bool m_isFrustumTestEnabled = true;
        bool m_isConeTestEnabled = true;
        bool m_isSelectedMeshletSpheresShown = false;
        bool m_isLodViewFrozen = false;
        std::optional<Matrix> m_frozenViewProjection;
        Vector3 m_frozenCameraPosition;
    };
#endif // ENGINE_DEBUG_TOOLS
} // namespace Engine
