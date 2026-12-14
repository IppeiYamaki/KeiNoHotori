#pragma once

#if ENGINE_DEBUG_TOOLS

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "Engine/Graphics/GpuReadback.h"
#include "Engine/Render/EditorPickOwner.h"

struct ID3D12GraphicsCommandList;

namespace Engine {
    class GraphicsDevice;
    class ResourceStateTracker;
    struct TrackedResource;

    /// @brief 物の番号の的で選ぶ 1 画素（編集用の的の画素の位置）と、頼みの番号。
    struct EditorPickRequest {
        std::uint64_t m_id = 0; ///< 頼みの番号（EditorPicking::RequestPick が 1 から振る）
        std::uint32_t m_x = 0;  ///< 列（編集用の的の画素。左が 0）
        std::uint32_t m_y = 0;  ///< 行（同じ。上が 0）
    };

    /// @brief 選んだ結果。
    struct EditorPickResult {
        std::uint64_t m_requestId = 0; ///< どの頼みの結果か
        EditorPickOwner m_owner;       ///< 画素に写っていた物の持ち主（何も無ければ、持ち主なし）
    };

    /// @brief Debug の Scene の窓のクリックで物を選ぶ口と、選んだ物の縁の口を、DebugTools と Render の間でつなぐ部品（レーン E）。Application が持ち、
    ///        SceneDebugPanel（頼む・結果を読む・縁を付ける物を書く）と、EditorPickPass（頼みを取って番号の的を描き、1 画素を読み戻す）と、
    ///        EditorSelectionOutlinePass（縁を付ける物を読む）が借りる。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。主のスレッドだけで使う（読み戻しの GpuReadback の決まり）。
    ///        流れ: 入力の段で RequestPick → そのフレームの Draw で、編集用の視点を描くときに EditorPickPass が TakeRequest して描き、RecordReadback で 1 画素の
    ///        写しを記録する → 数フレーム後の入力の段の PollResult で、番号を持ち主に直して返す。番号は「そのフレームの要求の並びの位置 + 1」で、
    ///        番号から持ち主への表は、記録したときに受け取って覚える（0 は何も無い）。
    ///        頼みは 1 つだけ持つ（新しい頼みは、まだ描いていない頼みと、読み戻しを待っている頼みを捨てる）。編集用の視点を描かないフレームは、頼みを残したまま待つ。
    class EditorPicking final {
    public:
        EditorPicking() = default;
        ~EditorPicking(); ///< Finalize を呼ぶ（CPP-OWN-004）
        EditorPicking(const EditorPicking&) = delete;
        EditorPicking& operator=(const EditorPicking&) = delete;

        /// @brief 読み戻しの部品を初期化する（device は借用。この部品より長く生きること。呼んだスレッドを主のスレッドとして覚える）。
        void Initialize(GraphicsDevice& device);

        /// @brief 読み戻しを待つ頼みと、まだ描いていない頼みを捨てる。何度呼んでもよい。
        void Finalize();

        /// @brief (x, y) の画素に写っている物を選ぶ頼みを出す（前の頼みは捨てる）。
        /// @return 頼みの番号（PollResult の結果の m_requestId と比べる）
        std::uint64_t RequestPick(std::uint32_t x, std::uint32_t y);

        /// @brief 頼みを全部捨てる（まだ描いていない物と、読み戻しを待っている物。Scene を切り替えたときなど）。
        void CancelPick();

        /// @brief まだ描いていない頼みだけを捨てる（頼んだフレームに編集用の視点が描かれなかった古い頼みを、後のフレームの絵で選ばないため。読み戻しを待つ頼みは残す）。
        void DropUndrawnRequest() { m_request.reset(); }

        /// @brief 読み戻しが済んでいれば、結果を返す（待たない。済んでいなければ std::nullopt。読めなかった頼み（デバイスが落ちたなど）も、捨てて std::nullopt）。
        [[nodiscard]] std::optional<EditorPickResult> PollResult();

        /// @brief まだ描いていない頼みか、読み戻しを待っている頼みがあるか。
        [[nodiscard]] bool IsPickPending() const { return m_request.has_value() || m_inFlight.has_value(); }

        /// @brief まだ描いていない頼みを取り出す（EditorPickPass が、編集用の視点を描くときに呼ぶ。取ったら、同じ Draw の中で RecordReadback を呼ぶこと）。
        [[nodiscard]] std::optional<EditorPickRequest> TakeRequest();

        /// @brief 番号の的の 1 画素を読み戻す命令を記録し、番号から持ち主への表を覚える（EditorPickPass。TakeRequest の頼み 1 つに 1 回）。
        /// @param idTexture 番号の的の色（R32_UINT。1 サンプル）
        /// @param owners    番号 − 1 の位置に、その番号で描いた要求の持ち主を入れた表
        void RecordReadback(ID3D12GraphicsCommandList* commandList, ResourceStateTracker& tracker, TrackedResource& idTexture, const EditorPickRequest& request,
            std::vector<EditorPickOwner> owners);

        /// @brief 縁を付ける物の持ち主を置き換える（SceneDebugPanel が毎フレーム、選んだ物とその子孫を入れる。空なら縁を付けない）。
        void SetHighlightOwners(std::span<const EditorPickOwner> owners);

        /// @brief 縁を付ける物の持ち主（EditorSelectionOutlinePass が読む）。
        [[nodiscard]] std::span<const EditorPickOwner> GetHighlightOwners() const { return m_highlightOwners; }

        /// @brief 読み戻した番号を持ち主に直す（0 と、表の外の番号は、持ち主なし）。
        [[nodiscard]] static EditorPickOwner ResolvePickId(std::uint32_t pickId, std::span<const EditorPickOwner> owners);

    private:
        /// @brief 読み戻しを待つ頼み。
        struct InFlight {
            GpuReadbackTicket m_ticket;
            std::uint64_t m_requestId = 0;
            std::vector<EditorPickOwner> m_owners; ///< 番号 − 1 の位置の持ち主
        };

        /// @brief 読み戻しを待つ頼みを捨てる（札も手放す）。
        void DiscardInFlight();

        GpuReadback m_readback;
        std::optional<EditorPickRequest> m_request;     ///< まだ描いていない頼み
        std::optional<InFlight> m_inFlight;             ///< 読み戻しを待つ頼み
        std::vector<EditorPickOwner> m_highlightOwners; ///< 縁を付ける物の持ち主
        std::uint64_t m_nextRequestId = 1;
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
