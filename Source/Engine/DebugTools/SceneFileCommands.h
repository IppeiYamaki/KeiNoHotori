#pragma once

#if ENGINE_DEBUG_TOOLS

#include <filesystem>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Engine/DebugTools/PlayModeState.h"
#include "Engine/Platform/AssetFileStore.h"
#include "Engine/Scene/GameObjectHandle.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/DebugLanguage.h"

namespace Engine {
    class AssetManager;
    class GameObject;
    class DebugImGuiSystem;
    class EditorMenu;
    class Material;
    class MaterialPlaySnapshot;
    class Scene;
    class SceneManager;

    /// @brief エディターの Scene のファイルの操作（新しい Scene、開く、保存、名前を付けて保存、最近の Scene、Material を資産として保存、作る → Scene、
    ///        保存していない変更の確かめ）。エンジン化の E2 ⑤。
    /// @note  Debug と Development だけ。Application が持ち、メニューの項目を足し、毎フレーム近道のキーと窓を出す。
    ///        保存は停止の間だけ。データの Scene（DataScene）はそのパスに書き、C++ の Scene は「名前を付けて保存」で Scene のファイルに書き出してから開き直す。
    ///        保存のときは、生きている Material の資産のうち、ファイルの中身と違う物も書く（資産ごとの変えた印は持たない。問 ⑤-3 の A）。
    ///        名前は ImGui の小さい窓で名前だけを打つ（場所と拡張子は決まっている。問 ⑤-2 の A）。
    class SceneFileCommands final {
    public:
        /// @brief Application が渡す、今の状態と頼みの口。
        struct Hooks final {
            std::function<SceneManager&()> m_sceneManager;  ///< 場面の切り替えの持ち主（World は Application の初期化でこの部品より後に作るので、使うときに引く）
            std::function<bool()> m_isStopped;              ///< 停止の間か（保存できるのは停止の間だけ）
            std::function<bool()> m_hasUnsavedEdits;        ///< 今の場面に、保存していない変更があるか（J の印）
            std::function<void(bool)> m_setUnsavedEdits;    ///< その印を置く
            std::function<void()> m_revealScenesFolder;     ///< 開く（Ctrl+O）: プロジェクトの窓を前に出し、Assets/Scenes を見せる
            std::function<void()> m_quit;                   ///< 確かめの窓で選んだ後に終わる（2 段目を通さない）
            std::function<void()> m_scheduleQuit;           ///< 変更が無いので、終わる予定にする（フレームの終わりの 2 段目で決める。EditorQuitPlan）
            std::function<EditorQuitCheck()> m_quitCheck;   ///< 閉じる前に、Scene の変更について何を確かめるか（Material の分は、ここで足す。R7）
            std::function<void(bool)> m_setPlayHeld;        ///< 確かめの間、ゲームを一時的に止める（false で続きから進む）
            std::function<void()> m_requestStop;            ///< 再生を止める（再生中の「保存して終わる」。R6）
            std::function<bool()> m_isStopSettled;          ///< 止めて、場面と Material を戻し終えたか（無ければ m_isStopped で見る。R6）
            std::function<void()> m_onFilesWritten;         ///< Assets にファイルを書いた（プロジェクトの窓の木を調べ直す。無ければ何もしない）
            /// 「Material を資産として保存」で、書けて、AssetManager にも入った（相対パスと物。どちらかに失敗したら呼ばない。無ければ何もしない）
            std::function<void(const std::filesystem::path&, const std::shared_ptr<Material>&)> m_onMaterialSavedAsAsset;
            /// 残した Material の編集の写しを取り直す（場面を替える前と、場面を保存した後。V3。無ければ何もしない）
            std::function<void()> m_refreshMaterialEdits;
            /// 残した Material の編集の持ち主（切り替えの確かめと「保存していない Material」の窓が使う。無ければ nullptr を返すか、空）
            std::function<MaterialPlaySnapshot*()> m_materialEdits;
            /// インスペクターに出している Material の資産（Ctrl+S とメニューの「保存」で、場面より先に書く。出していなければ nullptr。無ければ出していないと見る。M2）
            std::function<std::shared_ptr<Material>()> m_inspectedMaterial;
            /// 作ったファイル（Assets からの相対パス）を、プロジェクトの窓の木で選ぶ（m_onFilesWritten の後に呼ぶ。無ければ何もしない。作った物の名前の C2）
            std::function<void(const std::filesystem::path&)> m_selectProjectFile;
        };

        /// @brief 「保存しないで切り替える」の時に、場面が使っていた Material の残した編集をどうするか（段 1b。ユーザーの答え 2 の A）。
        enum class MaterialEditChoice : std::uint8_t {
            Keep,    ///< 「保存していない Material」の一覧に残す（おすすめ）
            Discard, ///< 場面と一緒に捨てる（切り替えた後に、その物だった編集だけを捨てる）
        };

        ~SceneFileCommands();
        SceneFileCommands(const SceneFileCommands&) = delete;
        SceneFileCommands& operator=(const SceneFileCommands&) = delete;

        SceneFileCommands(DebugImGuiSystem& imGuiSystem, AssetManager& assets, AssetFileStore store, std::vector<std::string> recentScenes, Hooks hooks);

        /// @brief ファイルのメニューに項目を足す（新しい Scene、開く、保存、名前を付けて保存、最近の Scene）。
        void RegisterMenuItems(EditorMenu& menu);

        /// @brief 近道のキー（Ctrl+N・Ctrl+O・Ctrl+S・Ctrl+Shift+S）を読む（文字を打っている間と、右ボタンの飛行の間は読まない）。
        void HandleShortcuts();

        /// @brief 名前を打つ窓と確かめの窓を出す（1 フレームに 1 回。ImGui のフレームの中）。
        void Show();

        /// @brief 今の場面を保存できるか（停止の間で、ソースの Assets があり、名前のあるデータの Scene）。
        [[nodiscard]] bool CanSaveCurrentScene() const;

        /// @brief 今の場面を保存する（名前の無い場面と C++ の場面は、名前を付けて保存の窓を開いて false）。
        bool SaveCurrentScene();

        /// @brief 保存していない変更があれば確かめてから action を行う（保存して行う／保存しないで行う／やめる）。無ければすぐ行う。
        void RunAfterUnsavedCheck(std::function<void()> action);

        /// @brief 窓を閉じる頼み（×、Alt+F4、ファイル > 終わる）。保存していない変更があれば確かめの窓を出し、無ければ終わる予定にする。
        ///        再生の間も、再生の前の変更が残っていれば確かめる。もう確かめている間の頼みは捨てる。
        void RequestQuit();

        /// @brief 変更が残っているかを決められなかったときに、確かめの窓を出す（EditorQuitPlan の見送りの上限。変更の印は書き換えない）。
        /// @param check どの確かめを出すか（UnsavedEditsAcrossPlay::GetUndecidedCheck）
        void AskBeforeQuitUndecided(EditorQuitCheck check);

        /// @brief 確かめの窓で「やめる」を選ぶ（終わらず・切り替えず、止めたゲームは続きから進む）。
        void CancelConfirm();

        /// @brief 確かめの窓で「保存しないで」を選ぶ（終わるか、待っていた切り替えを行う）。
        /// @param materialEdits 切り替えの時、確かめに出した Material の残した編集をどうするか（終わる時は使わない）
        void ContinueWithoutSaving(MaterialEditChoice materialEdits = MaterialEditChoice::Keep);

        /// @brief 待っている切り替えの確かめに出した、Material の残した編集の数（場面が使っていて、保存していない物）。
        [[nodiscard]] std::size_t GetPendingMaterialEditCount() const { return m_pendingMaterialEditPaths.size(); }

        /// @brief 「保存していない Material」の窓を開く（ファイルのメニュー）。元のファイルを読み直す。
        void OpenKeptEditsWindow();

        /// @brief 物が消えた残った編集が増えていれば、窓を 1 回だけ開く（毎フレーム Show の頭で呼ぶ。試しからも呼ぶ）。
        void TrackKeptEdits();

        /// @brief 今使う物がある戻せない Material があり、場面を保存できないか（R5 の段 3）。
        [[nodiscard]] bool IsSaveBlockedByMaterials() const;

        /// @brief 閉じる時に確かめる Material（R7）。停止の間はファイルと違う生きている資産、再生の間は ▷ の時に違った資産。
        ///        残した編集と戻せない物は、数だけ（終わると失われる）。
        struct QuitMaterials final {
            std::vector<std::filesystem::path> m_unsavedPaths;
            std::size_t m_keptEditCount = 0;
            std::size_t m_failureCount = 0;
            [[nodiscard]] bool HasAny() const { return !m_unsavedPaths.empty() || m_keptEditCount > 0 || m_failureCount > 0; }
        };

        /// @brief 閉じる時に確かめる Material を集める（停止の間はファイルを読むので、毎フレームは呼ばない）。
        /// @note  ファイルと違えば数える（編集していなくても、部品が読み込みで書いた値のために数えることがある。R7 の答え A）。
        ///        保存できない時（ソースの Assets が無い）は、ファイルと違う物を数えない（残した編集と戻せない物は数える）。
        [[nodiscard]] QuitMaterials CollectQuitMaterials() const;

        /// @brief 「保存して終わる」の書き方（停止の間。R6）: 戻せない物と場面を全部確かめてから、Material → 場面の順に書く。
        ///        C++ の場面は、場面の変更が無ければ Material だけを書く。1 つでも書けなければ、残りを書かず、結果の窓を出して false（先に書けた物は戻さない）。
        ///        普通の保存（SaveCurrentScene）の順番は変えない。
        /// @return 全部書けた（終わってよい）
        bool SaveForQuit();

        /// @brief 再生の間の確かめの「保存して終わる」: 再生を止め、戻し終えたフレームの UpdateSaveAndQuit で SaveForQuit を行い、書けたら終わる（R6）。
        void SaveAndQuitAfterStop();

        /// @brief 止めた後の「保存して終わる」を進める（毎フレーム Show の頭で呼ぶ。試しからも呼ぶ）。止まり切らないまま待ちすぎたら、書かずにやめる。
        void UpdateSaveAndQuit();

        /// @brief 「保存して終わる」を途中で止めた時の、書けた物・書けない物・まだの物（結果の窓に出す。R6）。
        struct SaveQuitResult final {
            std::vector<std::string> m_written;
            std::vector<std::string> m_failed;
            std::vector<std::string> m_pending;
        };
        [[nodiscard]] const SaveQuitResult& GetSaveQuitResult() const { return m_saveQuitResult; }

        /// @brief 再生を止めた後の「保存して終わる」を待っているか。
        [[nodiscard]] bool IsSavingBeforeQuit() const { return m_isSaveQuitAfterStop; }

        /// @brief 「保存していない Material」の窓が開いているか。
        [[nodiscard]] bool IsKeptEditsWindowOpen() const { return m_isKeptEditsWindowOpen; }

        /// @brief 再生か一時停止の間の閉じる確かめの途中か。途中は、再生の帯とショートカット、編集のキー、ギズモを受けない。
        ///        止めて「保存して終わる」のを待つ間も、途中として扱う（R6）。
        [[nodiscard]] bool IsConfirmingQuitWhilePlaying() const { return m_isConfirmingPlayingQuit || m_isSaveQuitAfterStop; }

        /// @brief 停止の間の、保存していない変更の確かめ（切り替える前か、終わる前）の途中か。途中は、再生の帯とショートカットを受けない。
        [[nodiscard]] bool IsConfirmingUnsavedEdits() const { return m_pendingAction != nullptr; }

        /// @brief Scene の中の Material を、名前を打って Material の資産にする（Assets/Materials/<名前>.material.json に書き、以後そのパスで指す）。
        void RequestSaveMaterialAsAsset(std::shared_ptr<Material> material);

        /// @brief 名前の窓の「保存する」の中身（窓なしの試しからも呼ぶ）。同じ名前を別の生きている Material が使っていれば、ファイルに触らず false。
        /// @param name Assets/Materials/<name>.material.json の名前
        /// @return 書いて資産として登録できたか
        bool SaveMaterialAsAsset(std::shared_ptr<Material> material, const std::string& name);

        /// @brief SaveMaterialAsset の結果（M2）。
        enum class MaterialSaveResult : std::uint8_t {
            Saved,     ///< 書いた
            Unchanged, ///< ファイルと同じ（CR の違いは同じと見る）なので書かなかった
            NotAsset,  ///< Material の資産でない（Scene の中の Material か、nullptr）
            Blocked,   ///< 戻せない Material（R5）なので書かなかった（「保存できない」の小窓を出す）
            Failed,    ///< 停止の間でない・書けないストア・書き込みの失敗
        };

        /// @brief Material の資産を 1 つだけ、そのファイル（Assets/<パス>）に書く（インスペクターの「保存」と Ctrl+S。ほかの生きている資産は書かない。M2）。
        /// @note  書けるのは停止の間で、ストアに書ける時だけ。ファイルと同じなら書かない。書いたら残した Material の編集を取り直し、プロジェクトの窓を調べ直す。
        MaterialSaveResult SaveMaterialAsset(const std::shared_ptr<Material>& material);

        /// @brief Material の資産の、書く JSON がファイルと違うか（無い・読めないファイルも違うと見る。CR の違いは同じと見る。資産でなければ false）。
        /// @note  ファイルを読むので、毎フレームは呼ばない（インスペクターの印は 0.5 秒ごとと、直した時と保存の後。M2）。
        [[nodiscard]] bool IsMaterialAssetUnsaved(const std::shared_ptr<Material>& material) const;

        /// @brief ReloadMaterialAsset の結果（M4）。
        enum class MaterialReloadResult : std::uint8_t {
            Reloaded, ///< ファイルの値を入れた
            NotAsset, ///< Material の資産でない（Scene の中の Material か、nullptr）
            Blocked,  ///< 戻せない Material（R5）なので入れなかった（Material の確かめで選ぶ）
            Failed,   ///< 停止の間でない・ファイルが無い・読めない・形が違う（何も変えない）
        };

        /// @brief Material の資産のファイル（正本の Assets/<パス>）を読み、値をその Material に入れ直す（インスペクターの「ファイルから読み直す」。M4。計画の問 7 の A）。
        /// @note  同じ物に入れるので、使っている物もそのまま変わる。読んだ全部を Material にできた時だけ入れる（途中まで入れない）。停止の間だけ。
        ///        入れたら、残した Material の編集を取り直す（保存の後と同じ）。元に戻す命令は、呼ぶ側（Application）が積む。
        MaterialReloadResult ReloadMaterialAsset(const std::shared_ptr<Material>& material);

        /// @brief material が、□ で戻せなかった Material（E2 の R5。値を選ぶまで保存できない）か（インスペクターの頭の文。M3）。
        [[nodiscard]] bool IsMaterialAssetBlocked(const std::shared_ptr<Material>& material) const;

        /// @brief Material の資産を書けるか（停止の間で、ストアに書ける）。
        [[nodiscard]] bool CanSaveMaterialAsset() const { return m_hooks.m_isStopped() && m_store.IsWritable(); }

        /// @brief 名前を打って、カメラと平行光源だけの Scene のファイルを Assets/Scenes/ に作り、開く（プロジェクトの窓の「作る → Scene」）。
        void RequestCreateSceneFile();

        /// @brief CreateMaterialFile の結果（作った物の名前の C3）。
        enum class MaterialCreateResult : std::uint8_t {
            Created,     ///< 書いた
            InvalidName, ///< 名前が決まりに合わない（IsValidAssetName）
            Exists,      ///< 同じ名前のファイルがあるか、その名前を生きている Material が使っている（書き替えない）
            Failed,      ///< 停止の間でない・書けないストア・標準の Pbr のシェーダーが引けない・書き込みの失敗
        };

        /// @brief 名前を打って、既定の Material の資産を Assets/Materials/ に作る（プロジェクトの窓の「作る → Material」。停止の間だけ。作った物の名前の C3）。
        void RequestCreateMaterialFile();

        /// @brief 名前の窓の「作る」の中身（窓なしの試しからも呼ぶ）。Assets/Materials/<name>.material.json に、標準の Pbr・白・金属 0・粗さ 0.5 の Material を書き、
        ///        プロジェクトの窓の木で選ぶ（M1 があるので、インスペクターに出る）。同じ名前があれば、ファイルに触らない。
        /// @note  書く文字は、Material を 1 つ作って保存と同じ道（WriteMaterialAssetJson）で出す（作った直後に、保存していない印が付かない）。
        MaterialCreateResult CreateMaterialFile(const std::string& name);

        /// @brief Material の資産を作れるか（停止の間で、ストアに書ける。▷ の後に読んだ Material は □ で戻せない物になるため、再生の間は作らない）。
        [[nodiscard]] bool CanCreateMaterialFile() const { return m_hooks.m_isStopped() && m_store.IsWritable(); }

        /// @brief 物の木を、名前を打ってプレハブ（Assets/Prefabs/<名前>.prefab.json）に書き、置いた物に替える（階層の右クリック「プレハブとして保存」。エンジン化の E2 ⑥）。
        void RequestSaveAsPrefab(GameObjectHandle object);

        /// @brief プレハブの編集の場面を開く（今の場面を戻る先に取っておく。保存していない変更があれば先に確かめる。プロジェクトの窓のダブルクリック）。
        void OpenPrefabForEdit(const std::filesystem::path& prefabPath);

        /// @brief プレハブの編集の場面から、開く前の場面に戻る（メニューの帯の「Scene に戻る」。保存していない変更があれば先に確かめる）。
        void ReturnFromPrefab();

        /// @brief 今の場面がプレハブの編集の場面か。
        [[nodiscard]] bool IsEditingPrefab() const;

        /// @brief プレハブを今の場面に置く（Scene の窓と階層に引っ張って置いたとき。位置が無ければプレハブの根の値のまま）。
        /// @return 置いた根の物（読めなければ nullptr）
        GameObject* PlacePrefab(const std::string& prefabPath, const Vector3* position);

        /// @brief メニューの帯の右のボタンの文字（プレハブの編集の場面の間だけ「Scene に戻る」。ほかは空）。
        [[nodiscard]] std::string MakeStatusButtonLabel(DebugLanguage language) const;

        /// @brief メニューの帯に出す今の場面の名前（"DataSample.scene.json"、"DemoScene（C++）"、"新しい Scene"。変更があれば後ろに " *"）。
        [[nodiscard]] std::string MakeSceneStatusText(DebugLanguage language) const;

        /// @brief 最近の Scene（settings.json の debug.recentScenes に書く物。新しい順）。
        [[nodiscard]] const std::vector<std::string>& GetRecentScenes() const { return m_recentScenes; }

        /// @brief Assets/Scenes/<name>.scene.json の相対パス（名前の検査はしない）。
        [[nodiscard]] static std::filesystem::path MakeScenePath(const std::string& name);

        /// @brief 名前に使えるか（英数字と _ - だけ、1〜64 文字。ファイルの名前は ASCII にする決まり。Assets/README.md）。
        [[nodiscard]] static bool IsValidAssetName(const std::string& name);

        /// @brief カメラと平行光源だけの Scene のファイルの JSON（新しい Scene と「作る → Scene」の中身。問 ⑤-1 の A）。
        [[nodiscard]] static std::string MakeNewSceneText();

    private:
        /// @brief 名前を打つ窓の使い道。
        enum class NamePurpose : std::uint8_t { None, SaveSceneAs, CreateScene, SaveMaterial, SavePrefab, CreateMaterial };

        void NewScene();
        void OpenNamePrompt(NamePurpose purpose);
        void ShowNamePrompt(DebugLanguage language);
        void ShowUnsavedConfirm(DebugLanguage language);
        void ShowPlayingQuitConfirm(DebugLanguage language);
        void ShowKeptEditsWindow(DebugLanguage language);
        void ShowFailures(DebugLanguage language, MaterialPlaySnapshot& edits, bool isStopped);
        void ShowMaterialBlockedNotice(DebugLanguage language);
        /// @brief 今使う物がある戻せない Material があれば、場面の保存を止めて知らせる（R5 の段 3。M2 の A）。止めたら true。
        [[nodiscard]] bool StopSaveForMaterials();
        /// @brief 残した Material の編集の持ち主（無ければ nullptr）。
        [[nodiscard]] MaterialPlaySnapshot* FindMaterialEdits() const;
        void ClearPendingMaterialEdits();
        void AskBeforeQuit(EditorQuitCheck check, bool isUndecided);
        /// @brief 閉じる確かめの、Material の名前と、終わると失われる物の行（R7）。
        void ShowQuitMaterialLines(DebugLanguage language) const;
        void ShowSaveQuitResult(DebugLanguage language);
        /// @brief 停止の間の「保存して終わる」を押せるか（C++ の場面と名前の無い場面は、場面の変更が無ければ押せる。R6）。
        [[nodiscard]] bool CanSaveForQuit() const;
        /// @brief 「保存して終わる」を途中で止め、結果の窓を出す。いつも false。
        bool StopSaveAndQuit(SaveQuitResult result);
        /// @brief 打った名前で、使い道の操作を行う（上書きの確かめが済んでいること）。
        void CommitName(NamePurpose purpose, const std::string& name);
        bool WriteScene(Scene& scene, const std::filesystem::path& path);
        /// @brief AssetFileStore で書き、書けたらプロジェクトの窓の木の調べ直しを頼む。
        bool WriteAssetText(const std::filesystem::path& path, std::string_view text);
        void SaveMaterialAssets();
        /// @brief Ctrl+S とメニューの「保存」: インスペクターに出している Material の資産を先に書き、続けて場面を保存する。C++ の場面と名前の無い場面では、
        ///        出している Material だけを書いて終わる（「名前を付けて保存」の窓を出さない。M2 の主の答え）。出していなければ SaveCurrentScene と同じ。
        void SaveFromShortcut();
        /// @brief Material の資産のパスと、書く JSON の文字（資産でなければ無し）。
        [[nodiscard]] std::optional<std::pair<std::filesystem::path, std::string>> MakeMaterialAssetText(const std::shared_ptr<Material>& material) const;
        /// @brief 生きている Material の資産のうち、書く JSON がファイルと違う物（無い・読めない物も）のパスと文字（CR の違いは同じと見る）。
        [[nodiscard]] std::vector<std::pair<std::filesystem::path, std::string>> CollectChangedMaterialTexts() const;
        void AddRecent(const std::filesystem::path& path);
        void OpenSceneFile(const std::filesystem::path& path);

        DebugImGuiSystem* m_imGuiSystem = nullptr;
        AssetManager* m_assets = nullptr;
        AssetFileStore m_store;
        std::vector<std::string> m_recentScenes;
        Hooks m_hooks;

        NamePurpose m_namePurpose = NamePurpose::None;
        bool m_shouldOpenNamePrompt = false;
        std::string m_nameBuffer;
        bool m_isOverwriteAsked = false;                ///< 同じ名前のファイルがあり、上書きを確かめている
        std::shared_ptr<Material> m_pendingMaterial;    ///< 資産にする Material（名前を打つ間）
        GameObjectHandle m_pendingPrefabObject;         ///< プレハブにする物の木の根（名前を打つ間。エンジン化の E2 ⑥）
        std::unique_ptr<Scene> m_returnScene;           ///< プレハブの編集の場面から戻る先（開く前の場面の写し。エンジン化の E2 ⑥）
        std::function<void()> m_pendingAction;          ///< 保存していない変更の確かめの後に行う物
        bool m_shouldOpenUnsavedConfirm = false;
        bool m_isQuitPending = false;                   ///< 確かめの窓が、終わる頼みの物か（文を替える）
        bool m_isConfirmingPlayingQuit = false;         ///< 再生か一時停止の間の、閉じる確かめの途中か（ゲームを一時的に止めている）
        bool m_shouldOpenPlayingQuitConfirm = false;
        bool m_hasPlayBackup = false;    ///< 再生の間の確かめで、編集が残る写しがあるか（無ければ、文を替える）
        bool m_isQuitUndecided = false;  ///< 変更が残っているかを決められずに出した、終わる確かめか（文を替える）
        bool m_quitHasSceneEdits = false; ///< 終わる確かめを、場面の変更で出したか（無ければ Material だけの文にする。R7）
        QuitMaterials m_quitMaterials;    ///< 終わる確かめに出す Material（確かめを出した時の物。R7）
        bool m_isSaveQuitAfterStop = false; ///< 再生を止めた後に「保存して終わる」を行う（R6）
        int m_saveQuitWaitFrames = 0;       ///< 止まるのを待ったフレームの数
        SaveQuitResult m_saveQuitResult;    ///< 前の「保存して終わる」を途中で止めた時の結果
        bool m_shouldOpenSaveQuitResult = false;
        std::vector<std::filesystem::path> m_pendingMaterialEditPaths;      ///< 切り替えの確かめに出した、Material の残した編集のパス
        std::vector<std::weak_ptr<Material>> m_pendingMaterialEditObjects;  ///< その物（捨てる時に、切り替えた後で同じ物だった編集を探す）
        bool m_isKeptEditsWindowOpen = false;    ///< 「保存していない Material」の窓
        std::size_t m_lastDetachedEditCount = 0; ///< 前のフレームの、物が消えた残った編集の数（増えたら窓を開く）
        bool m_shouldRecheckKeptEdits = false;   ///< 次に描く時に、元のファイルを読み直す
        std::vector<std::uint8_t> m_keptEditSourceStates; ///< 残した編集ごとの KeptSourceState（読み直した時の物）
        std::string m_keptEditMessage;           ///< 「使う」の結果の 1 行
        std::size_t m_discardKeptEditIndex = 0;  ///< 捨てる確かめの対象
        bool m_shouldOpenKeptEditDiscard = false;
        std::vector<std::vector<std::uint8_t>> m_failureChoices; ///< 戻せない物ごとの選べる値（ResolveChoice。読み直した時の物）
        std::string m_failureMessage;            ///< 選んだ結果の 1 行
        bool m_shouldOpenMaterialBlocked = false; ///< 保存を止めた知らせの小窓
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
