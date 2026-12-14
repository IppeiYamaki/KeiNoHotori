#include "Engine/Scene/Serialization/MaterialFile.h"

#include <algorithm>
#include <format>
#include <iterator>
#include <string>
#include <utility>

#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Resources/AssetDecoding.h"
#include "Engine/Graphics/Resources/AssetManager.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Scene/Reflection/MaterialFields.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/Math/Vector4.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        // 包みの鍵（Scene のファイルと同じ形）
        constexpr std::string_view kFormatKey = "format";
        constexpr std::string_view kVersionKey = "version";
        constexpr std::string_view kDataKey = "data";
        constexpr std::string_view kShaderKey = "shader";
        /// @brief シェーダーの欄が無いか読めないときに使う、標準のシェーダーの名前。
        constexpr std::string_view kFallbackShaderName = "Lit";

        /// @brief 標準のシェーダーの参照（{ "standard": <名前> }）。
        [[nodiscard]] JsonValue MakeStandardShaderReference(std::string_view name) {
            JsonValue reference = JsonValue::MakeObject();
            reference.Set("standard", JsonValue(name));
            return reference;
        }

#if ENGINE_DEBUG_TOOLS
        /// @brief 資産の参照を書きながら、ファイルに書けない参照（中身があるのに null になる物）を集める口。
        class UnresolvedReferenceCollector final : public IFieldReferenceResolver {
        public:
            explicit UnresolvedReferenceCollector(AssetManager& assets) : m_references(assets) {}

            [[nodiscard]] JsonValue WriteAssetReference(AssetKind kind, const std::shared_ptr<const void>& asset) override {
                JsonValue reference = m_references.WriteAssetReference(kind, asset);
                if (asset != nullptr && reference.IsNull()) {
                    m_unresolved.push_back({ m_fieldName, asset.get() });
                }
                return reference;
            }
            [[nodiscard]] std::shared_ptr<const void> ReadAssetReference(AssetKind kind, const JsonValue& reference) override {
                return m_references.ReadAssetReference(kind, reference);
            }
            [[nodiscard]] JsonValue WriteObjectReference(GameObjectHandle handle) override { return m_references.WriteObjectReference(handle); }
            [[nodiscard]] std::optional<GameObjectHandle> ReadObjectReference(const JsonValue& reference) override { return m_references.ReadObjectReference(reference); }
            void SetCurrentField(std::string_view fieldName) override { m_fieldName = fieldName; }

            [[nodiscard]] std::vector<MaterialPlaySnapshot::UnresolvedReference> TakeUnresolved() { return std::move(m_unresolved); }

        private:
            AssetFieldReferences m_references;
            std::string m_fieldName; ///< 今書いている欄
            std::vector<MaterialPlaySnapshot::UnresolvedReference> m_unresolved;
        };

        /// @brief Material の、比べられる値。
        struct MaterialState final {
            JsonValue m_json;
            std::string m_text;
            std::vector<MaterialPlaySnapshot::UnresolvedReference> m_unresolved;
        };

        [[nodiscard]] MaterialState ReadMaterialState(const Material& material, AssetManager& assets) {
            MaterialState state;
            UnresolvedReferenceCollector references(assets);
            state.m_json = WriteMaterialAssetJson(material, &references);
            state.m_text = WriteJson(state.m_json, JsonWriteStyle::Pretty); // 保存（SceneFileCommands）と同じ形
            state.m_unresolved = references.TakeUnresolved();
            return state;
        }

        /// @brief 元のファイルの文字と、覚えた値の文字を比べる。
        /// @note  元のファイルから Material は作らない（組で確かめる値が、読む途中で断られるため）。そのため、欄の順番や足りない欄だけの違いも「違う」になる。
        [[nodiscard]] MaterialPlaySnapshot::SourceState CompareWithSource(const std::optional<std::string>& sourceText, const std::string& text) {
            if (!sourceText) {
                return MaterialPlaySnapshot::SourceState::Unknown;
            }
            if (*sourceText == text) {
                return MaterialPlaySnapshot::SourceState::Same;
            }
            const std::optional<JsonValue> source = TryParseJson(*sourceText);
            const JsonValue* const data = source && source->IsObject() && source->GetMemberString(kFormatKey) == kMaterialFileFormat ? source->Find(kDataKey) : nullptr;
            if (data == nullptr || !data->IsObject()) {
                return MaterialPlaySnapshot::SourceState::Unknown;
            }
            return WriteJson(*source, JsonWriteStyle::Pretty) == text ? MaterialPlaySnapshot::SourceState::Same : MaterialPlaySnapshot::SourceState::Different;
        }

        /// @brief AssetManager の表と同じ鍵（CollectMaterialAssets のパスは書いたままなので、大文字と小文字の違いを同じにする）。
        [[nodiscard]] std::filesystem::path MakeMaterialKey(const std::filesystem::path& path) {
            std::filesystem::path relative;
            std::filesystem::path key;
            return TryMakeAssetKey(path, relative, key) ? key : path;
        }

        [[nodiscard]] std::string_view DescribeFailure(MaterialPlaySnapshot::FailureReason reason) {
            switch (reason) {
            case MaterialPlaySnapshot::FailureReason::NoSnapshot:
                return "it has no values from when play started (choose its current or file values)";
            case MaterialPlaySnapshot::FailureReason::ObjectMoved:
                return "the material from when play started is alive elsewhere";
            case MaterialPlaySnapshot::FailureReason::CannotRebuild:
                return "its values from when play started cannot be rebuilt";
            case MaterialPlaySnapshot::FailureReason::Mismatch:
                return "its values differ after they were restored";
            case MaterialPlaySnapshot::FailureReason::SavedDuringPlay:
                return "different values were saved during play while it had unsaved edits, so both are kept until you choose";
            case MaterialPlaySnapshot::FailureReason::FileChangedDuringPlay:
                return "it was read again during play and its file may have changed";
            case MaterialPlaySnapshot::FailureReason::FileChangedOutside:
                return "its file was changed, removed, or broken outside the editor during play, or the source and the copy next to the executable differ";
            }
            return "unknown";
        }

        /// @brief 2 つのファイルの文字が同じか（どちらも無ければ同じ。JSON として読めれば、空白と改行だけの違いは同じ。R4）。
        [[nodiscard]] bool IsSameFileText(const std::optional<std::string>& a, const std::optional<std::string>& b) {
            if (!a || !b) {
                return !a && !b;
            }
            if (*a == *b) {
                return true;
            }
            const std::optional<JsonValue> left = TryParseJson(*a);
            const std::optional<JsonValue> right = TryParseJson(*b);
            return left && right && *left == *right;
        }

        /// @brief Material が持つ、違うテクスチャを足す（数えるだけ）。
        void CollectTextures(const Material& material, std::vector<const Texture*>& inOutTextures) {
            for (const Texture* texture : { material.FindBaseColorTexture(), material.FindToonTexture(), material.FindSphereTexture(), material.FindNormalTexture(),
                     material.FindMetallicRoughnessTexture(), material.FindOcclusionTexture(), material.FindEmissiveTexture(), material.FindMossTexture() }) {
                if (texture != nullptr && std::ranges::find(inOutTextures, texture) == inOutTextures.end()) {
                    inOutTextures.push_back(texture);
                }
            }
        }
#endif
    } // namespace

    JsonValue WriteMaterialFields(const Material& material, IFieldReferenceResolver* resolver) { return WriteFieldsToJson(GetMaterialFields(), &material, resolver); }

    std::shared_ptr<Material> CreateMaterialFromFields(const JsonValue& fields, IFieldReferenceResolver& resolver, std::string_view context, FieldReadReport* outReport) {
        // Material はシェーダーを持って生まれるので、シェーダーを先に読む（欄が無いか読めなければ Lit）
        std::shared_ptr<const void> shader;
        if (const JsonValue* shaderJson = fields.IsObject() ? fields.Find(kShaderKey) : nullptr; shaderJson != nullptr && !shaderJson->IsNull()) {
            shader = resolver.ReadAssetReference(AssetKind::Shader, *shaderJson);
        }
        if (shader == nullptr) {
            shader = resolver.ReadAssetReference(AssetKind::Shader, MakeStandardShaderReference(kFallbackShaderName));
        }
        if (shader == nullptr) {
            ENGINE_LOG_ERROR(std::format("{}: the material cannot be made because neither its shader nor the standard shader \"{}\" can be read.", context, kFallbackShaderName));
            return nullptr;
        }
        auto material = std::make_shared<Material>(std::const_pointer_cast<Shader>(std::static_pointer_cast<const Shader>(shader)), Vector4(1.0f, 1.0f, 1.0f, 1.0f));
        FieldReadReport report = ReadFieldsFromJson(GetMaterialFields(), material.get(), fields, context, &resolver);
        if (outReport != nullptr) {
            *outReport = std::move(report);
        }
        return material;
    }

    JsonValue WriteMaterialAssetJson(const Material& material, IFieldReferenceResolver* resolver) {
        JsonValue file = JsonValue::MakeObject();
        file.Set(kFormatKey, JsonValue(kMaterialFileFormat));
        file.Set(kVersionKey, JsonValue(kMaterialFileVersion));
        file.Set(kDataKey, WriteMaterialFields(material, resolver));
        return file;
    }

    std::shared_ptr<Material> ReadMaterialAssetJson(const JsonValue& json, IFieldReferenceResolver& resolver, std::string_view source) {
        if (!json.IsObject() || json.GetMemberString(kFormatKey) != kMaterialFileFormat) {
            ENGINE_LOG_ERROR(std::format("Material file {}: the format is not \"{}\".", source, kMaterialFileFormat));
            return nullptr;
        }
        const JsonValue* version = json.Find(kVersionKey);
        if (version == nullptr || !version->IsNumber() || version->GetNumber() != static_cast<double>(version->GetInt()) || version->GetInt() < 1) {
            ENGINE_LOG_ERROR(std::format("Material file {}: the version must be an integer of 1 or more.", source));
            return nullptr;
        }
        if (version->GetInt() > kMaterialFileVersion) {
            ENGINE_LOG_ERROR(std::format("Material file {}: the version {} is newer than this build reads ({}).", source, version->GetInt(), kMaterialFileVersion));
            return nullptr;
        }
        const JsonValue* data = json.Find(kDataKey);
        if (data == nullptr || !data->IsObject()) {
            ENGINE_LOG_ERROR(std::format("Material file {}: \"data\" is not an object.", source));
            return nullptr;
        }
        return CreateMaterialFromFields(*data, resolver, std::format("Material file {}", source));
    }

    JsonValue AssetFieldReferences::WriteAssetReference(AssetKind kind, const std::shared_ptr<const void>& asset) { return m_assets->FindAssetReference(kind, asset.get()); }

    std::shared_ptr<const void> AssetFieldReferences::ReadAssetReference(AssetKind kind, const JsonValue& reference) {
        // Material の資産の中に Material は置かない（Scene の中の Material の "#m<番号>" も、ほかの資産の Material も指さない）
        if (kind == AssetKind::Material) {
            ENGINE_LOG_WARN("a material file cannot refer to another material; the field is left empty.");
            return nullptr;
        }
        return m_assets->LoadAssetReference(kind, reference);
    }

    void InstallMaterialFileReader(AssetManager& assets) {
        assets.SetMaterialFileReader([&assets](const JsonValue& json, std::string_view source) {
            AssetFieldReferences references(assets);
            return ReadMaterialAssetJson(json, references, source);
        });
    }

#if ENGINE_DEBUG_TOOLS
    void InstallMaterialFileReader(AssetManager& assets, MaterialFileReadObserver onRead) {
        assets.SetMaterialFileReader([&assets, onRead = std::move(onRead)](const JsonValue& json, std::string_view source) {
            AssetFieldReferences references(assets);
            std::shared_ptr<Material> material = ReadMaterialAssetJson(json, references, source);
            if (material != nullptr && onRead) {
                // source は、LoadMaterial が渡す相対パスの文字（UTF-8）
                if (const std::optional<std::filesystem::path> path = TryUtf8ToPath(source)) {
                    onRead(*path, json, material);
                }
            }
            return material;
        });
    }

    MaterialPlaySnapshot::MaterialPlaySnapshot(AssetManager& assets, SourceReader readSource, SourceReader readCopy)
        : m_assets(&assets), m_readSource(std::move(readSource)), m_readCopy(std::move(readCopy)) {}

    MaterialPlaySnapshot::~MaterialPlaySnapshot() = default;

    void MaterialPlaySnapshot::Capture(bool isStopped) {
        m_entries.clear();
        m_laterEntries.clear();
        m_unrecordedKeys.clear();
        m_hasCaptured = false;
        if (isStopped) {
            return;
        }
        RefreshKeptEdits(); // 停止の間の編集を、写しに取り直してから覚える
        ReleaseUnsaved();
        // 戻せない物の停止の間の値は、▷ の間だけ、ファイルと違う物を強く持つ（□ の場面の作り直しで物が消え、ファイルの値で読み直されないように。
        // □ の終わりの RefreshFailures で放す。普段の未保存の物と同じ形）
        for (Failure& failure : m_failures) {
            if (const std::shared_ptr<Material> live = FindLiveMaterial(failure.m_key)) {
                failure.m_stoppedEntry = MakeEntry(failure.m_path, live);
            }
        }
        for (const auto& [path, material] : m_assets->CollectMaterialAssets()) {
            if (HasFailed(MakeMaterialKey(path))) {
                continue; // 今の値は正しいと言えないので、▷ の時の値として覚え直さない
            }
            m_entries.push_back(MakeEntry(path, material));
            if (m_readCopy) {
                // ゲームが読むのは写しの方。元と違えば、どちらの値を読んだか分からないので、□ で選ぶ（R4）
                m_entries.back().m_copyDiffers = !IsSameFileText(m_readCopy(path), m_entries.back().m_sourceText);
            }
        }
        m_hasCaptured = true;
        std::size_t heldCount = 0;
        std::vector<const Texture*> heldTextures;
        const auto collectTextures = [&heldTextures](const Entry& entry) {
            if (entry.m_unresolved.empty()) {
                return false;
            }
            CollectTextures(*entry.m_values, heldTextures); // 同じテクスチャは 1 回だけ数える
            return true;
        };
        for (const Entry& entry : m_entries) {
            heldCount += collectTextures(entry) ? 1 : 0;
        }
        for (const Failure& failure : m_failures) {
            const bool holdsEntry = failure.m_entry && collectTextures(*failure.m_entry);
            const bool holdsSaved = failure.m_savedEntry && collectTextures(*failure.m_savedEntry);
            heldCount += holdsEntry || holdsSaved ? 1 : 0; // 写しが 2 つでも、資産は 1 つ
        }
        if (heldCount > 0) {
            ENGINE_LOG_INFO(std::format("Keeping {} texture(s) of {} material asset(s) while playing because some of their references cannot be written to files.",
                heldTextures.size(), heldCount));
        }
    }

    void MaterialPlaySnapshot::OnMaterialRead(const std::filesystem::path& path, const JsonValue& json, const std::shared_ptr<Material>& material) {
        const std::filesystem::path key = MakeMaterialKey(path);
        if (!m_hasCaptured || HasFailed(key) || std::ranges::find(m_entries, key, &Entry::m_key) != m_entries.end() ||
            std::ranges::find(m_unrecordedKeys, key) != m_unrecordedKeys.end()) {
            return; // 先の結果を、後の知らせで替えない
        }
        Entry read = MakeEntry(path, material);
        read.m_unsavedMaterial.reset(); // ファイルから読んだ値なので、未保存の物ではない
        // 読んだのは exe の隣の写しなので、元（正本）と同じ時だけ覚える（空白と改行だけの違いは同じ。比べた後の変更までは分からない）
        const std::optional<JsonValue> source = read.m_sourceText ? TryParseJson(*read.m_sourceText) : std::nullopt;
        const bool isSameAsSource = source && *source == json;
        const auto first = std::ranges::find(m_laterEntries, key, &Entry::m_key);
        if (first == m_laterEntries.end()) {
            if (isSameAsSource) {
                m_laterEntries.push_back(std::move(read));
            }
            else {
                m_unrecordedKeys.push_back(key);
            }
            return;
        }
        if (isSameAsSource && IsSameEntry(*first, read)) {
            *first = std::move(read); // 同じ値の、新しい物
            return;
        }
        Entry kept = std::move(*first);
        m_laterEntries.erase(first);
        AddFailure({ .m_path = kept.m_path, .m_key = key, .m_reason = FailureReason::FileChangedDuringPlay, .m_entry = std::move(kept), .m_savedEntry = std::nullopt, .m_material = material });
    }

    void MaterialPlaySnapshot::OnMaterialSavedAsAsset(const std::filesystem::path& path, const std::shared_ptr<Material>& material) {
        const std::filesystem::path key = MakeMaterialKey(path);
        if (!m_hasCaptured || HasFailed(key) || std::ranges::find(m_unrecordedKeys, key) != m_unrecordedKeys.end()) {
            return;
        }
        const auto captured = std::ranges::find(m_entries, key, &Entry::m_key);
        if (captured == m_entries.end() && IsFailedMaterial(material)) {
            m_unrecordedKeys.push_back(key); // 戻せない物を別の名前で保存しても、その値を正しい値にしない（□ で、写しの無い物になる）
            std::erase_if(m_laterEntries, [&key](const Entry& entry) { return entry.m_key == key; });
            return;
        }
        Entry saved = MakeEntry(path, material);
        saved.m_unsavedMaterial.reset(); // 書けた値なので、未保存の物ではない
        if (captured == m_entries.end()) {
            std::erase_if(m_laterEntries, [&key](const Entry& entry) { return entry.m_key == key; });
            m_laterEntries.push_back(std::move(saved));
            return;
        }
        const bool wasSaved = captured->m_sourceState == SourceState::Same && captured->m_unresolved.empty();
        if (!IsFailedMaterial(material) && (wasSaved || IsSameEntry(*captured, saved))) {
            if (captured->m_unsavedMaterial != nullptr) {
                saved.m_unsavedMaterial = material; // 手放してよいかは、□ の後に見る（書けない参照が残っていることがある）
            }
            *captured = std::move(saved); // 物（weak_ptr）も、書けた物に替える
            return;
        }
        Entry kept = std::move(*captured);
        m_entries.erase(captured);
        AddFailure({ .m_path = path, .m_key = key, .m_reason = FailureReason::SavedDuringPlay, .m_entry = std::move(kept), .m_savedEntry = std::move(saved), .m_material = material });
    }

    void MaterialPlaySnapshot::RestoreBeforeReset() {
        if (!m_hasCaptured) {
            for (const auto& [path, material] : m_assets->CollectMaterialAssets()) {
                AddFailure({ .m_path = path, .m_key = MakeMaterialKey(path), .m_reason = FailureReason::NoSnapshot, .m_entry = std::nullopt,
                    .m_savedEntry = std::nullopt, .m_material = material });
            }
        }
        // 戻せたかは、2 回目で決める（写しの Scene の読み込みが、値を変えることも、足りない物を読むこともあるため）
        for (const Entry& entry : m_entries) {
            static_cast<void>(RestoreEntry(entry));
        }
        for (const Entry& entry : m_laterEntries) {
            static_cast<void>(RestoreEntry(entry));
        }
        RestoreStoppedValues(); // 戻せない物は、選ぶまで ▷ の写しに替えない（R5 の段 3）。停止の間の値には戻す
    }

    void MaterialPlaySnapshot::FinishRestore() {
        // ▷ の後に読んだ物かを、後で決めるための鍵（この □ で戻せた物も、▷ の後に読んだ物にしない）
        std::vector<std::filesystem::path> knownKeys;
        std::ranges::transform(m_entries, std::back_inserter(knownKeys), &Entry::m_key);
        std::ranges::transform(m_laterEntries, std::back_inserter(knownKeys), &Entry::m_key);
        std::ranges::transform(m_failures, std::back_inserter(knownKeys), &Failure::m_key);
        // 前の □ からの戻せない物は、選ぶまで ▷ の写しに替えない（停止の間に手で直した値を消さない。R5 の段 3）。この ▷ の前の値には戻す
        RestoreStoppedValues();
        std::vector<Entry> entries = std::move(m_entries);
        m_entries.clear();
        std::ranges::move(m_laterEntries, std::back_inserter(entries));
        m_laterEntries.clear();
        m_unrecordedKeys.clear();
        for (Entry& entry : entries) {
            if (const std::optional<FailureReason> reason = RestoreEntry(entry)) {
                const std::shared_ptr<Material> live = FindLiveMaterial(entry.m_key);
                AddFailure({ .m_path = entry.m_path, .m_key = entry.m_key, .m_reason = *reason, .m_entry = std::move(entry), .m_savedEntry = std::nullopt, .m_material = live });
                continue;
            }
            if (HandleOutsideChange(entry)) {
                continue; // 外で変わった（R4）
            }
            KeepUnsaved(entry);
        }
        // 覚えられなかった資産には、戻す値が無い（1 つも覚えていない時は、1 回目で、その時に生きていた物だけを入れてある）
        if (std::exchange(m_hasCaptured, false)) {
            for (const auto& [path, material] : m_assets->CollectMaterialAssets()) {
                const std::filesystem::path key = MakeMaterialKey(path);
                if (std::ranges::find(knownKeys, key) == knownKeys.end()) {
                    AddFailure({ .m_path = path, .m_key = key, .m_reason = FailureReason::NoSnapshot, .m_entry = std::nullopt, .m_savedEntry = std::nullopt, .m_material = material });
                }
            }
        }
        RefreshFailures(); // 戻せない物の今の値を写す（物を放した後も、値は残る）
        ReleaseUnsaved();
        MoveUnsavedToKeptEdits();
    }

    void MaterialPlaySnapshot::Clear() {
        m_entries.clear();
        m_laterEntries.clear();
        m_unrecordedKeys.clear();
        m_failures.clear();
        m_unsavedMaterials.clear();
        m_keptEdits.clear();
        m_hasCaptured = false;
    }

    void MaterialPlaySnapshot::RefreshKeptEdits() {
        std::erase_if(m_keptEdits, [this](KeptEdit& edit) {
            const std::shared_ptr<Material> live = edit.m_entry.m_material.lock();
            if (live == nullptr) {
                // 残った編集は、写しのまま持つ。元のファイルが写しと同じになっていれば（書けない参照が無い時だけ）、値は失わないので外す
                return edit.m_entry.m_unresolved.empty() &&
                    CompareWithSource(m_readSource(edit.m_entry.m_path), edit.m_entry.m_text) == SourceState::Same;
            }
            if (FindLiveMaterial(edit.m_entry.m_key) != live) {
                return true; // 別のパスへ移った（移った先の物として、普段の保存で書かれる）
            }
            Entry entry = MakeEntry(edit.m_entry.m_path, live);
            if (entry.m_sourceState == SourceState::Same && entry.m_unresolved.empty()) {
                return true; // 元のファイルと同じになった（保存した）
            }
            entry.m_unsavedMaterial.reset();
            edit.m_entry = std::move(entry);
            return false;
        });
        RefreshFailures();
    }

    MaterialPlaySnapshot::ApplyResult MaterialPlaySnapshot::ApplyKeptEdit(std::size_t index) {
        if (index >= m_keptEdits.size()) {
            return ApplyResult::NotInUse;
        }
        Entry& entry = m_keptEdits[index].m_entry;
        if (!entry.m_material.expired()) {
            return ApplyResult::StillAttached;
        }
        const std::shared_ptr<Material> current = FindLiveMaterial(entry.m_key);
        if (current == nullptr) {
            return ApplyResult::NotInUse;
        }
        if (m_readSource(entry.m_path) != entry.m_sourceText) {
            return ApplyResult::SourceChanged; // 写しの後に元のファイルが変わった（古い写しを当てない）
        }
        const std::shared_ptr<Material> restored = BuildMaterial(entry);
        if (!IsSameAsEntry(entry, *restored)) {
            return ApplyResult::CannotRebuild;
        }
        const Material before = *current;
        *current = *restored; // 部品が描く間だけ書く値は、今の物のまま残る（Material の代入の決まり）
        if (!IsSameAsEntry(entry, *current)) {
            *current = before;
            return ApplyResult::CannotRebuild;
        }
        entry.m_material = current; // この物の編集として持ち直す（一覧からは外れる）
        ENGINE_LOG_INFO(std::format("The kept edit of the material asset {} was applied.", PathToUtf8(entry.m_path)));
        return ApplyResult::Applied;
    }

    void MaterialPlaySnapshot::DiscardKeptEdit(std::size_t index) {
        if (index < m_keptEdits.size()) {
            ENGINE_LOG_INFO(std::format("The kept edit of the material asset {} was discarded.", PathToUtf8(m_keptEdits[index].m_entry.m_path)));
            m_keptEdits.erase(m_keptEdits.begin() + static_cast<std::ptrdiff_t>(index));
        }
    }

    std::vector<MaterialPlaySnapshot::AttachedEdit> MaterialPlaySnapshot::CollectAttachedEdits() const {
        std::vector<AttachedEdit> result;
        for (const KeptEdit& edit : m_keptEdits) {
            if (const std::shared_ptr<Material> live = edit.m_entry.m_material.lock(); live != nullptr && FindLiveMaterial(edit.m_entry.m_key) == live) {
                result.push_back({ .m_path = edit.m_entry.m_path, .m_material = live });
            }
        }
        return result;
    }

    void MaterialPlaySnapshot::DiscardDetachedEditsOf(const std::vector<std::weak_ptr<Material>>& materials) {
        std::erase_if(m_keptEdits, [&materials](const KeptEdit& edit) {
            if (!edit.m_entry.m_material.expired()) {
                return false; // まだ生きている物（ほかの場面やゲームが持つ）は、今までどおり保存で書かれるので残す
            }
            // 消えた weak_ptr どうしは、持ち主の比べで同じ物かを見る
            const bool isTarget = std::ranges::any_of(materials, [&edit](const std::weak_ptr<Material>& material) {
                return !material.owner_before(edit.m_entry.m_material) && !edit.m_entry.m_material.owner_before(material);
            });
            if (isTarget) {
                ENGINE_LOG_INFO(std::format("The unsaved edit of the material asset {} was discarded with the scene.", PathToUtf8(edit.m_entry.m_path)));
            }
            return isTarget;
        });
    }

    MaterialPlaySnapshot::KeptSourceState MaterialPlaySnapshot::CheckKeptEditSource(std::size_t index) const {
        if (index >= m_keptEdits.size()) {
            return KeptSourceState::Missing;
        }
        const Entry& entry = m_keptEdits[index].m_entry;
        const std::optional<std::string> source = m_readSource(entry.m_path);
        if (!source) {
            return KeptSourceState::Missing;
        }
        return source == entry.m_sourceText ? KeptSourceState::Same : KeptSourceState::Changed;
    }

    bool MaterialPlaySnapshot::IsKeptEditInUse(std::size_t index) const {
        return index < m_keptEdits.size() && FindLiveMaterial(m_keptEdits[index].m_entry.m_key) != nullptr;
    }

    std::size_t MaterialPlaySnapshot::CountDetachedEdits() const {
        return static_cast<std::size_t>(std::ranges::count_if(m_keptEdits, &MaterialPlaySnapshot::IsDetached));
    }

    bool MaterialPlaySnapshot::HadEditsAtPlayStart(const Entry& entry) { return entry.m_sourceState != SourceState::Same || !entry.m_unresolved.empty(); }

    std::vector<std::filesystem::path> MaterialPlaySnapshot::CollectEditedAtPlayStart() const {
        std::vector<std::filesystem::path> paths;
        for (const Entry& entry : m_entries) {
            if (HadEditsAtPlayStart(entry)) {
                paths.push_back(entry.m_path);
            }
        }
        return paths;
    }

    std::shared_ptr<Material> MaterialPlaySnapshot::FindLiveMaterial(const std::filesystem::path& key) const {
        for (const auto& [path, material] : m_assets->CollectMaterialAssets()) {
            if (MakeMaterialKey(path) == key) {
                return material;
            }
        }
        return nullptr;
    }

    bool MaterialPlaySnapshot::IsSameAsEntry(const Entry& entry, const Material& material) const {
        const MaterialState state = ReadMaterialState(material, *m_assets);
        return state.m_text == entry.m_text && state.m_unresolved == entry.m_unresolved && &material.GetShader() == &entry.m_values->GetShader();
    }

    std::shared_ptr<Material> MaterialPlaySnapshot::BuildMaterial(const Entry& entry) const {
        auto material = std::make_shared<Material>(*entry.m_values);
        const JsonValue* const data = entry.m_json.Find(kDataKey);
        if (!entry.m_unresolved.empty() || data == nullptr) {
            return material; // 書けない参照がある資産は、写しがテクスチャを持っている
        }
        // テクスチャの欄だけを読む（ほかの値は写しのまま。欄ごとに入れると、組で確かめる値が途中で断られる）
        JsonValue textures = JsonValue::MakeObject();
        for (const FieldInfo& field : GetMaterialFields().m_fields) {
            if (field.m_kind != FieldKind::Asset || field.m_assetKind != AssetKind::Texture) {
                continue;
            }
            if (const JsonValue* const texture = data->Find(field.m_name)) {
                textures.Set(field.m_name, *texture);
            }
        }
        AssetFieldReferences references(*m_assets);
        // 読めない欄は空のままになり、後の比べで違うと分かる
        static_cast<void>(ReadFieldsFromJson(GetMaterialFields(), material.get(), textures, std::format("Material snapshot {}", PathToUtf8(entry.m_path)), &references));
        return material;
    }

    std::optional<MaterialPlaySnapshot::FailureReason> MaterialPlaySnapshot::RestoreEntry(const Entry& entry) const {
        const std::shared_ptr<Material> current = FindLiveMaterial(entry.m_key);
        if (const std::shared_ptr<Material> captured = entry.m_material.lock(); captured != nullptr && captured != current) {
            return FailureReason::ObjectMoved; // 同じ番号の物が 2 つできないように、別の物にも代入しない
        }
        if (current == nullptr || IsSameAsEntry(entry, *current)) {
            return std::nullopt; // 使っている物が無いか、もう同じ
        }
        const std::shared_ptr<Material> restored = BuildMaterial(entry);
        if (!IsSameAsEntry(entry, *restored)) {
            return FailureReason::CannotRebuild;
        }
        // 参照を読む間に替わっていないかを、代入のすぐ前にもう一度見る
        if (const std::shared_ptr<Material> captured = entry.m_material.lock();
            FindLiveMaterial(entry.m_key) != current || (captured != nullptr && captured != current)) {
            return FailureReason::ObjectMoved;
        }
        *current = *restored; // 部品が描く間だけ書く値は、今の物のまま残る（Material の代入の決まり）
        return IsSameAsEntry(entry, *current) ? std::nullopt : std::optional(FailureReason::Mismatch);
    }

    bool MaterialPlaySnapshot::IsSameEntry(const Entry& a, const Entry& b) {
        return a.m_text == b.m_text && a.m_unresolved == b.m_unresolved && &a.m_values->GetShader() == &b.m_values->GetShader();
    }

    MaterialPlaySnapshot::Entry MaterialPlaySnapshot::MakeCopyEntry(const std::filesystem::path& path, const std::shared_ptr<Material>& material) const {
        Entry entry = MakeEntry(path, material);
        entry.m_unsavedMaterial.reset();
        return entry;
    }

    void MaterialPlaySnapshot::RefreshFailures() {
        for (Failure& failure : m_failures) {
            if (const std::shared_ptr<Material> live = FindLiveMaterial(failure.m_key)) {
                failure.m_stoppedEntry = MakeCopyEntry(failure.m_path, live);
            }
            else if (failure.m_stoppedEntry) {
                failure.m_stoppedEntry->m_unsavedMaterial.reset(); // 別のパスへ移った物なども、強くは持たない
            }
        }
    }

    void MaterialPlaySnapshot::RestoreStoppedValues() {
        for (const Failure& failure : m_failures) {
            // 写した物が生きている時だけ（▷ の後に読んだ別の物に、前の写しを入れない）
            if (failure.m_stoppedEntry && failure.m_stoppedEntry->m_material.lock() != nullptr) {
                static_cast<void>(RestoreEntry(*failure.m_stoppedEntry));
            }
        }
    }

    std::shared_ptr<Material> MaterialPlaySnapshot::ReadFileMaterial(const std::filesystem::path& path) const {
        const std::optional<std::string> text = m_readSource(path);
        const std::optional<JsonValue> json = text ? TryParseJson(*text) : std::nullopt;
        if (!json || !json->IsObject() || json->GetMemberString(kFormatKey) != kMaterialFileFormat) {
            return nullptr;
        }
        AssetFieldReferences references(*m_assets);
        return ReadMaterialAssetJson(*json, references, PathToUtf8(path));
    }

    std::vector<MaterialPlaySnapshot::ResolveChoice> MaterialPlaySnapshot::GetResolveChoices(std::size_t index) const {
        std::vector<ResolveChoice> choices;
        if (index >= m_failures.size()) {
            return choices;
        }
        const Failure& failure = m_failures[index];
        const auto canBuild = [this](const Entry& entry) { return IsSameAsEntry(entry, *BuildMaterial(entry)); };
        if (failure.m_reason != FailureReason::NoSnapshot && failure.m_entry && canBuild(*failure.m_entry)) {
            choices.push_back(ResolveChoice::PlayStart);
        }
        if (failure.m_savedEntry && canBuild(*failure.m_savedEntry)) {
            choices.push_back(ResolveChoice::SavedDuringPlay);
        }
        if (FindLiveMaterial(failure.m_key) != nullptr || failure.m_stoppedEntry) {
            choices.push_back(ResolveChoice::Current);
        }
        if (ReadFileMaterial(failure.m_path) != nullptr) {
            choices.push_back(ResolveChoice::File);
        }
        return choices;
    }

    MaterialPlaySnapshot::ResolveResult MaterialPlaySnapshot::ResolveFailure(std::size_t index, ResolveChoice choice) {
        if (const std::vector<ResolveChoice> choices = GetResolveChoices(index); std::ranges::find(choices, choice) == choices.end()) {
            return ResolveResult::NotOffered;
        }
        const Failure& failure = m_failures[index];
        const std::filesystem::path path = failure.m_path;
        const std::shared_ptr<Material> live = FindLiveMaterial(failure.m_key);
        std::optional<Entry> keep; // 今の物が無い時に、残った編集へ移す値
        if (choice == ResolveChoice::PlayStart || choice == ResolveChoice::SavedDuringPlay) {
            const Entry& entry = choice == ResolveChoice::PlayStart ? *failure.m_entry : *failure.m_savedEntry;
            if (live == nullptr) {
                keep = entry;
            }
            else {
                const std::shared_ptr<Material> built = BuildMaterial(entry);
                const Material before = *live;
                *live = *built; // 部品が描く間だけ書く値は、今の物のまま残る（Material の代入の決まり）
                if (!IsSameAsEntry(entry, *live)) {
                    *live = before;
                    return ResolveResult::CannotApply;
                }
            }
        }
        else if (choice == ResolveChoice::Current) {
            if (live == nullptr) {
                keep = *failure.m_stoppedEntry;
            }
        }
        else if (live != nullptr && !ApplyFileValues(path, live)) { // File（今の物が無ければ、印を外すだけ）
            return ResolveResult::CannotApply;
        }
        m_failures.erase(m_failures.begin() + static_cast<std::ptrdiff_t>(index));
        ENGINE_LOG_INFO(std::format("The values of the material asset {} were chosen.", PathToUtf8(path)));
        if (keep) {
            keep->m_material.reset();
            keep->m_unsavedMaterial.reset();
            keep->m_sourceText = m_readSource(path); // 今のファイルに当てる写しにする（後で変われば「使う」は断る）
            keep->m_sourceState = CompareWithSource(keep->m_sourceText, keep->m_text);
            if (keep->m_sourceState == SourceState::Same && keep->m_unresolved.empty()) {
                return ResolveResult::Resolved; // ファイルと同じなので、残す物は無い
            }
            m_keptEdits.push_back({ .m_entry = std::move(*keep) });
            return ResolveResult::MovedToKeptEdits;
        }
        if (live != nullptr) {
            // ファイルと違えば、未保存の編集として持つ（切り替えの確かめと、普段の保存で書かれる形は前からのまま）
            Entry entry = MakeCopyEntry(path, live);
            if (entry.m_sourceState != SourceState::Same || !entry.m_unresolved.empty()) {
                std::erase_if(m_keptEdits, [&live](const KeptEdit& edit) { return edit.m_entry.m_material.lock() == live; });
                m_keptEdits.push_back({ .m_entry = std::move(entry) });
            }
        }
        return ResolveResult::Resolved;
    }

    bool MaterialPlaySnapshot::ApplyFileValues(const std::filesystem::path& path, const std::shared_ptr<Material>& live) const {
        const std::shared_ptr<Material> fromFile = ReadFileMaterial(path);
        if (fromFile == nullptr) {
            return false;
        }
        const Material before = *live;
        *live = *fromFile; // 部品が描く間だけ書く値は、今の物のまま残る（Material の代入の決まり）
        const MaterialState state = ReadMaterialState(*live, *m_assets);
        if (!state.m_unresolved.empty() || CompareWithSource(m_readSource(path), state.m_text) != SourceState::Same) {
            *live = before;
            return false;
        }
        return true;
    }

    bool MaterialPlaySnapshot::HandleOutsideChange(Entry& entry) {
        const bool isChanged = !IsSameFileText(m_readSource(entry.m_path), entry.m_sourceText);
        if (!isChanged && !entry.m_copyDiffers) {
            return false;
        }
        const std::shared_ptr<Material> live = FindLiveMaterial(entry.m_key);
        const bool hadEdits = HadEditsAtPlayStart(entry);
        if (!hadEdits && !entry.m_copyDiffers) {
            if (live == nullptr) {
                return true; // 使う物が無く、失う編集も無い（次に読む時に、新しいファイルを読む。消えたファイルも作らない）
            }
            if (ApplyFileValues(entry.m_path, live)) {
                // 編集が無ければ、外のファイルを使う（M1 の A）
                ENGINE_LOG_INFO(std::format("The material asset {} was changed outside the editor during play; its file values are used.", PathToUtf8(entry.m_path)));
                return true;
            }
        }
        if (live == nullptr && !hadEdits) {
            return true; // 写しだけが違った物でも、使う物が無く、失う編集も無い
        }
        // 未保存の編集があったか、ファイルが無い・壊れた・元と写しが違った。▷ の値のまま、両方残して選ぶ（保存を止める）
        AddFailure({ .m_path = entry.m_path, .m_key = entry.m_key, .m_reason = FailureReason::FileChangedOutside, .m_entry = std::move(entry), .m_savedEntry = std::nullopt,
            .m_material = live });
        return true;
    }

    bool MaterialPlaySnapshot::IsFailureInUse(std::size_t index) const {
        return index < m_failures.size() && FindLiveMaterial(m_failures[index].m_key) != nullptr;
    }

    std::size_t MaterialPlaySnapshot::CountBlockingFailures() const {
        std::size_t count = 0;
        for (std::size_t i = 0; i < m_failures.size(); ++i) {
            count += IsFailureInUse(i) ? 1 : 0;
        }
        return count;
    }

    bool MaterialPlaySnapshot::IsFailedMaterial(const std::shared_ptr<Material>& material) const {
        return std::ranges::any_of(m_failures, [&material](const Failure& failure) {
            return failure.m_material.lock() == material || (failure.m_entry && failure.m_entry->m_material.lock() == material);
        });
    }

    bool MaterialPlaySnapshot::HasFailed(const std::filesystem::path& key) const { return std::ranges::find(m_failures, key, &Failure::m_key) != m_failures.end(); }

    void MaterialPlaySnapshot::AddFailure(Failure failure) {
        if (HasFailed(failure.m_key)) {
            return; // 前の写しを残す（新しい値で上書きしない）
        }
        // 写しは物を強く持たない（値は写しにある。R5 の段 3）
        for (std::optional<Entry>* const entry : { &failure.m_entry, &failure.m_savedEntry }) {
            if (*entry) {
                (*entry)->m_unsavedMaterial.reset();
            }
        }
        ENGINE_LOG_WARN(std::format("The material asset {} cannot be restored automatically: {}. It is not changed until you choose its values (File > Material check), "
            "and scenes are not saved while it is in use.", PathToUtf8(failure.m_path), DescribeFailure(failure.m_reason)));
        m_failures.push_back(std::move(failure));
    }

    void MaterialPlaySnapshot::KeepUnsaved(const Entry& entry) {
        if (entry.m_unsavedMaterial != nullptr && std::ranges::find(m_unsavedMaterials, entry.m_unsavedMaterial, &UnsavedMaterial::m_material) == m_unsavedMaterials.end()) {
            m_unsavedMaterials.push_back({ .m_path = entry.m_path, .m_key = entry.m_key, .m_material = entry.m_unsavedMaterial });
        }
    }

    void MaterialPlaySnapshot::ReleaseUnsaved() {
        std::erase_if(m_unsavedMaterials, [this](const UnsavedMaterial& unsaved) {
            if (HasFailed(unsaved.m_key)) {
                return false; // 値が正しいと言えないので、ファイルと同じでも、別の物に替わっても持つ
            }
            if (FindLiveMaterial(unsaved.m_key) != unsaved.m_material) {
                return true; // 別の物に替わったか、別のパスへ移った
            }
            // ファイルに書けない参照があれば、文字が同じでも、ファイルと同じとは言えない
            const MaterialState state = ReadMaterialState(*unsaved.m_material, *m_assets);
            return state.m_unresolved.empty() && CompareWithSource(m_readSource(unsaved.m_path), state.m_text) == SourceState::Same;
        });
    }

    void MaterialPlaySnapshot::MoveUnsavedToKeptEdits() {
        std::erase_if(m_unsavedMaterials, [this](const UnsavedMaterial& unsaved) {
            if (HasFailed(unsaved.m_key)) {
                return true; // 戻せない物は、印が今の値の写し（m_stoppedEntry）を持つので、物を放す（R5 の段 3）
            }
            // 先に値の写しを作り、作れてから物を放す（写しは物を強く持たない）
            Entry entry = MakeEntry(unsaved.m_path, unsaved.m_material);
            entry.m_unsavedMaterial.reset();
            std::erase_if(m_keptEdits, [&unsaved](const KeptEdit& edit) { return edit.m_entry.m_material.lock() == unsaved.m_material; });
            m_keptEdits.push_back({ .m_entry = std::move(entry) });
            return true;
        });
    }

    MaterialPlaySnapshot::Entry MaterialPlaySnapshot::MakeEntry(const std::filesystem::path& path, const std::shared_ptr<Material>& material) const {
        MaterialState state = ReadMaterialState(*material, *m_assets);
        Entry entry;
        entry.m_path = path;
        entry.m_key = MakeMaterialKey(path);
        entry.m_sourceText = m_readSource(path);
        entry.m_sourceState = CompareWithSource(entry.m_sourceText, state.m_text);
        entry.m_json = std::move(state.m_json);
        entry.m_text = std::move(state.m_text);
        entry.m_unresolved = std::move(state.m_unresolved);
        auto values = std::make_shared<Material>(*material); // 部品が描く間だけ書く値は写らない
        if (entry.m_unresolved.empty()) {
            // 戻す時に参照から読み直すので、持たない（使わないテクスチャと GPU の資源を、再生の間に残さない）
            values->SetBaseColorTexture(nullptr);
            values->SetToonTexture(nullptr);
            values->SetSphereTexture(nullptr);
            values->SetNormalTexture(nullptr);
            values->SetMetallicRoughnessTexture(nullptr);
            values->SetOcclusionTexture(nullptr);
            values->SetEmissiveTexture(nullptr);
            values->SetMossTexture(nullptr);
        }
        entry.m_values = std::move(values);
        entry.m_material = material;
        if (entry.m_sourceState != SourceState::Same) {
            entry.m_unsavedMaterial = material;
        }
        return entry;
    }
#endif
} // namespace Engine
