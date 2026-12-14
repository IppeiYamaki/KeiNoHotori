#pragma once

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace Engine {
    /// @brief Render Graph のパスが資源をどう使うか（Backlog 16）。
    enum class RenderGraphAccess : std::uint8_t {
        Read,       ///< シェーダーで読む（SRV。PIXEL_SHADER_RESOURCE）
        Write,      ///< 描く先にする（前の中身を使わない。RENDER_TARGET）
        Accumulate, ///< 描く先に加算で足す（前の中身を読む。RENDER_TARGET。書く前に誰かが書いていなければならない）
    };

    /// @brief Render Graph の資源の種類。
    enum class RenderGraphResourceKind : std::uint8_t {
        External,  ///< グラフの外で作られ、フレームの頭から中身がある（場面の色、出力など）
        Transient, ///< グラフの中で使う一時の的（フレームの頭では中身が無い物として扱う。Bloom の段、FXAA の中間の的）
    };

    /// @brief 組み立て（CompileRenderGraph）で見つけた誤り。
    enum class RenderGraphError : std::uint8_t {
        None,              ///< 誤りなし
        InvalidResource,   ///< 資源の番号が範囲の外
        UninitializedRead, ///< そのフレームでまだ誰も書いていない一時の資源を読む（Read か Accumulate）
        SelfDependency,    ///< 1 つのパスが同じ資源を読みながら書く（SRV と描く先に同時に置けない。自分への循環）
    };

    /// @brief 資源の宣言（名前は借用。グラフを組み立てる間だけ生きていればよい。途中の的の一覧の名前と同じにする）。
    struct RenderGraphResourceDesc final {
        std::string_view m_name;
        RenderGraphResourceKind m_kind = RenderGraphResourceKind::Transient;
    };

    /// @brief パスの 1 つの使い方の宣言。
    struct RenderGraphAccessDesc final {
        std::uint32_t m_resource = 0;
        RenderGraphAccess m_access = RenderGraphAccess::Read;
    };

    /// @brief パスの宣言（名前は借用。使い方は m_firstAccess から m_accessCount 個。並べた順に実行する）。
    struct RenderGraphPassDesc final {
        std::string_view m_name;
        std::uint32_t m_firstAccess = 0;
        std::uint32_t m_accessCount = 0;
    };

    /// @brief 資源の寿命（最初に使うパスと最後に使うパスの番号。使わなければ -1）。
    struct RenderGraphLifetime final {
        int m_firstPass = -1;
        int m_lastPass = -1;
        bool m_isExtended = false; ///< 途中の的の表示で見ているので、最後のパスまで延ばした
    };

    /// @brief パスの間の依存（m_consumer が、m_producer の書いた m_resource を読む）。
    struct RenderGraphDependency final {
        std::uint32_t m_producer = 0;
        std::uint32_t m_consumer = 0;
        std::uint32_t m_resource = 0;
    };

    /// @brief 組み立ての結果。
    struct RenderGraphCompileResult final {
        RenderGraphError m_error = RenderGraphError::None;
        int m_errorPass = -1;     ///< 誤りのあったパス（誤りなしは -1）
        int m_errorResource = -1; ///< 誤りのあった資源（誤りなしは -1）
        std::vector<RenderGraphLifetime> m_lifetimes;       ///< 資源ごと（宣言の番号）
        std::vector<RenderGraphDependency> m_dependencies;  ///< 見つけた順（読むパスの順）

        [[nodiscard]] bool IsValid() const { return m_error == RenderGraphError::None; }
    };

    /// @brief パスを宣言の順のまま並べ（並べ替えはしない）、資源の寿命とパスの間の依存を出し、誤りを見つける（D3D12 に触れない。Tests12 が試す）。
    /// @param resources 資源の宣言
    /// @param passes    パスの宣言（実行の順）
    /// @param accesses  全部のパスの使い方（パスの m_firstAccess と m_accessCount で引く）
    /// @param extendedResources 寿命を最後のパスまで延ばす資源（途中の的の表示で見ている物。使わない資源は延ばさない）
    /// @param result    結果（中の配列の容量は使い回す）
    /// @note  読む資源の作り手は、それより前で最後に書いた（Write か Accumulate）パス。実行の順は宣言の順なので、依存はいつも前から後ろへ向き、
    ///        2 つ以上のパスの循環は起きない（後のパスが書く物を前のパスが読むと、未初期化の読みになる）。見つけるのは 1 つのパスの中の循環だけ。
    ///        誤りを見つけたら、そこで止める（寿命と依存は途中まで）。
    void CompileRenderGraph(std::span<const RenderGraphResourceDesc> resources, std::span<const RenderGraphPassDesc> passes,
        std::span<const RenderGraphAccessDesc> accesses, std::span<const std::uint32_t> extendedResources, RenderGraphCompileResult& result);

    /// @brief ログに出す誤りの名前（英語）。
    [[nodiscard]] constexpr const char* GetRenderGraphErrorName(RenderGraphError error) {
        switch (error) {
        case RenderGraphError::None:
            return "none";
        case RenderGraphError::InvalidResource:
            return "invalid resource";
        case RenderGraphError::UninitializedRead:
            return "uninitialized read";
        case RenderGraphError::SelfDependency:
            return "read and written in one pass";
        }
        return "?";
    }
} // namespace Engine
