#pragma once

#if ENGINE_DEBUG_TOOLS

#include <array>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <vector>

#include "Engine/Platform/Audio/AudioPlayback.h"
#include "Engine/Utility/DebugLanguage.h"

namespace Engine {
    class AssetManager;
    class AudioSystem;
    class DebugImGuiSystem;
    class Texture;
    struct AssetCacheEntry;

    /// @brief AssetManager のキャッシュを見る窓（資産の窓）。Application が持つ。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。値は保存しない（窓の位置と大きさと、表の列の幅だけが imgui.ini に残る）。
    ///        テクスチャ、Mesh、モーション、音、Game のシェーダー（8h）のキャッシュ（AssetManager::CollectCacheEntries）を、種類ごとの見出しと表で出す。
    ///        上に、裏読みの「読み込みを遅くする（1 件ごと、ms）」の欄（0〜1000。AssetManager::SetPreloadDelayMilliseconds）と、裏読みの結果を待つ仕事の数と
    ///        届いて GPU の段を待つ結果の数を出す（8e の ②）。
    ///        表の列は、相対パス、持ち主の数（weak_ptr::use_count。0 なら解放済み。lock の前に読むので、縮小のために窓が持つ分は数えない。
    ///        試しの音は、鳴っている間 1 つ増える）、ファイルから読んだ回数、中身の数。
    ///        lock するのは、そのフレームの中だけ（合計の行は推定のメモリのために全部を、表は出す行を、すぐ手放す形で lock する）。
    ///        縮小の絵だけは、ImGui が同じフレームの描画（ImGuiPass）で SRV の枡の GPU のハンドルを記録するので、描いたテクスチャを持ち、Application が
    ///        Draw の後に ReleaseShownTextures で手放す（GPU が読み終わるまでは、資源と枡の遅延解放が守る。次のフレームの Scene の切り替えより前に
    ///        手放すので、窓を開いても資産の寿命と読んだ回数は変わらない）。
    ///        テクスチャの「読み直す」は AssetManager::RequestTextureReload を呼ぶだけで、Application が描画の後に ReloadPendingTextures で読み直す
    ///        （glTF の埋め込みの画像（AssetCacheEntry::m_isEmbedded。8f）は、読み直すファイルが無いので押せない。8c-3）。
    ///        音の「鳴らす」は、窓が持つ 1 つの AudioPlayback で鳴らす（効果音のバス。鳴っている間は、その音の持ち主が 1 つ増えて見える）。Debug の停止と
    ///        一時停止の間（8c-2b）は、AudioSystem が音の全体を止めているので押せない（止まり始めたフレームに、鳴っている試しも止める。▷ で遅れて鳴らないように）。
    ///        毎フレーム、SceneDebugPanel::Show の後、IGame::OnDebugGui の前に、Application が Show を呼ぶ。起動時は出さない（SetEnabled で出す）。
    class AssetDebugPanel final {
    public:
        /// @brief 試しの音を止める（鳴らしていなければ何もしない）。Game の窓の最大表示に入るフレームに、Application が呼ぶ（窓を出さない間は、
        ///        止める印も、停止と一時停止の間に止める処理（Show の中）も動かないので、止めておかないと ▷ で続きから鳴る）。
        void StopPreviewSound() { StopPreview(); }

        /// @param imGuiSystem  言語を読み、窓の既定の場所（真ん中の下。8c-1）を登録する（借用。自分より長く生きる）
        /// @param assetManager キャッシュを読み、テクスチャの読み直しを頼む（借用。自分より長く生きる）
        /// @param audioSystem  音を試しに鳴らす（借用。自分より長く生きる。初期化に失敗した物でもよい。そのときは鳴らすボタンを押せない形で出す）
        AssetDebugPanel(DebugImGuiSystem& imGuiSystem, AssetManager& assetManager, AudioSystem& audioSystem);
        ~AssetDebugPanel();
        AssetDebugPanel(const AssetDebugPanel&) = delete;
        AssetDebugPanel& operator=(const AssetDebugPanel&) = delete;

        /// @brief 窓を出す（毎フレーム 1 回。DebugImGuiSystem::NewFrame で始めた ImGui のフレームの中で呼ぶ）。
        /// @note  無効の間は、鳴り終わった試しの音を手放すだけ。
        void Show();

        /// @brief このフレームに縮小を描いたテクスチャを手放す（Application が、RenderSystem::Draw の後に毎フレーム呼ぶ。ImGuiPass が枡の GPU のハンドルを
        ///        記録し終えた後。GPU が読み終わるまでは、資源と枡の遅延解放が守る）。
        void ReleaseShownTextures() { m_shownTextures.clear(); }

        /// @brief 窓を出すかを切り替える（起動時は false。無効にすると試しの音を止める。縮小のテクスチャは、そのフレームの Draw の後に
        ///        ReleaseShownTextures で手放す。保存しない）。
        /// @param isEnabled 出すなら true
        void SetEnabled(bool isEnabled);

        /// @brief 窓を出すか。
        /// @return 出すなら true
        [[nodiscard]] bool IsEnabled() const { return m_isEnabled; }

    private:
        /// @brief 種類ごとの見出しと表（テクスチャ、Mesh、モーション、音）。
        /// @param entries  CollectCacheEntries の結果
        /// @param kindIndex 種類（AssetKind の値）
        /// @param language 文字の言語
        void ShowKindTable(const std::vector<AssetCacheEntry>& entries, std::size_t kindIndex, DebugLanguage language);

        /// @brief 行の右クリックのメニュー（「パスをコピー」）。パスの Selectable の直後に呼ぶ。
        /// @param entry    その行の項目
        /// @param language 文字の言語
        void ShowPathMenu(const AssetCacheEntry& entry, DebugLanguage language) const;

        /// @brief テクスチャの縮小（32 px。縦横の比は保つ）と、載せたときの 256 px のツールチップを出し、描いたテクスチャを Draw の後まで持つ。
        /// @param texture 描くテクスチャ（lock した物。中身があること（IsCreated））
        void ShowTextureThumbnail(const std::shared_ptr<Texture>& texture);

        /// @brief 試しの音を止め、声と音を手放す。
        void StopPreview();

        const DebugImGuiSystem* m_imGuiSystem = nullptr;       ///< 借用
        AssetManager* m_assetManager = nullptr;                ///< 借用
        AudioSystem* m_audioSystem = nullptr;                  ///< 借用
        std::vector<std::shared_ptr<Texture>> m_shownTextures; ///< このフレームに縮小を描いたテクスチャ（ReleaseShownTextures まで持つ。ImGuiPass が記録する前に壊さない）
        AudioPlayback m_preview;                               ///< 試しの音の声（1 つ。鳴らすと前の試しは止まる）
        std::filesystem::path m_previewPath;                   ///< 試しの音の相対パス（どの行が鳴っているかを出す）
        std::array<char, 128> m_filter{};                      ///< パスの絞り込み（英字の大文字と小文字は区別しない。空なら全部）
        bool m_isEnabled = false;                              ///< 窓を出すか（起動時は false）
        bool m_shouldShowReleased = false;                     ///< 解放済み（持ち主 0）の項目も出すか
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
