#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "Engine/Scene/ObjectId.h"
#include "Engine/Scene/Reflection/FieldReferences.h"

namespace Engine {
    class AssetManager;
    class GameObject;
    class Material;
    class Scene;

    /// @brief Scene の物と AssetManager の資産を、欄の参照の JSON と行き来させる口（エンジン化の E2 ②）。
    /// @note  Scene のファイルの書き読み（SceneFile）と、インスペクターとコードとしてコピー（SceneDebugPanel）が、その間だけ作って欄の読み書きに渡す。
    ///        物は、書くときは Handle → 物 → ID、読むときは ID → 物 → Handle（ファイルを読む間は、ファイルの中の ID の表で引く。Scene にもう同じ ID の物があり、
    ///        新しい ID になった物も、ファイルの中の参照はつながる）。資産は AssetManager の逆引きと読み込み（FindAssetReference / LoadAssetReference）。
    ///        Material の資産（.material.json）に無い Material（LoadModel とコードで作った物）は、Scene の中の Material の表に入れて "#m<番号>" と書く
    ///        （番号は 1 から、書いた順。同じ Material は同じ番号。エンジン化の E2 ③）。表は Material を持つので、この口が生きている間は手放されない。
    class SceneFieldReferences final : public IFieldReferenceResolver {
    public:
        /// @param scene  物の Handle と ID を引く Scene（この口より長く生きる）
        /// @param assets 資産を引く AssetManager（nullptr なら、資産の欄は書くと null、読むと失敗）
        SceneFieldReferences(const Scene& scene, AssetManager* assets);

        /// @brief ファイルを読む間の、ファイルの中の ID の表（読み終えたら nullptr を渡す。表はこの口より長く生きる）。
        void SetFileObjects(const std::unordered_map<ObjectId, GameObject*>* objectsByFileId) { m_objectsByFileId = objectsByFileId; }

        /// @brief ファイルの表に無い ID を、Scene の物から探すか（物の木の読み。木の外の物を指す欄。エンジン化の E3）。
        void SetFallsBackToScene(bool fallsBackToScene) { m_fallsBackToScene = fallsBackToScene; }

        /// @brief Scene の中の Material の表（書いた順。i 番は "#m<i + 1>"。Scene のファイルの "materials" に書く）。
        [[nodiscard]] const std::vector<std::shared_ptr<Material>>& GetSceneMaterials() const { return m_sceneMaterials; }

        /// @brief ファイルの "materials" から読んだ Material を、表の番号の順に置く（"#m<i + 1>" が i 番を指す。nullptr の番号は、指す欄を Warn で無しにする）。
        void SetSceneMaterials(std::vector<std::shared_ptr<Material>> materials);

        /// @brief Scene の中の Material の参照の文字（"#m<番号>"）。
        [[nodiscard]] static std::string FormatSceneMaterialReference(std::size_t index);

        /// @brief 今から書く物と型の文（書けなかった資産の文の頭。"<物> / <型>"）。
        void SetCurrentOwner(std::string owner) { m_currentOwner = std::move(owner); }

        /// @brief 今の物・型・欄の資産を、書けなかった物として覚える。
        void NoteUnwrittenAsset();

        /// @brief 参照にできずに null と書いた資産の数（コードで作った物）。
        [[nodiscard]] std::size_t GetUnwrittenAssetCount() const { return m_unwrittenAssets.size(); }

        /// @brief 書けなかった資産の文（"<物> / <型> / <欄>"。英語）。
        [[nodiscard]] const std::vector<std::string>& GetUnwrittenAssets() const { return m_unwrittenAssets; }

        /// @brief 指す物が見つからずに無しにした物の参照の数。
        [[nodiscard]] std::size_t GetMissingObjectCount() const { return m_missingObjectCount; }

        [[nodiscard]] JsonValue WriteAssetReference(AssetKind kind, const std::shared_ptr<const void>& asset) override;
        [[nodiscard]] std::shared_ptr<const void> ReadAssetReference(AssetKind kind, const JsonValue& reference) override;
        [[nodiscard]] JsonValue WriteObjectReference(GameObjectHandle handle) override;
        [[nodiscard]] std::optional<GameObjectHandle> ReadObjectReference(const JsonValue& reference) override;
        void SetCurrentField(std::string_view fieldName) override { m_currentField = std::string(fieldName); }
        [[nodiscard]] std::string DescribeObjectReference(const JsonValue& reference) const override;

    private:
        const Scene* m_scene = nullptr;
        AssetManager* m_assets = nullptr;
        const std::unordered_map<ObjectId, GameObject*>* m_objectsByFileId = nullptr;
        bool m_fallsBackToScene = false; ///< ファイルの表に無い ID を Scene から探すか（SetFallsBackToScene）
        std::string m_currentOwner;
        std::string m_currentField;
        std::vector<std::string> m_unwrittenAssets;
        std::size_t m_missingObjectCount = 0;
        std::vector<std::shared_ptr<Material>> m_sceneMaterials; ///< Scene の中の Material の表（i 番が "#m<i + 1>"）
    };
} // namespace Engine
