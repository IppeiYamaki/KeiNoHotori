#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace Engine {
    // このヘッダーには、ReadFbxBinary の結果の木を組む型（FbxProperty、FbxNode、FbxDocument、FbxBinaryResult）を一緒に置く（どれも 1 つの読み手の結果の
    // 一揃いで、別のヘッダーに分けると include が増えるだけのため。CPP-HDR-005 の SHOULD から外れる理由。単位 ① のレビューの D14）。

    /// @brief バイナリの FBX のノードに並ぶ 1 つの値（9 の段の 9m5）。
    /// @note  ファイルの型の印ごとに、整数（Y・C・I・L）、実数（F・D）、バイトの列（S は文字列、R は生のバイト）、整数の配列（i・l・b）、実数の配列（f・d）の
    ///        どれかで持つ（幅の違いは読むときにそろえる。float は double に、32 ビット以下の整数は 64 ビットにする）。
    struct FbxProperty final {
        using Value = std::variant<std::int64_t, double, std::string, std::vector<std::int64_t>, std::vector<double>>;

        char m_type = 0; ///< ファイルの型の印（'Y' 'C' 'I' 'L' 'F' 'D' 'S' 'R' 'i' 'l' 'b' 'f' 'd'）
        Value m_value;

        /// @brief 整数の値（Y・C・I・L）。ほかの型なら std::nullopt。
        [[nodiscard]] std::optional<std::int64_t> TryGetInteger() const;
        /// @brief 数の値（整数か実数）。ほかの型なら std::nullopt。
        [[nodiscard]] std::optional<double> TryGetNumber() const;
        /// @brief バイトの列（S か R）。ほかの型なら nullptr。
        [[nodiscard]] const std::string* TryGetString() const;
        /// @brief 整数の配列（i・l・b）。ほかの型なら nullptr。
        [[nodiscard]] const std::vector<std::int64_t>* TryGetIntegers() const;
        /// @brief 実数の配列（f・d）。ほかの型なら nullptr。
        [[nodiscard]] const std::vector<double>* TryGetReals() const;
    };

    /// @brief バイナリの FBX の 1 つのノード（名前、値の並び、子のノードの並び）。
    struct FbxNode final {
        std::string m_name;
        std::vector<FbxProperty> m_properties;
        std::vector<FbxNode> m_children;

        /// @brief その名前の最初の子（無ければ nullptr）。
        [[nodiscard]] const FbxNode* FindChild(std::string_view name) const;
        /// @brief index 番目の値が整数なら、その値（無いか、ほかの型なら std::nullopt）。
        [[nodiscard]] std::optional<std::int64_t> TryGetInteger(std::size_t index) const;
        /// @brief index 番目の値が数（整数か実数）なら、その値（無いか、ほかの型なら std::nullopt）。
        [[nodiscard]] std::optional<double> TryGetNumber(std::size_t index) const;
        /// @brief index 番目の値がバイトの列（S か R）なら、その中身（無いか、ほかの型なら空）。
        [[nodiscard]] std::string_view GetString(std::size_t index) const;
        /// @brief その名前の最初の子の、最初の値が整数の配列なら、その配列（無ければ nullptr）。
        [[nodiscard]] const std::vector<std::int64_t>* FindChildIntegers(std::string_view name) const;
        /// @brief その名前の最初の子の、最初の値が実数の配列なら、その配列（無ければ nullptr）。
        [[nodiscard]] const std::vector<double>* FindChildReals(std::string_view name) const;
        /// @brief その名前の最初の子の、最初の値がバイトの列なら、その中身（無ければ空）。
        [[nodiscard]] std::string_view FindChildString(std::string_view name) const;
    };

    /// @brief バイナリの FBX のファイルの中身（版と、ノードの木）。
    struct FbxDocument final {
        std::uint32_t m_version = 0; ///< 版（7100〜7700 など。7500 から、ノードの記録の長さが 64 ビット）
        FbxNode m_root;              ///< いちばん上のノードの並び（FBXHeaderExtension、GlobalSettings、Objects、Connections など）を子に持つ、名前の無いノード
    };

    /// @brief ReadFbxBinary の結果。
    struct FbxBinaryResult final {
        std::optional<FbxDocument> m_document; ///< 読めた中身（失敗なら std::nullopt）
        std::string m_error;                   ///< 失敗の理由（英語。成功なら空。呼ぶ側が、ファイルのパスと一緒に Error に出す）
        std::size_t m_errorOffset = 0;         ///< 失敗を見つけたバイトの位置
    };

    /// @brief バイナリの FBX（7.x）のバイトを、ノードの木に読む（9 の段の 9m5 の ②。FbxParser が使う）。
    /// @param bytes ファイルの中身
    /// @return ノードの木。形の誤りなら、理由とバイトの位置（m_document は std::nullopt）
    /// @note  CPU の仕事だけで、ログを出さない（どのスレッドから呼んでもよい。FW12-THR-001）。
    ///        読む物: 頭（"Kaydara FBX Binary" と版）、ノードの記録（終わりの位置、値の数、値の並びの長さ、名前。版 7500 から 64 ビット）、
    ///        値（Y・C・I・L・F・D、配列 f・d・l・i・b（そのまま か zlib）、S・R）、子の並びの終わりの印。いちばん上の並びの後ろ（フッター）は読まない。
    ///        失敗にする物: ASCII の FBX、版 7000 より古い物と 8000 以上、範囲の外を指す位置と長さ、知らない型の印、配列の数と長さの食い違い、
    ///        解けない zlib の列と知らない詰め方、深すぎる入れ子（32 段）、ノードの数（200 万）と値の数（800 万）と配列の合計（1 GiB）の上限を超える物、
    ///        値の付いた並びの終わりの印。
    ///        数と範囲を確かめてから確保する（壊れた数で大きく確保しない。配列は、ファイルの中の長さから出せる上限までしか確保しない）。
    [[nodiscard]] FbxBinaryResult ReadFbxBinary(std::span<const std::byte> bytes);
} // namespace Engine
