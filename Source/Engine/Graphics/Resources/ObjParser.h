#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/VertexTypes.h"
#include "Engine/Utility/Math/Vector4.h"

namespace Engine {
    /// @brief OBJ の形を、このフレームワークの座標に直したもの（左手系、Y が上、時計回りが表、UV は左上が原点）。
    struct ObjMeshData {
        std::vector<VertexPositionNormalTexture> m_vertices; ///< 角（v/vt/vn の番号の組）ごとに 1 つ。同じ組は 1 つにまとめる（サブメッシュをまたいでも）
        std::vector<std::uint32_t> m_indices;                ///< 三角形のリスト（多角形は最初の角から扇形に分ける）。サブメッシュの順につないだもの
        std::vector<SubMesh> m_subMeshes;                    ///< usemtl の名前ごとに 1 つ（最初に出た順。面の無い名前は入れない）
        std::vector<std::string> m_materialLibraries;        ///< mtllib の名前（書いたまま。前後の " は外す。UTF-8 のバイト。名前の無い行は入れない）
    };

    /// @brief .mtl の 1 つの材質（このフレームワークの Material に写す値）。
    struct MtlMaterialData {
        std::string m_name;                            ///< newmtl の名前（UTF-8 のバイトのまま）
        Vector4 m_baseColor{ 1.0f, 1.0f, 1.0f, 1.0f }; ///< Kd をガンマの値に直したもの（無ければ白）と d（無ければ 1 - Tr、どちらも無ければ 1）。0〜1 に収める
        std::filesystem::path m_baseColorTexture;      ///< map_Kd（選択肢を外したもの。.mtl のフォルダからの相対。無いか、読めないパスなら空）
    };

    /// @brief OBJ の文字列から形を読む（AssetManager の中で使う。ファイルは開かない）。
    /// @param text       ファイルの中身（LF でも CRLF でもよい。先頭の UTF-8 の BOM は読み飛ばす）
    /// @param sourcePath ログに出すパス（Assets からの相対パス）
    /// @return 読めなければ std::nullopt（Error に、パス、行の番号、理由を出す）
    /// @note  右手系の OBJ を左手系に直す（位置と法線は X の符号、三角形の順を逆、UV は (u, 1 - v)）。
    ///        面は usemtl の名前（行の残り全部。UTF-8 のバイトのまま）ごとに 1 つのサブメッシュにまとめる（同じ名前が何度出ても 1 つ）。
    ///        最初の usemtl より前の面と、名前の無い usemtl の後の面は、名前が空の 1 つのサブメッシュになる（名前の無い組も、最初に出た所に並べる）。
    ///        mtllib は名前（行の残り全部）を一覧に入れるだけで、.mtl は開かない（読むのは AssetManager::LoadModel）。
    ///        o、g、s、l、p と知らない語は読み飛ばす。
    ///        扇形に分けると裏返る凹んだ多角形があれば、ファイルごとに Warn を 1 回出す（読むのは止めない）。
    [[nodiscard]] std::optional<ObjMeshData> TryParseObj(std::string_view text, const std::filesystem::path& sourcePath);

    /// @brief .mtl の文字列から材質を読む（AssetManager の中で使う。ファイルは開かない）。
    /// @param text       ファイルの中身（LF でも CRLF でもよい。先頭の UTF-8 の BOM は読み飛ばす）
    /// @param sourcePath ログに出すパス（Assets からの相対パス）
    /// @return 読めなければ std::nullopt（Error に、パス、行の番号、理由を出す）。同じ名前の材質が 2 つ以上あれば、最初のものだけを入れる
    /// @note  読むのは newmtl、Kd、d、Tr、map_Kd だけ。Kd は線形の値として読み、ガンマの値に直す。
    ///        Tr は d の無い材質だけ 1 - Tr で読む（Warn）。map_Kd の選択肢は読み飛ばす（Warn）。
    ///        map_Kd がルート付きか正しくない UTF-8 なら、Error を出してその材質のテクスチャだけを空にする。
    [[nodiscard]] std::optional<std::vector<MtlMaterialData>> TryParseMtl(std::string_view text, const std::filesystem::path& sourcePath);
} // namespace Engine
