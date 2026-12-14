#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

#include "Engine/Utility/FileWrite.h"
#include "Engine/Utility/Json.h"

namespace Engine {
    /// @brief SaveStore::TryPrepareSave が作る、1 回の書き込みの支度（値だけを持ち、SaveStore を指さない）。
    /// @note  WriteSavePlan に渡して書き（どのスレッドからでもよい）、結果を SaveStore::FinishSave に渡して終える（主のスレッド）。
    ///        大きなセーブで、文字にする所と書く所を、主のスレッドの外で行うための形（SaveStore::TrySave は、この 3 つを主のスレッドでそのまま呼ぶ）。
    struct SavePlan final {
        std::string m_name;                 ///< ファイルの名前（拡張子なし）
        std::string m_format;               ///< 形式の名前
        int m_version = 0;                  ///< 版
        std::filesystem::path m_path;       ///< 書き先（<フォルダ>/<name>.json）
        std::filesystem::path m_backupPath; ///< 前の本体の退かし先（<name>.json.bak か、読めなかった本体なら <name>.json.broken。支度の時に決める）
        JsonValue m_document;               ///< 書く包み（{ "format", "version", "data" }）
        bool m_isUnreadable = false;        ///< 支度の時に、本体が読めなかった物として印が付いていたか（.broken に退かす）
        bool m_hadFile = false;             ///< 支度の時に、本体があったか
    };

    /// @brief WriteSavePlan の結果（値だけ。ログは SaveStore::FinishSave が出す）。
    struct SaveWriteResult final {
        bool m_isWritten = false;       ///< 書けたか
        FileWriteError m_error;         ///< 書けなかった時の誤り
        std::uintmax_t m_byteCount = 0; ///< 書いた文字の大きさ（バイト）
    };

    /// @brief 支度した包みを Pretty の JSON の文字にして、原子的に書く（前の本体は plan の退かし先に残る。TryWriteFileAtomically）。
    /// @param plan SaveStore::TryPrepareSave が作った支度
    /// @return 書けたか、書けなかった訳
    /// @note  どのスレッドから呼んでもよい（SaveStore の中身に触れず、ログも出さない。FW12-THR-001 の「CPU の仕事だけを行い、値で返す」）。
    ///        同じ支度で 2 回呼ばない（SaveStore は、同じ name の支度を、FinishSave まで 1 つしか作らない）。
    [[nodiscard]] SaveWriteResult WriteSavePlan(const SavePlan& plan);
} // namespace Engine
