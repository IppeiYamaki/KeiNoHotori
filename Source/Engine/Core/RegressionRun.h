#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Engine {
    /// @brief 性能と描画の回帰テストの組（組のファイル .json の中身。環境変数 FW12_REGRESSION_CASE で渡す。Backlog の 11）。
    /// @note  フレームの番号は、場面のフレームの番号（最初の Scene が今の Scene になったフレームが 0）。ウォームアップは 0〜m_warmUpFrames - 1、計測は
    ///        その後の m_measureFrames、撮るフレーム（m_shots）は計測の後（m_warmUpFrames + m_measureFrames 以上）だけ置ける（撮る分を計測に入れない）。
    struct RegressionCase {
        std::string m_scene;                      ///< 最初の Scene の名前（Game が名前から作る。見本は DemoScene と撮影用の Demo<名前>Scene）
        int m_width = 1280;                       ///< 窓のクライアント領域の幅（画素）
        int m_height = 720;                       ///< 同じく高さ
        std::uint32_t m_msaaSampleCount = 4;      ///< 場面の的の MSAA のサンプルの数（GPU が扱えなければ下がる。実際の数は run.json に書く）
        bool m_isVSyncEnabled = false;            ///< VSync
        double m_fixedStepSeconds = 1.0 / 30.0;   ///< 1 フレームの固定の秒（Time::TickFixed）
        std::uint32_t m_seed = 0;                 ///< 乱数の種（記録するだけ。今の場面の乱数は手続きの形の種で決まっている）
        std::uint32_t m_warmUpFrames = 120;       ///< ウォームアップのフレームの数
        std::uint32_t m_measureFrames = 600;      ///< 計測のフレームの数（1 以上）
        std::vector<std::uint32_t> m_shots;       ///< 撮る場面のフレームの番号（小さい順。重なりなし）
        std::uint32_t m_loadTimeoutFrames = 1800; ///< 最初の Scene が今の Scene になるまで待つフレームの数の上限（越えたら失敗）
        std::string m_sourceText;                 ///< 組のファイルの元の文（run.json にそのまま入れる）
    };

    /// @brief 組のファイルの文を読む。
    /// @param text     組のファイルの中身（JSON のオブジェクト。scene は必須。ほかは省けば既定の値。知らない名前は誤りにする（書き間違いで既定の値のまま測らないため））
    /// @param outError 失敗したときの理由（英文の 1 行）
    /// @return 読めた組。失敗なら std::nullopt
    [[nodiscard]] std::optional<RegressionCase> TryParseRegressionCase(std::string_view text, std::string* outError = nullptr);

    /// @brief 回帰テストの段。
    enum class RegressionPhase : std::uint8_t {
        Loading, ///< 最初の Scene が今の Scene になるのを待つ
        WarmUp,  ///< ウォームアップ（測らない）
        Measure, ///< 計測（フレームごとの値を貯める）
        Shots,   ///< 撮影（計測の後。測らない）
        Done,    ///< 終わった
        Failed,  ///< 失敗した（理由は GetFailureReason）
    };

    /// @brief 段の名前（英語。run.json とログに出す）。
    [[nodiscard]] std::string_view GetRegressionPhaseName(RegressionPhase phase);

    /// @brief 1 フレームの区切りの値（FrameTimings の区切りの名前と、このフレームの CPU と GPU の ms。値が無ければ負）。
    struct RegressionSectionSample {
        std::string_view m_name;
        double m_cpuMilliseconds = -1.0;
        double m_gpuMilliseconds = -1.0;
    };

    /// @brief 1 フレームにすること（BeginFrame が返す）。
    struct RegressionFrameAction {
        RegressionPhase m_phase = RegressionPhase::Loading; ///< このフレームの段
        std::optional<std::uint32_t> m_shotFrame;           ///< このフレームを撮るなら、場面のフレームの番号
        bool m_shouldQuit = false;                          ///< このフレームの終わりでアプリを終える（最後の撮影のフレームか、失敗）
    };

    /// @brief 起動と環境の値（run.json に書く。Application が集める）。
    struct RegressionEnvironment {
        std::string m_adapterName;
        std::uint32_t m_vendorId = 0;
        std::uint32_t m_deviceId = 0;
        std::string m_driverVersion = "unknown";
        std::string m_buildConfiguration = "unknown"; ///< Debug / Development / Release
        std::string m_buildCommit = "unknown";        ///< ENGINE_DEBUG_TOOLS の構成だけ分かる（Release は LT12 の台本が写しのコミットを書く）
        int m_outputWidth = 0;                        ///< 場面を描いた出力の大きさ（Release は裏のバッファ、Debug と Development は Game の窓の中身）
        int m_outputHeight = 0;
        std::uint32_t m_msaaSampleCount = 0; ///< 実際のサンプルの数
        bool m_isVSyncEnabled = false;
        double m_initializeMilliseconds = -1.0;          ///< Application::Initialize の時間
        double m_processToFirstFrameMilliseconds = -1.0; ///< プロセスが始まってから、最初のフレームを描き終えるまで
        bool m_isPipelineCacheEnabled = false;           ///< PSO のディスクのキャッシュを使ったか（12）
        std::uint32_t m_pipelinesLoaded = 0;             ///< キャッシュから読んだ PSO の数（PipelineStateCache の表の物。12）
        std::uint32_t m_pipelinesCompiled = 0;           ///< ドライバーに作らせた PSO の数
        double m_pipelineCreateMilliseconds = 0.0;       ///< PSO を作る（読む）のにかかった時間の合計
        bool m_isTextureCacheEnabled = false;            ///< 画像の変換の置き場を使ったか（Backlog の 18）
        std::uint32_t m_texturesLoaded = 0;              ///< 置き場から読んだ画像の数
        std::uint32_t m_texturesConverted = 0;           ///< 元の画像を解いてミップを作った数
        double m_textureLoadMilliseconds = 0.0;          ///< 置き場から読むのにかかった時間の合計
        double m_textureConvertMilliseconds = 0.0;       ///< 元の画像を解いてミップを作るのにかかった時間の合計
    };

    /// @brief 性能と描画の回帰テストの段を進め、計測の値を貯め、出力（frames.csv と run.json）の文を作る状態の機械（D3D12 に触れない。Tests12 で確かめる）。
    /// @note  Application が毎フレーム BeginFrame → （計測の段なら）RecordFrame の順に呼ぶ。撮る・終えるは返した RegressionFrameAction に従って Application がする。
    class RegressionRun final {
    public:
        explicit RegressionRun(RegressionCase regressionCase);

        /// @brief フレームの初めに呼ぶ（Scene の切り替えを当てた後）。
        /// @param isSceneReady 最初の Scene が今の Scene で、切り替えの予約が無いか
        /// @param pendingLoads 裏読みを待っている資産の数（計測を始めるフレームの値を run.json に書く。数えられない構成（Release）は std::nullopt）
        [[nodiscard]] RegressionFrameAction BeginFrame(bool isSceneReady, std::optional<std::size_t> pendingLoads);

        /// @brief 計測の段のフレームの終わりに、そのフレームの値を足す（ほかの段では何もしない）。
        /// @param frameMilliseconds 1 フレームの CPU の時間（壁時計。前のフレームの終わりから、このフレームの終わりまで）
        /// @param sections          区切りごとの値（名前は最初に出た順に列になる）
        void RecordFrame(double frameMilliseconds, std::span<const RegressionSectionSample> sections);

        /// @brief 失敗にする（もう失敗か終わっていれば何もしない）。
        void Fail(std::string reason);

        /// @brief Draw の後に、そのフレームの時間を起動の値に足す（読み込みの段と、場面のフレーム 0 からウォームアップの終わりまで。ウォームアップが 0 の組も場面の
        ///        フレーム 0 は入れる。12 の PSO の初描画の比べに使う）。
        void RecordStartupFrame(double frameMilliseconds);

        [[nodiscard]] const RegressionCase& GetCase() const { return m_case; }
        [[nodiscard]] RegressionPhase GetPhase() const { return m_phase; }
        [[nodiscard]] bool IsFailed() const { return m_phase == RegressionPhase::Failed; }
        [[nodiscard]] bool IsCompleted() const { return m_phase == RegressionPhase::Done; }
        [[nodiscard]] const std::string& GetFailureReason() const { return m_failureReason; }
        [[nodiscard]] std::size_t GetRecordedFrameCount() const { return m_rows.size(); }

        /// @brief 計測の段のフレームごとの値の CSV（1 行目は列の名前: frame、frame_ms、gpu_frame_ms、<区切り>_cpu_ms、<区切り>_gpu_ms …。値の無い所は空）。
        /// @param gpuFrameSectionName GPU の 1 フレームの時間に使う区切りの名前（FrameTimings の Frame）
        [[nodiscard]] std::string BuildFramesCsv(std::string_view gpuFrameSectionName) const;

        /// @brief run.json の文（環境、組、段、終わり方、読み込みの値）。
        [[nodiscard]] std::string BuildRunJson(const RegressionEnvironment& environment) const;

    private:
        struct Row {
            std::uint32_t m_sceneFrame = 0;
            double m_frameMilliseconds = 0.0;
            std::vector<double> m_cpu; ///< 列の順（m_sectionNames）。無ければ負
            std::vector<double> m_gpu;
        };

        [[nodiscard]] std::size_t FindOrAddSection(std::string_view name);

        RegressionCase m_case;
        RegressionPhase m_phase = RegressionPhase::Loading;
        std::string m_failureReason;
        std::uint32_t m_loadingFrames = 0; ///< 読み込みの段のフレームの数
        std::uint32_t m_sceneFrame = 0;    ///< 今のフレームの場面のフレームの番号（読み込みの段の間は 0）
        bool m_hasSceneStarted = false;
        std::size_t m_nextShot = 0; ///< 次に撮る m_case.m_shots の添え字
        std::optional<std::size_t> m_pendingLoadsAtMeasureStart;
        double m_maxStartupFrameMilliseconds = 0.0;  ///< 読み込みの段とウォームアップの段の、最大のフレームの時間
        double m_firstSceneFrameMilliseconds = -1.0; ///< 場面のフレーム 0 の時間（Scene が入った最初のフレーム）
        std::vector<std::string> m_sectionNames;
        std::vector<Row> m_rows;
    };
} // namespace Engine
