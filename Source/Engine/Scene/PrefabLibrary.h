#pragma once

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "Engine/Utility/Json.h"

namespace Engine {
    class AssetManager;
    class Material;

    /// @brief プレハブのファイルの形式の名前と版（包みの "format" と "version"。エンジン化の E2 ⑥）。
    inline constexpr std::string_view kPrefabFileFormat = "fw12_prefab";
    inline constexpr int kPrefabFileVersion = 1;

    /// @brief 読んだプレハブ 1 つ（ファイルの JSON と、プレハブの中の Material）。
    struct PrefabAsset final {
        std::string m_path;                               ///< Assets からの相対パス（/ 区切りの UTF-8。PrefabInstance に書く形）
        JsonValue m_json;                                 ///< ファイルの包み（形は確かめ済み: "data" に "objects" の配列があり、親の無い物がちょうど 1 つ）
        std::vector<std::shared_ptr<Material>> m_materials; ///< プレハブの "materials"（"#m<i + 1>" が i 番。同じプレハブを置いた物どうしで共有する。問 ⑥-3 の A）
    };

    /// @brief 読んだプレハブを覚える（Instantiate のたびにファイルを読まない。エンジン化の E2 ⑥。細部 1）。
    /// @note  Application が持ち、EngineServices::GetPrefabs で貸す（AssetManager は Graphics の層で、欄の表を使う読み込みを持てないため）。主のスレッドだけ。
    ///        ファイルは Game の資産のフォルダ（実行ファイルの隣の Assets）から読む。プレハブを保存したら Reload で読み直す（Material も作り直すので、置いてある物は
    ///        前の Material のまま。開き直すと新しい物になる）。
    class PrefabLibrary final {
    public:
        explicit PrefabLibrary(AssetManager& assets);
        ~PrefabLibrary();

        PrefabLibrary(const PrefabLibrary&) = delete;
        PrefabLibrary& operator=(const PrefabLibrary&) = delete;

        /// @brief プレハブを読む（覚えていればそれを返す）。
        /// @param path Assets からの相対パス
        /// @return 読めない・形が違うときは Error を出して nullptr
        [[nodiscard]] std::shared_ptr<const PrefabAsset> Load(const std::filesystem::path& path);

        /// @brief JSON から読む（ファイルを読まない。保存した直後とテスト用。覚えている物は置き換える）。
        /// @return 形が違うときは Error を出して nullptr
        std::shared_ptr<const PrefabAsset> LoadFromJson(const std::filesystem::path& path, JsonValue json);

        /// @brief 覚えている物を捨てて、次の Load で読み直す。
        void Forget(const std::filesystem::path& path);

        /// @brief 覚えている物を全部捨てる（Application の Finalize。Material を手放す）。
        void Clear() { m_prefabs.clear(); }

    private:
        AssetManager* m_assets = nullptr;
        std::map<std::string, std::shared_ptr<const PrefabAsset>> m_prefabs; ///< 鍵は / 区切りの小文字のパス
    };
} // namespace Engine
