#pragma once

#if ENGINE_DEBUG_TOOLS

#include <array>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "Engine/DebugTools/ExternalEditor.h"
#include "Engine/DebugTools/ProjectFileTree.h"
#include "Engine/DebugTools/ScenePlacement.h"
#include "Engine/Graphics/Resources/AssetPreload.h"
#include "Engine/Platform/Audio/AudioPlayback.h"
#include "Engine/Utility/DebugLanguage.h"

namespace Engine {
    class AssetManager;
    class AudioSystem;
    class DebugImGuiSystem;
    class Texture;
    struct AssetCacheEntry;

    /// @brief プロジェクトの窓の根の種類（8c-3）。
    enum class ProjectRootKind : std::uint8_t {
        GameAssets,   ///< Game の資産（リポジトリの Assets。AssetManager のキャッシュと照らし合わせ、試しに読める。.hlsl の「パスをコピー」は Assets/Shaders からの形）
        EngineAssets, ///< Engine の資産（リポジトリの EngineAssets。.hlsl の「パスをコピー」は EngineAssets/Shaders/<名前> の形）
        UserData,     ///< 利用者のフォルダ（設定とセーブ。SaveStore::GetDirectory。根を選んだときに、何のフォルダかを出す）
        Source,       ///< リポジトリの Source（C++ のコード。写しは無い。コードはダブルクリックでエディターで開く。場面の定義のファイルに印を付ける。9 の段のレーン J）
    };

    /// @brief プロジェクトの窓の根 1 つ（Application が渡す。8c-3）。
    struct ProjectRootDesc final {
        std::string m_name;                                   ///< 窓に出す根の名前（"Assets"、"EngineAssets"、"UserData"。フォルダの名前のように扱い、訳さない）
        std::filesystem::path m_sourceDirectory;              ///< 元（リポジトリの中か、利用者のフォルダ。木に出す所。人が直す所）
        std::filesystem::path m_copyDirectory;                ///< 写し（実行ファイルの隣。ゲームが読む所。ビルドが作る。空なら写しの状態を出さない）
        ProjectRootKind m_kind = ProjectRootKind::GameAssets; ///< 根の種類
    };

    /// @brief プロジェクトの窓の「場面（C++ のクラス）」の項目 1 つ（Game が ProjectPanel::AddSceneItem で並べる。8c-3 の ⑤）。
    /// @note  場面は C++ のクラスで、ファイルではない（場面の配置をファイルに書き出す形は、まだ無い）。木では、ファイルの根の後ろの「場面（C++ のクラス）」の下に並ぶ。
    struct ProjectSceneItem final {
        std::string m_name;                ///< 木に出す名前（C++ のクラスの名前。訳さない）
        std::string m_definitionPath;      ///< 定義のファイル（リポジトリからの / 区切りの相対パス。詳細に出し、Source の根の同じ名前のファイルに場面の印を付け、
                                           ///< 右クリックの「定義のファイルを開く」で開く。レーン J）
        std::function<void()> m_switchTo;  ///< 「この場面に切り替える」で呼ぶ（作った Scene を SceneManager::Request に渡す）
        std::function<bool()> m_canSwitch; ///< 押せるか（空ならいつも押せる。切り替えの予約が残っている間は false を返す、など）
        bool m_isSceneFile = false;        ///< Assets/Scenes/ の Scene のファイル（窓がファイルの木から作った項目。C++ のクラスの項目の後に並ぶ。エンジン化の E2 ④）
        std::string m_groupLabel;          ///< 折りたためる組の名前（空なら組に入れず、「場面」の直下に並べる。同じ名前の項目は、その組の最初の項目の所に 1 つの枝にまとめる。
                                           ///< 例: 撮影用の Scene の「撮影」、テストの Scene の「テスト」。FW12-SCN-001）
        std::string m_groupLabelEnglish;   ///< 組の名前の英語（デバッグ表示の言語が英語のときに出す。組の ID にも使うので、m_groupLabel があるときは空にしない）
        bool m_isGroupOpenByDefault = false; ///< 組の枝を最初から開いておくか（組の最初の項目の値を使う）
    };

    /// @brief プロジェクトの窓が頼む、場面への操作 1 つ（「場面に置く」「選んだ物に付ける」。9 の段の 9m7）。
    /// @note  窓は頼みを持つだけで、場面には触らない（Application が ProjectPanel::ConsumeSceneAction で受けて、ScenePlacement の関数を呼ぶ）。
    struct ProjectSceneAction final {
        enum class Kind : std::uint8_t {
            PlaceModel,   ///< 形のファイルを読んで、場面に 1 つの物として置く（PlaceModelInScene）
            AttachMotion, ///< モーションを読んで、階層で選んでいる物の Animator に付ける（AttachMotionToObject）
        };

        Kind m_kind = Kind::PlaceModel;
        std::filesystem::path m_assetPath;                     ///< Assets からの相対パス（LoadModel・LoadMotion に書く形）
        PlacementShader m_shader = PlacementShader::Automatic; ///< 「場面に置く」で材質を読むシェーダー（AttachMotion では使わない）
    };

    /// @brief 場面の今の様子（Application が毎フレーム、ProjectPanel::Show の前に渡す。ボタンを押せるかと、説明に使う。9m7）。
    struct ProjectSceneContext final {
        bool m_hasScene = false;             ///< 読み込まれている場面があるか（無ければ「場面に置く」を押せない）
        bool m_isSceneSwitchPending = false; ///< 場面の切り替えの予約が済むのを待っているか（その間は、どちらのボタンも押せない。置いた物が切り替えで消えるため。
                                             ///< 単位 ① のレビューの C12）
        bool m_hasAttachTarget = false;      ///< 階層で、骨の表を渡してある Animator を持つ物を選んでいるか（無ければ「選んだ物に付ける」を押せない）
        std::string m_attachTargetName;      ///< その物の名前（説明に出す。名前の無い物は空。D17）
        bool m_hasUnsavedSceneEdits = false; ///< 停止の間に、Debug で今の場面を変えたか（インスペクター・ギズモ・場面に置く・選んだ物に付ける）。立っていれば、
                                             ///< 場面を切り替える前に確かめる。再生と一時停止の間は false を渡す（□ でどのみち ▷ の時の場面に戻るため）。9 の段のレーン J）
        bool m_canSaveScene = false;         ///< 今の場面をそのまま保存できるか（名前のあるデータの Scene。確かめの窓の「保存して切り替える」を押せる。エンジン化の E2 ⑤）
    };

    /// @brief Debug のプロジェクトの窓（「プロジェクト###Project」。8c-3）。リポジトリの Assets と EngineAssets をフォルダの木で出し、選んだ物の詳細
    ///        （種類、大きさ、更新日時、写しの状態、読み込んであるか、文字のファイルの中身）を見せ、場所を開く・パスをコピー・読み直す・試しに読む・鳴らすができる。
    ///        Application が持つ。
    /// @note  ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。既定の配置では真ん中の下（ログと資産の窓とタブで並ぶ。DebugImGuiSystem::RegisterDefaultDock）。
    ///        起動のときから出す（× で閉じ、「デバッグ」の窓のチェックで出し直す。出しているかは保存しない）。
    ///        フォルダを調べるのは、窓が初めて見えたときと「更新」を押したときだけ（ScanProjectFolder。ファイルの見張りはしない。メインスレッド）。
    ///        ファイルを作る・名前を変える・消す・動かす・書き換えることはしない（FW12-SAV-002）。木の行は ptr_id の形で出す（名前に ## や % があっても、
    ///        ID と書式が壊れない）。木は元（リポジトリ）を出し、写し（実行ファイルの隣）があるかを詳細に出す。
    ///        Game の資産の根（Assets）の物は、AssetManager のキャッシュと照らし合わせ、読み込んである物の行に印を付け、詳細に持ち主の数と中身を出す
    ///        （シェーダーの元（.hlsl と .hlsli）は、VS と PS の組で読み、キャッシュの名前が組の名前なので照らし合わせず、資産の窓の表を見るように出す）。
    ///        「パスをコピー」は根からの相対パス（/ 区切り。Load* に書く形）で、.hlsl だけは ShaderDesc に書く形（Game の物は Assets/Shaders から、
    ///        Engine の物は EngineAssets/Shaders/<名前>）。木の行の ID は名前のハッシュ（「更新」で項目の番号がずれても、開閉の覚えが別の行へ移らない）。
    ///        読み込んであるテクスチャの縮小の絵は、資産の窓と同じく、そのフレームの Draw の後まで持つ（ReleaseShownTextures）。
    ///        Assets の Private の下の物には、そのパスをコミットする物に書かない注意を出す（FW12-AST-001）。
    ///        選んだファイルの操作（8c-3 の ④）:
    ///        - 読み直す: 読み込んであるテクスチャ（資産の窓と同じく AssetManager::RequestTextureReload。リポジトリの Assets から、描画の後に読み直す）。
    ///        - シェーダーを読み直す（F5）: .hlsl と .hlsli（F5 と同じく、使っているシェーダーを全部読み直す。1 本だけは読み直せない。窓は頼まれた印を持つだけで、
    ///          Application が ConsumeShaderReloadRequest で受けて RequestShaderReload を呼ぶ）。
    ///        - 試しに読む: Assets のまだ読んでいないテクスチャ・形のファイル・モーション・音（AssetManager::RequestPreload に 1 件を頼み、持ち手を持つ。形のファイルは
    ///          Model の頼み（形と、材質が使うテクスチャ。Material は作らない）。ゲームと同じく写し（実行ファイルの隣）を読むので、写しが無ければ押せない）。
    ///          持つのは選んでいる 1 件だけで、別の物を選ぶ・「手放す」・窓を閉じると手放す（ほかに使われていなければ、次の AssetManager::Update で解放される）。
    ///          場面には置かない。
    ///        - 場面に置く（9m7）: Assets の形のファイル（.obj・.pmx・.gltf・.glb・.fbx・.vrm）。窓は頼み（ProjectSceneAction）を持つだけで、Application が
    ///          ConsumeSceneAction で受けて、PlaceModelInScene で今の場面に置き、階層で選ぶ。写しが無い物と、場面が無い間（SetSceneContext）は押せない。
    ///        - 選んだ物に付ける（9m7）: Assets の、モーションとして読めるファイル（IsProjectMotionFile。.vmd、.fbx、.gltf、.glb、.vrma）。階層で、骨の表を渡してある Animator を
    ///          持つ物を選んでいる間だけ押せる（SetSceneContext の m_attachTargetName）。Application が AttachMotionToObject で付けて、ループで再生する。
    ///        - 鳴らす: 読み込んである音（資産の窓と同じく、窓が持つ 1 つの AudioPlayback で、効果音のバス。停止と一時停止の間（8c-2b）は押せない）。
    ///        文字として読める種類（IsProjectTextPreviewable）は、選んだときと「更新」のときに、先頭の kProjectTextPreviewBytes までを読み（ReadProjectTextPreview）、
    ///        読むだけの欄に出す（選んでコピーできる）。
    ///        利用者のフォルダ（設定とセーブ。8c-3 の ⑤）も根に出す（写しは無く、読むだけ。settings.json などの中身を文字の下見で読める）。
    ///        Game が AddSceneItem で並べた場面（C++ のクラス）は、ファイルの根の後ろに並び、選ぶと「この場面に切り替える」を出す（項目の m_switchTo を呼ぶだけ。
    ///        切り替えは次のフレームの頭で、停止の間も入る（8c-2b））。
    ///        開く（9 の段のレーン J。Unity のプロジェクトの窓の形）:
    ///        - ダブルクリック: コード・シェーダー・文字（ClassifyProjectOpenTarget が CodeEditor の物と、文字として読めるセーブの予備の .bak .broken）は既定のエディター、テクスチャ・音・形・モーション（Shell の物）は
    ///          OS の既定のアプリ、フォルダは開閉、場面の項目はその場面に切り替える。
    ///        - 右クリック（木の行と、詳しい欄の題名）: 開く、エディターで開く（見つけた Visual Studio の版・VS Code・メモ帳）、既定のエディターにする、
    ///          Windows のアプリで開く、シェーダーを読み直す、この場面に切り替える、エクスプローラーで場所を開く、パスをコピー、絶対パスをコピー。
    ///        - 既定のエディターは設定の名前（settings.json の debug.codeEditor。SetCodeEditorSetting）で決め、右クリックで替えると GetCodeEditorSetting が変わる
    ///          （Application が終わるときに保存する）。エディターを探す（FindCodeEditors。vswhere を走らせる）のは、初めて要ったときの 1 回だけ。
    ///        - 場面の切り替えは、SetSceneContext の m_hasUnsavedSceneEdits が立っていれば、確かめの窓（「切り替える」「やめる」）を出してから行う。
    ///        - Source の根の、場面の定義のファイル（項目の m_definitionPath と、拡張子の違う同じ名前のファイル）には印を付け、詳しい欄と右クリックに
    ///          「この場面に切り替える」を出す（ダブルクリックはコードとして開く）。
    ///        毎フレーム、LogPanel::Show の後、IGame::OnDebugGui の前に、Application が Show を呼ぶ（既定の配置を作った最初のフレームは、同じ場所で先に出した
    ///        窓のタブが前になるので、ログのタブが前に残る）。
    class ProjectPanel final {
    public:
        /// @brief 窓の ID（題名の ### の後ろ。imgui.ini の窓の名前と、既定の配置で窓を置くときの名前）。
        static constexpr const char* kWindowId = "Project";

        /// @brief 窓の題名（日本語は "プロジェクト###Project"、英語は "Project"）。
        [[nodiscard]] static const char* GetWindowTitle(DebugLanguage language);

        /// @param imGuiSystem  言語を読み、窓の既定の場所を登録する（借用。自分より長く生きる）
        /// @param assetManager キャッシュと照らし合わせ、試しに読む（借用。自分より長く生きる）
        /// @param audioSystem  試しの音を鳴らす（借用。自分より長く生きる。初期化に失敗した物でもよい。そのときは鳴らすボタンを押せない形で出す）
        /// @param roots        木に出す根（並べた順に出す）
        ProjectPanel(DebugImGuiSystem& imGuiSystem, AssetManager& assetManager, AudioSystem& audioSystem, std::vector<ProjectRootDesc> roots);
        ~ProjectPanel();
        ProjectPanel(const ProjectPanel&) = delete;
        ProjectPanel& operator=(const ProjectPanel&) = delete;

        /// @brief 窓を出す（窓が初めて見えたフレームに、フォルダを調べる）。
        void Show();

        /// @brief このフレームに縮小の絵を描いたテクスチャを手放す（Application が、Draw の後に呼ぶ。ImGuiPass が枡の GPU のハンドルを記録し終えた後）。
        void ReleaseShownTextures() { m_shownTextures.clear(); }

        /// @brief 窓を出すか（起動時は出す。× で閉じると false になる。保存しない）。隠すと、試しに読んだ物と試しの音を手放す。
        void SetEnabled(bool isEnabled);
        [[nodiscard]] bool IsEnabled() const { return m_isEnabled; }

        /// @brief 「シェーダーを読み直す（F5）」が押されたか（読むと消える。Application が Show の後に見て、RequestShaderReload を呼ぶ）。
        [[nodiscard]] bool ConsumeShaderReloadRequest() { return std::exchange(m_isShaderReloadRequested, false); }

        /// @brief 場面の今の様子を渡す（Application が毎フレーム、Show の前に呼ぶ。9m7）。
        void SetSceneContext(ProjectSceneContext context) { m_sceneContext = std::move(context); }

        /// @brief 「場面に置く」か「選んだ物に付ける」が押されたか（読むと消える。Application が Show の後に受けて、ScenePlacement の関数を呼ぶ。9m7）。
        [[nodiscard]] std::optional<ProjectSceneAction> ConsumeSceneAction() { return std::exchange(m_sceneAction, std::nullopt); }

        /// @brief Game の資産の Material の資産（<名前>.material.json）の行を左クリックで選んだか（読むと消える。同じ行を押し直しても立つ）。
        ///        Application が Show の後に受けて、インスペクターに出す（後に選んだ方を出す。Material の資産をインスペクターで直す M1）。
        /// @return Game の Assets からの相対パス（木の項目と同じ）
        [[nodiscard]] std::optional<std::filesystem::path> ConsumeMaterialSelected() { return std::exchange(m_materialSelected, std::nullopt); }

        /// @brief 次に木を調べ直した後に、Game の資産の根の relativePath（Assets からの相対）の行を選び、親のフォルダを開いて見える所へ送る（エディターが
        ///        作ったファイルを見せる。作った物の名前の C2）。見つからなければ何もしない。Material の資産なら、左クリックと同じくインスペクターに出す頼みも置く（M1）。
        void SelectGameAsset(const std::filesystem::path& relativePath);

        /// @brief 既定のエディターの設定の名前（settings.json の debug.codeEditor。"auto"、"visualstudio:<大きい版>"、"vscode"、"notepad"）を渡す（Application が作った後に呼ぶ）。
        void SetCodeEditorSetting(std::string setting) { m_codeEditorSetting = std::move(setting); }

        /// @brief 既定のエディターの設定の名前（右クリックの「既定のエディターにする」で変わる。Application が settings.json に書く）。
        [[nodiscard]] const std::string& GetCodeEditorSetting() const { return m_codeEditorSetting; }

        /// @brief 「場面（C++ のクラス）」の項目を足す（Game が IGame::OnInitialize で呼ぶ。並べた順に出す。Scene のファイルの項目より前に入れる）。
        void AddSceneItem(ProjectSceneItem item);

        /// @brief Scene のファイル（Assets/Scenes/ の .scene.json）の項目の「この場面に切り替える」で呼ぶ口を置く（Application が作った後に呼ぶ。エンジン化の E2 ④）。
        /// @param openSceneFile Assets からの相対パスを受けて切り替えを予約する（RequestSceneFile）
        /// @param canSwitch     押せるか（切り替えの予約が残っている間は false）
        void SetSceneFileOpener(std::function<void(const std::filesystem::path&)> openSceneFile, std::function<bool()> canSwitch);

        /// @brief Scene のファイルの操作の口を置く（確かめの窓の「保存して切り替える」と、右クリックの「作る → Scene」。エンジン化の E2 ⑤）。
        /// @param saveCurrentScene 今の場面を保存する（保存できたら true）
        /// @param createSceneFile  名前を打って Scene のファイルを作る
        void SetSceneFileActions(std::function<bool()> saveCurrentScene, std::function<void()> createSceneFile);

        /// @brief 保存していない Material の資産（Assets からの相対パス）を置く。木の行の名前の後ろに「 *」を出す（Application が 1 秒ごとに置く。M3。計画の問 6 の A）。
        void SetUnsavedMaterialAssets(const std::vector<std::filesystem::path>& paths);

        /// @brief 「作る → Material」の口を置く（Application が作った後に呼ぶ。作った物の名前の C3）。
        /// @param createMaterialFile 名前を打って Material の資産を作る
        /// @param canCreate          押せるか（停止の間で、書ける時）
        void SetMaterialCreator(std::function<void()> createMaterialFile, std::function<bool()> canCreate) {
            m_createMaterialFile = std::move(createMaterialFile);
            m_canCreateMaterialFile = std::move(canCreate);
        }

        /// @brief 「作る → C++ の Component」の口を置く（Application が作った後に呼ぶ。作った物の名前の C4）。
        /// @param createComponentFile 名前を打って、雛形の .cpp を書き、Game の .vcxproj に足す
        /// @param canCreate           押せるか（書く場所とプロジェクトのファイルがある時）
        void SetComponentCreator(std::function<void()> createComponentFile, std::function<bool()> canCreate) {
            m_createComponentFile = std::move(createComponentFile);
            m_canCreateComponentFile = std::move(canCreate);
        }

        /// @brief ファイルを既定のコードのエディターで開く（作った C++ の Component を開く。エディターが見つからなければ Warn を出して開かない。C4）。
        void OpenInDefaultCodeEditor(const std::filesystem::path& file);

        /// @brief Game の資産の .prefab.json のダブルクリックで、プレハブの編集の場面を開く口を置く（エンジン化の E2 ⑥）。
        void SetPrefabOpener(std::function<void(const std::filesystem::path&)> openPrefab) { m_openPrefab = std::move(openPrefab); }

        /// @brief 次に窓を出すときに、フォルダを調べ直す（エディターがファイルを書いた後。ファイルの見張りはしないため。エンジン化の E2 ⑥）。
        void RequestRescan() { m_hasScanned = false; }

        /// @brief 窓を出して前に出し、Game の資産の Scenes のフォルダを選んで見せる（ファイル > 開く。エンジン化の E2 ⑤）。
        void RevealScenesFolder();

        /// @brief 試しの音を止める（鳴らしていなければ何もしない）。Game の窓の最大表示に入るフレームに、Application が呼ぶ（窓を出さない間は、止める印を押せないため）。
        void StopPreviewSound() { StopPreview(); }

        /// @brief 「場面（C++ のクラス）」の項目を全部消す（Game が IGame::OnFinalize で、項目の関数が借りている物を手放す前に呼ぶ）。
        void ClearSceneItems();

    private:
        /// @brief 根 1 つの、調べた木と、絞り込みの後に出す印。
        struct Root {
            ProjectRootDesc m_desc;
            ProjectFileTree m_tree;
            std::vector<bool> m_visible; ///< 絞り込みの後に出す項目（m_tree.m_entries と同じ数）
        };

        /// @brief 選んでいる項目（根の番号と、木の中の番号）。
        struct Selection {
            std::size_t m_root = 0;
            std::size_t m_entry = 0;
        };

        /// @brief 試しに読んだ物（選んでいる 1 件だけ。根の番号と相対パスで、選んでいる物と比べる）。
        struct TryLoad {
            std::size_t m_root = 0;
            std::filesystem::path m_relativePath; ///< 根からの相対パス（木の項目と同じ）
            PreloadHandle m_handle;               ///< 読んだ資産を強く持つ（手放すと、ほかに使われていない物は次の AssetManager::Update で解放される）
        };

        /// @brief 文字の下見（選んでいる 1 件だけ。選んだときと「更新」のときに読む）。
        struct TextPreview {
            std::size_t m_root = 0;
            std::filesystem::path m_relativePath; ///< 根からの相対パス（木の項目と同じ）
            ProjectTextPreview m_preview;
        };

        /// @brief キャッシュの鍵（TryMakeAssetKey の鍵のパスの文字）から、CollectCacheEntries の番号への表（このフレームの物）。
        using CacheIndex = std::unordered_map<std::filesystem::path::string_type, std::size_t>;

        /// @brief 全部の根を調べ直す（選んでいた物は、同じ相対パスの物を選び直す。文字の下見は次に出すときに読み直す）。
        void Rescan();

        /// @brief 絞り込みの欄が変わっていれば（force なら必ず）、全部の根に当て直す。
        void ApplyFilter(bool force);

        /// @brief 上の段（絞り込みの欄、「更新」、打ち切りの注意）を出す。
        void ShowToolbar(DebugLanguage language);

        /// @brief 木の項目 1 つと、開いていればその子を出す。
        void ShowTreeNode(std::size_t rootIndex, std::size_t entryIndex, const std::vector<AssetCacheEntry>& cacheEntries, const CacheIndex& cacheIndex,
            DebugLanguage language);

        /// @brief 選んだ物の詳細を出す。
        void ShowDetails(const std::vector<AssetCacheEntry>& cacheEntries, const CacheIndex& cacheIndex, DebugLanguage language);

        /// @brief 写しの状態の行を出す（ファイルで、写しのフォルダを渡された根だけ）。
        void ShowCopyState(const Root& root, const ProjectFileEntry& entry, DebugLanguage language) const;

        /// @brief キャッシュの状態の行と中身を出す（Game の資産の根のファイルだけ。テクスチャは縮小の絵も）。
        void ShowCacheState(const AssetCacheEntry* cacheEntry, DebugLanguage language);

        /// @brief 選んだファイルの操作のボタン（読み直す、シェーダーを読み直す、試しに読む・手放す、鳴らす・止める）を「パスをコピー」の右に並べ、
        ///        試しに読んだ物の状態をその下に出す。
        void ShowActions(const Root& root, const ProjectFileEntry& entry, const AssetCacheEntry* cacheEntry, DebugLanguage language);

        /// @brief 文字の下見を出す（選んだ物をまだ読んでいなければ読む）。
        void ShowTextPreview(const Root& root, const ProjectFileEntry& entry, DebugLanguage language);

        /// @brief 木の「場面（C++ のクラス）」の根と項目を出す（絞り込みの間は、名前が当たった項目だけ。当たる物が無ければ根も出さない）。
        void ShowSceneRoot(DebugLanguage language);

        /// @brief 選んだ場面の項目の詳細と「この場面に切り替える」を出す。
        void ShowSceneDetails(DebugLanguage language);

        /// @brief 木の行のダブルクリックと右クリックを受ける（直前の項目が、その行の TreeNodeEx）。
        void HandleTreeItemInput(std::size_t rootIndex, std::size_t entryIndex, DebugLanguage language);

        /// @brief 「作る >」のメニューを出す（Game の資産の根の行の右クリックと、木の何も無い所の右クリックの両方。BeginPopup の中で呼ぶ。作った物の名前の C2）。
        void ShowCreateMenu(DebugLanguage language);

        /// @brief 木の何も無い所の右クリックのメニュー（Game の資産の根の操作: 作る・更新・エクスプローラーで開く。木の枠の中で呼ぶ。作った物の名前の C2）。
        void ShowTreeBackgroundMenu(DebugLanguage language);

        /// @brief SelectGameAsset の頼みを、調べ直した木に当てる（窓の Begin の中で、調べ直しの後に呼ぶ）。
        void ApplyPendingAssetSelect();

        /// @brief ファイルかフォルダの右クリックのメニューの中身を出す（BeginPopup の中で呼ぶ）。
        void ShowFileContextMenu(std::size_t rootIndex, std::size_t entryIndex, DebugLanguage language);

        /// @brief ダブルクリックで開く（コードはエディター、資産は OS の既定のアプリ。開かない種類は何もしない）。
        void OpenEntry(const Root& root, const ProjectFileEntry& entry);

        /// @brief 見つけたエディターの一覧（初めて呼んだときに FindCodeEditors で探し、覚える）。
        [[nodiscard]] const std::vector<CodeEditor>& GetCodeEditors();

        /// @brief 既定のエディターの番号（設定の名前が一覧に無ければ、1 回だけ Warn を出して 0 番。エディターが 1 つも無ければ空）。
        [[nodiscard]] std::optional<std::size_t> ResolveDefaultCodeEditor();

        /// @brief ファイルを、番号のエディターで開く（無い番号なら何もしない）。
        void OpenInCodeEditor(std::size_t editorIndex, const std::filesystem::path& file);

        /// @brief Source の根のファイルが、場面の定義のファイルなら、その項目の番号（拡張子を除いたパスで比べる）。
        [[nodiscard]] std::optional<std::size_t> FindSceneItemForFile(const Root& root, const ProjectFileEntry& entry) const;

        /// @brief 場面の定義のファイルの絶対パス（Source の根の親をリポジトリとする。Source の根が無ければ空）。
        [[nodiscard]] std::filesystem::path MakeSceneDefinitionPath(const ProjectSceneItem& item) const;

        /// @brief 場面への切り替えを頼む（切り替えられないなら何もしない。変えた印が立っていれば、確かめの窓を出す）。
        void RequestSceneSwitch(std::size_t itemIndex);

        /// @brief 場面の切り替えの確かめの窓を出す（窓の Begin の中で、毎フレーム呼ぶ）。
        void ShowSceneSwitchConfirm(DebugLanguage language);

        /// @brief 項目に当たるキャッシュの項目（Game の資産の根のファイルで、キャッシュにあれば。無ければ nullptr）。
        [[nodiscard]] const AssetCacheEntry* FindCacheEntry(const Root& root, const ProjectFileEntry& entry, const std::vector<AssetCacheEntry>& cacheEntries,
            const CacheIndex& cacheIndex) const;

        /// @brief 根の番号と相対パスが、選んでいる項目と同じか。
        [[nodiscard]] bool IsSelected(std::size_t rootIndex, const std::filesystem::path& relativePath) const;

        /// @brief 試しに読んだ物を手放す。
        void ReleaseTryLoad() { m_tryLoad.reset(); }

        /// @brief 試しの音を止める（声と、音の持ち主の 1 つを手放す）。
        void StopPreview();

        const DebugImGuiSystem* m_imGuiSystem = nullptr;                ///< 借用（言語）
        AssetManager* m_assetManager = nullptr;                         ///< 借用（キャッシュ、読み直し、試しに読む）
        AudioSystem* m_audioSystem = nullptr;                           ///< 借用（試しの音）
        std::vector<Root> m_roots;                                      ///< 根（並べた順に出す）
        std::optional<Selection> m_selection;                           ///< 選んでいる項目（無ければ空）
        std::array<char, 128> m_filter{};                               ///< 名前の絞り込み（英字の大文字と小文字は区別しない。空なら全部）
        std::string m_appliedFilter;                                    ///< 木に当てている絞り込み（欄が変わったら当て直す）
        std::vector<std::shared_ptr<Texture>> m_shownTextures;          ///< このフレームに縮小を描いたテクスチャ（ReleaseShownTextures まで持つ）
        std::optional<TryLoad> m_tryLoad;                               ///< 試しに読んだ物（無ければ空）
        std::optional<TextPreview> m_textPreview;                       ///< 文字の下見（無ければ空）
        AudioPlayback m_preview;                                        ///< 試しの音の声（1 つ。鳴らすと前の試しは止まる）
        std::size_t m_previewRoot = 0;                                  ///< 試しの音の根の番号
        std::filesystem::path m_previewPath;                            ///< 試しの音の相対パス（選んでいる物と比べる）
        /// @brief Scene のファイルの項目を、Game の資産の根の Scenes/ の .scene.json から作り直す（Rescan の後と、口を置いたとき。エンジン化の E2 ④）。
        void RebuildSceneFileItems();

        std::vector<ProjectSceneItem> m_sceneItems;                     ///< 場面の項目（Game が並べた C++ のクラスの順、その後に Scene のファイルの名前の順）
        std::function<void(const std::filesystem::path&)> m_openSceneFile; ///< Scene のファイルの項目で切り替える口（SetSceneFileOpener。エンジン化の E2 ④）
        std::function<bool()> m_canOpenSceneFile;                      ///< その口を押せるか
        std::function<bool()> m_saveCurrentScene;                      ///< 今の場面を保存する口（SetSceneFileActions。エンジン化の E2 ⑤）
        std::function<void()> m_createSceneFile;                       ///< 「作る → Scene」の口
        std::function<void()> m_createMaterialFile;                    ///< 「作る → Material」の口（SetMaterialCreator。C3）
        std::function<bool()> m_canCreateMaterialFile;                 ///< その口を押せるか
        std::function<void()> m_createComponentFile;                   ///< 「作る → C++ の Component」の口（SetComponentCreator。C4）
        std::function<bool()> m_canCreateComponentFile;                ///< その口を押せるか
        std::vector<std::filesystem::path::string_type> m_unsavedMaterialKeys; ///< 保存していない Material の資産の鍵（SetUnsavedMaterialAssets。M3）
        std::function<void(const std::filesystem::path&)> m_openPrefab; ///< プレハブの編集の場面を開く口（SetPrefabOpener。エンジン化の E2 ⑥）
        bool m_isRevealScenesPending = false;                          ///< 次に出すときに、窓を前に出して Scenes のフォルダを選ぶ（RevealScenesFolder）
        std::optional<Selection> m_revealEntry;                        ///< 1 回だけ開いて見せるフォルダ（RevealScenesFolder）
        std::optional<std::filesystem::path> m_pendingAssetSelect;     ///< 次に調べ直した後に選ぶ、Game の資産の相対パス（SelectGameAsset。C2）
        std::size_t m_revealFileRoot = 0;                              ///< 1 回だけ見せる行の根の番号（SelectGameAsset）
        std::vector<std::size_t> m_revealFileAncestors;                ///< その行の先祖のフォルダ（出すときに 1 回だけ開く）
        std::optional<std::size_t> m_revealFileEntry;                  ///< 1 回だけ見える所へ送る行
        std::optional<std::size_t> m_selectedSceneItem;                 ///< 選んでいる場面の項目の番号（ファイルかフォルダを選んでいる間は空）
        bool m_isEnabled = true;                                        ///< 窓を出すか（起動時は出す）
        bool m_hasScanned = false;                                      ///< フォルダを調べたか（窓が初めて見えたときに調べる）
        bool m_isShaderReloadRequested = false;                         ///< 「シェーダーを読み直す（F5）」が押された（ConsumeShaderReloadRequest で消える）
        ProjectSceneContext m_sceneContext;                             ///< 場面の今の様子（Application が毎フレーム渡す。9m7）
        std::optional<ProjectSceneAction> m_sceneAction;                ///< 押された、場面への操作（ConsumeSceneAction で消える。9m7）
        std::optional<std::filesystem::path> m_materialSelected;        ///< 左クリックで選んだ Material の資産（ConsumeMaterialSelected で消える。M1）
        PlacementShader m_placementShader = PlacementShader::Automatic; ///< 「場面に置く」の隣の選びの値（窓を閉じても、アプリを閉じるまで残る）
        std::optional<std::vector<CodeEditor>> m_codeEditors;           ///< 見つけたエディター（初めて要ったときに探す。レーン J）
        std::string m_codeEditorSetting = std::string(kCodeEditorAuto); ///< 既定のエディターの設定の名前（settings.json の debug.codeEditor）
        bool m_hasWarnedCodeEditorSetting = false;                      ///< 知らない設定の名前の Warn を出したか（1 回だけ出す）
        std::optional<std::size_t> m_pendingSceneSwitch;                ///< 確かめの窓で待っている、切り替える場面の項目の番号
        bool m_shouldOpenSceneSwitchConfirm = false;                    ///< 次に確かめの窓を開く（OpenPopup は窓の中で呼ぶ）
    };
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
