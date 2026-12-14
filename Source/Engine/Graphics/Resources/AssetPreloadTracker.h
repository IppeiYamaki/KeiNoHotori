#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#include "Engine/Graphics/Resources/AssetPreload.h"

namespace Engine {
    class Mesh;
    class MotionClip;
    class SoundClip;
    class Texture;
    enum class AssetLoadKind : std::uint8_t;

    /// @brief 裏読みの持ち手の共有の状態（PreloadHandle の全部の写しが持つ。主のスレッドだけが触る。8e の ②。帳簿と一緒に Tests12 で試すため、
    ///        8e のレビュー（T5）で AssetManager.cpp から出した。Game は使わない。持ち手の口だけを使う）。
    /// @note  中の資産（Texture と Mesh など）を強く持つ。Game が持ち手を持つなら、Texture を直に持つときと同じく IGame::OnFinalize までに手放す
    ///        （GraphicsDevice の Finalize の後に壊すと、Texture と Mesh の Destroy が壊れたデバイスを触る）。
    struct PreloadState final {
        /// @brief 1 つの頼みの項目。
        struct Item final {
            AssetRequestKind m_kind = AssetRequestKind::Texture;
            bool m_isDone = false;
            bool m_isFailed = false;
            bool m_isMeshDone = false;                             ///< Model: 形が済んだか（材質のテクスチャを待つ間は、済んだに数えない）
            std::uint32_t m_pendingTextureCount = 0;               ///< Model: 結果を待っている材質のテクスチャの数
            std::shared_ptr<Texture> m_texture;                    ///< Texture: 読んだ物（読めなければ nullptr）
            std::shared_ptr<Mesh> m_mesh;                          ///< Mesh と Model: 読んだ物
            std::shared_ptr<const MotionClip> m_motion;            ///< Motion: 読んだ物
            std::shared_ptr<const SoundClip> m_sound;              ///< Sound: 読んだ物
            std::vector<std::shared_ptr<Texture>> m_modelTextures; ///< Model: 読めた材質のテクスチャ（外のファイルの物と、glTF の埋め込みの画像の物。後の LoadModel がキャッシュに当たる）
        };

        std::vector<Item> m_items;
        std::uint32_t m_completedCount = 0;
        std::uint32_t m_failedCount = 0; ///< 失敗として済んだ項目の数（Model の材質のテクスチャと、.mtl と glTF の埋め込みの画像の失敗は数えない）
        bool m_isCancelled = false;
        std::chrono::steady_clock::time_point m_startTime; ///< RequestPreload を呼んだ時（済んだときの Info に出す時間）
        double m_workerMilliseconds = 0.0;                 ///< 働き手の CPU の段の時間の合計（分け合った仕事は、それぞれに足す）
        double m_mainMilliseconds = 0.0;                   ///< 主の GPU の段の時間の合計（束を閉じる前まで。予算と比べる時間。その Update で進んだ持ち手に足す）
        double m_mainWaitMilliseconds = 0.0;               ///< 束を閉じる End の待ちの合計（写しの終わりと、直接のキューの前のフレームの仕事。予算の外）
        std::uint32_t m_mainFrameCount = 0;                ///< GPU の段で進んだ Update の数
        std::uint64_t m_fileBytes = 0;                     ///< 読んだファイルの大きさの合計（Model は形のファイルと、裏読みした材質のテクスチャ。.mtl と .gltf の外の .bin は入らない。
                                                           ///< ファイルがあれば、解けなかった物も入る）
        std::thread::id m_ownerThread;                     ///< 作ったスレッド（主。持ち手の口のアサート）

        /// @brief 項目を済ませる（2 回目は何もしない）。
        /// @param item     済ませる項目（m_items の要素）
        /// @param isFailed 失敗として済ませるか
        void Complete(Item& item, bool isFailed);

        /// @brief 全部済んだか（取り消したら済んだとみなす）。
        [[nodiscard]] bool IsFinished() const { return m_isCancelled || m_completedCount == m_items.size(); }

        /// @brief Model の項目の形が済んだ（この後、材質のテクスチャを頼む）。
        void MarkModelMeshDone(std::size_t itemIndex) { m_items[itemIndex].m_isMeshDone = true; }

        /// @brief Model の項目が、材質のテクスチャの仕事を 1 つ待つ（AssetManager::RequestModelTextures が仕事を渡したとき）。
        void AddPendingModelTexture(std::size_t itemIndex) { ++m_items[itemIndex].m_pendingTextureCount; }

        /// @brief Model の項目の材質のテクスチャが 1 つ届いた。形が済み、待ちが 0 になれば項目を済ませる。
        /// @param texture 読んだ物（読めなければ nullptr。読めなくても Model は失敗にしない。後の LoadModel は白で描く）
        void OnModelTextureArrived(std::size_t itemIndex, std::shared_ptr<Texture> texture);

        /// @brief Model の項目の形が済み、材質のテクスチャを全部待ち終えていれば済ませる（形が読めなかったら失敗）。
        void CompleteModelIfReady(std::size_t itemIndex);
    };

    /// @brief 裏読みの仕事の帳簿（AssetManager が持つ。主のスレッドだけ。GPU とキャッシュに触れない。8e のレビュー（T5）で AssetManager から出し、
    ///        Tests12 で試す）。
    /// @note  同じ種類と鍵の頼みは 1 つの仕事を分け合う。待つ持ち手がいなくなった仕事には取り消しの印を立て（働き手は、始める前と、長い仕事の途中（glTF の埋め込みの画像の区切り、音の解き）で見て、やめる）、
    ///        印の立った仕事は分け合わない（働き手が「取り消した」で返すので、新しく足した待ち手が済まなくなる）。済んだ持ち手を見張り、
    ///        Info を出す物を返す。
    class AssetPreloadTracker final {
    public:
        /// @brief 仕事を待つ 1 つ（持ち手の状態と、その中の項目）。
        struct Waiter final {
            std::weak_ptr<PreloadState> m_state; ///< 持ち手を全部手放すと切れる（切れた待ち手は数えない）
            std::size_t m_itemIndex = 0;         ///< 状態の中の項目の番号
            bool m_isModelTexture = false;       ///< Model の項目が、材質のテクスチャを待つ
        };

        /// @brief 生きている待ち手（TakeJob が返す）。
        struct LiveWaiter final {
            std::shared_ptr<PreloadState> m_state;
            std::size_t m_itemIndex = 0;
            bool m_isModelTexture = false;
        };

        /// @brief 新しく作った仕事（呼ぶ側が働き手に渡す）。
        struct NewJob final {
            std::uint64_t m_id = 0;
            std::shared_ptr<std::atomic<bool>> m_cancelFlag; ///< 働き手と共有する取り消しの印
        };

        /// @brief 結果が届いて、表から外した仕事。
        struct TakenJob final {
            AssetLoadKind m_kind{};
            TextureColorSpace m_textureColorSpace = kDefaultTextureColorSpace; ///< テクスチャの仕事の色の空間（9e1）
            std::filesystem::path m_key;                                       ///< キャッシュの鍵
            std::filesystem::path m_relative;                                  ///< 正規化した相対パス（GPU の段の Add* に渡す）
            std::vector<LiveWaiter> m_liveWaiters;                             ///< 生きている待ち手（手放した状態と取り消した状態は除く。空なら、呼ぶ側は結果を捨てる）
        };

        AssetPreloadTracker();
        ~AssetPreloadTracker();
        AssetPreloadTracker(const AssetPreloadTracker&) = delete;
        AssetPreloadTracker& operator=(const AssetPreloadTracker&) = delete;

        /// @brief 待ち手を足す。同じ種類と鍵の仕事が待っていて、取り消しの印が立っていなければ分け合う。そうでなければ新しい仕事を作り、
        ///        鍵の対応を新しい方に替える（古い方の結果は、届いたら TakeJob が待ち手の無い物として返す）。
        /// @param kind     仕事の種類
        /// @param key      キャッシュの鍵
        /// @param relative 正規化した相対パス（新しい仕事のときだけ覚える）
        /// @param waiter   待ち手
        /// @param textureColorSpace テクスチャの仕事の色の空間（種類と鍵と一緒に、分け合える仕事を決める。ほかの種類は既定の値を渡す。9e1）
        /// @return 新しく作った仕事（呼ぶ側が働き手に渡す）。待っている仕事に足したなら std::nullopt
        [[nodiscard]] std::optional<NewJob> AddWaiter(AssetLoadKind kind, const std::filesystem::path& key, std::filesystem::path relative, Waiter waiter,
            TextureColorSpace textureColorSpace = kDefaultTextureColorSpace);

        /// @brief 待つ持ち手がいなくなった仕事（待ち手の状態が全部、手放されたか取り消された）に、取り消しの印を立てる（AssetManager::Update の頭）。
        void CancelAbandonedJobs();

        /// @brief 結果が届いた仕事を表から外す（鍵の対応は、この仕事を指しているときだけ消す）。
        /// @param id 仕事の番号
        /// @return 外した仕事と生きている待ち手。覚えの無い番号なら std::nullopt
        [[nodiscard]] std::optional<TakenJob> TakeJob(std::uint64_t id);

        /// @brief 全部の仕事に取り消しの印を立てる（AssetManager::Finalize。働き手を止める前）。
        void CancelAllJobs();

        /// @brief 仕事の表、鍵の対応、見張っている持ち手を全部忘れる。
        void Clear();

        /// @brief 結果を待っている仕事の数（取り消しの印が立った物も、結果が届くまで数える）。
        [[nodiscard]] std::size_t GetPendingJobCount() const { return m_jobs.size(); }

        /// @brief 済んだときの Info のために持ち手を見張る（頼みが 0 の持ち手は見張らない。8e のレビュー B2）。
        void Watch(const std::shared_ptr<PreloadState>& state);

        /// @brief 見張っている持ち手のうち、済んだ物を外して返す（取り消した物と、全部の写しを手放した物は、返さずに外す）。
        /// @return Info を出す持ち手（見張った順）
        [[nodiscard]] std::vector<std::shared_ptr<PreloadState>> TakeFinishedStates();

    private:
        /// @brief 結果を待っている仕事。
        struct Job final {
            AssetLoadKind m_kind{};
            TextureColorSpace m_textureColorSpace = kDefaultTextureColorSpace;
            std::filesystem::path m_key;
            std::filesystem::path m_relative;
            std::shared_ptr<std::atomic<bool>> m_cancelFlag; ///< 取り消しの印（働き手と共有。待ち手がいなくなったら CancelAbandonedJobs が立てる）
            std::vector<Waiter> m_waiters;
        };

        std::map<std::uint64_t, Job> m_jobs;                                                                   ///< 鍵は仕事の番号
        std::map<std::tuple<AssetLoadKind, std::filesystem::path, TextureColorSpace>, std::uint64_t> m_jobIds; ///< 種類と鍵と色の空間 → 分け合える仕事の番号
        std::vector<std::weak_ptr<PreloadState>> m_watchedStates;                                              ///< 済んだときの Info を待っている持ち手
        std::uint64_t m_nextJobId = 1;
    };
} // namespace Engine
