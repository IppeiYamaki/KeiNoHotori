#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Engine/Graphics/Resources/AssetPreload.h"
#include "Engine/Utility/Json.h"

namespace Engine {
    class Component;
    class GameObject;
    class Scene;
    class Transform;
    struct PrefabAsset;

    /// @brief Scene のファイルの形式の名前（包みの "format"。SaveStore と同じく英数字と _）。
    inline constexpr std::string_view kSceneFileFormat = "fw12_scene";

    /// @brief Scene のファイルの版（包みの "version"。形を変えたら進め、ReadSceneJson に前の版の読み替えを書く。FW12-SAV-001 の形）。
    inline constexpr int kSceneFileVersion = 1;

    /// @brief WriteSceneJson の結果。
    struct SceneWriteReport final {
        std::size_t m_objectCount = 0;        ///< 書いた物の数
        std::size_t m_componentCount = 0;     ///< 書いた Component の数（MissingComponent を含む）
        std::vector<std::string> m_skipped;   ///< 書かなかった Component の文（英語。登録の無い型。まとめて Warn 1 つにも出す）
        std::size_t m_unwrittenAssetCount = 0; ///< 参照にできずに null と書いた資産の欄の数（コードで作った物など。まとめて Warn 1 つ。エンジン化の E2 ②）
        std::vector<std::string> m_unwrittenAssets; ///< その欄の文（"GameObject "名前" (ID) / 型 / 欄"。英語。Warn にも出す）
        std::size_t m_missingObjectCount = 0;  ///< 指す物が Scene に無く null と書いた物の欄の数（まとめて Warn 1 つ。エンジン化の E2 ②）
    };

    /// @brief ReadSceneJson の結果。
    struct SceneReadReport final {
        std::size_t m_objectCount = 0;           ///< 作った物の数
        std::size_t m_componentCount = 0;        ///< 足した Component の数（MissingComponent を含む）
        std::size_t m_missingComponentCount = 0; ///< 登録の無い型の数（MissingComponent にした数）
        std::vector<std::string> m_warnings;     ///< 読めなかった物の文（英語。同じ文を Warn でログにも出す。欄の表の Warn も含む）
    };

    /// @brief Scene の物と設定を、Scene のファイルの形の JSON（包み { "format", "version", "data" }）にする（エンジン化の E2 ①）。
    /// @param scene     書く Scene（生成待ちでない物。破棄の予約が済んだ物とその子孫は書かない）
    /// @param outReport 結果（nullptr でもよい）
    /// @note  物は親が先の順（根は作った順、子は付けた順）。物ごとに ID（16 桁の 16 進）、名前、有効、親の ID、Transform の表、Component の列
    ///        （付けた順。型の名前、有効、欄の表の値）。登録の無い型の Component は書かず、Warn を 1 つ出す（MissingComponent は元の JSON を書き戻す）。
    [[nodiscard]] JsonValue WriteSceneJson(const Scene& scene, SceneWriteReport* outReport = nullptr);

    /// @brief Scene のファイルの形の JSON から、物と設定を scene に足す（エンジン化の E2 ①）。
    /// @param scene     足す先（読み込まれている Scene。OnLoad の中か、その後）
    /// @param json      包み（"format" が kSceneFileFormat、"version" が kSceneFileVersion 以下）
    /// @param outReport 結果（作った数と、読めなかった物の文）
    /// @return 包みの形が違う、形式の名前が違う、版が新しすぎるときは Error を出して false（物は作らない）。物や欄の一部が読めないのは Warn で、true
    /// @note  順: ① 全部の物を作り、ID（ファイルの ID。この Scene のほかの物と重なれば新しい ID のまま）と名前と有効と親と Transform を入れる →
    ///        ② 物ごとに Component を名前から足す（その場で OnAwake）と有効 → ③ 全部の Component の欄を入れる（値は OnAwake の後に入る）。
    ///        登録の無い型は MissingComponent にして Warn を出す（元の JSON を持ち、書き戻す）。
    bool ReadSceneJson(Scene& scene, const JsonValue& json, SceneReadReport& outReport);

    /// @brief Scene のファイルの資産の欄から、裏読みの頼みの列を作る（AssetManager::RequestPreload に渡す。エンジン化の E2 ②）。
    /// @param json Scene のファイルの包み（形の違う所は飛ばす）
    /// @return 重ならない頼み（Texture・Mesh・Motion・Sound。glTF の埋め込みの画像はモデルの頼みにする。基本形とフォントとシェーダーは入れない）
    [[nodiscard]] std::vector<AssetRequest> CollectSceneAssetRequests(const JsonValue& json);

    //============================================================
    // 物の木（エディターの消す・元に戻す・複製。エンジン化の E3）
    //============================================================

    /// @brief 物の木（root と子孫）を、Scene のファイルの形の JSON（包みは Scene のファイル。"objects" の頭が root）にする。
    /// @param expandsPrefabInstances true なら、プレハブを置いた物を、置いた物の形にせず、今の値の普通の物として書く（「プレハブを外す」。印の PrefabInstance は書かない）
    /// @note  物の形は WriteSceneJson と同じ（プレハブを置いた物は置いた物の形、Scene の中の Material は "materials"）。root の親は今の親の ID。
    [[nodiscard]] JsonValue WriteObjectTreeJson(const GameObject& root, SceneWriteReport* outReport = nullptr, bool expandsPrefabInstances = false);

    /// @brief ReadObjectTreeJson の置き方。
    struct ObjectTreeReadOptions final {
        Transform* m_parent = nullptr;              ///< 根の親（nullptr なら根に置く。JSON の根の親は見ない）。Transform は親からの値をそのまま使う
        std::optional<std::size_t> m_siblingIndex;  ///< 親の子の中の番号（親が無ければ根の並びの中の番号。無ければ最後）
        bool m_keepsIds = true;                     ///< true: JSON の ID のまま作る（元に戻す。使われていれば新しい ID と Warn）。false: 新しい ID で作る（複製）
    };

    /// @brief WriteObjectTreeJson の JSON から、物の木を scene に作る（Component はその場で OnAwake。欄は OnAwake の後に入る）。
    /// @return 根の物（包みの形が違うか、物が無ければ Error を出して nullptr）
    /// @note  木の中の物を指す欄は、木の中の作った物を指す。木の外の物を指す欄は、Scene の同じ ID の物を指す（複製では元の物のまま）。
    GameObject* ReadObjectTreeJson(Scene& scene, const JsonValue& json, const ObjectTreeReadOptions& options, SceneReadReport& outReport);

    //============================================================
    // プレハブ（エンジン化の E2 ⑥）
    //============================================================

    /// @brief 物の木（root と子孫）を、プレハブのファイルの形の JSON（包みの "format" は kPrefabFileFormat）にする。
    /// @note  物の形は Scene のファイルと同じ（root の親は null）。プレハブの中の Material は "materials" に書く。木の中のプレハブを置いた物（入れ子）は、
    ///        今の値で展開して書き、Warn を 1 つ出す（最初の版では入れ子にしない。細部 2）。
    [[nodiscard]] JsonValue WritePrefabJson(const GameObject& root, SceneWriteReport* outReport = nullptr);

    /// @brief プレハブのファイルの JSON から、物をそのまま scene に作る（プレハブの編集の場面。置いた物にはしない。ID はプレハブの中の ID）。
    /// @return 包みの形が違えば Error を出して false
    bool ReadPrefabJsonAsScene(Scene& scene, const JsonValue& json, SceneReadReport& outReport);

    /// @brief プレハブを置く（Scene::Instantiate の中身。物を作り、Component を足し（その場で OnAwake）、欄を入れ、根に PrefabInstance を付ける）。
    /// @param parent 根の親（nullptr なら根に置く）。根の Transform はプレハブの根の値（親からの値）
    /// @return 置いた根の物（プレハブの JSON の形が違えば nullptr）
    GameObject* InstantiatePrefab(Scene& scene, const PrefabAsset& asset, Transform* parent);

    /// @brief 物の木を、プレハブを置いた物に替える（「プレハブとして保存」で、WritePrefabJson で書いたプレハブを読んだ後に呼ぶ）。
    /// @note  根に PrefabInstance を付け、子の ID を置いた物の ID の形（PrefabInstance::MakeInstanceObjectId）に入れ直す。値は替えない。
    /// @return プレハブの中の ID と木の物が合わなければ false
    bool ConvertToPrefabInstance(GameObject& root, const PrefabAsset& asset);

    /// @brief Component の欄のうち、プレハブの値と違う物の名前（プレハブを置いた物の中の Component だけ。ほかは空。インスペクターが色を変える）。
    [[nodiscard]] std::vector<std::string> FindPrefabOverrideFields(const Component& component);

    /// @brief Component の欄を、プレハブの値に戻す（インスペクターの右クリック「プレハブの値に戻す」）。
    /// @return 戻したら true
    bool RevertPrefabOverride(Component& component, std::string_view fieldName);
} // namespace Engine
