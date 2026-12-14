#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Engine/Scene/Reflection/FieldJson.h"
#include "Engine/Scene/Reflection/FieldReferences.h"
#include "Engine/Utility/Json.h"

namespace Engine {
    class AssetManager;
    class Material;

    /// @brief Material の資産のファイル（Assets/Materials/<名前>.material.json）の包みの形式の名前と版（エンジン化の E2 ③）。
    inline constexpr std::string_view kMaterialFileFormat = "fw12_material";
    inline constexpr std::int64_t kMaterialFileVersion = 1;

    /// @brief Material の値を、欄の表（GetMaterialFields）でファイルの形の JSON（オブジェクト）にする。
    /// @param resolver シェーダーとテクスチャの参照の口（無ければ null と書く）
    [[nodiscard]] JsonValue WriteMaterialFields(const Material& material, IFieldReferenceResolver* resolver);

    /// @brief ファイルの形の JSON（欄のオブジェクト）から Material を作る（Scene のファイルの "materials" の 1 つと、.material.json の "data"）。
    /// @param context  ログの文に付ける名前
    /// @param outReport 入れなかった欄の Warn（null なら書かない）
    /// @return 作った Material（シェーダーの欄が無いか読めなければ、標準の Lit で作る。Lit も無ければ Error を出して nullptr）
    /// @note  シェーダーを先に読んで Material を作り、残りの欄を表の順に入れる。範囲の外と形の違う参照は Warn にして既定の値のままにする。
    [[nodiscard]] std::shared_ptr<Material> CreateMaterialFromFields(const JsonValue& fields, IFieldReferenceResolver& resolver, std::string_view context,
        FieldReadReport* outReport = nullptr);

    /// @brief Material を .material.json の形（"format"・"version"・"data"）の JSON にする（ファイルに書くのは E2 ⑤ の保存の操作）。
    [[nodiscard]] JsonValue WriteMaterialAssetJson(const Material& material, IFieldReferenceResolver* resolver);

    /// @brief .material.json の形の JSON から Material を作る（包みが違えば Error を出して nullptr）。
    /// @param source ログの文に付けるファイルの名前
    [[nodiscard]] std::shared_ptr<Material> ReadMaterialAssetJson(const JsonValue& json, IFieldReferenceResolver& resolver, std::string_view source);

    /// @brief 資産だけを AssetManager と行き来させる参照の口（.material.json を読むとき。物の参照は無し）。
    class AssetFieldReferences final : public IFieldReferenceResolver {
    public:
        /// @param assets 資産を引く AssetManager（この口より長く生きる）
        explicit AssetFieldReferences(AssetManager& assets) : m_assets(&assets) {}

        [[nodiscard]] JsonValue WriteAssetReference(AssetKind kind, const std::shared_ptr<const void>& asset) override;
        [[nodiscard]] std::shared_ptr<const void> ReadAssetReference(AssetKind kind, const JsonValue& reference) override;
        [[nodiscard]] JsonValue WriteObjectReference(GameObjectHandle) override { return JsonValue(nullptr); }
        [[nodiscard]] std::optional<GameObjectHandle> ReadObjectReference(const JsonValue&) override { return std::nullopt; }

    private:
        AssetManager* m_assets = nullptr;
    };

    /// @brief AssetManager::LoadMaterial が使う、.material.json の読み手を置く（Application が初期化で呼ぶ。Graphics の層は欄の表を知らないため）。
    void InstallMaterialFileReader(AssetManager& assets);

#if ENGINE_DEBUG_TOOLS
    /// @brief 新しく読めた Material の資産を知らせる関数（Assets からの相対パス、読んだ JSON、作った物。主のスレッドで呼ぶ）。
    /// @note  LoadMaterial が物を表に入れて返すより前に呼ぶ（まだ表には入っていない）。中で資産を読まない・表を変えない・Material の値を変えない・ファイルに書かない。
    using MaterialFileReadObserver = std::function<void(const std::filesystem::path& relativePath, const JsonValue& json, const std::shared_ptr<Material>& material)>;

    /// @brief 読めた時に onRead も呼ぶ読み手を置く（エディターだけ。AssetManager::Finalize が外すので、onRead がつかむ物はそれより長く生きる）。
    void InstallMaterialFileReader(AssetManager& assets, MaterialFileReadObserver onRead);

    /// @brief ▷ の時の Material の資産の値（編集の値だけ）を覚え、□ で戻して比べる（エディターだけ）。
    /// @note  値は Material を丸ごと写して持つ（JSON から欄ごとに入れると、苔の始まりと終わりのように組で確かめる値が、途中で断られる）。
    ///        部品が描く間だけ書く値は写らない（Material の写しの決まり）。テクスチャは写しから外し、参照（JSON）だけを覚える。
    ///        ただし、ファイルに書けない参照（コードで作ったテクスチャなど。JSON では null になる）がある資産だけは、写しのテクスチャも持つ。
    ///        戻せたと言えるのは、比べた時点まで（その後の OnStart などが変えた値は守れない）。同じ物を指すテクスチャとシェーダーの中身は比べない。
    ///        戻せなかった資産の写しは、ユーザーが値を選ぶまで持ち、自動では戻し直さない（R5 の段 3）。次の ▷ でも ▷ の値として覚え直さず、停止の間の値だけを写して □ で戻す。
    ///        ▷ の後に読んだ資産と、名前を付けて保存した資産は、その時の値に戻す。元のファイルと写しの比べは、その時点だけの物。
    ///        写しを持つことも、名前を付けて保存したことも、その資産を普段の保存で書いてよいことを意味しない。Material のファイルには何も書かない。
    ///        主のスレッドだけで使い、AssetManager より先に壊す。
    class MaterialPlaySnapshot final {
    public:
        /// @brief 元（正本）のファイルの文字を読む関数（無いか読めなければ std::nullopt）。
        using SourceReader = std::function<std::optional<std::string>(const std::filesystem::path& relativePath)>;

        /// @brief 覚えた値と、元のファイルの比べ。
        enum class SourceState : std::uint8_t {
            Same,      ///< 同じ（空白や改行だけの違いは、同じとする）
            Different, ///< 違う（保存していない変更か、欄の順番や足りない欄だけの違い）
            Unknown,   ///< 分からない（無い、読めない、形が違う）
        };

        /// @brief ファイルに書けない参照（中身があるのに、JSON では null になる物）。
        struct UnresolvedReference final {
            std::string m_fieldName;       ///< 欄の名前
            const void* m_asset = nullptr; ///< 指す物（比べるだけで、読まない）
            bool operator==(const UnresolvedReference&) const = default;
        };

        /// @brief 1 つの資産の、覚えた値。
        struct Entry final {
            std::filesystem::path m_path;                    ///< Assets からの相対パス
            std::filesystem::path m_key;                     ///< AssetManager の表と同じ鍵（大文字と小文字の違いを同じにする）
            JsonValue m_json;                                ///< .material.json の形
            std::string m_text;                              ///< m_json を保存と同じ形の文字にした物（比べるのに使う）
            std::vector<UnresolvedReference> m_unresolved;   ///< ファイルに書けない参照（あれば、m_values がテクスチャも持つ）
            std::optional<std::string> m_sourceText;         ///< 元のファイルの文字（無いか読めなければ空）
            SourceState m_sourceState = SourceState::Unknown;
            bool m_copyDiffers = false;                      ///< ▷ の時に、元と exe の隣の写しが違った（どちらを読んだか分からない。R4）
            std::shared_ptr<const Material> m_values;        ///< 値の写し（描かない。シェーダーも持つ）
            std::weak_ptr<Material> m_material;              ///< 覚えた時の物
            std::shared_ptr<Material> m_unsavedMaterial;     ///< 元のファイルと同じと言えない時だけ持つ（前の Scene と一緒に消えないように）
        };

        /// @brief 戻せない訳。
        enum class FailureReason : std::uint8_t {
            NoSnapshot,    ///< ▷ の時の写しが無い（▷ の後に読んだ物か、▷ の間に 1 つも覚えられなかった時に生きていた物）
            ObjectMoved,   ///< ▷ の時の物が、別のパスに移ったか、同じパスの別の物と一緒に生きている（触らない）
            CannotRebuild, ///< 写しと参照から、▷ の時と同じ値を作れない（テクスチャを読めないなど。今の物は変えない）
            Mismatch,      ///< 代入した後の値が、▷ の時と違う
            SavedDuringPlay,       ///< ▷ の時の未保存の編集と違う値を、再生中に保存した（どちらにも自動では替えない）
            FileChangedDuringPlay, ///< ▷ の後に 2 回読み、値が違ったか、2 回目は元のファイルと比べられなかった（ファイルが変わったおそれ。自動では戻さない）
            FileChangedOutside,    ///< 再生の間に外でファイルが変わった・消えた・壊れたか、▷ の時に元と写しが違った（未保存の編集があれば両方残す。R4）
        };

        /// @brief 戻せない物。
        struct Failure final {
            std::filesystem::path m_path;
            std::filesystem::path m_key;
            FailureReason m_reason = FailureReason::NoSnapshot;
            std::optional<Entry> m_entry; ///< ▷ の時の写し（FileChangedDuringPlay なら、最初に読んだ時の写し。NoSnapshot なら無く、戻し直す道も無い）
            std::optional<Entry> m_savedEntry;  ///< 保存した時の写し（SavedDuringPlay だけ）
            std::weak_ptr<Material> m_material; ///< 戻せない物になった時に生きていた物（別の名前で保存しても、正しい値にしないため）
            std::optional<Entry> m_stoppedEntry; ///< 停止の間の値（今の値）の写し。取り直しの時と □ の終わりに替える。物は強く持たない（R5 の段 3）
        };

        /// @brief 戻せない物を解く時に選ぶ値（R5 の段 3。残っている物だけを出す）。
        enum class ResolveChoice : std::uint8_t {
            PlayStart,       ///< ▷ の時の値（FileChangedDuringPlay なら最初に読んだ値）。今の物に作り直せる時だけ
            SavedDuringPlay, ///< 再生中に保存した値
            Current,         ///< 今の値（今の物が無ければ、停止の間の値の写し）
            File,            ///< 元のファイルの値（ファイルには触らない）
        };
        /// @brief 選んだ結果。
        enum class ResolveResult : std::uint8_t {
            Resolved,        ///< 今の物に入れて合った（か、今の値のまま）。戻せない物から外した
            MovedToKeptEdits, ///< 今の物が無いので、選んだ値を残った編集に移した（場面を開いて「使う」で入れる）
            NotOffered,      ///< 今は選べない値（範囲の外も）
            CannotApply,     ///< 入れた後の値が合わなかった（今の物は元に戻し、印も写しも残す）
        };

        /// @param assets     覚える資産の持ち主（この部品より長く生きる）
        /// @param readSource 元のファイルの文字を読む関数
        /// @param readCopy   exe の隣の写しの文字を読む関数（省ける。元と写しが同じフォルダなら渡さない。R4）
        MaterialPlaySnapshot(AssetManager& assets, SourceReader readSource, SourceReader readCopy = {});
        ~MaterialPlaySnapshot();
        MaterialPlaySnapshot(const MaterialPlaySnapshot&) = delete;
        MaterialPlaySnapshot& operator=(const MaterialPlaySnapshot&) = delete;

        /// @brief 生きている Material の資産を覚える（前の ▷ の物は捨てる）。▷ の写しの Scene を作った後、その Scene の更新の前に呼ぶ。
        /// @param isStopped 停止に戻っているか（待っていた写しが、停止の後に取れた時。▷ の値ではないので、覚えず、前の ▷ の物も捨てる）
        /// @note  戻せない物は ▷ の値として覚え直さず、停止の間の値だけを写す。未保存の物は、ここで手放せるかを見る。
        void Capture(bool isStopped);

        /// @brief ▷ の後に新しく読んだ物を覚える（MaterialFileReadObserver から呼ぶ。物はまだ AssetManager の表に無い）。
        /// @note  読んだ JSON が元のファイルと違うか、元を読めなければ、その ▷ では覚えない（後で読めても、覚え直さない）。
        ///        ▷ の時に覚えた物と、戻せない物は変えない。覚えた後から FinishRestore までの間だけ受ける。
        void OnMaterialRead(const std::filesystem::path& path, const JsonValue& json, const std::shared_ptr<Material>& material);

        /// @brief 「Material を資産として保存」で、書けて AssetManager に入った後の値を覚える。
        /// @note  ▷ の時の未保存の編集と違えば、両方の写しを持つ戻せない物にする。元々戻せない物は、別の名前で保存しても正しい値にしない。
        void OnMaterialSavedAsAsset(const std::filesystem::path& path, const std::shared_ptr<Material>& material);

        /// @brief □ の 1 回目。前の Scene を下ろす前に、覚えた値に戻す（写しの Scene の読み込みが、再生中の値を使わないように）。
        /// @note  1 つも覚えていなければ、その時に生きている資産を全部、写しの無い戻せない物にする（値には触らない）。
        void RestoreBeforeReset();

        /// @brief □ の 2 回目。写しの Scene を読んだすぐ後（更新の前）に、もう一度戻して比べる。
        /// @note  戻せた資産の写しは手放し、戻せなかった資産の写しは持つ。前の □ からの戻せない物は、停止の間の値に戻すだけで、印は外さない（選ぶまで替えない）。
        ///        未保存の物は、ここで手放せるかを見る。RestoreBeforeReset と同じフレームに呼ぶ。
        void FinishRestore();

        /// @brief 全部（戻せない物と未保存の物、残った編集も）手放す（終わる時。持っていた編集は残らない）。
        void Clear();

        /// @brief □ の後に残した、未保存の編集（V3）。物は強く持たず、値の写しと元の鍵だけを持つ。
        /// @note  物（m_entry.m_material）が生きている間は、その物を使う場面の物として普段の保存で書かれる（前からの形）。
        ///        物が消えた後は「残った編集」で、表に無いので普段の保存では書かれない。読み直した物には、自動では当てない。
        struct KeptEdit final {
            Entry m_entry; ///< 写し（m_unsavedMaterial は持たない。m_sourceText は、写しを取った時の元のファイルの文字）
        };

        /// @brief 残った編集を使った結果。
        enum class ApplyResult : std::uint8_t {
            Applied,       ///< 今の物に写しの値を入れた（一覧から外れ、その物の編集として持ち直す）
            NotInUse,      ///< その資産を使う物が無い（場面で使うと使える）
            StillAttached, ///< 写しを取った物がまだ生きている（使うまでもない）
            SourceChanged, ///< 元のファイルが、写しを取った時と違う（自動では当てない）
            CannotRebuild, ///< 写しと参照から値を作れない、か、入れた後の値が写しと違う（今の物は変えない、か、元に戻す）
        };

        /// @brief 残した編集の写しを、今の値で取り直す（場面を替える前・普段の保存の後・▷ の前に呼ぶ）。
        /// @note  物が生きていて、その鍵の物のままなら写しを取り直す。元のファイルと同じになった物と、別のパスへ移った物は外す。
        ///        物が消えた物（残った編集）は変えない。
        void RefreshKeptEdits();

        /// @brief 残った編集（物が消えた物）を、今その鍵を使う物に入れる。
        [[nodiscard]] ApplyResult ApplyKeptEdit(std::size_t index);

        /// @brief 残した編集を捨てる（確かめは呼ぶ側）。範囲の外なら何もしない。
        void DiscardKeptEdit(std::size_t index);

        /// @brief 残した編集の物が消えているか（一覧に出す物か）。
        [[nodiscard]] static bool IsDetached(const KeptEdit& edit) { return edit.m_entry.m_material.expired(); }

        /// @brief 物が消えた、残った編集の数（閉じる時の確かめに使う）。
        [[nodiscard]] std::size_t CountDetachedEdits() const;

        /// @brief ▷ の時に元のファイルと同じと言えなかった（未保存の編集があった）資産のパス（再生の間の閉じる確かめに使う。□ の後は空。R7）。
        [[nodiscard]] std::vector<std::filesystem::path> CollectEditedAtPlayStart() const;

        /// @brief 物が生きていて、その鍵の物のままの残した編集（場面などが使う物）。切り替えの確かめに出す。
        struct AttachedEdit final {
            std::filesystem::path m_path;
            std::weak_ptr<Material> m_material;
        };
        [[nodiscard]] std::vector<AttachedEdit> CollectAttachedEdits() const;

        /// @brief 渡した物だった残した編集のうち、物が消えた物だけを捨てる（場面を切り替えた後に呼ぶ。まだ生きている物は残す）。
        void DiscardDetachedEditsOf(const std::vector<std::weak_ptr<Material>>& materials);

        /// @brief 残した編集の元のファイルと、写しを取った時の元のファイルの比べ。
        enum class KeptSourceState : std::uint8_t {
            Same,    ///< 写しを取った時と同じ
            Changed, ///< 変わった（自動では当てない）
            Missing, ///< 無いか、読めない
        };
        /// @brief 元のファイルを読んで比べる（毎フレームは呼ばない）。範囲の外なら Missing。
        [[nodiscard]] KeptSourceState CheckKeptEditSource(std::size_t index) const;

        /// @brief その残した編集の鍵を、今使う物があるか（使うと ApplyKeptEdit できる）。
        [[nodiscard]] bool IsKeptEditInUse(std::size_t index) const;

        /// @brief 戻せない物で、今選べる値（写しを作り直し、元のファイルを読むので、毎フレームは呼ばない）。範囲の外なら空。
        [[nodiscard]] std::vector<ResolveChoice> GetResolveChoices(std::size_t index) const;

        /// @brief 戻せない物の値を選んで解く（停止の間だけ呼ぶ。選べない値なら NotOffered）。
        [[nodiscard]] ResolveResult ResolveFailure(std::size_t index, ResolveChoice choice);

        /// @brief その戻せない物の鍵を、今使う物があるか（あれば、解くまで場面の保存を止める）。
        [[nodiscard]] bool IsFailureInUse(std::size_t index) const;

        /// @brief 今使う物がある戻せない物の数（1 つ以上なら、場面の保存を止める。M2 の A）。
        [[nodiscard]] std::size_t CountBlockingFailures() const;

        [[nodiscard]] const std::vector<Entry>& GetEntries() const { return m_entries; }
        [[nodiscard]] const std::vector<Failure>& GetFailures() const { return m_failures; }
        [[nodiscard]] const std::vector<KeptEdit>& GetKeptEdits() const { return m_keptEdits; }

    private:
        /// @brief ▷ の時に、元のファイルと同じと言えなかったか（未保存の編集か、ファイルに書けない参照があった）。
        [[nodiscard]] static bool HadEditsAtPlayStart(const Entry& entry);

        /// @brief □ の後も持つ、未保存の物。
        struct UnsavedMaterial final {
            std::filesystem::path m_path;
            std::filesystem::path m_key;
            std::shared_ptr<Material> m_material;
        };

        /// @brief 今の値から、1 つの資産の分を作る。
        [[nodiscard]] Entry MakeEntry(const std::filesystem::path& path, const std::shared_ptr<Material>& material) const;

        /// @brief 今の表で、その鍵の生きている物（無ければ nullptr）。
        [[nodiscard]] std::shared_ptr<Material> FindLiveMaterial(const std::filesystem::path& key) const;

        /// @brief 編集の値・ファイルに書けない参照・シェーダーの指す物が、写しと同じか（番号と、部品が描く間だけ書く値は見ない）。
        [[nodiscard]] bool IsSameAsEntry(const Entry& entry, const Material& material) const;

        /// @brief 写しから、▷ の時の値の Material を作る（参照に直せるテクスチャは、ここで読み直す。読めない欄は空のまま）。
        [[nodiscard]] std::shared_ptr<Material> BuildMaterial(const Entry& entry) const;

        /// @brief 1 つの資産を写しの値に戻して比べる（できなければ、その訳。今の物は、代入するまで変えない）。
        [[nodiscard]] std::optional<FailureReason> RestoreEntry(const Entry& entry) const;

        /// @brief 2 つの写しの、編集の値・ファイルに書けない参照・シェーダーの指す物が同じか。
        [[nodiscard]] static bool IsSameEntry(const Entry& a, const Entry& b);

        /// @brief 物を強く持たない写し（MakeEntry から m_unsavedMaterial を外した物）。
        [[nodiscard]] Entry MakeCopyEntry(const std::filesystem::path& path, const std::shared_ptr<Material>& material) const;

        /// @brief 戻せない物の、停止の間の値の写しを、今の物から取り直す（今の物が無ければ前の写しのまま）。
        void RefreshFailures();

        /// @brief 戻せない物の停止の間の値に戻す（その ▷ の時に写した物が生きている時だけ。戻せなくても印は変えない）。
        void RestoreStoppedValues();

        /// @brief 元のファイルの値を今の物に入れて比べる（合わなければ元に戻して false。ファイルには触らない）。
        [[nodiscard]] bool ApplyFileValues(const std::filesystem::path& path, const std::shared_ptr<Material>& live) const;

        /// @brief □ の終わりに、戻せた資産のファイルが再生の間に外で変わったかを見る（R4。M1 の A）。
        /// @return 扱った（外の値を入れたか、戻せない物にしたか、使う物が無く何もしなくてよい）なら true。変わっていなければ false
        [[nodiscard]] bool HandleOutsideChange(Entry& entry);

        /// @brief 元のファイルから Material を作る（読めないか形が違えば nullptr）。
        [[nodiscard]] std::shared_ptr<Material> ReadFileMaterial(const std::filesystem::path& path) const;

        /// @brief 元々戻せない物か（鍵ではなく、物で見る）。
        [[nodiscard]] bool IsFailedMaterial(const std::shared_ptr<Material>& material) const;

        [[nodiscard]] bool HasFailed(const std::filesystem::path& key) const;
        void AddFailure(Failure failure);

        /// @brief □ の後も持つ未保存の物に入れる（もう同じ物があれば、何もしない）。
        void KeepUnsaved(const Entry& entry);

        /// @brief 未保存の物のうち、元のファイルと同じになった物・別の物に替わった物・別のパスへ移った物を手放す（戻せない物は手放さない）。
        void ReleaseUnsaved();

        /// @brief □ の終わりに、未保存の物と戻せない物が持つ物を、値の写し（残す編集）に替えて放す（V3。写しを作ってから放す）。
        void MoveUnsavedToKeptEdits();

        AssetManager* m_assets = nullptr;
        SourceReader m_readSource;
        SourceReader m_readCopy; ///< 写しを読む関数（無ければ比べない）
        bool m_hasCaptured = false; ///< この ▷ の値を覚えたか（資産が 1 つも無くても、覚えれば true）
        std::vector<Entry> m_entries;
        std::vector<Entry> m_laterEntries;                     ///< ▷ の後に読んだ物と、名前を付けて保存した物（鍵ごとに 1 つ。□ の後に捨てる）
        std::vector<std::filesystem::path> m_unrecordedKeys;   ///< この ▷ で知らせが来たが、覚えられなかった鍵（後の知らせで覚え直さない）
        std::vector<Failure> m_failures;                  ///< 戻せない物（合うか、終わるまで持つ）
        std::vector<UnsavedMaterial> m_unsavedMaterials;  ///< ▷ から □ の終わりまで持つ、未保存の物（□ の終わりに m_keptEdits へ移す）
        std::vector<KeptEdit> m_keptEdits;                ///< □ の後に残した編集（物は強く持たない）
    };
#endif
} // namespace Engine
