#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "Engine/Graphics/TextureData.h"

// D3D12 の型を含まない（CPU の段。裏読みの働き手と Tests12 も使う。Backlog の 18）
namespace Engine {
    /// @brief 置き場のファイルの形の版。ファイルの形か、ミップの作り方（BuildRgba8MipLevels）か、画像の解き方を変えたら 1 つ進める（名前と見出しに入るので、
    ///        古いファイルは読まれない）。
    inline constexpr std::uint32_t kTextureCacheVersion = 1;

    /// @brief 置き場の合計の上限の既定（4 GiB。越えたら、最後に使った時刻の古い物から消す）。
    inline constexpr std::uint64_t kDefaultTextureCacheLimitBytes = 4ull * 1024 * 1024 * 1024;

    /// @brief 速い 64 ビットの要約（32 バイトずつ、4 本の値に 8 バイトずつ並べて混ぜ、終わりに 4 本をまとめて長さと余りを混ぜる。壊れと中身の変わりを見る
    ///        ためで、暗号の強さは無い）。4 本は互いに待たないので、1 本で混ぜるより速い（85 MB で約 10 ms の見込み）。
    /// @note  分けて Add しても、まとめて Add しても同じ値になる。
    class TextureCacheHasher final {
    public:
        TextureCacheHasher();

        /// @brief バイト列を足す。
        void Add(std::span<const std::uint8_t> bytes);

        /// @brief 今までに足したバイト列の要約（足すのを続けてもよい）。
        [[nodiscard]] std::uint64_t Finish() const;

    private:
        /// @brief 32 バイトを 4 本の値に混ぜる。
        void MixStripe(const std::uint8_t* stripe);

        std::array<std::uint64_t, 4> m_lanes{};
        std::uint64_t m_length = 0;
        std::array<std::uint8_t, 32> m_pending{};
        std::size_t m_pendingCount = 0;
    };

    /// @brief バイト列の要約（TextureCacheHasher で 1 回に足した物）。
    [[nodiscard]] std::uint64_t HashTextureCacheBytes(std::span<const std::uint8_t> bytes);

    /// @brief 置き場のファイルの名前（"<元の中身の要約 16 桁>_<作り方と版の要約 16 桁>.texcache"）。元の画像か、色の空間か、ミップを作るかか、版が変わると、別の名前になる。
    /// @param contentHash 元の画像のファイル（か、埋め込みの画像のバイト）の要約
    /// @param colorSpace  色の空間（ミップの平均の仕方が変わる）
    /// @param hasMips     ミップを作るか
    [[nodiscard]] std::string MakeTextureCacheFileName(std::uint64_t contentHash, TextureColorSpace colorSpace, bool hasMips);

    /// @brief TextureData を置き場のファイルの中身にする（見出し・段ごとの開始位置と長さ・段 0 から順の RGBA8・終わりに要約）。
    /// @param data        書く中身（TryPrepareTextureData の物）
    /// @param contentHash 元の要約（見出しに入れ、読むときに名前と合わせて確かめる）
    /// @param hasMips     ミップを作った物か
    [[nodiscard]] std::vector<std::uint8_t> SerializeTextureCache(const TextureData& data, std::uint64_t contentHash, bool hasMips);

    /// @brief 置き場のファイルの中身を読む。
    /// @param bytes       ファイルの中身
    /// @param contentHash 期待する元の要約
    /// @param colorSpace  期待する色の空間
    /// @param hasMips     期待するミップの有無
    /// @param outReason   読めないときの理由（ログ用。nullptr なら書かない）
    /// @return 中身。印・版・大きさ・段・長さ・要約のどれかが合わなければ std::nullopt（ログは出さない）
    [[nodiscard]] std::optional<TextureData> TryParseTextureCache(std::span<const std::uint8_t> bytes, std::uint64_t contentHash, TextureColorSpace colorSpace, bool hasMips,
        std::string* outReason = nullptr);

    /// @brief 置き場の数（終わりの Info の 1 行と、回帰テストの run.json に書く）。
    struct TextureCacheStats final {
        bool m_isEnabled = false;             ///< 置き場を使ったか（環境変数 FW12_ASSET_CACHE=0 か、利用者のフォルダが無ければ使わない）
        std::uint32_t m_loadedCount = 0;      ///< 置き場から読んだ数
        std::uint32_t m_convertedCount = 0;   ///< 元の画像を解いてミップを作った数（置き場を使わないときも数える）
        std::uint32_t m_writtenCount = 0;     ///< 置き場に書いた数
        std::uint32_t m_brokenCount = 0;      ///< 壊れていて捨てた数
        std::uint32_t m_writeFailedCount = 0; ///< 書けなかった数
        double m_loadMilliseconds = 0.0;      ///< 置き場から読むのにかかった時間の合計（元のファイルの要約を含む）
        double m_convertMilliseconds = 0.0;   ///< 元の画像を解いてミップを作るのにかかった時間の合計（書く時間は含まない）
        double m_writeMilliseconds = 0.0;     ///< 置き場に書くのにかかった時間の合計
    };

    /// @brief 画像の変換（WIC で解いてミップを作る）の結果を、利用者のフォルダに置いて次から読む置き場（Backlog の 18）。
    /// @note  Open と Close は主のスレッドから呼ぶ。TryLoad・Store・Record* は、どのスレッドからでも呼べる（ファイルごとに名前が違い、同じ名前を 2 つの
    ///        スレッドが同時に書いても、TryWriteFileAtomically でどちらかが残るか、片方が書けないだけ）。数は std::atomic で持つ。
    ///        消しても次に読むときに作り直す物なので、設定やセーブと違い .bak を作らない（FW12-SAV-001 の対象の外）。
    class TextureCache final {
    public:
        TextureCache() = default;
        TextureCache(const TextureCache&) = delete;
        TextureCache& operator=(const TextureCache&) = delete;

        /// @brief 置き場を開く（フォルダが無ければ作る）。合計が上限を越えていれば、最後に使った時刻の古い物から消す。
        /// @param folder     置き場のフォルダ（空なら使わない）
        /// @param limitBytes 合計の上限
        void Open(std::filesystem::path folder, std::uint64_t limitBytes = kDefaultTextureCacheLimitBytes);

        /// @brief 置き場を使うか（Open に空でないフォルダを渡し、作れた）。
        [[nodiscard]] bool IsEnabled() const { return !m_folder.empty(); }

        /// @brief 置き場のフォルダ（使わなければ空）。
        [[nodiscard]] const std::filesystem::path& GetFolder() const { return m_folder; }

        /// @brief 置き場から読む。無ければ std::nullopt（ログなし）。壊れていれば Warn を出してファイルを消し、std::nullopt。読めたら、最後に使った時刻を今にする。
        /// @param contentHash 元の要約
        /// @param colorSpace  色の空間
        /// @param hasMips     ミップを作るか
        /// @param sourceName  ログに書く元の名前（Game が書いたパスか「モデルのパス#images/番号」）
        /// @param elapsedMilliseconds 元の要約にかかった時間（読めたときの時間に足す）
        [[nodiscard]] std::optional<TextureData> TryLoad(std::uint64_t contentHash, TextureColorSpace colorSpace, bool hasMips, const std::filesystem::path& sourceName,
            double elapsedMilliseconds = 0.0);

        /// @brief 置き場に書く。書けなければ、走らせの中で最初の 1 回だけ Warn を出す（読み取り専用のフォルダなどで、画像ごとに出さない）。
        void Store(std::uint64_t contentHash, const TextureData& data, bool hasMips, const std::filesystem::path& sourceName);

        /// @brief 元の画像を解いてミップを作った時間を足す（置き場を使わないときも呼ぶ。数を比べるため）。
        void RecordConversion(double milliseconds);

        /// @brief 今までの数。
        [[nodiscard]] TextureCacheStats GetStats() const;

        /// @brief フォルダの中の置き場のファイル（*.texcache）を、合計が上限以下になるまで、最後に使った時刻の古い物から消す。
        /// @return 消した数
        static std::uint32_t TrimFolder(const std::filesystem::path& folder, std::uint64_t limitBytes);

    private:
        /// @brief 時間（ms）を、0.001 ms の刻みの整数で足す（std::atomic<double> の足し算を避ける）。
        static void AddMilliseconds(std::atomic<std::uint64_t>& total, double milliseconds);

        std::filesystem::path m_folder; ///< Open で決め、後は読むだけ
        std::atomic<std::uint32_t> m_loadedCount{ 0 };
        std::atomic<std::uint32_t> m_convertedCount{ 0 };
        std::atomic<std::uint32_t> m_writtenCount{ 0 };
        std::atomic<std::uint32_t> m_brokenCount{ 0 };
        std::atomic<std::uint32_t> m_writeFailedCount{ 0 };
        std::atomic<std::uint64_t> m_loadMicroseconds{ 0 };
        std::atomic<std::uint64_t> m_convertMicroseconds{ 0 };
        std::atomic<std::uint64_t> m_writeMicroseconds{ 0 };
        std::atomic<bool> m_hasWarnedWriteFailure{ false };
    };
} // namespace Engine
