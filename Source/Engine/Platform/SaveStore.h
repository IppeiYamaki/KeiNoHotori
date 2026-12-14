#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "Engine/Platform/SavePlan.h"
#include "Engine/Utility/Json.h"

namespace Engine {
    /// @brief SaveStore が読んだ 1 つのファイルの中身（包みの 3 項目）。
    struct SaveDocument {
        std::string m_format; ///< 形式の名前（TrySave に渡した format）
        int m_version = 0;    ///< 版（TrySave に渡した version。読み替えは、その形式を持つ側（呼んだ側）が行う）
        JsonValue m_data;     ///< 中身
    };

    /// @brief 設定とセーブを、利用者のフォルダに JSON で書く・読む・消す（8b。FW12-SAV-001、SAV-002）。
    /// @note  Application が 1 つ持ち（Input の後、Window の前に作る）、EngineServices で Scene に貸す（Scene の外は Application::GetSaveStore）。
    ///        ファイルは <フォルダ>/<name>.json で、中身は { "format": <形式の名前>, "version": <整数>, "data": <中身> } の包み（Pretty の JSON）。
    ///        書くときは一時ファイルに書いて原子的に置き換え、前の物を <name>.json.bak に残す（TryWriteFileAtomically。途中で落ちても前のファイルが残る）。
    ///        読むときは format を確かめ（違えば Error で読まない）、本体が壊れていれば .bak を読んで Warn を出す。version は呼んだ側が見て読み替える。
    ///        読めなかった本体（壊れている、形式が違う、大きすぎる、呼んだ側が MarkUnreadable で告げた物）は、次の TrySave で .bak でなく
    ///        <name>.json.broken に退かす（.bak の良い物を潰さず、壊れた物も黙って消さない）。
    ///        name と format は 1〜64 文字の ASCII の英数字と _ だけ（パスの区切りと Windows の予約名を許さない。スロットは save_0 のように name で分ける）。
    ///        主のスレッドからだけ使う（Initialize したスレッドを覚えてアサート。8e の働き手は触らない）。大きなセーブは、TrySave の代わりに
    ///        TryPrepareSave（主）→ WriteSavePlan（どのスレッドでも）→ FinishSave（主）に分けて、文字にする所と書く所を主の外で行える。
    class SaveStore final {
    public:
        /// @brief name と format の長さの上限。
        static constexpr std::size_t kMaxNameLength = 64;

        /// @brief 読むファイルの大きさの上限（これより大きい本体は、壊れている物として扱う。設定とセーブの大きさで十分な量）。
        static constexpr std::uintmax_t kMaxFileSize = 16u * 1024u * 1024u;

        SaveStore() = default;
        ~SaveStore(); ///< Finalize を呼ぶ
        SaveStore(const SaveStore&) = delete;
        SaveStore& operator=(const SaveStore&) = delete;

        /// @brief 書く・読むフォルダを覚える（フォルダは、最初に書くときに作る）。
        /// @return directory が空なら Error を出して false。初期化済みなら何もせず true
        [[nodiscard]] bool Initialize(const std::filesystem::path& directory);

        /// @brief 何度呼んでもよい。
        void Finalize();

        [[nodiscard]] bool IsInitialized() const { return m_isInitialized; }

        /// @brief 書く・読むフォルダ（Initialize で受けた物。「デバッグ」の窓に出す用）。
        [[nodiscard]] const std::filesystem::path& GetDirectory() const { return m_directory; }

        /// @brief name（と format）として使える文字列か（1〜kMaxNameLength 文字の ASCII の英数字と _ だけで、Windows の予約名（CON、PRN、AUX、NUL、
        ///        COM0〜9、LPT0〜9。大文字小文字を問わない）でない）。
        [[nodiscard]] static bool IsValidName(std::string_view name);

        /// @brief name のファイルのパス（<フォルダ>/<name>.json。name が使えないか、初期化していなければ std::nullopt）。
        [[nodiscard]] std::optional<std::filesystem::path> TryMakePath(std::string_view name) const;

        /// @brief name のファイルがあるか（.bak は見ない）。
        [[nodiscard]] bool HasFile(std::string_view name) const;

        /// @brief data を name のファイルに書く（前の物は .bak に残る。読めなかった本体は .broken に退く）。
        /// @param name    ファイルの名前（拡張子なし）
        /// @param format  形式の名前（読むときに確かめる。スロットが違っても同じ形式なら同じ名前）
        /// @param version 版（0 以上。形式を変えたら進め、読む側で読み替える）
        /// @param data    中身（ムーブで受ける。名前の付いた値を渡すなら std::move で渡すと写さない）
        /// @return 書けたら true（Info を出す）。name か format が使えない、version が負、書けないときは Error を出して false
        /// @note  TryPrepareSave → WriteSavePlan → FinishSave を、このスレッドでそのまま行う（同じ name の支度が FinishSave の前なら、Warn を出して false）。
        [[nodiscard]] bool TrySave(std::string_view name, std::string_view format, int version, JsonValue data);

        /// @brief TrySave の前半: 確かめて、書き先と退かし先（.bak か .broken）を決め、包みを作る（文字にも書きもしない。書くのは WriteSavePlan）。
        /// @param name    ファイルの名前（拡張子なし）
        /// @param format  形式の名前
        /// @param version 版（0 以上）
        /// @param data    中身（ムーブで受ける）
        /// @return 支度。name か format が使えない、version が負、初期化していないときは Error を出して std::nullopt。同じ name の支度が
        ///         FinishSave の前なら Warn を出して std::nullopt（終わってから頼み直す。2 つの書き込みが同じ一時ファイルと .bak を取り合わないため）
        /// @note  返した支度は、書けても書けなくても、必ず FinishSave に渡す（渡すまで、その name の支度は作れない）。退かし先は、ここで
        ///        MarkUnreadable の印を見て決める（この後に付いた印は、次の支度に効く）。
        [[nodiscard]] std::optional<SavePlan> TryPrepareSave(std::string_view name, std::string_view format, int version, JsonValue data);

        /// @brief TrySave の後半: WriteSavePlan の結果を受けて、ログを出し、読めなかった本体の印を外す（書けたときだけ）。
        /// @param plan   TryPrepareSave の支度
        /// @param result その支度の WriteSavePlan の結果
        /// @return 書けていたら true（Info。.broken に退かしたら Warn も）。書けなかったら Error を出して false（読めなかった本体の印は残る）。
        ///         この SaveStore の支度でない（終えた後か、知らない name）なら Error を出して false
        /// @note  書いている途中に同じ name を TryLoad すると、前の本体か新しい本体のどちらかを読む（原子的に置き換えるため）。アプリを閉じる前に、
        ///        呼んだ側が働き手を待って FinishSave まで済ませる（Engine は働き手を持たない）。
        bool FinishSave(const SavePlan& plan, const SaveWriteResult& result);

        /// @brief name のファイルを読む。
        /// @param name           ファイルの名前（拡張子なし）
        /// @param expectedFormat 期待する形式の名前（違えば Error で std::nullopt。.bak は見ない）
        /// @return 無ければ std::nullopt（ログは出さない。無いのはふつう）。読めない・解けない・包みの形が違う・大きすぎるときは Error を出し、.bak が
        ///         読めればそれを返して Warn を出す。.bak も無いか壊れていれば std::nullopt
        /// @note  読めなかった本体は覚えておき、次の TrySave で <name>.json.broken に退かす。
        [[nodiscard]] std::optional<SaveDocument> TryLoad(std::string_view name, std::string_view expectedFormat);

        /// @brief 読めたが使えなかった（版が違うなど）name を覚える。次の TrySave は、本体を .bak でなく <name>.json.broken に退かす
        ///        （呼んだ側が既定の値で書き直しても、使えなかった物を消さないため）。
        void MarkUnreadable(std::string_view name);

        /// @brief name のファイルと .bak と .broken を消す（無ければ何もしない）。
        /// @return 消せたか、無かったら true。消せなければ Error を出して false
        bool TryDelete(std::string_view name);

    private:
        /// @brief 1 つのファイルを読んだ結果。
        enum class LoadResult {
            Loaded,      ///< 読めた（outDocument に入れた）
            Missing,     ///< ファイルが無い
            Broken,      ///< 読めない、解けない、包みの形が違う、大きすぎる（Error を出してある）
            WrongFormat, ///< format が expectedFormat と違う（Error を出してある）
        };

        [[nodiscard]] LoadResult TryLoadFile(const std::filesystem::path& path, std::string_view expectedFormat, SaveDocument& outDocument) const;

        /// @brief path（<name>.json）の隣の <name><extension> のパス。
        [[nodiscard]] static std::filesystem::path MakeSiblingPath(const std::filesystem::path& path, std::string_view extension);

        [[nodiscard]] bool IsMarkedUnreadable(std::string_view name) const;

        std::filesystem::path m_directory;
        std::vector<std::string> m_unreadableNames; ///< 読めなかった本体の name（次の TrySave で .broken に退かして、外す）
        std::vector<std::string> m_writingNames;    ///< TryPrepareSave の後で、まだ FinishSave していない name
        bool m_isInitialized = false;
        std::thread::id m_ownerThread; ///< Initialize を呼んだスレッド（使えるのはこのスレッドだけ）
    };
} // namespace Engine
