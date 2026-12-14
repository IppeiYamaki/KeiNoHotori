#include "Engine/Graphics/Resources/PmxParser.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <format>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "Engine/Graphics/Resources/MmdCoordinates.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        /// @brief 拡散色の A がこれ以上 1 未満なら、1 にする。
        /// @note  ほぼ不透明に見せたい材質を、深度を書かない透明のパスで描かないため（髪などが前後逆に重なり、輪郭線も消える）。
        constexpr float kNearlyOpaqueAlpha = 0.98f;

        /// @brief ファイルの先頭の 4 バイト。
        constexpr std::array<char, 4> kPmxSignature = { 'P', 'M', 'X', ' ' };

        /// @brief ヘッダの globals のうち読む数（文字コード、追加 UV の数、6 つの番号の大きさ）。9 番目からは読み飛ばす（仕様で増え得る）。
        constexpr std::size_t kPmxGlobalCount = 8;

        /// @brief globals の番号の大きさの名前（globals の 3 番目から 8 番目の順。Error に出す）。
        constexpr std::array<std::string_view, 6> kIndexSizeNames = { "vertex", "texture", "material", "bone", "morph", "rigid body" };

        /// @brief 追加 UV の数の上限。
        constexpr std::size_t kMaxAdditionalUvCount = 4;

        /// @brief ヘッダの後ろの文字列の数（モデルの名前、英語の名前、コメント、英語のコメント）。
        constexpr std::size_t kModelTextCount = 4;

        /// @brief 共有トゥーンの番号の上限（toon01〜toon10 を 0〜9 で指す）。
        constexpr std::uint8_t kMaxSharedToonIndex = 9;

        /// @brief 材質のフラグ（bit0 両面、bit4 エッジ、bit5〜7 は 2.1 の頂点の色、点、線）。
        constexpr std::uint8_t kMaterialFlagDoubleSided = 0x01;
        constexpr std::uint8_t kMaterialFlagEdge = 0x10;
        constexpr std::uint8_t kMaterialFlagUnsupportedDrawing = 0xE0;

        /// @brief 頂点の重みの種類（PMX の値。QDEF は 2.1 で足されたが、BDEF4 と同じ大きさなので版によらず BDEF4 として読む）。
        constexpr std::uint8_t kWeightBdef1 = 0;
        constexpr std::uint8_t kWeightBdef2 = 1;
        constexpr std::uint8_t kWeightBdef4 = 2;
        constexpr std::uint8_t kWeightSdef = 3;
        constexpr std::uint8_t kWeightQdef = 4;

        /// @brief 1 つの頂点の重みの枠の数（BDEF4 と QDEF の骨の数。VertexSkinWeights の枠の数）。
        constexpr std::size_t kWeightSlotCount = 4;

        /// @brief 骨の数の上限（重みの骨の番号を VertexSkinWeights の uint16 に入れるため。超えるファイルは骨無しで読む）。
        constexpr std::size_t kMaxPmxBoneCount = std::numeric_limits<std::uint16_t>::max();

        /// @brief 骨のフラグ（PMX の値。bit1 回転、bit3 表示、bit4 操作は使わない）。
        constexpr std::uint16_t kBoneFlagTailIsBone = 0x0001;         ///< bit0（骨の先を骨の番号で持つ。0 なら位置のずれ）
        constexpr std::uint16_t kBoneFlagTranslatable = 0x0004;       ///< bit2（移動できる）
        constexpr std::uint16_t kBoneFlagIk = 0x0020;                 ///< bit5（IK の欄がある）
        constexpr std::uint16_t kBoneFlagInheritLocal = 0x0080;       ///< bit7（ローカル付与）
        constexpr std::uint16_t kBoneFlagInheritRotation = 0x0100;    ///< bit8（回転の付与）
        constexpr std::uint16_t kBoneFlagInheritTranslation = 0x0200; ///< bit9（移動の付与）
        constexpr std::uint16_t kBoneFlagFixedAxis = 0x0400;          ///< bit10（固定軸の欄がある）
        constexpr std::uint16_t kBoneFlagLocalAxis = 0x0800;          ///< bit11（ローカル軸の欄がある）
        constexpr std::uint16_t kBoneFlagAfterPhysics = 0x1000;       ///< bit12（物理の後で変形する）
        constexpr std::uint16_t kBoneFlagExternalParent = 0x2000;     ///< bit13（外部親の欄がある）

        /// @brief モーフの種類の数（PMX 2.1 の 0〜10。11 以上は知らない種類で、要素の大きさが分からないので形の誤りにする）。
        constexpr std::size_t kMorphKindCount = 11;

        /// @brief モーフの種類の名前（Warn に出す。種類の番号の順）。
        constexpr std::array<std::string_view, kMorphKindCount> kMorphKindNames = {
            "group", "vertex", "bone", "UV", "additional UV 1", "additional UV 2", "additional UV 3", "additional UV 4", "material", "flip", "impulse"
        };

        /// @brief モーフのパネルの番号の上限（0 システム、1 眉、2 目、3 口、4 その他）。
        constexpr std::uint8_t kMaxMorphPanel = 4;

        /// @brief 材質モーフの演算（PMX の値。0 と 1 以外は形の誤り）。
        constexpr std::uint8_t kMaterialMorphMultiply = 0;
        constexpr std::uint8_t kMaterialMorphAdd = 1;

        /// @brief 表示枠の要素の種類（PMX の値。0 と 1 以外は形の誤り）。
        constexpr std::uint8_t kDisplayFrameElementBone = 0;
        constexpr std::uint8_t kDisplayFrameElementMorph = 1;

        /// @brief 剛体の形と演算の値の数（PMX の 0〜2。3 以上は知らない値で、球と「骨に付いて動く」にする。欄の大きさは変わらないので形の誤りにしない）。
        constexpr std::uint8_t kRigidBodyShapeCount = 3;
        constexpr std::uint8_t kRigidBodyModeCount = 3;

        /// @brief ジョイントの種類のうち、6DOF ばね（PMX の値。2.0 の唯一の種類）。ほかの種類（2.1 の 1〜5 と知らない値）も、欄の形が同じなので
        ///        6DOF ばねとして読む。
        constexpr std::uint8_t kJointTypeSpring6Dof = 0;

        /// @brief ジョイントの float3 の欄の数（位置、回転、移動の下限と上限、回転の下限と上限、移動と回転のばね）。
        constexpr std::size_t kJointVectorCount = 8;

        /// @brief 値の大きさ（バイト）。
        constexpr std::size_t kFloatSize = 4;
        constexpr std::size_t kInt32Size = 4;

        /// @brief 置き換え文字 U+FFFD（対になっていないサロゲートに使う）。
        constexpr wchar_t kReplacementCharacter = L'\xFFFD';

        static_assert(sizeof(float) == kFloatSize && sizeof(std::int32_t) == kInt32Size, "PMX stores 4-byte floats and integers.");
        static_assert(sizeof(wchar_t) == 2, "UTF-16 text is copied into std::wstring as it is (Windows).");

        // 座標の変換（位置と骨の休みの位置は ConvertMmdPosition、法線は ConvertMmdNormal、剛体とジョイントの向きと局所の軸の長さは
        // ConvertMmdFrameRotation と ConvertMmdFrameLength）は MmdCoordinates.h にある（VmdParser.cpp と共有する）

        /// @brief 番号の大きさ（globals の値）が 1、2、4 のどれかか。
        [[nodiscard]] constexpr bool IsValidIndexSize(std::uint8_t size) { return size == 1 || size == 2 || size == 4; }

        /// @brief UTF-16 の上位サロゲートか。
        [[nodiscard]] constexpr bool IsHighSurrogate(wchar_t character) { return character >= L'\xD800' && character <= L'\xDBFF'; }

        /// @brief UTF-16 の下位サロゲートか。
        [[nodiscard]] constexpr bool IsLowSurrogate(wchar_t character) { return character >= L'\xDC00' && character <= L'\xDFFF'; }

        /// @brief バイト列を前から読む読み手（終わりより先を読まない）。
        /// @note  最初の形の誤りの理由と位置だけを覚える。失敗した後の読みは位置を進めず、0 か空を返すので、
        ///        呼ぶ側は値を使う前（節や要素の区切り）に HasFailed を見る。1 回の呼び出しで読む値は 1 つ
        ///        （MSVC は引数を右から評価するので、1 つの式で 2 つ以上を読むと順が入れ替わる）。
        class PmxReader final {
        public:
            /// @param bytes ファイルの中身（読み手より長く生きるもの）
            explicit PmxReader(std::span<const std::byte> bytes) : m_bytes(bytes) {}

            PmxReader(const PmxReader&) = delete;
            PmxReader& operator=(const PmxReader&) = delete;

            /// @brief 形の誤りがあったか。
            [[nodiscard]] bool HasFailed() const { return m_hasFailed; }

            /// @brief 最初の形の誤りの理由（英語）。
            [[nodiscard]] const std::string& GetErrorReason() const { return m_errorReason; }

            /// @brief 最初の形の誤りの位置（誤りのある値の先頭のバイト）。
            [[nodiscard]] std::size_t GetErrorPosition() const { return m_errorPosition; }

            /// @brief 次に読むバイトの位置。
            [[nodiscard]] std::size_t GetPosition() const { return m_position; }

            /// @brief 形の誤りを覚える（最初の 1 つだけ。後の誤りは、最初の誤りでずれた所を読んだ結果なので覚えない）。
            /// @param position 誤りのある値の先頭のバイトの位置
            /// @param reason   理由（Error に出す。英語）
            void Fail(std::size_t position, std::string reason) {
                if (m_hasFailed) {
                    return;
                }
                m_hasFailed = true;
                m_errorPosition = position;
                m_errorReason = std::move(reason);
            }

            /// @brief size バイトを切り出し、その後ろへ進める。
            /// @return 残りが足りないか、先に失敗していれば空
            [[nodiscard]] std::span<const std::byte> ReadBytes(std::size_t size) {
                if (m_hasFailed) {
                    return {};
                }
                const std::size_t remainingSize = m_bytes.size() - m_position;
                if (size > remainingSize) {
                    Fail(m_position, std::format("unexpected end of file ({} bytes needed, {} left)", size, remainingSize));
                    return {};
                }
                const std::span<const std::byte> bytes = m_bytes.subspan(m_position, size);
                m_position += size;
                return bytes;
            }

            /// @brief size バイトを読み飛ばす。
            void Skip(std::size_t size) { static_cast<void>(ReadBytes(size)); }

            /// @brief 値を 1 つ読む（失敗なら 0）。
            [[nodiscard]] std::uint8_t ReadUint8() { return ReadValue<std::uint8_t>(); }
            [[nodiscard]] std::uint16_t ReadUint16() { return ReadValue<std::uint16_t>(); }
            [[nodiscard]] std::int32_t ReadInt32() { return ReadValue<std::int32_t>(); }
            [[nodiscard]] float ReadFloat() { return ReadValue<float>(); }

            /// @brief float を 2 つ読む（x、y の順）。
            [[nodiscard]] Vector2 ReadVector2() {
                Vector2 value;
                value.x = ReadFloat();
                value.y = ReadFloat();
                return value;
            }

            /// @brief float を 3 つ読む（x、y、z の順）。
            [[nodiscard]] Vector3 ReadVector3() {
                Vector3 value;
                value.x = ReadFloat();
                value.y = ReadFloat();
                value.z = ReadFloat();
                return value;
            }

            /// @brief float を 4 つ読む（x、y、z、w の順）。
            [[nodiscard]] Vector4 ReadVector4() {
                Vector4 value;
                value.x = ReadFloat();
                value.y = ReadFloat();
                value.z = ReadFloat();
                value.w = ReadFloat();
                return value;
            }

            /// @brief 符号付きの番号（テクスチャ、骨など。-1 は無し）を読む。
            /// @param indexSize 番号の大きさ（1、2、4 のどれか。1 バイトの 0xFF と 2 バイトの 0xFFFF は -1）
            [[nodiscard]] std::int32_t ReadSignedIndex(std::size_t indexSize) {
                if (indexSize == 1) {
                    return ReadValue<std::int8_t>();
                }
                if (indexSize == 2) {
                    return ReadValue<std::int16_t>();
                }
                return ReadValue<std::int32_t>();
            }

            /// @brief 頂点の番号を読む。
            /// @param indexSize 番号の大きさ（1、2、4 のどれか。1 / 2 バイトは符号なしで、255 と 65535 も頂点を指す。4 バイトは符号付き）
            [[nodiscard]] std::int64_t ReadVertexIndex(std::size_t indexSize) {
                if (indexSize == 1) {
                    return ReadValue<std::uint8_t>();
                }
                if (indexSize == 2) {
                    return ReadValue<std::uint16_t>();
                }
                return ReadValue<std::int32_t>();
            }

            /// @brief 要素の数（int32）を読み、負でないことと、1 つ minimumElementSize バイトとして残りのバイトで足りることを確かめる。
            /// @param minimumElementSize 1 つの要素の最小のバイト数（1 以上）
            /// @param countName          数えるものの名前（Error に出す。"vertex" など）
            /// @return 確かめた数（誤りなら 0）
            /// @note  壊れた数で大きく確保しないため、要素を確保する前に呼ぶ（64 ビットで掛けて比べる）。
            [[nodiscard]] std::size_t ReadCount(std::size_t minimumElementSize, std::string_view countName) {
                const std::size_t countPosition = m_position;
                const std::int32_t count = ReadInt32();
                if (m_hasFailed) {
                    return 0;
                }
                if (count < 0) {
                    Fail(countPosition, std::format("the {} count {} is negative", countName, count));
                    return 0;
                }
                const std::uint64_t neededSize = static_cast<std::uint64_t>(count) * minimumElementSize;
                const std::size_t remainingSize = m_bytes.size() - m_position;
                if (neededSize > remainingSize) {
                    Fail(countPosition, std::format("the {} count {} needs at least {} bytes, but only {} bytes are left", countName, count, neededSize, remainingSize));
                    return 0;
                }
                return static_cast<std::size_t>(count);
            }

            /// @brief 文字列（バイトの長さの int32 と、そのバイト列）を読む。
            /// @param isUtf16 true なら UTF-16LE（長さが奇数なら形の誤り）、false なら UTF-8
            /// @return 文字列のバイト列（誤りなら空）
            [[nodiscard]] std::span<const std::byte> ReadTextBytes(bool isUtf16) {
                const std::size_t lengthPosition = m_position;
                const std::size_t length = ReadCount(1, "text byte");
                if (isUtf16 && length % 2 != 0) {
                    Fail(lengthPosition, std::format("the UTF-16 text length {} is odd", length));
                    return {};
                }
                return ReadBytes(length);
            }

            /// @brief 文字列を読み飛ばす（長さは確かめる）。
            void SkipText(bool isUtf16) { static_cast<void>(ReadTextBytes(isUtf16)); }

        private:
            /// @brief リトルエンディアンの値を 1 つ読む（失敗なら 0）。
            template <class TValue>
            [[nodiscard]] TValue ReadValue() {
                TValue value{};
                const std::span<const std::byte> bytes = ReadBytes(sizeof(TValue));
                if (!bytes.empty()) {
                    std::memcpy(&value, bytes.data(), sizeof(TValue));
                }
                return value;
            }

            std::span<const std::byte> m_bytes;
            std::size_t m_position = 0;
            bool m_hasFailed = false;
            std::size_t m_errorPosition = 0;
            std::string m_errorReason;
        };

        /// @brief ヘッダの globals のうち、読むのに使うもの。
        struct PmxHeader final {
            bool m_isUtf16 = true;                ///< 文字コード（globals の 1 番目が 0 なら UTF-16LE、1 なら UTF-8）
            std::size_t m_additionalUvCount = 0;  ///< 追加 UV の数（0〜4）
            std::size_t m_vertexIndexSize = 1;    ///< 頂点の番号の大きさ（1、2、4）
            std::size_t m_textureIndexSize = 1;   ///< テクスチャの番号の大きさ（1、2、4）
            std::size_t m_boneIndexSize = 1;      ///< 骨の番号の大きさ（1、2、4。重み、骨の節、骨モーフ、表示枠で使う）
            std::size_t m_materialIndexSize = 1;  ///< 材質の番号の大きさ（1、2、4。材質モーフで使う）
            std::size_t m_morphIndexSize = 1;     ///< モーフの番号の大きさ（1、2、4。グループとフリップのモーフ、表示枠で使う）
            std::size_t m_rigidBodyIndexSize = 1; ///< 剛体の番号の大きさ（1、2、4。ジョイントと、インパルスのモーフを読み飛ばすのに使う）
        };

        /// @brief データの癖を直した数（原因ごとに、ファイルごとに 1 回の Warn に出す）。
        struct PmxWarningCounts final {
            std::size_t m_unpairedSurrogateTextCount = 0;         ///< 対になっていないサロゲートを U+FFFD にした文字列（材質の名前、テクスチャのパス、骨の名前、モーフの名前、剛体とジョイントの名前。
                                                                  ///< 骨の名前は骨の節が、モーフの名前はモーフの節が、剛体とジョイントの名前は剛体とジョイントの節が読めたときだけ TryParsePmx が足す）
            std::size_t m_invalidOutlineScaleVertexCount = 0;     ///< エッジ倍率が有限でないか負の頂点（0 にした）
            std::size_t m_nonFiniteColorMaterialCount = 0;        ///< 拡散色かエッジの色に有限でない値がある材質（0 にした）
            std::size_t m_invalidOutlineSizeMaterialCount = 0;    ///< エッジサイズが有限でないか負の材質（0 にした）
            std::size_t m_invalidSpecularMaterialCount = 0;       ///< 反射色に有限でない成分があるか、反射の強さが有限でないか負の材質（0 にした）
            std::size_t m_nearlyOpaqueMaterialCount = 0;          ///< 拡散色の A が 0.98 以上 1 未満の材質（1 にした）
            std::size_t m_unsupportedSphereModeMaterialCount = 0; ///< スフィアのモードが 3 以上の材質（None にした）
            std::size_t m_outOfRangeTextureIndexCount = 0;        ///< 範囲の外のテクスチャの番号（通常、スフィア、自前のトゥーン。無しにした）
            std::size_t m_unsupportedDrawingMaterialCount = 0;    ///< フラグの bit5〜7（頂点の色、点、線）がある材質（三角形で描く）
            std::size_t m_outOfRangeSharedToonMaterialCount = 0;  ///< 共有トゥーンの番号が 9 より大きい材質（無しにした）
        };

        /// @brief 重みと骨の癖を直した数（骨の節まで読めたときだけ、原因ごとにファイルごとに 1 回の Warn に出す。
        ///        骨の節が壊れていれば、重みと骨を持たないので出さない）。
        struct PmxSkinWarningCounts final {
            std::size_t m_sdefVertexCount = 0;                ///< SDEF の頂点（BDEF2 として持った）
            std::size_t m_qdefVertexCount = 0;                ///< QDEF の頂点（BDEF4 として持った）
            std::size_t m_invalidWeightVertexCount = 0;       ///< 負か有限でない重みがある頂点（0 にした）
            std::size_t m_weightOnNoBoneVertexCount = 0;      ///< 骨の番号 -1 に 0 でない重みがある頂点（0 にした）
            std::size_t m_zeroWeightVertexCount = 0;          ///< 重みが全部 0 の頂点（最初の枠の骨を 1 にした）
            std::size_t m_unpairedSurrogateBoneNameCount = 0; ///< 対になっていないサロゲートを U+FFFD にした骨の名前（PmxWarningCounts の数に足して出す）
            std::size_t m_selfParentBoneCount = 0;            ///< 親が自分自身の骨（根にした）
            std::size_t m_selfInheritBoneCount = 0;           ///< 付与の元が自分自身の骨（付与を無しにした）
            std::size_t m_missingInheritSourceBoneCount = 0;  ///< 付与のフラグがあって元が -1 の骨（付与を無しにした）
            std::size_t m_nonFiniteInheritRatioBoneCount = 0; ///< 付与の比が有限でない骨（0 にした）
            std::size_t m_inheritTranslationBoneCount = 0;    ///< 移動の付与の骨（持つが使わない）
            std::size_t m_inheritLocalBoneCount = 0;          ///< ローカル付与の骨（持つが使わない）
            std::size_t m_externalParentBoneCount = 0;        ///< 外部親の骨（使わない）
            std::size_t m_invalidIkBoneCount = 0;             ///< 回数か単位角が負か、単位角か角度の制限が有限でない IK の骨（その IK を解かない）
            std::size_t m_unusableIkLinkCount = 0;            ///< -1、IK の骨自身、前のリンクと重なる、ターゲットの先祖でない IK のリンク（使わない）
            std::size_t m_multiAxisIkLimitLinkCount = 0;      ///< 2 つ以上の軸に角度の制限がある、使う IK のリンク（制限なしとして解く）
            std::size_t m_reversedIkLimitLinkCount = 0;       ///< 下限が上限より大きい軸がある、使う IK のリンク（その軸の下限と上限を入れ替えた）
            std::size_t m_lateReferenceBoneCount = 0;         ///< 親か回転の付与の元が自分より後に計算される骨と、ターゲットかリンクが自分より後に計算される IK の骨（前のフレームの値を使う）
        };

        /// @brief モーフの癖を直した数（モーフの節が読めたときだけ、原因ごとにファイルごとに 1 回の Warn に出す。
        ///        モーフの節が壊れていれば、モーフを持たないので出さない）。
        struct PmxMorphWarningCounts final {
            std::size_t m_unpairedSurrogateMorphNameCount = 0;                   ///< 対になっていないサロゲートを U+FFFD にしたモーフの名前（PmxWarningCounts の数に足して出す）
            std::array<std::size_t, kMorphKindCount> m_unsupportedMorphCounts{}; ///< 当てない種類のモーフ（種類の番号ごと。名前と種類だけを持ち、要素は読み飛ばした）
            std::size_t m_unknownPanelMorphCount = 0;                            ///< パネルの番号が 4 より大きいモーフ（その他にした）
            std::size_t m_nonFiniteVertexOffsetCount = 0;                        ///< 有限でない成分がある頂点モーフの差分（その成分を 0 にした）
            std::size_t m_nonFiniteMaterialValueCount = 0;                       ///< 拡散色、エッジの色、エッジサイズに有限でない成分がある材質モーフの値（その成分を演算の単位元にした）
            std::size_t m_unusedMaterialFactorCount = 0;                         ///< テクスチャ、スフィア、トゥーンの係数が演算の単位元でない材質モーフの値（係数は使わない）
            std::size_t m_nonFiniteGroupWeightCount = 0;                         ///< 重みが有限でないグループの子（0 にした）
            std::size_t m_nestedGroupChildCount = 0;                             ///< グループのモーフを指すグループの子（入れ子と、グループ自身。使わない）
        };

        /// @brief 剛体とジョイントの癖を直した数（剛体とジョイントの節が読めたときだけ、原因ごとにファイルごとに 1 回の Warn に出す。
        ///        剛体とジョイントの節が壊れていれば、物理を持たないので出さない）。
        struct PmxPhysicsWarningCounts final {
            std::size_t m_unpairedSurrogateNameCount = 0; ///< 対になっていないサロゲートを U+FFFD にした剛体とジョイントの名前（PmxWarningCounts の数に足して出す）
            std::size_t m_unknownShapeBodyCount = 0;      ///< 形が 3 以上の剛体（球にした）
            std::size_t m_unknownModeBodyCount = 0;       ///< 演算が 3 以上の剛体（骨に付いて動く物にした）
            std::size_t m_outOfRangeGroupBodyCount = 0;   ///< グループが 15 より大きい剛体（どの剛体とも当たらない物にした）
            std::size_t m_nonFiniteBodyCount = 0;         ///< 位置、向き、形が使う大きさの成分、質量、減衰、反発、摩擦に有限でない値がある剛体
                                                          ///< （位置と向きは 0、大きさは下限、質量は 1、ほかは 0 にした）
            std::size_t m_smallSizeBodyCount = 0;         ///< 形が使う大きさの成分が下限（kMinRigidBodySize）より小さい剛体（下限にした）
            std::size_t m_masslessDynamicBodyCount = 0;   ///< 物理で動くが、質量が 0 以下の剛体（骨に付いて動く物にした）
            std::size_t m_sharedBoneDynamicBodyCount = 0; ///< 物理で動き、前の剛体と同じ骨に付く剛体（骨を動かさない。剛体は動く）
            std::size_t m_unusableJointCount = 0;         ///< 剛体が -1 か、A と B が同じジョイント（使わない）
            std::size_t m_otherTypeJointCount = 0;        ///< 種類が 0（6DOF ばね）でないジョイント（6DOF ばねとして読んだ）
            std::size_t m_nonFiniteJointCount = 0;        ///< 有限でない値があるジョイント（その成分を 0 にした）
        };

        /// @brief 読んだままの IK の欄（骨を全部読んだ後に、ResolveBoneIk が直して ModelBone::m_ik にする）。
        struct PmxIkData final {
            std::size_t m_boneIndex = 0;      ///< IK の骨の番号
            std::int32_t m_targetIndex = -1;  ///< ターゲット（番号の範囲は確かめてある。-1 もある）
            std::int32_t m_loopCount = 0;     ///< 回数（負もある）
            float m_unitAngle = 0.0f;         ///< 単位角（ラジアン。負と有限でない値もある）
            std::vector<ModelIkLink> m_links; ///< リンク（PMX の順。番号の範囲は確かめてある。-1 と重なりもある。制限はこのフレームワークの軸に直したもので、有限でない値もある）
        };

        /// @brief 重みの骨の番号のうち、骨の節を読んだ後で範囲を確かめるもの（頂点を読むときに覚える）。
        struct PmxWeightBoneRecord final {
            std::int32_t m_boneIndex = 0;  ///< 骨の番号
            std::size_t m_vertexIndex = 0; ///< 頂点の番号
            std::size_t m_position = 0;    ///< 番号の先頭のバイトの位置
        };

        /// @brief TryParsePmx が読みながら組み立てるもの（節ごとの読む関数が共有する）。
        struct PmxParseState final {
            PmxHeader m_header;                                           ///< ヘッダ（TryReadHeader が入れる）
            PmxModelData m_data;                                          ///< 組み立てた形、材質、重み（骨の表は TryParsePmx が最後に入れる）
            PmxWarningCounts m_warnings;                                  ///< データの癖を直した数
            PmxSkinWarningCounts m_skinWarnings;                          ///< 重みと骨の癖を直した数
            std::vector<std::size_t> m_invalidUtf8TextureIndices;         ///< 正しい UTF-8 でないテクスチャのパスの番号（Error に出す）
            std::optional<PmxWeightBoneRecord> m_firstNegativeWeightBone; ///< 最初に出た、-1 より小さい重みの骨の番号
            std::optional<PmxWeightBoneRecord> m_largestWeightBone;       ///< いちばん大きい重みの骨の番号（最初に出た所）
            std::vector<ModelBone> m_bones;                               ///< 読んだ骨（TryReadBones が入れる）
            PmxMorphWarningCounts m_morphWarnings;                        ///< モーフの癖を直した数
            std::vector<ModelMorph> m_morphs;                             ///< 読んだモーフ（TryReadMorphs が入れる）
            std::vector<ModelVertexMorphOffset> m_vertexMorphOffsets;     ///< 頂点モーフの差分（モーフの順に続けて並べる）
            std::vector<ModelMaterialMorphOffset> m_materialMorphOffsets; ///< 材質モーフの値（同じ）
            std::vector<ModelGroupMorphChild> m_groupMorphChildren;       ///< グループモーフの子（同じ。グループを指す子は、モーフを全部読んだ後に除く）
            std::vector<std::uint32_t> m_expressionOrder;                 ///< 表情の並び（TryReadDisplayFrames が、表示枠を全部読めたときだけ入れる）
            PmxPhysicsWarningCounts m_physicsWarnings;                    ///< 剛体とジョイントの癖を直した数
            std::vector<ModelRigidBody> m_rigidBodies;                    ///< 読んだ剛体（TryReadRigidBodies が入れる。PMX の番号の順）
            std::vector<ModelPhysicsJoint> m_physicsJoints;               ///< 使うジョイント（TryReadJoints が入れる。PMX の順）
        };

        /// @brief UTF-16LE のバイト列を文字列にし、対になっていないサロゲートを U+FFFD にする。
        /// @param bytes             長さが偶数のバイト列
        /// @param replacedTextCount 置き換えた文字列を数える所
        [[nodiscard]] std::wstring DecodeUtf16(std::span<const std::byte> bytes, std::size_t& replacedTextCount) {
            if (bytes.empty()) {
                return std::wstring();
            }
            std::wstring text(bytes.size() / sizeof(wchar_t), L'\0');
            std::memcpy(text.data(), bytes.data(), text.size() * sizeof(wchar_t));
            bool hasReplaced = false;
            for (std::size_t i = 0; i < text.size(); ++i) {
                if (IsHighSurrogate(text[i]) && i + 1 < text.size() && IsLowSurrogate(text[i + 1])) {
                    ++i; // 対になったサロゲートは 2 つで 1 文字
                    continue;
                }
                if (IsHighSurrogate(text[i]) || IsLowSurrogate(text[i])) {
                    text[i] = kReplacementCharacter;
                    hasReplaced = true;
                }
            }
            if (hasReplaced) {
                ++replacedTextCount;
            }
            return text;
        }

        /// @brief 名前の文字列を UTF-8 にする（UTF-16 は WideToUtf8 で変換し、UTF-8 はバイトのまま。OBJ の名前と同じ）。
        /// @param isUtf16           ファイルの文字コードが UTF-16LE か
        /// @param replacedTextCount 対になっていないサロゲートを置き換えた文字列を数える所
        [[nodiscard]] std::string DecodeName(std::span<const std::byte> bytes, bool isUtf16, std::size_t& replacedTextCount) {
            if (isUtf16) {
                return WideToUtf8(DecodeUtf16(bytes, replacedTextCount));
            }
            return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        }

        /// @brief 色の成分に、有限でない値（NaN、無限大）があるか。
        [[nodiscard]] bool HasNonFiniteComponent(const Vector4& color) {
            return !std::isfinite(color.x) || !std::isfinite(color.y) || !std::isfinite(color.z) || !std::isfinite(color.w);
        }

        /// @brief 3 つの成分に、有限でない値（NaN、無限大）があるか。
        [[nodiscard]] bool HasNonFiniteComponent(const Vector3& value) { return !std::isfinite(value.x) || !std::isfinite(value.y) || !std::isfinite(value.z); }

        /// @brief 色の 1 つの成分を 0〜1 に収める（有限でない値は 0）。
        [[nodiscard]] float ClampColorComponent(float value) { return std::isfinite(value) ? std::clamp(value, 0.0f, 1.0f) : 0.0f; }

        /// @brief 色の成分を 0〜1 に収める（有限でない値は 0）。
        [[nodiscard]] Vector4 ClampColor(const Vector4& color) {
            return { ClampColorComponent(color.x), ClampColorComponent(color.y), ClampColorComponent(color.z), ClampColorComponent(color.w) };
        }

        /// @brief テクスチャの番号を確かめる（-1 は無し。範囲の外も無しにして数える）。
        /// @param index        読んだ番号
        /// @param textureCount テクスチャの表の数
        /// @param warnings     範囲の外の番号を数える所
        [[nodiscard]] std::int32_t ResolveTextureIndex(std::int32_t index, std::size_t textureCount, PmxWarningCounts& warnings) {
            if (index == -1) {
                return -1;
            }
            if (index < 0 || static_cast<std::size_t>(index) >= textureCount) {
                ++warnings.m_outOfRangeTextureIndexCount;
                return -1;
            }
            return index;
        }

        /// @brief 重みの種類ごとの、読む骨の番号の数（BDEF1 は 1、BDEF2 と SDEF は 2、BDEF4 と QDEF は 4）。
        /// @return 知らない種類なら std::nullopt
        [[nodiscard]] std::optional<std::size_t> TryGetWeightBoneCount(std::uint8_t weightType) {
            switch (weightType) {
            case kWeightBdef1:
                return 1;
            case kWeightBdef2:
            case kWeightSdef:
                return 2;
            case kWeightBdef4:
            case kWeightQdef:
                return kWeightSlotCount;
            default:
                return std::nullopt;
            }
        }

        /// @brief 重みの骨の番号を覚える（範囲は、骨の数が分かる骨の節の後で確かめる。最初の -1 より小さい番号と、いちばん大きい番号）。
        void RecordWeightBone(PmxParseState& state, std::int32_t boneIndex, std::size_t vertexIndex, std::size_t position) {
            const PmxWeightBoneRecord record{ boneIndex, vertexIndex, position };
            if (boneIndex < -1 && !state.m_firstNegativeWeightBone) {
                state.m_firstNegativeWeightBone = record;
            }
            if (!state.m_largestWeightBone || boneIndex > state.m_largestWeightBone->m_boneIndex) {
                state.m_largestWeightBone = record;
            }
        }

        /// @brief 読んだ骨の番号と重みを VertexSkinWeights にし、データの癖を直して数える。
        /// @param boneIndices 骨の番号（-1 は無し。使わない枠は 0）
        /// @param weights     重み（使わない枠は 0）
        /// @note  負か有限でない重みは 0、番号 -1 は骨 0 で重み 0（重みが 0 でなければ数える）、全部が 0 なら最初の枠を 1 にする。
        ///        番号の範囲は骨の節の後で確かめる（uint16 に入らない番号は 0 にしておく。そのときは骨の節の Error で、重みを持たない）。
        [[nodiscard]] VertexSkinWeights MakeSkinWeights(const std::array<std::int32_t, kWeightSlotCount>& boneIndices, const std::array<float, kWeightSlotCount>& weights,
            PmxSkinWarningCounts& warnings) {
            VertexSkinWeights skinWeights;
            bool hasInvalidWeight = false;
            bool hasWeightOnNoBone = false;
            bool hasNonzeroWeight = false;
            for (std::size_t slot = 0; slot < kWeightSlotCount; ++slot) {
                float weight = weights[slot];
                if (!std::isfinite(weight) || weight < 0.0f) {
                    weight = 0.0f;
                    hasInvalidWeight = true;
                }
                std::int32_t boneIndex = boneIndices[slot];
                if (boneIndex == -1) {
                    if (weight != 0.0f) {
                        weight = 0.0f;
                        hasWeightOnNoBone = true;
                    }
                    boneIndex = 0;
                }
                const bool isStorable = boneIndex >= 0 && static_cast<std::size_t>(boneIndex) <= kMaxPmxBoneCount;
                skinWeights.m_boneIndices[slot] = isStorable ? static_cast<std::uint16_t>(boneIndex) : std::uint16_t{ 0 };
                skinWeights.m_weights[slot] = weight;
                hasNonzeroWeight = hasNonzeroWeight || weight != 0.0f;
            }
            if (hasInvalidWeight) {
                ++warnings.m_invalidWeightVertexCount;
            }
            if (hasWeightOnNoBone) {
                ++warnings.m_weightOnNoBoneVertexCount;
            }
            if (!hasNonzeroWeight) {
                skinWeights.m_weights[0] = 1.0f;
                ++warnings.m_zeroWeightVertexCount;
            }
            return skinWeights;
        }

        /// @brief 1 つの頂点の重み（種類と、その後ろ）を読む。SDEF は BDEF2 として（C、R0、R1 は読み飛ばす）、QDEF は BDEF4 として持つ。
        /// @param vertexIndex 頂点の番号（Error に出す）
        /// @return 形の誤り（知らない種類、ファイルの終わり）なら std::nullopt
        [[nodiscard]] std::optional<VertexSkinWeights> TryReadVertexWeights(PmxReader& reader, PmxParseState& state, std::size_t vertexIndex) {
            const std::size_t boneIndexSize = state.m_header.m_boneIndexSize;
            const std::size_t weightTypePosition = reader.GetPosition();
            const std::uint8_t weightType = reader.ReadUint8();
            if (reader.HasFailed()) {
                return std::nullopt;
            }
            const std::optional<std::size_t> boneCount = TryGetWeightBoneCount(weightType);
            if (!boneCount) {
                reader.Fail(weightTypePosition, std::format("vertex {} has an unknown weight type {}", vertexIndex, weightType));
                return std::nullopt;
            }
            std::array<std::int32_t, kWeightSlotCount> boneIndices{};
            for (std::size_t slot = 0; slot < *boneCount; ++slot) {
                const std::size_t indexPosition = reader.GetPosition();
                boneIndices[slot] = reader.ReadSignedIndex(boneIndexSize);
                RecordWeightBone(state, boneIndices[slot], vertexIndex, indexPosition);
            }
            std::array<float, kWeightSlotCount> weights{};
            if (weightType == kWeightBdef1) {
                weights[0] = 1.0f;
            }
            else if (*boneCount == 2) {
                // BDEF2 と SDEF は 1 つ目の骨の重みだけを持つ（2 つ目は 1 - w）
                weights[0] = reader.ReadFloat();
                weights[1] = 1.0f - weights[0];
            }
            else {
                for (float& weight : weights) {
                    weight = reader.ReadFloat();
                }
            }
            if (weightType == kWeightSdef) {
                reader.Skip(kFloatSize * 3 * 3); // C、R0、R1
                ++state.m_skinWarnings.m_sdefVertexCount;
            }
            else if (weightType == kWeightQdef) {
                ++state.m_skinWarnings.m_qdefVertexCount;
            }
            if (reader.HasFailed()) {
                return std::nullopt;
            }
            return MakeSkinWeights(boneIndices, weights, state.m_skinWarnings);
        }

        /// @brief ヘッダ（"PMX "、版、globals、モデルの名前とコメント）を読む。名前とコメントは長さを確かめて読み飛ばす。
        [[nodiscard]] bool TryReadHeader(PmxReader& reader, PmxParseState& state) {
            const std::span<const std::byte> signature = reader.ReadBytes(kPmxSignature.size());
            if (reader.HasFailed()) {
                return false;
            }
            if (std::memcmp(signature.data(), kPmxSignature.data(), kPmxSignature.size()) != 0) {
                reader.Fail(0, "the file does not start with \"PMX \"");
                return false;
            }
            const std::size_t versionPosition = reader.GetPosition();
            const float version = reader.ReadFloat();
            if (reader.HasFailed()) {
                return false;
            }
            if (version != 2.0f && version != 2.1f) {
                reader.Fail(versionPosition, std::format("PMX version {} is not supported (2.0 and 2.1 can be read)", version));
                return false;
            }
            const std::size_t globalCountPosition = reader.GetPosition();
            const std::uint8_t globalCount = reader.ReadUint8();
            if (reader.HasFailed()) {
                return false;
            }
            if (globalCount < kPmxGlobalCount) {
                reader.Fail(globalCountPosition, std::format("the header has {} globals ({} or more are needed)", globalCount, kPmxGlobalCount));
                return false;
            }
            const std::size_t globalsPosition = reader.GetPosition();
            std::array<std::uint8_t, kPmxGlobalCount> globals{};
            for (std::uint8_t& global : globals) {
                global = reader.ReadUint8();
            }
            reader.Skip(globalCount - kPmxGlobalCount);
            if (reader.HasFailed()) {
                return false;
            }
            if (globals[0] > 1) {
                reader.Fail(globalsPosition, std::format("text encoding {} is not 0 (UTF-16LE) or 1 (UTF-8)", globals[0]));
                return false;
            }
            if (globals[1] > kMaxAdditionalUvCount) {
                reader.Fail(globalsPosition + 1, std::format("the additional UV count {} is more than {}", globals[1], kMaxAdditionalUvCount));
                return false;
            }
            for (std::size_t i = 0; i < kIndexSizeNames.size(); ++i) {
                const std::uint8_t indexSize = globals[2 + i];
                if (!IsValidIndexSize(indexSize)) {
                    reader.Fail(globalsPosition + 2 + i, std::format("the {} index size {} is not 1, 2 or 4", kIndexSizeNames[i], indexSize));
                    return false;
                }
            }
            PmxHeader& header = state.m_header;
            header.m_isUtf16 = globals[0] == 0;
            header.m_additionalUvCount = globals[1];
            header.m_vertexIndexSize = globals[2];
            header.m_textureIndexSize = globals[3];
            header.m_materialIndexSize = globals[4];
            header.m_boneIndexSize = globals[5];
            header.m_morphIndexSize = globals[6];
            header.m_rigidBodyIndexSize = globals[7];
            for (std::size_t i = 0; i < kModelTextCount; ++i) {
                reader.SkipText(header.m_isUtf16);
            }
            return !reader.HasFailed();
        }

        /// @brief 頂点を読み、位置と法線をこのフレームワークの座標に直す。追加 UV は読み飛ばし、重みとエッジ倍率は残す。
        [[nodiscard]] bool TryReadVertices(PmxReader& reader, PmxParseState& state) {
            const PmxHeader& header = state.m_header;
            PmxModelData& data = state.m_data;
            const std::size_t additionalUvSize = header.m_additionalUvCount * kFloatSize * 4;
            // 位置、法線、UV、追加 UV、重みの種類、いちばん小さい重み（BDEF1 の骨の番号 1 つ）、エッジ倍率
            const std::size_t minimumVertexSize = kFloatSize * (3 + 3 + 2) + additionalUvSize + 1 + header.m_boneIndexSize + kFloatSize;
            const std::size_t countPosition = reader.GetPosition();
            const std::size_t vertexCount = reader.ReadCount(minimumVertexSize, "vertex");
            if (reader.HasFailed()) {
                return false;
            }
            if (vertexCount == 0) {
                reader.Fail(countPosition, "the file has no vertices");
                return false;
            }
            data.m_vertices.reserve(vertexCount);
            data.m_outlineScales.reserve(vertexCount);
            data.m_skinWeights.reserve(vertexCount);
            for (std::size_t i = 0; i < vertexCount; ++i) {
                VertexPositionNormalTexture vertex;
                vertex.m_position = ConvertMmdPosition(reader.ReadVector3());
                vertex.m_normal = ConvertMmdNormal(reader.ReadVector3());
                vertex.m_texCoord = reader.ReadVector2();
                reader.Skip(additionalUvSize);
                const std::optional<VertexSkinWeights> skinWeights = TryReadVertexWeights(reader, state, i);
                if (!skinWeights) {
                    return false;
                }
                float outlineScale = reader.ReadFloat();
                if (reader.HasFailed()) {
                    return false;
                }
                if (!std::isfinite(outlineScale) || outlineScale < 0.0f) {
                    outlineScale = 0.0f;
                    ++state.m_warnings.m_invalidOutlineScaleVertexCount;
                }
                data.m_vertices.push_back(vertex);
                data.m_outlineScales.push_back(outlineScale);
                data.m_skinWeights.push_back(*skinWeights);
            }
            return true;
        }

        /// @brief 面（三角形のリストの頂点の番号）を読む。三角形の順はそのまま。
        [[nodiscard]] bool TryReadFaces(PmxReader& reader, PmxParseState& state) {
            const std::size_t indexSize = state.m_header.m_vertexIndexSize;
            PmxModelData& data = state.m_data;
            const std::size_t countPosition = reader.GetPosition();
            const std::size_t indexCount = reader.ReadCount(indexSize, "face index");
            if (reader.HasFailed()) {
                return false;
            }
            if (indexCount == 0) {
                reader.Fail(countPosition, "the file has no faces");
                return false;
            }
            if (indexCount % 3 != 0) {
                reader.Fail(countPosition, std::format("the face index count {} is not a multiple of 3", indexCount));
                return false;
            }
            const auto vertexCount = static_cast<std::int64_t>(data.m_vertices.size());
            data.m_indices.reserve(indexCount);
            for (std::size_t i = 0; i < indexCount; ++i) {
                const std::size_t indexPosition = reader.GetPosition();
                const std::int64_t index = reader.ReadVertexIndex(indexSize);
                if (reader.HasFailed()) {
                    return false;
                }
                if (index < 0 || index >= vertexCount) {
                    reader.Fail(indexPosition, std::format("face index {} is out of range ({} vertices)", index, vertexCount));
                    return false;
                }
                data.m_indices.push_back(static_cast<std::uint32_t>(index));
            }
            return true;
        }

        /// @brief テクスチャの表（パス）を読む。UTF-16 のパスは変換せずに path にし、UTF-8 のパスは TryUtf8ToPath で読む。
        [[nodiscard]] bool TryReadTextures(PmxReader& reader, PmxParseState& state) {
            PmxModelData& data = state.m_data;
            PmxWarningCounts& warnings = state.m_warnings;
            const bool isUtf16 = state.m_header.m_isUtf16;
            const std::size_t textureCount = reader.ReadCount(kInt32Size, "texture");
            if (reader.HasFailed()) {
                return false;
            }
            data.m_texturePaths.reserve(textureCount);
            for (std::size_t i = 0; i < textureCount; ++i) {
                const std::span<const std::byte> text = reader.ReadTextBytes(isUtf16);
                if (reader.HasFailed()) {
                    return false;
                }
                if (isUtf16) {
                    data.m_texturePaths.emplace_back(DecodeUtf16(text, warnings.m_unpairedSurrogateTextCount));
                    continue;
                }
                // 正しくない UTF-8 のパスは、そのテクスチャだけを無しにする（.mtl の map_Kd と同じ扱い）
                const std::optional<std::filesystem::path> path = TryUtf8ToPath(std::string_view(reinterpret_cast<const char*>(text.data()), text.size()));
                if (!path) {
                    state.m_invalidUtf8TextureIndices.push_back(i);
                }
                data.m_texturePaths.push_back(path.value_or(std::filesystem::path()));
            }
            return true;
        }

        /// @brief 材質を読み、描くのに使う値を直して持つ。サブメッシュは材質の順に、面の数を順に足した範囲にする。
        /// @note  環境色、英語の名前、メモは読み飛ばす。反射色は 0〜1 に収め（有限でない成分は 0）、反射の強さは有限でないか負なら 0 にする。
        [[nodiscard]] bool TryReadMaterials(PmxReader& reader, PmxParseState& state) {
            const PmxHeader& header = state.m_header;
            PmxModelData& data = state.m_data;
            PmxWarningCounts& warnings = state.m_warnings;
            const std::size_t textureIndexSize = header.m_textureIndexSize;
            const std::size_t textureCount = data.m_texturePaths.size();
            const std::size_t totalIndexCount = data.m_indices.size();
            // 名前 2 つの長さ、拡散色、反射色、反射の強さ、環境色、フラグ、エッジの色、エッジサイズ、通常とスフィアの番号、スフィアのモード、
            // 共有トゥーンの印、トゥーン（共有なら 1 バイト）、メモの長さ、面の数
            const std::size_t minimumMaterialSize =
                kInt32Size * 2 + kFloatSize * (4 + 3 + 1 + 3) + 1 + kFloatSize * (4 + 1) + textureIndexSize * 2 + 1 + 1 + 1 + kInt32Size * 2;
            const std::size_t countPosition = reader.GetPosition();
            const std::size_t materialCount = reader.ReadCount(minimumMaterialSize, "material");
            if (reader.HasFailed()) {
                return false;
            }
            if (materialCount == 0) {
                reader.Fail(countPosition, "the file has no materials");
                return false;
            }
            data.m_subMeshes.reserve(materialCount);
            data.m_materials.reserve(materialCount);
            std::size_t indexSum = 0;
            for (std::size_t i = 0; i < materialCount; ++i) {
                const std::span<const std::byte> nameText = reader.ReadTextBytes(header.m_isUtf16);
                reader.SkipText(header.m_isUtf16); // 英語の名前
                const Vector4 diffuse = reader.ReadVector4();
                const Vector3 specular = reader.ReadVector3();
                const float specularPower = reader.ReadFloat();
                reader.Skip(kFloatSize * 3); // 環境色
                const std::uint8_t flags = reader.ReadUint8();
                const Vector4 edgeColor = reader.ReadVector4();
                const float edgeSize = reader.ReadFloat();
                const std::int32_t baseColorTextureIndex = reader.ReadSignedIndex(textureIndexSize);
                const std::int32_t sphereTextureIndex = reader.ReadSignedIndex(textureIndexSize);
                const std::uint8_t sphereMode = reader.ReadUint8();
                const std::size_t sharedToonFlagPosition = reader.GetPosition();
                const std::uint8_t sharedToonFlag = reader.ReadUint8();
                if (reader.HasFailed()) {
                    return false;
                }
                // 印が 0 と 1 以外だと、トゥーンの番号の大きさが決まらず、後ろを読む位置がずれる
                if (sharedToonFlag > 1) {
                    reader.Fail(sharedToonFlagPosition, std::format("material {} has a shared toon flag {} (0 or 1 is expected)", i, sharedToonFlag));
                    return false;
                }
                const bool isSharedToon = sharedToonFlag == 1;
                const std::int32_t toonIndex = isSharedToon ? reader.ReadUint8() : reader.ReadSignedIndex(textureIndexSize);
                reader.SkipText(header.m_isUtf16); // メモ
                const std::size_t indexCountPosition = reader.GetPosition();
                const std::int32_t indexCount = reader.ReadInt32();
                if (reader.HasFailed()) {
                    return false;
                }
                if (indexCount < 0 || indexCount % 3 != 0) {
                    reader.Fail(indexCountPosition, std::format("material {} has a face index count {} (a multiple of 3 from 0 is expected)", i, indexCount));
                    return false;
                }
                if (static_cast<std::size_t>(indexCount) > totalIndexCount - indexSum) {
                    reader.Fail(indexCountPosition, std::format("the materials' face index counts add up to more than the {} face indices (at material {})", totalIndexCount, i));
                    return false;
                }

                PmxMaterialData material;
                if (HasNonFiniteComponent(diffuse) || HasNonFiniteComponent(edgeColor)) {
                    ++warnings.m_nonFiniteColorMaterialCount;
                }
                material.m_baseColor = ClampColor(diffuse);
                if (material.m_baseColor.w >= kNearlyOpaqueAlpha && material.m_baseColor.w < 1.0f) {
                    material.m_baseColor.w = 1.0f;
                    ++warnings.m_nearlyOpaqueMaterialCount;
                }
                material.m_isDoubleSided = (flags & kMaterialFlagDoubleSided) != 0;
                material.m_isOutlineEnabled = (flags & kMaterialFlagEdge) != 0;
                if ((flags & kMaterialFlagUnsupportedDrawing) != 0) {
                    ++warnings.m_unsupportedDrawingMaterialCount;
                }
                material.m_outlineColor = ClampColor(edgeColor);
                if (std::isfinite(edgeSize) && edgeSize >= 0.0f) {
                    material.m_outlineSize = edgeSize;
                }
                else {
                    ++warnings.m_invalidOutlineSizeMaterialCount;
                }
                // 反射色と反射の強さ（Material に入れるが、印は off のまま。範囲の外の有限の色は、拡散色と同じく黙って 0〜1 に収める）
                material.m_specularColor = Vector3(ClampColorComponent(specular.x), ClampColorComponent(specular.y), ClampColorComponent(specular.z));
                const bool isSpecularPowerValid = std::isfinite(specularPower) && specularPower >= 0.0f;
                material.m_specularPower = isSpecularPowerValid ? specularPower : 0.0f;
                if (HasNonFiniteComponent(specular) || !isSpecularPowerValid) {
                    ++warnings.m_invalidSpecularMaterialCount;
                }
                material.m_baseColorTextureIndex = ResolveTextureIndex(baseColorTextureIndex, textureCount, warnings);
                material.m_sphereTextureIndex = ResolveTextureIndex(sphereTextureIndex, textureCount, warnings);
                switch (sphereMode) {
                case 0:
                    material.m_sphereMode = SphereMode::None;
                    break;
                case 1:
                    material.m_sphereMode = SphereMode::Multiply;
                    break;
                case 2:
                    material.m_sphereMode = SphereMode::Add;
                    break;
                default:
                    // 3（サブテクスチャ。追加 UV 1 で読む）と知らない値は使わない
                    material.m_sphereMode = SphereMode::None;
                    ++warnings.m_unsupportedSphereModeMaterialCount;
                    break;
                }
                if (!isSharedToon) {
                    material.m_toonTextureIndex = ResolveTextureIndex(toonIndex, textureCount, warnings);
                }
                else if (toonIndex <= kMaxSharedToonIndex) {
                    material.m_sharedToonIndex = toonIndex;
                }
                else {
                    ++warnings.m_outOfRangeSharedToonMaterialCount;
                }

                // 面の数の合計は、面の数（int32 に入る）以下と確かめてあるので、32 ビットに入る
                const auto startIndex = static_cast<std::uint32_t>(indexSum);
                indexSum += static_cast<std::size_t>(indexCount);
                data.m_subMeshes.push_back(SubMesh{ DecodeName(nameText, header.m_isUtf16, warnings.m_unpairedSurrogateTextCount), startIndex, static_cast<std::uint32_t>(indexCount) });
                data.m_materials.push_back(material);
            }
            if (indexSum != totalIndexCount) {
                reader.Fail(reader.GetPosition(), std::format("the materials' face index counts add up to {}, not the {} face indices", indexSum, totalIndexCount));
                return false;
            }
            return true;
        }

        /// @brief 番号の欄を確かめる（-1 は無しで正しい。-1 より小さいか、数える物の数以上なら形の誤り）。
        /// @param index      読んだ番号
        /// @param position   番号の先頭のバイトの位置
        /// @param count      数える物の数（番号の範囲）
        /// @param ownerKind  番号を持つ物の種類（Error に出す。"bone"、"rigid body"、"joint"）
        /// @param ownerIndex 番号を持つ物の番号（Error に出す）
        /// @param fieldName  欄の名前（Error に出す。"parent"、"bone"、"rigid body A" など）
        /// @param countName  数える物の名前（Error に出す。"bones"、"rigid bodies"）
        /// @return 先に失敗していたか、範囲の外なら false
        [[nodiscard]] bool TryCheckIndex(PmxReader& reader, std::int32_t index, std::size_t position, std::size_t count, std::string_view ownerKind, std::size_t ownerIndex,
            std::string_view fieldName, std::string_view countName) {
            if (reader.HasFailed()) {
                return false;
            }
            if (index < -1 || (index >= 0 && static_cast<std::size_t>(index) >= count)) {
                reader.Fail(position, std::format("{} {} has a {} index {}, which is out of range ({} {})", ownerKind, ownerIndex, fieldName, index, count, countName));
                return false;
            }
            return true;
        }

        /// @brief 骨の欄の骨の番号を確かめる（TryCheckIndex の、番号を持つ物が骨で、数える物が骨の形）。
        /// @param boneCount 骨の数
        /// @param boneIndex 番号を持つ骨の番号（Error に出す）
        /// @param fieldName 欄の名前（Error に出す。"parent" など）
        /// @return 先に失敗していたか、範囲の外なら false
        [[nodiscard]] bool TryCheckBoneIndex(PmxReader& reader, std::int32_t index, std::size_t position, std::size_t boneCount, std::size_t boneIndex, std::string_view fieldName) {
            return TryCheckIndex(reader, index, position, boneCount, "bone", boneIndex, fieldName, "bones");
        }

        /// @brief IK の欄（ターゲット、回数、単位角、リンクと角度の制限）を、番号の範囲と制限の有無の値を確かめて読む。
        /// @param boneCount 骨の数
        /// @param boneIndex IK の骨の番号（Error に出す）
        /// @param outIk     読んだままの値（角度の制限は、読んだ直後にこのフレームワークの軸に直す。値の癖は ResolveBoneIk が直す）
        /// @return 形の誤り（番号が範囲の外、制限の有無が 0 と 1 以外、ファイルの終わり）なら false
        [[nodiscard]] bool TryReadIk(PmxReader& reader, std::size_t boneIndexSize, std::size_t boneCount, std::size_t boneIndex, PmxIkData& outIk) {
            outIk.m_boneIndex = boneIndex;
            const std::size_t targetPosition = reader.GetPosition();
            const std::int32_t targetIndex = reader.ReadSignedIndex(boneIndexSize);
            if (!TryCheckBoneIndex(reader, targetIndex, targetPosition, boneCount, boneIndex, "IK target")) {
                return false;
            }
            outIk.m_targetIndex = targetIndex;
            outIk.m_loopCount = reader.ReadInt32();
            outIk.m_unitAngle = reader.ReadFloat();
            const std::size_t linkCount = reader.ReadCount(boneIndexSize + 1, "IK link");
            if (reader.HasFailed()) {
                return false;
            }
            for (std::size_t i = 0; i < linkCount; ++i) {
                const std::size_t linkPosition = reader.GetPosition();
                const std::int32_t linkIndex = reader.ReadSignedIndex(boneIndexSize);
                if (!TryCheckBoneIndex(reader, linkIndex, linkPosition, boneCount, boneIndex, "IK link")) {
                    return false;
                }
                const std::size_t limitFlagPosition = reader.GetPosition();
                const std::uint8_t limitFlag = reader.ReadUint8();
                if (reader.HasFailed()) {
                    return false;
                }
                // 有無が 0 と 1 以外だと、制限の欄があるかが決まらず、後ろを読む位置がずれる
                if (limitFlag > 1) {
                    reader.Fail(limitFlagPosition, std::format("bone {} has an IK link limit flag {} (0 or 1 is expected)", boneIndex, limitFlag));
                    return false;
                }
                ModelIkLink link;
                link.m_boneIndex = linkIndex;
                link.m_hasLimit = limitFlag == 1;
                if (link.m_hasLimit) {
                    const Vector3 lower = reader.ReadVector3(); // 角度の下限（MMD の軸）
                    const Vector3 upper = reader.ReadVector3(); // 角度の上限（MMD の軸）
                    // 有限でない値も、そのまま直して持つ（ResolveBoneIk が数える）
                    link.m_lowerLimit = ConvertMmdAngleLowerLimit(lower, upper);
                    link.m_upperLimit = ConvertMmdAngleUpperLimit(lower, upper);
                }
                outIk.m_links.push_back(link);
            }
            return !reader.HasFailed();
        }

        /// @brief boneIndex の骨の先祖（親、親の親…）の番号を、小さい順に重ねずに並べる（リンクごとに 2 分探索で引くため）。
        /// @note  親が輪になった壊れた表でも止まるように、たどる回数は骨の数までにする。
        [[nodiscard]] std::vector<std::int32_t> CollectSortedAncestorBones(std::span<const ModelBone> bones, std::size_t boneIndex) {
            std::vector<std::int32_t> ancestors;
            std::int32_t parentIndex = bones[boneIndex].m_parentIndex;
            for (std::size_t step = 0; step < bones.size() && parentIndex >= 0; ++step) {
                ancestors.push_back(parentIndex);
                parentIndex = bones[static_cast<std::size_t>(parentIndex)].m_parentIndex;
            }
            std::ranges::sort(ancestors);
            const auto duplicates = std::ranges::unique(ancestors);
            ancestors.erase(duplicates.begin(), duplicates.end());
            return ancestors;
        }

        /// @brief 角度の制限の 3 軸のうち、下限か上限が 0 でない軸の数（ModelSkeleton がリンクの回し方を決めるのと同じ数え方。-0 も 0）。
        [[nodiscard]] std::size_t CountLimitedAxes(const ModelIkLink& link) {
            std::size_t count = 0;
            if (link.m_lowerLimit.x != 0.0f || link.m_upperLimit.x != 0.0f) {
                ++count;
            }
            if (link.m_lowerLimit.y != 0.0f || link.m_upperLimit.y != 0.0f) {
                ++count;
            }
            if (link.m_lowerLimit.z != 0.0f || link.m_upperLimit.z != 0.0f) {
                ++count;
            }
            return count;
        }

        /// @brief 1 つの軸の下限が上限より大きければ、2 つを入れ替える（std::clamp は下限 > 上限で未定義のため）。
        /// @return 入れ替えたか
        [[nodiscard]] bool SwapIfReversed(float& lower, float& upper) {
            if (lower <= upper) {
                return false;
            }
            std::swap(lower, upper);
            return true;
        }

        /// @brief 読んだままの IK の欄を、解ける形（ModelIk の約束）に直して数える。骨を全部読んだ後に呼ぶ（先祖をたどるのに、全部の骨の親が要るため）。
        /// @param ik       読んだままの IK の欄
        /// @param bones    読んだ骨（親が自分自身の骨は、根に直してある）
        /// @param warnings 直した数を数える所
        /// @return 解ける形の IK（解かない IK なら std::nullopt）
        /// @note  回数か単位角が負か、単位角か角度の制限が有限でない IK は解かない（数える）。ターゲットが -1 か IK の骨自身の IK と、
        ///        使えるリンクが 0 本の IK も解かない（数えない）。リンクは、ターゲット自身なら黙って使わず、-1、IK の骨自身、前のリンクと重なる、
        ///        ターゲットの先祖でないものは数えて使わない。使うリンクの、2 つ以上の軸の制限は数えて残し（制限なしとして解く）、
        ///        下限が上限より大きい軸は入れ替えて数える。回数か単位角が 0 の IK、3 軸とも 0 の制限（固定）、256 を超える回数は、そのまま持つ。
        [[nodiscard]] std::optional<ModelIk> ResolveBoneIk(const PmxIkData& ik, std::span<const ModelBone> bones, PmxSkinWarningCounts& warnings) {
            const bool hasNonFiniteLimit = std::ranges::any_of(ik.m_links, [](const ModelIkLink& link) {
                return link.m_hasLimit && (HasNonFiniteComponent(link.m_lowerLimit) || HasNonFiniteComponent(link.m_upperLimit));
            });
            if (ik.m_loopCount < 0 || !std::isfinite(ik.m_unitAngle) || ik.m_unitAngle < 0.0f || hasNonFiniteLimit) {
                ++warnings.m_invalidIkBoneCount;
                return std::nullopt;
            }
            // ターゲットの無い IK は、何も動かさない正しいデータとして扱う（ログを出さない）
            const auto ikBoneIndex = static_cast<std::int32_t>(ik.m_boneIndex);
            if (ik.m_targetIndex == -1 || ik.m_targetIndex == ikBoneIndex) {
                return std::nullopt;
            }
            ModelIk resolved;
            resolved.m_targetIndex = ik.m_targetIndex;
            resolved.m_loopCount = ik.m_loopCount;
            resolved.m_unitAngle = ik.m_unitAngle;
            // リンクの数と骨の数の積にならないように、先祖は 1 回だけたどり、前のリンクと重なるかは先祖ごとの印で見る
            const std::vector<std::int32_t> ancestors = CollectSortedAncestorBones(bones, static_cast<std::size_t>(ik.m_targetIndex));
            std::vector<bool> isUsedAncestor(ancestors.size(), false);
            for (const ModelIkLink& link : ik.m_links) {
                // ターゲット自身のリンクは、回してもターゲットが動かないので、黙って使わない
                if (link.m_boneIndex == ik.m_targetIndex) {
                    continue;
                }
                const auto found = std::ranges::lower_bound(ancestors, link.m_boneIndex);
                const auto ancestorPosition = static_cast<std::size_t>(found - ancestors.begin());
                const bool isAncestor = found != ancestors.end() && *found == link.m_boneIndex;
                if (link.m_boneIndex == -1 || link.m_boneIndex == ikBoneIndex || !isAncestor || isUsedAncestor[ancestorPosition]) {
                    ++warnings.m_unusableIkLinkCount;
                    continue;
                }
                isUsedAncestor[ancestorPosition] = true;
                ModelIkLink usedLink = link;
                if (usedLink.m_hasLimit) {
                    if (CountLimitedAxes(usedLink) >= 2) {
                        ++warnings.m_multiAxisIkLimitLinkCount;
                    }
                    // 3 つとも入れ替えを試す（1 つの式にまとめると、前の軸で入れ替えたときに後ろの軸を見なくなる）
                    const bool isSwappedX = SwapIfReversed(usedLink.m_lowerLimit.x, usedLink.m_upperLimit.x);
                    const bool isSwappedY = SwapIfReversed(usedLink.m_lowerLimit.y, usedLink.m_upperLimit.y);
                    const bool isSwappedZ = SwapIfReversed(usedLink.m_lowerLimit.z, usedLink.m_upperLimit.z);
                    if (isSwappedX || isSwappedY || isSwappedZ) {
                        ++warnings.m_reversedIkLimitLinkCount;
                    }
                }
                resolved.m_links.push_back(usedLink);
            }
            if (resolved.m_links.empty()) {
                return std::nullopt;
            }
            return resolved;
        }

        /// @brief 骨の付与の値を直して数える（元が -1 か自分自身なら付与を無しに、比が有限でなければ 0 にする）。使わない付与も数える。
        /// @param boneIndex 骨の番号
        void ResolveBoneInherit(ModelBone& bone, std::size_t boneIndex, PmxSkinWarningCounts& warnings) {
            if (!bone.m_isInheritRotation && !bone.m_isInheritTranslation) {
                return;
            }
            const bool isMissingSource = bone.m_inheritSourceIndex == -1;
            const bool isSelfSource = bone.m_inheritSourceIndex == static_cast<std::int32_t>(boneIndex);
            if (isMissingSource || isSelfSource) {
                if (isMissingSource) {
                    ++warnings.m_missingInheritSourceBoneCount;
                }
                else {
                    ++warnings.m_selfInheritBoneCount;
                }
                bone.m_inheritSourceIndex = -1;
                bone.m_inheritRatio = 0.0f;
                bone.m_isInheritRotation = false;
                bone.m_isInheritTranslation = false;
                bone.m_isInheritLocal = false;
                return;
            }
            if (!std::isfinite(bone.m_inheritRatio)) {
                bone.m_inheritRatio = 0.0f;
                ++warnings.m_nonFiniteInheritRatioBoneCount;
            }
            if (bone.m_isInheritTranslation) {
                ++warnings.m_inheritTranslationBoneCount;
            }
            if (bone.m_isInheritLocal) {
                ++warnings.m_inheritLocalBoneCount;
            }
        }

        /// @brief 骨の節を読んで確かめ、ポーズの計算に使う値を state.m_bones に持つ。
        /// @note  骨の先、固定軸、ローカル軸、外部親は読み飛ばす（骨の番号は範囲を確かめる）。英語の名前も読み飛ばす。
        ///        IK は読み、骨を全部読んだ後に ResolveBoneIk で直して ModelBone::m_ik に持つ。
        ///        骨の数が 0（重みの骨が無い）か、65535 を超える（重みの uint16 に入らない）なら形の誤りにする。
        [[nodiscard]] bool TryReadBones(PmxReader& reader, PmxParseState& state) {
            const PmxHeader& header = state.m_header;
            const std::size_t boneIndexSize = header.m_boneIndexSize;
            PmxSkinWarningCounts& warnings = state.m_skinWarnings;
            // 名前 2 つの長さ、位置、親、変形階層、フラグ、いちばん小さい骨の先（骨の番号 1 つ）
            const std::size_t minimumBoneSize = kInt32Size * 2 + kFloatSize * 3 + boneIndexSize + kInt32Size + sizeof(std::uint16_t) + boneIndexSize;
            const std::size_t countPosition = reader.GetPosition();
            const std::size_t boneCount = reader.ReadCount(minimumBoneSize, "bone");
            if (reader.HasFailed()) {
                return false;
            }
            if (boneCount == 0) {
                reader.Fail(countPosition, "the file has no bones, but its vertices have weights");
                return false;
            }
            if (boneCount > kMaxPmxBoneCount) {
                reader.Fail(countPosition, std::format("the bone count {} is more than {} (weights keep bone indices in 16 bits)", boneCount, kMaxPmxBoneCount));
                return false;
            }
            std::vector<ModelBone>& bones = state.m_bones;
            bones.reserve(boneCount);
            std::vector<PmxIkData> iks; // 読んだままの IK の欄（IK の骨の番号の順）
            for (std::size_t i = 0; i < boneCount; ++i) {
                const std::span<const std::byte> nameText = reader.ReadTextBytes(header.m_isUtf16);
                reader.SkipText(header.m_isUtf16); // 英語の名前
                const Vector3 position = reader.ReadVector3();
                const std::size_t parentPosition = reader.GetPosition();
                const std::int32_t parentIndex = reader.ReadSignedIndex(boneIndexSize);
                const std::int32_t deformLayer = reader.ReadInt32();
                const std::uint16_t flags = reader.ReadUint16();
                if (!TryCheckBoneIndex(reader, parentIndex, parentPosition, boneCount, i, "parent")) {
                    return false;
                }
                if ((flags & kBoneFlagTailIsBone) != 0) {
                    // 骨の先の -1 は「先が無い」で、正しい値（ログを出さない）
                    const std::size_t tailPosition = reader.GetPosition();
                    const std::int32_t tailIndex = reader.ReadSignedIndex(boneIndexSize);
                    if (!TryCheckBoneIndex(reader, tailIndex, tailPosition, boneCount, i, "tail")) {
                        return false;
                    }
                }
                else {
                    reader.Skip(kFloatSize * 3); // 骨の先の位置のずれ
                }

                ModelBone bone;
                bone.m_name = DecodeName(nameText, header.m_isUtf16, warnings.m_unpairedSurrogateBoneNameCount);
                bone.m_parentIndex = parentIndex;
                bone.m_restPosition = ConvertMmdPosition(position);
                bone.m_deformLayer = deformLayer;
                bone.m_isInheritRotation = (flags & kBoneFlagInheritRotation) != 0;
                bone.m_isInheritTranslation = (flags & kBoneFlagInheritTranslation) != 0;
                bone.m_isInheritLocal = (flags & kBoneFlagInheritLocal) != 0;
                bone.m_isTranslatable = (flags & kBoneFlagTranslatable) != 0;
                bone.m_isIk = (flags & kBoneFlagIk) != 0;
                bone.m_isAfterPhysics = (flags & kBoneFlagAfterPhysics) != 0;
                if (bone.m_isInheritRotation || bone.m_isInheritTranslation) {
                    const std::size_t inheritSourcePosition = reader.GetPosition();
                    const std::int32_t inheritSourceIndex = reader.ReadSignedIndex(boneIndexSize);
                    const float inheritRatio = reader.ReadFloat();
                    if (!TryCheckBoneIndex(reader, inheritSourceIndex, inheritSourcePosition, boneCount, i, "inherit source")) {
                        return false;
                    }
                    bone.m_inheritSourceIndex = inheritSourceIndex;
                    bone.m_inheritRatio = inheritRatio;
                }
                if ((flags & kBoneFlagFixedAxis) != 0) {
                    reader.Skip(kFloatSize * 3); // 固定軸の向き
                }
                if ((flags & kBoneFlagLocalAxis) != 0) {
                    reader.Skip(kFloatSize * 3 * 2); // ローカル軸の X と Z
                }
                if ((flags & kBoneFlagExternalParent) != 0) {
                    reader.Skip(kInt32Size); // 外部親のキー
                    ++warnings.m_externalParentBoneCount;
                }
                if (bone.m_isIk) {
                    PmxIkData& ik = iks.emplace_back();
                    if (!TryReadIk(reader, boneIndexSize, boneCount, i, ik)) {
                        return false;
                    }
                }
                if (reader.HasFailed()) {
                    return false;
                }

                if (bone.m_parentIndex == static_cast<std::int32_t>(i)) {
                    bone.m_parentIndex = -1;
                    ++warnings.m_selfParentBoneCount;
                }
                ResolveBoneInherit(bone, i, warnings);
                bones.push_back(std::move(bone));
            }
            for (const PmxIkData& ik : iks) {
                bones[ik.m_boneIndex].m_ik = ResolveBoneIk(ik, bones, warnings);
            }
            return true;
        }

        /// @brief 頂点を読むときに覚えた重みの骨の番号が、骨の表の範囲にあるか確かめる（骨の節を読んだ後に呼ぶ）。
        [[nodiscard]] bool TryCheckWeightBones(PmxReader& reader, const PmxParseState& state) {
            const std::size_t boneCount = state.m_bones.size();
            const std::optional<PmxWeightBoneRecord>& negative = state.m_firstNegativeWeightBone;
            if (negative) {
                reader.Fail(negative->m_position, std::format("vertex {} has a weight bone index {} (-1 or more is expected)", negative->m_vertexIndex, negative->m_boneIndex));
                return false;
            }
            const std::optional<PmxWeightBoneRecord>& largest = state.m_largestWeightBone;
            if (largest && largest->m_boneIndex >= 0 && static_cast<std::size_t>(largest->m_boneIndex) >= boneCount) {
                reader.Fail(largest->m_position,
                    std::format("vertex {} has a weight bone index {}, which is out of range ({} bones)", largest->m_vertexIndex, largest->m_boneIndex, boneCount));
                return false;
            }
            return true;
        }

        /// @brief 親か付与の元が自分より後に計算される骨と、ターゲットかリンクが自分より後に計算される IK の骨の数
        ///        （ModelSkeleton の計算の順（物理後変形の骨が後ろ、それぞれの中は (変形階層, 番号) の順）で。前のフレームの値を使うことになる）。
        /// @note  付与の元は、回転の付与のときだけ数える（移動だけの付与は使わないので、元の値を読まない）。IK は、解ける形の IK（m_ik）だけを見る。
        [[nodiscard]] std::size_t CountLateReferenceBones(const ModelSkeleton& skeleton) {
            const std::span<const ModelBone> bones = skeleton.GetBones();
            const std::span<const std::uint32_t> order = skeleton.GetEvaluationOrder();
            std::vector<std::size_t> evaluationRanks(bones.size()); // 骨の番号 → 計算の順の位置
            for (std::size_t rank = 0; rank < order.size(); ++rank) {
                evaluationRanks[order[rank]] = rank;
            }
            std::size_t lateCount = 0;
            for (std::size_t i = 0; i < bones.size(); ++i) {
                const ModelBone& bone = bones[i];
                const bool isParentLate = bone.m_parentIndex >= 0 && evaluationRanks[static_cast<std::size_t>(bone.m_parentIndex)] > evaluationRanks[i];
                const bool isInheritSourceLate = bone.m_isInheritRotation && bone.m_inheritSourceIndex >= 0 &&
                    evaluationRanks[static_cast<std::size_t>(bone.m_inheritSourceIndex)] > evaluationRanks[i];
                // ターゲットとリンクの番号は ResolveBoneIk が表の中に直してある
                const bool isIkReferenceLate = bone.m_ik &&
                    (evaluationRanks[static_cast<std::size_t>(bone.m_ik->m_targetIndex)] > evaluationRanks[i] ||
                        std::ranges::any_of(bone.m_ik->m_links, [&evaluationRanks, i](const ModelIkLink& link) {
                            return evaluationRanks[static_cast<std::size_t>(link.m_boneIndex)] > evaluationRanks[i];
                        }));
                if (isParentLate || isInheritSourceLate || isIkReferenceLate) {
                    ++lateCount;
                }
            }
            return lateCount;
        }

        /// @brief 有限でない値（NaN、無限大）を replacement にする。
        /// @return 置き換えたか
        [[nodiscard]] bool ReplaceIfNonFinite(float& value, float replacement) {
            if (std::isfinite(value)) {
                return false;
            }
            value = replacement;
            return true;
        }

        /// @brief 3 つの成分のうち、有限でない成分を replacement にする。
        /// @return 置き換えた成分があったか
        [[nodiscard]] bool ReplaceNonFiniteComponents(Vector3& value, float replacement) {
            // 3 つとも置き換える（1 つの式にまとめると、前の成分を置き換えたときに後ろの成分を見なくなる）
            const bool isXReplaced = ReplaceIfNonFinite(value.x, replacement);
            const bool isYReplaced = ReplaceIfNonFinite(value.y, replacement);
            const bool isZReplaced = ReplaceIfNonFinite(value.z, replacement);
            return isXReplaced || isYReplaced || isZReplaced;
        }

        /// @brief 4 つの成分のうち、有限でない成分を replacement にする。
        /// @return 置き換えた成分があったか
        [[nodiscard]] bool ReplaceNonFiniteComponents(Vector4& value, float replacement) {
            const bool isXReplaced = ReplaceIfNonFinite(value.x, replacement);
            const bool isYReplaced = ReplaceIfNonFinite(value.y, replacement);
            const bool isZReplaced = ReplaceIfNonFinite(value.z, replacement);
            const bool isWReplaced = ReplaceIfNonFinite(value.w, replacement);
            return isXReplaced || isYReplaced || isZReplaced || isWReplaced;
        }

        /// @brief モーフの種類ごとの、1 つの要素の大きさ（バイト。どの種類も、番号の大きさが決まれば要素の大きさが決まる）。
        /// @param kind PMX の種類の番号
        /// @return 知らない種類（11 以上）なら std::nullopt
        [[nodiscard]] std::optional<std::size_t> TryGetMorphElementSize(std::uint8_t kind, const PmxHeader& header) {
            switch (static_cast<ModelMorphKind>(kind)) {
            case ModelMorphKind::Group:
            case ModelMorphKind::Flip:
                return header.m_morphIndexSize + kFloatSize; // モーフの番号、重み
            case ModelMorphKind::Vertex:
                return header.m_vertexIndexSize + kFloatSize * 3; // 頂点の番号、位置の差分
            case ModelMorphKind::Bone:
                return header.m_boneIndexSize + kFloatSize * (3 + 4); // 骨の番号、移動、回転
            case ModelMorphKind::Uv:
            case ModelMorphKind::AdditionalUv1:
            case ModelMorphKind::AdditionalUv2:
            case ModelMorphKind::AdditionalUv3:
            case ModelMorphKind::AdditionalUv4:
                return header.m_vertexIndexSize + kFloatSize * 4; // 頂点の番号、UV の差分
            case ModelMorphKind::Material:
                // 材質の番号、演算、拡散色、反射色、反射の強さ、環境色、エッジの色、エッジサイズ、テクスチャ・スフィア・トゥーンの係数
                return header.m_materialIndexSize + 1 + kFloatSize * (4 + 3 + 1 + 3 + 4 + 1 + 4 + 4 + 4);
            case ModelMorphKind::Impulse:
                return header.m_rigidBodyIndexSize + 1 + kFloatSize * (3 + 3); // 剛体の番号、ローカルの印、速度、トルク
            default:
                return std::nullopt;
            }
        }

        /// @brief グループモーフの子を読む（有限でない重みは 0 にする。グループのモーフを指す子は、モーフを全部読んだ後に ResolveGroupMorphChildren が除く）。
        /// @param morphIndex   グループのモーフの番号（Error に出す）
        /// @param morphCount   モーフの数（子の番号の範囲）
        /// @param elementCount 子の数（残りのバイトで足りることは確かめてある）
        /// @return 形の誤り（子の番号が範囲の外、ファイルの終わり）なら false
        [[nodiscard]] bool TryReadGroupMorphChildren(PmxReader& reader, PmxParseState& state, std::size_t morphIndex, std::size_t morphCount, std::size_t elementCount) {
            const std::size_t morphIndexSize = state.m_header.m_morphIndexSize;
            for (std::size_t i = 0; i < elementCount; ++i) {
                const std::size_t childPosition = reader.GetPosition();
                const std::int32_t childIndex = reader.ReadSignedIndex(morphIndexSize);
                float weight = reader.ReadFloat();
                if (reader.HasFailed()) {
                    return false;
                }
                if (childIndex < 0 || static_cast<std::size_t>(childIndex) >= morphCount) {
                    reader.Fail(childPosition, std::format("morph {} has a group child index {}, which is out of range ({} morphs)", morphIndex, childIndex, morphCount));
                    return false;
                }
                if (ReplaceIfNonFinite(weight, 0.0f)) {
                    ++state.m_morphWarnings.m_nonFiniteGroupWeightCount;
                }
                state.m_groupMorphChildren.push_back(ModelGroupMorphChild{ static_cast<std::uint32_t>(childIndex), weight });
            }
            return true;
        }

        /// @brief 頂点モーフの差分を読み、このフレームワークの座標に直す（有限でない成分は 0 にする）。
        /// @param morphIndex   頂点モーフの番号（Error に出す）
        /// @param elementCount 差分の数（残りのバイトで足りることは確かめてある）
        /// @return 形の誤り（頂点の番号が範囲の外、ファイルの終わり）なら false
        [[nodiscard]] bool TryReadVertexMorphOffsets(PmxReader& reader, PmxParseState& state, std::size_t morphIndex, std::size_t elementCount) {
            const std::size_t vertexIndexSize = state.m_header.m_vertexIndexSize;
            const auto vertexCount = static_cast<std::int64_t>(state.m_data.m_vertices.size());
            for (std::size_t i = 0; i < elementCount; ++i) {
                const std::size_t vertexPosition = reader.GetPosition();
                const std::int64_t vertexIndex = reader.ReadVertexIndex(vertexIndexSize);
                Vector3 offset = reader.ReadVector3();
                if (reader.HasFailed()) {
                    return false;
                }
                if (vertexIndex < 0 || vertexIndex >= vertexCount) {
                    reader.Fail(vertexPosition, std::format("morph {} has a vertex index {}, which is out of range ({} vertices)", morphIndex, vertexIndex, vertexCount));
                    return false;
                }
                if (ReplaceNonFiniteComponents(offset, 0.0f)) {
                    ++state.m_morphWarnings.m_nonFiniteVertexOffsetCount;
                }
                // (-x, y, -z) × 0.08 は一次の式なので、差分も位置と同じ関数で直せる
                state.m_vertexMorphOffsets.push_back(ModelVertexMorphOffset{ static_cast<std::uint32_t>(vertexIndex), ConvertMmdPosition(offset) });
            }
            return true;
        }

        /// @brief 材質モーフの値を読む。拡散色、エッジの色、エッジサイズだけを持ち（有限でない成分は演算の単位元にする）、反射色、反射の強さ、
        ///        環境色は黙って読み飛ばす（反射は材質モーフで動かさない（29 の問 5）。環境色は材質の値でも使わない）。テクスチャ・スフィア・トゥーンの係数は、
        ///        演算の単位元でなければ数える（使わない）。
        /// @param morphIndex   材質モーフの番号（Error に出す）
        /// @param elementCount 値の数（残りのバイトで足りることは確かめてある）
        /// @return 形の誤り（材質の番号が範囲の外、演算が 0 と 1 以外、ファイルの終わり）なら false
        [[nodiscard]] bool TryReadMaterialMorphOffsets(PmxReader& reader, PmxParseState& state, std::size_t morphIndex, std::size_t elementCount) {
            const std::size_t materialIndexSize = state.m_header.m_materialIndexSize;
            const auto materialCount = static_cast<std::int64_t>(state.m_data.m_materials.size());
            PmxMorphWarningCounts& warnings = state.m_morphWarnings;
            for (std::size_t i = 0; i < elementCount; ++i) {
                const std::size_t materialPosition = reader.GetPosition();
                const std::int32_t materialIndex = reader.ReadSignedIndex(materialIndexSize);
                const std::size_t operationPosition = reader.GetPosition();
                const std::uint8_t operation = reader.ReadUint8();
                Vector4 diffuse = reader.ReadVector4();
                reader.Skip(kFloatSize * (3 + 1 + 3)); // 反射色、反射の強さ、環境色
                Vector4 edgeColor = reader.ReadVector4();
                float edgeSize = reader.ReadFloat();
                const Vector4 textureFactor = reader.ReadVector4();
                const Vector4 sphereFactor = reader.ReadVector4();
                const Vector4 toonFactor = reader.ReadVector4();
                if (reader.HasFailed()) {
                    return false;
                }
                // -1 は全部の材質
                if (materialIndex < -1 || materialIndex >= materialCount) {
                    reader.Fail(materialPosition, std::format("morph {} has a material index {}, which is out of range ({} materials)", morphIndex, materialIndex, materialCount));
                    return false;
                }
                if (operation != kMaterialMorphMultiply && operation != kMaterialMorphAdd) {
                    reader.Fail(operationPosition, std::format("morph {} has a material operation {} (0 for multiply or 1 for add is expected)", morphIndex, operation));
                    return false;
                }
                const bool isMultiply = operation == kMaterialMorphMultiply;
                // 演算の単位元（乗算は 1、加算は 0）。有限でない成分は、その成分を変えない値にする
                const float identity = isMultiply ? 1.0f : 0.0f;
                const bool isDiffuseReplaced = ReplaceNonFiniteComponents(diffuse, identity);
                const bool isEdgeColorReplaced = ReplaceNonFiniteComponents(edgeColor, identity);
                const bool isEdgeSizeReplaced = ReplaceIfNonFinite(edgeSize, identity);
                if (isDiffuseReplaced || isEdgeColorReplaced || isEdgeSizeReplaced) {
                    ++warnings.m_nonFiniteMaterialValueCount;
                }
                // Material とシェーダーに、テクスチャ・スフィア・トゥーンの色に掛ける係数が無い（有限でない係数も、単位元でないので数える）
                const Vector4 identityFactor(identity, identity, identity, identity);
                if (textureFactor != identityFactor || sphereFactor != identityFactor || toonFactor != identityFactor) {
                    ++warnings.m_unusedMaterialFactorCount;
                }
                ModelMaterialMorphOffset offset;
                offset.m_material = materialIndex;
                offset.m_operation = isMultiply ? ModelMaterialMorphOperation::Multiply : ModelMaterialMorphOperation::Add;
                offset.m_baseColor = diffuse;
                offset.m_outlineColor = edgeColor;
                offset.m_outlineSize = edgeSize;
                state.m_materialMorphOffsets.push_back(offset);
            }
            return true;
        }

        /// @brief グループのモーフを指すグループの子（入れ子と、グループ自身）を除き、グループの子の範囲を詰め直して数える（モーフを全部読んだ後に呼ぶ。
        ///        子の番号が後ろのモーフを指すこともあり、その種類は全部を読むまで分からないため）。
        /// @note  入れ子を除くので、グループの子はいつも頂点か材質か、当てない種類のモーフになり、輪ができない。
        void ResolveGroupMorphChildren(PmxParseState& state) {
            const std::span<const ModelGroupMorphChild> readChildren = state.m_groupMorphChildren;
            std::vector<ModelGroupMorphChild> children;
            children.reserve(readChildren.size());
            for (ModelMorph& morph : state.m_morphs) {
                if (morph.m_kind != ModelMorphKind::Group) {
                    continue;
                }
                const auto firstElement = static_cast<std::uint32_t>(children.size());
                for (const ModelGroupMorphChild& child : readChildren.subspan(morph.m_firstElement, morph.m_elementCount)) {
                    if (state.m_morphs[child.m_morph].m_kind == ModelMorphKind::Group) {
                        ++state.m_morphWarnings.m_nestedGroupChildCount;
                        continue;
                    }
                    children.push_back(child);
                }
                morph.m_firstElement = firstElement;
                morph.m_elementCount = static_cast<std::uint32_t>(children.size()) - firstElement;
            }
            state.m_groupMorphChildren = std::move(children);
        }

        /// @brief モーフの節を読み、グループ、頂点、材質のモーフの要素を持つ。ほかの種類は名前と種類だけを持ち、要素を読み飛ばして数える。
        /// @note  名前は日本語の名前の欄だけを読む（英語の名前は読み飛ばす）。種類 9（フリップ）と 10（インパルス）は、版によらず 2.1 の形で読み飛ばす。
        /// @return 形の誤り（節が切れている、知らない種類、番号が範囲の外、材質モーフの演算が 0 と 1 以外）なら false
        [[nodiscard]] bool TryReadMorphs(PmxReader& reader, PmxParseState& state) {
            const PmxHeader& header = state.m_header;
            PmxMorphWarningCounts& warnings = state.m_morphWarnings;
            // 名前 2 つの長さ、パネル、種類、要素の数
            const std::size_t minimumMorphSize = kInt32Size * 2 + 1 + 1 + kInt32Size;
            const std::size_t morphCount = reader.ReadCount(minimumMorphSize, "morph");
            if (reader.HasFailed()) {
                return false;
            }
            state.m_morphs.reserve(morphCount);
            for (std::size_t i = 0; i < morphCount; ++i) {
                const std::span<const std::byte> nameText = reader.ReadTextBytes(header.m_isUtf16);
                reader.SkipText(header.m_isUtf16); // 英語の名前
                const std::uint8_t panel = reader.ReadUint8();
                const std::size_t kindPosition = reader.GetPosition();
                const std::uint8_t kind = reader.ReadUint8();
                if (reader.HasFailed()) {
                    return false;
                }
                // 知らない種類は、要素の大きさが分からず、後ろを読む位置がずれる
                const std::optional<std::size_t> elementSize = TryGetMorphElementSize(kind, header);
                if (!elementSize) {
                    reader.Fail(kindPosition, std::format("morph {} has an unknown type {} (0 to 10 can be read)", i, kind));
                    return false;
                }
                // どの種類も要素の大きさが決まっているので、数と残りのバイトを、ちょうどの大きさで確かめられる
                const std::size_t elementCount = reader.ReadCount(*elementSize, "morph offset");
                if (reader.HasFailed()) {
                    return false;
                }

                ModelMorph morph;
                morph.m_name = DecodeName(nameText, header.m_isUtf16, warnings.m_unpairedSurrogateMorphNameCount);
                if (panel <= kMaxMorphPanel) {
                    morph.m_panel = static_cast<ModelMorphPanel>(panel);
                }
                else {
                    morph.m_panel = ModelMorphPanel::Other;
                    ++warnings.m_unknownPanelMorphCount;
                }
                morph.m_kind = static_cast<ModelMorphKind>(kind);
                bool areElementsRead = true;
                std::size_t firstElement = 0;
                switch (morph.m_kind) {
                case ModelMorphKind::Group:
                    firstElement = state.m_groupMorphChildren.size();
                    areElementsRead = TryReadGroupMorphChildren(reader, state, i, morphCount, elementCount);
                    break;
                case ModelMorphKind::Vertex:
                    firstElement = state.m_vertexMorphOffsets.size();
                    areElementsRead = TryReadVertexMorphOffsets(reader, state, i, elementCount);
                    break;
                case ModelMorphKind::Material:
                    firstElement = state.m_materialMorphOffsets.size();
                    areElementsRead = TryReadMaterialMorphOffsets(reader, state, i, elementCount);
                    break;
                default:
                    // 当てない種類は、要素を確かめずに読み飛ばす（数 × 大きさが残りのバイト以下なことは、ReadCount が 64 ビットで確かめてある）
                    reader.Skip(elementCount * *elementSize);
                    ++warnings.m_unsupportedMorphCounts[kind];
                    break;
                }
                if (!areElementsRead || reader.HasFailed()) {
                    return false;
                }
                if (IsSupportedMorphKind(morph.m_kind)) {
                    // 要素の数は、残りのバイト（int32 で数えられる数）から確かめてあるので、32 ビットに入る
                    morph.m_firstElement = static_cast<std::uint32_t>(firstElement);
                    morph.m_elementCount = static_cast<std::uint32_t>(elementCount);
                }
                state.m_morphs.push_back(std::move(morph));
            }
            ResolveGroupMorphChildren(state);
            return true;
        }

        /// @brief 表示枠の節を読み、特殊の枠（Root と「表情」）に並ぶモーフの番号を、出た順に重ねずに state.m_expressionOrder に入れる（骨の要素と、
        ///        特殊でない枠は、番号を確かめて読み飛ばす。枠の名前も読み飛ばす）。モーフの節を読んだ後に呼ぶ。
        /// @param boneCount 骨の数（骨の要素の番号の範囲）
        /// @return 形の誤り（節が切れている、要素の種類が 0 と 1 以外、骨かモーフの番号が範囲の外）なら false（state.m_expressionOrder は空のまま）
        [[nodiscard]] bool TryReadDisplayFrames(PmxReader& reader, PmxParseState& state, std::size_t boneCount) {
            const PmxHeader& header = state.m_header;
            const std::size_t morphCount = state.m_morphs.size();
            // 名前 2 つの長さ、特殊の印、要素の数
            const std::size_t minimumFrameSize = kInt32Size * 2 + 1 + kInt32Size;
            const std::size_t frameCount = reader.ReadCount(minimumFrameSize, "display frame");
            if (reader.HasFailed()) {
                return false;
            }
            // 要素の種類と、骨かモーフの番号の小さい方
            const std::size_t minimumElementSize = 1 + std::min(header.m_boneIndexSize, header.m_morphIndexSize);
            std::vector<std::uint32_t> expressionOrder;
            std::vector<bool> isListedMorph(morphCount, false);
            for (std::size_t i = 0; i < frameCount; ++i) {
                reader.SkipText(header.m_isUtf16); // 名前
                reader.SkipText(header.m_isUtf16); // 英語の名前
                const std::uint8_t specialFlag = reader.ReadUint8();
                const std::size_t elementCount = reader.ReadCount(minimumElementSize, "display frame element");
                if (reader.HasFailed()) {
                    return false;
                }
                const bool isSpecialFrame = specialFlag != 0;
                for (std::size_t j = 0; j < elementCount; ++j) {
                    const std::size_t elementKindPosition = reader.GetPosition();
                    const std::uint8_t elementKind = reader.ReadUint8();
                    if (reader.HasFailed()) {
                        return false;
                    }
                    // 種類が 0 と 1 以外だと、番号の大きさが決まらず、後ろを読む位置がずれる
                    if (elementKind != kDisplayFrameElementBone && elementKind != kDisplayFrameElementMorph) {
                        reader.Fail(elementKindPosition, std::format("display frame {} has an element type {} (0 for a bone or 1 for a morph is expected)", i, elementKind));
                        return false;
                    }
                    const bool isMorph = elementKind == kDisplayFrameElementMorph;
                    const std::size_t indexPosition = reader.GetPosition();
                    const std::int32_t index = reader.ReadSignedIndex(isMorph ? header.m_morphIndexSize : header.m_boneIndexSize);
                    if (reader.HasFailed()) {
                        return false;
                    }
                    const std::size_t count = isMorph ? morphCount : boneCount;
                    const std::string_view kindName = isMorph ? "morph" : "bone";
                    if (index < 0 || static_cast<std::size_t>(index) >= count) {
                        reader.Fail(indexPosition, std::format("display frame {} has a {} index {}, which is out of range ({} {}s)", i, kindName, index, count, kindName));
                        return false;
                    }
                    if (isMorph && isSpecialFrame && !isListedMorph[static_cast<std::size_t>(index)]) {
                        isListedMorph[static_cast<std::size_t>(index)] = true;
                        expressionOrder.push_back(static_cast<std::uint32_t>(index));
                    }
                }
            }
            state.m_expressionOrder = std::move(expressionOrder);
            return true;
        }

        /// @brief ResolveRigidBodySize が直した物。
        struct PmxRigidBodySizeFixes final {
            bool m_isNonFiniteFixed = false; ///< 形が使う成分の有限でない値を、下限にした
            bool m_isSmallFixed = false;     ///< 形が使う成分の、下限より小さい有限の値を、下限にした
        };

        /// @brief 剛体の大きさの 1 つの成分を直す。
        /// @param value           成分（m。直す所）
        /// @param isUsed          形が使う成分か（使わない成分は確かめず、有限でない値だけを、表の約束（有限の値）のために黙って 0 にする）
        /// @param hasLowerLimit   下限より小さい有限の値を下限にするか（カプセルの高さは、0 以下かだけを ResolveRigidBodySize が見る）
        /// @param fixes           直した物を入れる所
        void ResolveRigidBodySizeComponent(float& value, bool isUsed, bool hasLowerLimit, PmxRigidBodySizeFixes& fixes) {
            if (!isUsed) {
                static_cast<void>(ReplaceIfNonFinite(value, 0.0f));
                return;
            }
            if (ReplaceIfNonFinite(value, kMinRigidBodySize)) {
                fixes.m_isNonFiniteFixed = true;
                return;
            }
            if (hasLowerLimit && value < kMinRigidBodySize) {
                value = kMinRigidBodySize;
                fixes.m_isSmallFixed = true;
            }
        }

        /// @brief 剛体の大きさ（m）を、形が使う成分（球とカプセルは x、箱は x、y、z。カプセルの高さ y は有限か、0 以下かだけ）で確かめて直す。
        /// @param size  大きさ（PMX の値 × 0.08。直す所）
        /// @param shape 形（高さが 0 以下のカプセルは、両端の球が重なって球と同じ形なので、黙って球にする所）
        /// @note  形が使わない成分（球の y と z、カプセルの z）は確かめない（手元のモデルでも 0 でない値がある）。
        [[nodiscard]] PmxRigidBodySizeFixes ResolveRigidBodySize(Vector3& size, ModelRigidBodyShape& shape) {
            const bool isBox = shape == ModelRigidBodyShape::Box;
            const bool isCapsule = shape == ModelRigidBodyShape::Capsule;
            PmxRigidBodySizeFixes fixes;
            ResolveRigidBodySizeComponent(size.x, true, true, fixes);
            ResolveRigidBodySizeComponent(size.y, isBox || isCapsule, isBox, fixes);
            ResolveRigidBodySizeComponent(size.z, isBox, true, fixes);
            if (isCapsule && size.y <= 0.0f) {
                shape = ModelRigidBodyShape::Sphere;
            }
            return fixes;
        }

        /// @brief 剛体の節を読み、このフレームワークの座標に直して state.m_rigidBodies に持つ（データの癖は直して数える）。表示枠の節を読んだ後に呼ぶ。
        /// @param boneCount 骨の数（剛体の骨の番号の範囲）
        /// @return 形の誤り（節が切れている、骨の番号が範囲の外）なら false
        /// @note  名前は日本語の名前の欄だけを読む（英語の名前は読み飛ばす）。骨の -1 は無しで正しい値（ログを出さない）。
        [[nodiscard]] bool TryReadRigidBodies(PmxReader& reader, PmxParseState& state, std::size_t boneCount) {
            const PmxHeader& header = state.m_header;
            PmxPhysicsWarningCounts& warnings = state.m_physicsWarnings;
            // 名前 2 つの長さ、骨の番号、グループ、当たるグループの印、形、大きさ・位置・回転、質量・移動と回転の減衰・反発・摩擦、演算
            const std::size_t minimumBodySize = kInt32Size * 2 + header.m_boneIndexSize + 1 + sizeof(std::uint16_t) + 1 + kFloatSize * (3 * 3 + 5) + 1;
            const std::size_t bodyCount = reader.ReadCount(minimumBodySize, "rigid body");
            if (reader.HasFailed()) {
                return false;
            }
            state.m_rigidBodies.reserve(bodyCount);
            for (std::size_t i = 0; i < bodyCount; ++i) {
                const std::span<const std::byte> nameText = reader.ReadTextBytes(header.m_isUtf16);
                reader.SkipText(header.m_isUtf16); // 英語の名前
                const std::size_t bonePosition = reader.GetPosition();
                const std::int32_t boneIndex = reader.ReadSignedIndex(header.m_boneIndexSize);
                if (!TryCheckIndex(reader, boneIndex, bonePosition, boneCount, "rigid body", i, "bone", "bones")) {
                    return false;
                }
                const std::uint8_t group = reader.ReadUint8();
                const std::uint16_t collisionMask = reader.ReadUint16();
                const std::uint8_t shapeValue = reader.ReadUint8();
                const Vector3 size = reader.ReadVector3();
                Vector3 position = reader.ReadVector3();
                Vector3 rotation = reader.ReadVector3(); // オイラー角（ラジアン）
                float mass = reader.ReadFloat();
                float linearDamping = reader.ReadFloat();
                float angularDamping = reader.ReadFloat();
                float restitution = reader.ReadFloat();
                float friction = reader.ReadFloat();
                const std::uint8_t modeValue = reader.ReadUint8();
                if (reader.HasFailed()) {
                    return false;
                }

                ModelRigidBody body;
                body.m_name = DecodeName(nameText, header.m_isUtf16, warnings.m_unpairedSurrogateNameCount);
                body.m_boneIndex = boneIndex;
                body.m_group = group;
                body.m_collisionMask = collisionMask;
                if (group >= kRigidBodyGroupCount) {
                    // グループの bit が、当たるグループの印（16 bit）に入らない。相手の印がこの剛体のグループを持てないので、どの剛体とも当たらない物にする
                    body.m_group = 0;
                    body.m_collisionMask = 0;
                    ++warnings.m_outOfRangeGroupBodyCount;
                }
                ModelRigidBodyShape shape = ModelRigidBodyShape::Sphere;
                if (shapeValue < kRigidBodyShapeCount) {
                    shape = static_cast<ModelRigidBodyShape>(shapeValue);
                }
                else {
                    ++warnings.m_unknownShapeBodyCount;
                }
                ModelRigidBodyMode mode = ModelRigidBodyMode::FollowBone;
                if (modeValue < kRigidBodyModeCount) {
                    mode = static_cast<ModelRigidBodyMode>(modeValue);
                }
                else {
                    ++warnings.m_unknownModeBodyCount;
                }
                // 有限でない値は、位置と向きは 0、形が使う大きさの成分は下限、質量は 1、ほかは 0 にする（剛体ごとに 1 回数える。
                // 1 つの式にまとめると、前の値を置き換えたときに後ろの値を見なくなるので、全部を置き換えてから見る）
                Vector3 bodySize = ConvertMmdFrameLength(size);
                const PmxRigidBodySizeFixes sizeFixes = ResolveRigidBodySize(bodySize, shape);
                const bool isPositionReplaced = ReplaceNonFiniteComponents(position, 0.0f);
                const bool isRotationReplaced = ReplaceNonFiniteComponents(rotation, 0.0f);
                const bool isMassReplaced = ReplaceIfNonFinite(mass, 1.0f);
                const bool isLinearDampingReplaced = ReplaceIfNonFinite(linearDamping, 0.0f);
                const bool isAngularDampingReplaced = ReplaceIfNonFinite(angularDamping, 0.0f);
                const bool isRestitutionReplaced = ReplaceIfNonFinite(restitution, 0.0f);
                const bool isFrictionReplaced = ReplaceIfNonFinite(friction, 0.0f);
                if (sizeFixes.m_isNonFiniteFixed || isPositionReplaced || isRotationReplaced || isMassReplaced || isLinearDampingReplaced || isAngularDampingReplaced ||
                    isRestitutionReplaced || isFrictionReplaced) {
                    ++warnings.m_nonFiniteBodyCount;
                }
                if (sizeFixes.m_isSmallFixed) {
                    ++warnings.m_smallSizeBodyCount;
                }
                // 質量の無い剛体は物理で動かせない（Bullet でも、質量 0 の剛体は動かない）ので、骨に付いて動く物にする
                const bool isDynamic = mode == ModelRigidBodyMode::Physics || mode == ModelRigidBodyMode::PhysicsWithBonePosition;
                if (isDynamic && mass <= 0.0f) {
                    mode = ModelRigidBodyMode::FollowBone;
                    ++warnings.m_masslessDynamicBodyCount;
                }
                body.m_shape = shape;
                body.m_size = bodySize;
                body.m_position = ConvertMmdPosition(position);
                body.m_rotation = ConvertMmdFrameRotation(rotation);
                body.m_mass = mass;
                body.m_linearDamping = linearDamping;
                body.m_angularDamping = angularDamping;
                body.m_restitution = restitution;
                body.m_friction = friction;
                body.m_mode = mode;
                state.m_rigidBodies.push_back(std::move(body));
            }
            return true;
        }

        /// @brief ジョイントの節を読み、使うジョイントを、このフレームワークの座標に直して state.m_physicsJoints に持つ（データの癖は直して数える）。
        ///        剛体の節を読んだ後に呼ぶ。
        /// @return 形の誤り（節が切れている、剛体 A か B の番号が範囲の外）なら false
        /// @note  名前は日本語の名前の欄だけを読む（英語の名前は読み飛ばす）。剛体が -1 か A と B が同じジョイントは、ほかの癖を見ずに除いて数える。
        ///        種類は数えるだけで持たない（どの種類も 6DOF ばねとして使う）。
        [[nodiscard]] bool TryReadJoints(PmxReader& reader, PmxParseState& state) {
            const PmxHeader& header = state.m_header;
            PmxPhysicsWarningCounts& warnings = state.m_physicsWarnings;
            const std::size_t bodyCount = state.m_rigidBodies.size();
            // 名前 2 つの長さ、種類、剛体 A と B、位置・回転・移動の下限と上限・回転の下限と上限・移動と回転のばね
            const std::size_t minimumJointSize = kInt32Size * 2 + 1 + header.m_rigidBodyIndexSize * 2 + kFloatSize * 3 * kJointVectorCount;
            const std::size_t jointCount = reader.ReadCount(minimumJointSize, "joint");
            if (reader.HasFailed()) {
                return false;
            }
            state.m_physicsJoints.reserve(jointCount);
            for (std::size_t i = 0; i < jointCount; ++i) {
                const std::span<const std::byte> nameText = reader.ReadTextBytes(header.m_isUtf16);
                reader.SkipText(header.m_isUtf16); // 英語の名前
                const std::uint8_t type = reader.ReadUint8();
                const std::size_t bodyAPosition = reader.GetPosition();
                const std::int32_t bodyA = reader.ReadSignedIndex(header.m_rigidBodyIndexSize);
                if (!TryCheckIndex(reader, bodyA, bodyAPosition, bodyCount, "joint", i, "rigid body A", "rigid bodies")) {
                    return false;
                }
                const std::size_t bodyBPosition = reader.GetPosition();
                const std::int32_t bodyB = reader.ReadSignedIndex(header.m_rigidBodyIndexSize);
                if (!TryCheckIndex(reader, bodyB, bodyBPosition, bodyCount, "joint", i, "rigid body B", "rigid bodies")) {
                    return false;
                }
                // 位置、回転（オイラー角。ラジアン）、移動の下限と上限、回転の下限と上限（ラジアン）、移動と回転のばね
                std::array<Vector3, kJointVectorCount> values;
                for (Vector3& value : values) {
                    value = reader.ReadVector3();
                }
                if (reader.HasFailed()) {
                    return false;
                }
                // つなぐ 2 つの剛体が無いか同じジョイントは、拘束にならないので使わない
                if (bodyA == -1 || bodyB == -1 || bodyA == bodyB) {
                    ++warnings.m_unusableJointCount;
                    continue;
                }
                if (type != kJointTypeSpring6Dof) {
                    ++warnings.m_otherTypeJointCount;
                }
                bool isReplaced = false;
                for (Vector3& value : values) {
                    // 8 つとも置き換える（1 つの式にまとめると、前の値を置き換えたときに後ろの値を見なくなる）
                    if (ReplaceNonFiniteComponents(value, 0.0f)) {
                        isReplaced = true;
                    }
                }
                if (isReplaced) {
                    ++warnings.m_nonFiniteJointCount;
                }
                const auto& [position, rotation, translationLower, translationUpper, rotationLower, rotationUpper, translationSpring, rotationSpring] = values;
                ModelPhysicsJoint joint;
                joint.m_name = DecodeName(nameText, header.m_isUtf16, warnings.m_unpairedSurrogateNameCount);
                joint.m_bodyA = static_cast<std::uint32_t>(bodyA);
                joint.m_bodyB = static_cast<std::uint32_t>(bodyB);
                joint.m_position = ConvertMmdPosition(position);
                joint.m_rotation = ConvertMmdFrameRotation(rotation);
                joint.m_translationLower = ConvertMmdFrameLength(translationLower);
                joint.m_translationUpper = ConvertMmdFrameLength(translationUpper);
                joint.m_rotationLower = rotationLower;
                joint.m_rotationUpper = rotationUpper;
                joint.m_translationSpring = translationSpring;
                joint.m_rotationSpring = rotationSpring;
                state.m_physicsJoints.push_back(std::move(joint));
            }
            return true;
        }

        /// @brief 物理で動き、前の剛体と同じ骨に付くので、骨を動かさない剛体の数（ModelPhysics が骨を動かす剛体を決めた後に数える）。
        /// @note  骨が -1 の剛体は、どの骨も動かさない正しいデータなので数えない。
        [[nodiscard]] std::size_t CountSharedBoneDynamicBodies(const ModelPhysics& physics) {
            const std::span<const ModelRigidBody> bodies = physics.GetRigidBodies();
            std::size_t count = 0;
            for (std::size_t i = 0; i < bodies.size(); ++i) {
                const ModelRigidBody& body = bodies[i];
                if (body.m_mode == ModelRigidBodyMode::FollowBone || body.m_boneIndex < 0) {
                    continue;
                }
                if (physics.TryGetDrivingBody(static_cast<std::uint32_t>(body.m_boneIndex)) != static_cast<std::uint32_t>(i)) {
                    ++count;
                }
            }
            return count;
        }

        /// @brief 重みと骨の癖を直した数から、原因ごとの Warn の文を作る（骨の節まで読めたときだけ使う。骨の名前のサロゲートは BuildWarningMessages で出す）。
        /// @param warnings   直した数
        /// @param sourceText ログに出すパス（UTF-8）
        [[nodiscard]] std::vector<std::string> BuildSkinWarningMessages(const PmxSkinWarningCounts& warnings, std::string_view sourceText) {
            std::vector<std::string> messages;
            if (warnings.m_sdefVertexCount > 0) {
                messages.push_back(std::format("{} vertices in the PMX file use SDEF weights; they are skinned as BDEF2 (C, R0 and R1 are not used) ({}).", warnings.m_sdefVertexCount, sourceText));
            }
            if (warnings.m_qdefVertexCount > 0) {
                messages.push_back(std::format("{} vertices in the PMX file use QDEF weights; they are skinned as BDEF4 ({}).", warnings.m_qdefVertexCount, sourceText));
            }
            if (warnings.m_invalidWeightVertexCount > 0) {
                messages.push_back(std::format("{} vertices in the PMX file have a weight that is negative or not a finite number; it is read as 0 ({}).",
                    warnings.m_invalidWeightVertexCount, sourceText));
            }
            if (warnings.m_weightOnNoBoneVertexCount > 0) {
                messages.push_back(std::format("{} vertices in the PMX file have a nonzero weight on bone index -1 (no bone); it is read as 0 ({}).",
                    warnings.m_weightOnNoBoneVertexCount, sourceText));
            }
            if (warnings.m_zeroWeightVertexCount > 0) {
                messages.push_back(std::format("{} vertices in the PMX file have no nonzero weight; their first bone gets weight 1 ({}).", warnings.m_zeroWeightVertexCount, sourceText));
            }
            if (warnings.m_selfParentBoneCount > 0) {
                messages.push_back(std::format("{} bones in the PMX file are their own parent; they are read as root bones ({}).", warnings.m_selfParentBoneCount, sourceText));
            }
            if (warnings.m_selfInheritBoneCount > 0) {
                messages.push_back(std::format("{} bones in the PMX file inherit from themselves; their inherit is not used ({}).", warnings.m_selfInheritBoneCount, sourceText));
            }
            if (warnings.m_missingInheritSourceBoneCount > 0) {
                messages.push_back(std::format("{} bones in the PMX file have an inherit flag but no inherit source (-1); their inherit is not used ({}).",
                    warnings.m_missingInheritSourceBoneCount, sourceText));
            }
            if (warnings.m_nonFiniteInheritRatioBoneCount > 0) {
                messages.push_back(std::format("{} bones in the PMX file have an inherit ratio that is not a finite number; it is read as 0 ({}).",
                    warnings.m_nonFiniteInheritRatioBoneCount, sourceText));
            }
            if (warnings.m_inheritTranslationBoneCount > 0) {
                messages.push_back(std::format("{} bones in the PMX file inherit translation; translation inherit is not supported and not used ({}).",
                    warnings.m_inheritTranslationBoneCount, sourceText));
            }
            if (warnings.m_inheritLocalBoneCount > 0) {
                messages.push_back(std::format("{} bones in the PMX file use local inherit; it is not supported, so their inherit is applied as a normal inherit ({}).",
                    warnings.m_inheritLocalBoneCount, sourceText));
            }
            if (warnings.m_externalParentBoneCount > 0) {
                messages.push_back(std::format("{} bones in the PMX file use an external parent; it is not supported and not used ({}).", warnings.m_externalParentBoneCount, sourceText));
            }
            if (warnings.m_invalidIkBoneCount > 0) {
                messages.push_back(std::format("{} IK bones in the PMX file have a negative loop count or unit angle, or a unit angle or angle limit that is not a finite number; "
                                               "their IK is not solved ({}).",
                    warnings.m_invalidIkBoneCount, sourceText));
            }
            if (warnings.m_unusableIkLinkCount > 0) {
                messages.push_back(std::format("{} IK links in the PMX file are -1, the IK bone itself, a repeat of an earlier link or not an ancestor of the IK target; "
                                               "those links are not used ({}).",
                    warnings.m_unusableIkLinkCount, sourceText));
            }
            if (warnings.m_multiAxisIkLimitLinkCount > 0) {
                messages.push_back(std::format("{} IK links in the PMX file have angle limits on two or more axes; only one-axis limits (such as a knee's) are supported, "
                                               "so those links are solved without limits ({}).",
                    warnings.m_multiAxisIkLimitLinkCount, sourceText));
            }
            if (warnings.m_reversedIkLimitLinkCount > 0) {
                messages.push_back(std::format("{} IK links in the PMX file have an angle limit whose lower value is above its upper value; those two values are swapped ({}).",
                    warnings.m_reversedIkLimitLinkCount, sourceText));
            }
            if (warnings.m_lateReferenceBoneCount > 0) {
                messages.push_back(std::format("{} bones in the PMX file have a parent, an inherit source, or an IK target or link that is evaluated after them "
                                               "(after-physics bones last, then by deform layer and index); they use its value from the previous frame ({}).",
                    warnings.m_lateReferenceBoneCount, sourceText));
            }
            return messages;
        }

        /// @brief モーフの癖を直した数から、原因ごとの Warn の文を作る（モーフの節が読めたときだけ使う。モーフの名前のサロゲートは BuildWarningMessages で出す）。
        /// @param warnings   直した数
        /// @param sourceText ログに出すパス（UTF-8）
        [[nodiscard]] std::vector<std::string> BuildMorphWarningMessages(const PmxMorphWarningCounts& warnings, std::string_view sourceText) {
            std::vector<std::string> messages;
            std::size_t unsupportedMorphCount = 0;
            std::string unsupportedKinds; // 種類ごとの数（"bone 2, UV 1" など）
            for (std::size_t kind = 0; kind < kMorphKindCount; ++kind) {
                const std::size_t count = warnings.m_unsupportedMorphCounts[kind];
                if (count == 0) {
                    continue;
                }
                unsupportedKinds += std::format("{}{} {}", unsupportedKinds.empty() ? "" : ", ", kMorphKindNames[kind], count);
                unsupportedMorphCount += count;
            }
            if (unsupportedMorphCount > 0) {
                messages.push_back(std::format("{} morphs in the PMX file are of a type that is not supported ({}); only their names are kept and they are not applied ({}).",
                    unsupportedMorphCount, unsupportedKinds, sourceText));
            }
            if (warnings.m_unknownPanelMorphCount > 0) {
                messages.push_back(std::format("{} morphs in the PMX file have a panel number above {}; they are put in the other panel ({}).", warnings.m_unknownPanelMorphCount,
                    kMaxMorphPanel, sourceText));
            }
            if (warnings.m_nonFiniteVertexOffsetCount > 0) {
                messages.push_back(std::format("{} vertex morph offsets in the PMX file have a component that is not a finite number; it is read as 0 ({}).",
                    warnings.m_nonFiniteVertexOffsetCount, sourceText));
            }
            if (warnings.m_nonFiniteMaterialValueCount > 0) {
                messages.push_back(std::format("{} material morph offsets in the PMX file have a diffuse color, edge color or edge size that is not a finite number; "
                                               "it is read as 1 for multiply and 0 for add ({}).",
                    warnings.m_nonFiniteMaterialValueCount, sourceText));
            }
            if (warnings.m_unusedMaterialFactorCount > 0) {
                messages.push_back(std::format("{} material morph offsets in the PMX file change the texture, sphere or toon factor; those factors are not supported and not used ({}).",
                    warnings.m_unusedMaterialFactorCount, sourceText));
            }
            if (warnings.m_nonFiniteGroupWeightCount > 0) {
                messages.push_back(std::format("{} group morph children in the PMX file have a weight that is not a finite number; it is read as 0 ({}).",
                    warnings.m_nonFiniteGroupWeightCount, sourceText));
            }
            if (warnings.m_nestedGroupChildCount > 0) {
                messages.push_back(std::format("{} group morph children in the PMX file are group morphs (a nested group or the group itself); those children are not used ({}).",
                    warnings.m_nestedGroupChildCount, sourceText));
            }
            return messages;
        }

        /// @brief 剛体とジョイントの癖を直した数から、原因ごとの Warn の文を作る（剛体とジョイントの節が読めたときだけ使う。名前のサロゲートは BuildWarningMessages で出す）。
        /// @param warnings   直した数
        /// @param sourceText ログに出すパス（UTF-8）
        [[nodiscard]] std::vector<std::string> BuildPhysicsWarningMessages(const PmxPhysicsWarningCounts& warnings, std::string_view sourceText) {
            std::vector<std::string> messages;
            if (warnings.m_unknownShapeBodyCount > 0) {
                messages.push_back(std::format("{} rigid bodies in the PMX file have an unknown shape (3 or more); they are read as spheres ({}).", warnings.m_unknownShapeBodyCount, sourceText));
            }
            if (warnings.m_unknownModeBodyCount > 0) {
                messages.push_back(std::format("{} rigid bodies in the PMX file have an unknown physics mode (3 or more); they are read as following their bone ({}).",
                    warnings.m_unknownModeBodyCount, sourceText));
            }
            if (warnings.m_outOfRangeGroupBodyCount > 0) {
                messages.push_back(std::format("{} rigid bodies in the PMX file have a collision group above {}; they collide with no rigid body ({}).", warnings.m_outOfRangeGroupBodyCount,
                    kRigidBodyGroupCount - 1, sourceText));
            }
            if (warnings.m_nonFiniteBodyCount > 0) {
                messages.push_back(std::format("{} rigid bodies in the PMX file have a position, rotation, size, mass, damping, restitution or friction that is not a finite number; "
                                               "the position and rotation are read as 0, the size as {} m, the mass as 1 and the others as 0 ({}).",
                    warnings.m_nonFiniteBodyCount, kMinRigidBodySize, sourceText));
            }
            if (warnings.m_smallSizeBodyCount > 0) {
                messages.push_back(std::format("{} rigid bodies in the PMX file have a size below {} m; it is read as {} m ({}).", warnings.m_smallSizeBodyCount, kMinRigidBodySize,
                    kMinRigidBodySize, sourceText));
            }
            if (warnings.m_masslessDynamicBodyCount > 0) {
                messages.push_back(std::format("{} rigid bodies in the PMX file are moved by physics but have a mass of 0 or less; they are read as following their bone ({}).",
                    warnings.m_masslessDynamicBodyCount, sourceText));
            }
            if (warnings.m_sharedBoneDynamicBodyCount > 0) {
                messages.push_back(std::format("{} rigid bodies in the PMX file are moved by physics on a bone that an earlier rigid body already moves; they do not move the bone ({}).",
                    warnings.m_sharedBoneDynamicBodyCount, sourceText));
            }
            if (warnings.m_unusableJointCount > 0) {
                messages.push_back(std::format("{} joints in the PMX file have a rigid body index of -1 or join a rigid body to itself; those joints are not used ({}).",
                    warnings.m_unusableJointCount, sourceText));
            }
            if (warnings.m_otherTypeJointCount > 0) {
                messages.push_back(std::format("{} joints in the PMX file are of a type other than spring 6DOF (0); they are read as spring 6DOF joints ({}).",
                    warnings.m_otherTypeJointCount, sourceText));
            }
            if (warnings.m_nonFiniteJointCount > 0) {
                messages.push_back(std::format("{} joints in the PMX file have a value that is not a finite number; it is read as 0 ({}).", warnings.m_nonFiniteJointCount, sourceText));
            }
            return messages;
        }

        /// @brief データの癖を直した数から、原因ごとの Warn の文を作る（直した物が無い原因は入れない）。
        /// @param warnings   直した数
        /// @param sourceText ログに出すパス（UTF-8）
        [[nodiscard]] std::vector<std::string> BuildWarningMessages(const PmxWarningCounts& warnings, std::string_view sourceText) {
            std::vector<std::string> messages;
            if (warnings.m_unpairedSurrogateTextCount > 0) {
                messages.push_back(std::format("{} texts in the PMX file have unpaired UTF-16 surrogates; they are replaced with U+FFFD ({}).", warnings.m_unpairedSurrogateTextCount, sourceText));
            }
            if (warnings.m_invalidOutlineScaleVertexCount > 0) {
                messages.push_back(std::format("{} vertices in the PMX file have an edge scale that is negative or not a finite number; it is read as 0 ({}).",
                    warnings.m_invalidOutlineScaleVertexCount, sourceText));
            }
            if (warnings.m_nonFiniteColorMaterialCount > 0) {
                messages.push_back(std::format("{} materials in the PMX file have a diffuse or edge color that is not a finite number; those values are read as 0 ({}).",
                    warnings.m_nonFiniteColorMaterialCount, sourceText));
            }
            if (warnings.m_invalidOutlineSizeMaterialCount > 0) {
                messages.push_back(std::format("{} materials in the PMX file have an edge size that is negative or not a finite number; it is read as 0 ({}).",
                    warnings.m_invalidOutlineSizeMaterialCount, sourceText));
            }
            if (warnings.m_invalidSpecularMaterialCount > 0) {
                messages.push_back(std::format(
                    "{} materials in the PMX file have a specular color or specular power that is not a finite number, or a negative specular power; they are read as 0 ({}).",
                    warnings.m_invalidSpecularMaterialCount, sourceText
                ));
            }
            if (warnings.m_nearlyOpaqueMaterialCount > 0) {
                messages.push_back(std::format("{} materials in the PMX file have a diffuse alpha from 0.98 to below 1; they are drawn opaque (alpha 1) ({}).",
                    warnings.m_nearlyOpaqueMaterialCount, sourceText));
            }
            if (warnings.m_unsupportedSphereModeMaterialCount > 0) {
                messages.push_back(std::format("{} materials in the PMX file use sphere mode 3 (sub-texture) or an unknown mode; their sphere is not used ({}).",
                    warnings.m_unsupportedSphereModeMaterialCount, sourceText));
            }
            if (warnings.m_outOfRangeTextureIndexCount > 0) {
                messages.push_back(std::format("{} texture indices in the PMX file are out of range; those textures are not used ({}).", warnings.m_outOfRangeTextureIndexCount, sourceText));
            }
            if (warnings.m_unsupportedDrawingMaterialCount > 0) {
                messages.push_back(std::format("{} materials in the PMX file use vertex colors, point drawing or line drawing (flag bits 5 to 7); they are drawn as triangles without them ({}).",
                    warnings.m_unsupportedDrawingMaterialCount, sourceText));
            }
            if (warnings.m_outOfRangeSharedToonMaterialCount > 0) {
                messages.push_back(std::format("{} materials in the PMX file use a shared toon number above 9 (toon01 to toon10 are 0 to 9); they have no toon texture ({}).",
                    warnings.m_outOfRangeSharedToonMaterialCount, sourceText));
            }
            return messages;
        }
    } // namespace

    std::optional<PmxModelData> TryParsePmx(std::span<const std::byte> bytes, const std::filesystem::path& sourcePath) {
        PmxReader reader(bytes);
        PmxParseState state;
        // 材質の節までの形の誤りは、ファイル全体を失敗にする（読む位置がずれた後の値は正しいか分からないので、途中までも描かない。OBJ と同じ）
        const bool isRead =
            TryReadHeader(reader, state) && TryReadVertices(reader, state) && TryReadFaces(reader, state) && TryReadTextures(reader, state) && TryReadMaterials(reader, state);
        const std::string sourceText = PathToUtf8(sourcePath);
        if (!isRead) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the PMX file ({}): {} at byte {}.", sourceText, reader.GetErrorReason(), reader.GetErrorPosition()));
            return std::nullopt;
        }
        for (const std::size_t textureIndex : state.m_invalidUtf8TextureIndices) {
            ENGINE_LOG_ERROR(std::format("failed: texture path {} in the PMX file is not valid UTF-8 ({}). That texture is not used.", textureIndex, sourceText));
        }
        // 骨の節は材質の節の後ろにあるので、骨の節の誤りでは形と材質は正しいまま。骨と重みだけを持たない（静的には描ける）
        const bool areBonesRead = TryReadBones(reader, state) && TryCheckWeightBones(reader, state);
        std::size_t boneCount = 0;
        if (areBonesRead) {
            boneCount = state.m_bones.size();
            std::shared_ptr<const ModelSkeleton> skeleton = std::make_shared<ModelSkeleton>(std::move(state.m_bones));
            state.m_skinWarnings.m_lateReferenceBoneCount = CountLateReferenceBones(*skeleton);
            state.m_warnings.m_unpairedSurrogateTextCount += state.m_skinWarnings.m_unpairedSurrogateBoneNameCount;
            state.m_data.m_skeleton = std::move(skeleton);
        }
        else {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the PMX bones ({}): {} at byte {}; the model is drawn without bones or morphs.", sourceText, reader.GetErrorReason(),
                reader.GetErrorPosition()));
            state.m_data.m_skinWeights = std::vector<VertexSkinWeights>();
        }
        // モーフと表示枠は骨の節の後ろにあるので、骨の節が読めたときだけ読む（モーフは骨の表と一緒にだけ持つ）。モーフの節の誤りでは、形、材質、骨は
        // 正しいまま、モーフだけを持たない。表示枠は欄の並びにしか効かないので、表示枠の節の誤りは Warn にして、モーフは持つ（表情の並びは、当てる種類のモーフの番号の順）
        const bool areMorphsRead = areBonesRead && TryReadMorphs(reader, state);
        if (areBonesRead && !areMorphsRead) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the PMX morphs ({}): {} at byte {}; the model is loaded without morphs.", sourceText, reader.GetErrorReason(),
                reader.GetErrorPosition()));
        }
        bool areDisplayFramesRead = false;
        if (areMorphsRead) {
            areDisplayFramesRead = TryReadDisplayFrames(reader, state, boneCount);
            if (!areDisplayFramesRead) {
                // 読み手は最初の誤りで止まるので、後ろの剛体とジョイントも読めない。Warn だけでも物理が無いことが分かるように、文に書く
                ENGINE_LOG_WARN(std::format("cannot read the PMX display frames ({}): {} at byte {}; the supported morphs are listed in index order, and the rigid bodies and joints are "
                                            "not loaded.",
                    sourceText, reader.GetErrorReason(), reader.GetErrorPosition()));
            }
            // モーフの無いモデルは、表を持たない（使う側は nullptr で「モーフ無し」と分かる）。頂点と材質の数は、int32 の数から確かめてあるので 32 ビットに入る
            if (!state.m_morphs.empty()) {
                state.m_data.m_morphs = std::make_shared<ModelMorphs>(std::move(state.m_morphs), std::move(state.m_vertexMorphOffsets), std::move(state.m_materialMorphOffsets),
                    std::move(state.m_groupMorphChildren), std::move(state.m_expressionOrder), static_cast<std::uint32_t>(state.m_data.m_vertices.size()),
                    static_cast<std::uint32_t>(state.m_data.m_materials.size()));
            }
            state.m_warnings.m_unpairedSurrogateTextCount += state.m_morphWarnings.m_unpairedSurrogateMorphNameCount;
        }
        // 剛体とジョイントは表示枠の節の後ろにあるので、表示枠の節が読めたときだけ読む（剛体の骨の番号は骨の表の番号なので、物理の表は骨の表と一緒にだけ持つ）。
        // 剛体とジョイントの節の誤りでは、形、材質、骨、モーフは正しいまま、物理だけを持たない。PMX は剛体とジョイントの数を必ず持つので、表示枠の節の直後で
        // 終わるファイルも誤りにする。ジョイントの後ろ（2.1 の柔らかい体）は読まない（その後ろの節だけが壊れたファイルも読める）
        const bool arePhysicsRead = areDisplayFramesRead && TryReadRigidBodies(reader, state, boneCount) && TryReadJoints(reader, state);
        if (areDisplayFramesRead && !arePhysicsRead) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the PMX rigid bodies and joints ({}): {} at byte {}; the model is loaded without physics.", sourceText,
                reader.GetErrorReason(), reader.GetErrorPosition()));
        }
        if (arePhysicsRead) {
            // 剛体の無いモデルは、表を持たない（使う側は nullptr で「物理無し」と分かる。骨の表は、骨の節が読めたので必ずある）
            if (!state.m_rigidBodies.empty()) {
                std::shared_ptr<const ModelPhysics> physics =
                    std::make_shared<ModelPhysics>(std::move(state.m_rigidBodies), std::move(state.m_physicsJoints), *state.m_data.m_skeleton);
                state.m_physicsWarnings.m_sharedBoneDynamicBodyCount = CountSharedBoneDynamicBodies(*physics);
                state.m_data.m_physics = std::move(physics);
            }
            state.m_warnings.m_unpairedSurrogateTextCount += state.m_physicsWarnings.m_unpairedSurrogateNameCount;
        }
        // データの癖は、読むのを止めずに直し、原因ごとにファイルごとに 1 回だけ知らせる（重みと骨の癖は、骨と重みを持つときだけ。モーフの癖は、モーフの節が読めたときだけ。
        // 剛体とジョイントの癖は、剛体とジョイントの節が読めたときだけ）
        for (const std::string& message : BuildWarningMessages(state.m_warnings, sourceText)) {
            ENGINE_LOG_WARN(message);
        }
        if (areBonesRead) {
            for (const std::string& message : BuildSkinWarningMessages(state.m_skinWarnings, sourceText)) {
                ENGINE_LOG_WARN(message);
            }
        }
        if (areMorphsRead) {
            for (const std::string& message : BuildMorphWarningMessages(state.m_morphWarnings, sourceText)) {
                ENGINE_LOG_WARN(message);
            }
        }
        if (arePhysicsRead) {
            for (const std::string& message : BuildPhysicsWarningMessages(state.m_physicsWarnings, sourceText)) {
                ENGINE_LOG_WARN(message);
            }
        }
        return std::move(state.m_data);
    }
} // namespace Engine
