#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Engine/Graphics/MeshData.h"
#include "Engine/Graphics/Resources/MeshLodBuildSettings.h"
#include "Engine/Platform/WorkerThreads.h"

namespace Engine {
    /// @brief 作る段の数の上限（段 0 は元の Mesh なので、LodGroup の 8 段のうち 7 段。DOD-2 の ⑥）。
    inline constexpr std::size_t kMaxMeshLodBuildLevels = 7;

    /// @brief 置き場のファイルの形の版。形か、粗くする決まり（MeshSimplifier と使う設定）を変えたら 1 つ進める（名前に入るので、古いファイルは読まれない）。
    inline constexpr std::uint32_t kMeshLodCacheVersion = 1;

    /// @brief 段の作り方が使えるか（割合が 1〜kMaxMeshLodBuildLevels 個で、有限、0 より大きく 1 より小さく、狭義の減少）。
    [[nodiscard]] bool IsValidMeshLodBuildSettings(const MeshLodBuildSettings& settings);

    /// @brief バイト列の要約を続ける（FNV-1a 64 ビット。壊れと中身の変わりを見るためで、暗号の強さは無い）。
    /// @param bytes 足すバイト列
    /// @param hash  前の値（初めは既定の値）
    /// @return 足した後の値
    [[nodiscard]] std::uint64_t HashMeshLodBytes(std::string_view bytes, std::uint64_t hash = 0xcbf29ce484222325ull);

    /// @brief 置き場のファイルの名前（"<中身の要約 16 桁>_<作り方と版の要約 16 桁>.meshlod"）。元のファイルか作り方か版が変わると、別の名前になる。
    /// @param contentHash 元のファイルの中身の要約
    /// @param settings    段の作り方
    [[nodiscard]] std::string MakeMeshLodCacheFileName(std::uint64_t contentHash, const MeshLodBuildSettings& settings);

    /// @brief 元の材料から、粗い段の材料を作る（段ごとに元の材料から MeshSimplifier で減らす。CPU だけ。どのスレッドで呼んでもよい）。
    /// @param source     元の材料（スキン・モーフ・物理の無い物。LodGroup はスキンの物に使えないため）
    /// @param settings   段の作り方
    /// @param cancelFlag 立つと、次の段の前に std::nullopt で戻る（nullptr なら見ない）
    /// @return 粗い段の材料（段 1 から順）。前の段より減らなくなったら、そこで打ち切る（0 個もある）。作り方か材料が使えない・取り消しは std::nullopt
    ///         （取り消し以外は Error を出す）
    [[nodiscard]] std::optional<std::vector<MeshSourceData>> TryBuildMeshLods(const MeshSourceData& source, const MeshLodBuildSettings& settings,
        const std::atomic<bool>* cancelFlag = nullptr);

    /// @brief 段の材料を、置き場のファイルの中身にする（頂点・インデックス・サブメッシュ・輪郭線の倍率と、終わりに要約）。
    /// @param levels 段の材料（0〜kMaxMeshLodBuildLevels 個。スキンなどの表は書かない）
    [[nodiscard]] std::string SerializeMeshLods(std::span<const MeshSourceData> levels);

    /// @brief 置き場のファイルの中身を読む。
    /// @param bytes ファイルの中身
    /// @return 段の材料（0 個もある）。印・版・長さ・要約・材料のどれかが合わなければ std::nullopt（ログは呼んだ側が出す。材料の誤りだけは ValidateMeshSource が Error を出す）
    [[nodiscard]] std::optional<std::vector<MeshSourceData>> TryParseMeshLods(std::string_view bytes);

    /// @brief 段を作る仕事。
    struct MeshLodBuildJob final {
        std::uint64_t m_id = 0;                                  ///< 頼む側が振る番号（結果を仕事に結ぶ）
        std::vector<std::filesystem::path> m_sourceFiles;        ///< 中身の要約に入れるファイル（1 つ以上。glTF なら .gltf と .bin など。書いた順に読む）
        std::filesystem::path m_cacheFolder;                     ///< 置き場のフォルダ（無ければ作る）
        /// 1 つ目のファイルの中身から、要約に足すファイルを返す口（.gltf の外の .bin。働き手のスレッドで呼ぶ。空なら足さない）
        std::function<std::vector<std::filesystem::path>(std::string_view)> m_listExtraFiles;
        MeshLodBuildSettings m_settings;                         ///< 段の作り方
        std::function<std::optional<MeshSourceData>()> m_loadSource; ///< 置き場に無いときだけ、働き手のスレッドで呼ぶ（元の材料を読む口）
        std::shared_ptr<std::atomic<bool>> m_cancelFlag;         ///< 取り消しの印（nullptr なら取り消さない）
        bool m_shouldPrepare = false;                            ///< 段を Mesh の材料まで作るか（true なら結果は m_preparedLevels。主のスレッドを止めないため）
        bool m_shouldBuildMeshlets = false;                      ///< m_shouldPrepare のとき、メッシュレットも作るか
    };

    /// @brief 段を作る仕事の結果。
    struct MeshLodBuildResult final {
        std::uint64_t m_id = 0;
        bool m_isCancelled = false;           ///< 取り消された（m_levels は空）
        bool m_isFromCache = false;           ///< 置き場から読んだ
        std::vector<MeshSourceData> m_levels; ///< 粗い段の材料（段 1 から順。失敗か、減らせないか、m_shouldPrepare の仕事なら空）
        std::vector<PreparedMeshData> m_preparedLevels; ///< m_shouldPrepare の仕事の、Mesh の材料（段 1 から順。作れない段から後は持たない）
        std::string m_error;                  ///< 失敗の文（空なら成功。Error のログは働き手が出してある）
    };

    /// @brief 段を作る働き手（スレッド 1 本。重い形は 1 段に数秒かかるので、読み込みの働き手を止めないよう別に持つ。DOD-2 の ⑥）。
    /// @note  GPU の物と Scene に触れない（FW12-THR-001）。Submit と TakeResults と Finalize は主のスレッドから呼ぶ（WorkerThreads の決まり）。
    ///        置き場に同じ名前のファイルがあれば読むだけ。壊れていれば Warn を出して作り直す。書けなくても結果は返す（Warn）。
    class MeshLodBuildWorker final {
    public:
        MeshLodBuildWorker() = default;
        ~MeshLodBuildWorker(); ///< Finalize を呼ぶ（CPP-OWN-004）
        MeshLodBuildWorker(const MeshLodBuildWorker&) = delete;
        MeshLodBuildWorker& operator=(const MeshLodBuildWorker&) = delete;

        /// @brief スレッドを 1 本作る（名前は "FW12 MeshLod 0"）。作成済みなら何もせず true。
        [[nodiscard]] bool Initialize();

        /// @brief 残りの仕事を待ってからスレッドを止める（取り消しの印が立った仕事はすぐ戻る。途中の 1 段は終わるまで待つ）。何度呼んでもよい。
        void Finalize();

        /// @brief 仕事を 1 件渡す。Initialize の前と Finalize の後は、その場で行う。
        void Submit(MeshLodBuildJob job);

        /// @brief 届いた結果を全部受け取る（届いた順）。
        [[nodiscard]] std::vector<MeshLodBuildResult> TakeResults();

        /// @brief 働き手のスレッドがあるか。
        [[nodiscard]] bool IsInitialized() const { return m_threads.GetThreadCount() > 0; }

    private:
        /// @brief 仕事を 1 件行い、結果を列に入れる。
        void Execute(const MeshLodBuildJob& job);

        std::mutex m_resultMutex;                  ///< m_results の鍵
        std::vector<MeshLodBuildResult> m_results; ///< 届いた結果（届いた順）
        WorkerThreads m_threads;                   ///< 最後に置く（壊すときに最初に止まる）
    };
} // namespace Engine
