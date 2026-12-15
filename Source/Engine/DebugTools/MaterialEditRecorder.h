#pragma once

#if ENGINE_DEBUG_TOOLS

#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace Engine {
    class AssetManager;
    class EditorCommandHistory;
    class Material;

    /// @brief インスペクターで直した Material の資産の値を、元に戻す命令にする（Material の資産をインスペクターで直す M3。計画の問 4 の A）。
    /// @note  使い方: 直していない間は毎フレーム Reset し、Material の欄の表を出す前に Track で今の値を覚える。直し終えたら Commit で、値が変わった物ごとに
    ///        「Material の値を変える（<名前>）」を積む。命令は Material をパスで指す（持っていた物が手放されていれば、同じパスの生きている資産に入れる。
    ///        どちらも無ければ Warn を出して何もしない）。元に戻しても、選んでいる物は替えない。Scene の中の Material（資産でない物）は覚えない。
    class MaterialEditRecorder final {
    public:
        /// @brief material が資産なら、パスと今の値を覚える（同じ区切りの間は、初めの 1 回だけ。2 回目からは何もしない）。
        void Track(AssetManager& assets, const std::shared_ptr<Material>& material);

        /// @brief 覚えた物を捨てる。
        void Reset() { m_entries.clear(); }

        /// @brief 覚えた物のうち、今の値が違う物ごとに命令を積み、覚えを捨てる。
        /// @param label        命令の名前の頭（後ろに「（<名前>）」が付く。既定は「Material の値を変える」）
        /// @param labelEnglish 英語の名前の頭（後ろに「 <名前>」が付く）
        /// @return 積んだ命令の数
        std::size_t Commit(EditorCommandHistory& history, std::string_view label = "Material の値を変える", std::string_view labelEnglish = "Change material");

        /// @brief 覚えている Material の数（試し用）。
        [[nodiscard]] std::size_t GetTrackedCount() const { return m_entries.size(); }

        /// @brief Material の値（欄の JSON の文字）を作る（資産の参照は Assets からのパス）。
        [[nodiscard]] static std::string MakeValueText(AssetManager& assets, const Material& material);

        /// @brief 値の文字を、path の Material に入れる（fallback が生きていればそれに、無ければ同じパスの生きている資産に）。
        /// @return 入れたら true（入れる先が無いか、文字が読めなければ Warn を出して false）
        static bool ApplyValueText(AssetManager& assets, const std::filesystem::path& path, const std::weak_ptr<Material>& fallback, const std::string& text);

    private:
        struct Entry final {
            std::filesystem::path m_path;      ///< Assets からの相対パス
            std::weak_ptr<Material> m_material; ///< 覚えた物（持たない）
            std::string m_before;              ///< 覚えた時の値
            AssetManager* m_assets = nullptr;   ///< 借用（命令の中でも使う。アプリと同じだけ生きる）
        };
        std::vector<Entry> m_entries;
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
