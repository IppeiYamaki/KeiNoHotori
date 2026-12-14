#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <span>

#include "Engine/Platform/Audio/SoundClip.h"

namespace Engine {
    /// @brief WAV（RIFF/WAVE）のバイトの列から音を読む。ファイルは読まない（AssetDecoding の DecodeSoundFile が TryReadFile で読んで渡す）。
    /// @param bytes      ファイルの中身
    /// @param sourcePath ログに出すパス（Game が書いた相対パス。SoundClip の名前にもする）
    /// @return 読めなければ、Error（パス、理由、バイトの位置）を出して std::nullopt
    /// @note  読むのは fmt と data のチャンクだけで、ほかのチャンク（LIST、fact など）は飛ばす。奇数の長さのチャンクの後ろの詰め物 1 バイトも飛ばす。
    ///        fmt と data の順は問わない。data が 2 つ以上あれば最初の物を使う。RIFF の長さの欄は見ない（書き出す道具によって合っていないことがある）。
    ///        読める形式: WAVE_FORMAT_PCM（8、16、24、32 ビット）、WAVE_FORMAT_IEEE_FLOAT（32 ビット）、WAVE_FORMAT_EXTENSIBLE のうち中身が
    ///        その 2 つで、有効なビットの数が入れ物と同じ（か 0）の物。チャンネルは 1 か 2、標本の周波数は 1,000〜200,000 Hz（XAudio2 の範囲）。
    ///        読めない物（Error）: ほかの形式（ADPCM、xWMA、MP3 を包んだ WAV など）、3 チャンネル以上、フレームの大きさが形式と合わない、
    ///        fmt か data が無い、data に標本が 1 つも無い。
    ///        直す癖（Warn を出して読む）: data がファイルの終わりを超える（ある所までを使う）、data の長さがフレームの大きさで割り切れない
    ///        （端を切る）。
    [[nodiscard]] std::optional<SoundClip> TryParseWav(std::span<const std::byte> bytes, const std::filesystem::path& sourcePath);
} // namespace Engine
