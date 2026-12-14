#pragma once

#if ENGINE_DEBUG_TOOLS

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

#include "Engine/Utility/DebugLanguage.h"
#include "Engine/Utility/Math/Vector2.h"

namespace Engine {
    class Mesh;
    class MotionClip;
    class Shader;
    class SoundClip;
    class Texture;

    // Debug の資産の窓（AssetDebugPanel）とプロジェクトの窓（8c-3）が使う、資産の文の助け（8c-3 の ① で、資産の窓の中から出した）。
    // ImGui を使わない（Tests12 からも呼べる）。ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。

    /// @brief パスを、Game が書く形（/ 区切り）の UTF-8 にする（コピーと絞り込みにも使う）。
    [[nodiscard]] std::string ToDisplayPath(const std::filesystem::path& path);

    /// @brief text に filter が入っているか（英字の大文字と小文字は区別しない。filter が空なら true）。
    [[nodiscard]] bool HasTextIgnoringCase(std::string_view text, std::string_view filter);

    /// @brief テクスチャの推定のメモリ（幅 × 高さ × 4。ミップがあれば 4/3 倍）。
    [[nodiscard]] std::uint64_t EstimateTextureBytes(const Texture& texture);

    /// @brief バイト数を読みやすい文字にする（KB と MB。1024 で割る）。
    [[nodiscard]] std::string FormatBytes(std::uint64_t bytes);

    /// @brief 縦横の比を保って、長い辺を longSide にした大きさ（画素。縮小の絵に使う。大きさが 0 のテクスチャは 1 として扱う）。
    [[nodiscard]] Vector2 FitTextureSize(const Texture& texture, float longSide);

    /// @brief 中身の数の文字の区切り（日本語は「、」、英語は ", "。日本語のフォントが無いときは英語になるので、和文の字を英語に混ぜない）。
    [[nodiscard]] const char* GetDebugListSeparator(DebugLanguage language);

    /// @brief Mesh の中身の数の文字（ファイルの形式、頂点、三角形、サブメッシュ、骨と人型の骨の数、モーフと VRM の表情の数、物理の有無、揺れものの数、VRM の題名・作者・ライセンス）。
    [[nodiscard]] std::string DescribeMesh(const Mesh& mesh, DebugLanguage language);

    /// @brief モーションの中身の数の文字（ファイルの形式、長さの秒とフレーム、キー、骨とモーフのトラック、人型のトラック、元のキーの刻み）。
    [[nodiscard]] std::string DescribeMotion(const MotionClip& motion, DebugLanguage language);

    /// @brief 音の中身の数の文字（長さ、チャンネル、周波数、バイト数）。
    [[nodiscard]] std::string DescribeSound(const SoundClip& sound, DebugLanguage language);

    /// @brief Game のシェーダー（LoadShader。8h）の中身の文（版（読み直しで進む）と、持っている版）。
    [[nodiscard]] std::string DescribeShader(const Shader& shader, DebugLanguage language);
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
