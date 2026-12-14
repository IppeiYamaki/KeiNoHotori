#include "Engine/DebugTools/AssetDebugPanel.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string_view>

#include "Engine/DebugTools/AssetDebugText.h"
#include "Engine/DebugTools/DebugImGuiSystem.h"
#include "Engine/Graphics/Animation/MotionClip.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/Resources/AssetManager.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Graphics/Texture.h"
#include "Engine/Platform/Audio/AudioSystem.h"
#include "Engine/Platform/Audio/SoundClip.h"
#include "Engine/Utility/StringConvert.h"
#include "ThirdParty/imgui/imgui.h"

namespace Engine {
    namespace {
        constexpr float kThumbnailPixels = 32.0f;   ///< 行の縮小の長い辺（px）
        constexpr float kTooltipPixels = 256.0f;    ///< 載せたときの絵の長い辺（px）
        constexpr std::size_t kKindCount = 5;       ///< 資産の種類の数（AssetKind の数）
        constexpr const char* kWindowId = "Assets"; ///< 資産の窓の ID（題名の ### の後ろ。imgui.ini の名前と、既定の配置で窓を置くときの名前。8c-1）

        /// @brief 種類ごとの見出しと表の ID（言語で変えない。FW12-DBG-002）。
        constexpr std::array<const char*, kKindCount> kKindIds = { "Textures", "Meshes", "Motions", "Sounds", "Shaders" };

        /// @brief 種類の見出しの文字（日本語、英語）。
        [[nodiscard]] const char* GetKindLabel(std::size_t kindIndex, DebugLanguage language) {
            constexpr std::array<std::array<const char*, 2>, kKindCount> kLabels = { { { "テクスチャ", "Textures" }, { "Mesh", "Meshes" }, { "モーション", "Motions" }, { "音", "Sounds" }, { "シェーダー", "Shaders" } } };
            return SelectDebugText(language, kLabels[kindIndex][0], kLabels[kindIndex][1]);
        }

        /// @brief Texture を ImGui の絵の参照にする。DX12 のバックエンドは、ImTextureID を SRV の枡の GPU のハンドル（の ptr）として、自分のルートシグネチャの
        ///        表に置く。Texture の枡は GraphicsDevice のシェーダーから見えるヒープの中にあり、バックエンドはヒープを置き換えないので、縮小のために枡を増やさない。
        ///        ImGui は見た目の色で 8 ビットの出力に混ぜるので、見た目の値のまま読む SRV を渡す（色の絵の場面の SRV は線形の値を読み、暗く出る。9e1）。
        [[nodiscard]] ImTextureRef ToImTextureRef(const Texture& texture) { return ImTextureRef(static_cast<ImTextureID>(texture.GetDisplaySrvGpuPointer())); }

        /// @brief 縮小の絵の大きさ（FitTextureSize。縦横の比を保って、長い辺を longSide にした大きさ）を、ImGui の大きさにする。
        [[nodiscard]] ImVec2 FitImageSize(const Texture& texture, float longSide) {
            const Vector2 size = FitTextureSize(texture, longSide);
            return ImVec2(size.x, size.y);
        }
    } // namespace

    AssetDebugPanel::AssetDebugPanel(DebugImGuiSystem& imGuiSystem, AssetManager& assetManager, AudioSystem& audioSystem)
        : m_imGuiSystem(&imGuiSystem)
        , m_assetManager(&assetManager)
        , m_audioSystem(&audioSystem) {
        // 既定の配置（8c-1）では真ん中の下（ログの窓とタブで並ぶ。起動時は出さないので、出したときにそこへ入る）
        imGuiSystem.RegisterDefaultDock(kWindowId, DebugDockArea::Bottom);
    }

    AssetDebugPanel::~AssetDebugPanel() {
        StopPreview();
        ReleaseShownTextures();
    }

    void AssetDebugPanel::SetEnabled(bool isEnabled) {
        m_isEnabled = isEnabled;
        // 縮小のテクスチャは、このフレームの ImDrawList に枡の GPU のハンドルが積まれているかもしれないので、ここでは手放さない（Draw の後に ReleaseShownTextures）
        if (!isEnabled) {
            StopPreview();
        }
    }

    void AssetDebugPanel::Show() {
        // 鳴り終わった試しは、声と音を手放す（音の持ち主の数を戻す）。Debug の停止と一時停止の間（8c-2b。AudioSystem が音の全体を止めている）も、試しを止める
        // （止めている間は声が進まず鳴り終わらないので、残すと ▷ を押した時に遅れて鳴る）
        if (m_preview.HasVoice() && ((!m_preview.IsPlaying() && !m_preview.IsPaused()) || m_audioSystem->IsPaused())) {
            StopPreview();
        }
        if (!m_isEnabled) {
            return;
        }
        const DebugLanguage language = m_imGuiSystem->GetLanguage();
        // 置き場所は既定の配置（真ん中の下。8c-1）。外して浮かせた位置は imgui.ini に残る
        bool isOpen = true;
        if (ImGui::Begin(SelectDebugText(language, "資産###Assets", "Assets"), &isOpen)) {
            // 持ち主の数は、窓が lock する前に写す（写しの weak_ptr は持ち主を増やさない）
            const std::vector<AssetCacheEntry> entries = m_assetManager->CollectCacheEntries();
            // 合計: 種類ごとの使われている数と全部の数、テクスチャと音の推定のメモリ（lock はこの行の中だけ）
            std::array<std::size_t, kKindCount> aliveCounts{};
            std::array<std::size_t, kKindCount> allCounts{};
            std::uint64_t textureBytes = 0;
            std::uint64_t soundBytes = 0;
            for (const AssetCacheEntry& entry : entries) {
                const std::size_t kindIndex = static_cast<std::size_t>(entry.m_kind);
                ++allCounts[kindIndex];
                aliveCounts[kindIndex] += entry.m_useCount > 0 ? 1 : 0;
                if (const std::shared_ptr<Texture> texture = entry.m_texture.lock()) {
                    textureBytes += EstimateTextureBytes(*texture);
                }
                if (const std::shared_ptr<const SoundClip> sound = entry.m_sound.lock()) {
                    soundBytes += sound->GetSamples().size();
                }
            }
            ImGui::BeginGroup();
            ImGui::Text("%s %zu/%zu  %s %zu/%zu  %s %zu/%zu  %s %zu/%zu  %s %zu/%zu", GetKindLabel(0, language), aliveCounts[0], allCounts[0], GetKindLabel(1, language), aliveCounts[1],
                allCounts[1], GetKindLabel(2, language), aliveCounts[2], allCounts[2], GetKindLabel(3, language), aliveCounts[3], allCounts[3], GetKindLabel(4, language), aliveCounts[4],
                allCounts[4]);
            ImGui::Text("%s: %s  %s: %s", SelectDebugText(language, "テクスチャの推定のメモリ", "Estimated texture memory"), FormatBytes(textureBytes).c_str(),
                SelectDebugText(language, "音のメモリ", "Sound memory"), FormatBytes(soundBytes).c_str());
            ImGui::EndGroup();
            ImGui::SetItemTooltip("%s", SelectDebugText(language, "使われている数 / キャッシュの数。テクスチャは幅 × 高さ × 4 にミップの 4/3 を掛けた見積もり", "In use / cached. Textures are estimated as width x height x 4, times 4/3 for mipmaps"));
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16.0f);
            ImGui::InputTextWithHint("##Filter", SelectDebugText(language, "パスで絞り込む", "Filter by path"), m_filter.data(), m_filter.size());
            ImGui::SameLine();
            ImGui::Checkbox(SelectDebugText(language, "解放済みも出す###Show released", "Show released"), &m_shouldShowReleased);
            // 裏読み（8e の ②）: 1 件ごとに働き手が仕事の前に待つ時間（手元の資産は小さいので、読み込みの画面と取り消しを見るため）と、結果を待つ仕事・届いた結果の数
            int preloadDelayMilliseconds = static_cast<int>(m_assetManager->GetPreloadDelayMilliseconds());
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.0f);
            if (ImGui::SliderInt(SelectDebugText(language, "読み込みを遅くする（1 件ごと、ms）###Preload delay (per asset, ms)", "Preload delay (per asset, ms)"), &preloadDelayMilliseconds, 0, 1000)) {
                m_assetManager->SetPreloadDelayMilliseconds(static_cast<std::uint32_t>(std::max(preloadDelayMilliseconds, 0)));
            }
            ImGui::SameLine();
            ImGui::Text("%s %zu / %zu", SelectDebugText(language, "裏読み（待つ / 届いた）", "Preload (pending / arrived)"), m_assetManager->GetPendingPreloadJobCount(),
                m_assetManager->GetArrivedPreloadResultCount());
            for (std::size_t kindIndex = 0; kindIndex < kKindCount; ++kindIndex) {
                ShowKindTable(entries, kindIndex, language);
            }
        }
        ImGui::End();
        // 窓の × で閉じたら、「デバッグ」の窓のチェックと同じく無効にする
        if (!isOpen) {
            SetEnabled(false);
        }
    }

    void AssetDebugPanel::ShowKindTable(const std::vector<AssetCacheEntry>& entries, std::size_t kindIndex, DebugLanguage language) {
        const AssetKind kind = static_cast<AssetKind>(kindIndex);
        // 見出しの文字に数を入れても、ID は ### の後ろの英語のまま（FW12-DBG-002）
        std::size_t count = 0;
        for (const AssetCacheEntry& entry : entries) {
            count += entry.m_kind == kind ? 1 : 0;
        }
        const std::string header = std::format("{} ({})###{}", GetKindLabel(kindIndex, language), count, kKindIds[kindIndex]);
        if (!ImGui::CollapsingHeader(header.c_str())) {
            return;
        }
        const bool isTexture = kind == AssetKind::Texture;
        const bool isSound = kind == AssetKind::Sound;
        // 停止と一時停止の間（8c-2b）は、音の全体を止めているので鳴らせない
        const bool canPlay = isSound && m_audioSystem->IsInitialized() && !m_audioSystem->IsPaused();
        const int columnCount = 4 + (isTexture ? 2 : 0) + (isSound ? 1 : 0);
        constexpr ImGuiTableFlags kTableFlags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingFixedFit;
        if (!ImGui::BeginTable(kKindIds[kindIndex], columnCount, kTableFlags)) {
            return;
        }
        if (isTexture) {
            ImGui::TableSetupColumn(SelectDebugText(language, "絵###Image", "Image"));
        }
        ImGui::TableSetupColumn(SelectDebugText(language, "パス###Path", "Path"), ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn(SelectDebugText(language, "持ち主###Owners", "Owners"));
        ImGui::TableSetupColumn(SelectDebugText(language, "読んだ回数###Loads", "Loads"));
        ImGui::TableSetupColumn(SelectDebugText(language, "中身###Contents", "Contents"));
        if (isTexture || isSound) {
            ImGui::TableSetupColumn("##Actions");
        }
        ImGui::TableHeadersRow();

        const std::string_view filter(m_filter.data());
        for (const AssetCacheEntry& entry : entries) {
            if (entry.m_kind != kind || (!m_shouldShowReleased && entry.m_useCount == 0)) {
                continue;
            }
            const std::string path = ToDisplayPath(entry.m_relativePath);
            if (!HasTextIgnoringCase(path, filter)) {
                continue;
            }
            ImGui::TableNextRow();
            // 同じパスを色とデータで読んだテクスチャは 2 行あるので、色の空間も ID に入れる（9e1）
            ImGui::PushID(path.c_str());
            ImGui::PushID(static_cast<int>(entry.m_textureColorSpace));
            const bool isReleased = entry.m_useCount == 0;
            // このフレームに出す行だけを lock する（縮小のテクスチャは、ShowTextureThumbnail が Draw の後まで持つ）
            const std::shared_ptr<Texture> texture = entry.m_texture.lock();
            if (isTexture) {
                ImGui::TableNextColumn();
                if (texture != nullptr && texture->IsCreated()) {
                    ShowTextureThumbnail(texture);
                }
            }
            ImGui::TableNextColumn();
            // 解放済みの行は灰色にする。右クリックのメニューを付けるため、パスは Selectable で出す
            if (isReleased) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            }
            ImGui::Selectable(path.c_str(), false);
            if (isReleased) {
                ImGui::PopStyleColor();
            }
            ShowPathMenu(entry, language);
            ImGui::TableNextColumn();
            ImGui::Text("%ld", entry.m_useCount);
            ImGui::TableNextColumn();
            ImGui::Text("%u", entry.m_loadCount);
            ImGui::TableNextColumn();
            std::string contents;
            if (texture != nullptr) {
                const char* separator = GetDebugListSeparator(language);
                const char* colorSpace = texture->GetColorSpace() == TextureColorSpace::Color ? SelectDebugText(language, "色", "color") : SelectDebugText(language, "データ", "data");
                contents = std::format("{} x {}{}{} {}{}{}{}{}", texture->GetWidth(), texture->GetHeight(), separator, SelectDebugText(language, "ミップ", "mips"), texture->GetMipLevels(),
                    separator, colorSpace, separator, FormatBytes(EstimateTextureBytes(*texture)));
            }
            else if (const std::shared_ptr<Mesh> mesh = entry.m_mesh.lock()) {
                contents = DescribeMesh(*mesh, language);
            }
            else if (const std::shared_ptr<const MotionClip> motion = entry.m_motion.lock()) {
                contents = DescribeMotion(*motion, language);
            }
            else if (const std::shared_ptr<const SoundClip> sound = entry.m_sound.lock()) {
                contents = DescribeSound(*sound, language);
            }
            else if (const std::shared_ptr<const Shader> shader = entry.m_shader.lock()) {
                contents = DescribeShader(*shader, language);
            }
            else {
                contents = SelectDebugText(language, "(解放済み)", "(released)");
            }
            ImGui::TextUnformatted(contents.c_str());
            if (isTexture) {
                ImGui::TableNextColumn();
                // 読み直しは、描画の後に Application が AssetManager::ReloadPendingTextures で行う（次のフレームから新しい絵）
                // glTF の埋め込みの画像（8f）は、読み直すファイルが無いので押せない（押せないわけを出す）
                ImGui::BeginDisabled(isReleased || entry.m_isEmbedded);
                if (ImGui::SmallButton(SelectDebugText(language, "読み直す###Reload", "Reload"))) {
                    m_assetManager->RequestTextureReload(entry.m_relativePath);
                }
                ImGui::EndDisabled();
                if (!entry.m_isEmbedded) {
                    ImGui::SetItemTooltip("%s: %s", SelectDebugText(language, "読むフォルダ", "Reads from"), PathToUtf8(m_assetManager->GetAssetReloadRoot()).c_str());
                }
                else if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
                    ImGui::SetTooltip("%s", SelectDebugText(language, "モデルのファイル（glTF か FBX）に埋め込んだ画像は読み直せない（ファイルが無い）", "Images embedded in a model file (glTF or FBX) cannot be reloaded (there is no file)"));
                }
            }
            if (isSound) {
                ImGui::TableNextColumn();
                const bool isPreviewing = m_preview.HasVoice() && m_previewPath == entry.m_relativePath;
                ImGui::BeginDisabled(!canPlay || (isReleased && !isPreviewing));
                if (isPreviewing) {
                    if (ImGui::SmallButton(SelectDebugText(language, "止める###Stop", "Stop"))) {
                        StopPreview();
                    }
                }
                else if (ImGui::SmallButton(SelectDebugText(language, "鳴らす###Play", "Play"))) {
                    // 前の試しを止めて、この音で声を作り直す（効果音のバス）
                    StopPreview();
                    if (m_preview.Initialize(*m_audioSystem, entry.m_sound.lock(), AudioBus::Effects)) {
                        m_preview.Play();
                        m_previewPath = entry.m_relativePath;
                    }
                }
                // 押せないわけ（停止と一時停止の間。8c-2b）
                if (m_audioSystem->IsPaused() && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
                    ImGui::SetTooltip("%s", SelectDebugText(language, "停止と一時停止の間は鳴らない（▷ で再生してから鳴らす）", "Not played while stopped or paused (press Play first)"));
                }
                ImGui::EndDisabled();
            }
            ImGui::PopID();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    void AssetDebugPanel::ShowPathMenu(const AssetCacheEntry& entry, DebugLanguage language) const {
        // str_id を渡さないので、ID は直前のパスの Selectable の ID になる（言語で変わらない）
        if (ImGui::BeginPopupContextItem()) {
            if (ImGui::MenuItem(SelectDebugText(language, "パスをコピー###Copy path", "Copy path"))) {
                // Game が LoadTexture などに書く形（/ 区切り）で入れる
                ImGui::SetClipboardText(ToDisplayPath(entry.m_relativePath).c_str());
            }
            ImGui::EndPopup();
        }
    }

    void AssetDebugPanel::ShowTextureThumbnail(const std::shared_ptr<Texture>& texture) {
        ImGui::Image(ToImTextureRef(*texture), FitImageSize(*texture, kThumbnailPixels));
        if (ImGui::BeginItemTooltip()) {
            ImGui::Image(ToImTextureRef(*texture), FitImageSize(*texture, kTooltipPixels));
            ImGui::Text("%u x %u", texture->GetWidth(), texture->GetHeight());
            ImGui::EndTooltip();
        }
        // ImGui は、このフレームの描画（ImGuiPass）で枡の GPU のハンドルを表に置くので、Draw の後の ReleaseShownTextures まで持つ
        // （手放した後に Texture が壊れても、資源と枡は遅延解放の列に入り、GPU が読み終わるまで残る）
        m_shownTextures.push_back(texture);
    }

    void AssetDebugPanel::StopPreview() {
        m_preview.Reset();
        m_previewPath.clear();
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
