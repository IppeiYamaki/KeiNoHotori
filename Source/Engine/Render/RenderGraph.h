#pragma once

#include <cstdint>
#include <functional>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

#include "Engine/Render/RenderGraphCompiler.h"

namespace Engine {
    struct RenderContext;
    struct TrackedResource;

    /// @brief 前のフレームの Render Graph の様子（Render Graph の窓に出す。RenderSystem が持ち、メインの視点のグラフが毎フレーム書く。Backlog 16）。
    struct RenderGraphSnapshot final {
        /// @brief 資源の 1 行。
        struct Resource final {
            std::string m_name;
            RenderGraphResourceKind m_kind = RenderGraphResourceKind::Transient;
            RenderGraphLifetime m_lifetime;
        };
        /// @brief パスの 1 行（m_accesses は資源ごとの使い方。使わない資源は -1、使えば RenderGraphAccess の値）。
        struct Pass final {
            std::string m_name;
            std::vector<int> m_accesses;
        };
        bool m_isEnabled = false;            ///< グラフの道で描いたか（設定が偽か、誤りで今の道に戻したフレームは false）
        bool m_isWritten = false;            ///< 一度でも書いたか（まだ描いていなければ false）
        RenderGraphError m_error = RenderGraphError::None; ///< 最後に見つけた誤り（誤りのフレームは今の道で描く）
        std::string m_errorText;             ///< 誤りの説明（英語。誤りなしは空）
        std::uint32_t m_barrierCount = 0;    ///< グラフが出した遷移のバリアの数（状態が変わった資源の数。前のフレーム）
        std::uint32_t m_dependencyCount = 0; ///< パスの間の依存の数
        std::vector<Resource> m_resources;
        std::vector<Pass> m_passes;
    };

    /// @brief 小さな Render Graph（Backlog 16 の 1 段目）。パスが読む・書く資源を宣言し、組み立てで寿命と依存を出して誤りを見つけ、
    ///        パスの前に宣言から決めた遷移のバリアを出してから、パスの記録の関数を呼ぶ。
    /// @note  毎フレーム（視点の Draw のたびに）Reset から組み立て直す。並べ替えはせず、宣言の順に実行する。資源の状態は持ち主の TrackedResource が持ち、
    ///        グラフは今の ResourceStateTracker に遷移を入れるだけ（状態の表を別に持たない）。資源の持ち主は呼ぶ側のまま（作る・手放す・メモリーの共有は次の段）。
    ///        出力（裏のバッファか Debug の最後の的）は TrackedResource を渡さない外の資源にし、遷移は記録の関数の BindBackBuffer に任せる。
    ///        パスの区切り（GPU の時間の名前）は、続くパスで同じ名前なら 1 つにまとめる（今の道と同じ名前で測るため）。
    class RenderGraph final {
    public:
        using Handle = std::uint32_t;
        using RecordFunction = std::function<void(RenderContext&)>;

        /// @brief 宣言を全部消す（配列の容量は使い回す）。
        void Reset();

        /// @brief 外の資源を足す（フレームの頭から中身がある）。resource が nullptr なら、遷移を出さない（出力）。名前は借用（リテラル）。
        [[nodiscard]] Handle ImportResource(std::string_view name, TrackedResource* resource);

        /// @brief 一時の資源を足す（フレームの頭では中身が無い物として扱う。持ち主は呼ぶ側）。名前は借用（リテラル）。
        [[nodiscard]] Handle AddTransient(std::string_view name, TrackedResource& resource);

        /// @brief パスを足す（実行の順）。name は借用（リテラル）。marker は GPU の区切りの名前（借用のリテラル。nullptr なら区切らない）。
        void AddPass(std::string_view name, const wchar_t* marker, std::initializer_list<RenderGraphAccessDesc> accesses, RecordFunction record);

        /// @brief 名前が name の資源の寿命を、最後のパスまで延ばす（途中の的の表示で見ている的。無い名前は何もしない）。
        void ExtendLifetime(std::string_view name);

        /// @brief 組み立てて、誤りが無ければ実行する。誤りがあれば何も記録せずに false を返す（呼ぶ側が今の道で描く）。
        [[nodiscard]] bool Execute(RenderContext& context);

        /// @brief 前の Execute の組み立ての結果。
        [[nodiscard]] const RenderGraphCompileResult& GetCompileResult() const { return m_result; }

        /// @brief 前の Execute で出したバリアの数。
        [[nodiscard]] std::uint32_t GetBarrierCount() const { return m_barrierCount; }

        /// @brief 前の Execute の様子を snapshot に写す（窓のため。配列の容量は使い回す）。
        void WriteSnapshot(RenderGraphSnapshot& snapshot) const;

    private:
        struct PassRecord final {
            const wchar_t* m_marker = nullptr;
            RecordFunction m_record;
        };

        std::vector<RenderGraphResourceDesc> m_resources;
        std::vector<TrackedResource*> m_trackedResources; ///< 資源ごと（借用。nullptr は遷移を出さない）
        std::vector<RenderGraphPassDesc> m_passes;
        std::vector<RenderGraphAccessDesc> m_accesses;
        std::vector<PassRecord> m_records;
        std::vector<std::uint32_t> m_extended;
        RenderGraphCompileResult m_result;
        std::uint32_t m_barrierCount = 0;
    };
} // namespace Engine
