#include "Engine/DebugTools/GpuMemoryDebugPanel.h"

#if ENGINE_DEBUG_TOOLS
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>

#include "ThirdParty/imgui/imgui.h"

#include "Engine/DebugTools/DebugImGuiSystem.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Utility/DebugLanguage.h"

namespace Engine {
    namespace {
        /// @brief 窓の ID（### の後ろ。FW12-DBG-002）。既定の配置の登録にも使う。
        constexpr const char* kWindowId = "VRAM";
        /// @brief 値を読み直す間（秒）。
        constexpr double kRefreshIntervalSeconds = 0.5;
        /// @brief 棒を黄にする予算の割合。
        constexpr float kWarningRatio = 0.9f;
        /// @brief 棒の色（黄と赤。ふつうは ImGui の既定の色）。
        constexpr ImVec4 kWarningColor(0.90f, 0.75f, 0.10f, 1.0f);
        constexpr ImVec4 kOverColor(0.85f, 0.20f, 0.20f, 1.0f);

        /// @brief 種類の名前（GpuMemoryCategory の並び）。
        struct CategoryText final {
            const char* m_japanese;
            const char* m_english;
        };
        constexpr std::array<CategoryText, kGpuMemoryCategoryCount> kCategoryTexts = { {
            { "裏のバッファと深度", "Back buffers and depth" },
            { "描画先", "Render targets" },
            { "テクスチャ", "Textures" },
            { "環境マップ", "Environment maps" },
            { "バッファ（メッシュほか）", "Buffers (meshes etc.)" },
            { "加速構造", "Acceleration structures" },
            { "計算のテクスチャ", "Compute textures" },
            { "アップロード", "Upload" },
            { "読み戻しとクエリ", "Readback and queries" },
            { "ほか", "Other" },
        } };

        /// @brief 使用 / 予算 の棒を 1 本出す（予算が 0 なら棒は空）。
        void ShowBudgetBar(const char* label, const VideoMemorySegmentInfo& segment) {
            const float ratio = segment.m_budget > 0 ? static_cast<float>(static_cast<double>(segment.m_currentUsage) / static_cast<double>(segment.m_budget)) : 0.0f;
            const bool hasColor = ratio > kWarningRatio;
            if (hasColor) {
                ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ratio > 1.0f ? kOverColor : kWarningColor);
            }
            const std::string overlay = std::format("{} / {} ({:.0f}%)", FormatGpuMemoryMegabytes(segment.m_currentUsage), FormatGpuMemoryMegabytes(segment.m_budget), ratio * 100.0f);
            ImGui::TextUnformatted(label);
            ImGui::ProgressBar(ratio > 1.0f ? 1.0f : ratio, ImVec2(-1.0f, 0.0f), overlay.c_str());
            if (hasColor) {
                ImGui::PopStyleColor();
            }
        }
    } // namespace

    GpuMemoryDebugPanel::GpuMemoryDebugPanel(DebugImGuiSystem& imGuiSystem, GraphicsDevice& device) : m_imGuiSystem(&imGuiSystem), m_device(&device) {
        imGuiSystem.RegisterDefaultDock(kWindowId, DebugDockArea::Bottom);
    }

    void GpuMemoryDebugPanel::Refresh() {
        m_snapshot = GetGpuMemoryCounters()->TakeSnapshot();
        m_deferred = m_device->GetDeferredReleaseStats();
        m_videoMemory = m_device->QueryVideoMemory();
        m_lastRefreshTime = std::chrono::steady_clock::now();
    }

    void GpuMemoryDebugPanel::Show() {
        if (!m_isEnabled) {
            m_lastRefreshTime.reset(); // 次に開いた時にすぐ読む
            return;
        }
        const auto now = std::chrono::steady_clock::now();
        if (!m_lastRefreshTime || std::chrono::duration<double>(now - *m_lastRefreshTime).count() >= kRefreshIntervalSeconds) {
            Refresh();
        }
        const DebugLanguage language = m_imGuiSystem->GetLanguage();
        bool isOpen = true;
        if (ImGui::Begin("VRAM###VRAM", &isOpen)) {
            const GpuMemoryAmount& localTotal = m_snapshot.m_totals[static_cast<std::size_t>(GpuMemoryPool::Local)];
            const GpuMemoryAmount& nonLocalTotal = m_snapshot.m_totals[static_cast<std::size_t>(GpuMemoryPool::NonLocal)];

            // 上: OS の値
            ImGui::SeparatorText(SelectDebugText(language, "OS の値（DXGI）", "OS values (DXGI)"));
            if (m_videoMemory.m_isAvailable) {
                ShowBudgetBar(SelectDebugText(language, "ローカル（GPU のメモリー）: 使用 / 予算", "Local (GPU memory): usage / budget"), m_videoMemory.m_local);
                ShowBudgetBar(SelectDebugText(language, "非ローカル（共有のメモリー）: 使用 / 予算", "Non-local (shared memory): usage / budget"), m_videoMemory.m_nonLocal);
            } else {
                ImGui::TextUnformatted(SelectDebugText(language, "取れない（見積もりだけを出す）", "Not available (only the engine estimate is shown)"));
            }

            // GPU Upload Heap（Backlog 15。物の表の置き場所）
            {
                const char* state = "?";
                switch (m_device->GetGpuUploadHeapState()) {
                case GpuUploadHeapState::Off:
                    state = m_device->IsGpuUploadHeapSupported() ? SelectDebugText(language, "対応しているが切ってある", "supported, turned off")
                                                                 : SelectDebugText(language, "切ってある（非対応）", "off (not supported)");
                    break;
                case GpuUploadHeapState::Unsupported:
                    state = SelectDebugText(language, "非対応（今のリングを使う）", "not supported (uses the upload ring)");
                    break;
                case GpuUploadHeapState::Failed:
                    state = SelectDebugText(language, "作れなかった（今のリングを使う）", "failed (uses the upload ring)");
                    break;
                case GpuUploadHeapState::Active:
                    state = SelectDebugText(language, "使用中", "in use");
                    break;
                }
                ImGui::Text("%s: %s", SelectDebugText(language, "GPU Upload Heap（物の表）", "GPU upload heap (object table)"), state);
                if (const UploadRing* const ring = m_device->FindObjectTableRing()) {
                    ImGui::SameLine();
                    ImGui::Text("  %s / %s", FormatGpuMemoryMegabytes(ring->GetUsedBytes()).c_str(), FormatGpuMemoryMegabytes(ring->GetBytesPerFrame()).c_str());
                }
            }

            // 中: エンジンの見積もり
            ImGui::SeparatorText(SelectDebugText(language, "エンジンの見積もり", "Engine estimate"));
            ImGui::Text("%s: %s  /  %s: %s", SelectDebugText(language, "ローカル", "Local"), FormatGpuMemoryMegabytes(localTotal.m_bytes).c_str(),
                SelectDebugText(language, "非ローカル", "Non-local"), FormatGpuMemoryMegabytes(nonLocalTotal.m_bytes).c_str());
            constexpr ImGuiTableFlags kTableFlags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp;
            if (ImGui::BeginTable("##Categories", 4, kTableFlags)) {
                ImGui::TableSetupColumn(SelectDebugText(language, "種類", "Kind"));
                ImGui::TableSetupColumn(SelectDebugText(language, "大きさ", "Size"));
                ImGui::TableSetupColumn(SelectDebugText(language, "数", "Count"));
                ImGui::TableSetupColumn(SelectDebugText(language, "最大", "Peak"));
                ImGui::TableHeadersRow();
                for (std::size_t index = 0; index < kGpuMemoryCategoryCount; ++index) {
                    const GpuMemoryAmount amount = m_snapshot.GetCategoryTotal(static_cast<GpuMemoryCategory>(index));
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(SelectDebugText(language, kCategoryTexts[index].m_japanese, kCategoryTexts[index].m_english));
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(FormatGpuMemoryMegabytes(amount.m_bytes).c_str());
                    ImGui::TableNextColumn();
                    ImGui::Text("%llu", static_cast<unsigned long long>(amount.m_count));
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(FormatGpuMemoryMegabytes(amount.m_peakBytes).c_str());
                }
                ImGui::EndTable();
            }
            ImGui::Text("%s: %zu (%s)  %s: %zu (%s)", SelectDebugText(language, "遅延解放の待ち", "Pending deferred releases"), m_deferred.m_count,
                FormatGpuMemoryMegabytes(m_deferred.m_bytes).c_str(), SelectDebugText(language, "最大", "peak"), m_deferred.m_peakCount, FormatGpuMemoryMegabytes(m_deferred.m_peakBytes).c_str());
            if (ImGui::Button(SelectDebugText(language, "最大を消す", "Reset peaks"))) {
                m_device->ResetGpuMemoryPeaks();
                Refresh();
            }

            // 下: OS の使用と見積もりの差
            ImGui::SeparatorText(SelectDebugText(language, "OS の値と見積もりの差", "OS value vs. estimate"));
            const std::optional<std::uint64_t> osUsage = m_videoMemory.m_isAvailable ? std::optional<std::uint64_t>(m_videoMemory.m_local.m_currentUsage) : std::nullopt;
            switch (EvaluateGpuMemoryGap(osUsage, localTotal.m_bytes)) {
            case GpuMemoryGap::Consistent:
                ImGui::Text("%s: %s", SelectDebugText(language, "ローカルの使用 − 見積もり（ドライバー・ほかの分）", "Local usage - estimate (driver and others)"),
                    FormatGpuMemoryMegabytes(*osUsage - localTotal.m_bytes).c_str());
                break;
            case GpuMemoryGap::EstimateExceedsOs:
                ImGui::TextColored(kWarningColor, "%s (%s)", SelectDebugText(language, "見積もりが OS の値より大きい（数え方の誤りの疑い）", "The estimate is larger than the OS value (the counting may be wrong)"),
                    FormatGpuMemoryMegabytes(localTotal.m_bytes - *osUsage).c_str());
                break;
            case GpuMemoryGap::OsUnavailable:
                ImGui::TextUnformatted(SelectDebugText(language, "OS の値なし・見積もりだけ", "No OS value; the estimate only"));
                break;
            }
            ImGui::TextDisabled("%s", SelectDebugText(language, "見積もりは TrackGpuMemory で数えた資源だけ（数えていない物は差に入る）。自動の退避はしない。",
                "The estimate counts only resources passed to TrackGpuMemory (others fall into the difference). Nothing is evicted automatically."));
        }
        ImGui::End();
        if (!isOpen) {
            m_isEnabled = false;
        }
    }
} // namespace Engine
#endif
