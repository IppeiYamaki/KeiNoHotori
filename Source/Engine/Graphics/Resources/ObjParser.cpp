#include "Engine/Graphics/Resources/ObjParser.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <format>
#include <functional>
#include <limits>
#include <ranges>
#include <span>
#include <string>
#include <system_error>
#include <unordered_map>
#include <utility>

#include "Engine/Utility/Logger.h"
#include "Engine/Utility/Math/ColorSpace.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        /// @brief 頂点とインデックスの数の上限（Mesh は数を 32 ビットで持つ）。
        constexpr std::size_t kMaxElementCount = std::numeric_limits<std::uint32_t>::max();

        /// @brief UTF-8 の BOM（メモ帳などが先頭に付ける）。
        constexpr std::string_view kUtf8Bom = "\xEF\xBB\xBF";

        /// @brief 扇形の三角形の、最初の角の sin の 2 乗がこれ以下なら、つぶれた三角形とみなして裏返りを数えない。
        /// @note  一直線に並んだ角（凸の面にもある）で、丸めの誤差で決まる向きに Warn を出さないため。この細さの三角形は、裏返っても見えない。
        constexpr float kSliverSinSquared = 1.0e-6f;

        /// @brief ハッシュを混ぜる定数（2^64 を黄金比で割った値。boost::hash_combine と同じ考え方）。
        constexpr std::size_t kHashMixConstant = static_cast<std::size_t>(0x9E3779B97F4A7C15ull);

        // 座標の変換は、次の 2 つの関数と、ObjReader::TryReadFace の三角形の順（(a, b, c) を (a, c, b) にする）だけで行う。
        // OBJ は右手系で Y が上、UV は左下が原点。このフレームワークは左手系で Y が上、UV は左上が原点、時計回りが表。
        // X の符号を変えるので、モデルの前（OBJ の +Z）は、このフレームワークでも +Z（Transform::Forward()）になる。

        /// @brief OBJ の位置か法線を、このフレームワークの座標にする（X の符号を変える）。
        [[nodiscard]] constexpr Vector3 ConvertObjVector(const Vector3& value) { return { -value.x, value.y, value.z }; }

        /// @brief OBJ の UV（左下が原点）を、D3D の UV（左上が原点）にする。
        [[nodiscard]] constexpr Vector2 ConvertObjTexCoord(const Vector2& value) { return { value.x, 1.0f - value.y }; }

        /// @brief 空白か（CRLF の \r も空白として扱う）。
        [[nodiscard]] constexpr bool IsSpace(char character) {
            return character == ' ' || character == '\t' || character == '\r' || character == '\v' || character == '\f';
        }

        /// @brief 前後の空白を外す。
        [[nodiscard]] std::string_view TrimSpaces(std::string_view text) {
            while (!text.empty() && IsSpace(text.front())) {
                text.remove_prefix(1);
            }
            while (!text.empty() && IsSpace(text.back())) {
                text.remove_suffix(1);
            }
            return text;
        }

        /// @brief 空白で区切った次のトークンを切り出し、rest をその後ろへ進める。
        /// @return 残りが空白だけなら空
        [[nodiscard]] std::string_view NextToken(std::string_view& rest) {
            std::size_t begin = 0;
            while (begin < rest.size() && IsSpace(rest[begin])) {
                ++begin;
            }
            std::size_t end = begin;
            while (end < rest.size() && !IsSpace(rest[end])) {
                ++end;
            }
            const std::string_view token = rest.substr(begin, end - begin);
            rest.remove_prefix(end);
            return token;
        }

        /// @brief 数の先頭の + を外す（std::from_chars は + を受けない）。"+-1" のような書き方は外さず、読めないままにする。
        [[nodiscard]] std::string_view RemovePlusSign(std::string_view token) {
            if (token.size() >= 2 && token[0] == '+' && token[1] != '+' && token[1] != '-') {
                token.remove_prefix(1);
            }
            return token;
        }

        /// @brief 前後を囲む " を外す（mtllib と map_Kd のパス。Blender の読み込みと同じ）。
        [[nodiscard]] std::string_view RemoveQuotes(std::string_view text) {
            if (text.size() >= 2 && text.front() == '"' && text.back() == '"') {
                text = text.substr(1, text.size() - 2);
            }
            return text;
        }

        /// @brief トークンを有限の float として読む（先頭の + を外し、最後まで読めたかを見る。OBJ と .mtl で共有する）。
        /// @param token     数の文字列
        /// @param outValue  読んだ値
        /// @param outReason 読めなかった理由（Error に出す。英語）
        [[nodiscard]] bool TryParseFloat(std::string_view token, float& outValue, std::string& outReason) {
            const std::string_view digits = RemovePlusSign(token);
            const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), outValue);
            if (error == std::errc::result_out_of_range) {
                // 0 に近すぎる値（1e-50 など。float では 0 になる）も範囲の外と知らされるので、double で読み直して読む。
                // 断るのは、大きすぎる値（1e40 など）と、double でも表せないほど 0 に近い値（1e-400 など。Blender は書かない）
                double wideValue = 0.0;
                const auto [wideEnd, wideError] = std::from_chars(digits.data(), digits.data() + digits.size(), wideValue);
                if (wideError == std::errc{} && wideEnd == digits.data() + digits.size() && std::fabs(wideValue) < 1.0) {
                    outValue = static_cast<float>(wideValue);
                    return true;
                }
                outReason = std::format("\"{}\" is out of the float range", token);
                return false;
            }
            // 最後まで読めたかも見る（"1,5" は "," で止まる）
            if (error != std::errc{} || end != digits.data() + digits.size()) {
                outReason = std::format("\"{}\" is not a number", token);
                return false;
            }
            // from_chars は nan と inf も読むので、ここで断る
            if (!std::isfinite(outValue)) {
                outReason = std::format("\"{}\" is not a finite number", token);
                return false;
            }
            return true;
        }

        /// @brief 先頭の UTF-8 の BOM を外し、LF で切った行を 1 行ずつ reader に渡す（OBJ と .mtl で共有する）。
        /// @param text   ファイルの中身
        /// @param reader 行を読むもの（ObjReader か MtlReader。TryReadLine(line, lineNumber) と Fail(reason) を持つ）
        /// @return 全部読めたら 0。形の誤りがあれば、その行の番号（1 から。理由は reader.m_errorReason）
        /// @note  reader には、注釈（# から後）と前後の空白（CRLF の \r を含む）を外した、空でない行だけを渡す。
        ///        行の継続（行の最後の \）は、ここで形の誤りにする（Blender の書き出しは書かない）。
        template <class TReader>
        [[nodiscard]] std::size_t ReadLines(std::string_view text, TReader& reader) {
            if (text.starts_with(kUtf8Bom)) {
                text.remove_prefix(kUtf8Bom.size());
            }
            std::size_t lineNumber = 0;
            while (!text.empty()) {
                // LF で行を切る（CRLF の \r は、行の中で空白として扱う）
                const std::size_t lineEnd = text.find('\n');
                std::string_view line = text.substr(0, lineEnd);
                text.remove_prefix(lineEnd == std::string_view::npos ? text.size() : lineEnd + 1);
                ++lineNumber;
                // # から後は注釈（行のどこにあってもよい）
                if (const std::size_t commentStart = line.find('#'); commentStart != std::string_view::npos) {
                    line = line.substr(0, commentStart);
                }
                line = TrimSpaces(line);
                if (line.empty()) {
                    continue;
                }
                const bool isRead = line.back() == '\\' ? reader.Fail("line continuation (\"\\\") is not supported") : reader.TryReadLine(line, lineNumber);
                if (!isRead) {
                    return lineNumber;
                }
            }
            return 0;
        }

        /// @brief 長さを 1 にする（Vector3::Normalized は短いベクトルを 0 にするので、小さな面の法線に使えない）。
        /// @return 長さが 0 なら std::nullopt
        [[nodiscard]] std::optional<Vector3> TryNormalize(const Vector3& value) {
            // 一番大きい成分で割ってから測る（2 乗で 0 になったり、あふれたりしないように）
            const float largest = std::max({ std::fabs(value.x), std::fabs(value.y), std::fabs(value.z) });
            if (!(largest > 0.0f)) {
                return std::nullopt;
            }
            const Vector3 scaled = value / largest;
            return scaled / scaled.Length();
        }

        /// @brief 面の 1 つの角の番号の組（0 から数える。無い番号は -1）。頂点をまとめる鍵にも使う。
        struct ObjCorner final {
            std::int64_t m_position = -1;
            std::int64_t m_texCoord = -1;
            std::int64_t m_normal = -1; ///< 鍵にするとき、vn の無い面では面ごとに違う負の数（ほかの面と頂点を共有しないため）

            [[nodiscard]] bool operator==(const ObjCorner& other) const = default;
        };

        /// @brief ObjCorner のハッシュ（3 つの番号のハッシュを混ぜる）。
        struct ObjCornerHash final {
            [[nodiscard]] std::size_t operator()(const ObjCorner& corner) const noexcept {
                std::size_t hash = std::hash<std::int64_t>{}(corner.m_position);
                hash ^= std::hash<std::int64_t>{}(corner.m_texCoord) + kHashMixConstant + (hash << 6) + (hash >> 2);
                hash ^= std::hash<std::int64_t>{}(corner.m_normal) + kHashMixConstant + (hash << 6) + (hash >> 2);
                return hash;
            }
        };

        /// @brief 確かめ済みの番号（0 以上）を、配列の番号にする。
        [[nodiscard]] constexpr std::size_t ToArrayIndex(std::int64_t index) { return static_cast<std::size_t>(index); }

        /// @brief 多角形の法線を Newell の方法で求める（凹んだ多角形でも表の向きになる。長さは面積の 2 倍）。
        /// @param positions OBJ の座標の位置
        /// @param corners   面の角（OBJ の順）
        [[nodiscard]] Vector3 ComputeNewellNormal(std::span<const Vector3> positions, std::span<const ObjCorner> corners) {
            Vector3 normal;
            for (std::size_t i = 0; i < corners.size(); ++i) {
                const Vector3& current = positions[ToArrayIndex(corners[i].m_position)];
                const Vector3& next = positions[ToArrayIndex(corners[(i + 1) % corners.size()].m_position)];
                normal += Vector3((current.y - next.y) * (current.z + next.z), (current.z - next.z) * (current.x + next.x), (current.x - next.x) * (current.y + next.y));
            }
            return normal;
        }

        /// @brief 最初の角から扇形に分けた三角形に、多角形の向きと逆を向くもの（凹んだ多角形で崩れる所）があるか。
        /// @param positions     OBJ の座標の位置
        /// @param corners       面の角（OBJ の順）
        /// @param polygonNormal 面の Newell の法線（OBJ の座標）
        [[nodiscard]] bool HasFlippedFanTriangle(std::span<const Vector3> positions, std::span<const ObjCorner> corners, const Vector3& polygonNormal) {
            const Vector3& first = positions[ToArrayIndex(corners[0].m_position)];
            for (std::size_t i = 1; i + 1 < corners.size(); ++i) {
                const Vector3 edge1 = positions[ToArrayIndex(corners[i].m_position)] - first;
                const Vector3 edge2 = positions[ToArrayIndex(corners[i + 1].m_position)] - first;
                const Vector3 triangleNormal = edge1.Cross(edge2);
                // つぶれた三角形は、丸めの誤差で向きが決まるので数えない
                if (triangleNormal.LengthSquared() <= kSliverSinSquared * edge1.LengthSquared() * edge2.LengthSquared()) {
                    continue;
                }
                if (triangleNormal.Dot(polygonNormal) < 0.0f) {
                    return true;
                }
            }
            return false;
        }

        /// @brief 角の番号の組から、まとめた頂点の番号を引く表。
        using CornerToVertexMap = std::unordered_map<ObjCorner, std::uint32_t, ObjCornerHash>;

        /// @brief 1 つの usemtl の名前の面（1 つのサブメッシュになる）。
        struct ObjMaterialGroup final {
            std::string m_name;                   ///< usemtl の名前（UTF-8 のバイトのまま。無ければ空）
            std::vector<std::uint32_t> m_indices; ///< この名前の面の三角形のリスト（頂点の番号は、全部の組で共通）
        };

        /// @brief OBJ を 1 行ずつ読み、形を組み立てる（TryParseObj の中だけで使う）。
        struct ObjReader final {
            std::vector<Vector3> m_positions;          ///< v（OBJ の座標のまま）
            std::vector<Vector2> m_texCoords;          ///< vt（OBJ の UV のまま）
            std::vector<Vector3> m_normals;            ///< vn（OBJ の座標のまま。長さを 1 に直したもの）
            ObjMeshData m_data;                        ///< 組み立てた形（このフレームワークの座標に直したもの）
            CornerToVertexMap m_cornerToVertex;        ///< 角の番号の組 → m_data.m_vertices の番号
            std::vector<ObjCorner> m_corners;          ///< 読んでいる面の角（面ごとに使い回す）
            std::vector<std::uint32_t> m_faceVertices; ///< 読んでいる面の角の、頂点の番号
            std::size_t m_faceCount = 0;               ///< 読んだ面の数（vn の無い面の鍵を作るのに使う）
            std::size_t m_concaveFaceCount = 0;        ///< 扇形に分けると裏返る面の数
            std::size_t m_firstConcaveLine = 0;        ///< 扇形に分けると裏返る最初の面の行の番号
            std::string m_errorReason;                 ///< 読めなかった理由（Error に出す。英語）
            /// @brief usemtl の名前ごとの面（名前が最初に出た順）。名前の無い組（最初の usemtl より前の面と、名前の無い usemtl の後の面）も、
            ///        最初に出た所に並べる（最初の usemtl より前の面があればその面で、無ければ名前の無い usemtl が最初に出た所で足す）
            std::vector<ObjMaterialGroup> m_groups;
            std::optional<std::size_t> m_currentGroup; ///< これから読む面を入れる組の番号（最初の usemtl と最初の面の前は無い）
            std::size_t m_indexCount = 0;              ///< 全部の組のインデックスの数の合計（32 ビットに入るかを見る）

            /// @brief 1 行を読む（ReadLines から呼ぶ）。
            /// @param line       行の中身（注釈と前後の空白を外した、空でないもの）
            /// @param lineNumber 行の番号（1 から。凹んだ面の Warn に出す）
            /// @return 形の誤りがあれば false（理由は m_errorReason）
            [[nodiscard]] bool TryReadLine(std::string_view line, std::size_t lineNumber) {
                std::string_view rest = line;
                const std::string_view keyword = NextToken(rest);
                if (keyword == "v") {
                    // 4 つ目から後（w、Blender の頂点の色 r g b）は読まない
                    Vector3 position;
                    if (!TryReadVector3(rest, keyword, position)) {
                        return false;
                    }
                    m_positions.push_back(position);
                    return true;
                }
                if (keyword == "vt") {
                    return TryReadTexCoord(rest);
                }
                if (keyword == "vn") {
                    return TryReadNormal(rest);
                }
                if (keyword == "f") {
                    return TryReadFace(rest, lineNumber);
                }
                if (keyword == "usemtl") {
                    // 名前は行の残り全部（空白を含んでよい。Blender の読み込みと同じ）
                    SelectGroup(TrimSpaces(rest));
                    return true;
                }
                if (keyword == "mtllib") {
                    // 名前は行の残り全部（Blender は空白のあるファイル名をそのまま書く）。何行あってもよい。
                    // 名前の無い行は何も指さないので、一覧に入れない（ここで形の誤りにすると、.mtl を使わない LoadMesh まで失敗する）
                    if (const std::string_view name = RemoveQuotes(TrimSpaces(rest)); !name.empty()) {
                        m_data.m_materialLibraries.emplace_back(name);
                    }
                    return true;
                }
                // o、g、s、l、p、曲面の語、知らない語は読み飛ばす
                // （面は usemtl の名前で分けるので物体とグループの名前は要らず、法線は vn で決まるのでスムーズのグループも要らない）
                return true;
            }

            /// @brief usemtl の名前の組を、これから読む面の組にする（初めて出た名前なら、組を後ろに足す）。
            /// @param name usemtl の名前（前後の空白を外したもの。空なら名前の無い組）
            void SelectGroup(std::string_view name) {
                // 組の数は材質の数で少ないので、前から順に探す
                const auto found = std::find_if(m_groups.begin(), m_groups.end(), [name](const ObjMaterialGroup& group) { return group.m_name == name; });
                if (found != m_groups.end()) {
                    m_currentGroup = static_cast<std::size_t>(found - m_groups.begin());
                    return;
                }
                m_currentGroup = m_groups.size();
                m_groups.push_back(ObjMaterialGroup{ std::string(name), {} });
            }

            /// @brief 組をつなぎ、m_data のインデックスとサブメッシュの表にする（組の順。面の無い組は入れない）。
            void BuildSubMeshes() {
                m_data.m_indices.reserve(m_indexCount);
                for (ObjMaterialGroup& group : m_groups) {
                    if (group.m_indices.empty()) {
                        continue;
                    }
                    // 合計が 32 ビットに入ることは TryReadFace で確かめてある
                    const auto startIndex = static_cast<std::uint32_t>(m_data.m_indices.size());
                    const auto indexCount = static_cast<std::uint32_t>(group.m_indices.size());
                    m_data.m_indices.insert(m_data.m_indices.end(), group.m_indices.begin(), group.m_indices.end());
                    m_data.m_subMeshes.push_back(SubMesh{ std::move(group.m_name), startIndex, indexCount });
                }
            }

            /// @brief 読めなかった理由を覚える。
            /// @return いつも false（return Fail(...) と書くため）
            [[nodiscard]] bool Fail(std::string reason) {
                m_errorReason = std::move(reason);
                return false;
            }

            /// @brief トークンを有限の float として読む（読めなければ、理由を m_errorReason に覚える）。
            [[nodiscard]] bool TryReadFloat(std::string_view token, float& outValue) { return TryParseFloat(token, outValue, m_errorReason); }

            /// @brief v か vn の x y z を読む（4 つ目から後は読まない）。
            [[nodiscard]] bool TryReadVector3(std::string_view rest, std::string_view keyword, Vector3& outValue) {
                const std::string_view x = NextToken(rest);
                const std::string_view y = NextToken(rest);
                const std::string_view z = NextToken(rest);
                if (z.empty()) {
                    return Fail(std::format("{} needs 3 numbers (x y z)", keyword));
                }
                return TryReadFloat(x, outValue.x) && TryReadFloat(y, outValue.y) && TryReadFloat(z, outValue.z);
            }

            /// @brief vt の u と v を読む（v は省略できて、無ければ 0。w は読まない）。
            [[nodiscard]] bool TryReadTexCoord(std::string_view rest) {
                const std::string_view u = NextToken(rest);
                const std::string_view v = NextToken(rest);
                if (u.empty()) {
                    return Fail("vt needs at least 1 number (u)");
                }
                Vector2 texCoord;
                if (!TryReadFloat(u, texCoord.x) || (!v.empty() && !TryReadFloat(v, texCoord.y))) {
                    return false;
                }
                m_texCoords.push_back(texCoord);
                return true;
            }

            /// @brief vn を読み、長さを 1 に直す（Blender は小数 4 桁に丸めて書く）。
            [[nodiscard]] bool TryReadNormal(std::string_view rest) {
                Vector3 normal;
                if (!TryReadVector3(rest, "vn", normal)) {
                    return false;
                }
                const std::optional<Vector3> unit = TryNormalize(normal);
                if (!unit) {
                    return Fail("the normal has zero length");
                }
                m_normals.push_back(*unit);
                return true;
            }

            /// @brief OBJ の番号（1 から。負の数は、すぐ上に出たものから -1、-2 と数える）を、0 から数える番号にする。
            /// @param token    番号の文字列
            /// @param count    その行までに出た数（v、vt、vn のどれか）
            /// @param kindName 数えるものの名前（Error に出す。"positions" など）
            /// @param outIndex 0 から数える番号
            [[nodiscard]] bool TryResolveIndex(std::string_view token, std::size_t count, std::string_view kindName, std::int64_t& outIndex) {
                const std::string_view digits = RemovePlusSign(token);
                std::int64_t value = 0;
                const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), value);
                if (error == std::errc::result_out_of_range) {
                    return Fail(std::format("face index {} is out of range ({} {})", token, count, kindName));
                }
                if (error != std::errc{} || end != digits.data() + digits.size()) {
                    return Fail(std::format("\"{}\" is not a number", token));
                }
                if (value == 0) {
                    return Fail("face index 0 is not allowed (OBJ indices start at 1)");
                }
                const auto signedCount = static_cast<std::int64_t>(count);
                const std::int64_t index = value > 0 ? value - 1 : signedCount + value;
                if (index < 0 || index >= signedCount) {
                    return Fail(std::format("face index {} is out of range ({} {})", token, count, kindName));
                }
                outIndex = index;
                return true;
            }

            /// @brief 面の角 1 つ（v、v/vt、v//vn、v/vt/vn のどれか）を読む。
            /// @param token     角の文字列
            /// @param outCorner 0 から数える番号の組（無い番号は -1 のまま）
            [[nodiscard]] bool TryReadCorner(std::string_view token, ObjCorner& outCorner) {
                const std::size_t firstSlash = token.find('/');
                const std::size_t secondSlash = firstSlash == std::string_view::npos ? std::string_view::npos : token.find('/', firstSlash + 1);
                const std::string_view positionText = token.substr(0, firstSlash);
                std::string_view texCoordText;
                std::string_view normalText;
                // 番号の欠けた形（"1/"、"1//"、"1/2/"、"/2"）と、/ が 3 つ以上のものは断る
                bool isWellFormed = !positionText.empty();
                if (secondSlash != std::string_view::npos) {
                    texCoordText = token.substr(firstSlash + 1, secondSlash - firstSlash - 1);
                    normalText = token.substr(secondSlash + 1);
                    isWellFormed = isWellFormed && !normalText.empty() && normalText.find('/') == std::string_view::npos;
                }
                else if (firstSlash != std::string_view::npos) {
                    texCoordText = token.substr(firstSlash + 1);
                    isWellFormed = isWellFormed && !texCoordText.empty();
                }
                if (!isWellFormed) {
                    return Fail(std::format("\"{}\" is not a face corner (write v, v/vt, v//vn or v/vt/vn)", token));
                }
                if (!TryResolveIndex(positionText, m_positions.size(), "positions", outCorner.m_position)) {
                    return false;
                }
                if (!texCoordText.empty() && !TryResolveIndex(texCoordText, m_texCoords.size(), "texture coordinates", outCorner.m_texCoord)) {
                    return false;
                }
                return normalText.empty() || TryResolveIndex(normalText, m_normals.size(), "normals", outCorner.m_normal);
            }

            /// @brief f を読み、頂点と三角形を足す。
            /// @param rest       f の後ろ
            /// @param lineNumber 行の番号（凹んだ面の Warn に出す）
            [[nodiscard]] bool TryReadFace(std::string_view rest, std::size_t lineNumber) {
                m_corners.clear();
                for (std::string_view token = NextToken(rest); !token.empty(); token = NextToken(rest)) {
                    ObjCorner corner;
                    if (!TryReadCorner(token, corner)) {
                        return false;
                    }
                    m_corners.push_back(corner);
                }
                if (m_corners.size() < 3) {
                    return Fail(std::format("a face needs at least 3 corners ({} given)", m_corners.size()));
                }
                // 1 つの面の中で形が混ざるのは、仕様で誤り（Blender は混ぜない）
                const bool hasTexCoord = m_corners[0].m_texCoord >= 0;
                const bool hasNormal = m_corners[0].m_normal >= 0;
                for (const ObjCorner& corner : m_corners) {
                    if ((corner.m_texCoord >= 0) != hasTexCoord || (corner.m_normal >= 0) != hasNormal) {
                        return Fail("a face mixes the v, v/vt, v//vn and v/vt/vn forms");
                    }
                }
                // Mesh は数を 32 ビットで持つ（実際には届かない大きさだが、超えると番号が壊れるので確かめる）。インデックスは全部の組の合計で見る
                const std::size_t triangleCount = m_corners.size() - 2;
                if (m_data.m_vertices.size() + m_corners.size() > kMaxElementCount || m_indexCount + triangleCount * 3 > kMaxElementCount) {
                    return Fail("the mesh has more vertices or indices than 32-bit indices can hold");
                }

                // 面の法線は、変換する前の OBJ の座標と順で求める（変換した後の座標で OBJ の順のまま求めると、裏を向く）
                const Vector3 polygonNormal = ComputeNewellNormal(m_positions, m_corners);
                if (m_corners.size() > 3 && HasFlippedFanTriangle(m_positions, m_corners, polygonNormal)) {
                    if (m_concaveFaceCount == 0) {
                        m_firstConcaveLine = lineNumber;
                    }
                    ++m_concaveFaceCount;
                }
                // vn の無い面は、面の法線を角ごとに持つ（平らに見える）。面積が 0 で求まらなければ上を向ける（描かれないので見た目に出ない）
                Vector3 faceNormal = Vector3::Up();
                if (!hasNormal) {
                    if (const std::optional<Vector3> unit = TryNormalize(polygonNormal)) {
                        faceNormal = ConvertObjVector(*unit);
                    }
                }
                const std::int64_t faceKey = -2 - static_cast<std::int64_t>(m_faceCount);
                ++m_faceCount;

                // v、vt、vn の番号の組が同じ角は、1 つの頂点にまとめる
                m_faceVertices.clear();
                for (const ObjCorner& corner : m_corners) {
                    const ObjCorner key{ corner.m_position, corner.m_texCoord, hasNormal ? corner.m_normal : faceKey };
                    const auto [found, isNew] = m_cornerToVertex.try_emplace(key, static_cast<std::uint32_t>(m_data.m_vertices.size()));
                    if (isNew) {
                        VertexPositionNormalTexture vertex;
                        vertex.m_position = ConvertObjVector(m_positions[ToArrayIndex(corner.m_position)]);
                        vertex.m_normal = hasNormal ? ConvertObjVector(m_normals[ToArrayIndex(corner.m_normal)]) : faceNormal;
                        // vt の無い角の UV は (0, 0)
                        vertex.m_texCoord = hasTexCoord ? ConvertObjTexCoord(m_texCoords[ToArrayIndex(corner.m_texCoord)]) : Vector2::Zero();
                        m_data.m_vertices.push_back(vertex);
                    }
                    m_faceVertices.push_back(found->second);
                }
                // 最初の角から扇形に分ける。X の符号を変えると表の回り方も逆になるので、三角形の順を逆にする
                // （OBJ は反時計回りが表、このフレームワークは時計回りが表）。面積が 0 の三角形も残す（GPU が描かないだけ）
                if (!m_currentGroup) {
                    SelectGroup(std::string_view()); // 最初の usemtl より前の面は、名前の無い組
                }
                std::vector<std::uint32_t>& indices = m_groups[*m_currentGroup].m_indices;
                for (std::size_t i = 1; i + 1 < m_faceVertices.size(); ++i) {
                    indices.insert(indices.end(), { m_faceVertices[0], m_faceVertices[i + 1], m_faceVertices[i] });
                }
                m_indexCount += triangleCount * 3;
                return true;
            }
        };

        /// @brief map_Kd の選択肢の名前と、後ろに続く値の数。
        struct MtlTextureOption final {
            std::string_view m_name;         ///< 選択肢の名前（"-o" など）
            std::size_t m_minValueCount = 0; ///< 必ず続く値の数（数でなくても値とする。on / off や l など）
            std::size_t m_maxValueCount = 0; ///< 続いてよい値の数（最小の数より後は、数のトークンだけを値とする）
        };

        /// @brief map_Kd の選択肢（読み飛ばすだけ）。表に無い語は、パスの一部になる。
        /// @note  Blender の読み込みの表に、-o -s -t の値を 1〜3 にすること（仕様）と -colorspace を足したもの。
        constexpr MtlTextureOption kMtlTextureOptions[] = {
            { "-o", 1, 3 },
            { "-s", 1, 3 },
            { "-t", 1, 3 },
            { "-mm", 2, 2 },
            { "-bm", 1, 1 },
            { "-boost", 1, 1 },
            { "-texres", 1, 1 },
            { "-imfchan", 1, 1 },
            { "-type", 1, 1 },
            { "-colorspace", 1, 1 },
            { "-clamp", 1, 1 },
            { "-blendu", 1, 1 },
            { "-blendv", 1, 1 },
            { "-cc", 1, 1 },
        };

        /// @brief 読んでいる .mtl の材質と、A を決めるために覚える d と Tr。
        struct MtlMaterialState final {
            MtlMaterialData m_data;                  ///< 読んだ値（A は FinishMaterial で決める）
            bool m_isDuplicate = false;              ///< 先に同じ名前の材質がある（読むが、結果に入れない）
            std::optional<float> m_dissolve;         ///< d（最後に書いたもの）
            std::optional<float> m_transparency;     ///< Tr（最後に書いたもの）
            std::size_t m_firstTransparencyLine = 0; ///< 最初の Tr の行の番号（Warn に出す）
        };

        /// @brief .mtl を 1 行ずつ読み、材質を組み立てる（TryParseMtl の中だけで使う）。
        struct MtlReader final {
            std::string m_sourceText;                    ///< ログに出すパス（UTF-8）
            std::vector<MtlMaterialData> m_materials;    ///< 読み終えた材質（同じ名前の 2 つ目からは入れない）
            std::optional<MtlMaterialState> m_current;   ///< 読んでいる材質（最初の newmtl までは無い）
            std::size_t m_transparencyOnlyCount = 0;     ///< d が無く Tr がある材質の数
            std::size_t m_firstTransparencyOnlyLine = 0; ///< その材質の最初の Tr の行の番号
            std::size_t m_firstOptionLine = 0;           ///< map_Kd の選択肢が最初に出た行の番号（0 なら無い）
            std::vector<std::string> m_textureErrors;    ///< テクスチャのパスの Error の文（ファイル全体を読めたときだけ出す）
            std::string m_errorReason;                   ///< 読めなかった理由（Error に出す。英語）

            /// @brief 1 行を読む（ReadLines から呼ぶ）。
            /// @param line       行の中身（注釈と前後の空白を外した、空でないもの）
            /// @param lineNumber 行の番号（1 から。Tr と選択肢の Warn、テクスチャのパスの Error に出す）
            /// @return 形の誤りがあれば false（理由は m_errorReason）
            [[nodiscard]] bool TryReadLine(std::string_view line, std::size_t lineNumber) {
                std::string_view rest = line;
                const std::string_view keyword = NextToken(rest);
                if (keyword == "newmtl") {
                    return TryBeginMaterial(TrimSpaces(rest));
                }
                // キーは書いたまま比べる（map_kd は知らない語として読み飛ばす）
                const bool isReadKeyword = keyword == "Kd" || keyword == "d" || keyword == "Tr" || keyword == "map_Kd";
                if (!isReadKeyword) {
                    // Ns、Ka、Ks、Ke、Ni、illum、map_Bump などと知らない語は読み飛ばす（Blender はいつも書く）
                    return true;
                }
                if (!m_current) {
                    return Fail(std::format("{} comes before the first newmtl", keyword));
                }
                if (keyword == "Kd") {
                    return TryReadColor(rest);
                }
                if (keyword == "d") {
                    float dissolve = 0.0f;
                    if (!TryReadSingleNumber(rest, keyword, dissolve)) {
                        return false;
                    }
                    m_current->m_dissolve = dissolve;
                    return true;
                }
                if (keyword == "Tr") {
                    float transparency = 0.0f;
                    if (!TryReadSingleNumber(rest, keyword, transparency)) {
                        return false;
                    }
                    if (!m_current->m_transparency) {
                        m_current->m_firstTransparencyLine = lineNumber;
                    }
                    m_current->m_transparency = transparency;
                    return true;
                }
                return TryReadTexture(rest, lineNumber);
            }

            /// @brief 読んでいる材質を終え、A を決めて m_materials に入れる（同じ名前が先にあれば入れない）。
            void FinishMaterial() {
                if (!m_current) {
                    return;
                }
                MtlMaterialState& state = *m_current;
                // d を優先する（書いた順によらない）。d が無ければ 1 - Tr（tinyobjloader と同じ。Tr の意味はツールで逆のことがある）
                float alpha = 1.0f;
                if (state.m_dissolve) {
                    alpha = *state.m_dissolve;
                }
                else if (state.m_transparency) {
                    alpha = 1.0f - *state.m_transparency;
                    if (!state.m_isDuplicate) {
                        if (m_transparencyOnlyCount == 0) {
                            m_firstTransparencyOnlyLine = state.m_firstTransparencyLine;
                        }
                        ++m_transparencyOnlyCount;
                    }
                }
                state.m_data.m_baseColor.w = std::clamp(alpha, 0.0f, 1.0f);
                if (!state.m_isDuplicate) {
                    m_materials.push_back(std::move(state.m_data));
                }
                m_current.reset();
            }

            /// @brief 読めなかった理由を覚える。
            /// @return いつも false（return Fail(...) と書くため）
            [[nodiscard]] bool Fail(std::string reason) {
                m_errorReason = std::move(reason);
                return false;
            }

            /// @brief newmtl を読み、新しい材質を始める（前の材質は終える）。
            /// @param name 名前（行の残り全部。前後の空白を外したもの）
            [[nodiscard]] bool TryBeginMaterial(std::string_view name) {
                if (name.empty()) {
                    return Fail("newmtl needs a material name");
                }
                FinishMaterial();
                MtlMaterialState& state = m_current.emplace();
                state.m_data.m_name = name;
                // 同じ名前は先のものを使う（後のものも形の誤りは確かめるので、読みはする）
                state.m_isDuplicate = std::ranges::any_of(m_materials, [name](const MtlMaterialData& material) { return material.m_name == name; });
                return true;
            }

            /// @brief 数のトークンを 1 つ読む（d と Tr。2 つ目から後は読まない）。
            [[nodiscard]] bool TryReadSingleNumber(std::string_view rest, std::string_view keyword, float& outValue) {
                const std::string_view token = NextToken(rest);
                if (token.empty()) {
                    return Fail(std::format("{} needs 1 number", keyword));
                }
                return TryParseFloat(token, outValue, m_errorReason);
            }

            /// @brief Kd の r [g b] を読み、ガンマの値にして基本色の RGB にする（数が 1 つなら g と b も r にする）。
            [[nodiscard]] bool TryReadColor(std::string_view rest) {
                std::array<float, 3> values{};
                std::size_t count = 0;
                for (std::string_view token = NextToken(rest); !token.empty(); token = NextToken(rest)) {
                    if (count == values.size()) {
                        return Fail("Kd needs 1 or 3 numbers (r [g b])");
                    }
                    if (!TryParseFloat(token, values[count], m_errorReason)) {
                        return false;
                    }
                    ++count;
                }
                if (count != 1 && count != 3) {
                    return Fail("Kd needs 1 or 3 numbers (r [g b])");
                }
                if (count == 1) {
                    values[1] = values[0];
                    values[2] = values[0];
                }
                Vector4& baseColor = m_current->m_data.m_baseColor;
                baseColor.x = LinearToGamma(values[0]);
                baseColor.y = LinearToGamma(values[1]);
                baseColor.z = LinearToGamma(values[2]);
                return true;
            }

            /// @brief map_Kd を読む（選択肢を読み飛ばし、残り全部をパスにする）。
            /// @param rest       map_Kd の後ろ
            /// @param lineNumber 行の番号（選択肢の Warn と、パスの Error に出す）
            [[nodiscard]] bool TryReadTexture(std::string_view rest, std::size_t lineNumber) {
                bool hasOption = false;
                for (;;) {
                    std::string_view afterOption = rest;
                    const std::string_view name = NextToken(afterOption);
                    const auto* const option = std::ranges::find(kMtlTextureOptions, name, &MtlTextureOption::m_name);
                    if (option == std::ranges::end(kMtlTextureOptions)) {
                        break;
                    }
                    hasOption = true;
                    for (std::size_t i = 0; i < option->m_maxValueCount; ++i) {
                        std::string_view afterValue = afterOption;
                        const std::string_view value = NextToken(afterValue);
                        // 最小の数より後は、数だけを値とする（"-s 2 2 a.png" の a.png はパス）
                        float number = 0.0f;
                        std::string unusedReason;
                        if (value.empty() || (i >= option->m_minValueCount && !TryParseFloat(value, number, unusedReason))) {
                            break;
                        }
                        afterOption = afterValue;
                    }
                    rest = afterOption;
                }
                // パスは選択肢の後の残り全部（空白を含んでよい）
                const std::string_view pathText = RemoveQuotes(TrimSpaces(rest));
                if (pathText.empty()) {
                    return Fail("map_Kd needs a texture path");
                }
                // 同じ名前の 2 つ目からは使わないので、選択肢の Warn とパスの Error も出さない（Tr の Warn と同じ。形の誤りは確かめる）
                if (m_current->m_isDuplicate) {
                    return true;
                }
                if (hasOption && m_firstOptionLine == 0) {
                    m_firstOptionLine = lineNumber;
                }
                // パスが使えないときは、その材質のテクスチャだけをあきらめる（基本色は残す）
                std::filesystem::path& texture = m_current->m_data.m_baseColorTexture;
                texture.clear();
                const std::optional<std::filesystem::path> path = TryUtf8ToPath(pathText);
                if (!path) {
                    m_textureErrors.push_back(std::format("failed: texture path in the material library is not valid UTF-8 ({}, line {}). Save the file as UTF-8.", m_sourceText, lineNumber));
                    return true;
                }
                // Blender の Path Mode の既定（Auto）は、書き出し先のフォルダの外のテクスチャを絶対パスで書く
                if (path->has_root_path()) {
                    m_textureErrors.push_back(std::format("failed: texture path in the material library must be relative ({}, line {}). In Blender's OBJ export, set Path Mode to \"Relative\" and keep the textures inside the Assets folder.", m_sourceText, lineNumber));
                    return true;
                }
                texture = *path;
                return true;
            }
        };
    } // namespace

    std::optional<ObjMeshData> TryParseObj(std::string_view text, const std::filesystem::path& sourcePath) {
        ObjReader reader;
        // 形の誤りは、ファイル全体を失敗にする（一部が欠けたモデルを、黙って描かない）
        if (const std::size_t errorLine = ReadLines(text, reader); errorLine != 0) {
            ENGINE_LOG_ERROR(std::format("failed: cannot parse the OBJ file ({}, line {}: {}).", PathToUtf8(sourcePath), errorLine, reader.m_errorReason));
            return std::nullopt;
        }
        if (reader.m_indexCount == 0) {
            ENGINE_LOG_ERROR(std::format("failed: cannot parse the OBJ file ({}: no faces).", PathToUtf8(sourcePath)));
            return std::nullopt;
        }
        reader.BuildSubMeshes();
        // 扇形で崩れる凹んだ面は、読むのを止めずに、ファイルごとに 1 回だけ知らせる
        if (reader.m_concaveFaceCount > 0) {
            ENGINE_LOG_WARN(std::format("{} polygons in the OBJ file are concave and are drawn wrong when split from their first corner ({}, first at line {}). Export with \"Triangulated Mesh\" in Blender.",
                reader.m_concaveFaceCount, PathToUtf8(sourcePath), reader.m_firstConcaveLine));
        }
        return std::move(reader.m_data);
    }

    std::optional<std::vector<MtlMaterialData>> TryParseMtl(std::string_view text, const std::filesystem::path& sourcePath) {
        MtlReader reader;
        reader.m_sourceText = PathToUtf8(sourcePath);
        // 形の誤りは、ファイル全体を失敗にする（OBJ と同じ。Blender は書かない形なので、どこかで壊れたファイル）
        if (const std::size_t errorLine = ReadLines(text, reader); errorLine != 0) {
            ENGINE_LOG_ERROR(std::format("failed: cannot parse the material library ({}, line {}: {}). Its materials are drawn white.", reader.m_sourceText, errorLine, reader.m_errorReason));
            return std::nullopt;
        }
        reader.FinishMaterial();
        for (const std::string& message : reader.m_textureErrors) {
            ENGINE_LOG_ERROR(message);
        }
        // Tr と選択肢は、読むのを止めずに、ファイルごとに 1 回だけ知らせる
        if (reader.m_transparencyOnlyCount > 0) {
            ENGINE_LOG_WARN(std::format("{} materials have Tr but no d; their alpha is read as 1 - Tr ({}, first at line {}). If they disappear, the tool wrote Tr as opacity: write d instead (1 = opaque).",
                reader.m_transparencyOnlyCount, reader.m_sourceText, reader.m_firstTransparencyOnlyLine));
        }
        if (reader.m_firstOptionLine != 0) {
            ENGINE_LOG_WARN(std::format("map_Kd options are not used ({}, first at line {}).", reader.m_sourceText, reader.m_firstOptionLine));
        }
        return std::move(reader.m_materials);
    }
} // namespace Engine
