#include "Engine/Graphics/Procedural/TreeVertexPacking.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace Engine {
    namespace {
        /// @brief 0〜1 を 8 ビットにする（範囲の外は収める。NaN は 0）。
        [[nodiscard]] std::uint8_t ToUnorm8(float value) {
            const float clamped = std::isnan(value) ? 0.0f : std::clamp(value, 0.0f, 1.0f);
            return static_cast<std::uint8_t>(std::lround(clamped * 255.0f));
        }

        /// @brief 0〜1 を 10 ビットにする（範囲の外は収める。NaN は 0）。
        [[nodiscard]] std::uint32_t ToUnorm10(float value) {
            const float clamped = std::isnan(value) ? 0.0f : std::clamp(value, 0.0f, 1.0f);
            return static_cast<std::uint32_t>(std::lround(clamped * 1023.0f));
        }

        [[nodiscard]] float FromUnorm8(std::uint8_t value) { return static_cast<float>(value) / 255.0f; }
        [[nodiscard]] float FromUnorm10(std::uint32_t value) { return static_cast<float>(value & 0x3FFu) / 1023.0f; }
    } // namespace

    std::uint16_t FloatToHalf(float value) {
        const auto bits = std::bit_cast<std::uint32_t>(value);
        const std::uint32_t sign = (bits >> 16) & 0x8000u;
        const std::uint32_t exponent = (bits >> 23) & 0xFFu;
        std::uint32_t mantissa = bits & 0x7FFFFFu;
        if (exponent == 0xFFu) {
            return static_cast<std::uint16_t>(sign | 0x7C00u | (mantissa != 0 ? 0x200u : 0u)); // 無限大と NaN
        }
        const int halfExponent = static_cast<int>(exponent) - 127 + 15;
        if (halfExponent >= 31) {
            return static_cast<std::uint16_t>(sign | 0x7C00u); // 大きすぎる値は無限大
        }
        if (halfExponent <= 0) {
            // half の非正規化数か 0（float の暗黙の 1 を足してから、指数の分だけずらす）
            if (halfExponent < -10) {
                return static_cast<std::uint16_t>(sign);
            }
            mantissa |= 0x800000u;
            const auto shift = static_cast<std::uint32_t>(14 - halfExponent);
            std::uint32_t halfMantissa = mantissa >> shift;
            const std::uint32_t remainder = mantissa & ((1u << shift) - 1u);
            const std::uint32_t halfway = 1u << (shift - 1u);
            if (remainder > halfway || (remainder == halfway && (halfMantissa & 1u) != 0)) {
                ++halfMantissa; // 繰り上がって正規化数の最小になってもよい
            }
            return static_cast<std::uint16_t>(sign | halfMantissa);
        }
        std::uint32_t result = sign | (static_cast<std::uint32_t>(halfExponent) << 10) | (mantissa >> 13);
        const std::uint32_t remainder = mantissa & 0x1FFFu;
        if (remainder > 0x1000u || (remainder == 0x1000u && (result & 1u) != 0)) {
            ++result; // 繰り上がりは指数へ（最大を超えれば無限大になる）
        }
        return static_cast<std::uint16_t>(result);
    }

    float HalfToFloat(std::uint16_t half) {
        const std::uint32_t sign = (static_cast<std::uint32_t>(half) & 0x8000u) << 16;
        const std::uint32_t exponent = (static_cast<std::uint32_t>(half) >> 10) & 0x1Fu;
        const std::uint32_t mantissa = static_cast<std::uint32_t>(half) & 0x3FFu;
        if (exponent == 0) {
            const float magnitude = std::ldexp(static_cast<float>(mantissa), -24); // 非正規化数（と 0）
            return sign != 0 ? -magnitude : magnitude;
        }
        if (exponent == 31) {
            return std::bit_cast<float>(sign | 0x7F800000u | (mantissa << 13));
        }
        return std::bit_cast<float>(sign | ((exponent - 15 + 127) << 23) | (mantissa << 13));
    }

    TreePackedVertex PackTreeVertex(const TreeVertex& vertex) {
        TreePackedVertex packed;
        packed.m_center = { vertex.m_center.x, vertex.m_center.y, vertex.m_center.z };
        packed.m_offset = { FloatToHalf(vertex.m_offset.x), FloatToHalf(vertex.m_offset.y), FloatToHalf(vertex.m_offset.z) };
        packed.m_tipFraction = FloatToHalf(vertex.m_tipFraction);
        const auto kind = static_cast<std::uint32_t>(std::clamp(std::lround(vertex.m_kind), 0L, 3L));
        packed.m_normalKind = ToUnorm10(vertex.m_normal.x * 0.5f + 0.5f) | (ToUnorm10(vertex.m_normal.y * 0.5f + 0.5f) << 10) |
                              (ToUnorm10(vertex.m_normal.z * 0.5f + 0.5f) << 20) | (kind << 30);
        packed.m_anchorDelta = { FloatToHalf(vertex.m_anchor.x - vertex.m_center.x), FloatToHalf(vertex.m_anchor.y - vertex.m_center.y),
            FloatToHalf(vertex.m_anchor.z - vertex.m_center.z) };
        packed.m_colorValue = FloatToHalf(vertex.m_colorValue);
        packed.m_life = { FloatToHalf(vertex.m_growStart), FloatToHalf(vertex.m_growEnd), FloatToHalf(vertex.m_death), FloatToHalf(vertex.m_random) };
        packed.m_wind = { ToUnorm8(vertex.m_branchWeight / kTreeMaxBranchWeight), ToUnorm8(vertex.m_phase), ToUnorm8(vertex.m_leafWeight), ToUnorm8(vertex.m_shade) };
        packed.m_texCoord = { vertex.m_texCoord.x, vertex.m_texCoord.y };
        packed.m_trunkWeight = FloatToHalf(vertex.m_trunkWeight);
        return packed;
    }

    TreeVertex UnpackTreeVertex(const TreePackedVertex& packed) {
        TreeVertex vertex;
        vertex.m_center = Vector3(packed.m_center[0], packed.m_center[1], packed.m_center[2]);
        vertex.m_offset = Vector3(HalfToFloat(packed.m_offset[0]), HalfToFloat(packed.m_offset[1]), HalfToFloat(packed.m_offset[2]));
        vertex.m_tipFraction = HalfToFloat(packed.m_tipFraction);
        vertex.m_normal = Vector3(FromUnorm10(packed.m_normalKind) * 2.0f - 1.0f, FromUnorm10(packed.m_normalKind >> 10) * 2.0f - 1.0f,
            FromUnorm10(packed.m_normalKind >> 20) * 2.0f - 1.0f);
        vertex.m_kind = static_cast<float>(packed.m_normalKind >> 30);
        vertex.m_anchor = vertex.m_center + Vector3(HalfToFloat(packed.m_anchorDelta[0]), HalfToFloat(packed.m_anchorDelta[1]), HalfToFloat(packed.m_anchorDelta[2]));
        vertex.m_colorValue = HalfToFloat(packed.m_colorValue);
        vertex.m_growStart = HalfToFloat(packed.m_life[0]);
        vertex.m_growEnd = HalfToFloat(packed.m_life[1]);
        vertex.m_death = HalfToFloat(packed.m_life[2]);
        vertex.m_random = HalfToFloat(packed.m_life[3]);
        vertex.m_branchWeight = FromUnorm8(packed.m_wind[0]) * kTreeMaxBranchWeight;
        vertex.m_phase = FromUnorm8(packed.m_wind[1]);
        vertex.m_leafWeight = FromUnorm8(packed.m_wind[2]);
        vertex.m_shade = FromUnorm8(packed.m_wind[3]);
        vertex.m_texCoord = Vector2(packed.m_texCoord[0], packed.m_texCoord[1]);
        vertex.m_trunkWeight = HalfToFloat(packed.m_trunkWeight);
        return vertex;
    }

    std::vector<TreePackedVertex> PackTreeVertices(std::span<const TreeVertex> vertices) {
        std::vector<TreePackedVertex> packed;
        packed.reserve(vertices.size());
        for (const TreeVertex& vertex : vertices) {
            packed.push_back(PackTreeVertex(vertex));
        }
        return packed;
    }
} // namespace Engine
