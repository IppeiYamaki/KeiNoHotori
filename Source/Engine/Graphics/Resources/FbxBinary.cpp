#include "Engine/Graphics/Resources/FbxBinary.h"

#include <algorithm>
#include <cstring>
#include <format>
#include <type_traits>
#include <utility>

#include "Engine/Utility/Inflate.h"

namespace Engine {
    namespace {
        /// @brief 頭の文字列（この後に 0x00 0x1A 0x00 と、4 バイトの版が続く。合わせて kHeaderSize バイト）。
        constexpr std::string_view kMagic = "Kaydara FBX Binary  ";
        constexpr std::size_t kVersionOffset = 23;
        constexpr std::size_t kHeaderSize = 27;

        /// @brief ASCII の FBX の頭（注釈の行で始まる）。
        constexpr std::string_view kAsciiMagic = "; FBX";

        /// @brief 読める版の範囲（7.x）と、ノードの記録の長さが 64 ビットになる版。
        constexpr std::uint32_t kMinVersion = 7000;
        constexpr std::uint32_t kMaxVersion = 7999;
        constexpr std::uint32_t kWideRecordVersion = 7500;

        /// @brief ノードの記録の頭の長さ（終わりの位置、値の数、値の並びの長さ（32 ビットか 64 ビットが 3 つ）と、名前の長さの 1 バイト）。
        constexpr std::size_t kNarrowRecordHeadSize = 13;
        constexpr std::size_t kWideRecordHeadSize = 25;

        /// @brief 入れ子の深さの上限（実物は 6 段ほど。壊れた列で、再帰でスタックを使い切らないため）。
        constexpr std::uint32_t kMaxDepth = 32;

        /// @brief ノードの数と値の数の上限（木にすると、ファイルより大きくなる。壊れた列で大きく確保しないため）。
        constexpr std::uint64_t kMaxNodeCount = 2'000'000;
        constexpr std::uint64_t kMaxPropertyCount = 8'000'000;

        /// @brief 配列の合計の上限（持つ形（1 つ 8 バイト）のバイトの数）。
        constexpr std::uint64_t kMaxTotalArrayBytes = 1024ull * 1024ull * 1024ull;

        /// @brief 値の並びを先に確保する数の上限（数は確かめてあるが、読みながら足すので、少しだけ先に取る）。
        constexpr std::uint64_t kMaxReservedPropertyCount = 16;

        /// @brief バイトの列を、位置を進めながらノードの木に読む。最初の失敗の理由と位置を持つ。
        class Reader final {
        public:
            explicit Reader(std::span<const std::byte> bytes) : m_bytes(bytes) {}

            /// @brief 頭と、いちばん上のノードの並びを読む。
            [[nodiscard]] bool Read(FbxDocument& document) {
                if (!ReadHeader()) {
                    return false;
                }
                document.m_version = m_version;
                std::size_t position = kHeaderSize;
                // いちばん上の並びは、終わりの印（全部 0 の記録）まで。印の後ろ（フッター）は読まない。印が無いままファイルが終わる物は、そこまでを読む
                while (position < m_bytes.size()) {
                    FbxNode node;
                    bool isNull = false;
                    if (!ReadNode(position, m_bytes.size(), 1, node, isNull)) {
                        return false;
                    }
                    if (isNull) {
                        break;
                    }
                    document.m_root.m_children.push_back(std::move(node));
                }
                return true;
            }

            [[nodiscard]] std::string TakeError() { return std::move(m_error); }
            [[nodiscard]] std::size_t GetErrorOffset() const { return m_errorOffset; }

        private:
            /// @brief 失敗の理由と位置を残す（最初の 1 つだけ）。
            /// @return いつも false（呼ぶ側が、そのまま返す）
            bool Fail(std::size_t offset, std::string reason) {
                if (m_error.empty()) {
                    m_error = std::move(reason);
                    m_errorOffset = offset;
                }
                return false;
            }

            /// @brief position から、下の位のバイトが先の値を読む（範囲は呼ぶ側が確かめてある）。
            template <class T>
            [[nodiscard]] T Load(std::size_t position) const {
                T value{};
                std::memcpy(&value, m_bytes.data() + position, sizeof(T));
                return value;
            }

            [[nodiscard]] bool ReadHeader() {
                if (m_bytes.size() < kHeaderSize || std::memcmp(m_bytes.data(), kMagic.data(), kMagic.size()) != 0) {
                    const bool isAscii = m_bytes.size() >= kAsciiMagic.size() && std::memcmp(m_bytes.data(), kAsciiMagic.data(), kAsciiMagic.size()) == 0;
                    return Fail(0, isAscii ? "the file is an ASCII FBX (export it as a binary FBX 7.x)" : "the file does not start with the binary FBX header");
                }
                m_version = Load<std::uint32_t>(kVersionOffset);
                if (m_version < kMinVersion || m_version > kMaxVersion) {
                    return Fail(kVersionOffset, std::format("FBX version {} is not supported (export it as a binary FBX 7.x)", m_version));
                }
                m_isWide = m_version >= kWideRecordVersion;
                return true;
            }

            /// @brief 1 つのノードの記録（と、その値と子）を読む。
            /// @param position 記録の頭（読んだ分だけ進む）
            /// @param limit    この記録が収まる範囲の終わり（親の終わりの位置。いちばん上はファイルの終わり）
            /// @param depth    入れ子の深さ（いちばん上が 1）
            /// @param node     読んだノード（isNull が true なら触らない）
            /// @param isNull   終わりの印（全部 0 の記録）だったか
            [[nodiscard]] bool ReadNode(std::size_t& position, std::size_t limit, std::uint32_t depth, FbxNode& node, bool& isNull) {
                const std::size_t recordStart = position;
                const std::size_t headSize = m_isWide ? kWideRecordHeadSize : kNarrowRecordHeadSize;
                if (limit - position < headSize) {
                    return Fail(recordStart, "a node record is cut off");
                }
                std::uint64_t endOffset = 0;
                std::uint64_t propertyCount = 0;
                std::uint64_t propertyListLength = 0;
                if (m_isWide) {
                    endOffset = Load<std::uint64_t>(position);
                    propertyCount = Load<std::uint64_t>(position + 8);
                    propertyListLength = Load<std::uint64_t>(position + 16);
                }
                else {
                    endOffset = Load<std::uint32_t>(position);
                    propertyCount = Load<std::uint32_t>(position + 4);
                    propertyListLength = Load<std::uint32_t>(position + 8);
                }
                const std::size_t nameLength = std::to_integer<std::size_t>(m_bytes[position + headSize - 1]);
                position += headSize;
                if (endOffset == 0) {
                    if (propertyCount != 0 || propertyListLength != 0 || nameLength != 0) {
                        return Fail(recordStart, "a null record has values");
                    }
                    isNull = true;
                    return true;
                }
                isNull = false;
                ++m_nodeCount;
                if (m_nodeCount > kMaxNodeCount) {
                    return Fail(recordStart, "the file has too many nodes");
                }
                // 終わりの位置は、名前の後ろから、親の終わりまでの間
                if (endOffset > limit || endOffset < position || endOffset - position < nameLength) {
                    return Fail(recordStart, "the end offset of a node is out of range");
                }
                const std::size_t end = static_cast<std::size_t>(endOffset);
                node.m_name.assign(reinterpret_cast<const char*>(m_bytes.data() + position), nameLength);
                position += nameLength;
                if (propertyListLength > end - position) {
                    return Fail(recordStart, "the property list of a node is out of range");
                }
                const std::size_t propertiesEnd = position + static_cast<std::size_t>(propertyListLength);
                // 値は 1 つ 2 バイト以上なので、数が並びの長さを超える記録は読まない。値は読めた分だけ足す（壊れた数で大きく確保しない）
                if (propertyCount > propertyListLength) {
                    return Fail(recordStart, "a node has more properties than its property list can hold");
                }
                m_propertyCount += propertyCount;
                if (m_propertyCount > kMaxPropertyCount) {
                    return Fail(recordStart, "the file has too many properties");
                }
                node.m_properties.reserve(static_cast<std::size_t>(std::min(propertyCount, kMaxReservedPropertyCount)));
                for (std::uint64_t i = 0; i < propertyCount; ++i) {
                    FbxProperty property;
                    if (!ReadProperty(position, propertiesEnd, property)) {
                        return false;
                    }
                    node.m_properties.push_back(std::move(property));
                }
                if (position != propertiesEnd) {
                    return Fail(position, "the properties of a node do not fill its property list");
                }
                // 子の並び（終わりの印まで。値だけのノードには、印も無い）
                while (position < end) {
                    if (depth >= kMaxDepth) {
                        return Fail(position, "the nodes are nested too deeply");
                    }
                    FbxNode child;
                    bool isChildNull = false;
                    if (!ReadNode(position, end, depth + 1, child, isChildNull)) {
                        return false;
                    }
                    if (isChildNull) {
                        break;
                    }
                    node.m_children.push_back(std::move(child));
                }
                if (position != end) {
                    return Fail(position, "the children of a node do not end at its end offset");
                }
                return true;
            }

            /// @brief 幅の決まった 1 つの値を読む（整数は 64 ビットに、実数は double にそろえる）。
            template <class T>
            [[nodiscard]] bool ReadScalar(std::size_t& position, std::size_t end, FbxProperty& property) {
                if (end - position < sizeof(T)) {
                    return Fail(position, "a property is cut off");
                }
                const T value = Load<T>(position);
                position += sizeof(T);
                if constexpr (std::is_floating_point_v<T>) {
                    property.m_value = static_cast<double>(value);
                }
                else {
                    property.m_value = static_cast<std::int64_t>(value);
                }
                return true;
            }

            /// @brief 1 つの値（型の印と中身）を読む。
            /// @param position 型の印の位置（読んだ分だけ進む）
            /// @param end      値の並びの終わり
            [[nodiscard]] bool ReadProperty(std::size_t& position, std::size_t end, FbxProperty& property) {
                if (position >= end) {
                    return Fail(position, "a property is cut off");
                }
                const std::size_t start = position;
                const char type = static_cast<char>(std::to_integer<unsigned char>(m_bytes[position]));
                ++position;
                property.m_type = type;
                switch (type) {
                case 'Y':
                    return ReadScalar<std::int16_t>(position, end, property);
                case 'C':
                    // 1 バイトの値をそのまま持つ（真偽の 0 と 1 のほかに、Model の Shading の 'T' のような 1 文字も、この型で入る）
                    return ReadScalar<std::uint8_t>(position, end, property);
                case 'I':
                    return ReadScalar<std::int32_t>(position, end, property);
                case 'L':
                    return ReadScalar<std::int64_t>(position, end, property);
                case 'F':
                    return ReadScalar<float>(position, end, property);
                case 'D':
                    return ReadScalar<double>(position, end, property);
                case 'S':
                case 'R': {
                    if (end - position < sizeof(std::uint32_t)) {
                        return Fail(start, "a string is cut off");
                    }
                    const std::uint32_t length = Load<std::uint32_t>(position);
                    position += sizeof(std::uint32_t);
                    if (length > end - position) {
                        return Fail(start, "a string is out of range");
                    }
                    property.m_value = std::string(reinterpret_cast<const char*>(m_bytes.data() + position), length);
                    position += length;
                    return true;
                }
                case 'f':
                case 'd':
                case 'l':
                case 'i':
                case 'b':
                    return ReadArray(type, start, position, end, property);
                default:
                    return Fail(start, std::format("a property has an unknown type 0x{:02X}", static_cast<unsigned int>(static_cast<unsigned char>(type))));
                }
            }

            /// @brief 配列（数、詰め方、ファイルの中の長さ、中身）を読む。
            /// @param type     型の印（'f' 'd' 'l' 'i' 'b'）
            /// @param start    型の印の位置（失敗の位置に使う）
            /// @param position 数の欄の位置（読んだ分だけ進む）
            [[nodiscard]] bool ReadArray(char type, std::size_t start, std::size_t& position, std::size_t end, FbxProperty& property) {
                constexpr std::size_t kArrayHeadSize = 12;
                if (end - position < kArrayHeadSize) {
                    return Fail(start, "an array is cut off");
                }
                const std::uint32_t count = Load<std::uint32_t>(position);
                const std::uint32_t encoding = Load<std::uint32_t>(position + 4);
                const std::uint32_t storedLength = Load<std::uint32_t>(position + 8);
                position += kArrayHeadSize;
                if (storedLength > end - position) {
                    return Fail(start, "an array is out of range");
                }
                // 要素の大きさ（d と l は 8 バイト、b は 1 バイト、f と i は 4 バイト）
                std::size_t elementSize = 4;
                if (type == 'd' || type == 'l') {
                    elementSize = 8;
                }
                else if (type == 'b') {
                    elementSize = 1;
                }
                const std::uint64_t decodedSize = static_cast<std::uint64_t>(count) * elementSize;
                if (encoding != 0 && encoding != 1) {
                    return Fail(start, std::format("an array has an unknown encoding {}", encoding));
                }
                if (encoding == 0 && decodedSize != storedLength) {
                    return Fail(start, "the length of an array does not match its count");
                }
                // 持つ形（1 つ 8 バイト）の合計で上限を見る（確保の前）
                m_totalArrayBytes += static_cast<std::uint64_t>(count) * sizeof(std::int64_t);
                if (m_totalArrayBytes > kMaxTotalArrayBytes) {
                    return Fail(start, "the arrays are larger than 1 GiB in total");
                }
                const std::span<const std::uint8_t> stored(reinterpret_cast<const std::uint8_t*>(m_bytes.data() + position), storedLength);
                position += storedLength;
                InflateResult inflated;
                std::span<const std::uint8_t> decoded = stored;
                if (encoding == 1) {
                    // 解いた後の大きさは 数 × 要素の大きさ。列から出せない大きさは、InflateZlib が確保の前に断る
                    inflated = InflateZlib(stored, static_cast<std::size_t>(decodedSize));
                    if (!inflated.IsOk()) {
                        return Fail(start, std::format("an array cannot be inflated ({})", inflated.m_error));
                    }
                    decoded = inflated.m_bytes;
                }
                if (type == 'f' || type == 'd') {
                    std::vector<double> values(count);
                    if (type == 'd') {
                        if (count != 0) {
                            std::memcpy(values.data(), decoded.data(), decoded.size());
                        }
                    }
                    else {
                        for (std::size_t i = 0; i < values.size(); ++i) {
                            float value = 0.0f;
                            std::memcpy(&value, decoded.data() + i * sizeof(float), sizeof(float));
                            values[i] = static_cast<double>(value);
                        }
                    }
                    property.m_value = std::move(values);
                    return true;
                }
                std::vector<std::int64_t> values(count);
                if (type == 'l') {
                    if (count != 0) {
                        std::memcpy(values.data(), decoded.data(), decoded.size());
                    }
                }
                else if (type == 'i') {
                    for (std::size_t i = 0; i < values.size(); ++i) {
                        std::int32_t value = 0;
                        std::memcpy(&value, decoded.data() + i * sizeof(std::int32_t), sizeof(std::int32_t));
                        values[i] = value;
                    }
                }
                else {
                    // 1 バイトの値をそのまま持つ（'C' の型と同じ）
                    for (std::size_t i = 0; i < values.size(); ++i) {
                        values[i] = decoded[i];
                    }
                }
                property.m_value = std::move(values);
                return true;
            }

            std::span<const std::byte> m_bytes;
            std::uint32_t m_version = 0;
            bool m_isWide = false;               ///< ノードの記録の長さが 64 ビットか（版 7500 から）
            std::uint64_t m_nodeCount = 0;       ///< 読んだノードの数
            std::uint64_t m_propertyCount = 0;   ///< 読んだ（読もうとした）値の数
            std::uint64_t m_totalArrayBytes = 0; ///< 読んだ配列の、持つ形のバイトの数の合計
            std::string m_error;                 ///< 最初の失敗の理由
            std::size_t m_errorOffset = 0;       ///< 最初の失敗の位置
        };
    } // namespace

    std::optional<std::int64_t> FbxProperty::TryGetInteger() const {
        if (const std::int64_t* value = std::get_if<std::int64_t>(&m_value)) {
            return *value;
        }
        return std::nullopt;
    }

    std::optional<double> FbxProperty::TryGetNumber() const {
        if (const double* value = std::get_if<double>(&m_value)) {
            return *value;
        }
        if (const std::int64_t* value = std::get_if<std::int64_t>(&m_value)) {
            return static_cast<double>(*value);
        }
        return std::nullopt;
    }

    const std::string* FbxProperty::TryGetString() const { return std::get_if<std::string>(&m_value); }

    const std::vector<std::int64_t>* FbxProperty::TryGetIntegers() const { return std::get_if<std::vector<std::int64_t>>(&m_value); }

    const std::vector<double>* FbxProperty::TryGetReals() const { return std::get_if<std::vector<double>>(&m_value); }

    const FbxNode* FbxNode::FindChild(std::string_view name) const {
        for (const FbxNode& child : m_children) {
            if (child.m_name == name) {
                return &child;
            }
        }
        return nullptr;
    }

    std::optional<std::int64_t> FbxNode::TryGetInteger(std::size_t index) const {
        return index < m_properties.size() ? m_properties[index].TryGetInteger() : std::nullopt;
    }

    std::optional<double> FbxNode::TryGetNumber(std::size_t index) const {
        return index < m_properties.size() ? m_properties[index].TryGetNumber() : std::nullopt;
    }

    std::string_view FbxNode::GetString(std::size_t index) const {
        if (index < m_properties.size()) {
            if (const std::string* text = m_properties[index].TryGetString()) {
                return *text;
            }
        }
        return {};
    }

    const std::vector<std::int64_t>* FbxNode::FindChildIntegers(std::string_view name) const {
        const FbxNode* child = FindChild(name);
        return child != nullptr && !child->m_properties.empty() ? child->m_properties.front().TryGetIntegers() : nullptr;
    }

    const std::vector<double>* FbxNode::FindChildReals(std::string_view name) const {
        const FbxNode* child = FindChild(name);
        return child != nullptr && !child->m_properties.empty() ? child->m_properties.front().TryGetReals() : nullptr;
    }

    std::string_view FbxNode::FindChildString(std::string_view name) const {
        const FbxNode* child = FindChild(name);
        return child != nullptr ? child->GetString(0) : std::string_view{};
    }

    FbxBinaryResult ReadFbxBinary(std::span<const std::byte> bytes) {
        FbxBinaryResult result;
        FbxDocument document;
        Reader reader(bytes);
        if (reader.Read(document)) {
            result.m_document = std::move(document);
        }
        else {
            result.m_errorOffset = reader.GetErrorOffset();
            result.m_error = reader.TakeError();
        }
        return result;
    }
} // namespace Engine
