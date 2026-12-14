#include "Engine/Graphics/Resources/VmdParser.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "Engine/Graphics/Resources/MmdCoordinates.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/Math/FiniteChecks.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        /// @brief ファイルの先頭の 30 バイトのうち、比べる 25 バイト（残りの 5 バイトは見ない）。
        constexpr std::string_view kVmdSignature = "Vocaloid Motion Data 0002";

        /// @brief 古い形の先頭の 25 バイト（モデルの名前が 10 バイトの形。読まない）。
        constexpr std::string_view kOldVmdSignature = "Vocaloid Motion Data file";

        /// @brief 節と項目の大きさ（バイト）。
        constexpr std::size_t kHeaderSize = 30;
        constexpr std::size_t kModelNameSize = 20;
        constexpr std::size_t kBoneNameSize = 15;
        constexpr std::size_t kInterpolationSize = 64;
        constexpr std::size_t kMorphNameSize = 15;
        constexpr std::size_t kIkNameSize = 20;
        constexpr std::size_t kUint8Size = 1;
        constexpr std::size_t kUint32Size = 4;
        constexpr std::size_t kFloatSize = 4;

        /// @brief 骨のキー 1 つの大きさ（名前、frame、位置 3 つ、回転 4 つ、補間）。
        constexpr std::size_t kBoneKeySize = kBoneNameSize + kUint32Size + kFloatSize * 3 + kFloatSize * 4 + kInterpolationSize;

        /// @brief モーフのキー 1 つの大きさ（名前、frame、重み）。
        constexpr std::size_t kMorphKeySize = kMorphNameSize + kUint32Size + kFloatSize;

        /// @brief 表示/IK のキーの、IK の状態の前までの大きさ（frame、表示、IK の数）と、IK の状態 1 つの大きさ（名前、on/off）。
        constexpr std::size_t kShowIkKeyHeaderSize = kUint32Size + kUint8Size + kUint32Size;
        constexpr std::size_t kIkStateSize = kIkNameSize + kUint8Size;

        /// @brief モーフの節と表示/IK の節の間にあり、数を読んで飛ばす節（名前は Warn に出す。英語）。
        struct VmdSkippedSection {
            std::string_view m_name; ///< 節の名前
            std::size_t m_keySize;   ///< 1 キーの大きさ（バイト）
        };

        /// @brief モーフの節の後ろの、飛ばす節（ファイルの順）。カメラ（frame、距離、位置、回転、補間 24、視野角、透視）、照明（frame、色、向き）、
        ///        セルフ影（frame、モード、距離）。
        constexpr std::array<VmdSkippedSection, 3> kSkippedSections = { {
            { "camera", 61 },
            { "light", 28 },
            { "self shadow", 9 },
        } };

        /// @brief モーフの節の名前（Warn に出す）。
        constexpr std::string_view kMorphSectionName = "morph";

        /// @brief 表示/IK の節の名前（Warn に出す）。
        constexpr std::string_view kShowIkSectionName = "show/IK";

        /// @brief いちばん短いファイル（ヘッダ、モデルの名前、骨のキーの数）。
        constexpr std::size_t kMinimumVmdSize = kHeaderSize + kModelNameSize + kUint32Size;

        /// @brief 補間の 1 行の大きさ。第 c の曲線は第 c の行にある。
        constexpr std::size_t kCurveRowSize = 16;

        /// @brief 行の中での、曲線の x1、y1、x2、y2 の位置。
        constexpr std::size_t kCurveX1Offset = 0;
        constexpr std::size_t kCurveY1Offset = 4;
        constexpr std::size_t kCurveX2Offset = 8;
        constexpr std::size_t kCurveY2Offset = 12;

        /// @brief 補間の値の上限（曲線の端の (127, 127)）。
        constexpr std::uint8_t kMaxCurveValue = 127;

        /// @brief これより短い回転（長さ 1e-6 の 2 乗）は、向きが決まらないので単位の回転にする。
        constexpr float kMinRotationLengthSquared = 1e-12f;

        static_assert(kVmdSignature.size() == kOldVmdSignature.size(), "Both signatures are compared over the same 25 bytes.");
        static_assert(kBoneKeySize == 111, "A VMD bone key is 111 bytes.");
        static_assert(kMorphKeySize == 23, "A VMD morph key is 23 bytes.");
        static_assert(kShowIkKeyHeaderSize == 9 && kIkStateSize == 21, "A VMD show/IK key is 9 bytes and 21 bytes per IK state.");
        static_assert(kMinimumVmdSize == 54, "The smallest VMD file is 54 bytes.");
        static_assert(kCurveRowSize * 4 == kInterpolationSize, "The interpolation block has one 16-byte row per curve (X, Y, Z and rotation).");
        static_assert(sizeof(float) == kFloatSize && sizeof(std::uint32_t) == kUint32Size, "VMD stores 4-byte floats and integers.");

        /// @brief バイト列を前から読む読み手（終わりより先を読まない）。
        /// @note  最初の形の誤りの理由と位置だけを覚える。失敗した後の読みは位置を進めず、0 か空を返すので、呼ぶ側は値を使う前に HasFailed を見る。
        ///        1 回の呼び出しで読む値は 1 つ（MSVC は引数を右から評価するので、1 つの式で 2 つ以上を読むと順が入れ替わる）。
        class VmdReader final {
        public:
            /// @param bytes ファイルの中身（読み手より長く生きるもの）
            explicit VmdReader(std::span<const std::byte> bytes) : m_bytes(bytes) {}

            VmdReader(const VmdReader&) = delete;
            VmdReader& operator=(const VmdReader&) = delete;

            /// @brief 形の誤りがあったか。
            [[nodiscard]] bool HasFailed() const { return m_hasFailed; }

            /// @brief 最初の形の誤りの理由（英語）。
            [[nodiscard]] const std::string& GetErrorReason() const { return m_errorReason; }

            /// @brief 最初の形の誤りの位置（誤りのある値の先頭のバイト）。
            [[nodiscard]] std::size_t GetErrorPosition() const { return m_errorPosition; }

            /// @brief 次に読むバイトの位置。
            [[nodiscard]] std::size_t GetPosition() const { return m_position; }

            /// @brief 残りのバイトの数。
            [[nodiscard]] std::size_t GetRemainingSize() const { return m_bytes.size() - m_position; }

            /// @brief 次に読むバイトが text で始まるか（位置は進めない）。
            /// @return 残りが text より短いか、先に失敗していれば false
            [[nodiscard]] bool StartsWith(std::string_view text) const {
                if (m_hasFailed || text.size() > GetRemainingSize()) {
                    return false;
                }
                const std::span<const std::byte> bytes = m_bytes.subspan(m_position, text.size());
                return std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()) == text;
            }

            /// @brief 形の誤りを覚える（最初の 1 つだけ）。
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
                const std::size_t remainingSize = GetRemainingSize();
                if (size > remainingSize) {
                    Fail(m_position, std::format("unexpected end of file ({} bytes needed, {} left)", size, remainingSize));
                    return {};
                }
                const std::span<const std::byte> bytes = m_bytes.subspan(m_position, size);
                m_position += size;
                return bytes;
            }

            /// @brief size バイトを読み飛ばす（足りなければ失敗を覚える）。
            void Skip(std::size_t size) { static_cast<void>(ReadBytes(size)); }

            /// @brief 値を 1 つ読む（失敗なら 0）。
            [[nodiscard]] std::uint8_t ReadUint8() { return ReadValue<std::uint8_t>(); }
            [[nodiscard]] std::uint32_t ReadUint32() { return ReadValue<std::uint32_t>(); }
            [[nodiscard]] float ReadFloat() { return ReadValue<float>(); }

            /// @brief float を 3 つ読む（x、y、z の順）。
            [[nodiscard]] Vector3 ReadVector3() {
                Vector3 value;
                value.x = ReadFloat();
                value.y = ReadFloat();
                value.z = ReadFloat();
                return value;
            }

            /// @brief float を 4 つ読む（x、y、z、w の順）。
            [[nodiscard]] Quaternion ReadQuaternion() {
                Quaternion value;
                value.x = ReadFloat();
                value.y = ReadFloat();
                value.z = ReadFloat();
                value.w = ReadFloat();
                return value;
            }

            /// @brief 決まった大きさの名前の欄を読み、最初の NUL までのバイトを返す（NUL の後ろのバイトは使わない）。
            /// @return 失敗なら空
            [[nodiscard]] std::string ReadName(std::size_t size) {
                const std::span<const std::byte> bytes = ReadBytes(size);
                if (bytes.empty()) {
                    return std::string();
                }
                const char* const text = reinterpret_cast<const char*>(bytes.data());
                return std::string(text, std::find(text, text + bytes.size(), '\0'));
            }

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

        /// @brief データの癖を直した数と、切れていた節（原因ごとに、ファイルごとに 1 回の Warn に出す）。
        struct VmdWarningCounts final {
            std::size_t m_nonFiniteTranslationKeyCount = 0; ///< 位置に有限でない値があるキー（0 にした）
            std::size_t m_invalidRotationKeyCount = 0;      ///< 回転が有限でないか、長さが 1e-6 より小さいか、float で長さ 1 に直せないほど長いキー（単位の回転にした）
            std::size_t m_largeCurveValueKeyCount = 0;      ///< 使う補間の値に 127 より大きい値があるキー（127 にした）
            std::size_t m_duplicateFrameKeyCount = 0;       ///< 同じ骨・同じ frame の後のキーがあって捨てたキー
            std::size_t m_nonFiniteMorphWeightKeyCount = 0; ///< 重みが有限でないモーフのキー（0 にした）
            std::size_t m_duplicateFrameMorphKeyCount = 0;  ///< 同じモーフの名前・同じ frame の後のキーがあって捨てたモーフのキー
            std::size_t m_duplicateFrameIkKeyCount = 0;     ///< 同じ IK の名前・同じ frame の後のキーがあって捨てた IK のキー
            std::string_view m_truncatedSectionName;        ///< 数か節の途中で切れていた骨の節の後ろの節（空なら切れていない。そこから後ろは捨てた）
            std::string m_truncatedReason;                  ///< 切れていた理由（英語。読み手の形の誤りの理由）
            std::size_t m_truncatedPosition = 0;            ///< 切れていた値の先頭のバイトの位置
        };

        /// @brief TryParseVmd が読みながら組み立てるもの。
        struct VmdParseState final {
            std::string m_modelName;                                         ///< モデルの名前（UTF-8）
            std::vector<MotionBoneTrack> m_tracks;                           ///< 骨のトラック（ファイルで最初に出た順。キーはまだ並べていない）
            std::unordered_map<std::string, std::size_t> m_trackByName;      ///< 骨の名前（cp932 のバイト） → トラックの番号
            std::vector<MotionMorphTrack> m_morphTracks;                     ///< モーフのトラック（ファイルで最初に出た順。キーはまだ並べていない）
            std::unordered_map<std::string, std::size_t> m_morphTrackByName; ///< モーフの名前（cp932 のバイト） → モーフのトラックの番号
            std::vector<MotionIkTrack> m_ikTracks;                           ///< IK の on/off のトラック（ファイルで最初に出た順。キーはまだ並べていない）
            std::unordered_map<std::string, std::size_t> m_ikTrackByName;    ///< IK の名前（cp932 のバイト） → IK のトラックの番号
            VmdWarningCounts m_warnings;                                     ///< データの癖を直した数
        };

        /// @brief 補間の 1 バイトを読み、127 に収める。
        /// @param interpolation    補間の 64 バイト
        /// @param offset           読むバイトの位置
        /// @param clampedValueCount 127 より大きかった値を数える所
        [[nodiscard]] std::uint8_t ReadCurveValue(std::span<const std::byte> interpolation, std::size_t offset, std::size_t& clampedValueCount) {
            const std::uint8_t value = std::to_integer<std::uint8_t>(interpolation[offset]);
            if (value > kMaxCurveValue) {
                ++clampedValueCount;
                return kMaxCurveValue;
            }
            return value;
        }

        /// @brief 補間の 64 バイトから、曲線 4 本（X、Y、Z、回転）を読む。
        /// @note  第 c の曲線の x1、y1、x2、y2 は、第 c の行のバイト 16c + 0、4、8、12 にある（行 c は 1 行目を c バイト左にずらしたもの）。
        ///        1 行目だけから読む（第 c の曲線を c、c + 4、c + 8、c + 12 から読む）と、Z と回転の x1 を 1 行目のバイト 2 と 3 から読んでしまう。
        ///        その 2 バイトは物理の切り替えに使われる（00 00 か 63 0F）ので、使わない。行の終わりの埋め草も使わない。
        /// @param warnings 127 より大きい値のあるキーを数える所
        [[nodiscard]] std::array<MotionCurve, 4> ReadCurves(std::span<const std::byte> interpolation, VmdWarningCounts& warnings) {
            std::array<MotionCurve, 4> curves;
            std::size_t clampedValueCount = 0;
            for (std::size_t curveIndex = 0; curveIndex < curves.size(); ++curveIndex) {
                const std::size_t rowOffset = kCurveRowSize * curveIndex;
                MotionCurve& curve = curves[curveIndex];
                curve.m_x1 = ReadCurveValue(interpolation, rowOffset + kCurveX1Offset, clampedValueCount);
                curve.m_y1 = ReadCurveValue(interpolation, rowOffset + kCurveY1Offset, clampedValueCount);
                curve.m_x2 = ReadCurveValue(interpolation, rowOffset + kCurveX2Offset, clampedValueCount);
                curve.m_y2 = ReadCurveValue(interpolation, rowOffset + kCurveY2Offset, clampedValueCount);
            }
            if (clampedValueCount > 0) {
                ++warnings.m_largeCurveValueKeyCount;
            }
            return curves;
        }

        /// @brief ヘッダ（30 バイト）とモデルの名前（20 バイト）を読む。
        /// @note  古い形は、54 バイトより短くても専用の文にする（古い形はモデルの名前が 10 バイトなので、空のファイルは 52 バイト）。
        [[nodiscard]] bool TryReadHeader(VmdReader& reader, VmdParseState& state) {
            if (reader.StartsWith(kOldVmdSignature)) {
                reader.Fail(0, std::format("the old VMD format (\"{}\") is not supported (only \"{}\" can be read)", kOldVmdSignature, kVmdSignature));
                return false;
            }
            const std::size_t fileSize = reader.GetRemainingSize();
            if (fileSize < kMinimumVmdSize) {
                reader.Fail(0, std::format("the file is {} bytes, but a VMD motion has at least {} bytes (the header, the model name and the bone key count)", fileSize, kMinimumVmdSize));
                return false;
            }
            const std::span<const std::byte> header = reader.ReadBytes(kHeaderSize);
            if (reader.HasFailed()) {
                return false;
            }
            const std::string_view signature(reinterpret_cast<const char*>(header.data()), kVmdSignature.size());
            if (signature != kVmdSignature) {
                reader.Fail(0, std::format("the file does not start with \"{}\"", kVmdSignature));
                return false;
            }
            const std::string modelName = reader.ReadName(kModelNameSize);
            if (reader.HasFailed()) {
                return false;
            }
            state.m_modelName = Cp932ToUtf8(modelName);
            return true;
        }

        /// @brief 骨のキーの節を読み、位置と回転をこのフレームワークの座標に直し、骨の名前ごとのトラックにまとめる。
        [[nodiscard]] bool TryReadBoneKeys(VmdReader& reader, VmdParseState& state) {
            const std::size_t countPosition = reader.GetPosition();
            const std::uint32_t keyCount = reader.ReadUint32();
            if (reader.HasFailed()) {
                return false;
            }
            // 壊れた数で大きく確保しないため、確保する前に 64 ビットで掛けて比べる
            const std::uint64_t neededSize = static_cast<std::uint64_t>(keyCount) * kBoneKeySize;
            const std::size_t remainingSize = reader.GetRemainingSize();
            if (neededSize > remainingSize) {
                reader.Fail(countPosition, std::format("the bone key count {} needs {} bytes, but only {} bytes are left", keyCount, neededSize, remainingSize));
                return false;
            }
            VmdWarningCounts& warnings = state.m_warnings;
            for (std::uint32_t i = 0; i < keyCount; ++i) {
                std::string name = reader.ReadName(kBoneNameSize);
                MotionBoneKey key;
                key.m_frame = reader.ReadUint32();
                const Vector3 position = reader.ReadVector3();
                const Quaternion rotation = reader.ReadQuaternion();
                const std::span<const std::byte> interpolation = reader.ReadBytes(kInterpolationSize);
                if (reader.HasFailed()) {
                    return false;
                }

                if (IsFinite(position)) {
                    key.m_translation = ConvertMmdPosition(position);
                }
                else {
                    ++warnings.m_nonFiniteTranslationKeyCount;
                }
                const Quaternion converted = ConvertMmdRotation(rotation);
                const float lengthSquared = converted.x * converted.x + converted.y * converted.y + converted.z * converted.z + converted.w * converted.w;
                // 有限でない成分があれば lengthSquared も有限でない（大きすぎて 2 乗があふれたときも、長さ 1 に直せないので同じに扱う）
                if (std::isfinite(lengthSquared) && lengthSquared >= kMinRotationLengthSquared) {
                    key.m_rotation = converted.Normalized();
                }
                else {
                    ++warnings.m_invalidRotationKeyCount;
                }
                key.m_curves = ReadCurves(interpolation, warnings);

                const auto [trackIt, isNewTrack] = state.m_trackByName.try_emplace(name, state.m_tracks.size());
                if (isNewTrack) {
                    state.m_tracks.push_back(MotionBoneTrack{ std::move(name), {} });
                }
                state.m_tracks[trackIt->second].m_keys.push_back(key);
            }
            return true;
        }

        /// @brief モーフのキーの節を読み、モーフの名前（バイト）ごとのトラックにまとめる（有限でない重みは 0）。
        /// @return 数か節の途中でファイルが終われば false（読み手が理由と位置を覚える。大きさを先に確かめるので、キーは 1 つもトラックに入らない）
        [[nodiscard]] bool TryReadMorphKeys(VmdReader& reader, VmdParseState& state) {
            const std::size_t countPosition = reader.GetPosition();
            const std::uint32_t keyCount = reader.ReadUint32();
            if (reader.HasFailed()) {
                return false;
            }
            // 壊れた数（0xFFFFFFFF など）でも読み進めず、大きく確保もしないため、64 ビットで掛けて残りと比べる
            const std::uint64_t neededSize = static_cast<std::uint64_t>(keyCount) * kMorphKeySize;
            const std::size_t remainingSize = reader.GetRemainingSize();
            if (neededSize > remainingSize) {
                reader.Fail(countPosition, std::format("the {} key count {} needs {} bytes, but only {} bytes are left", kMorphSectionName, keyCount, neededSize, remainingSize));
                return false;
            }
            for (std::uint32_t i = 0; i < keyCount; ++i) {
                std::string name = reader.ReadName(kMorphNameSize);
                MotionMorphKey key;
                key.m_frame = reader.ReadUint32();
                const float weight = reader.ReadFloat();
                if (reader.HasFailed()) {
                    return false;
                }
                if (std::isfinite(weight)) {
                    key.m_weight = weight;
                }
                else {
                    ++state.m_warnings.m_nonFiniteMorphWeightKeyCount;
                }

                const auto [trackIt, isNewTrack] = state.m_morphTrackByName.try_emplace(name, state.m_morphTracks.size());
                if (isNewTrack) {
                    state.m_morphTracks.push_back(MotionMorphTrack{ std::move(name), {} });
                }
                state.m_morphTracks[trackIt->second].m_keys.push_back(key);
            }
            return true;
        }

        /// @brief モーフの節の後ろの、数と決まった大きさのキーの列でできた節を 1 つ読み飛ばす。
        /// @return 数か節の途中でファイルが終われば false（読み手が理由と位置を覚える）
        [[nodiscard]] bool TrySkipSection(VmdReader& reader, const VmdSkippedSection& section) {
            const std::size_t countPosition = reader.GetPosition();
            const std::uint32_t keyCount = reader.ReadUint32();
            if (reader.HasFailed()) {
                return false;
            }
            // 壊れた数（0xFFFFFFFF など）でも読み進めないため、64 ビットで掛けて残りと比べる
            const std::uint64_t neededSize = static_cast<std::uint64_t>(keyCount) * section.m_keySize;
            const std::size_t remainingSize = reader.GetRemainingSize();
            if (neededSize > remainingSize) {
                reader.Fail(countPosition, std::format("the {} key count {} needs {} bytes, but only {} bytes are left", section.m_name, keyCount, neededSize, remainingSize));
                return false;
            }
            reader.Skip(static_cast<std::size_t>(neededSize));
            return true;
        }

        /// @brief 表示/IK の節を読み、IK の状態を IK の名前（バイト）ごとのトラックにまとめる（表示の値は使わない）。
        /// @return 数かキーの途中でファイルが終われば false（読み手が理由と位置を覚える。切れる前に全部読めたキーは、トラックに入っている）
        [[nodiscard]] bool TryReadShowIkKeys(VmdReader& reader, VmdParseState& state) {
            const std::uint32_t keyCount = reader.ReadUint32();
            if (reader.HasFailed()) {
                return false;
            }
            // キーの数は確保に使わない（0xFFFFFFFF でも、読めたキーの分だけ持つ。1 キーは 9 バイト以上なので、回るのはファイルの大きさまで）
            std::vector<std::pair<std::string, bool>> keyStates;
            for (std::uint32_t i = 0; i < keyCount; ++i) {
                const std::uint32_t frame = reader.ReadUint32();
                reader.Skip(kUint8Size); // 表示（モデルを見せるか。使わない）
                const std::size_t stateCountPosition = reader.GetPosition();
                const std::uint32_t stateCount = reader.ReadUint32();
                if (reader.HasFailed()) {
                    return false;
                }
                const std::uint64_t neededSize = static_cast<std::uint64_t>(stateCount) * kIkStateSize;
                const std::size_t remainingSize = reader.GetRemainingSize();
                if (neededSize > remainingSize) {
                    reader.Fail(stateCountPosition, std::format("the IK count {} of a show/IK key needs {} bytes, but only {} bytes are left", stateCount, neededSize, remainingSize));
                    return false;
                }
                // 大きさは確かめたので、IK の状態の途中では切れない。キーを全部読んでから、トラックに入れる
                keyStates.clear();
                for (std::uint32_t k = 0; k < stateCount; ++k) {
                    std::string name = reader.ReadName(kIkNameSize);
                    const bool isEnabled = reader.ReadUint8() != 0;
                    keyStates.emplace_back(std::move(name), isEnabled);
                }
                for (auto& [name, isEnabled] : keyStates) {
                    const auto [trackIt, isNewTrack] = state.m_ikTrackByName.try_emplace(name, state.m_ikTracks.size());
                    if (isNewTrack) {
                        state.m_ikTracks.push_back(MotionIkTrack{ std::move(name), {} });
                    }
                    state.m_ikTracks[trackIt->second].m_keys.push_back(MotionIkKey{ frame, isEnabled });
                }
            }
            return true;
        }

        /// @brief 骨の節の後ろの節を、ファイルの順に読む（モーフのキーを持ち、カメラ、照明、セルフ影は数で読み飛ばし、表示/IK のキーを持つ）。失敗しない。
        /// @note  節の境目（数の前）でファイルが終われば、黙って止める。数か節の途中で切れていれば、その節の名前、理由、位置を覚えて止める
        ///        （そこから後ろは読まない。Warn は BuildWarningMessages が 1 回出す）。表示/IK の節の後ろの余りは読まない。
        void ReadTrailingSections(VmdReader& reader, VmdParseState& state) {
            const auto keepTruncation = [&reader, &state](std::string_view sectionName) {
                VmdWarningCounts& warnings = state.m_warnings;
                warnings.m_truncatedSectionName = sectionName;
                warnings.m_truncatedReason = reader.GetErrorReason();
                warnings.m_truncatedPosition = reader.GetErrorPosition();
            };
            if (reader.GetRemainingSize() == 0) {
                return;
            }
            if (!TryReadMorphKeys(reader, state)) {
                keepTruncation(kMorphSectionName);
                return;
            }
            for (const VmdSkippedSection& section : kSkippedSections) {
                if (reader.GetRemainingSize() == 0) {
                    return;
                }
                if (!TrySkipSection(reader, section)) {
                    keepTruncation(section.m_name);
                    return;
                }
            }
            if (reader.GetRemainingSize() > 0 && !TryReadShowIkKeys(reader, state)) {
                keepTruncation(kShowIkSectionName);
            }
        }

        /// @brief キーを frame の順に安定に並べ、同じ frame のキーはファイルの後の方だけを残す（長さ 0 の区間を作らないため）。
        /// @return 捨てたキーの数
        template <class TKey>
        [[nodiscard]] std::size_t SortKeys(std::vector<TKey>& keys) {
            std::stable_sort(keys.begin(), keys.end(), [](const TKey& left, const TKey& right) { return left.m_frame < right.m_frame; });
            // 安定に並べたので、同じ frame のキーはファイルの順のまま並ぶ。その最後の 1 つを残す
            std::size_t keptCount = 0;
            for (std::size_t i = 0; i < keys.size(); ++i) {
                const bool hasLaterSameFrame = i + 1 < keys.size() && keys[i + 1].m_frame == keys[i].m_frame;
                if (!hasLaterSameFrame) {
                    keys[keptCount] = keys[i];
                    ++keptCount;
                }
            }
            const std::size_t removedCount = keys.size() - keptCount;
            keys.erase(keys.begin() + static_cast<std::ptrdiff_t>(keptCount), keys.end());
            return removedCount;
        }

        /// @brief データの癖を直した数から、原因ごとの Warn の文を作る（直した物が無い原因は入れない）。
        /// @param warnings   直した数
        /// @param sourceText ログに出すパス（UTF-8）
        [[nodiscard]] std::vector<std::string> BuildWarningMessages(const VmdWarningCounts& warnings, std::string_view sourceText) {
            std::vector<std::string> messages;
            if (warnings.m_nonFiniteTranslationKeyCount > 0) {
                messages.push_back(std::format("{} bone keys in the VMD motion have a translation that is not a finite number; it is read as 0 ({}).",
                    warnings.m_nonFiniteTranslationKeyCount, sourceText));
            }
            if (warnings.m_invalidRotationKeyCount > 0) {
                messages.push_back(std::format("{} bone keys in the VMD motion have a rotation that is not a finite number, shorter than 1e-6 or too long to normalize; it is read as no rotation ({}).",
                    warnings.m_invalidRotationKeyCount, sourceText));
            }
            if (warnings.m_largeCurveValueKeyCount > 0) {
                messages.push_back(std::format("{} bone keys in the VMD motion have interpolation values above 127; they are read as 127 ({}).", warnings.m_largeCurveValueKeyCount, sourceText));
            }
            if (warnings.m_duplicateFrameKeyCount > 0) {
                messages.push_back(std::format("{} bone keys in the VMD motion have the same bone name and frame as a later key; the later key is used ({}).",
                    warnings.m_duplicateFrameKeyCount, sourceText));
            }
            if (warnings.m_nonFiniteMorphWeightKeyCount > 0) {
                messages.push_back(std::format("{} morph keys in the VMD motion have a weight that is not a finite number; it is read as 0 ({}).",
                    warnings.m_nonFiniteMorphWeightKeyCount, sourceText));
            }
            if (warnings.m_duplicateFrameMorphKeyCount > 0) {
                messages.push_back(std::format("{} morph keys in the VMD motion have the same morph name and frame as a later key; the later key is used ({}).",
                    warnings.m_duplicateFrameMorphKeyCount, sourceText));
            }
            if (warnings.m_duplicateFrameIkKeyCount > 0) {
                messages.push_back(std::format("{} IK keys in the VMD motion have the same IK name and frame as a later key; the later key is used ({}).",
                    warnings.m_duplicateFrameIkKeyCount, sourceText));
            }
            if (!warnings.m_truncatedSectionName.empty()) {
                messages.push_back(std::format("the VMD motion ends inside the {} section ({} at byte {}); the rest of the file is not read (the bone keys and the keys before it are used) ({}).",
                    warnings.m_truncatedSectionName, warnings.m_truncatedReason, warnings.m_truncatedPosition, sourceText));
            }
            return messages;
        }
    } // namespace

    std::optional<MotionClip> TryParseVmd(std::span<const std::byte> bytes, const std::filesystem::path& sourcePath) {
        VmdReader reader(bytes);
        VmdParseState state;
        const bool isRead = TryReadHeader(reader, state) && TryReadBoneKeys(reader, state);
        const std::string sourceText = PathToUtf8(sourcePath);
        if (!isRead) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the VMD motion ({}): {} at byte {}.", sourceText, reader.GetErrorReason(), reader.GetErrorPosition()));
            return std::nullopt;
        }
        // 骨の節の後ろは、切れていても骨のキーまでを使う（モーフのキーと表示/IK のキーを読み、カメラ、照明、セルフ影は数で飛ばす）
        ReadTrailingSections(reader, state);
        for (MotionBoneTrack& track : state.m_tracks) {
            state.m_warnings.m_duplicateFrameKeyCount += SortKeys(track.m_keys);
        }
        // モーフのキーは、ファイルの中で frame の順に並んでいないことがある（並べてから、同じ frame の後の方を残す）
        for (MotionMorphTrack& track : state.m_morphTracks) {
            state.m_warnings.m_duplicateFrameMorphKeyCount += SortKeys(track.m_keys);
        }
        for (MotionIkTrack& track : state.m_ikTracks) {
            state.m_warnings.m_duplicateFrameIkKeyCount += SortKeys(track.m_keys);
        }
        // データの癖は、読むのを止めずに直し、原因ごとにファイルごとに 1 回だけ知らせる（表情だけのモーションと IK のキーだけのモーションは、
        // 再生するものがあるので知らせない）
        if (state.m_tracks.empty() && state.m_morphTracks.empty() && state.m_ikTracks.empty()) {
            ENGINE_LOG_WARN(std::format("the VMD motion has no bone, morph or IK keys; there is nothing to play ({}).", sourceText));
        }
        for (const std::string& message : BuildWarningMessages(state.m_warnings, sourceText)) {
            ENGINE_LOG_WARN(message);
        }
        return MotionClip(sourcePath, std::move(state.m_modelName), std::move(state.m_tracks), std::move(state.m_ikTracks), std::move(state.m_morphTracks));
    }
} // namespace Engine
