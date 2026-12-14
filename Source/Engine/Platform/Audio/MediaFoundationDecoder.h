#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>

#include "Engine/Platform/Audio/SoundClip.h"

namespace Engine {
    /// @brief Media Foundation で解く音の、先に確保する大きさ（バイト）を決める（MediaFoundationDecoder::TryDecode が使う。数で試せるように外に出してある）。
    /// @param durationTicks Media Foundation の言う長さ（100 ナノ秒の単位。分からなければ 0）
    /// @param sampleRate    標本の周波数（Hz。200,000 まで）
    /// @param blockAlign    1 フレームのバイトの数（4 まで）
    /// @param inputSize     ファイルのバイトの数
    /// @return 長さの見積もりに、8 分の 1 と 1 秒分の余裕を足した大きさ。ただし「入力の 64 倍」「64 MiB」「鳴らせる上の限り」のどれも超えない
    /// @note  長さは見積もりで、MP3 では短い側にも外れるので余裕を足す（足りなければ、列は後で伸びる）。Xing の印のタグの MP3 では、タグに書かれた数を
    ///        そのまま信じた値が来るので、壊れた小さなファイルで大きく確保しないように、入力の大きさで頭打ちにする。
    [[nodiscard]] std::size_t ComputeDecodedSoundReserveSize(std::uint64_t durationTicks, std::uint32_t sampleRate, std::size_t blockAlign, std::size_t inputSize);

    /// @brief Windows の Media Foundation で、メモリの上の音のファイル（MP3、FLAC、M4A、WMA）を 16 ビットの PCM に解く。
    /// @note  持ち主ごとに 1 つ作る（AssetManager が主のスレッド用に 1 つ、裏読みの働き手が自分のスレッド用に 1 つ。FW12-THR-001）。Initialize と
    ///        Finalize が MFStartup と MFShutdown を対で呼ぶので、持ち主が生きている間だけ解ける（プロセスで最後の MFShutdown の後に始めた解きは
    ///        戻らないので、この型の外で Media Foundation を呼ばない）。
    ///        Media Foundation の DLL（mfplat.dll、mfreadwrite.dll）は import せず、Initialize で System32 から読んで関数を引く。Media Foundation の
    ///        無い PC（Windows の N エディションで Media Feature Pack を入れていない物など）でも exe は起動し、Initialize が false を返すだけになる。
    ///        関数を増やすときは、必ずこの表に足す（普通に呼ぶと import になり、Media Foundation の無い PC で exe が起動しなくなる）。
    class MediaFoundationDecoder final {
    public:
        MediaFoundationDecoder();
        ~MediaFoundationDecoder(); // 関数の表を前方宣言のまま持つので、.cpp で定義する
        MediaFoundationDecoder(const MediaFoundationDecoder&) = delete;
        MediaFoundationDecoder& operator=(const MediaFoundationDecoder&) = delete;

        /// @brief DLL を読んで関数を引き、Media Foundation を始める（MFStartup）。初期化済みなら何もせず true。
        /// @return 始められたら true。失敗したら、できた所までを片付けて false（理由は GetUnavailableReason）
        /// @note  失敗してもログを出さない（Media Foundation の無い PC で、WAV しか使わないゲームの起動のたびに Error が出ないように。
        ///        Error は、MP3 などを頼まれた TryDecode が、覚えた理由を入れて出す）。失敗の後にもう一度呼ぶと、もう一度試す。
        [[nodiscard]] bool Initialize();

        /// @brief Media Foundation を終え（MFShutdown）、DLL を手放す。初期化の途中の状態でも、できた所だけを片付ける。何度呼んでもよい。
        void Finalize();

        /// @brief 解ける状態か（Initialize が成功していて、Finalize していない）。
        [[nodiscard]] bool IsInitialized() const { return m_isStarted; }

        /// @brief Initialize が失敗した理由（英語。どの DLL か、どの関数か、MFStartup の HRESULT）。失敗していなければ空。
        [[nodiscard]] const std::string& GetUnavailableReason() const { return m_unavailableReason; }

        /// @brief 音のファイルのバイトを解いて、16 ビットの PCM の SoundClip にする（標本の周波数とチャンネルは元のまま）。
        /// @param bytes      ファイルの中身（この関数の中で読み終える。形式は、拡張子でなく中身で決まる）
        /// @param sourcePath ログに出すパス（Game が書いた相対パス。SoundClip の名前にもする）
        /// @param cancelFlag 取り消しの印（裏読みの働き手が渡す。nullptr なら見ない）。ReadSample を呼ぶたびに、その前に読む
        /// @return 解けなければ、Error（パス、理由、API の名前、HRESULT）を出して std::nullopt。取り消されたときだけは、Error を出さずに
        ///         std::nullopt（呼ぶ側が印を見て分ける）
        /// @note  読めない物（Error）: 初期化していない（Media Foundation が無い）、空か 4 GiB 以上のバイト、Media Foundation が解けない形式や
        ///        壊れたファイル、3 チャンネル以上、周波数が 1,000〜200,000 Hz の外、音が 1 つも無い、解いた音が 2 GiB を超える、音の途中で出る形が変わる。
        ///        MP3 は、頭のタグ（LAME の続き）に遅れと詰め物の数があり、その数が中身と合えば、頭と終わりの余りを切る（ループのつなぎ目に
        ///        無音が入らないように。Mp3GaplessInfo）。数が合わなければ、切らずに Warn を 1 回出す。タグの無い MP3 は、そのまま使う。
        [[nodiscard]] std::optional<SoundClip> TryDecode(std::span<const std::byte> bytes, const std::filesystem::path& sourcePath, const std::atomic<bool>* cancelFlag = nullptr) const;

    private:
        struct Binding; ///< DLL のハンドルと、引いた関数の表（Windows の型をヘッダーに出さない）

        /// @brief Decode の結果（ログは TryDecode が出す。ログの発生元を TryDecode にするため）。
        struct DecodeOutcome {
            std::optional<SoundClip> m_clip; ///< 解けなければ std::nullopt
            std::string m_error;             ///< 解けなかった理由の Error の文（解けたときと、取り消されたときは空）
            std::string m_warning;           ///< MP3 のタグの数が中身と合わず、余りを切らなかったときの Warn の文（無ければ空）
            bool m_isCancelled = false;      ///< 取り消しの印が立っていて、途中でやめたか
        };

        /// @brief TryDecode の中身（ログを出さない）。
        /// @param bytes      ファイルの中身
        /// @param sourceText ログに出すパス（UTF-8。SoundClip の名前にもする）
        /// @param cancelFlag 取り消しの印（nullptr なら見ない）
        [[nodiscard]] DecodeOutcome Decode(std::span<const std::byte> bytes, const std::string& sourceText, const std::atomic<bool>* cancelFlag) const;

        std::unique_ptr<Binding> m_binding; ///< DLL を読めた所まで入る（Finalize が手放す）
        bool m_isStarted = false;           ///< MFStartup が成功したか
        std::string m_unavailableReason;    ///< Initialize が失敗した理由
    };
} // namespace Engine
