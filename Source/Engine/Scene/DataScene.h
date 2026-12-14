#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>
#include <memory>
#include <optional>

#include "Engine/Scene/GameObjectHandle.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Utility/Json.h"

namespace Engine {
    class AssetManager;
    class GameObject;
    class SceneManager;

    /// @brief DataScene が持つファイルの種類（エンジン化の E2 ⑥）。
    enum class DataSceneKind : std::uint8_t {
        Scene,  ///< Scene のファイル（fw12_scene）
        Prefab, ///< プレハブのファイル（fw12_prefab）。プレハブの編集の場面（見るためのカメラと平行光源を足し、保存のときはプレハブの木だけを書く）
    };

    /// @brief Scene のファイル（Assets/Scenes/<名前>.scene.json。fw12_scene）から物を作る Scene（エンジン化の E2 ④）。
    /// @note  読んだ JSON を持ち、OnLoad で ReadSceneJson に渡す（ファイルは OnLoad では読まない。読むのは RequestSceneFile か、作る側）。
    ///        JSON が無い（読めなかった）ときは、空の Scene（カメラも無い）になる。
    ///        Debug の ▷ □ では、▷ のフレームの今の物を書いた JSON を持つ写しを作る（停止の間に直した値は □ の後も残り、再生の間に直した値は □ で消える）。
    class DataScene : public Scene {
    public:
        /// @param path 読んだファイルの、Assets からの相対パス（ログと、写しに付ける名前。新しい Scene は空）
        /// @param json 読んだ JSON（読めなかったときは std::nullopt。空の Scene になる）
        /// @param kind 持つファイルの種類（プレハブの編集の場面は Prefab）
        DataScene(std::filesystem::path path, std::optional<JsonValue> json, DataSceneKind kind = DataSceneKind::Scene);

        /// @brief 持つファイルの種類。
        [[nodiscard]] DataSceneKind GetKind() const { return m_kind; }

        /// @brief プレハブの編集の場面の、プレハブの根（足したカメラと光を除いた、親の無い物がちょうど 1 つならそれ。ほかは nullptr）。
        [[nodiscard]] GameObject* FindPrefabRoot();
        [[nodiscard]] const GameObject* FindPrefabRoot() const;

        /// @brief 読んだファイルの、Assets からの相対パス。
        [[nodiscard]] const std::filesystem::path& GetPath() const { return m_path; }

        /// @brief 読み書きするファイルのパスを替える（新しい Scene に名前を付けて保存したとき。空ならまだ名前が無い。エンジン化の E2 ⑤）。
        void SetPath(std::filesystem::path path) { m_path = std::move(path); }

#if ENGINE_DEBUG_TOOLS
        /// @brief 今の物を JSON に書き、その JSON を持つ新しい DataScene を返す（ファイルは読み直さない）。
        [[nodiscard]] std::unique_ptr<Scene> CreateFreshCopy() const override;
#endif

    protected:
        /// @brief 持っている JSON から物を作る（Scene のファイルの読み込み。読めない物は Warn、包みの違いは Error で空の Scene）。
        void OnLoad() override;

    private:
        std::filesystem::path m_path;
        std::optional<JsonValue> m_json;
        DataSceneKind m_kind = DataSceneKind::Scene;
        std::vector<GameObjectHandle> m_helperObjects; ///< プレハブの編集の場面で、見るために足したカメラと光（保存しない）
    };

    /// @brief Scene のファイルを、Game の資産のフォルダ（AssetManager::GetProjectAssetRoot）から読む。
    /// @param path Assets からの相対パス（Load* と同じ決まり）
    /// @return 読んだ JSON。パスの誤り、読めない、JSON でないときは Error を出して std::nullopt（包みの形は ReadSceneJson が見る）
    [[nodiscard]] std::optional<JsonValue> ReadSceneFile(const AssetManager& assets, const std::filesystem::path& path);

    /// @brief Scene のファイルを読んで、今の Scene の中に物を作る（C++ の Scene の OnLoad から呼び、ファイルの物にコードで足す。同期で読む）。
    /// @return 物を作ったら true（読めないファイルと包みの違いは Error で false）
    bool LoadSceneFile(Scene& scene, const std::filesystem::path& path);

    /// @brief Scene のファイルを読んで DataScene を作り、ファイルの資産の裏読みを始めて、読み終えたフレームの先頭での切り替えを予約する。
    /// @param path Assets からの相対パス
    /// @return 予約したら true（ファイルが読めなければ Error を出して予約しない）
    /// @note  SceneManager は AssetManager を持たないので、両方を受ける。Game の Scene からは GetServices().GetAssetManager() を渡す。
    bool RequestSceneFile(SceneManager& sceneManager, AssetManager& assets, const std::filesystem::path& path);
} // namespace Engine
