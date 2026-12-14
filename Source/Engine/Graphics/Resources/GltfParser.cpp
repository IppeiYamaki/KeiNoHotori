#include "Engine/Graphics/Resources/GltfParser.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <format>
#include <limits>
#include <map>
#include <memory>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "Engine/Graphics/Animation/HumanoidBones.h"
#include "Engine/Graphics/Animation/ModelMorphs.h"
#include "Engine/Graphics/Animation/ModelPose.h"
#include "Engine/Graphics/Animation/ModelSkeleton.h"
#include "Engine/Graphics/Animation/ModelSpringBones.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/VertexTypes.h"
#include "Engine/Utility/Base64.h"
#include "Engine/Utility/Json.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/Math/ColorSpace.h"
#include "Engine/Utility/Math/FiniteChecks.h"
#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Quaternion.h"
#include "Engine/Utility/Math/Vector2.h"
#include "Engine/Utility/Math/Vector3.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        /// @brief .glb の頭（"glTF" のリトルエンディアン）、版、チャンクの種類（"JSON" と "BIN\0"）。
        constexpr std::uint32_t kGlbMagic = 0x46546C67u;
        constexpr std::uint32_t kGlbVersion = 2;
        constexpr std::uint32_t kGlbChunkJson = 0x4E4F534Au;
        constexpr std::uint32_t kGlbChunkBin = 0x004E4942u;
        constexpr std::size_t kGlbHeaderSize = 12;
        constexpr std::size_t kGlbChunkHeaderSize = 8;

        /// @brief data: の URI の頭と、base64 の印（"data:<MIME の型>;base64,<中身>"）。
        constexpr std::string_view kDataUriPrefix = "data:";
        constexpr std::string_view kBase64Marker = ";base64";

        /// @brief 読む材質の拡張（extensionsRequired にあっても読める。9e1b）。
        constexpr std::string_view kUnlitExtension = "KHR_materials_unlit";
        constexpr std::string_view kEmissiveStrengthExtension = "KHR_materials_emissive_strength";
        constexpr std::array<std::string_view, 2> kSupportedRequiredExtensions = { kUnlitExtension, kEmissiveStrengthExtension };
        /// @brief VRM 1.0 の MToon の材質の拡張（9m8c）。
        constexpr std::string_view kMToon1Extension = "VRMC_materials_mtoon";

        /// @brief bufferView の byteStride の範囲（glTF 2.0 の決まり）。
        constexpr std::uint64_t kMinByteStride = 4;
        constexpr std::uint64_t kMaxByteStride = 252;

        /// @brief プリミティブの mode の TRIANGLES（既定の値）。
        constexpr std::uint64_t kModeTriangles = 4;

        /// @brief accessor の componentType（読む物だけ）。
        constexpr std::uint64_t kComponentByte = 5120;
        constexpr std::uint64_t kComponentUnsignedByte = 5121;
        constexpr std::uint64_t kComponentShort = 5122;
        constexpr std::uint64_t kComponentUnsignedShort = 5123;
        constexpr std::uint64_t kComponentUnsignedInt = 5125;
        constexpr std::uint64_t kComponentFloat = 5126;

        /// @brief 頂点の属性の accessor の決まり（type、許す componentType、整数の成分に normalized を求めるか）。
        struct AttributeRule final {
            std::string_view m_type;
            std::span<const std::uint64_t> m_componentTypes;
            bool m_shouldRequireNormalized = false;
        };

        /// @brief POSITION と NORMAL（float の VEC3）と、TEXCOORD_0（float か、正規化した u8 / u16 の VEC2）の決まり。
        constexpr std::array<std::uint64_t, 1> kFloatComponentTypes{ kComponentFloat };
        constexpr std::array<std::uint64_t, 3> kTexCoordComponentTypes{ kComponentFloat, kComponentUnsignedByte, kComponentUnsignedShort };
        constexpr AttributeRule kVec3FloatRule{ "VEC3", kFloatComponentTypes, false };
        constexpr AttributeRule kTexCoordRule{ "VEC2", kTexCoordComponentTypes, true };

        /// @brief スキンとアニメの accessor の決まり（9 の段の 9m2）。JOINTS_n は u8 か u16 の VEC4（normalized は不可。TryReadSkinWeights が見る）、
        ///        WEIGHTS_n は float か正規化した u8 / u16 の VEC4、逆バインド行列は float の MAT4、アニメの時刻は float の SCALAR、rotation の値は float か
        ///        正規化した整数の VEC4、weights の値は float か正規化した整数の SCALAR（仕様の表のとおり）。
        constexpr std::array<std::uint64_t, 2> kJointComponentTypes{ kComponentUnsignedByte, kComponentUnsignedShort };
        constexpr std::array<std::uint64_t, 5> kNormalizedComponentTypes{ kComponentFloat, kComponentByte, kComponentUnsignedByte, kComponentShort,
            kComponentUnsignedShort };
        constexpr AttributeRule kJointsRule{ "VEC4", kJointComponentTypes, false };
        constexpr AttributeRule kWeightsRule{ "VEC4", kTexCoordComponentTypes, true };
        constexpr AttributeRule kMat4FloatRule{ "MAT4", kFloatComponentTypes, false };
        constexpr AttributeRule kScalarFloatRule{ "SCALAR", kFloatComponentTypes, false };
        constexpr AttributeRule kRotationOutputRule{ "VEC4", kNormalizedComponentTypes, true };
        constexpr AttributeRule kWeightsOutputRule{ "SCALAR", kNormalizedComponentTypes, true };

        /// @brief 1 つの頂点の重みの数（VertexSkinWeights と同じ）と、JOINTS_n / WEIGHTS_n の組の数（_0 と _1 を読む）。
        constexpr std::size_t kMaxInfluences = 4;
        constexpr std::size_t kSkinAttributeSets = 2;

        /// @brief 一様でない大きさ（骨のワールドの行の長さの差）と、回転と移動だけでない逆バインド行列（行の長さの 1 からのずれ）を見分ける幅。
        constexpr float kScaleTolerance = 1.0e-3f;

        /// @brief 2 つの skin が同じ骨を違う逆バインド行列で指すとみなす幅（成分の差の最大）。
        constexpr float kBindTolerance = 1.0e-4f;

        /// @brief アニメのキーの時刻を合わせるときに、これより近い時刻は 1 つにまとめる（1 フレームの 1/1000 秒。FBX の読み手の kMergeKeyTicks と同じ長さ）。
        constexpr double kMergeSeconds = 1.0 / 30000.0;

        /// @brief CUBICSPLINE の区間に置く標本の細かさ（1 秒あたり。区間の長さ × これ を切り上げた数に分け、少なくとも 2 つに分ける。キーの間は線形と
        ///        Slerp で引くので、4 つに分けるだけでは、急な曲線で 2 cm ずれた。Python の写し gltf_check.py の場面 A）。
        constexpr double kCubicSamplesPerSecond = 60.0;

        /// @brief 1 本のトラックの標本の数と、1 つのクリップの標本の数の上限（壊れた時刻で、標本を大きく作らない）。
        constexpr std::size_t kMaxTrackSamples = std::size_t{ 1 } << 20;
        constexpr std::size_t kMaxClipSamples = std::size_t{ 8 } << 20;

        /// @brief モーフの targets の数の、ファイルの全部の形のノードの合計の上限（壊れたファイルで、名前と差分の列を大きく作らない。単位 ② のレビューの C3）。
        constexpr std::size_t kMaxMorphTargets = 4096;

        /// @brief targets の POSITION として読む数（float）の、ファイルの全部の合計の上限（同じ大きな accessor を多くの targets が指すファイルで、
        ///        確保がファイルの何倍にもならないように。256 MiB 分）。
        constexpr std::size_t kMaxMorphTargetValues = std::size_t{ 64 } << 20;

        /// @brief アニメの channel が読む曲線の値（float）の合計の上限（同じ大きな sampler を多くの channel が指すファイルで、確保を大きくしない。128 MiB 分）。
        constexpr std::size_t kMaxCurveValues = std::size_t{ 32 } << 20;

        /// @brief 揺れものの当たりの球の数と、鎖が指す当たりの数の合計の上限（毎フレームの手間は 関節 × 鎖の当たり。VRoid は 28 個と 600 ほど）。
        constexpr std::size_t kMaxSpringColliders = 1024;
        constexpr std::size_t kMaxSpringChainColliders = std::size_t{ 1 } << 16;

        /// @brief 頂点とインデックスの数の上限（Mesh は数を 32 ビットで持つ）。
        constexpr std::size_t kMaxElementCount = std::numeric_limits<std::uint32_t>::max();

        /// @brief ノードの木の深さの上限（壊れたファイルで呼び出しの深さが尽きないように）。
        constexpr std::size_t kMaxNodeDepth = 256;

        /// @brief JSON の数として正確に持てる整数の上限（2^53）。
        constexpr double kMaxExactInteger = 9007199254740992.0;

        // 座標の変換は、次の関数と、EmitTriangle の三角形の順（(a, b, c) を (a, c, b) にする）だけで行う（ObjParser と同じ形）。
        // glTF は右手系で Y が上、UV は左上が原点、反時計回りが表。このフレームワークは左手系で Y が上、UV は左上が原点、時計回りが表。
        // X の符号を変えるので、モデルの前（glTF の +Z。Blender の前の −Y）は、このフレームワークでも +Z（Transform::Forward()）になる（OBJ と同じ）。
        // VRM 0.x（extensions.VRM のあるファイル）のモデルは前が −Z を向くので、X の代わりに Z の符号を変える（X の符号を変えて Y の周りに 180 度回すのと
        // 同じ。前が +Z になる。9 の段の 9m3。FW12-AST-003）。どちらも鏡に写す直しなので、三角形の順は同じく逆にする。

        /// @brief 左手系へ直すときに符号を変える軸（ファイルごとに 1 つ）。
        enum class MirrorAxis : std::uint8_t {
            X, ///< glTF の決まり（前が +Z）
            Z, ///< VRM 0.x（前が −Z。9m3）
        };

        /// @brief glTF の位置か法線を、このフレームワークの座標にする（X か Z の符号を変える）。
        [[nodiscard]] constexpr Vector3 ConvertGltfVector(MirrorAxis axis, const Vector3& value) {
            return axis == MirrorAxis::Z ? Vector3{ value.x, value.y, -value.z } : Vector3{ -value.x, value.y, value.z };
        }

        /// @brief リトルエンディアンの 32 ビットの符号なしの整数を読む（範囲は呼ぶ側が確かめる）。
        [[nodiscard]] std::uint32_t ReadU32(std::string_view bytes, std::size_t offset) {
            std::uint32_t value = 0;
            std::memcpy(&value, bytes.data() + offset, sizeof(value));
            return value;
        }

        /// @brief JSON の値が 0 以上の整数か（glTF の番号、長さ、数）。正確に持てる範囲の外と、小数は false。
        [[nodiscard]] bool TryGetUnsigned(const JsonValue* value, std::uint64_t& outValue) {
            if (value == nullptr || !value->IsNumber()) {
                return false;
            }
            const double number = value->GetNumber();
            if (!(number >= 0.0) || number > kMaxExactInteger || std::floor(number) != number) {
                return false;
            }
            outValue = static_cast<std::uint64_t>(number);
            return true;
        }

        /// @brief JSON の配列から、決まった数の、float に収まる有限の数を読む。
        /// @note  JSON の数は double なので、有限でも float に収まらない数（1e39 など）がある。float にすると無限大になり、Material の setter のアサートや、
        ///        有限でない頂点に当たるので断る（8f の ②）。
        [[nodiscard]] bool TryGetNumbers(const JsonValue* value, std::span<float> outValues) {
            if (value == nullptr || !value->IsArray() || value->GetSize() != outValues.size()) {
                return false;
            }
            for (std::size_t i = 0; i < outValues.size(); ++i) {
                const JsonValue* element = value->At(i);
                if (element == nullptr || !element->IsNumber()) {
                    return false;
                }
                const double number = element->GetNumber();
                if (!std::isfinite(number) || std::abs(number) > static_cast<double>(std::numeric_limits<float>::max())) {
                    return false;
                }
                outValues[i] = static_cast<float>(number);
            }
            return true;
        }

        /// @brief JSON の 1 つの数を、float に収まる有限の値として読む（TryGetNumbers と同じ決まり。9e1b）。
        [[nodiscard]] bool TryGetNumber(const JsonValue* value, float& outValue) {
            if (value == nullptr || !value->IsNumber()) {
                return false;
            }
            const double number = value->GetNumber();
            if (!std::isfinite(number) || std::abs(number) > static_cast<double>(std::numeric_limits<float>::max())) {
                return false;
            }
            outValue = static_cast<float>(number);
            return true;
        }

        /// @brief componentType の 1 成分のバイトの数（読まない種類は 0）。
        [[nodiscard]] std::size_t GetComponentSize(std::uint64_t componentType) {
            switch (componentType) {
            case kComponentByte:
            case kComponentUnsignedByte:
                return 1;
            case kComponentShort:
            case kComponentUnsignedShort:
                return 2;
            case kComponentUnsignedInt:
            case kComponentFloat:
                return 4;
            default:
                return 0;
            }
        }

        /// @brief accessor の type の成分の数（読まない種類は 0）。
        [[nodiscard]] std::size_t GetComponentCount(std::string_view type) {
            if (type == "SCALAR") {
                return 1;
            }
            if (type == "VEC2") {
                return 2;
            }
            if (type == "VEC3") {
                return 3;
            }
            if (type == "VEC4") {
                return 4;
            }
            if (type == "MAT4") {
                return 16; // 逆バインド行列だけが使う（float の MAT4 は列の詰め物が無い）
            }
            return 0;
        }

        /// @brief 行列の左上の 3×3 の行列式（負なら、ノードは鏡に映す）。
        [[nodiscard]] float GetDeterminant3x3(const Matrix& matrix) {
            const float a = matrix.Get(0, 0);
            const float b = matrix.Get(0, 1);
            const float c = matrix.Get(0, 2);
            const float d = matrix.Get(1, 0);
            const float e = matrix.Get(1, 1);
            const float f = matrix.Get(1, 2);
            const float g = matrix.Get(2, 0);
            const float h = matrix.Get(2, 1);
            const float i = matrix.Get(2, 2);
            return a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
        }

        /// @brief 長さ 1 にする（長さが 0 か、有限でなければ Up）。
        [[nodiscard]] Vector3 NormalizeOrUp(const Vector3& value) {
            const float lengthSquared = value.LengthSquared();
            if (!(lengthSquared > 0.0f) || !std::isfinite(lengthSquared)) {
                return Vector3::Up();
            }
            return value / std::sqrt(lengthSquared);
        }

        // 骨の表を作るファイル（9 の段の 9m2）の式。行列は行ベクトル（このフレームワークの Matrix）で、右手系の glTF の行列を、X の符号を変えて左手系にする
        // （ConvertGltfVector と同じ反転を、行列は S M S、クォータニオンは (x, −y, −z, w) で行う。S = diag(−1, 1, 1, 1)）。VRM 0.x（9m3）は Z の符号を変える
        // （S = diag(1, 1, −1, 1)、クォータニオンは (−x, −y, z, w)）。

        /// @brief 行列の X か Z の符号を変える（S M S。行か列のどちらか一方が、その軸の成分だけ符号が変わる）。
        [[nodiscard]] Matrix ConvertGltfMatrix(MirrorAxis axis, const Matrix& matrix) {
            const int mirrored = axis == MirrorAxis::Z ? 2 : 0;
            Matrix result = matrix;
            for (int row = 0; row < 4; ++row) {
                for (int column = 0; column < 4; ++column) {
                    if ((row == mirrored) != (column == mirrored)) {
                        result.Set(row, column, -matrix.Get(row, column));
                    }
                }
            }
            return result;
        }

        /// @brief クォータニオンの X か Z の符号を変える（S で挟んだ回転は、軸が S で写り、角度が逆になる）。
        [[nodiscard]] Quaternion ConvertGltfQuaternion(MirrorAxis axis, const Quaternion& value) {
            return axis == MirrorAxis::Z ? Quaternion(-value.x, -value.y, value.z, value.w) : Quaternion(value.x, -value.y, -value.z, value.w);
        }

        /// @brief 長さ 1 にしたクォータニオン（長さが 0 か、有限でなければ回転なし）。double で測る（大きい値の 2 乗の和で、float があふれないように）。
        [[nodiscard]] Quaternion NormalizeQuaternion(double x, double y, double z, double w) {
            const double length = std::sqrt(x * x + y * y + z * z + w * w);
            if (!(length > 0.0) || !std::isfinite(length)) {
                return Quaternion::Identity();
            }
            return Quaternion(static_cast<float>(x / length), static_cast<float>(y / length), static_cast<float>(z / length), static_cast<float>(w / length));
        }

        /// @brief 行列の左上の 3×3 の行の長さ（0 から 2 の行）。
        [[nodiscard]] std::array<float, 3> GetRowLengths(const Matrix& matrix) {
            std::array<float, 3> lengths{};
            for (int row = 0; row < 3; ++row) {
                const float x = matrix.Get(row, 0);
                const float y = matrix.Get(row, 1);
                const float z = matrix.Get(row, 2);
                lengths[static_cast<std::size_t>(row)] = std::sqrt(x * x + y * y + z * z);
            }
            return lengths;
        }

        /// @brief 行列の左上の 3×3 を直交に直す（大きさを外す。平行移動はそのまま。つぶれているか有限でなければ、回転なし）。FbxParser の MakeRigidMatrix と
        ///        同じ手順の float 版（1 行目をそのまま、2 行目から 1 行目の成分を引き、3 行目は外積。鏡に映す成分は外れる）。
        [[nodiscard]] Matrix MakeRigidGltfMatrix(const Matrix& matrix) {
            Matrix result = Matrix::Identity();
            result.Set(3, 0, matrix.Get(3, 0));
            result.Set(3, 1, matrix.Get(3, 1));
            result.Set(3, 2, matrix.Get(3, 2));
            Vector3 row0(matrix.Get(0, 0), matrix.Get(0, 1), matrix.Get(0, 2));
            Vector3 row1(matrix.Get(1, 0), matrix.Get(1, 1), matrix.Get(1, 2));
            const float length0 = row0.Length();
            if (!(length0 > 0.0f) || !std::isfinite(length0)) {
                return result;
            }
            row0 = row0 / length0;
            row1 = row1 - row0 * row1.Dot(row0);
            const float length1 = row1.Length();
            if (!(length1 > 0.0f) || !std::isfinite(length1)) {
                return result;
            }
            row1 = row1 / length1;
            const Vector3 row2 = row0.Cross(row1);
            const std::array<Vector3, 3> rows = { row0, row1, row2 };
            for (int row = 0; row < 3; ++row) {
                result.Set(row, 0, rows[static_cast<std::size_t>(row)].x);
                result.Set(row, 1, rows[static_cast<std::size_t>(row)].y);
                result.Set(row, 2, rows[static_cast<std::size_t>(row)].z);
            }
            return result;
        }

        /// @brief 直交の回転の行列（左上の 3×3。行ベクトルの形で、XMMatrixRotationQuaternion の並び）をクォータニオンにする（対角の和がいちばん大きい
        ///        成分から求める。FbxTransform の MakeQuaternionFromFbxRotation と同じ式の float 版。渡す前に MakeRigidGltfMatrix で直交に直す）。
        [[nodiscard]] Quaternion MakeQuaternionFromRigid(const Matrix& rigid) {
            const double r00 = rigid.Get(0, 0);
            const double r01 = rigid.Get(0, 1);
            const double r02 = rigid.Get(0, 2);
            const double r10 = rigid.Get(1, 0);
            const double r11 = rigid.Get(1, 1);
            const double r12 = rigid.Get(1, 2);
            const double r20 = rigid.Get(2, 0);
            const double r21 = rigid.Get(2, 1);
            const double r22 = rigid.Get(2, 2);
            const double trace = r00 + r11 + r22;
            if (trace > 0.0) {
                const double s = std::sqrt(trace + 1.0) * 2.0;
                return NormalizeQuaternion((r12 - r21) / s, (r20 - r02) / s, (r01 - r10) / s, s * 0.25);
            }
            if (r00 > r11 && r00 > r22) {
                const double s = std::sqrt(1.0 + r00 - r11 - r22) * 2.0;
                return NormalizeQuaternion(s * 0.25, (r01 + r10) / s, (r02 + r20) / s, (r12 - r21) / s);
            }
            if (r11 > r22) {
                const double s = std::sqrt(1.0 + r11 - r00 - r22) * 2.0;
                return NormalizeQuaternion((r01 + r10) / s, s * 0.25, (r12 + r21) / s, (r20 - r02) / s);
            }
            const double s = std::sqrt(1.0 + r22 - r00 - r11) * 2.0;
            return NormalizeQuaternion((r02 + r20) / s, (r12 + r21) / s, s * 0.25, (r01 - r10) / s);
        }

        /// @brief 2 つのクォータニオンの球面の線形の補い（double。短い方を回る。ほぼ同じ向きなら線形にして長さ 1 に直す。Python の写しと同じ式）。
        [[nodiscard]] std::array<double, 4> SlerpDouble(std::array<double, 4> from, std::array<double, 4> to, double t) {
            double dot = from[0] * to[0] + from[1] * to[1] + from[2] * to[2] + from[3] * to[3];
            if (dot < 0.0) {
                for (double& value : to) {
                    value = -value;
                }
                dot = -dot;
            }
            std::array<double, 4> result{};
            if (dot > 0.9995) {
                for (std::size_t i = 0; i < 4; ++i) {
                    result[i] = from[i] + (to[i] - from[i]) * t;
                }
                return result; // 呼ぶ側が長さ 1 に直す
            }
            const double theta = std::acos(std::min(1.0, dot));
            const double s = std::sin(theta);
            const double weightFrom = std::sin((1.0 - t) * theta) / s;
            const double weightTo = std::sin(t * theta) / s;
            for (std::size_t i = 0; i < 4; ++i) {
                result[i] = from[i] * weightFrom + to[i] * weightTo;
            }
            return result;
        }

        /// @brief ログに出す文の中の制御文字（改行や NUL）を ? にする（ファイルに書かれた字で、ログの行が切れたり、偽の行ができたりしないように）。
        [[nodiscard]] std::string ToPrintable(std::string_view text) {
            std::string printable(text);
            for (char& character : printable) {
                if (static_cast<unsigned char>(character) < 0x20 || character == 0x7F) {
                    character = '?';
                }
            }
            return printable;
        }

        /// @brief URI の %XX を解く（glTF の uri は URI の決まりで書かれる）。誤った %XX なら std::nullopt。
        [[nodiscard]] std::optional<std::string> TryDecodePercent(std::string_view text) {
            std::string decoded;
            decoded.reserve(text.size());
            for (std::size_t i = 0; i < text.size(); ++i) {
                if (text[i] != '%') {
                    decoded.push_back(text[i]);
                    continue;
                }
                if (i + 2 >= text.size()) {
                    return std::nullopt;
                }
                const auto hexValue = [](char character) -> int {
                    if (character >= '0' && character <= '9') {
                        return character - '0';
                    }
                    if (character >= 'A' && character <= 'F') {
                        return character - 'A' + 10;
                    }
                    if (character >= 'a' && character <= 'f') {
                        return character - 'a' + 10;
                    }
                    return -1;
                };
                const int high = hexValue(text[i + 1]);
                const int low = hexValue(text[i + 2]);
                if (high < 0 || low < 0) {
                    return std::nullopt;
                }
                decoded.push_back(static_cast<char>(high * 16 + low));
                i += 2;
            }
            return decoded;
        }

        /// @brief data: の URI の中身（MIME の型と、base64 を解いたバイト）。
        struct DataUri final {
            std::string m_mimeType;
            std::vector<std::uint8_t> m_bytes;
        };

        /// @brief 要素を確保する前に確かめた accessor の頭（壊れた count で大きく確保しないため、数と範囲を先に確かめる。PmxParser の ReadCount と同じ考え）。
        struct AccessorView final {
            std::string_view m_type; ///< type（"VEC3" など。無ければ空。JSON の木を指す）
            std::uint64_t m_componentType = 0;
            std::size_t m_count = 0;
            std::size_t m_componentCount = 0; ///< 1 要素の成分の数（読まない type は 0）
            std::size_t m_componentSize = 0;  ///< 1 成分のバイトの数（読まない componentType は 0）
            std::size_t m_stride = 0;         ///< 要素の間のバイトの数
            bool m_isNormalized = false;
            bool m_hasBufferView = false;          ///< false なら、中身は全部 0（sparse は読まない）
            std::span<const std::uint8_t> m_bytes; ///< 最初の要素の頭から最後の要素の終わりまで（m_hasBufferView のときだけ）
        };

        /// @brief glTF の 1 つの材質の、サブメッシュの束（材質ごとのインデックス）。
        struct MaterialGroup final {
            std::int64_t m_materialIndex = -1; ///< glTF の materials の番号（−1 は材質の無いプリミティブ）
            std::vector<std::uint32_t> m_indices;
            std::vector<std::vector<std::uint32_t>> m_lodIndices; ///< 段 1 から順のインデックス（名前の約束の段があるファイルだけ。DOD-2a の ⑤）

            /// @brief 段 level のインデックスの列。
            [[nodiscard]] std::vector<std::uint32_t>& GetLevelIndices(std::uint32_t level) {
                if (level == 0) {
                    return m_indices;
                }
                if (m_lodIndices.size() < level) {
                    m_lodIndices.resize(level);
                }
                return m_lodIndices[level - 1];
            }

            /// @brief どの段にもインデックスが無いか。
            [[nodiscard]] bool IsEmpty() const {
                return m_indices.empty() && std::ranges::all_of(m_lodIndices, [](const std::vector<std::uint32_t>& indices) { return indices.empty(); });
            }
        };

        /// @brief 名前の約束で分ける段の上限（LodGroup の kMaxLodLevels と同じ。Graphics から Scene を見ないので値で持つ。DOD-2a の ⑤）。
        constexpr std::uint32_t kMaxGltfLodLevels = 8;

        /// @brief ノードが入る段の範囲（既定は全部の段。first > last はどの段にも入らない）。
        struct NodeLodRange final {
            std::uint32_t m_first = 0;
            std::uint32_t m_last = std::numeric_limits<std::uint32_t>::max();

            [[nodiscard]] bool Contains(std::uint32_t level) const { return m_first <= level && level <= m_last; }
            [[nodiscard]] bool IsAll() const { return m_first == 0 && m_last == std::numeric_limits<std::uint32_t>::max(); }
        };

        /// @brief ノードの名前の終わりの `_LOD<数字>`（LOD の大文字小文字は見ない）を読む。
        /// @return 前の名前と番号。約束に当たらなければ std::nullopt
        [[nodiscard]] std::optional<std::pair<std::string, std::uint32_t>> TryParseLodName(std::string_view name) {
            const std::size_t digits = name.find_last_not_of("0123456789");
            if (digits == std::string_view::npos || digits + 1 == name.size() || name.size() - digits - 1 > 3 || digits < 3) {
                return std::nullopt;
            }
            const std::string_view mark = name.substr(digits - 3, 4);
            if (mark[0] != '_' || (mark[1] != 'L' && mark[1] != 'l') || (mark[2] != 'O' && mark[2] != 'o') || (mark[3] != 'D' && mark[3] != 'd')) {
                return std::nullopt;
            }
            std::uint32_t number = 0;
            for (const char digit : name.substr(digits + 1)) {
                number = number * 10 + static_cast<std::uint32_t>(digit - '0');
            }
            return std::pair{ std::string(name.substr(0, digits - 3)), number };
        }

        /// @brief ノードの TRS の値（右手系のまま。matrix のノードは、移動と、剛体にした回転だけ）。9m2 のアニメが、曲線の無い成分の値に使う。
        struct NodeTrs final {
            Vector3 m_translation;
            Quaternion m_rotation = Quaternion::Identity(); ///< 長さ 1
            Vector3 m_scale = Vector3(1.0f, 1.0f, 1.0f);
            bool m_isMatrix = false; ///< matrix で書いたノード（アニメの的にはならない決まり）
        };

        /// @brief 場面の木の 1 つのノード（前順。親が先）。
        struct SceneNode final {
            std::uint64_t m_index = 0;    ///< glTF の nodes の番号
            std::int32_t m_parent = -1;   ///< 親の SceneNode の位置（根は -1）
            Matrix m_local;               ///< 自分の行列（右手系。行ベクトル）
            Matrix m_world;               ///< ワールド（右手系。自分の行列 × 親のワールド。前の VisitNode と同じ float の掛け算）
            NodeTrs m_trs;                ///< TRS の値
            std::int64_t m_mesh = -1;     ///< meshes の番号（無ければ -1）
            std::int64_t m_skin = -1;     ///< 骨の表を作るファイルで、形を skin で動かすなら skins の番号（9m2。ほかは -1）
            std::int32_t m_bone = -1;     ///< 骨の番号（骨でなければ -1。9m2）
            std::size_t m_firstMorph = 0; ///< このノードの形の、最初のモーフの番号（9m2）
            std::size_t m_morphCount = 0; ///< このノードの形の、モーフの数（targets の数。9m2）
            std::string m_name;           ///< 重ならない名前（骨とモーフの名前に使う。9m2）
        };

        /// @brief 頂点を 1 回だけ積むための、属性と targets の accessor の組と、積んだ最初の頂点（9m2）。
        struct SharedVertices final {
            std::vector<std::int64_t> m_accessors; ///< kSharedAttributeNames の順の属性と、targets の POSITION の accessor の番号（無ければ -1）
            std::uint32_t m_firstVertex = 0;
        };

        /// @brief 頂点を 1 回だけ積む鍵に入れる属性。
        constexpr std::array<std::string_view, 7> kSharedAttributeNames = { "POSITION", "NORMAL", "TEXCOORD_0", "JOINTS_0", "WEIGHTS_0", "JOINTS_1", "WEIGHTS_1" };

        /// @brief アニメの 1 本の曲線（時刻、値、補い方。9m2）。値は、キーごとに m_valueSize 個（CUBICSPLINE は、入りの接線、値、出の接線の 3 組）。
        struct Curve final {
            enum class Interpolation : std::uint8_t {
                Linear,
                Step,
                CubicSpline,
            };

            Interpolation m_interpolation = Interpolation::Linear;
            std::vector<float> m_times;  ///< 秒（減らない順）
            std::vector<float> m_values; ///< キーごとの値
            std::size_t m_valueSize = 0; ///< 1 組の値の数（translation と scale は 3、rotation は 4、weights は targets の数）
            bool m_isRotation = false;

            /// @brief k 番目のキーの値の 1 組の先頭（CUBICSPLINE は真ん中の組）。
            [[nodiscard]] const float* ValueAt(std::size_t key) const {
                const std::size_t stride = m_interpolation == Interpolation::CubicSpline ? m_valueSize * 3 : m_valueSize;
                const std::size_t offset = m_interpolation == Interpolation::CubicSpline ? m_valueSize : 0;
                return m_values.data() + key * stride + offset;
            }

            /// @brief 時刻 time の値（仕様の補い方。最初のキーより前は最初の値、最後より後は最後の値。回転は、線形なら短い方の球面の線形補間、3 次なら長さ 1 に直す）。
            void Evaluate(double time, std::span<double> outValues) const {
                const std::size_t count = m_times.size();
                const auto copyKey = [&](std::size_t key) {
                    const float* value = ValueAt(key);
                    for (std::size_t i = 0; i < m_valueSize; ++i) {
                        outValues[i] = value[i];
                    }
                };
                if (time <= m_times.front()) {
                    copyKey(0);
                    return;
                }
                if (time >= m_times.back()) {
                    copyKey(count - 1);
                    return;
                }
                const std::size_t next = static_cast<std::size_t>(std::upper_bound(m_times.begin(), m_times.end(), static_cast<float>(time)) - m_times.begin());
                const std::size_t key = next == 0 ? 0 : next - 1;
                if (key + 1 >= count) {
                    copyKey(count - 1);
                    return;
                }
                const double t0 = m_times[key];
                const double t1 = m_times[key + 1];
                const double span = t1 - t0;
                const double s = span > 0.0 ? (time - t0) / span : 0.0;
                if (m_interpolation == Interpolation::Step) {
                    copyKey(key);
                    return;
                }
                const float* a = ValueAt(key);
                const float* b = ValueAt(key + 1);
                if (m_interpolation == Interpolation::CubicSpline) {
                    const float* outTangent = a + m_valueSize; // a の出の接線（a の組の次）
                    const float* inTangent = b - m_valueSize;  // b の入りの接線（b の組の前）
                    const double s2 = s * s;
                    const double s3 = s2 * s;
                    const double h00 = 2.0 * s3 - 3.0 * s2 + 1.0;
                    const double h10 = s3 - 2.0 * s2 + s;
                    const double h01 = -2.0 * s3 + 3.0 * s2;
                    const double h11 = s3 - s2;
                    for (std::size_t i = 0; i < m_valueSize; ++i) {
                        outValues[i] = h00 * a[i] + h10 * span * outTangent[i] + h01 * b[i] + h11 * span * inTangent[i];
                    }
                    if (m_isRotation) {
                        NormalizeInPlace(outValues);
                    }
                    return;
                }
                if (m_isRotation) {
                    const std::array<double, 4> from = Normalized4(a);
                    const std::array<double, 4> to = Normalized4(b);
                    const std::array<double, 4> result = SlerpDouble(from, to, s);
                    for (std::size_t i = 0; i < 4; ++i) {
                        outValues[i] = result[i];
                    }
                    NormalizeInPlace(outValues);
                    return;
                }
                for (std::size_t i = 0; i < m_valueSize; ++i) {
                    outValues[i] = a[i] + (static_cast<double>(b[i]) - a[i]) * s;
                }
            }

        private:
            [[nodiscard]] static std::array<double, 4> Normalized4(const float* value) {
                std::array<double, 4> result = { value[0], value[1], value[2], value[3] };
                NormalizeInPlace(result);
                return result;
            }

            static void NormalizeInPlace(std::span<double> value) {
                double length = 0.0;
                for (const double element : value) {
                    length += element * element;
                }
                length = std::sqrt(length);
                if (!(length > 0.0) || !std::isfinite(length)) {
                    std::fill(value.begin(), value.end(), 0.0);
                    value[value.size() - 1] = 1.0;
                    return;
                }
                for (double& element : value) {
                    element /= length;
                }
            }
        };

        /// @brief glTF の読み手（1 回の TryParseGltf の中だけで使う）。読むのをやめる誤りは最初の 1 つを m_error に、読むのを続ける誤り（その材質の
        ///        テクスチャを諦めた、など）は m_nonFatalErrors に入れる。Error と Warn の文は、全部を TryParseGltf が出す（ログの発生元を TryParseGltf にする）。
        class GltfReader final {
        public:
            GltfReader(const std::filesystem::path& sourcePath, const GltfExternalFileReader& readExternalFile)
                : m_path(PathToUtf8(sourcePath)), m_readExternalFile(readExternalFile) {}

            // 参照のメンバと、自分の m_ownedBuffers を指す m_buffers を持つので写さない（PmxReader と同じ）
            GltfReader(const GltfReader&) = delete;
            GltfReader& operator=(const GltfReader&) = delete;

            /// @brief 形と材質を読む（false なら m_error に理由）。
            [[nodiscard]] bool Read(std::string_view bytes) {
                if (!ParseDocument(bytes) || !CheckAsset() || !LoadBuffers() || !CollectScene() || !DecideSkeletal()) {
                    return false;
                }
                // 骨の表を作るファイルは、骨の表と逆バインド行列とモーフの名前を、形を読む前に決める（BuildSkeleton は、骨が多すぎれば m_isSkeletal を
                // false に戻して、今の道（ワールドを焼く）で読ませる）
                if (m_isSkeletal && (!BuildSkeleton(true) || !BuildMorphSlots())) {
                    return false;
                }
                return ReadMeshes() && PrepareVrm() && Assemble() && ReadVrm();
            }

            /// @brief 最初のアニメを、小数のフレームのクリップのトラックに読む（false なら m_error に理由。9 の段の 9m2）。
            [[nodiscard]] bool ReadMotion(std::string_view bytes) {
                // 形は読まない（骨の表とモーフの名前だけを、形と同じ決まりで作る）。VRMA の拡張（9m8d）は、骨の表の後、アニメの前に読む
                return ParseDocument(bytes) && CheckAsset() && LoadBuffers() && CollectScene() && DecideSkeletal() && BuildSkeleton(false) && BuildMorphSlots() &&
                    PrepareVrma() && ReadAnimation();
            }

            /// @brief VRMA の拡張（根の extensions.VRMC_vrm_animation）を読む（モーションを読むときだけ。拡張が無ければ何もしない。9m8d）。
            ///        直して読んだ物は Warn、読まない視線は Info に 1 行。
            [[nodiscard]] bool PrepareVrma() {
                const JsonValue* extension = FindVrmaExtension(m_root);
                if (extension == nullptr) {
                    return true;
                }
                const JsonValue* nodes = m_root.Find("nodes");
                const std::size_t nodeCount = nodes != nullptr && nodes->IsArray() ? nodes->GetSize() : 0;
                std::vector<std::string> warnings;
                m_vrma = ReadVrmaExtension(*extension, nodeCount, warnings);
                for (std::string& warning : warnings) {
                    m_warnings.push_back(std::format("The VRMA file {} {}.", m_path, warning));
                }
                if (m_vrma->m_hasLookAt) {
                    m_infos.push_back(std::format("The VRMA file {} has a lookAt track; it is not read (no eye gaze).", m_path));
                }
                return true;
            }

            /// @brief VRMA の表情のノードの番号（表情の列の位置。表情のノードでなければ -1。9m8d）。
            [[nodiscard]] std::int32_t FindVrmaExpression(std::uint64_t nodeIndex) const {
                if (!m_vrma.has_value()) {
                    return -1;
                }
                for (std::size_t e = 0; e < m_vrma->m_expressions.size(); ++e) {
                    if (m_vrma->m_expressions[e].m_node == nodeIndex) {
                        return static_cast<std::int32_t>(e);
                    }
                }
                return -1;
            }

            /// @brief VRMA の humanBones で、骨の表に人型の骨の印を付ける（Mixamo の名前の表の代わり。9m8d）。骨でないノードと、同じ人型の骨の 2 回目は
            ///        数えて Warn に 1 行。前に付いた印（名前の表）は消してから付ける（2 つの決まりの印が混ざらないように）。
            void AssignVrmaHumanoidBones() {
                for (ModelBone& bone : m_bones) {
                    bone.m_humanoidBone = HumanoidBone::None;
                }
                std::array<bool, kHumanoidBoneCount> isAssigned{};
                std::size_t skippedCount = 0;
                for (const VrmHumanBone& human : m_vrma->m_humanBones) {
                    const std::optional<HumanoidBone> humanoid = TryParseHumanoidBoneName(human.m_bone);
                    const std::int32_t sceneNode = human.m_node < m_sceneNodeOfNode.size() ? m_sceneNodeOfNode[human.m_node] : -1;
                    const std::int32_t bone = sceneNode >= 0 ? m_sceneNodes[static_cast<std::size_t>(sceneNode)].m_bone : -1;
                    if (!humanoid.has_value() || bone < 0 || isAssigned[static_cast<std::size_t>(*humanoid)]) {
                        ++skippedCount;
                        continue;
                    }
                    m_bones[static_cast<std::size_t>(bone)].m_humanoidBone = *humanoid;
                    isAssigned[static_cast<std::size_t>(*humanoid)] = true;
                }
                if (skippedCount > 0) {
                    m_warnings.push_back(std::format("The VRMA file {} has {} humanoid bones whose node is not a bone of the scene or is used twice; they are ignored.", m_path,
                        skippedCount));
                }
            }

            /// @brief 読んだ物を取り出す（Read が true のときに 1 回だけ呼ぶ）。
            [[nodiscard]] GltfModelData TakeResult() { return std::move(m_result); }

            /// @brief 読んだアニメのトラックと名前を取り出す（ReadMotion が true のときに 1 回だけ呼ぶ）。
            [[nodiscard]] std::vector<MotionSampledBoneTrack> TakeBoneTracks() { return std::move(m_boneTracks); }
            [[nodiscard]] std::vector<MotionSampledMorphTrack> TakeMorphTracks() { return std::move(m_morphTracks); }
            [[nodiscard]] const std::string& GetAnimationName() const { return m_animationName; }
            /// @brief ReadMotion の骨の表の、休みの姿勢の hips の高さ（m。人型の印の無い骨の表は 0。9m6）。
            [[nodiscard]] float GetHumanoidHipsHeight() const { return m_humanoidHipsHeight; }
            [[nodiscard]] const std::string& GetError() const { return m_error; }
            [[nodiscard]] const std::vector<std::string>& GetNonFatalErrors() const { return m_nonFatalErrors; }
            [[nodiscard]] const std::vector<std::string>& GetWarnings() const { return m_warnings; }
            [[nodiscard]] const std::vector<std::string>& GetInfos() const { return m_infos; }

        private:
            /// @brief .glb を分けて（.glb でなければ全体を .gltf として）、JSON を読む（頭の UTF-8 の BOM は TryParseJson が読み飛ばす）。
            [[nodiscard]] bool ParseDocument(std::string_view bytes) {
                std::string_view jsonText = bytes;
                if (bytes.size() >= 4 && ReadU32(bytes, 0) == kGlbMagic) {
                    if (!TrySplitGlb(bytes, jsonText)) {
                        return false;
                    }
                }
                JsonParseError parseError;
                std::optional<JsonValue> root = TryParseJson(jsonText, &parseError);
                if (!root.has_value()) {
                    return Fail(std::format("the JSON is broken ({})", DescribeJsonParseError(parseError)));
                }
                if (!root->IsObject()) {
                    return Fail("the JSON is not an object");
                }
                m_root = std::move(*root);
                return true;
            }

            /// @brief 最初の誤りを覚えて false を返す。
            bool Fail(std::string message) {
                if (m_error.empty()) {
                    m_error = std::move(message);
                }
                return false;
            }

            /// @brief 1 回だけ出す Warn を足す。
            void WarnOnce(bool& hasWarned, std::string message) {
                if (!hasWarned) {
                    hasWarned = true;
                    m_warnings.push_back(std::move(message));
                }
            }

            /// @brief 配列の i 番目のオブジェクトを引く（無ければ nullptr）。
            [[nodiscard]] const JsonValue* FindArrayObject(std::string_view arrayName, std::uint64_t index) const {
                const JsonValue* array = m_root.Find(arrayName);
                if (array == nullptr || !array->IsArray() || index >= array->GetSize()) {
                    return nullptr;
                }
                const JsonValue* element = array->At(static_cast<std::size_t>(index));
                return element != nullptr && element->IsObject() ? element : nullptr;
            }

            /// @brief .glb を JSON のチャンクと BIN のチャンクに分ける。
            [[nodiscard]] bool TrySplitGlb(std::string_view bytes, std::string_view& outJson) {
                if (bytes.size() < kGlbHeaderSize) {
                    return Fail("not a glTF binary (the header is shorter than 12 bytes)");
                }
                const std::uint32_t version = ReadU32(bytes, 4);
                if (version != kGlbVersion) {
                    return Fail(std::format("only glTF 2.0 binaries can be loaded (the version is {})", version));
                }
                const std::uint32_t length = ReadU32(bytes, 8);
                if (length != bytes.size()) {
                    return Fail(std::format("not a glTF binary (the header says {} bytes, but the file has {} bytes)", length, bytes.size()));
                }
                std::size_t offset = kGlbHeaderSize;
                bool hasJson = false;
                while (offset + kGlbChunkHeaderSize <= bytes.size()) {
                    const std::size_t chunkLength = ReadU32(bytes, offset);
                    const std::uint32_t chunkType = ReadU32(bytes, offset + 4);
                    const std::size_t dataOffset = offset + kGlbChunkHeaderSize;
                    if (chunkLength > bytes.size() - dataOffset) {
                        return Fail("not a glTF binary (a chunk is longer than the file)");
                    }
                    const std::string_view data = bytes.substr(dataOffset, chunkLength);
                    if (!hasJson) {
                        if (chunkType != kGlbChunkJson) {
                            return Fail("not a glTF binary (the first chunk is not JSON)");
                        }
                        outJson = data;
                        hasJson = true;
                    }
                    else if (chunkType == kGlbChunkBin && !m_hasGlbBin) {
                        m_glbBin = std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(data.data()), data.size());
                        m_hasGlbBin = true;
                    }
                    // チャンクは 4 バイトにそろえて並ぶ（長さは 4 の倍数のはず。そろっていなくても、長さの分だけ進む）
                    offset = dataOffset + chunkLength;
                }
                if (!hasJson) {
                    return Fail("not a glTF binary (no JSON chunk)");
                }
                return true;
            }

            /// @brief asset.version と extensionsRequired を確かめる（スキンとアニメは、9m2 から読むので Warn を出さない）。
            [[nodiscard]] bool CheckAsset() {
                const JsonValue* asset = m_root.Find("asset");
                const std::string_view version = asset != nullptr ? asset->GetMemberString("version") : std::string_view{};
                if (!version.starts_with("2.")) {
                    return Fail(std::format("only glTF 2.0 can be loaded (asset.version is \"{}\")", version));
                }
                if (const JsonValue* required = m_root.Find("extensionsRequired"); required != nullptr && required->IsArray() && required->GetSize() > 0) {
                    // 読める材質の拡張（KHR_materials_unlit と KHR_materials_emissive_strength。9e1b）は通し、読めない拡張だけを並べて Error にする（空の名前も
                    // 読めない拡張として数え、"" と出す。9e1b のレビューの直し）
                    std::string names;
                    bool hasUnsupported = false;
                    for (std::size_t i = 0; i < required->GetSize(); ++i) {
                        const std::string_view name = required->At(i)->GetString("?");
                        if (std::ranges::find(kSupportedRequiredExtensions, name) == kSupportedRequiredExtensions.end()) {
                            names += (hasUnsupported ? ", " : "") + (name.empty() ? std::string("\"\"") : std::string(name));
                            hasUnsupported = true;
                        }
                    }
                    if (hasUnsupported) {
                        return Fail(std::format("the required extensions are not supported ({})", names));
                    }
                }
                // VRM 0.x のファイル（9m3）は、前が −Z を向くので、Z の符号を変えて左手系にする（形・骨・アニメの全部）。VRM 1.0 のファイル（9m8a）は、
                // glTF と同じく前が +Z なので、glTF と同じく X の符号を変える。0.x と 1.0 の両方の拡張を持つファイルは 1.0 を読む
                m_vrm1 = FindVrm1Extension(m_root);
                m_vrm0 = m_vrm1 == nullptr ? FindVrm0Extension(m_root) : nullptr;
                m_hasBothVrmVersions = m_vrm1 != nullptr && FindVrm0Extension(m_root) != nullptr;
                m_mirrorAxis = m_vrm0 != nullptr ? MirrorAxis::Z : MirrorAxis::X;
                return true;
            }

            /// @brief VRM 0.x の拡張（meta、humanoid、firstPerson の有無）を読み、骨の番号を入れる（9 の段の 9m3 の ①。拡張が無ければ何もしない）。
            ///        meta と、読まない firstPerson と lookAt は Info に 1 行ずつ、直して読んだ物と、無い必須の人型の骨は Warn に出す（読むのは止めない）。
            [[nodiscard]] bool ReadVrm() {
                if (!m_vrmData.has_value()) {
                    return true;
                }
                Vrm0Extension& vrm = *m_vrmData;
                if (!vrm.m_blendShapeGroups.empty() && !m_isSkeletal) {
                    m_warnings.push_back(std::format("The VRM file {} has blend shape groups, but no morph targets or skins; they are not read.", m_path));
                }
                // 人型の骨のノードを、骨の表の番号にする（骨の表のあるファイルだけ）
                if (m_isSkeletal) {
                    std::size_t notBoneCount = 0;
                    for (VrmHumanBone& bone : vrm.m_humanBones) {
                        const std::int32_t sceneNode = bone.m_node < m_sceneNodeOfNode.size() ? m_sceneNodeOfNode[bone.m_node] : -1;
                        bone.m_skeletonBone = sceneNode >= 0 ? m_sceneNodes[static_cast<std::size_t>(sceneNode)].m_bone : -1;
                        notBoneCount += bone.m_skeletonBone < 0 ? 1 : 0;
                    }
                    if (notBoneCount > 0) {
                        m_warnings.push_back(std::format("The VRM file {} has {} humanoid bones whose nodes are not bones of the skeleton; they are not used.", m_path, notBoneCount));
                    }
                    if (vrm.m_isVrm1) {
                        BuildSpringBones1(vrm.m_springBone1);
                    }
                    else {
                        BuildSpringBones(vrm);
                    }
                }
                else if (!vrm.m_springBoneGroups.empty() || !vrm.m_springBone1.m_springs.empty()) {
                    m_warnings.push_back(std::format("The VRM file {} has spring bones, but no skins or morph targets; they are not read.", m_path));
                }
                if (const std::vector<std::string_view> missing = FindMissingRequiredHumanBones(vrm.m_humanBones); !missing.empty()) {
                    std::string names;
                    for (const std::string_view name : missing) {
                        names += (names.empty() ? "" : ", ") + std::string(name);
                    }
                    m_warnings.push_back(std::format("The VRM file {} lacks required humanoid bones ({}); retargeting a motion skips them.", m_path, names));
                }
                m_infos.push_back(std::format("VRM {} {}: {}.", vrm.m_isVrm1 ? "1.0" : "0.x", m_path, ToPrintable(DescribeVrmMeta(vrm.m_meta))));
                if (m_hasBothVrmVersions) {
                    m_infos.push_back(std::format("The VRM file {} has both VRM 0.x and VRM 1.0 extensions; the VRM 1.0 one is read.", m_path));
                }
                if (vrm.m_hasFirstPerson) {
                    m_infos.push_back(std::format("The VRM file {} has firstPerson and lookAt settings; they are not read (no first-person view or eye gaze).", m_path));
                }
                m_result.m_vrm0 = std::move(vrm);
                m_vrmData.reset();
                return true;
            }

            /// @brief 骨の表の骨に、人型の骨の印を付ける（9m6。骨の表を作る直前に呼ぶ）。VRM 0.x のファイルは humanoid のノードの骨に（0.x の名前を
            ///        1.0 の名前に直す。骨でないノードと、読めない名前と、同じ人型の骨の 2 本目は飛ばす）、ほかのファイルは Mixamo の名前の表で付ける。
            void AssignHumanoidBones() {
                if (!m_vrmData.has_value()) {
                    AssignMixamoHumanoidBones(m_bones);
                    return;
                }
                std::array<bool, kHumanoidBoneCount> isAssigned{};
                for (const VrmHumanBone& human : m_vrmData->m_humanBones) {
                    // 1.0 から写した物は 1.0 の名前（親指の名前が 0.x と違う。9m8a）
                    const std::optional<HumanoidBone> humanoid =
                        m_vrmData->m_isVrm1 ? TryParseHumanoidBoneName(human.m_bone) : TryParseVrm0HumanoidBoneName(human.m_bone);
                    const std::int32_t sceneNode = human.m_node < m_sceneNodeOfNode.size() ? m_sceneNodeOfNode[human.m_node] : -1;
                    const std::int32_t bone = sceneNode >= 0 ? m_sceneNodes[static_cast<std::size_t>(sceneNode)].m_bone : -1;
                    if (!humanoid.has_value() || bone < 0 || isAssigned[static_cast<std::size_t>(*humanoid)]) {
                        continue;
                    }
                    m_bones[static_cast<std::size_t>(bone)].m_humanoidBone = *humanoid;
                    isAssigned[static_cast<std::size_t>(*humanoid)] = true;
                }
            }

            /// @brief VRM 0.x の揺れもの（secondaryAnimation）を、揺れものの表にする（9m3 の ③。骨の表を作った後に呼ぶ）。
            ///        boneGroups の根の骨ごとに 1 つの鎖にし、根からの子孫の骨を前順（親が先）で関節にする（VRM 0.x の決まりで、子孫の全部が関節）。
            ///        関節の尾は、最初の子の骨の休みの位置。子の骨の無い末端は、親から自分への向きに 7 cm 先の仮の尾（骨のローカルの空間に直して持つ）。
            ///        重力の向きと当たりの中心は、形と同じく鏡の軸で直し、当たりの中心と半径には骨のワールドの一様な大きさを掛ける。
            void BuildSpringBones(const Vrm0Extension& vrm) {
                const std::shared_ptr<const ModelSkeleton>& skeleton = m_result.m_mesh.m_skeleton;
                if (skeleton == nullptr || vrm.m_springBoneGroups.empty()) {
                    return;
                }
                const std::span<const ModelBone> bones = skeleton->GetBones();
                const auto boneOfNode = [this](std::uint32_t node) -> std::int32_t {
                    const std::int32_t sceneNode = node < m_sceneNodeOfNode.size() ? m_sceneNodeOfNode[node] : -1;
                    return sceneNode >= 0 ? m_sceneNodes[static_cast<std::size_t>(sceneNode)].m_bone : -1;
                };
                std::vector<std::vector<std::int32_t>> children(m_sceneNodes.size());
                for (std::size_t i = 0; i < m_sceneNodes.size(); ++i) {
                    if (m_sceneNodes[i].m_parent >= 0) {
                        children[static_cast<std::size_t>(m_sceneNodes[i].m_parent)].push_back(static_cast<std::int32_t>(i));
                    }
                }
                // 当たり（組ごとに続けて並べ、組の範囲を覚える）
                std::vector<ModelSpringCollider> colliders;
                std::vector<std::pair<std::uint32_t, std::uint32_t>> groupRanges;
                std::size_t skippedColliderGroupCount = 0;
                std::size_t droppedColliderCount = 0;
                for (const VrmColliderGroup& group : vrm.m_colliderGroups) {
                    const auto first = static_cast<std::uint32_t>(colliders.size());
                    const std::int32_t bone = group.m_colliders.empty() ? -1 : boneOfNode(group.m_node);
                    if (bone >= 0 && colliders.size() + group.m_colliders.size() > kMaxSpringColliders) {
                        droppedColliderCount += group.m_colliders.size();
                    }
                    else if (bone >= 0) {
                        const float scale = m_boneScales[static_cast<std::size_t>(bone)];
                        for (const VrmSpringCollider& collider : group.m_colliders) {
                            const Vector3 offset = ConvertGltfVector(m_mirrorAxis, Vector3(collider.m_offset[0], collider.m_offset[1], collider.m_offset[2]));
                            colliders.push_back({ static_cast<std::uint32_t>(bone), offset * scale, collider.m_radius * scale });
                        }
                    }
                    else if (!group.m_colliders.empty()) {
                        ++skippedColliderGroupCount;
                    }
                    groupRanges.emplace_back(first, static_cast<std::uint32_t>(colliders.size()) - first);
                }
                std::vector<ModelSpringJoint> joints;
                std::vector<ModelSpringChain> chains;
                std::vector<std::uint32_t> chainColliders;
                std::size_t skippedRootCount = 0;
                std::size_t overlappedRootCount = 0;
                // 骨ごとに、もう関節にしたか（同じ骨を 2 つの鎖の関節にしない。根の重なりと、ほかの根の子孫を根にした物で、関節の数が掛け算で増えないように。
                // 単位 ② のレビューの C2）
                std::vector<bool> isJoint(bones.size(), false);
                std::vector<bool> isGroupUsed(groupRanges.size(), false);
                for (const VrmSpringBoneGroup& group : vrm.m_springBoneGroups) {
                    Vector3 gravity = ConvertGltfVector(m_mirrorAxis, Vector3(group.m_gravityDirection[0], group.m_gravityDirection[1], group.m_gravityDirection[2]));
                    gravity = gravity.LengthSquared() > 0.0f ? gravity.Normalized() : Vector3(0.0f, -1.0f, 0.0f);
                    const std::int32_t centerBone = group.m_center >= 0 ? boneOfNode(static_cast<std::uint32_t>(group.m_center)) : -1;
                    for (const std::uint32_t root : group.m_bones) {
                        const std::int32_t rootScene = root < m_sceneNodeOfNode.size() ? m_sceneNodeOfNode[root] : -1;
                        if (rootScene < 0 || m_sceneNodes[static_cast<std::size_t>(rootScene)].m_bone < 0) {
                            ++skippedRootCount;
                            continue;
                        }
                        if (isJoint[static_cast<std::size_t>(m_sceneNodes[static_cast<std::size_t>(rootScene)].m_bone)]) {
                            ++overlappedRootCount;
                            continue;
                        }
                        ModelSpringChain chain;
                        chain.m_name = group.m_comment;
                        chain.m_centerBone = centerBone;
                        chain.m_firstJoint = static_cast<std::uint32_t>(joints.size());
                        chain.m_firstCollider = static_cast<std::uint32_t>(chainColliders.size());
                        // 同じ組を 2 回指しても 1 回だけ入れる。合計が上限を超える分は入れない
                        std::fill(isGroupUsed.begin(), isGroupUsed.end(), false);
                        for (const std::uint32_t colliderGroup : group.m_colliderGroups) {
                            if (isGroupUsed[colliderGroup] || chainColliders.size() + groupRanges[colliderGroup].second > kMaxSpringChainColliders) {
                                droppedColliderCount += isGroupUsed[colliderGroup] ? 0 : groupRanges[colliderGroup].second;
                                continue;
                            }
                            isGroupUsed[colliderGroup] = true;
                            const auto [first, count] = groupRanges[colliderGroup];
                            for (std::uint32_t k = 0; k < count; ++k) {
                                chainColliders.push_back(first + k);
                            }
                        }
                        chain.m_colliderCount = static_cast<std::uint32_t>(chainColliders.size()) - chain.m_firstCollider;
                        // 根から前順（親が先）。子は場面の順に並べる
                        std::vector<std::pair<std::int32_t, std::int32_t>> stack{ { rootScene, -1 } };
                        while (!stack.empty()) {
                            const auto [sceneNode, parentJoint] = stack.back();
                            stack.pop_back();
                            const std::int32_t bone = m_sceneNodes[static_cast<std::size_t>(sceneNode)].m_bone;
                            // 骨でないノードと、ほかの鎖の関節の骨（とその子孫）は関節にしない
                            if (bone < 0 || isJoint[static_cast<std::size_t>(bone)]) {
                                continue;
                            }
                            isJoint[static_cast<std::size_t>(bone)] = true;
                            ModelSpringJoint joint;
                            joint.m_bone = static_cast<std::uint32_t>(bone);
                            joint.m_parentJoint = parentJoint;
                            joint.m_stiffness = group.m_stiffness;
                            joint.m_gravityPower = group.m_gravityPower;
                            joint.m_gravityDirection = gravity;
                            joint.m_dragForce = group.m_dragForce;
                            joint.m_hitRadius = group.m_hitRadius;
                            joint.m_chain = static_cast<std::uint32_t>(chains.size());
                            joint.m_tailOffset = MakeSpringTailOffset(bones, sceneNode, children[static_cast<std::size_t>(sceneNode)]);
                            const auto jointIndex = static_cast<std::int32_t>(joints.size());
                            joints.push_back(joint);
                            const std::vector<std::int32_t>& nodeChildren = children[static_cast<std::size_t>(sceneNode)];
                            for (auto child = nodeChildren.rbegin(); child != nodeChildren.rend(); ++child) {
                                stack.emplace_back(*child, jointIndex);
                            }
                        }
                        chain.m_jointCount = static_cast<std::uint32_t>(joints.size()) - chain.m_firstJoint;
                        chains.push_back(std::move(chain));
                    }
                }
                if (overlappedRootCount > 0) {
                    m_warnings.push_back(std::format("The VRM file {} has {} spring bone roots that are already joints of other chains; they are skipped.", m_path, overlappedRootCount));
                }
                if (droppedColliderCount > 0) {
                    m_warnings.push_back(std::format("The VRM file {} has too many spring bone colliders (more than {} spheres or {} references from chains); {} are not used.",
                        m_path, kMaxSpringColliders, kMaxSpringChainColliders, droppedColliderCount));
                }
                if (skippedRootCount > 0 || skippedColliderGroupCount > 0) {
                    m_warnings.push_back(std::format("The VRM file {} has {} spring bone roots and {} collider groups whose nodes are not bones of the skeleton; they are not used.", m_path,
                        skippedRootCount, skippedColliderGroupCount));
                }
                if (!joints.empty()) {
                    m_result.m_mesh.m_springBones = std::make_shared<const ModelSpringBones>(std::move(joints), std::move(colliders), std::move(chains), std::move(chainColliders),
                        static_cast<std::uint32_t>(bones.size()));
                }
            }

            /// @brief VRM 1.0 の揺れもの（VRMC_springBone）を、揺れものの表にする（9m8b。骨の表を作った後に呼ぶ）。spring ごとに 1 本の鎖にし、joints の
            ///        最後を除く物を、根から順に関節にする（最後の joint は尾としてだけ使う。VRM 1.0 の決まり）。関節の尾は、次の joint の骨の休みの位置を、
            ///        関節の骨の休みの空間に直した物（間のノードは関節にしない。SpringBoneSolver が、関節でない骨を関節の祖先について行かせる）。次の joint が
            ///        骨でないか、関節の骨の子孫でなければ、そこで鎖を切る。次の joint がもうほかの鎖の関節なら、それを尾にして切る。当たりは 1 つずつ（球と
            ///        カプセル）。重力の向きと当たりの位置は鏡の軸で直し、当たりの位置と半径には骨のワールドの一様な大きさを掛ける（0.x と同じ）。
            void BuildSpringBones1(const Vrm1SpringBone& springBone) {
                const std::shared_ptr<const ModelSkeleton>& skeleton = m_result.m_mesh.m_skeleton;
                if (skeleton == nullptr || springBone.m_springs.empty()) {
                    return;
                }
                const std::span<const ModelBone> bones = skeleton->GetBones();
                const auto boneOfNode = [this](std::uint32_t node) -> std::int32_t {
                    const std::int32_t sceneNode = node < m_sceneNodeOfNode.size() ? m_sceneNodeOfNode[node] : -1;
                    return sceneNode >= 0 ? m_sceneNodes[static_cast<std::size_t>(sceneNode)].m_bone : -1;
                };
                const auto convert = [this](const std::array<float, 3>& value) { return ConvertGltfVector(m_mirrorAxis, Vector3(value[0], value[1], value[2])); };
                // 当たり（ファイルの番号から表の番号への対応を覚える。骨でないノードの物と、上限を超える物は入れない）
                std::vector<ModelSpringCollider> colliders;
                std::vector<std::int32_t> colliderOfFile(springBone.m_colliders.size(), -1);
                std::size_t skippedColliderCount = 0;
                std::size_t droppedColliderCount = 0;
                for (std::size_t i = 0; i < springBone.m_colliders.size(); ++i) {
                    const Vrm1SpringCollider& source = springBone.m_colliders[i];
                    const std::int32_t bone = source.m_node >= 0 ? boneOfNode(static_cast<std::uint32_t>(source.m_node)) : -1;
                    if (bone < 0) {
                        skippedColliderCount += source.m_node >= 0 ? 1 : 0; // node が -1 の物は、読み手が数えてある
                        continue;
                    }
                    if (colliders.size() >= kMaxSpringColliders) {
                        ++droppedColliderCount;
                        continue;
                    }
                    const float scale = m_boneScales[static_cast<std::size_t>(bone)];
                    ModelSpringCollider collider;
                    collider.m_bone = static_cast<std::uint32_t>(bone);
                    collider.m_offset = convert(source.m_offset) * scale;
                    collider.m_radius = source.m_radius * scale;
                    collider.m_isCapsule = source.m_isCapsule;
                    collider.m_tail = source.m_isCapsule ? convert(source.m_tail) * scale : collider.m_offset;
                    colliderOfFile[i] = static_cast<std::int32_t>(colliders.size());
                    colliders.push_back(collider);
                }
                std::vector<ModelSpringJoint> joints;
                std::vector<ModelSpringChain> chains;
                std::vector<std::uint32_t> chainColliders;
                std::vector<bool> isJoint(bones.size(), false);
                std::vector<bool> isColliderUsed(colliders.size(), false);
                std::size_t cutJointCount = 0;
                std::size_t skippedSpringCount = 0;
                const auto isDescendant = [&bones](std::int32_t bone, std::int32_t ancestor) {
                    for (std::int32_t parent = bones[static_cast<std::size_t>(bone)].m_parentIndex; parent >= 0;
                        parent = bones[static_cast<std::size_t>(parent)].m_parentIndex) {
                        if (parent == ancestor) {
                            return true;
                        }
                    }
                    return false;
                };
                for (const Vrm1Spring& spring : springBone.m_springs) {
                    // 根から順の骨（最後は尾）。骨でないか、前の骨の子孫でなければ切る。もう関節の骨は、尾にして切る
                    std::vector<std::int32_t> chainBones;
                    for (const Vrm1SpringJoint& source : spring.m_joints) {
                        const std::int32_t bone = boneOfNode(source.m_node);
                        const bool isNext = bone >= 0 && (chainBones.empty() || isDescendant(bone, chainBones.back()));
                        if (isNext && !(chainBones.empty() && isJoint[static_cast<std::size_t>(bone)])) {
                            chainBones.push_back(bone);
                        }
                        if (!isNext || isJoint[static_cast<std::size_t>(bone)]) {
                            cutJointCount += spring.m_joints.size() - chainBones.size();
                            break;
                        }
                    }
                    if (chainBones.size() < 2) {
                        ++skippedSpringCount;
                        continue;
                    }
                    ModelSpringChain chain;
                    chain.m_name = spring.m_name;
                    chain.m_centerBone = spring.m_center >= 0 ? boneOfNode(static_cast<std::uint32_t>(spring.m_center)) : -1;
                    chain.m_firstJoint = static_cast<std::uint32_t>(joints.size());
                    chain.m_firstCollider = static_cast<std::uint32_t>(chainColliders.size());
                    // 同じ当たりを 2 回指しても 1 回だけ入れる。合計が上限を超える分は入れない
                    for (const std::uint32_t group : spring.m_colliderGroups) {
                        for (const std::uint32_t fileCollider : springBone.m_colliderGroups[group].m_colliders) {
                            const std::int32_t collider = colliderOfFile[fileCollider];
                            if (collider < 0 || isColliderUsed[static_cast<std::size_t>(collider)]) {
                                continue;
                            }
                            if (chainColliders.size() >= kMaxSpringChainColliders) {
                                ++droppedColliderCount;
                                continue;
                            }
                            isColliderUsed[static_cast<std::size_t>(collider)] = true;
                            chainColliders.push_back(static_cast<std::uint32_t>(collider));
                        }
                    }
                    chain.m_colliderCount = static_cast<std::uint32_t>(chainColliders.size()) - chain.m_firstCollider;
                    for (std::uint32_t k = chain.m_firstCollider; k < chainColliders.size(); ++k) {
                        isColliderUsed[chainColliders[k]] = false;
                    }
                    for (std::size_t k = 0; k + 1 < chainBones.size(); ++k) {
                        const Vrm1SpringJoint& source = spring.m_joints[k];
                        const auto bone = static_cast<std::size_t>(chainBones[k]);
                        const Matrix& tailWorld = m_boneRestWorlds[static_cast<std::size_t>(chainBones[k + 1])];
                        Vector3 tailOffset = m_boneRestWorlds[bone].Inverse().TransformPoint(Vector3(tailWorld.Get(3, 0), tailWorld.Get(3, 1), tailWorld.Get(3, 2)));
                        if (!(tailOffset.LengthSquared() > 1.0e-12f)) {
                            tailOffset = MakeVirtualSpringTailOffset(bones, bone); // 尾が頭と同じ位置なら、0.x の末端と同じ仮の尾
                        }
                        Vector3 gravity = convert(source.m_gravityDirection);
                        gravity = gravity.LengthSquared() > 0.0f ? gravity.Normalized() : Vector3(0.0f, -1.0f, 0.0f);
                        ModelSpringJoint joint;
                        joint.m_bone = static_cast<std::uint32_t>(bone);
                        joint.m_parentJoint = k == 0 ? -1 : static_cast<std::int32_t>(joints.size()) - 1;
                        joint.m_tailOffset = tailOffset;
                        joint.m_stiffness = source.m_stiffness;
                        joint.m_gravityPower = source.m_gravityPower;
                        joint.m_gravityDirection = gravity;
                        joint.m_dragForce = source.m_dragForce;
                        joint.m_hitRadius = source.m_hitRadius;
                        joint.m_chain = static_cast<std::uint32_t>(chains.size());
                        joints.push_back(joint);
                        isJoint[bone] = true;
                    }
                    chain.m_jointCount = static_cast<std::uint32_t>(joints.size()) - chain.m_firstJoint;
                    chains.push_back(std::move(chain));
                }
                if (cutJointCount > 0 || skippedSpringCount > 0) {
                    m_warnings.push_back(std::format("The VRM file {} has {} spring bone joints that are not bones, not descendants of the previous joint, or already joints of "
                                                     "other springs, and {} springs with fewer than two usable joints; the springs are cut there.",
                        m_path, cutJointCount, skippedSpringCount));
                }
                if (droppedColliderCount > 0) {
                    m_warnings.push_back(std::format("The VRM file {} has too many spring bone colliders (more than {} colliders or {} references from springs); {} are not used.",
                        m_path, kMaxSpringColliders, kMaxSpringChainColliders, droppedColliderCount));
                }
                if (skippedColliderCount > 0) {
                    m_warnings.push_back(std::format("The VRM file {} has {} spring bone colliders whose nodes are not bones of the skeleton; they are not used.", m_path,
                        skippedColliderCount));
                }
                if (!joints.empty()) {
                    m_result.m_mesh.m_springBones = std::make_shared<const ModelSpringBones>(std::move(joints), std::move(colliders), std::move(chains), std::move(chainColliders),
                        static_cast<std::uint32_t>(bones.size()));
                }
            }

            /// @brief 揺れものの関節の尾（骨の休みの姿勢のローカルの空間。9m3 の ③）。最初の子の骨の休みの位置。子の骨が無いか、子が同じ位置なら、親から自分への
            ///        向きに 7 cm 先の仮の尾（MakeVirtualSpringTailOffset）。
            [[nodiscard]] Vector3 MakeSpringTailOffset(std::span<const ModelBone> bones, std::int32_t sceneNode, const std::vector<std::int32_t>& nodeChildren) const {
                for (const std::int32_t child : nodeChildren) {
                    const std::int32_t childBone = m_sceneNodes[static_cast<std::size_t>(child)].m_bone;
                    if (childBone >= 0) {
                        const Vector3 offset = bones[static_cast<std::size_t>(childBone)].m_restTranslation;
                        if (offset.LengthSquared() > 1.0e-12f) {
                            return offset;
                        }
                        break;
                    }
                }
                return MakeVirtualSpringTailOffset(bones, static_cast<std::size_t>(m_sceneNodes[static_cast<std::size_t>(sceneNode)].m_bone));
            }

            /// @brief 揺れものの関節の仮の尾（骨の休みの姿勢のローカルの空間）。親から自分への向きに 7 cm 先（0.x の書き手の見え方に合わせた長さ。推測。
            ///        親が無いか同じ位置なら、上へ）。
            [[nodiscard]] Vector3 MakeVirtualSpringTailOffset(std::span<const ModelBone> bones, std::size_t bone) const {
                constexpr float kVirtualTailLength = 0.07f;
                const Matrix& world = m_boneRestWorlds[bone];
                const Vector3 position(world.Get(3, 0), world.Get(3, 1), world.Get(3, 2));
                Vector3 parentPosition = position - Vector3(0.0f, 1.0f, 0.0f);
                if (const std::int32_t parent = bones[bone].m_parentIndex; parent >= 0) {
                    const Matrix& parentWorld = m_boneRestWorlds[static_cast<std::size_t>(parent)];
                    parentPosition = Vector3(parentWorld.Get(3, 0), parentWorld.Get(3, 1), parentWorld.Get(3, 2));
                }
                Vector3 direction = position - parentPosition;
                direction = direction.LengthSquared() > 1.0e-12f ? direction.Normalized() : Vector3(0.0f, 1.0f, 0.0f);
                return world.Inverse().TransformDirection(direction * kVirtualTailLength);
            }

            /// @brief VRM 0.x の拡張を読む（形を組む前。Assemble が表情をモーフにするため。拡張が無ければ何もしない。9m3 の ②）。
            [[nodiscard]] bool PrepareVrm() {
                if (m_vrm0 == nullptr && m_vrm1 == nullptr) {
                    return true;
                }
                const JsonValue* nodes = m_root.Find("nodes");
                const std::size_t nodeCount = nodes != nullptr && nodes->IsArray() ? nodes->GetSize() : 0;
                std::vector<std::string> warnings;
                // VRM 1.0 は、0.x の形に写して読む（9m8a。下流の人型の印、表情のモーフ、meta の表示は 0.x と同じ道）
                m_vrmData = m_vrm1 != nullptr ? ReadVrm1Extension(*m_vrm1, m_root, warnings) : ReadVrm0Extension(*m_vrm0, nodeCount, warnings);
                for (std::string& warning : warnings) {
                    m_warnings.push_back(std::format("The VRM file {} {}.", m_path, warning));
                }
                return true;
            }

            /// @brief VRM 0.x の表情を、モーフの表の後ろに足す（9m3 の ②）。表情ごとに 1 つのグループのモーフ（名前は VRM 1.0 の表情の名前。0.x の name を
            ///        別の名前に持つ。isBinary もそのまま）。bind は、その mesh を持つ形のノードごとの、targets の頂点モーフを子にする（重みは 0〜100 を 0〜1 に）。
            ///        材質の値の _Color は、材質の名前の同じサブメッシュの基本色を targetValue へ近づける加算の材質モーフにして、子にする（targetValue は
            ///        見た目の色として読む。推測: VRM 0.x の書き手は Unity の材質の色（ガンマの空間）を書く）。ほかの欄（_ShadeColor、_OutlineColor、
            ///        _MainTex_ST など）の材質モーフは持たない（数を Warn に出す。VRoid の見本は使わない）。表情の並びは、表情のグループだけ（preset の順。preset でない名前は、ファイルの順で後ろ。9m7）。
            void AppendVrmExpressions(std::vector<ModelMorph>& morphs, std::vector<ModelMaterialMorphOffset>& materialOffsets, std::vector<ModelGroupMorphChild>& children,
                std::vector<std::uint32_t>& expressionOrder) {
                const std::vector<VrmBlendShapeGroup>& groups = m_vrmData->m_blendShapeGroups;
                const std::span<const GltfMaterialData> materials = m_result.m_materials;
                // 材質モーフを先に作り（グループの子はグループでないモーフだけ）、グループの番号は材質モーフの後ろ
                std::vector<std::vector<ModelGroupMorphChild>> groupChildren(groups.size());
                // 引く表を先に作る（bind ごと・値ごとに場面のノードや材質の全部を回すと、数の 2 乗になる。単位 ② のレビューの C6）
                std::unordered_map<std::int64_t, std::vector<std::size_t>> nodesOfMesh;
                for (std::size_t i = 0; i < m_sceneNodes.size(); ++i) {
                    if (m_sceneNodes[i].m_mesh >= 0) {
                        nodesOfMesh[m_sceneNodes[i].m_mesh].push_back(i);
                    }
                }
                const std::vector<std::size_t> noIndices;
                std::unordered_map<std::string_view, std::vector<std::size_t>> materialsOfName;
                for (std::size_t m = 0; m < materials.size(); ++m) {
                    materialsOfName[materials[m].m_name].push_back(m);
                }
                std::size_t unboundBindCount = 0;
                std::size_t unmatchedMaterialCount = 0;
                std::size_t unsupportedValueCount = 0;
                for (std::size_t g = 0; g < groups.size(); ++g) {
                    for (const VrmBlendShapeBind& bind : groups[g].m_binds) {
                        bool isBound = false;
                        const auto found = nodesOfMesh.find(static_cast<std::int64_t>(bind.m_mesh));
                        const std::vector<std::size_t>& nodeIndices = found != nodesOfMesh.end() ? found->second : noIndices;
                        for (const std::size_t nodeIndex : nodeIndices) {
                            const SceneNode& node = m_sceneNodes[nodeIndex];
                            if (bind.m_morphTarget < node.m_morphCount) {
                                groupChildren[g].push_back({ static_cast<std::uint32_t>(node.m_firstMorph + bind.m_morphTarget), bind.m_weight });
                                isBound = true;
                            }
                        }
                        unboundBindCount += isBound ? 0 : 1;
                    }
                    for (const VrmMaterialValue& value : groups[g].m_materialValues) {
                        if (value.m_propertyName != "_Color") {
                            ++unsupportedValueCount;
                            continue;
                        }
                        ModelMorph morph;
                        morph.m_name = std::format("{}/{}/{}", groups[g].m_name, value.m_materialName, value.m_propertyName);
                        morph.m_kind = ModelMorphKind::Material;
                        morph.m_panel = ModelMorphPanel::System;
                        morph.m_firstElement = static_cast<std::uint32_t>(materialOffsets.size());
                        const auto sameName = materialsOfName.find(value.m_materialName);
                        const std::vector<std::size_t>& materialIndices = sameName != materialsOfName.end() ? sameName->second : noIndices;
                        for (const std::size_t m : materialIndices) {
                            ModelMaterialMorphOffset offset;
                            offset.m_material = static_cast<std::int32_t>(m);
                            offset.m_operation = ModelMaterialMorphOperation::Add;
                            const Vector4& base = materials[m].m_baseColor;
                            offset.m_baseColor = Vector4(value.m_targetValue[0] - base.x, value.m_targetValue[1] - base.y, value.m_targetValue[2] - base.z,
                                value.m_targetValue[3] - base.w);
                            materialOffsets.push_back(offset);
                        }
                        morph.m_elementCount = static_cast<std::uint32_t>(materialOffsets.size()) - morph.m_firstElement;
                        if (morph.m_elementCount == 0) {
                            ++unmatchedMaterialCount;
                            continue;
                        }
                        groupChildren[g].push_back({ static_cast<std::uint32_t>(morphs.size()), 1.0f });
                        morphs.push_back(std::move(morph));
                    }
                }
                // グループのモーフ（名前は VRM 1.0 の表情の名前。重なれば 0.x の name、それも重なれば「name#番号」）
                std::unordered_set<std::string> usedNames;
                for (std::size_t g = 0; g < groups.size(); ++g) {
                    const VrmBlendShapeGroup& group = groups[g];
                    const std::string_view vrm1Name = ToVrm1ExpressionName(group.m_presetName);
                    std::string name = !vrm1Name.empty() ? std::string(vrm1Name) : group.m_name;
                    if (name.empty() || usedNames.contains(name)) {
                        name = !group.m_name.empty() && !usedNames.contains(group.m_name) ? group.m_name : std::format("expression#{}", g);
                    }
                    usedNames.insert(name);
                    ModelMorph morph;
                    morph.m_alias = group.m_name != name ? group.m_name : std::string{};
                    morph.m_isBinary = group.m_isBinary;
                    // VRM 1.0 の表情の上書き（9m8a。0.x の表情は上書きを持たない）と、上書きされる側の組（1.0 の名前で決める）
                    const auto toOverride = [](VrmExpressionOverride value) {
                        return value == VrmExpressionOverride::Block ? ModelMorphOverride::Block
                            : value == VrmExpressionOverride::Blend  ? ModelMorphOverride::Blend
                                                                     : ModelMorphOverride::None;
                    };
                    morph.m_overrideBlink = toOverride(group.m_overrideBlink);
                    morph.m_overrideLookAt = toOverride(group.m_overrideLookAt);
                    morph.m_overrideMouth = toOverride(group.m_overrideMouth);
                    morph.m_overrideTarget = GetVrmExpressionOverrideTarget(name);
                    morph.m_kind = ModelMorphKind::Group;
                    morph.m_panel = GetVrmExpressionPanel(name);
                    morph.m_firstElement = static_cast<std::uint32_t>(children.size());
                    morph.m_elementCount = static_cast<std::uint32_t>(groupChildren[g].size());
                    morph.m_name = std::move(name);
                    children.insert(children.end(), groupChildren[g].begin(), groupChildren[g].end());
                    expressionOrder.push_back(static_cast<std::uint32_t>(morphs.size()));
                    morphs.push_back(std::move(morph));
                }
                // インスペクターの表情の欄は、この並びで出る（9m7）
                std::ranges::stable_sort(expressionOrder, {}, [&morphs](std::uint32_t morph) { return GetVrmExpressionPresetRank(morphs[morph].m_name); });
                if (unboundBindCount > 0) {
                    m_warnings.push_back(std::format("The VRM file {} has {} blend shape binds whose mesh or morph target does not exist in the scene; they are ignored.", m_path, unboundBindCount));
                }
                if (unmatchedMaterialCount > 0) {
                    m_warnings.push_back(std::format("The VRM file {} has {} blend shape material values whose material is not used; they are ignored.", m_path, unmatchedMaterialCount));
                }
                if (unsupportedValueCount > 0) {
                    m_warnings.push_back(std::format(
                        "The VRM file {} has {} blend shape material values for MToon properties other than _Color; they are not applied yet.", m_path, unsupportedValueCount
                    ));
                }
            }

            /// @brief VRM 1.0 の表情の名前の操作パネル（まばたきと視線は目、口の形は口、ほかはその他）。
            [[nodiscard]] static ModelMorphPanel GetVrmExpressionPanel(std::string_view name) {
                if (name == "blink" || name == "blinkLeft" || name == "blinkRight" || name.starts_with("look")) {
                    return ModelMorphPanel::Eye;
                }
                if (name == "aa" || name == "ih" || name == "ou" || name == "ee" || name == "oh") {
                    return ModelMorphPanel::Mouth;
                }
                return ModelMorphPanel::Other;
            }

            /// @brief VRM 1.0 の表情の名前の、上書きされる側の組（まばたき、視線、口。ほかは上書きされない。9m8a）。
            [[nodiscard]] static ModelMorphOverrideTarget GetVrmExpressionOverrideTarget(std::string_view name) {
                if (name == "blink" || name == "blinkLeft" || name == "blinkRight") {
                    return ModelMorphOverrideTarget::Blink;
                }
                if (name == "lookUp" || name == "lookDown" || name == "lookLeft" || name == "lookRight") {
                    return ModelMorphOverrideTarget::LookAt;
                }
                if (name == "aa" || name == "ih" || name == "ou" || name == "ee" || name == "oh") {
                    return ModelMorphOverrideTarget::Mouth;
                }
                return ModelMorphOverrideTarget::None;
            }

            /// @brief data: の URI を解く（base64 だけ。uri は kDataUriPrefix で始まる物）。
            [[nodiscard]] bool TryDecodeDataUri(std::string_view uri, std::string_view location, DataUri& outData) {
                const std::size_t comma = uri.find(',');
                const std::string_view header = comma == std::string_view::npos ? std::string_view{} : uri.substr(kDataUriPrefix.size(), comma - kDataUriPrefix.size());
                if (comma == std::string_view::npos || !header.ends_with(kBase64Marker)) {
                    return Fail(std::format("{}: only base64 data URIs can be loaded", location));
                }
                std::optional<std::vector<std::uint8_t>> bytes = TryDecodeBase64(uri.substr(comma + 1));
                if (!bytes.has_value()) {
                    return Fail(std::format("{}: the base64 data URI is broken", location));
                }
                outData.m_mimeType = std::string(header.substr(0, header.size() - kBase64Marker.size()));
                outData.m_bytes = std::move(*bytes);
                return true;
            }

            /// @brief uri の %XX を解いて、このファイルのフォルダからの相対パスにする。Assets の中に留まるかは、呼ぶ側（AssetManager）が Assets からの
            ///        パスにして確かめる。
            /// @param outReason 使えないときの理由（Error の文に入れる）
            /// @return 使えなければ false（誤った %XX、UTF-8 でない、空、ルートの付いた物、制御文字（%00 など）、`:`（http: などの URI の型、ドライブ、
            ///         NTFS の別のストリーム））
        public:
            [[nodiscard]] static bool TryDecodeUriPath(std::string_view uri, std::filesystem::path& outPath, std::string& outReason) {
                const std::optional<std::string> decoded = TryDecodePercent(uri);
                if (!decoded.has_value()) {
                    outReason = "a %XX escape is wrong";
                    return false;
                }
                if (decoded->empty()) {
                    outReason = "the path is empty";
                    return false;
                }
                for (const char character : *decoded) {
                    if (static_cast<unsigned char>(character) < 0x20 || character == 0x7F) {
                        outReason = "the path has a control character";
                        return false;
                    }
                    if (character == ':') {
                        outReason = "the path has a ':' (URI schemes such as http: and drive letters are not supported)";
                        return false;
                    }
                }
                const std::optional<std::filesystem::path> path = TryUtf8ToPath(*decoded);
                if (!path.has_value()) {
                    outReason = "the path is not UTF-8";
                    return false;
                }
                if (path->has_root_path()) {
                    outReason = "only relative paths can be loaded";
                    return false;
                }
                outPath = *path;
                return true;
            }

        private:

            /// @brief buffers を全部読む（.glb の BIN、data: の URI、外の .bin）。
            [[nodiscard]] bool LoadBuffers() {
                const JsonValue* buffers = m_root.Find("buffers");
                if (buffers == nullptr) {
                    return true;
                }
                if (!buffers->IsArray()) {
                    return Fail("buffers is not an array");
                }
                m_buffers.resize(buffers->GetSize());
                m_ownedBuffers.reserve(buffers->GetSize());
                for (std::size_t i = 0; i < buffers->GetSize(); ++i) {
                    const std::string location = std::format("buffers[{}]", i);
                    const JsonValue* buffer = buffers->At(i);
                    std::uint64_t byteLength = 0;
                    if (buffer == nullptr || !buffer->IsObject() || !TryGetUnsigned(buffer->Find("byteLength"), byteLength)) {
                        return Fail(std::format("{}: byteLength is missing or wrong", location));
                    }
                    const JsonValue* uriValue = buffer->Find("uri");
                    std::span<const std::uint8_t> data;
                    if (uriValue == nullptr) {
                        if (i != 0) {
                            return Fail(std::format("{}: has no uri (only the first buffer of a .glb may use the BIN chunk)", location));
                        }
                        if (!m_hasGlbBin) {
                            return Fail(std::format("{}: has no uri, and the file has no BIN chunk (only a .glb may leave out the uri of the first buffer)", location));
                        }
                        data = m_glbBin;
                    }
                    else {
                        const std::string_view uri = uriValue->GetString();
                        if (uri.starts_with(kDataUriPrefix)) {
                            DataUri dataUri;
                            if (!TryDecodeDataUri(uri, location, dataUri)) {
                                return false;
                            }
                            data = m_ownedBuffers.emplace_back(std::move(dataUri.m_bytes));
                        }
                        else {
                            std::filesystem::path uriPath;
                            std::string reason;
                            if (!TryDecodeUriPath(uri, uriPath, reason)) {
                                return Fail(std::format("{}: the uri \"{}\" cannot be used ({})", location, ToPrintable(uri), reason));
                            }
                            std::string file;
                            std::string readError = "no reader";
                            if (!m_readExternalFile || !m_readExternalFile(uriPath, file, readError)) {
                                return Fail(std::format("{}: cannot read \"{}\" ({})", location, ToPrintable(uri), readError));
                            }
                            std::vector<std::uint8_t>& owned = m_ownedBuffers.emplace_back(file.size());
                            if (!file.empty()) {
                                std::memcpy(owned.data(), file.data(), file.size());
                            }
                            data = owned;
                        }
                    }
                    if (data.size() < byteLength) {
                        return Fail(std::format("{}: the data has {} bytes, but byteLength is {}", location, data.size(), byteLength));
                    }
                    m_buffers[i] = data.first(static_cast<std::size_t>(byteLength));
                }
                return true;
            }

            /// @brief bufferView の範囲と、byteStride（無ければ 0）を引く。
            [[nodiscard]] bool TryGetBufferView(std::uint64_t index, std::string_view location, std::span<const std::uint8_t>& outBytes, std::size_t& outStride) {
                const JsonValue* view = FindArrayObject("bufferViews", index);
                std::uint64_t bufferIndex = 0;
                std::uint64_t byteLength = 0;
                std::uint64_t byteOffset = 0;
                if (view == nullptr || !TryGetUnsigned(view->Find("buffer"), bufferIndex) || !TryGetUnsigned(view->Find("byteLength"), byteLength) ||
                    (view->Find("byteOffset") != nullptr && !TryGetUnsigned(view->Find("byteOffset"), byteOffset))) {
                    return Fail(std::format("{}: bufferViews[{}] is missing or wrong", location, index));
                }
                if (bufferIndex >= m_buffers.size()) {
                    return Fail(std::format("{}: bufferViews[{}] points to a buffer that does not exist", location, index));
                }
                const std::span<const std::uint8_t> buffer = m_buffers[static_cast<std::size_t>(bufferIndex)];
                if (byteOffset > buffer.size() || byteLength > buffer.size() - byteOffset) {
                    return Fail(std::format("{}: bufferViews[{}] is outside its buffer", location, index));
                }
                std::uint64_t byteStride = 0;
                if (view->Find("byteStride") != nullptr && (!TryGetUnsigned(view->Find("byteStride"), byteStride) || byteStride < kMinByteStride || byteStride > kMaxByteStride)) {
                    return Fail(std::format("{}: bufferViews[{}].byteStride is wrong", location, index));
                }
                outBytes = buffer.subspan(static_cast<std::size_t>(byteOffset), static_cast<std::size_t>(byteLength));
                outStride = static_cast<std::size_t>(byteStride);
                return true;
            }

            /// @brief accessor の頭を読み、要素を確保する前に、数と範囲を確かめる（壊れた count で大きく確保しないため。PmxParser の ReadCount と同じ考え）。
            /// @param shouldUseByteStride bufferView の byteStride を使うか（インデックスの bufferView には書かない決まりで、詰めて並べた物として読む）
            /// @param outView             確かめた頭（bufferView が無ければ m_hasBufferView が false）
            /// @return 確かめられなければ false（m_error に理由）
            [[nodiscard]] bool TryResolveAccessor(std::uint64_t index, std::string_view location, bool shouldUseByteStride, AccessorView& outView) {
                const JsonValue* accessor = FindArrayObject("accessors", index);
                if (accessor == nullptr) {
                    return Fail(std::format("{}: accessors[{}] does not exist", location, index));
                }
                if (accessor->Find("sparse") != nullptr) {
                    return Fail(std::format("{}: accessors[{}] is sparse, which is not supported", location, index));
                }
                std::uint64_t componentType = 0;
                std::uint64_t count = 0;
                std::uint64_t byteOffset = 0;
                if (!TryGetUnsigned(accessor->Find("componentType"), componentType) || !TryGetUnsigned(accessor->Find("count"), count) || count == 0 ||
                    (accessor->Find("byteOffset") != nullptr && !TryGetUnsigned(accessor->Find("byteOffset"), byteOffset))) {
                    return Fail(std::format("{}: accessors[{}] has a missing or wrong componentType, count or byteOffset", location, index));
                }
                if (count > kMaxElementCount) {
                    return Fail(std::format("{}: accessors[{}] has too many elements", location, index));
                }
                outView.m_type = accessor->GetMemberString("type");
                outView.m_componentType = componentType;
                outView.m_count = static_cast<std::size_t>(count);
                outView.m_componentCount = GetComponentCount(outView.m_type);
                outView.m_componentSize = GetComponentSize(componentType);
                outView.m_isNormalized = accessor->GetMemberBool("normalized");
                const JsonValue* bufferViewValue = accessor->Find("bufferView");
                if (bufferViewValue == nullptr) {
                    outView.m_hasBufferView = false;
                    return true;
                }
                std::uint64_t bufferViewIndex = 0;
                std::span<const std::uint8_t> viewBytes;
                std::size_t stride = 0;
                if (!TryGetUnsigned(bufferViewValue, bufferViewIndex) || !TryGetBufferView(bufferViewIndex, location, viewBytes, stride)) {
                    return Fail(std::format("{}: accessors[{}].bufferView is wrong", location, index));
                }
                const std::size_t elementSize = outView.m_componentCount * outView.m_componentSize;
                if (!shouldUseByteStride || stride == 0) {
                    stride = elementSize;
                }
                if (stride < elementSize) {
                    return Fail(std::format("{}: accessors[{}] has a byteStride smaller than its element", location, index));
                }
                // 最後の要素の終わりまでが、bufferView の中にあるか（64 ビットで比べる。通れば、要素の数は bufferView のバイトの数で抑えられる）
                const std::uint64_t lastEnd = byteOffset + static_cast<std::uint64_t>(stride) * (count - 1) + elementSize;
                if (lastEnd > viewBytes.size()) {
                    return Fail(std::format("{}: accessors[{}] reads outside its bufferView", location, index));
                }
                outView.m_stride = stride;
                outView.m_hasBufferView = true;
                outView.m_bytes = viewBytes.subspan(static_cast<std::size_t>(byteOffset), static_cast<std::size_t>(lastEnd - byteOffset));
                return true;
            }

            /// @brief 頂点の属性の accessor を、成分ごとの float の列に読む（整数の成分は、normalized なら 0〜1 に、そうでなければ値のまま）。
            /// @param rule          type と componentType の決まり
            /// @param expectedCount 要る要素の数（NORMAL と TEXCOORD_0 は POSITION の数。POSITION は数を決める側なので std::nullopt）
            /// @param outValues     成分ごとの値（要素の数 × 成分の数）
            /// @param outCount      要素の数
            /// @note  bufferView の無い NORMAL と TEXCOORD_0 は 0 で埋める（仕様どおり。数は POSITION と同じなので、大きく確保しない）。
            ///        bufferView の無い POSITION は Error（sparse を読まないので形が全部 0 になり、数を抑えるバイトも無い。8f のレビューの直し）。
            [[nodiscard]] bool TryReadAttribute(std::uint64_t index, std::string_view location, const AttributeRule& rule, std::optional<std::size_t> expectedCount,
                std::vector<float>& outValues, std::size_t& outCount) {
                AccessorView view;
                if (!TryResolveAccessor(index, location, true, view)) {
                    return false;
                }
                if (view.m_type != rule.m_type || std::ranges::find(rule.m_componentTypes, view.m_componentType) == rule.m_componentTypes.end()) {
                    return Fail(std::format("{}: accessors[{}] is {} of componentType {}, which is not supported here", location, index,
                        view.m_type.empty() ? std::string_view("(no type)") : view.m_type, view.m_componentType));
                }
                const bool isInteger = view.m_componentType != kComponentFloat;
                if (isInteger && rule.m_shouldRequireNormalized && !view.m_isNormalized) {
                    return Fail(std::format("{}: accessors[{}] must be normalized", location, index));
                }
                if (expectedCount.has_value() && view.m_count != *expectedCount) {
                    return Fail(std::format("{}: accessors[{}] has {} elements, but POSITION has {}", location, index, view.m_count, *expectedCount));
                }
                if (!view.m_hasBufferView && !expectedCount.has_value()) {
                    return Fail(std::format("{}: accessors[{}] has no bufferView (sparse accessors are not supported)", location, index));
                }
                outCount = view.m_count;
                outValues.assign(view.m_count * view.m_componentCount, 0.0f);
                if (!view.m_hasBufferView) {
                    return true; // bufferView の無い NORMAL と TEXCOORD_0 は 0 で埋める（仕様どおり）
                }
                for (std::size_t element = 0; element < view.m_count; ++element) {
                    const std::uint8_t* source = view.m_bytes.data() + element * view.m_stride;
                    for (std::size_t component = 0; component < view.m_componentCount; ++component) {
                        const std::uint8_t* at = source + component * view.m_componentSize;
                        float value = 0.0f;
                        switch (view.m_componentType) {
                        case kComponentFloat: {
                            std::memcpy(&value, at, sizeof(value));
                            break;
                        }
                        case kComponentUnsignedByte: {
                            const std::uint8_t raw = *at;
                            value = view.m_isNormalized ? static_cast<float>(raw) / 255.0f : static_cast<float>(raw);
                            break;
                        }
                        case kComponentUnsignedShort: {
                            std::uint16_t raw = 0;
                            std::memcpy(&raw, at, sizeof(raw));
                            value = view.m_isNormalized ? static_cast<float>(raw) / 65535.0f : static_cast<float>(raw);
                            break;
                        }
                        case kComponentUnsignedInt: {
                            std::uint32_t raw = 0;
                            std::memcpy(&raw, at, sizeof(raw));
                            value = static_cast<float>(raw);
                            break;
                        }
                        // 符号付きの整数は、アニメの rotation と weights の正規化した値だけ（9m2。仕様の式 max(c / 127, −1) と max(c / 32767, −1)）
                        case kComponentByte: {
                            std::int8_t raw = 0;
                            std::memcpy(&raw, at, sizeof(raw));
                            value = view.m_isNormalized ? std::max(static_cast<float>(raw) / 127.0f, -1.0f) : static_cast<float>(raw);
                            break;
                        }
                        case kComponentShort: {
                            std::int16_t raw = 0;
                            std::memcpy(&raw, at, sizeof(raw));
                            value = view.m_isNormalized ? std::max(static_cast<float>(raw) / 32767.0f, -1.0f) : static_cast<float>(raw);
                            break;
                        }
                        default:
                            break;
                        }
                        if (!std::isfinite(value)) {
                            return Fail(std::format("{}: accessors[{}] has a value that is not finite", location, index));
                        }
                        outValues[element * view.m_componentCount + component] = value;
                    }
                }
                return true;
            }

            /// @brief インデックスの accessor を読む（u8 / u16 / u32。normalized は不可）。float を通さず、値のまま読む。
            /// @note  bufferView の無いインデックスは Error（全部 0 で描く物が無く、数を抑えるバイトも無い。8f のレビューの直し）。
            [[nodiscard]] bool TryReadIndices(std::uint64_t index, std::string_view location, std::vector<std::uint32_t>& outIndices) {
                AccessorView view;
                if (!TryResolveAccessor(index, location, false, view)) {
                    return false;
                }
                if (view.m_type != "SCALAR" ||
                    (view.m_componentType != kComponentUnsignedByte && view.m_componentType != kComponentUnsignedShort && view.m_componentType != kComponentUnsignedInt) ||
                    view.m_isNormalized) {
                    return Fail(std::format("{}: the indices must be SCALAR of unsigned byte, short or int", location));
                }
                if (!view.m_hasBufferView) {
                    return Fail(std::format("{}: accessors[{}] has no bufferView (sparse accessors are not supported)", location, index));
                }
                outIndices.resize(view.m_count);
                for (std::size_t i = 0; i < view.m_count; ++i) {
                    const std::uint8_t* at = view.m_bytes.data() + i * view.m_componentSize;
                    if (view.m_componentSize == 1) {
                        outIndices[i] = *at;
                    }
                    else if (view.m_componentSize == 2) {
                        std::uint16_t raw = 0;
                        std::memcpy(&raw, at, sizeof(raw));
                        outIndices[i] = raw;
                    }
                    else {
                        std::memcpy(&outIndices[i], at, sizeof(std::uint32_t));
                    }
                }
                return true;
            }

            /// @brief ノードの自分の行列（matrix か translation / rotation / scale）と、TRS の値（右手系のまま。matrix のノードは m_isMatrix。9m2 のアニメが、
            ///        曲線の無い成分の値に使う）。
            [[nodiscard]] bool TryGetNodeMatrix(const JsonValue& node, std::uint64_t nodeIndex, Matrix& outMatrix, NodeTrs& outTrs) {
                if (const JsonValue* matrixValue = node.Find("matrix")) {
                    // glTF の matrix は列優先の 16 個（列ベクトルに左から掛ける）。そのまま行優先として並べると、行ベクトルに右から掛ける形（このフレームワークの Matrix）になる
                    std::array<float, 16> elements{};
                    if (!TryGetNumbers(matrixValue, elements)) {
                        return Fail(std::format("nodes[{}].matrix must be 16 numbers", nodeIndex));
                    }
                    outMatrix = Matrix(elements);
                    outTrs.m_isMatrix = true;
                    outTrs.m_translation = Vector3(elements[12], elements[13], elements[14]);
                    outTrs.m_rotation = MakeQuaternionFromRigid(MakeRigidGltfMatrix(outMatrix));
                    return true;
                }
                std::array<float, 3> translation{ 0.0f, 0.0f, 0.0f };
                std::array<float, 4> rotation{ 0.0f, 0.0f, 0.0f, 1.0f };
                std::array<float, 3> scale{ 1.0f, 1.0f, 1.0f };
                if ((node.Find("translation") != nullptr && !TryGetNumbers(node.Find("translation"), translation)) ||
                    (node.Find("rotation") != nullptr && !TryGetNumbers(node.Find("rotation"), rotation)) ||
                    (node.Find("scale") != nullptr && !TryGetNumbers(node.Find("scale"), scale))) {
                    return Fail(std::format("nodes[{}] has a wrong translation, rotation or scale", nodeIndex));
                }
                // 長さ 1 に直す（大きい値の 2 乗の和は float では無限大になるので、double で測る。float に収まる値の 2 乗の和は double に収まる。8f の ②）
                const double length = std::sqrt(static_cast<double>(rotation[0]) * rotation[0] + static_cast<double>(rotation[1]) * rotation[1] +
                    static_cast<double>(rotation[2]) * rotation[2] + static_cast<double>(rotation[3]) * rotation[3]);
                const Quaternion quaternion = length > 0.0 ? Quaternion(static_cast<float>(rotation[0] / length), static_cast<float>(rotation[1] / length),
                                                                 static_cast<float>(rotation[2] / length), static_cast<float>(rotation[3] / length))
                                                           : Quaternion::Identity();
                // 合成は 大きさ → 回転 → 移動（glTF の T * R * S を、行ベクトルの S * R * T で）
                outMatrix = Matrix::FromTranslationRotationScale(Vector3(translation[0], translation[1], translation[2]), quaternion, Vector3(scale[0], scale[1], scale[2]));
                outTrs.m_isMatrix = false;
                outTrs.m_translation = Vector3(translation[0], translation[1], translation[2]);
                outTrs.m_rotation = quaternion;
                outTrs.m_scale = Vector3(scale[0], scale[1], scale[2]);
                return true;
            }

            /// @brief scene の nodes の木を辿り、場面のノードの表（前順。親が先）と、ノードの重ならない名前を作る（形は、後の ReadMeshes が読む）。
            [[nodiscard]] bool CollectScene() {
                const JsonValue* scenes = m_root.Find("scenes");
                std::uint64_t sceneIndex = 0;
                if (const JsonValue* sceneValue = m_root.Find("scene"); sceneValue != nullptr && !TryGetUnsigned(sceneValue, sceneIndex)) {
                    return Fail("scene is wrong");
                }
                if (scenes == nullptr || !scenes->IsArray() || sceneIndex >= scenes->GetSize()) {
                    return Fail("the file has no scene to load");
                }
                const JsonValue* scene = scenes->At(static_cast<std::size_t>(sceneIndex));
                const JsonValue* nodes = scene != nullptr && scene->IsObject() ? scene->Find("nodes") : nullptr;
                if (nodes == nullptr) {
                    return true; // 空の場面（Assemble が「三角形が無い」で断る）
                }
                if (!nodes->IsArray()) {
                    return Fail(std::format("scenes[{}].nodes is not an array", sceneIndex));
                }
                const JsonValue* allNodes = m_root.Find("nodes");
                const std::size_t nodeCount = allNodes != nullptr && allNodes->IsArray() ? allNodes->GetSize() : 0;
                m_isNodeOnPath.assign(nodeCount, false);
                m_isNodeVisited.assign(nodeCount, false);
                m_sceneNodeOfNode.assign(nodeCount, -1);
                for (std::size_t i = 0; i < nodes->GetSize(); ++i) {
                    std::uint64_t nodeIndex = 0;
                    if (!TryGetUnsigned(nodes->At(i), nodeIndex) || !CollectNode(nodeIndex, -1, Matrix::Identity(), 0)) {
                        return Fail(std::format("scenes[{}].nodes[{}] is wrong", sceneIndex, i));
                    }
                }
                // ノードの重ならない名前（9m2。骨とモーフの名前に使う）: name が空か、前順で先に同じ名前があれば「<name>#<ノードの番号>」
                std::unordered_set<std::string> seen;
                seen.reserve(m_sceneNodes.size());
                for (SceneNode& sceneNode : m_sceneNodes) {
                    const JsonValue* node = FindArrayObject("nodes", sceneNode.m_index);
                    std::string name(node != nullptr ? node->GetMemberString("name") : std::string_view());
                    if (name.empty() || seen.contains(name)) {
                        const std::string suffix = std::format("#{}", sceneNode.m_index);
                        name += suffix;
                        while (seen.contains(name)) {
                            name += suffix;
                        }
                    }
                    seen.insert(name);
                    sceneNode.m_name = std::move(name);
                }
                return true;
            }

            /// @brief 1 つのノードと子を辿り、場面のノードの表に足す（ワールドは、前と同じく 自分の行列 × 親のワールド を float で掛ける。静かな形の頂点は、
            ///        前の VisitNode と同じ値になる）。
            [[nodiscard]] bool CollectNode(std::uint64_t nodeIndex, std::int32_t parent, const Matrix& parentWorld, std::size_t depth) {
                const JsonValue* node = FindArrayObject("nodes", nodeIndex);
                if (node == nullptr) {
                    return Fail(std::format("nodes[{}] does not exist", nodeIndex));
                }
                if (depth > kMaxNodeDepth) {
                    return Fail(std::format("nodes[{}] is nested too deeply", nodeIndex));
                }
                if (m_isNodeOnPath[static_cast<std::size_t>(nodeIndex)]) {
                    return Fail(std::format("nodes[{}] is its own ancestor (the node tree has a loop)", nodeIndex));
                }
                // 仕様はノードの木を、親が 0 か 1 つの、交わらない木と決めている。2 回目に来たら断る（mesh を 2 回焼き込まず、
                // 同じ子を 2 回指す鎖で辿る回数が倍々に増えないように。8f のレビューの直し）
                if (m_isNodeVisited[static_cast<std::size_t>(nodeIndex)]) {
                    return Fail(std::format("nodes[{}] is reached more than once (each node must have at most one parent and be listed once)", nodeIndex));
                }
                m_isNodeVisited[static_cast<std::size_t>(nodeIndex)] = true;
                SceneNode sceneNode;
                sceneNode.m_index = nodeIndex;
                sceneNode.m_parent = parent;
                if (!TryGetNodeMatrix(*node, nodeIndex, sceneNode.m_local, sceneNode.m_trs)) {
                    return false;
                }
                sceneNode.m_world = sceneNode.m_local * parentWorld; // 行ベクトルなので、自分の行列の後に親の行列
                // mesh の番号は、ここで確かめる（前は辿りながら読んだので、同じ Error の文にする）
                if (const JsonValue* meshValue = node->Find("mesh")) {
                    std::uint64_t meshIndex = 0;
                    if (!TryGetUnsigned(meshValue, meshIndex)) {
                        return Fail(std::format("nodes[{}].mesh is wrong", nodeIndex));
                    }
                    if (FindArrayObject("meshes", meshIndex) == nullptr) {
                        (void)Fail(std::format("meshes[{}] does not exist", meshIndex));
                        return Fail(std::format("nodes[{}].mesh is wrong", nodeIndex));
                    }
                    sceneNode.m_mesh = static_cast<std::int64_t>(meshIndex);
                }
                const std::int32_t position = static_cast<std::int32_t>(m_sceneNodes.size());
                m_sceneNodeOfNode[static_cast<std::size_t>(nodeIndex)] = position;
                const Matrix world = sceneNode.m_world;
                m_sceneNodes.push_back(std::move(sceneNode));
                if (const JsonValue* children = node->Find("children")) {
                    if (!children->IsArray()) {
                        return Fail(std::format("nodes[{}].children is not an array", nodeIndex));
                    }
                    m_isNodeOnPath[static_cast<std::size_t>(nodeIndex)] = true;
                    for (std::size_t i = 0; i < children->GetSize(); ++i) {
                        std::uint64_t childIndex = 0;
                        if (!TryGetUnsigned(children->At(i), childIndex) || !CollectNode(childIndex, position, world, depth + 1)) {
                            return Fail(std::format("nodes[{}].children[{}] is wrong", nodeIndex, i));
                        }
                    }
                    m_isNodeOnPath[static_cast<std::size_t>(nodeIndex)] = false;
                }
                return true;
            }

            /// @brief 骨の表を作るファイルか（場面に、skin で動かす形のノードか、targets のある形か、アニメの曲線の的のノードがある。9m2）を決め、skin で動かす
            ///        形のノードに skin の番号を入れる。アニメの曲線は、場面の中のノードを指し、path が translation・rotation・scale・weights の物だけを見る
            ///        （読めない曲線は、形の読みでは黙って飛ばす。TryParseGltfMotion が確かめる）。
            [[nodiscard]] bool DecideSkeletal() {
                const JsonValue* allNodes = m_root.Find("nodes");
                const std::size_t nodeCount = allNodes != nullptr && allNodes->IsArray() ? allNodes->GetSize() : 0;
                m_isTrsAnimated.assign(m_sceneNodes.size(), false);
                bool isSkeletal = false;
                if (const JsonValue* animations = m_root.Find("animations"); animations != nullptr && animations->IsArray()) {
                    for (std::size_t a = 0; a < animations->GetSize(); ++a) {
                        const JsonValue* animation = animations->At(a);
                        const JsonValue* channels = animation != nullptr && animation->IsObject() ? animation->Find("channels") : nullptr;
                        if (channels == nullptr || !channels->IsArray()) {
                            continue;
                        }
                        for (std::size_t c = 0; c < channels->GetSize(); ++c) {
                            const JsonValue* channel = channels->At(c);
                            const JsonValue* target = channel != nullptr && channel->IsObject() ? channel->Find("target") : nullptr;
                            std::uint64_t nodeIndex = 0;
                            if (target == nullptr || !target->IsObject() || !TryGetUnsigned(target->Find("node"), nodeIndex) || nodeIndex >= nodeCount) {
                                continue;
                            }
                            const std::int32_t sceneNode = m_sceneNodeOfNode[static_cast<std::size_t>(nodeIndex)];
                            const std::string_view path = target->GetMemberString("path");
                            if (sceneNode < 0) {
                                continue;
                            }
                            if (path == "translation" || path == "rotation" || path == "scale") {
                                m_isTrsAnimated[static_cast<std::size_t>(sceneNode)] = true;
                                isSkeletal = true;
                            }
                            else if (path == "weights") {
                                isSkeletal = true;
                            }
                        }
                    }
                }
                for (SceneNode& sceneNode : m_sceneNodes) {
                    if (sceneNode.m_mesh < 0) {
                        continue;
                    }
                    const JsonValue* mesh = FindArrayObject("meshes", static_cast<std::uint64_t>(sceneNode.m_mesh));
                    const JsonValue* primitives = mesh != nullptr ? mesh->Find("primitives") : nullptr;
                    if (primitives == nullptr || !primitives->IsArray()) {
                        continue; // ReadMesh が Error を出す
                    }
                    bool hasTargets = false;
                    bool hasSkinAttributes = false;
                    for (std::size_t i = 0; i < primitives->GetSize(); ++i) {
                        const JsonValue* primitive = primitives->At(i);
                        if (primitive == nullptr || !primitive->IsObject()) {
                            continue;
                        }
                        if (const JsonValue* targets = primitive->Find("targets"); targets != nullptr && targets->IsArray() && targets->GetSize() > 0) {
                            hasTargets = true;
                        }
                        const JsonValue* attributes = primitive->Find("attributes");
                        if (attributes != nullptr && attributes->IsObject() && attributes->Find("JOINTS_0") != nullptr && attributes->Find("WEIGHTS_0") != nullptr) {
                            hasSkinAttributes = true;
                        }
                    }
                    const JsonValue* node = FindArrayObject("nodes", sceneNode.m_index);
                    if (const JsonValue* skinValue = node != nullptr ? node->Find("skin") : nullptr) {
                        if (!hasSkinAttributes) {
                            WarnOnce(m_hasWarnedSkinWithoutWeights,
                                std::format("The glTF file {} (nodes[{}]) has a skin, but its mesh has no JOINTS_0 and WEIGHTS_0. The mesh is not skinned.", m_path, sceneNode.m_index));
                        }
                        else {
                            std::uint64_t skinIndex = 0;
                            if (!TryGetUnsigned(skinValue, skinIndex) || FindArrayObject("skins", skinIndex) == nullptr) {
                                return Fail(std::format("nodes[{}].skin is wrong", sceneNode.m_index));
                            }
                            sceneNode.m_skin = static_cast<std::int64_t>(skinIndex);
                            isSkeletal = true;
                        }
                    }
                    if (hasTargets) {
                        isSkeletal = true;
                    }
                }
                m_isSkeletal = isSkeletal;
                return true;
            }

            /// @brief 骨の表を作る（9m2）: skin で動かす形のノードが使う skin の joints、skin の無い形のノード、translation・rotation・scale の曲線の的のノードと、
            ///        その先祖を、場面の前順で骨にする。休みの姿勢はノードの既定の値（X の符号を変えて左手系にし、ワールドの一様な大きさは位置に焼く）。
            /// @param shouldReadInverseBindMatrices 逆バインド行列を読むか（形を読むときだけ。アニメだけを読むときは、休みの姿勢だけが要る）
            /// @note  形を読むとき、骨が kMaxSkinBones を超えれば、Error を出して m_isSkeletal を false に戻す（今の道で、ワールドを焼いて読む）。
            [[nodiscard]] bool BuildSkeleton(bool shouldReadInverseBindMatrices) {
                const JsonValue* allNodes = m_root.Find("nodes");
                const std::size_t nodeCount = allNodes != nullptr && allNodes->IsArray() ? allNodes->GetSize() : 0;
                std::vector<bool> isNeeded(m_sceneNodes.size(), false);
                // skin の joints（skin で動かす形のノードが使う物だけ。場面の中のノードでなければ Error）
                for (const SceneNode& sceneNode : m_sceneNodes) {
                    if (sceneNode.m_skin < 0 || m_skinJoints.contains(sceneNode.m_skin)) {
                        continue;
                    }
                    const JsonValue* skin = FindArrayObject("skins", static_cast<std::uint64_t>(sceneNode.m_skin));
                    const JsonValue* joints = skin != nullptr ? skin->Find("joints") : nullptr;
                    if (joints == nullptr || !joints->IsArray() || joints->GetSize() == 0) {
                        return Fail(std::format("skins[{}].joints is missing or empty", sceneNode.m_skin));
                    }
                    std::vector<std::int32_t> jointNodes;
                    jointNodes.reserve(joints->GetSize());
                    for (std::size_t j = 0; j < joints->GetSize(); ++j) {
                        std::uint64_t jointIndex = 0;
                        if (!TryGetUnsigned(joints->At(j), jointIndex) || jointIndex >= nodeCount || m_sceneNodeOfNode[static_cast<std::size_t>(jointIndex)] < 0) {
                            return Fail(std::format("skins[{}].joints[{}] is wrong (it must be a node in the scene)", sceneNode.m_skin, j));
                        }
                        const std::int32_t jointSceneNode = m_sceneNodeOfNode[static_cast<std::size_t>(jointIndex)];
                        jointNodes.push_back(jointSceneNode);
                        isNeeded[static_cast<std::size_t>(jointSceneNode)] = true;
                    }
                    m_skinJoints.emplace(sceneNode.m_skin, std::move(jointNodes));
                    m_usedSkins.push_back(sceneNode.m_skin);
                }
                for (std::size_t i = 0; i < m_sceneNodes.size(); ++i) {
                    const SceneNode& sceneNode = m_sceneNodes[i];
                    if ((sceneNode.m_mesh >= 0 && sceneNode.m_skin < 0) || m_isTrsAnimated[i]) {
                        isNeeded[i] = true;
                    }
                }
                // 先祖（前順なので、後ろから見れば、親の印を子より後で付けても、全部の先祖に届くまで親をたどる）
                for (std::size_t i = 0; i < m_sceneNodes.size(); ++i) {
                    if (!isNeeded[i]) {
                        continue;
                    }
                    for (std::int32_t parent = m_sceneNodes[i].m_parent; parent >= 0 && !isNeeded[static_cast<std::size_t>(parent)];
                        parent = m_sceneNodes[static_cast<std::size_t>(parent)].m_parent) {
                        isNeeded[static_cast<std::size_t>(parent)] = true;
                    }
                }
                // 骨（前順）。休みのワールド（左手系）、一様な大きさ、剛体にしたワールドと、親の空間の回転と位置
                for (std::size_t i = 0; i < m_sceneNodes.size(); ++i) {
                    if (!isNeeded[i]) {
                        continue;
                    }
                    SceneNode& sceneNode = m_sceneNodes[i];
                    const Matrix world = ConvertGltfMatrix(m_mirrorAxis, sceneNode.m_world);
                    const std::array<float, 3> lengths = GetRowLengths(world);
                    const float scale = (lengths[0] + lengths[1] + lengths[2]) / 3.0f;
                    if (std::max({ lengths[0], lengths[1], lengths[2] }) - std::min({ lengths[0], lengths[1], lengths[2] }) > kScaleTolerance * std::max(scale, 1.0e-12f)) {
                        WarnOnce(m_hasWarnedNonUniformBoneScale, std::format("The glTF file {} has bones whose scale is not uniform; their positions may be off.", m_path));
                    }
                    if (GetDeterminant3x3(world) < 0.0f) {
                        WarnOnce(m_hasWarnedMirroredBone, std::format("The glTF file {} has mirrored bones (a negative scale); their poses may be off.", m_path));
                    }
                    const Matrix rigid = MakeRigidGltfMatrix(world);
                    ModelBone bone;
                    bone.m_name = sceneNode.m_name;
                    Matrix local = rigid;
                    if (sceneNode.m_parent >= 0) {
                        const SceneNode& parent = m_sceneNodes[static_cast<std::size_t>(sceneNode.m_parent)];
                        bone.m_parentIndex = parent.m_bone;
                        local = rigid * m_boneRestWorlds[static_cast<std::size_t>(parent.m_bone)].Inverse();
                    }
                    bone.m_restRotation = MakeQuaternionFromRigid(MakeRigidGltfMatrix(local));
                    bone.m_restTranslation = Vector3(local.Get(3, 0), local.Get(3, 1), local.Get(3, 2));
                    // 一般の骨は、どの骨にも移動を置く（FBX の読み手と同じ。Animator は移動できる骨にだけ移動を置くので、立てないと glTF の移動のアニメと
                    // 人型の移しの hips の移動が置かれない）
                    bone.m_isTranslatable = true;
                    sceneNode.m_bone = static_cast<std::int32_t>(m_bones.size());
                    m_bones.push_back(std::move(bone));
                    m_boneRestWorlds.push_back(rigid);
                    m_boneScales.push_back(scale);
                }
                if (shouldReadInverseBindMatrices && m_bones.size() > kMaxSkinBones) {
                    m_nonFatalErrors.push_back(std::format("failed: the glTF file {} has {} bones, more than the limit of {}; it is read as a mesh that does not move.", m_path,
                        m_bones.size(), kMaxSkinBones));
                    m_isSkeletal = false;
                    for (SceneNode& sceneNode : m_sceneNodes) {
                        sceneNode.m_bone = -1;
                        sceneNode.m_skin = -1;
                    }
                    m_bones.clear();
                    m_boneRestWorlds.clear();
                    m_boneScales.clear();
                    return true;
                }
                return !shouldReadInverseBindMatrices || ReadInverseBindMatrices();
            }

            /// @brief skin の逆バインド行列を、骨の表に入れる（9m2）。X の符号を変え、骨の休みのワールドの一様な大きさを掛けて、回転と移動だけにする
            ///        （IBM' = IBM × 大きさ(s)。回転と移動だけにならなければ Warn して直交に直す）。同じ骨を 2 つの skin が違う行列で指せば、最初の skin の物で Warn。
            ///        逆バインド行列の無い skin は、単位行列（仕様どおり）。
            [[nodiscard]] bool ReadInverseBindMatrices() {
                for (const std::int64_t skinIndex : m_usedSkins) {
                    const JsonValue* skin = FindArrayObject("skins", static_cast<std::uint64_t>(skinIndex));
                    const std::vector<std::int32_t>& jointNodes = m_skinJoints.at(skinIndex);
                    const std::string location = std::format("skins[{}]", skinIndex);
                    std::vector<float> matrices;
                    if (const JsonValue* matricesValue = skin->Find("inverseBindMatrices")) {
                        std::uint64_t accessorIndex = 0;
                        std::size_t count = 0;
                        if (!TryGetUnsigned(matricesValue, accessorIndex) || !TryReadAttribute(accessorIndex, location, kMat4FloatRule, std::nullopt, matrices, count)) {
                            return Fail(std::format("{}: inverseBindMatrices is wrong", location));
                        }
                        if (count < jointNodes.size()) {
                            return Fail(std::format("{}: inverseBindMatrices has {} matrices, but joints has {}", location, count, jointNodes.size()));
                        }
                    }
                    for (std::size_t j = 0; j < jointNodes.size(); ++j) {
                        const std::int32_t boneIndex = m_sceneNodes[static_cast<std::size_t>(jointNodes[j])].m_bone;
                        Matrix inverseBind = Matrix::Identity();
                        if (!matrices.empty()) {
                            // 列優先の 16 個を行優先として並べると、行ベクトルの行列になる（ノードの matrix と同じ）
                            std::array<float, 16> elements{};
                            std::copy_n(matrices.begin() + static_cast<std::ptrdiff_t>(j * 16), 16, elements.begin());
                            inverseBind = Matrix(elements);
                        }
                        inverseBind = ConvertGltfMatrix(m_mirrorAxis, inverseBind);
                        const float scale = m_boneScales[static_cast<std::size_t>(boneIndex)];
                        for (int row = 0; row < 4; ++row) {
                            for (int column = 0; column < 3; ++column) {
                                inverseBind.Set(row, column, inverseBind.Get(row, column) * scale);
                            }
                        }
                        const std::array<float, 3> lengths = GetRowLengths(inverseBind);
                        if (std::max({ std::abs(lengths[0] - 1.0f), std::abs(lengths[1] - 1.0f), std::abs(lengths[2] - 1.0f) }) > kScaleTolerance) {
                            WarnOnce(m_hasWarnedBindScale, std::format("The glTF file {} ({}) has inverse bind matrices with a scale that does not match the bones; "
                                                                       "they are made rigid.",
                                                               m_path, location));
                        }
                        inverseBind = MakeRigidGltfMatrix(inverseBind);
                        ModelBone& bone = m_bones[static_cast<std::size_t>(boneIndex)];
                        if (bone.m_hasInverseBindMatrix) {
                            float difference = 0.0f;
                            for (int row = 0; row < 4; ++row) {
                                for (int column = 0; column < 4; ++column) {
                                    difference = std::max(difference, std::abs(bone.m_inverseBindMatrix.Get(row, column) - inverseBind.Get(row, column)));
                                }
                            }
                            if (difference > kBindTolerance) {
                                WarnOnce(m_hasWarnedSkinsDisagree, std::format("The glTF file {} has skins that bind the same bone with different inverse bind matrices; "
                                                                               "the first skin's matrices are used.",
                                                                       m_path));
                            }
                            continue;
                        }
                        bone.m_hasInverseBindMatrix = true;
                        bone.m_inverseBindMatrix = inverseBind;
                    }
                }
                return true;
            }

            /// @brief モーフの名前（9m2）: (形のノード, targets の番号) ごとに 1 つ。名前は mesh の extras.targetNames、無ければ最初のプリミティブの
            ///        extras.targetNames、無ければ「target<番号>」。ファイルの中で重なる名前は「<ノードの名前>/<名前>」。形のノードに、最初のモーフの番号と数を入れる。
            [[nodiscard]] bool BuildMorphSlots() {
                std::vector<std::string> names;
                for (SceneNode& sceneNode : m_sceneNodes) {
                    if (sceneNode.m_mesh < 0) {
                        continue;
                    }
                    const std::string location = std::format("meshes[{}]", sceneNode.m_mesh);
                    const JsonValue* mesh = FindArrayObject("meshes", static_cast<std::uint64_t>(sceneNode.m_mesh));
                    const JsonValue* primitives = mesh != nullptr ? mesh->Find("primitives") : nullptr;
                    if (primitives == nullptr || !primitives->IsArray() || primitives->GetSize() == 0) {
                        continue; // ReadMesh が Error を出す
                    }
                    // targets の数は、全部のプリミティブで同じ（仕様）。最初のプリミティブの数を使い、違えば ReadPrimitive が Error を出す
                    const JsonValue* first = primitives->At(0);
                    const JsonValue* firstTargets = first != nullptr && first->IsObject() ? first->Find("targets") : nullptr;
                    const std::size_t count = firstTargets != nullptr && firstTargets->IsArray() ? firstTargets->GetSize() : 0;
                    const JsonValue* targetNames = nullptr;
                    if (const JsonValue* extras = mesh->Find("extras"); extras != nullptr && extras->IsObject()) {
                        targetNames = extras->Find("targetNames");
                    }
                    if ((targetNames == nullptr || !targetNames->IsArray()) && first != nullptr && first->IsObject()) {
                        if (const JsonValue* extras = first->Find("extras"); extras != nullptr && extras->IsObject()) {
                            targetNames = extras->Find("targetNames");
                        }
                    }
                    if (count > kMaxMorphTargets - names.size()) {
                        return Fail(std::format("{}: the file has more than {} morph targets in all", location, kMaxMorphTargets));
                    }
                    sceneNode.m_firstMorph = names.size();
                    sceneNode.m_morphCount = count;
                    for (std::size_t t = 0; t < count; ++t) {
                        const JsonValue* name = targetNames != nullptr && targetNames->IsArray() && t < targetNames->GetSize() ? targetNames->At(t) : nullptr;
                        names.push_back(name != nullptr && name->IsString() ? std::string(name->GetString()) : std::format("target{}", t));
                    }
                }
                // ファイルの中で重なる名前は、ノードの名前を頭に付ける
                std::unordered_map<std::string_view, std::size_t> counts;
                for (const std::string& name : names) {
                    ++counts[name];
                }
                m_morphNames.assign(names.size(), {});
                for (const SceneNode& sceneNode : m_sceneNodes) {
                    for (std::size_t t = 0; t < sceneNode.m_morphCount; ++t) {
                        const std::string& name = names[sceneNode.m_firstMorph + t];
                        m_morphNames[sceneNode.m_firstMorph + t] = counts[name] == 1 ? name : std::format("{}/{}", sceneNode.m_name, name);
                    }
                }
                m_morphOffsets.assign(names.size(), {});
                return true;
            }

            /// @brief skin の形の頂点の重み（JOINTS_0 / WEIGHTS_0 と、あれば _1。重い 4 本で和を 1 にする。9m2）。重みの無い頂点は、skin の最初の joint に重み 1
            ///        （Warn を 1 回）。JOINTS_n と WEIGHTS_n の片方だけの組は読まない（Warn を 1 回）。
            [[nodiscard]] bool TryReadSkinWeights(const JsonValue& attributes, std::string_view location, std::int64_t skinIndex, std::size_t vertexCount,
                std::vector<VertexSkinWeights>& outWeights) {
                const std::vector<std::int32_t>& jointNodes = m_skinJoints.at(skinIndex);
                struct AttributeSet final {
                    std::vector<float> m_joints;
                    std::vector<float> m_weights;
                };
                std::vector<AttributeSet> sets;
                static constexpr std::array<std::string_view, kSkinAttributeSets> kJointNames = { "JOINTS_0", "JOINTS_1" };
                static constexpr std::array<std::string_view, kSkinAttributeSets> kWeightNames = { "WEIGHTS_0", "WEIGHTS_1" };
                for (std::size_t n = 0; n < kSkinAttributeSets; ++n) {
                    const JsonValue* jointsValue = attributes.Find(kJointNames[n]);
                    const JsonValue* weightsValue = attributes.Find(kWeightNames[n]);
                    if (jointsValue == nullptr && weightsValue == nullptr) {
                        continue;
                    }
                    if (jointsValue == nullptr || weightsValue == nullptr) {
                        WarnOnce(m_hasWarnedSkinPair, std::format("The glTF file {} ({}) has {} without {}; they are not read.", m_path, location, jointsValue != nullptr ? kJointNames[n] : kWeightNames[n], jointsValue != nullptr ? kWeightNames[n] : kJointNames[n]));
                        continue;
                    }
                    AttributeSet set;
                    std::uint64_t jointsIndex = 0;
                    std::uint64_t weightsIndex = 0;
                    std::size_t count = 0;
                    if (!TryGetUnsigned(jointsValue, jointsIndex) || !TryReadAttribute(jointsIndex, location, kJointsRule, vertexCount, set.m_joints, count)) {
                        return Fail(std::format("{}: {} is wrong", location, kJointNames[n]));
                    }
                    // joints は番号なので、正規化した accessor は誤り
                    if (const JsonValue* accessor = FindArrayObject("accessors", jointsIndex); accessor != nullptr && accessor->GetMemberBool("normalized")) {
                        return Fail(std::format("{}: {} must not be normalized", location, kJointNames[n]));
                    }
                    if (!TryGetUnsigned(weightsValue, weightsIndex) || !TryReadAttribute(weightsIndex, location, kWeightsRule, vertexCount, set.m_weights, count)) {
                        return Fail(std::format("{}: {} is wrong", location, kWeightNames[n]));
                    }
                    sets.push_back(std::move(set));
                }
                const std::uint16_t firstJointBone = static_cast<std::uint16_t>(m_sceneNodes[static_cast<std::size_t>(jointNodes.front())].m_bone);
                outWeights.assign(vertexCount, VertexSkinWeights{});
                for (std::size_t v = 0; v < vertexCount; ++v) {
                    // 骨ごとに足した重み（多くて 8 本）
                    std::array<std::pair<std::uint16_t, float>, kSkinAttributeSets * 4> pairs{};
                    std::size_t pairCount = 0;
                    for (const AttributeSet& set : sets) {
                        for (std::size_t k = 0; k < 4; ++k) {
                            const float weight = set.m_weights[v * 4 + k];
                            if (!(weight > 0.0f)) {
                                continue;
                            }
                            const std::size_t joint = static_cast<std::size_t>(set.m_joints[v * 4 + k]);
                            if (joint >= jointNodes.size()) {
                                return Fail(std::format("{}: a joint index ({}) is not smaller than the joint count ({})", location, joint, jointNodes.size()));
                            }
                            const std::uint16_t bone = static_cast<std::uint16_t>(m_sceneNodes[static_cast<std::size_t>(jointNodes[joint])].m_bone);
                            bool isMerged = false;
                            for (std::size_t p = 0; p < pairCount; ++p) {
                                if (pairs[p].first == bone) {
                                    pairs[p].second += weight;
                                    isMerged = true;
                                    break;
                                }
                            }
                            if (!isMerged) {
                                pairs[pairCount++] = { bone, weight };
                            }
                        }
                    }
                    // 重い順（同じ重みは骨の番号の小さい順）の 4 本で、和を 1 にする
                    std::sort(pairs.begin(), pairs.begin() + static_cast<std::ptrdiff_t>(pairCount), [](const auto& a, const auto& b) {
                        if (a.second != b.second) {
                            return a.second > b.second;
                        }
                        return a.first < b.first;
                    });
                    const std::size_t kept = std::min(pairCount, kMaxInfluences);
                    float total = 0.0f;
                    for (std::size_t p = 0; p < kept; ++p) {
                        total += pairs[p].second;
                    }
                    VertexSkinWeights& weights = outWeights[v];
                    if (!(total > 0.0f) || !std::isfinite(total)) {
                        WarnOnce(m_hasWarnedUnweightedVertices, std::format("The glTF file {} has skinned vertices without weights; they are attached to the first joint of the skin.", m_path));
                        weights.m_boneIndices[0] = firstJointBone;
                        weights.m_weights[0] = 1.0f;
                        continue;
                    }
                    for (std::size_t p = 0; p < kept; ++p) {
                        weights.m_boneIndices[p] = pairs[p].first;
                        weights.m_weights[p] = pairs[p].second / total;
                    }
                }
                return true;
            }

            /// @brief 場面のノードの形を、前順に読む（静かな形は、前と同じく、辿った順に焼き込む）。
            [[nodiscard]] bool ReadMeshes() {
                CollectLodRanges();
                m_lodVertices.resize(m_lodLevelCount - 1);
                // 段ごとに、その段のノードだけを読む（段 1 から後は頂点の列を入れ替えて、同じ読み手で積む。段が無いファイルは 1 回だけ）
                for (std::uint32_t level = 0; level < m_lodLevelCount; ++level) {
                    m_activeLodLevel = level;
                    if (level > 0) {
                        std::swap(m_result.m_mesh.m_vertices, m_lodVertices[level - 1]);
                    }
                    for (std::size_t i = 0; i < m_sceneNodes.size(); ++i) {
                        if (m_sceneNodes[i].m_mesh < 0 || !m_nodeLodRanges[i].Contains(level)) {
                            continue;
                        }
                        if (!ReadMesh(static_cast<std::uint64_t>(m_sceneNodes[i].m_mesh), i)) {
                            return Fail(std::format("nodes[{}].mesh is wrong", m_sceneNodes[i].m_index));
                        }
                    }
                    if (level > 0) {
                        std::swap(m_result.m_mesh.m_vertices, m_lodVertices[level - 1]);
                    }
                }
                m_activeLodLevel = 0;
                return true;
            }

            /// @brief 名前の約束（同じ親の下の `<名前>_LOD0`、`_LOD1`…）から、ノードごとの段の範囲を決める（DOD-2a の ⑤）。
            /// @note  組は `_LOD0` を含む 2 つ以上のノード。番号の順に段 0、1、… にする（番号の抜けは詰める）。組の一番粗いノードは、それより後の段にも入る
            ///        （段の数の違う組が並んでも、物が消えない）。子孫は親の範囲に入る（段の中の入れ子の約束は見ない）。約束に当たらないノードは全部の段に入る。
            ///        番号の重なる組は段に分けず Warn。8 段を超えるノードは読まず Warn。骨の表を作るファイルは段に分けず Warn（スキンの物に LodGroup は使えない）。
            void CollectLodRanges() {
                m_nodeLodRanges.assign(m_sceneNodes.size(), NodeLodRange{});
                m_lodLevelCount = 1;
                std::map<std::pair<std::int32_t, std::string>, std::vector<std::pair<std::uint32_t, std::size_t>>> groups;
                for (std::size_t i = 0; i < m_sceneNodes.size(); ++i) {
                    const JsonValue* node = FindArrayObject("nodes", m_sceneNodes[i].m_index);
                    if (node == nullptr) {
                        continue;
                    }
                    if (auto parsed = TryParseLodName(node->GetMemberString("name"))) {
                        groups[{ m_sceneNodes[i].m_parent, std::move(parsed->first) }].emplace_back(parsed->second, i);
                    }
                }
                for (auto& [key, members] : groups) {
                    std::ranges::sort(members);
                    if (members.size() < 2 || members.front().first != 0) {
                        continue;
                    }
                    if (m_isSkeletal) {
                        WarnOnce(m_hasWarnedSkinnedLod, std::format("The glTF file {} has _LOD nodes but is skinned or animated, so they are not split into LOD levels.", m_path));
                        return;
                    }
                    if (std::ranges::adjacent_find(members, [](const auto& a, const auto& b) { return a.first == b.first; }) != members.end()) {
                        ENGINE_LOG_WARN(std::format("The glTF file {} has two _LOD nodes with the same number under one parent ('{}'), so they are not split into LOD levels.", m_path, key.second));
                        continue;
                    }
                    if (members.size() > kMaxGltfLodLevels) {
                        ENGINE_LOG_WARN(std::format("The glTF file {} has more than {} _LOD nodes for '{}'; the coarser ones are ignored.", m_path, kMaxGltfLodLevels, key.second));
                    }
                    for (std::size_t k = 0; k < members.size(); ++k) {
                        NodeLodRange& range = m_nodeLodRanges[members[k].second];
                        if (k >= kMaxGltfLodLevels) {
                            range = NodeLodRange{ 1, 0 };
                            continue;
                        }
                        const bool isCoarsest = k + 1 == std::min<std::size_t>(members.size(), kMaxGltfLodLevels);
                        range.m_first = static_cast<std::uint32_t>(k);
                        range.m_last = isCoarsest ? std::numeric_limits<std::uint32_t>::max() : static_cast<std::uint32_t>(k);
                    }
                }
                // 子孫は親の範囲に入る（前順なので親が先）
                for (std::size_t i = 0; i < m_sceneNodes.size(); ++i) {
                    const std::int32_t parent = m_sceneNodes[i].m_parent;
                    if (parent >= 0 && !m_nodeLodRanges[static_cast<std::size_t>(parent)].IsAll()) {
                        m_nodeLodRanges[i] = m_nodeLodRanges[static_cast<std::size_t>(parent)];
                    }
                }
                for (const NodeLodRange& range : m_nodeLodRanges) {
                    if (range.m_first <= range.m_last) {
                        m_lodLevelCount = std::max(m_lodLevelCount, range.m_first + 1);
                    }
                }
            }

            /// @brief 1 つのノードの mesh の全部のプリミティブを読む（静かな形と skin の無い形はノードのワールドで焼き込み、skin の形はバインドの空間のまま）。
            [[nodiscard]] bool ReadMesh(std::uint64_t meshIndex, std::size_t sceneNodeIndex) {
                const JsonValue* mesh = FindArrayObject("meshes", meshIndex);
                if (mesh == nullptr) {
                    return Fail(std::format("meshes[{}] does not exist", meshIndex));
                }
                const JsonValue* primitives = mesh->Find("primitives");
                if (primitives == nullptr || !primitives->IsArray()) {
                    return Fail(std::format("meshes[{}] has no primitives", meshIndex));
                }
                // 既定のモーフの重み（9m2）: 0 でなければ読まない（モーフの重みは 0 から始まる。足すと、アニメと重ねて 2 回当たる）
                if (m_isSkeletal) {
                    if (const JsonValue* weights = mesh->Find("weights"); weights != nullptr && weights->IsArray()) {
                        for (std::size_t i = 0; i < weights->GetSize(); ++i) {
                            const JsonValue* weight = weights->At(i);
                            if (weight != nullptr && weight->IsNumber() && weight->GetNumber() != 0.0) {
                                WarnOnce(m_hasWarnedDefaultWeights, std::format("The glTF file {} (meshes[{}]) has default morph weights that are not zero; they are not applied "
                                                                                "(morphs start at zero).",
                                                                        m_path, meshIndex));
                                break;
                            }
                        }
                    }
                }
                std::vector<SharedVertices> shared; // このノードの中で積んだ頂点の組（属性と targets の accessor の組 → 最初の頂点）
                for (std::size_t i = 0; i < primitives->GetSize(); ++i) {
                    const JsonValue* primitive = primitives->At(i);
                    const std::string location = std::format("meshes[{}].primitives[{}]", meshIndex, i);
                    if (primitive == nullptr || !primitive->IsObject()) {
                        return Fail(std::format("{} is not an object", location));
                    }
                    if (!ReadPrimitive(*primitive, location, sceneNodeIndex, shared)) {
                        return false;
                    }
                }
                return true;
            }

            /// @brief 1 つのプリミティブを読み、材質の束にインデックスを足す。骨の表を作るファイル（9m2）は、頂点の重みとモーフの差分も積む。同じノードの中で、
            ///        属性と targets の accessor が同じプリミティブは、頂点を積み直さずにインデックスだけ足す（NORMAL の無い形は、面ごとに頂点を分けるので積む）。
            [[nodiscard]] bool ReadPrimitive(const JsonValue& primitive, std::string_view location, std::size_t sceneNodeIndex, std::vector<SharedVertices>& shared) {
                std::uint64_t mode = kModeTriangles;
                if (primitive.Find("mode") != nullptr && !TryGetUnsigned(primitive.Find("mode"), mode)) {
                    return Fail(std::format("{}: mode is wrong", location));
                }
                if (mode != kModeTriangles) {
                    return Fail(std::format("{}: mode {} is not supported (only TRIANGLES)", location, mode));
                }
                const JsonValue* attributes = primitive.Find("attributes");
                std::uint64_t positionIndex = 0;
                if (attributes == nullptr || !attributes->IsObject() || !TryGetUnsigned(attributes->Find("POSITION"), positionIndex)) {
                    return Fail(std::format("{}: has no POSITION", location));
                }
                std::vector<float> positions;
                std::size_t vertexCount = 0;
                if (!TryReadAttribute(positionIndex, location, kVec3FloatRule, std::nullopt, positions, vertexCount)) {
                    return false;
                }
                // NORMAL と TEXCOORD_0 は、POSITION と同じ数でなければ、確保する前に断る（TryReadAttribute の Error が先に残る）
                std::vector<float> normals;
                bool hasNormals = false;
                if (const JsonValue* normalValue = attributes->Find("NORMAL")) {
                    std::uint64_t normalIndex = 0;
                    std::size_t normalCount = 0;
                    if (!TryGetUnsigned(normalValue, normalIndex) || !TryReadAttribute(normalIndex, location, kVec3FloatRule, vertexCount, normals, normalCount)) {
                        return Fail(std::format("{}: NORMAL is wrong", location));
                    }
                    hasNormals = true;
                }
                std::vector<float> texCoords;
                bool hasTexCoords = false;
                if (const JsonValue* texCoordValue = attributes->Find("TEXCOORD_0")) {
                    std::uint64_t texCoordIndex = 0;
                    std::size_t texCoordCount = 0;
                    if (!TryGetUnsigned(texCoordValue, texCoordIndex) || !TryReadAttribute(texCoordIndex, location, kTexCoordRule, vertexCount, texCoords, texCoordCount)) {
                        return Fail(std::format("{}: TEXCOORD_0 is wrong", location));
                    }
                    hasTexCoords = true;
                }
                std::vector<std::uint32_t> indices;
                if (const JsonValue* indicesValue = primitive.Find("indices")) {
                    std::uint64_t indicesIndex = 0;
                    if (!TryGetUnsigned(indicesValue, indicesIndex) || !TryReadIndices(indicesIndex, location, indices)) {
                        return Fail(std::format("{}: indices is wrong", location));
                    }
                    for (const std::uint32_t index : indices) {
                        if (index >= vertexCount) {
                            return Fail(std::format("{}: an index ({}) is not smaller than the vertex count ({})", location, index, vertexCount));
                        }
                    }
                }
                else {
                    indices.resize(vertexCount);
                    for (std::size_t i = 0; i < vertexCount; ++i) {
                        indices[i] = static_cast<std::uint32_t>(i);
                    }
                }
                if (indices.size() % 3 != 0) {
                    return Fail(std::format("{}: the index count ({}) is not a multiple of 3", location, indices.size()));
                }
                std::int64_t materialIndex = -1;
                if (const JsonValue* materialValue = primitive.Find("material")) {
                    std::uint64_t value = 0;
                    if (!TryGetUnsigned(materialValue, value) || FindArrayObject("materials", value) == nullptr) {
                        return Fail(std::format("{}: material is wrong", location));
                    }
                    materialIndex = static_cast<std::int64_t>(value);
                }

                const SceneNode& node = m_sceneNodes[sceneNodeIndex];
                // skin の形（骨の表を作るファイルで、ノードが skin を持つ）は、ノードの行列を掛けない（仕様どおり。頂点はバインドの空間のまま。9m2）
                const bool isSkinned = m_isSkeletal && node.m_skin >= 0;
                const Matrix& world = node.m_world;
                // 属性と targets の accessor の組（頂点を 1 回だけ積む鍵。9m2）
                SharedVertices key;
                for (const std::string_view name : kSharedAttributeNames) {
                    key.m_accessors.push_back(ReadOptionalIndex(attributes->Find(name)));
                }
                const JsonValue* targets = primitive.Find("targets");
                const std::size_t targetCount = targets != nullptr && targets->IsArray() ? targets->GetSize() : 0;
                for (std::size_t t = 0; t < targetCount; ++t) {
                    const JsonValue* target = targets->At(t);
                    key.m_accessors.push_back(target != nullptr && target->IsObject() ? ReadOptionalIndex(target->Find("POSITION")) : -1);
                }
                // 行列式が負のノード（鏡に映す）は、三角形の順をもう一度逆にする（skin の形はノードの行列を掛けないので、逆にしない）。法線は逆転置で掛ける
                // （大きさがそろっていなくても面に垂直のまま）
                const bool isMirrored = !isSkinned && GetDeterminant3x3(world) < 0.0f;
                std::vector<std::uint32_t>& groupIndices = FindOrAddGroup(materialIndex).GetLevelIndices(m_activeLodLevel);
                if (groupIndices.size() + indices.size() > kMaxElementCount) {
                    return Fail(std::format("{}: the model has too many vertices or indices", location));
                }
                // 同じノードの中で、同じ accessor の組の頂点を積んであれば、インデックスだけ足す（VRoid の形は、全部のプリミティブが 1 組の頂点を分け合う）
                if (hasNormals) {
                    for (const SharedVertices& entry : shared) {
                        if (entry.m_accessors == key.m_accessors) {
                            for (std::size_t i = 0; i < indices.size(); i += 3) {
                                EmitTriangle(groupIndices, entry.m_firstVertex + indices[i], entry.m_firstVertex + indices[i + 1], entry.m_firstVertex + indices[i + 2], isMirrored);
                            }
                            return true;
                        }
                    }
                }
                // 頂点の重み（骨の表を作るファイルだけ。skin の形は JOINTS_n と WEIGHTS_n、skin の無い形はノードの骨に重み 1）
                std::vector<VertexSkinWeights> weights;
                if (m_isSkeletal) {
                    if (isSkinned) {
                        if (!TryReadSkinWeights(*attributes, location, node.m_skin, vertexCount, weights)) {
                            return false;
                        }
                    }
                    else {
                        VertexSkinWeights rigid;
                        rigid.m_boneIndices[0] = static_cast<std::uint16_t>(node.m_bone);
                        rigid.m_weights[0] = 1.0f;
                        weights.assign(vertexCount, rigid);
                    }
                }
                // targets の POSITION の差分（骨の表を作るファイルだけ。NORMAL と TANGENT の差分は読まない）
                std::vector<std::vector<float>> targetPositions(m_isSkeletal ? targetCount : 0);
                if (m_isSkeletal && targetCount > 0) {
                    if (targetCount != node.m_morphCount) {
                        return Fail(std::format("{}: has {} targets, but the first primitive of the mesh has {}", location, targetCount, node.m_morphCount));
                    }
                    for (std::size_t t = 0; t < targetCount; ++t) {
                        const JsonValue* target = targets->At(t);
                        if (target == nullptr || !target->IsObject()) {
                            return Fail(std::format("{}: targets[{}] is not an object", location, t));
                        }
                        const JsonValue* positionValue = target->Find("POSITION");
                        if (positionValue == nullptr) {
                            continue;
                        }
                        std::uint64_t targetIndex = 0;
                        std::size_t targetValueCount = 0;
                        if (!TryGetUnsigned(positionValue, targetIndex) ||
                            !TryReadAttribute(targetIndex, location, kVec3FloatRule, vertexCount, targetPositions[t], targetValueCount)) {
                            return Fail(std::format("{}: targets[{}].POSITION is wrong", location, t));
                        }
                        m_morphTargetValueCount += targetPositions[t].size();
                        if (m_morphTargetValueCount > kMaxMorphTargetValues) {
                            return Fail(std::format("{}: the morph targets read too many positions in all (more than {})", location, kMaxMorphTargetValues / 3));
                        }
                    }
                }
                bool isInvertible = true;
                const Matrix normalMatrix = world.Inverse(&isInvertible).Transposed();
                const auto readPosition = [&](std::size_t i) {
                    const Vector3 raw(positions[i * 3], positions[i * 3 + 1], positions[i * 3 + 2]);
                    return isSkinned ? raw : world.TransformPoint(raw);
                };
                const auto readTexCoord = [&](std::size_t i) { return hasTexCoords ? Vector2(texCoords[i * 2], texCoords[i * 2 + 1]) : Vector2(0.0f, 0.0f); };
                const std::size_t baseVertex = m_result.m_mesh.m_vertices.size();
                const std::size_t addedVertexCount = hasNormals ? vertexCount : indices.size();
                if (baseVertex + addedVertexCount > kMaxElementCount) {
                    return Fail(std::format("{}: the model has too many vertices or indices", location));
                }
                if (hasNormals) {
                    shared.push_back({ key.m_accessors, static_cast<std::uint32_t>(baseVertex) });
                    for (std::size_t i = 0; i < vertexCount; ++i) {
                        // 有限の値でも、大きな行列を掛けると無限大になる（Mesh と境界の箱に有限でない頂点を入れない。8f の ②）
                        const Vector3 position = readPosition(i);
                        if (!IsFinite(position)) {
                            return Fail(std::format("{}: the node transforms make a position that is not finite", location));
                        }
                        const Vector3 rawNormal(normals[i * 3], normals[i * 3 + 1], normals[i * 3 + 2]);
                        Vector3 normal = rawNormal;
                        if (!isSkinned) {
                            normal = isInvertible ? normalMatrix.TransformDirection(rawNormal) : Vector3::Up();
                        }
                        m_result.m_mesh.m_vertices.push_back({ ConvertGltfVector(m_mirrorAxis, position), ConvertGltfVector(m_mirrorAxis, NormalizeOrUp(normal)), readTexCoord(i) });
                        if (m_isSkeletal) {
                            m_skinWeights.push_back(weights[i]);
                            if (!AddMorphOffsets(targetPositions, i, baseVertex + i, isSkinned, world, node.m_firstMorph, location)) {
                                return false;
                            }
                        }
                    }
                    for (std::size_t i = 0; i < indices.size(); i += 3) {
                        EmitTriangle(groupIndices, static_cast<std::uint32_t>(baseVertex + indices[i]), static_cast<std::uint32_t>(baseVertex + indices[i + 1]),
                            static_cast<std::uint32_t>(baseVertex + indices[i + 2]), isMirrored);
                    }
                }
                else {
                    // 法線が無ければ、面ごとの法線にし、面ごとに頂点を分ける（平らに見える。OBJ と同じ）。表の向きは glTF の反時計回り（鏡に映すノードでは逆）
                    for (std::size_t i = 0; i < indices.size(); i += 3) {
                        const Vector3 p0 = readPosition(indices[i]);
                        const Vector3 p1 = readPosition(indices[i + 1]);
                        const Vector3 p2 = readPosition(indices[i + 2]);
                        if (!IsFinite(p0) || !IsFinite(p1) || !IsFinite(p2)) {
                            return Fail(std::format("{}: the node transforms make a position that is not finite", location));
                        }
                        // 鏡に映すノードでは、外積を長さ 1 にする前に裏返す（長さ 0 の印の Up と、ちょうど真上を向く面の法線を、比べて見分けないため。
                        // 下が表の水平な面の法線が上を向いていた。8f のレビューの直し）
                        const Vector3 cross = (p1 - p0).Cross(p2 - p0);
                        const Vector3 faceNormal = NormalizeOrUp(isMirrored ? -cross : cross);
                        const std::uint32_t first = static_cast<std::uint32_t>(m_result.m_mesh.m_vertices.size());
                        m_result.m_mesh.m_vertices.push_back({ ConvertGltfVector(m_mirrorAxis, p0), ConvertGltfVector(m_mirrorAxis, faceNormal), readTexCoord(indices[i]) });
                        m_result.m_mesh.m_vertices.push_back({ ConvertGltfVector(m_mirrorAxis, p1), ConvertGltfVector(m_mirrorAxis, faceNormal), readTexCoord(indices[i + 1]) });
                        m_result.m_mesh.m_vertices.push_back({ ConvertGltfVector(m_mirrorAxis, p2), ConvertGltfVector(m_mirrorAxis, faceNormal), readTexCoord(indices[i + 2]) });
                        if (m_isSkeletal) {
                            for (std::size_t corner = 0; corner < 3; ++corner) {
                                m_skinWeights.push_back(weights[indices[i + corner]]);
                                if (!AddMorphOffsets(targetPositions, indices[i + corner], first + corner, isSkinned, world, node.m_firstMorph, location)) {
                                    return false;
                                }
                            }
                        }
                        EmitTriangle(groupIndices, first, first + 1, first + 2, isMirrored);
                    }
                }
                return true;
            }

            /// @brief 属性の accessor の番号（無いか、誤った値なら -1。頂点を 1 回だけ積む鍵に使う）。
            [[nodiscard]] static std::int64_t ReadOptionalIndex(const JsonValue* value) {
                std::uint64_t index = 0;
                return TryGetUnsigned(value, index) ? static_cast<std::int64_t>(index) : -1;
            }

            /// @brief 1 つの頂点の targets の POSITION の差分を、モーフの差分の表に足す（skin の形はそのまま、skin の無い形はノードのワールドで回して大きさを
            ///        掛ける。どちらも X の符号を変える。0 の差分は足さない。9m2）。
            [[nodiscard]] bool AddMorphOffsets(const std::vector<std::vector<float>>& targetPositions, std::size_t sourceVertex, std::size_t vertexIndex, bool isSkinned,
                const Matrix& world, std::size_t firstMorph, std::string_view location) {
                for (std::size_t t = 0; t < targetPositions.size(); ++t) {
                    const std::vector<float>& values = targetPositions[t];
                    if (values.empty()) {
                        continue;
                    }
                    const Vector3 raw(values[sourceVertex * 3], values[sourceVertex * 3 + 1], values[sourceVertex * 3 + 2]);
                    const Vector3 offset = ConvertGltfVector(m_mirrorAxis, isSkinned ? raw : world.TransformDirection(raw));
                    if (offset.x == 0.0f && offset.y == 0.0f && offset.z == 0.0f) {
                        continue;
                    }
                    if (!IsFinite(offset)) {
                        return Fail(std::format("{}: the node transforms make a morph target offset that is not finite", location));
                    }
                    m_morphOffsets[firstMorph + t].push_back(ModelVertexMorphOffset{ static_cast<std::uint32_t>(vertexIndex), offset });
                }
                return true;
            }

            /// @brief 1 つの三角形を、このフレームワークの順（時計回りが表）で足す。glTF の (a, b, c)（反時計回りが表）を X の反転で鏡に映すので (a, c, b) にする。
            ///        鏡に映すノードの下では、もう一度逆にして (a, b, c) のまま。
            static void EmitTriangle(std::vector<std::uint32_t>& indices, std::uint32_t a, std::uint32_t b, std::uint32_t c, bool isMirrored) {
                if (isMirrored) {
                    indices.insert(indices.end(), { a, b, c });
                }
                else {
                    indices.insert(indices.end(), { a, c, b });
                }
            }

            /// @brief 1 本の曲線（sampler）を読む（9m2）。時刻は float の SCALAR（減らない順。有限）、値は path の決まりの型と数（CUBICSPLINE は 3 倍）。
            [[nodiscard]] bool TryReadCurve(const JsonValue& sampler, std::string_view location, std::string_view path, std::size_t weightCount, Curve& outCurve) {
                const std::string_view interpolation = sampler.GetMemberString("interpolation", "LINEAR");
                if (interpolation == "LINEAR") {
                    outCurve.m_interpolation = Curve::Interpolation::Linear;
                }
                else if (interpolation == "STEP") {
                    outCurve.m_interpolation = Curve::Interpolation::Step;
                }
                else if (interpolation == "CUBICSPLINE") {
                    outCurve.m_interpolation = Curve::Interpolation::CubicSpline;
                }
                else {
                    return Fail(std::format("{}: interpolation \"{}\" is not LINEAR, STEP or CUBICSPLINE", location, ToPrintable(interpolation)));
                }
                std::uint64_t inputIndex = 0;
                std::uint64_t outputIndex = 0;
                std::size_t keyCount = 0;
                if (!TryGetUnsigned(sampler.Find("input"), inputIndex) || !TryReadAttribute(inputIndex, location, kScalarFloatRule, std::nullopt, outCurve.m_times, keyCount)) {
                    return Fail(std::format("{}: input is wrong", location));
                }
                for (std::size_t k = 1; k < keyCount; ++k) {
                    if (!(outCurve.m_times[k] >= outCurve.m_times[k - 1])) {
                        return Fail(std::format("{}: the input times must not decrease", location));
                    }
                }
                const AttributeRule* rule = &kVec3FloatRule;
                outCurve.m_valueSize = 3;
                if (path == "rotation") {
                    rule = &kRotationOutputRule;
                    outCurve.m_valueSize = 4;
                    outCurve.m_isRotation = true;
                }
                else if (path == "weights") {
                    rule = &kWeightsOutputRule;
                    outCurve.m_valueSize = weightCount;
                }
                const std::size_t group = outCurve.m_interpolation == Curve::Interpolation::CubicSpline ? 3 : 1;
                const std::size_t elementsPerKey = (path == "weights" ? weightCount : 1) * group;
                std::size_t elementCount = 0;
                if (!TryGetUnsigned(sampler.Find("output"), outputIndex) || !TryReadAttribute(outputIndex, location, *rule, std::nullopt, outCurve.m_values, elementCount)) {
                    return Fail(std::format("{}: output is wrong", location));
                }
                if (elementCount != keyCount * elementsPerKey) {
                    return Fail(std::format("{}: the output has {} elements, but {} are needed", location, elementCount, keyCount * elementsPerKey));
                }
                return true;
            }

            /// @brief 骨（かモーフ）の曲線の標本の時刻（9m2）: キーの時刻を合わせ、段の曲線と線形の曲線が混ざれば段のキーの次のキーの少し前にも標本を置き、
            ///        3 次の曲線の区間には 1/60 秒ごとの標本を置き、1/1000 フレームより近い時刻は 1 つにまとめる（FBX と同じ）。
            /// @return 標本の数が上限を超えれば std::nullopt
            [[nodiscard]] static std::optional<std::vector<double>> MakeSampleTimes(std::span<const Curve* const> curves) {
                const bool isAllStep = std::all_of(curves.begin(), curves.end(), [](const Curve* curve) { return curve->m_interpolation == Curve::Interpolation::Step; });
                std::vector<double> times;
                for (const Curve* curve : curves) {
                    const std::vector<float>& keys = curve->m_times;
                    for (std::size_t k = 0; k < keys.size(); ++k) {
                        times.push_back(keys[k]);
                        if (k + 1 >= keys.size()) {
                            continue;
                        }
                        const double t0 = keys[k];
                        const double t1 = keys[k + 1];
                        if (curve->m_interpolation == Curve::Interpolation::Step && !isAllStep) {
                            const double hold = t1 - 2.0 * kMergeSeconds;
                            if (hold > t0 + kMergeSeconds) {
                                times.push_back(hold);
                            }
                        }
                        else if (curve->m_interpolation == Curve::Interpolation::CubicSpline) {
                            // float の時刻の丸め（0.6 が 0.6000000238 になり、× 60 が 36.0000014）で 1 つ多く分けないよう、1/1000 標本の余裕を見て切り上げる
                            const double span = t1 - t0;
                            const double parts = std::max(2.0, std::ceil(span * kCubicSamplesPerSecond - 1.0e-3));
                            if (parts > static_cast<double>(kMaxTrackSamples)) {
                                return std::nullopt;
                            }
                            for (std::size_t i = 1; i < static_cast<std::size_t>(parts); ++i) {
                                times.push_back(t0 + span * static_cast<double>(i) / parts);
                            }
                        }
                        if (times.size() > kMaxTrackSamples) {
                            return std::nullopt;
                        }
                    }
                }
                std::sort(times.begin(), times.end());
                std::vector<double> merged;
                merged.reserve(times.size());
                for (const double time : times) {
                    if (merged.empty() || time - merged.back() > kMergeSeconds) {
                        merged.push_back(time);
                    }
                }
                return merged;
            }

            /// @brief 最初のアニメ（animations[0]）を、小数のフレームのトラックにする（9m2）。骨のトラックは translation と rotation の曲線のあるノードごと、
            ///        モーフのトラックは weights の曲線の targets ごと。値は、同じファイルの骨の表の休みの姿勢からの差（MakeBoneLocalPose）。
            [[nodiscard]] bool ReadAnimation() {
                const JsonValue* animations = m_root.Find("animations");
                if (animations == nullptr || !animations->IsArray() || animations->GetSize() == 0) {
                    return Fail("the file has no animation");
                }
                const JsonValue* animation = animations->At(0);
                if (animation == nullptr || !animation->IsObject()) {
                    return Fail("animations[0] is not an object");
                }
                m_animationName = std::string(animation->GetMemberString("name"));
                if (animations->GetSize() > 1) {
                    m_warnings.push_back(std::format("The glTF file {} has {} animations; only the first ('{}') is loaded as the motion.", m_path, animations->GetSize(),
                        ToPrintable(m_animationName)));
                }
                const JsonValue* samplers = animation->Find("samplers");
                const JsonValue* channels = animation->Find("channels");
                if (samplers == nullptr || !samplers->IsArray() || channels == nullptr || !channels->IsArray()) {
                    return Fail("animations[0] has no samplers or channels");
                }
                const JsonValue* allNodes = m_root.Find("nodes");
                const std::size_t nodeCount = allNodes != nullptr && allNodes->IsArray() ? allNodes->GetSize() : 0;
                // ノードごとの曲線（[0] translation、[1] rotation）と weights の曲線
                std::vector<std::array<std::optional<Curve>, 2>> nodeCurves(m_sceneNodes.size());
                std::vector<std::optional<Curve>> weightCurves(m_sceneNodes.size());
                // VRMA の表情ごとの translation の曲線（X が重み。9m8d）
                std::vector<std::optional<Curve>> expressionCurves(m_vrma.has_value() ? m_vrma->m_expressions.size() : 0);
                std::optional<double> start;
                std::size_t curveValueCount = 0;
                for (std::size_t c = 0; c < channels->GetSize(); ++c) {
                    const std::string location = std::format("animations[0].channels[{}]", c);
                    const JsonValue* channel = channels->At(c);
                    if (channel == nullptr || !channel->IsObject()) {
                        return Fail(std::format("{} is not an object", location));
                    }
                    const JsonValue* target = channel->Find("target");
                    if (target == nullptr || !target->IsObject()) {
                        return Fail(std::format("{}: target is wrong", location));
                    }
                    const JsonValue* nodeValue = target->Find("node");
                    if (nodeValue == nullptr) {
                        continue; // 拡張の的（KHR_animation_pointer など）は読まない
                    }
                    std::uint64_t nodeIndex = 0;
                    std::uint64_t samplerIndex = 0;
                    if (!TryGetUnsigned(nodeValue, nodeIndex) || nodeIndex >= nodeCount) {
                        return Fail(std::format("{}: target.node is wrong", location));
                    }
                    if (!TryGetUnsigned(channel->Find("sampler"), samplerIndex) || samplerIndex >= samplers->GetSize()) {
                        return Fail(std::format("{}: sampler is wrong", location));
                    }
                    const std::int32_t sceneNode = m_sceneNodeOfNode[static_cast<std::size_t>(nodeIndex)];
                    if (sceneNode < 0) {
                        WarnOnce(m_hasWarnedChannelOutsideScene, std::format("The glTF file {} has animation channels for nodes outside the scene; they are not read.", m_path));
                        continue;
                    }
                    const std::string_view path = target->GetMemberString("path");
                    if (path != "translation" && path != "rotation" && path != "scale" && path != "weights") {
                        continue; // 知らない path は読まない
                    }
                    // VRMA（9m8d）: 表情のノードは translation だけを重みに読み、視線のノードは読まない（どちらも骨のトラックにしない）
                    const std::int32_t expression = FindVrmaExpression(nodeIndex);
                    const bool isLookAtNode = m_vrma.has_value() && m_vrma->m_lookAtNode >= 0 && static_cast<std::uint64_t>(m_vrma->m_lookAtNode) == nodeIndex;
                    if (isLookAtNode || (expression >= 0 && path != "translation")) {
                        continue;
                    }
                    const JsonValue* sampler = samplers->At(static_cast<std::size_t>(samplerIndex));
                    if (sampler == nullptr || !sampler->IsObject()) {
                        return Fail(std::format("{}: the sampler is not an object", location));
                    }
                    const SceneNode& node = m_sceneNodes[static_cast<std::size_t>(sceneNode)];
                    if (path == "weights" && node.m_morphCount == 0) {
                        WarnOnce(m_hasWarnedWeightsWithoutTargets, std::format("The glTF file {} has weight curves for nodes without morph targets; they are not read.", m_path));
                        continue;
                    }
                    Curve curve;
                    if (!TryReadCurve(*sampler, std::format("animations[0].samplers[{}]", samplerIndex), path, node.m_morphCount, curve)) {
                        return false;
                    }
                    curveValueCount += curve.m_times.size() + curve.m_values.size();
                    if (curveValueCount > kMaxCurveValues) {
                        return Fail(std::format("{}: the channels read too many keys in all (more than {} values)", location, kMaxCurveValues));
                    }
                    start = start.has_value() ? std::min(*start, static_cast<double>(curve.m_times.front())) : static_cast<double>(curve.m_times.front());
                    if (expression >= 0) {
                        expressionCurves[static_cast<std::size_t>(expression)] = std::move(curve);
                        continue;
                    }
                    if (path == "scale") {
                        // 大きさの曲線は読まない（骨の表は大きさを持たない）。休みの大きさと違えば Warn
                        bool isDifferent = node.m_trs.m_isMatrix;
                        for (std::size_t k = 0; k < curve.m_times.size() && !isDifferent; ++k) {
                            const float* value = curve.ValueAt(k);
                            isDifferent = std::abs(value[0] - node.m_trs.m_scale.x) > kScaleTolerance || std::abs(value[1] - node.m_trs.m_scale.y) > kScaleTolerance ||
                                std::abs(value[2] - node.m_trs.m_scale.z) > kScaleTolerance;
                        }
                        if (isDifferent) {
                            WarnOnce(m_hasWarnedScaleCurves, std::format("The glTF file {} has scale curves; they are not read.", m_path));
                        }
                        continue;
                    }
                    if (path == "weights") {
                        weightCurves[static_cast<std::size_t>(sceneNode)] = std::move(curve);
                    }
                    else {
                        nodeCurves[static_cast<std::size_t>(sceneNode)][path == "translation" ? 0 : 1] = std::move(curve);
                    }
                }
                if (!start.has_value()) {
                    return Fail("animations[0] has no channels that can be read");
                }
                // 人型の骨の印（VRMA は humanBones、ほかは Mixamo の名前の表。9m6・9m8d）をトラックに写し、休みの hips の高さをクリップに渡す
                if (m_vrma.has_value() && !m_vrma->m_humanBones.empty()) {
                    AssignVrmaHumanoidBones();
                }
                else {
                    AssignMixamoHumanoidBones(m_bones);
                }
                const ModelSkeleton skeleton(m_bones, ModelSkeletonKind::General);
                m_humanoidHipsHeight = skeleton.GetHumanoidHipsHeight();
                std::size_t totalSamples = 0;
                // 骨のトラック（場面の前順）
                for (std::size_t i = 0; i < m_sceneNodes.size(); ++i) {
                    const std::array<std::optional<Curve>, 2>& curves = nodeCurves[i];
                    if (!curves[0].has_value() && !curves[1].has_value()) {
                        continue;
                    }
                    const SceneNode& node = m_sceneNodes[i];
                    std::vector<const Curve*> used;
                    for (const std::optional<Curve>& curve : curves) {
                        if (curve.has_value()) {
                            used.push_back(&*curve);
                        }
                    }
                    const std::optional<std::vector<double>> times = MakeSampleTimes(used);
                    if (!times.has_value() || (totalSamples += times->size()) > kMaxClipSamples) {
                        return Fail("the animation has too many samples (its times are too far apart)");
                    }
                    const bool isAllStep = std::all_of(used.begin(), used.end(), [](const Curve* curve) { return curve->m_interpolation == Curve::Interpolation::Step; });
                    const float parentScale = node.m_parent >= 0 ? m_boneScales[static_cast<std::size_t>(m_sceneNodes[static_cast<std::size_t>(node.m_parent)].m_bone)] : 1.0f;
                    const std::uint32_t boneIndex = static_cast<std::uint32_t>(node.m_bone);
                    MotionSampledBoneTrack track;
                    track.m_name = node.m_name;
                    track.m_interpolation = isAllStep ? MotionSampledInterpolation::Step : MotionSampledInterpolation::Linear;
                    track.m_humanoidBone = m_bones[boneIndex].m_humanoidBone;
                    float lastFrame = -1.0f;
                    for (const double time : *times) {
                        std::array<double, 3> translation = { node.m_trs.m_translation.x, node.m_trs.m_translation.y, node.m_trs.m_translation.z };
                        std::array<double, 4> rotation = { node.m_trs.m_rotation.x, node.m_trs.m_rotation.y, node.m_trs.m_rotation.z, node.m_trs.m_rotation.w };
                        if (curves[0].has_value()) {
                            curves[0]->Evaluate(time, translation);
                        }
                        if (curves[1].has_value()) {
                            curves[1]->Evaluate(time, rotation);
                        }
                        const float frame = static_cast<float>((time - *start) * static_cast<double>(kMotionFramesPerSecond));
                        // float にして無限大になる巨大な時刻は飛ばす（単位 ② のレビューの C5）
                        if (!std::isfinite(frame) || !(frame >= 0.0f) || frame < lastFrame) {
                            continue;
                        }
                        // X の符号を変えて左手系に、移動には親のワールドの一様な大きさを掛ける（骨の表は大きさを持たない）
                        const Vector3 localTranslation = ConvertGltfVector(m_mirrorAxis, Vector3(static_cast<float>(translation[0]), static_cast<float>(translation[1]), static_cast<float>(translation[2]))) *
                            parentScale;
                        const Quaternion localRotation =
                            ConvertGltfQuaternion(m_mirrorAxis, NormalizeQuaternion(rotation[0], rotation[1], rotation[2], rotation[3]));
                        const BoneLocalPose pose = MakeBoneLocalPose(skeleton, boneIndex, localRotation, localTranslation);
                        if (!IsFinite(pose.m_translation) || !IsFinite(pose.m_rotation)) {
                            WarnOnce(m_hasWarnedNonFiniteKeys, std::format("The glTF file {} has animation keys that make a pose that is not finite; they are skipped.", m_path));
                            continue;
                        }
                        MotionSampledBoneKey key;
                        key.m_frame = frame;
                        key.m_translation = pose.m_translation;
                        key.m_rotation = pose.m_rotation;
                        // 前の標本と同じ float のフレームに丸まったら、後の値で上書きする（FBX と同じ）
                        if (frame == lastFrame && !track.m_keys.empty()) {
                            track.m_keys.back() = key;
                        }
                        else {
                            track.m_keys.push_back(key);
                        }
                        lastFrame = frame;
                    }
                    if (!track.m_keys.empty()) {
                        m_boneTracks.push_back(std::move(track));
                    }
                }
                // モーフのトラック（場面の前順、targets の順）
                for (std::size_t i = 0; i < m_sceneNodes.size(); ++i) {
                    if (!weightCurves[i].has_value()) {
                        continue;
                    }
                    const SceneNode& node = m_sceneNodes[i];
                    const Curve& curve = *weightCurves[i];
                    const std::array<const Curve*, 1> used = { &curve };
                    const std::optional<std::vector<double>> times = MakeSampleTimes(used);
                    if (!times.has_value() || (totalSamples += times->size() * node.m_morphCount) > kMaxClipSamples) {
                        return Fail("the animation has too many samples (its times are too far apart)");
                    }
                    std::vector<double> values(node.m_morphCount);
                    std::vector<MotionSampledMorphTrack> tracks(node.m_morphCount);
                    for (std::size_t t = 0; t < node.m_morphCount; ++t) {
                        tracks[t].m_name = m_morphNames[node.m_firstMorph + t];
                        tracks[t].m_interpolation = curve.m_interpolation == Curve::Interpolation::Step ? MotionSampledInterpolation::Step : MotionSampledInterpolation::Linear;
                    }
                    float lastFrame = -1.0f;
                    for (const double time : *times) {
                        const float frame = static_cast<float>((time - *start) * static_cast<double>(kMotionFramesPerSecond));
                        if (!std::isfinite(frame) || !(frame >= 0.0f) || frame < lastFrame) {
                            continue;
                        }
                        curve.Evaluate(time, values);
                        for (std::size_t t = 0; t < node.m_morphCount; ++t) {
                            const MotionSampledMorphKey key{ frame, static_cast<float>(values[t]) };
                            if (frame == lastFrame && !tracks[t].m_keys.empty()) {
                                tracks[t].m_keys.back() = key;
                            }
                            else {
                                tracks[t].m_keys.push_back(key);
                            }
                        }
                        lastFrame = frame;
                    }
                    for (MotionSampledMorphTrack& track : tracks) {
                        if (!track.m_keys.empty()) {
                            m_morphTracks.push_back(std::move(track));
                        }
                    }
                }
                // VRMA の表情のトラック（9m8d）: translation の X を 0〜1 に収めた重みを、表情の名前のモーフのトラックにする（表情の並びの順）
                for (std::size_t e = 0; e < expressionCurves.size(); ++e) {
                    if (!expressionCurves[e].has_value()) {
                        continue;
                    }
                    const Curve& curve = *expressionCurves[e];
                    const std::array<const Curve*, 1> used = { &curve };
                    const std::optional<std::vector<double>> times = MakeSampleTimes(used);
                    if (!times.has_value() || (totalSamples += times->size()) > kMaxClipSamples) {
                        return Fail("the animation has too many samples (its times are too far apart)");
                    }
                    MotionSampledMorphTrack track;
                    track.m_name = m_vrma->m_expressions[e].m_name;
                    track.m_interpolation = curve.m_interpolation == Curve::Interpolation::Step ? MotionSampledInterpolation::Step : MotionSampledInterpolation::Linear;
                    float lastFrame = -1.0f;
                    for (const double time : *times) {
                        const float frame = static_cast<float>((time - *start) * static_cast<double>(kMotionFramesPerSecond));
                        if (!std::isfinite(frame) || !(frame >= 0.0f) || frame < lastFrame) {
                            continue;
                        }
                        std::array<double, 3> translation{};
                        curve.Evaluate(time, translation);
                        const MotionSampledMorphKey key{ frame, static_cast<float>(std::clamp(translation[0], 0.0, 1.0)) };
                        if (frame == lastFrame && !track.m_keys.empty()) {
                            track.m_keys.back() = key;
                        }
                        else {
                            track.m_keys.push_back(key);
                        }
                        lastFrame = frame;
                    }
                    if (!track.m_keys.empty()) {
                        m_morphTracks.push_back(std::move(track));
                    }
                }
                return true;
            }

            /// @brief 材質の束を引く（無ければ足す。最初に出た順に並ぶ）。
            [[nodiscard]] MaterialGroup& FindOrAddGroup(std::int64_t materialIndex) {
                for (MaterialGroup& group : m_groups) {
                    if (group.m_materialIndex == materialIndex) {
                        return group;
                    }
                }
                MaterialGroup& group = m_groups.emplace_back();
                group.m_materialIndex = materialIndex;
                return group;
            }

            /// @brief 材質の束をサブメッシュにし、材質を読む。
            [[nodiscard]] bool Assemble() {
                MeshSourceData& mesh = m_result.m_mesh;
                std::vector<MeshSourceData> lodLevels(m_lodLevelCount - 1);
                for (std::size_t level = 0; level < lodLevels.size(); ++level) {
                    lodLevels[level].m_vertices = std::move(m_lodVertices[level]);
                }
                for (MaterialGroup& group : m_groups) {
                    if (group.IsEmpty()) {
                        continue;
                    }
                    GltfMaterialData material;
                    if (group.m_materialIndex >= 0 && !TryReadMaterial(static_cast<std::uint64_t>(group.m_materialIndex), material)) {
                        return false;
                    }
                    if (group.m_materialIndex >= 0 && !TryReadMToon(static_cast<std::uint64_t>(group.m_materialIndex), material)) {
                        return false;
                    }
                    SubMesh subMesh;
                    subMesh.m_name = material.m_name;
                    subMesh.m_startIndex = static_cast<std::uint32_t>(mesh.m_indices.size());
                    subMesh.m_indexCount = static_cast<std::uint32_t>(group.m_indices.size());
                    if (mesh.m_indices.size() + group.m_indices.size() > kMaxElementCount) {
                        return Fail("the model has too many indices");
                    }
                    mesh.m_indices.insert(mesh.m_indices.end(), group.m_indices.begin(), group.m_indices.end());
                    // 粗い段も同じ番号のサブメッシュを持つ（その段に無い材質は数 0。MeshRenderer が同じ番号の Material で積むため。DOD-2a の ⑤）
                    for (std::size_t level = 0; level < lodLevels.size(); ++level) {
                        MeshSourceData& lod = lodLevels[level];
                        const std::vector<std::uint32_t>& indices = group.GetLevelIndices(static_cast<std::uint32_t>(level + 1));
                        if (lod.m_indices.size() + indices.size() > kMaxElementCount) {
                            return Fail("the model has too many indices");
                        }
                        lod.m_subMeshes.push_back(SubMesh{ subMesh.m_name, static_cast<std::uint32_t>(lod.m_indices.size()), static_cast<std::uint32_t>(indices.size()) });
                        lod.m_indices.insert(lod.m_indices.end(), indices.begin(), indices.end());
                    }
                    mesh.m_subMeshes.push_back(std::move(subMesh));
                    m_result.m_materials.push_back(std::move(material));
                }
                // VRM 1.0 の MToon の読まない欄（9m8c）は、ファイルごとに 1 行にまとめる
                if (m_unreadMToon1MaterialCount > 0) {
                    std::string fields;
                    for (const std::string_view field : m_unreadMToon1Fields) {
                        fields += fields.empty() ? std::string(field) : std::format(", {}", field);
                    }
                    m_warnings.push_back(std::format("The glTF file {} has {} {} materials with settings that are not supported ({}); they are ignored.", m_path,
                        m_unreadMToon1MaterialCount, kMToon1Extension, fields));
                }
                if (mesh.m_subMeshes.empty() || mesh.m_indices.empty()) {
                    return Fail("the scene has no triangles");
                }
                // 三角形の無い段（形の無いノードだけの段）から後は持たない
                const auto emptyLevel = std::ranges::find_if(lodLevels, [](const MeshSourceData& lod) { return lod.m_indices.empty(); });
                if (emptyLevel != lodLevels.end()) {
                    ENGINE_LOG_WARN(std::format("The glTF file {} has a LOD level without triangles; it and the coarser levels are ignored.", m_path));
                    lodLevels.erase(emptyLevel, lodLevels.end());
                }
                m_result.m_lodLevels = std::move(lodLevels);
                // 骨の表を作るファイル（9m2）: 重み、一般の骨の表、targets があればモーフの表（頂点モーフ。モーフの表は骨の表と一緒に持つ）
                if (m_isSkeletal) {
                    mesh.m_skinWeights = std::move(m_skinWeights);
                    const bool hasVrmExpressions = m_vrmData.has_value() && !m_vrmData->m_blendShapeGroups.empty();
                    if (!m_morphNames.empty() || hasVrmExpressions) {
                        std::vector<ModelMorph> morphs;
                        std::vector<ModelVertexMorphOffset> offsets;
                        std::vector<ModelMaterialMorphOffset> materialOffsets;
                        std::vector<ModelGroupMorphChild> children;
                        std::vector<std::uint32_t> expressionOrder;
                        for (std::size_t i = 0; i < m_morphNames.size(); ++i) {
                            ModelMorph morph;
                            morph.m_name = m_morphNames[i];
                            morph.m_kind = ModelMorphKind::Vertex;
                            morph.m_firstElement = static_cast<std::uint32_t>(offsets.size());
                            morph.m_elementCount = static_cast<std::uint32_t>(m_morphOffsets[i].size());
                            offsets.insert(offsets.end(), m_morphOffsets[i].begin(), m_morphOffsets[i].end());
                            morphs.push_back(std::move(morph));
                        }
                        // VRM 0.x の表情（9m3 の ②）。表情の並びは表情のグループだけ（無ければ空で、当てる種類の全部）
                        if (hasVrmExpressions) {
                            AppendVrmExpressions(morphs, materialOffsets, children, expressionOrder);
                        }
                        mesh.m_morphs = std::make_shared<const ModelMorphs>(std::move(morphs), std::move(offsets), std::move(materialOffsets), std::move(children),
                            std::move(expressionOrder), static_cast<std::uint32_t>(mesh.m_vertices.size()), static_cast<std::uint32_t>(mesh.m_subMeshes.size()));
                    }
                    AssignHumanoidBones();
                    mesh.m_skeleton = std::make_shared<const ModelSkeleton>(std::move(m_bones), ModelSkeletonKind::General);
                }
                return true;
            }

            /// @brief 1 つの材質を読む（基本色、基本色のテクスチャ、alphaMode と alphaCutoff、両面、発光（係数とテクスチャ）、金属と粗さ（係数とテクスチャ）、
            ///        法線マップと強さ、遮蔽と強さ、拡張の KHR_materials_unlit と KHR_materials_emissive_strength。9e1b で PBR の欄を足した）。
            [[nodiscard]] bool TryReadMaterial(std::uint64_t materialIndex, GltfMaterialData& outMaterial) {
                const std::string location = std::format("materials[{}]", materialIndex);
                const JsonValue* material = FindArrayObject("materials", materialIndex);
                if (material == nullptr) {
                    return Fail(std::format("{} does not exist", location));
                }
                outMaterial.m_name = std::string(material->GetMemberString("name"));
                std::array<float, 4> baseColorFactor{ 1.0f, 1.0f, 1.0f, 1.0f };
                const JsonValue* pbr = material->Find("pbrMetallicRoughness");
                if (pbr != nullptr && pbr->Find("baseColorFactor") != nullptr && !TryGetNumbers(pbr->Find("baseColorFactor"), baseColorFactor)) {
                    return Fail(std::format("{}: baseColorFactor must be 4 numbers", location));
                }
                // RGB は線形の値なので、OBJ の Kd と同じく見た目の色（sRGB の値）に直す（Material の色の欄は見た目の色で持つ。FW12-COL-001）
                outMaterial.m_baseColor = Vector4(LinearToGamma(baseColorFactor[0]), LinearToGamma(baseColorFactor[1]), LinearToGamma(baseColorFactor[2]),
                    std::clamp(baseColorFactor[3], 0.0f, 1.0f));
                const std::string_view alphaMode = material->GetMemberString("alphaMode", "OPAQUE");
                if (alphaMode == "OPAQUE") {
                    outMaterial.m_alphaMode = GltfAlphaMode::Opaque;
                    outMaterial.m_baseColor.w = 1.0f; // OPAQUE は A を見ない（仕様どおり。A が 1 より小さいと、このフレームワークは混ぜて描くため）
                }
                else if (alphaMode == "MASK") {
                    outMaterial.m_alphaMode = GltfAlphaMode::Mask;
                }
                else if (alphaMode == "BLEND") {
                    outMaterial.m_alphaMode = GltfAlphaMode::Blend;
                }
                else {
                    return Fail(std::format("{}: alphaMode \"{}\" is not OPAQUE, MASK or BLEND", location, alphaMode));
                }
                // alphaCutoff は、書いてあるときだけ読む（無ければ GltfMaterialData の既定の 0.5）。仕様は 0 以上だけを決め、1 より大きいとどの画素も
                // 描かない。Material の閾値は 0〜1 なので、1 より大きければ閾値を 1 にし、MASK なら基本色の A を 0 にして同じ絵にする（FoldGltfMaskAlpha が、
                // A が閾値より小さい物を描かない形に畳む）。JSON の数は TryParseJson が有限の物だけを返すので、float にする前に範囲を見る（8f のレビューの直し）
                if (const JsonValue* cutoff = material->Find("alphaCutoff")) {
                    if (!cutoff->IsNumber()) {
                        return Fail(std::format("{}: alphaCutoff must be a number", location));
                    }
                    const double value = cutoff->GetNumber();
                    if (value > 1.0) {
                        outMaterial.m_alphaCutoff = 1.0f;
                        if (outMaterial.m_alphaMode == GltfAlphaMode::Mask) {
                            outMaterial.m_baseColor.w = 0.0f;
                        }
                    }
                    else {
                        outMaterial.m_alphaCutoff = static_cast<float>(std::max(value, 0.0));
                    }
                }
                outMaterial.m_isDoubleSided = material->GetMemberBool("doubleSided");
                // 材質の拡張（9e1b）: KHR_materials_unlit（光を当てない）と KHR_materials_emissive_strength（発光の強さ。0 以上の float に収まる数）
                if (const JsonValue* extensions = material->Find("extensions"); extensions != nullptr && extensions->IsObject()) {
                    // 拡張の値は仕様ではオブジェクト（KHR_materials_unlit は {}）。オブジェクトでない値（null や数）は、無い物として扱う（9e1b のレビューの直し）
                    const JsonValue* unlit = extensions->Find(kUnlitExtension);
                    outMaterial.m_isUnlit = unlit != nullptr && unlit->IsObject();
                    if (const JsonValue* emissiveStrength = extensions->Find(kEmissiveStrengthExtension);
                        emissiveStrength != nullptr && emissiveStrength->IsObject() && emissiveStrength->Find("emissiveStrength") != nullptr) {
                        if (!TryGetNumber(emissiveStrength->Find("emissiveStrength"), outMaterial.m_emissiveStrength) || outMaterial.m_emissiveStrength < 0.0f) {
                            return Fail(std::format("{}: {}.emissiveStrength must be a number of 0 or more", location, kEmissiveStrengthExtension));
                        }
                    }
                }
                std::array<float, 3> emissiveFactor{ 0.0f, 0.0f, 0.0f };
                if (material->Find("emissiveFactor") != nullptr && !TryGetNumbers(material->Find("emissiveFactor"), emissiveFactor)) {
                    return Fail(std::format("{}: emissiveFactor must be 3 numbers", location));
                }
                // PBR の発光の色は、見た目の色に直す（glTF の決まりの 0〜1。強さは m_emissiveStrength）。1 を超える成分（仕様の外）があれば、色を成分の最大で割って
                // 色合いを残し、その最大を強さに掛ける（積は同じ。9e1b のレビューの直し）。Lit の発光の強さは、成分の最大 × 強さ（基本色のまま光らせる。
                // float に収まらない積は Error）。発光のテクスチャのある材質を Lit で光らせないかは、シェーダーの分かる AssetManager が決める
                const float maxEmissive = std::max(0.0f, std::max({ emissiveFactor[0], emissiveFactor[1], emissiveFactor[2] }));
                const double litEmission = static_cast<double>(maxEmissive) * outMaterial.m_emissiveStrength;
                if (litEmission > static_cast<double>(std::numeric_limits<float>::max())) {
                    return Fail(std::format("{}: emissiveFactor times emissiveStrength is too large", location));
                }
                const float colorScale = maxEmissive > 1.0f ? 1.0f / maxEmissive : 1.0f;
                outMaterial.m_emissiveColor = Vector3(LinearToGamma(std::clamp(emissiveFactor[0] * colorScale, 0.0f, 1.0f)),
                    LinearToGamma(std::clamp(emissiveFactor[1] * colorScale, 0.0f, 1.0f)), LinearToGamma(std::clamp(emissiveFactor[2] * colorScale, 0.0f, 1.0f)));
                if (maxEmissive > 1.0f) {
                    outMaterial.m_emissiveStrength = static_cast<float>(litEmission);
                }
                outMaterial.m_emissionStrength = static_cast<float>(litEmission);
                // 金属と粗さ（無ければ glTF の既定の 1。0〜1 に収める）
                if (pbr != nullptr) {
                    for (const auto& [member, value] : { std::pair<std::string_view, float*>("metallicFactor", &outMaterial.m_metallic),
                             std::pair<std::string_view, float*>("roughnessFactor", &outMaterial.m_roughness) }) {
                        if (pbr->Find(member) != nullptr) {
                            if (!TryGetNumber(pbr->Find(member), *value)) {
                                return Fail(std::format("{}: {} must be a number", location, member));
                            }
                            *value = std::clamp(*value, 0.0f, 1.0f);
                        }
                    }
                }
                // テクスチャ（基本色、金属と粗さ、法線マップ、遮蔽、発光の順。埋め込みの画像は、この順に初めて出た物から並ぶ）
                if (pbr != nullptr && pbr->Find("baseColorTexture") != nullptr &&
                    !TryReadTextureInfo(*pbr->Find("baseColorTexture"), location, "baseColorTexture", "base color", outMaterial.m_baseColorTexturePath, outMaterial.m_baseColorImage)) {
                    return false;
                }
                // PBR のテクスチャは、書いてあったことを覚える（読めずに諦めた参照も。発光のテクスチャを読めなかった材質を光らせないため。9e1b のレビューの直し）
                if (const JsonValue* metallicRoughness = pbr != nullptr ? pbr->Find("metallicRoughnessTexture") : nullptr) {
                    outMaterial.m_metallicRoughnessTexture.m_isSpecified = true;
                    if (!TryReadTextureInfo(*metallicRoughness, location, "metallicRoughnessTexture", "metallic-roughness", outMaterial.m_metallicRoughnessTexture.m_path,
                            outMaterial.m_metallicRoughnessTexture.m_image)) {
                        return false;
                    }
                }
                if (const JsonValue* normal = material->Find("normalTexture")) {
                    outMaterial.m_normalTexture.m_isSpecified = true;
                    if (!TryReadTextureInfo(*normal, location, "normalTexture", "normal", outMaterial.m_normalTexture.m_path, outMaterial.m_normalTexture.m_image)) {
                        return false;
                    }
                    // scale は法線マップの XY に掛ける倍率（負の値も、凹凸を逆にする値として受ける）
                    if (normal->Find("scale") != nullptr && !TryGetNumber(normal->Find("scale"), outMaterial.m_normalScale)) {
                        return Fail(std::format("{}: normalTexture.scale must be a number", location));
                    }
                }
                if (const JsonValue* occlusion = material->Find("occlusionTexture")) {
                    outMaterial.m_occlusionTexture.m_isSpecified = true;
                    if (!TryReadTextureInfo(*occlusion, location, "occlusionTexture", "occlusion", outMaterial.m_occlusionTexture.m_path, outMaterial.m_occlusionTexture.m_image)) {
                        return false;
                    }
                    if (occlusion->Find("strength") != nullptr) {
                        if (!TryGetNumber(occlusion->Find("strength"), outMaterial.m_occlusionStrength)) {
                            return Fail(std::format("{}: occlusionTexture.strength must be a number", location));
                        }
                        outMaterial.m_occlusionStrength = std::clamp(outMaterial.m_occlusionStrength, 0.0f, 1.0f);
                    }
                }
                if (const JsonValue* emissive = material->Find("emissiveTexture")) {
                    outMaterial.m_emissiveTexture.m_isSpecified = true;
                    if (!TryReadTextureInfo(*emissive, location, "emissiveTexture", "emissive", outMaterial.m_emissiveTexture.m_path, outMaterial.m_emissiveTexture.m_image)) {
                        return false;
                    }
                }
                return true;
            }

            /// @brief 材質の 1 つのテクスチャ（textureInfo → textures → images）を読む（9e1b で、基本色だけの関数から広げた）。外のファイルはパスだけ、埋め込みは
            ///        バイトを写す。読めない画像は、そのテクスチャだけを諦める（Error を 1 つの画像につき 1 回足す）か、ファイルの誤りなら読むのをやめる。
            /// @param member   材質の JSON の欄の名前（Error の文に出す。例 "baseColorTexture"）
            /// @param usage    Warn の文に出す使い道（例 "base color"）
            /// @param outPath  外のファイルの画像のパス（glTF のフォルダからの相対）
            /// @param outImage 埋め込みの画像の位置（GltfModelData::m_images の位置）
            [[nodiscard]] bool TryReadTextureInfo(const JsonValue& textureInfo, std::string_view location, std::string_view member, std::string_view usage,
                std::filesystem::path& outPath, std::optional<std::uint32_t>& outImage) {
                std::uint64_t textureIndex = 0;
                if (!textureInfo.IsObject() || !TryGetUnsigned(textureInfo.Find("index"), textureIndex)) {
                    return Fail(std::format("{}: {}.index is wrong", location, member));
                }
                std::uint64_t texCoord = 0;
                if (textureInfo.Find("texCoord") != nullptr && !TryGetUnsigned(textureInfo.Find("texCoord"), texCoord)) {
                    return Fail(std::format("{}: {}.texCoord is wrong", location, member));
                }
                if (texCoord != 0) {
                    WarnOnce(m_hasWarnedTexCoord,
                        std::format("The glTF file {} ({}) uses TEXCOORD_{} for the {} texture, which is not supported. TEXCOORD_0 is used.", m_path, location, texCoord, usage));
                }
                return TryReadTextureIndex(textureIndex, location, outPath, outImage);
            }

            /// @brief VRM 0.x の MToon の材質の値を写す（9m3 の ④。materialProperties の同じ番号の材質の shader が "VRM/MToon" のときだけ。ほかは何もしない）。
            ///        0.x の拡張の無いファイルは、1.0 の MToon を読む（TryReadMToon1。9m8c）。
            [[nodiscard]] bool TryReadMToon(std::uint64_t materialIndex, GltfMaterialData& outMaterial) {
                // VRM 0.x の拡張の無いファイル（VRM 1.0 と、VRM でない glTF）は、材質の VRMC_materials_mtoon を読む（9m8c）
                if (m_vrm0 == nullptr) {
                    return TryReadMToon1(materialIndex, outMaterial);
                }
                if (!m_vrmData.has_value() || materialIndex >= m_vrmData->m_materialProperties.size()) {
                    return true;
                }
                const VrmMaterialProperties& properties = m_vrmData->m_materialProperties[materialIndex];
                if (properties.m_shader != "VRM/MToon") {
                    return true;
                }
                const std::string location = std::format("extensions.VRM.materialProperties[{}]", materialIndex);
                GltfMToonData mtoon;
                const auto vector4 = [&](std::string_view name, const Vector4& fallback) {
                    const std::array<float, 4> value = properties.GetVector(name, { fallback.x, fallback.y, fallback.z, fallback.w });
                    return Vector4(value[0], value[1], value[2], value[3]);
                };
                const auto vector3 = [&](std::string_view name, const Vector3& fallback) {
                    const Vector4 value = vector4(name, Vector4(fallback.x, fallback.y, fallback.z, 1.0f));
                    return Vector3(value.x, value.y, value.z);
                };
                const auto texture = [&](std::string_view name, GltfTextureRef& outTexture) {
                    const std::optional<std::uint32_t> index = properties.TryGetTexture(name);
                    if (!index.has_value()) {
                        return true;
                    }
                    outTexture.m_isSpecified = true;
                    return TryReadTextureIndex(*index, location, outTexture.m_path, outTexture.m_image);
                };
                mtoon.m_color = vector4("_Color", mtoon.m_color);
                mtoon.m_shadeColor = vector3("_ShadeColor", mtoon.m_shadeColor);
                mtoon.m_shadeShift = std::clamp(properties.GetFloat("_ShadeShift", mtoon.m_shadeShift), -1.0f, 1.0f);
                mtoon.m_shadeToony = std::clamp(properties.GetFloat("_ShadeToony", mtoon.m_shadeToony), 0.0f, 1.0f);
                mtoon.m_rimColor = vector3("_RimColor", mtoon.m_rimColor);
                mtoon.m_rimFresnelPower = std::max(properties.GetFloat("_RimFresnelPower", mtoon.m_rimFresnelPower), 0.0f);
                mtoon.m_emissionColor = vector3("_EmissionColor", mtoon.m_emissionColor);
                mtoon.m_normalScale = properties.GetFloat("_BumpScale", mtoon.m_normalScale);
                mtoon.m_outlineWidth = std::max(properties.GetFloat("_OutlineWidth", 0.0f), 0.0f);
                mtoon.m_outlineColor = vector4("_OutlineColor", mtoon.m_outlineColor);
                mtoon.m_outlineWidthMode = properties.HasKeyword("MTOON_OUTLINE_WIDTH_WORLD") ? GltfMToonOutlineWidthMode::World
                    : properties.HasKeyword("MTOON_OUTLINE_WIDTH_SCREEN")                     ? GltfMToonOutlineWidthMode::Screen
                                                                                              : GltfMToonOutlineWidthMode::None;
                mtoon.m_isDoubleSided = properties.GetFloat("_CullMode", 2.0f) == 0.0f;
                mtoon.m_indirectLightIntensity = std::clamp(properties.GetFloat("_IndirectLightIntensity", mtoon.m_indirectLightIntensity), 0.0f, 1.0f);
                mtoon.m_isOutlineColorMixed = properties.GetFloat("_OutlineColorMode", 0.0f) == 1.0f;
                mtoon.m_outlineLightingMix = std::clamp(properties.GetFloat("_OutlineLightingMix", mtoon.m_outlineLightingMix), 0.0f, 1.0f);
                if (!texture("_ShadeTexture", mtoon.m_shadeTexture)) {
                    return false;
                }
                if (!texture("_EmissionMap", mtoon.m_emissionTexture) || !texture("_BumpMap", mtoon.m_normalTexture) || !texture("_SphereAdd", mtoon.m_sphereAddTexture)) {
                    return false;
                }
                // 輪郭線の太さの絵は GPU に置かず、読むときに頂点の倍率へ焼く（この材質のほかの絵より前の位置に入らないように、MToon の絵の最後に読む。9m4）。
                // 輪郭線の無い材質は読まない。参照の誤りでは形全体を諦めず、「書いてあるが中身の無い参照」にして、焼くときの Warn に回す
                if (mtoon.m_outlineWidthMode != GltfMToonOutlineWidthMode::None && !texture("_OutlineWidthTexture", mtoon.m_outlineWidthTexture)) {
                    m_error.clear();
                    mtoon.m_outlineWidthTexture.m_path.clear();
                    mtoon.m_outlineWidthTexture.m_image.reset();
                }
                outMaterial.m_mtoon = mtoon;
                return true;
            }

            /// @brief VRM 1.0 の MToon（材質の extensions.VRMC_materials_mtoon）の値を、0.x と同じ GltfMToonData に写す（9m8c。拡張の無い材質は何もしない）。
            /// @note  色は glTF の線形の値なので、見た目の色に直す（FW12-COL-001）。基本色・発光・法線マップ・両面は、glTF の材質の欄（TryReadMaterial が読んだ物）を使う。
            ///        環境の光の向きの強さは 1 − giEqualizationFactor（MToon のシェーダーの lerp(上下の平均, 法線の向き, 強さ) と同じ形）。輪郭線の太さは 0.x と同じ単位
            ///        （world は m を cm に、screen は比を百分率に）にし、太さの絵は G を読む（BakeMToonOutlineWidthTextures）。読まない欄と型の違う欄は、名前を
            ///        覚えて Assemble の後に 1 行の Warn にまとめる。
            [[nodiscard]] bool TryReadMToon1(std::uint64_t materialIndex, GltfMaterialData& outMaterial) {
                const JsonValue* material = FindArrayObject("materials", materialIndex);
                const JsonValue* extensions = material != nullptr ? material->Find("extensions") : nullptr;
                const JsonValue* json = extensions != nullptr && extensions->IsObject() ? extensions->Find(kMToon1Extension) : nullptr;
                if (json == nullptr || !json->IsObject()) {
                    return true;
                }
                const std::string location = std::format("materials[{}].extensions.{}", materialIndex, kMToon1Extension);
                bool hasUnread = false;
                const auto markUnread = [&](std::string_view field) {
                    hasUnread = true;
                    if (std::ranges::find(m_unreadMToon1Fields, field) == m_unreadMToon1Fields.end()) {
                        m_unreadMToon1Fields.push_back(field);
                    }
                };
                // 型の違う値は既定の値にして、読まない欄に数える（読むのは止めない）
                const auto readNumber = [&](std::string_view field, float fallback) {
                    float value = fallback;
                    if (const JsonValue* member = json->Find(field); member != nullptr && !TryGetNumber(member, value)) {
                        markUnread(field);
                        value = fallback;
                    }
                    return value;
                };
                const auto readFactor3 = [&](std::string_view field, const std::array<float, 3>& fallback) {
                    std::array<float, 3> value = fallback;
                    if (const JsonValue* member = json->Find(field); member != nullptr && !TryGetNumbers(member, value)) {
                        markUnread(field);
                        value = fallback;
                    }
                    return value;
                };
                const auto readColor = [&](std::string_view field, const std::array<float, 3>& fallback) {
                    const std::array<float, 3> value = readFactor3(field, fallback);
                    return Vector3(LinearToGamma(std::max(value[0], 0.0f)), LinearToGamma(std::max(value[1], 0.0f)), LinearToGamma(std::max(value[2], 0.0f)));
                };
                const auto readTexture = [&](std::string_view field, std::string_view usage, GltfTextureRef& outTexture) {
                    const JsonValue* member = json->Find(field);
                    if (member == nullptr) {
                        return true;
                    }
                    outTexture.m_isSpecified = true;
                    return TryReadTextureInfo(*member, location, field, usage, outTexture.m_path, outTexture.m_image);
                };
                GltfMToonData mtoon;
                mtoon.m_isVrm1 = true;
                mtoon.m_color = outMaterial.m_baseColor;
                mtoon.m_shadeColor = readColor("shadeColorFactor", { 0.0f, 0.0f, 0.0f });
                mtoon.m_shadeShift = std::clamp(readNumber("shadingShiftFactor", 0.0f), -1.0f, 1.0f);
                mtoon.m_shadeToony = std::clamp(readNumber("shadingToonyFactor", 0.9f), 0.0f, 1.0f);
                mtoon.m_indirectLightIntensity = 1.0f - std::clamp(readNumber("giEqualizationFactor", 0.9f), 0.0f, 1.0f);
                mtoon.m_rimColor = readColor("parametricRimColorFactor", { 0.0f, 0.0f, 0.0f });
                mtoon.m_rimFresnelPower = std::max(readNumber("parametricRimFresnelPowerFactor", 5.0f), 0.0f);
                mtoon.m_emissionColor = outMaterial.m_emissiveColor;
                mtoon.m_emissionTexture = outMaterial.m_emissiveTexture;
                mtoon.m_normalTexture = outMaterial.m_normalTexture;
                mtoon.m_normalScale = outMaterial.m_normalScale;
                mtoon.m_isDoubleSided = outMaterial.m_isDoubleSided;
                const std::string_view outlineMode = json->GetMemberString("outlineWidthMode", "none");
                if (outlineMode == "worldCoordinates") {
                    mtoon.m_outlineWidthMode = GltfMToonOutlineWidthMode::World;
                }
                else if (outlineMode == "screenCoordinates") {
                    mtoon.m_outlineWidthMode = GltfMToonOutlineWidthMode::Screen;
                }
                else if (outlineMode != "none") {
                    markUnread("outlineWidthMode");
                }
                mtoon.m_outlineWidth = std::max(readNumber("outlineWidthFactor", 0.0f), 0.0f) * 100.0f; // m → cm、比 → 百分率（0.x と同じ単位）
                const Vector3 outlineColor = readColor("outlineColorFactor", { 0.0f, 0.0f, 0.0f });
                mtoon.m_outlineColor = Vector4(outlineColor.x, outlineColor.y, outlineColor.z, 1.0f);
                mtoon.m_isOutlineColorMixed = true;
                mtoon.m_outlineLightingMix = std::clamp(readNumber("outlineLightingMixFactor", 1.0f), 0.0f, 1.0f);
                // 読まない欄（リム・陰の境目の絵・UV の動き・深度を書く半透明・描く順は後に回した物。問 V6 (a)）
                if (json->Find("shadingShiftTexture") != nullptr) {
                    markUnread("shadingShiftTexture");
                }
                if (json->Find("rimMultiplyTexture") != nullptr) {
                    markUnread("rimMultiplyTexture");
                }
                if (readNumber("rimLightingMixFactor", 1.0f) != 1.0f) {
                    markUnread("rimLightingMixFactor");
                }
                if (readNumber("parametricRimLiftFactor", 0.0f) != 0.0f) {
                    markUnread("parametricRimLiftFactor");
                }
                if (json->Find("uvAnimationMaskTexture") != nullptr || readNumber("uvAnimationScrollXSpeedFactor", 0.0f) != 0.0f ||
                    readNumber("uvAnimationScrollYSpeedFactor", 0.0f) != 0.0f || readNumber("uvAnimationRotationSpeedFactor", 0.0f) != 0.0f) {
                    markUnread("uvAnimation");
                }
                if (json->GetMemberBool("transparentWithZWrite")) {
                    markUnread("transparentWithZWrite");
                }
                if (readNumber("renderQueueOffsetNumber", 0.0f) != 0.0f) {
                    markUnread("renderQueueOffsetNumber");
                }
                if (outMaterial.m_emissiveStrength != 1.0f) {
                    markUnread(kEmissiveStrengthExtension);
                }
                // 陰の色の絵とマットキャップ（加算）。マットキャップの係数は掛けない（黒なら絵を置かず、白でも黒でもなければ読まない欄に数える）
                if (!readTexture("shadeMultiplyTexture", "shade multiply", mtoon.m_shadeTexture)) {
                    return false;
                }
                const std::array<float, 3> matcapFactor = readFactor3("matcapFactor", { 1.0f, 1.0f, 1.0f });
                const bool isMatcapBlack = matcapFactor[0] <= 0.0f && matcapFactor[1] <= 0.0f && matcapFactor[2] <= 0.0f;
                const bool isMatcapWhite = matcapFactor[0] == 1.0f && matcapFactor[1] == 1.0f && matcapFactor[2] == 1.0f;
                if (!isMatcapBlack) {
                    if (!readTexture("matcapTexture", "matcap", mtoon.m_sphereAddTexture)) {
                        return false;
                    }
                    if (!isMatcapWhite && mtoon.m_sphereAddTexture.IsSpecified()) {
                        markUnread("matcapFactor");
                    }
                }
                // 輪郭線の太さの絵は、0.x と同じく MToon の絵の最後に読み、参照の誤りでは形全体を諦めない（焼くときの Warn に回す）
                if (mtoon.m_outlineWidthMode != GltfMToonOutlineWidthMode::None && !readTexture("outlineWidthMultiplyTexture", "outline width", mtoon.m_outlineWidthTexture)) {
                    m_error.clear();
                    mtoon.m_outlineWidthTexture.m_path.clear();
                    mtoon.m_outlineWidthTexture.m_image.reset();
                }
                if (hasUnread) {
                    ++m_unreadMToon1MaterialCount;
                }
                outMaterial.m_mtoon = mtoon;
                return true;
            }

            /// @brief textures の番号のテクスチャを読む（外のファイルのパスか、埋め込みの画像。TryReadTextureInfo と、MToon の textureProperties（9m3 の ④）が使う）。
            [[nodiscard]] bool TryReadTextureIndex(std::uint64_t textureIndex, std::string_view location, std::filesystem::path& outPath, std::optional<std::uint32_t>& outImage) {
                const JsonValue* texture = FindArrayObject("textures", textureIndex);
                if (texture == nullptr) {
                    return Fail(std::format("{}: textures[{}] does not exist", location, textureIndex));
                }
                std::uint64_t imageIndex = 0;
                if (!TryGetUnsigned(texture->Find("source"), imageIndex)) {
                    // 拡張だけの画像（KHR_texture_basisu など）は読まない。テクスチャ無しで描く
                    WarnOnce(m_hasWarnedTextureSource,
                        std::format("The glTF file {} ({}): textures[{}] has no source image that can be read. The material is drawn without the texture.", m_path, location, textureIndex));
                    return true;
                }
                const JsonValue* image = FindArrayObject("images", imageIndex);
                if (image == nullptr) {
                    return Fail(std::format("{}: images[{}] does not exist", location, imageIndex));
                }
                const std::string imageLocation = std::format("images[{}]", imageIndex);
                const auto imageIndex32 = static_cast<std::uint32_t>(imageIndex);
                // もう足した埋め込みの画像と、誤りを出した画像は、解き直さない（data: の URI の base64 を、使い道と材質の数だけ解かない。9e1b のレビューの直し）。
                // 外のファイルの画像は m_images に入らないので、ここを素通りする
                for (std::size_t i = 0; i < m_result.m_images.size(); ++i) {
                    if (m_result.m_images[i].m_imageIndex == imageIndex32) {
                        outImage = static_cast<std::uint32_t>(i);
                        return true;
                    }
                }
                if (std::ranges::find(m_failedImageIndices, imageIndex32) != m_failedImageIndices.end()) {
                    return true;
                }
                if (const JsonValue* uriValue = image->Find("uri")) {
                    const std::string_view uri = uriValue->GetString();
                    if (!uri.starts_with(kDataUriPrefix)) {
                        std::filesystem::path uriPath;
                        std::string reason;
                        if (!TryDecodeUriPath(uri, uriPath, reason)) {
                            // OBJ の map_Kd と同じく、その材質のテクスチャだけを諦める（Error を出す。形は読む）
                            AddImageError(imageIndex32, std::format("failed: the glTF file {} ({}): the uri \"{}\" cannot be used ({}). The material is drawn without the texture.", m_path, imageLocation, ToPrintable(uri), reason));
                            return true;
                        }
                        outPath = uriPath;
                        return true;
                    }
                    DataUri dataUri;
                    if (!TryDecodeDataUri(uri, imageLocation, dataUri)) {
                        return false;
                    }
                    outImage = TryAddEmbeddedImage(imageIndex32, imageLocation, dataUri.m_mimeType, dataUri.m_bytes);
                    return true;
                }
                std::uint64_t bufferViewIndex = 0;
                if (!TryGetUnsigned(image->Find("bufferView"), bufferViewIndex)) {
                    return Fail(std::format("{} has neither uri nor bufferView", imageLocation));
                }
                std::span<const std::uint8_t> bytes;
                std::size_t stride = 0;
                if (!TryGetBufferView(bufferViewIndex, imageLocation, bytes, stride)) {
                    return false;
                }
                outImage = TryAddEmbeddedImage(imageIndex32, imageLocation, image->GetMemberString("mimeType"), bytes);
                return true;
            }

            /// @brief 埋め込みの画像を足す（同じ images の番号は 1 回だけ。バイトは型を確かめてから写す）。PNG と JPEG だけで、ほかの型は、その材質の
            ///        テクスチャだけを諦める（Error を出す。形は読む。外のファイルの画像の uri の誤りと同じ扱い。8f のレビューの直し）。"image/jpg" は
            ///        "image/jpeg" として受ける（仕様の外だが書き出しの道具で見かける。WIC はバイトの中身で形を見分ける）。
            /// @return m_result.m_images の中の位置（型が読めなければ std::nullopt。Error は足してある）
            [[nodiscard]] std::optional<std::uint32_t> TryAddEmbeddedImage(std::uint32_t imageIndex, std::string_view location, std::string_view mimeType,
                std::span<const std::uint8_t> bytes) {
                for (std::size_t i = 0; i < m_result.m_images.size(); ++i) {
                    if (m_result.m_images[i].m_imageIndex == imageIndex) {
                        return static_cast<std::uint32_t>(i);
                    }
                }
                const std::string_view normalizedType = mimeType == "image/jpg" ? std::string_view("image/jpeg") : mimeType;
                if (normalizedType != "image/png" && normalizedType != "image/jpeg") {
                    AddImageError(imageIndex, std::format("failed: the glTF file {} ({}): the image type \"{}\" is not supported (only image/png and image/jpeg). "
                                                          "The material is drawn without the texture.",
                                                  m_path, location, ToPrintable(mimeType)));
                    return std::nullopt;
                }
                const auto position = static_cast<std::uint32_t>(m_result.m_images.size());
                m_result.m_images.push_back({ imageIndex, std::string(normalizedType), std::vector<std::uint8_t>(bytes.begin(), bytes.end()) });
                return position;
            }

            /// @brief 画像の誤りを、1 つの images の番号につき 1 回だけ足す（2 つの材質が同じ壊れた画像を指しても、同じ Error を 2 回出さない）。
            void AddImageError(std::uint32_t imageIndex, std::string message) {
                if (std::ranges::find(m_failedImageIndices, imageIndex) == m_failedImageIndices.end()) {
                    m_failedImageIndices.push_back(imageIndex);
                    m_nonFatalErrors.push_back(std::move(message));
                }
            }

            std::string m_path; ///< ログに出すファイルのパス（UTF-8）
            const GltfExternalFileReader& m_readExternalFile;
            JsonValue m_root;
            std::span<const std::uint8_t> m_glbBin; ///< .glb の BIN のチャンク（読む間だけ。元のバイトを指す）
            bool m_hasGlbBin = false;
            std::vector<std::span<const std::uint8_t>> m_buffers;  ///< buffers の中身（byteLength の長さ）
            std::vector<std::vector<std::uint8_t>> m_ownedBuffers; ///< data: の URI と外の .bin を解いた物（m_buffers が指す。数は先に取っておく）
            std::vector<bool> m_isNodeOnPath;                      ///< 辿っている途中のノード（木の輪を見つける）
            std::vector<bool> m_isNodeVisited;                     ///< 一度辿ったノード（親を 2 つ持つノードを見つける）
            std::vector<NodeLodRange> m_nodeLodRanges;             ///< 場面のノードごとの段の範囲（DOD-2a の ⑤）
            std::vector<std::vector<VertexPositionNormalTexture>> m_lodVertices; ///< 段 1 から順の頂点（読むときだけ。Assemble が段の形へ移す）
            std::uint32_t m_lodLevelCount = 1;                     ///< 段の数（約束の組が無ければ 1）
            std::uint32_t m_activeLodLevel = 0;                    ///< 読んでいる段
            bool m_hasWarnedSkinnedLod = false;                    ///< スキンのファイルの _LOD の Warn を出したか
            std::vector<MaterialGroup> m_groups;                   ///< 材質ごとのインデックス（最初に出た順）
            GltfModelData m_result;
            std::string m_error;                             ///< 最初の誤り（読むのをやめる）
            std::vector<std::string> m_nonFatalErrors;       ///< 読むのを続ける誤り（その材質のテクスチャを諦めた、など）
            std::vector<std::uint32_t> m_failedImageIndices; ///< 誤りを出した画像の images の番号（同じ Error を 2 回出さない）
            std::vector<std::string> m_warnings;
            std::vector<std::string> m_infos;        ///< Info に出す行（VRM の meta など。9m3）
            MirrorAxis m_mirrorAxis = MirrorAxis::X; ///< 左手系へ直すときに符号を変える軸（VRM 0.x は Z。9m3）
            const JsonValue* m_vrm0 = nullptr;       ///< VRM 0.x の拡張（m_root の中を指す。無いか、1.0 の拡張もあれば nullptr。9m3）
            const JsonValue* m_vrm1 = nullptr;       ///< VRM 1.0 の拡張（m_root の中を指す。無ければ nullptr。9m8a）
            bool m_hasBothVrmVersions = false;       ///< 0.x と 1.0 の両方の拡張があったか（1.0 を読み、Info に 1 行出す）
            std::optional<Vrm0Extension> m_vrmData;  ///< 読んだ VRM 0.x の拡張（PrepareVrm から ReadVrm まで。9m3 の ②）
            std::optional<VrmaExtension> m_vrma;     ///< 読んだ VRMA の拡張（モーションを読むときだけ。PrepareVrma。9m8d）
            std::vector<std::string_view> m_unreadMToon1Fields; ///< VRM 1.0 の MToon の読まない欄の名前（重ねない。9m8c）
            std::size_t m_unreadMToon1MaterialCount = 0;        ///< 読まない欄のある VRM 1.0 の MToon の材質の数
            bool m_hasWarnedTexCoord = false;
            bool m_hasWarnedTextureSource = false;
            // 骨の表を作るファイル（9m2）
            std::vector<SceneNode> m_sceneNodes;                                      ///< 場面の木（前順。親が先）
            std::vector<std::int32_t> m_sceneNodeOfNode;                              ///< glTF の nodes の番号 → m_sceneNodes の位置（場面の外は -1）
            std::vector<bool> m_isTrsAnimated;                                        ///< 場面のノードごとに、translation・rotation・scale の曲線の的か
            bool m_isSkeletal = false;                                                ///< 骨の表を作るファイルか
            std::unordered_map<std::int64_t, std::vector<std::int32_t>> m_skinJoints; ///< skins の番号 → joints の場面のノードの位置（使う skin だけ）
            std::vector<std::int64_t> m_usedSkins;                                    ///< 使う skin の番号（最初に使った順）
            std::vector<ModelBone> m_bones;                                           ///< 骨の表（場面の前順）
            std::vector<Matrix> m_boneRestWorlds;                                     ///< 骨ごとの、剛体にした休みのワールド（左手系）
            std::vector<float> m_boneScales;                                          ///< 骨ごとの、休みのワールドの一様な大きさ
            std::vector<VertexSkinWeights> m_skinWeights;                             ///< 頂点と同じ数と順の重み
            std::vector<std::string> m_morphNames;                                    ///< モーフの名前（(形のノード, targets の番号) の順）
            std::vector<std::vector<ModelVertexMorphOffset>> m_morphOffsets;          ///< モーフごとの差分
            std::vector<MotionSampledBoneTrack> m_boneTracks;                         ///< ReadAnimation の骨のトラック
            std::vector<MotionSampledMorphTrack> m_morphTracks;                       ///< ReadAnimation のモーフのトラック
            std::string m_animationName;                                              ///< ReadAnimation のアニメの名前
            std::size_t m_morphTargetValueCount = 0;                                  ///< 読んだ targets の POSITION の数（float。kMaxMorphTargetValues まで）
            float m_humanoidHipsHeight = 0.0f;                                        ///< ReadAnimation の骨の表の、休みの姿勢の hips の高さ（9m6）
            bool m_hasWarnedDefaultWeights = false;
            bool m_hasWarnedSkinWithoutWeights = false;
            bool m_hasWarnedNonUniformBoneScale = false;
            bool m_hasWarnedMirroredBone = false;
            bool m_hasWarnedBindScale = false;
            bool m_hasWarnedSkinsDisagree = false;
            bool m_hasWarnedSkinPair = false;
            bool m_hasWarnedUnweightedVertices = false;
            bool m_hasWarnedChannelOutsideScene = false;
            bool m_hasWarnedWeightsWithoutTargets = false;
            bool m_hasWarnedScaleCurves = false;
            bool m_hasWarnedNonFiniteKeys = false;
        };
    } // namespace

    std::optional<std::vector<std::filesystem::path>> TryCollectGltfExternalBufferPaths(std::string_view text) {
        const std::optional<JsonValue> root = TryParseJson(text);
        if (!root.has_value() || !root->IsObject()) {
            return std::nullopt;
        }
        std::vector<std::filesystem::path> paths;
        const JsonValue* buffers = root->Find("buffers");
        if (buffers == nullptr) {
            return paths;
        }
        if (!buffers->IsArray()) {
            return std::nullopt;
        }
        for (std::size_t i = 0; i < buffers->GetSize(); ++i) {
            const JsonValue* buffer = buffers->At(i);
            if (buffer == nullptr || !buffer->IsObject()) {
                return std::nullopt;
            }
            const std::string_view uri = buffer->GetMemberString("uri");
            if (uri.empty() || uri.starts_with(kDataUriPrefix)) {
                continue;
            }
            std::filesystem::path path;
            std::string reason;
            if (!GltfReader::TryDecodeUriPath(uri, path, reason)) {
                return std::nullopt;
            }
            paths.push_back(std::move(path));
        }
        return paths;
    }

    std::optional<GltfModelData> TryParseGltf(std::string_view bytes, const std::filesystem::path& sourcePath, const GltfExternalFileReader& readExternalFile) {
        GltfReader reader(sourcePath, readExternalFile);
        const bool isRead = reader.Read(bytes);
        for (const std::string& error : reader.GetNonFatalErrors()) {
            ENGINE_LOG_ERROR(error);
        }
        for (const std::string& warning : reader.GetWarnings()) {
            ENGINE_LOG_WARN(warning);
        }
        for (const std::string& info : reader.GetInfos()) {
            ENGINE_LOG_INFO(info);
        }
        if (!isRead) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the glTF file ({}: {}).", PathToUtf8(sourcePath), reader.GetError()));
            return std::nullopt;
        }
        return reader.TakeResult();
    }

    std::optional<MotionClip> TryParseGltfMotion(std::string_view bytes, const std::filesystem::path& sourcePath, const GltfExternalFileReader& readExternalFile) {
        GltfReader reader(sourcePath, readExternalFile);
        const bool isRead = reader.ReadMotion(bytes);
        for (const std::string& error : reader.GetNonFatalErrors()) {
            ENGINE_LOG_ERROR(error);
        }
        for (const std::string& warning : reader.GetWarnings()) {
            ENGINE_LOG_WARN(warning);
        }
        for (const std::string& info : reader.GetInfos()) {
            ENGINE_LOG_INFO(info);
        }
        if (!isRead) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the glTF file as a motion ({}: {}).", PathToUtf8(sourcePath), reader.GetError()));
            return std::nullopt;
        }
        std::string name = reader.GetAnimationName();
        return MotionClip::CreateSampled(sourcePath, std::move(name), reader.TakeBoneTracks(), reader.TakeMorphTracks(), reader.GetHumanoidHipsHeight());
    }
} // namespace Engine
