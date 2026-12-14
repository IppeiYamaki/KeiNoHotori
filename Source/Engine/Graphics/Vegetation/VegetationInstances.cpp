#include "Engine/Graphics/Vegetation/VegetationInstances.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief 0〜1 を 8 ビットにする（範囲の外は収める。NaN は 0）。
        [[nodiscard]] std::uint32_t ToUnorm8(float value) {
            const float clamped = std::isnan(value) ? 0.0f : std::clamp(value, 0.0f, 1.0f);
            return static_cast<std::uint32_t>(std::lround(clamped * 255.0f));
        }

        /// @brief −1〜1 を符号つきの 8 ビット（−127〜127。2 の補数の下の 8 ビット）にする（範囲の外は収める。NaN は 0）。
        [[nodiscard]] std::uint32_t ToSnorm8(float value) {
            const float clamped = std::isnan(value) ? 0.0f : std::clamp(value, -1.0f, 1.0f);
            return static_cast<std::uint32_t>(std::lround(clamped * 127.0f)) & 0xFFu;
        }

        /// @brief 符号つきの 8 ビット（下の 8 ビット）を −1〜1 に戻す（−128 は −1 に収める）。
        [[nodiscard]] float FromSnorm8(std::uint32_t bits) {
            const int value = static_cast<int>(static_cast<std::int8_t>(static_cast<std::uint8_t>(bits & 0xFFu)));
            return std::max(static_cast<float>(value) / 127.0f, -1.0f);
        }

        /// @brief 最初の置いてよくない 1 本の番号（無ければ instances の数）。
        [[nodiscard]] std::size_t FindInvalidInstance(std::span<const VegetationInstance> instances) {
            const auto found = std::find_if(instances.begin(), instances.end(), [](const VegetationInstance& instance) { return !IsValidVegetationInstance(instance); });
            return static_cast<std::size_t>(found - instances.begin());
        }
    } // namespace

    std::uint32_t PackVegetationInstanceExtras(const VegetationInstanceExtras& extras) {
        const std::uint32_t variant = std::min<std::uint32_t>(extras.m_variant, 255u);
        const std::uint32_t color = ToUnorm8(extras.m_colorVariation * 0.5f + 0.5f);
        const std::uint32_t phase = ToUnorm8(extras.m_windPhase);
        return variant | (color << 8) | (phase << 16) | (static_cast<std::uint32_t>(extras.m_flags) << 24);
    }

    VegetationInstanceExtras UnpackVegetationInstanceExtras(std::uint32_t packed) {
        VegetationInstanceExtras extras;
        extras.m_variant = packed & 0xFFu;
        extras.m_colorVariation = static_cast<float>((packed >> 8) & 0xFFu) / 255.0f * 2.0f - 1.0f;
        extras.m_windPhase = static_cast<float>((packed >> 16) & 0xFFu) / 255.0f;
        extras.m_flags = static_cast<std::uint8_t>(packed >> 24);
        return extras;
    }

    std::uint32_t PackVegetationInstanceBurnAndTilt(const VegetationInstanceBurnAndTilt& value) {
        const float burn = std::isnan(value.m_burn) ? 0.0f : std::clamp(value.m_burn, 0.0f, 1.0f);
        const auto packedBurn = static_cast<std::uint32_t>(std::lround(burn * 65535.0f));
        // 上向きの軸は、長さ 1 に直してから x と z を詰める（長さが 0 か有限でなければ、まっすぐ）
        const float length = value.m_up.Length();
        float upX = 0.0f;
        float upZ = 0.0f;
        if (std::isfinite(length) && length > 0.0f) {
            upX = value.m_up.x / length;
            upZ = value.m_up.z / length;
        }
        return packedBurn | (ToSnorm8(upX) << 16) | (ToSnorm8(upZ) << 24);
    }

    VegetationInstanceBurnAndTilt UnpackVegetationInstanceBurnAndTilt(std::uint32_t packed) {
        VegetationInstanceBurnAndTilt value;
        value.m_burn = static_cast<float>(packed & 0xFFFFu) / 65535.0f;
        float upX = FromSnorm8((packed >> 16) & 0xFFu);
        float upZ = FromSnorm8((packed >> 24) & 0xFFu);
        // x と z を別々に丸めたので、長さが 1 をわずかに超えることがある（そのときは、水平の向きに収める）
        const float horizontalSquared = upX * upX + upZ * upZ;
        if (horizontalSquared > 1.0f) {
            const float scale = 1.0f / std::sqrt(horizontalSquared);
            upX *= scale;
            upZ *= scale;
        }
        value.m_up = Vector3(upX, std::sqrt(std::max(0.0f, 1.0f - upX * upX - upZ * upZ)), upZ);
        return value;
    }

    bool IsValidVegetationInstance(const VegetationInstance& instance) {
        return std::isfinite(instance.m_position.x) && std::isfinite(instance.m_position.y) && std::isfinite(instance.m_position.z) && std::isfinite(instance.m_yaw) &&
               std::isfinite(instance.m_scale) && instance.m_scale >= 0.0f && instance.m_age >= 0.0f && instance.m_age <= 1.0f; // 年齢の NaN は、比べが false になって外れる
    }

    Vector3 RotateVegetationVector(const Vector3& direction, float yaw, const Vector3& up) {
        // Y 軸の周りの回転（+Z が +X へ回る向き。行ベクトルに右から掛ける回転の行列と同じ）
        const float yawSin = std::sin(yaw);
        const float yawCos = std::cos(yaw);
        const Vector3 yawed(direction.x * yawCos + direction.z * yawSin, direction.y, -direction.x * yawSin + direction.z * yawCos);
        // Y 軸を up へ最短で倒す回転（軸は Y × up、角の cos は up.y）の、X 軸と Z 軸の行き先。Y 軸の行き先は up。up.y は 0 以上なので、割る数は 1 以上
        const float k = 1.0f / (1.0f + up.y);
        const Vector3 axisX(1.0f - up.x * up.x * k, -up.x, -up.x * up.z * k);
        const Vector3 axisZ(-up.x * up.z * k, -up.z, 1.0f - up.z * up.z * k);
        return axisX * yawed.x + up * yawed.y + axisZ * yawed.z;
    }

    Matrix MakeVegetationInstanceMatrix(const VegetationInstance& instance) {
        const Vector3 up = UnpackVegetationInstanceBurnAndTilt(instance.m_burnAndTilt).m_up;
        // 行は、形の X・Y・Z 軸の行き先（大きさを掛けた物）と、位置
        const Vector3 rows[3] = { RotateVegetationVector(Vector3::Right(), instance.m_yaw, up) * instance.m_scale, RotateVegetationVector(Vector3::Up(), instance.m_yaw, up) * instance.m_scale,
            RotateVegetationVector(Vector3::Forward(), instance.m_yaw, up) * instance.m_scale };
        Matrix matrix = Matrix::Identity();
        for (int row = 0; row < 3; ++row) {
            matrix.Set(row, 0, rows[row].x);
            matrix.Set(row, 1, rows[row].y);
            matrix.Set(row, 2, rows[row].z);
        }
        matrix.Set(3, 0, instance.m_position.x);
        matrix.Set(3, 1, instance.m_position.y);
        matrix.Set(3, 2, instance.m_position.z);
        return matrix;
    }

    bool VegetationInstanceTable::SetInstances(std::span<const VegetationInstance> instances) {
        if (instances.size() > kMaxInstances) {
            ENGINE_LOG_ERROR(std::format("failed: vegetation instance count {} exceeds {}.", instances.size(), kMaxInstances));
            return false;
        }
        if (const std::size_t invalid = FindInvalidInstance(instances); invalid < instances.size()) {
            ENGINE_LOG_ERROR(std::format("failed: vegetation instance {} is not valid (position and yaw must be finite, scale 0 or more, age 0 to 1).", invalid));
            return false;
        }
        m_instances.assign(instances.begin(), instances.end());
        m_dirtyRanges.clear();
        if (!m_instances.empty()) {
            m_dirtyRanges.push_back({ 0, GetInstanceCount() });
        }
        return true;
    }

    bool VegetationInstanceTable::WriteInstances(std::uint32_t first, std::span<const VegetationInstance> instances) {
        if (static_cast<std::uint64_t>(first) + instances.size() > m_instances.size()) {
            ENGINE_LOG_ERROR(std::format("failed: vegetation instances {} to {} are outside the table ({} instances).", first,
                static_cast<std::uint64_t>(first) + instances.size(), m_instances.size()));
            return false;
        }
        if (const std::size_t invalid = FindInvalidInstance(instances); invalid < instances.size()) {
            ENGINE_LOG_ERROR(std::format("failed: vegetation instance {} is not valid (position and yaw must be finite, scale 0 or more, age 0 to 1).",
                static_cast<std::uint64_t>(first) + invalid));
            return false;
        }
        if (instances.empty()) {
            return true;
        }
        std::copy(instances.begin(), instances.end(), m_instances.begin() + first);
        AddDirtyRange({ first, static_cast<std::uint32_t>(instances.size()) });
        return true;
    }

    bool VegetationInstanceTable::ResizeInstances(std::uint32_t count) {
        if (count > kMaxInstances) {
            ENGINE_LOG_ERROR(std::format("failed: vegetation instance count {} exceeds {}.", count, kMaxInstances));
            return false;
        }
        const std::uint32_t previous = GetInstanceCount();
        VegetationInstance hidden;
        hidden.m_scale = 0.0f;
        m_instances.resize(count, hidden);
        if (count > previous) {
            AddDirtyRange({ previous, count - previous });
        }
        return true;
    }

    std::vector<VegetationInstanceRange> VegetationInstanceTable::TakeDirtyRanges() {
        MergeDirtyRanges();
        return std::exchange(m_dirtyRanges, {});
    }

    void VegetationInstanceTable::MarkDirty(const VegetationInstanceRange& range) {
        // 今の数の外を切る（足し算が 32 ビットを超えないように、64 ビットで比べる）
        const std::uint32_t count = GetInstanceCount();
        if (range.m_first >= count || range.m_count == 0) {
            return;
        }
        const std::uint64_t end = std::min<std::uint64_t>(static_cast<std::uint64_t>(range.m_first) + range.m_count, count);
        AddDirtyRange({ range.m_first, static_cast<std::uint32_t>(end - range.m_first) });
    }

    void VegetationInstanceTable::AddDirtyRange(const VegetationInstanceRange& range) {
        m_dirtyRanges.push_back(range);
        if (m_dirtyRanges.size() < kMaxPendingDirtyRanges) {
            return;
        }
        // 取り出されないまま書き換えが続いている（止めてある Component など）。まとめて、列が増え続けないようにする
        MergeDirtyRanges();
        if (m_dirtyRanges.size() > kMaxPendingDirtyRanges / 2) {
            // 離れた所を 1 本ずつ書き換えていて、まとまらない。全部を包む 1 つの範囲にする（間の変わっていない所も写すことになるが、中身は同じ）
            const std::uint32_t first = m_dirtyRanges.front().m_first;
            const std::uint32_t end = m_dirtyRanges.back().m_first + m_dirtyRanges.back().m_count;
            m_dirtyRanges.assign(1, VegetationInstanceRange{ first, end - first });
        }
    }

    void VegetationInstanceTable::MergeDirtyRanges() {
        // 今の数の外を切り、空になった範囲を捨てる（減らした後に残った範囲）
        const std::uint32_t count = GetInstanceCount();
        for (VegetationInstanceRange& range : m_dirtyRanges) {
            const std::uint32_t end = std::min(range.m_first + range.m_count, count);
            range.m_count = range.m_first < end ? end - range.m_first : 0;
        }
        std::erase_if(m_dirtyRanges, [](const VegetationInstanceRange& range) { return range.m_count == 0; });
        std::sort(m_dirtyRanges.begin(), m_dirtyRanges.end(), [](const VegetationInstanceRange& lhs, const VegetationInstanceRange& rhs) { return lhs.m_first < rhs.m_first; });
        // 重なりと隣り合いをまとめる（前から詰める）
        std::size_t mergedCount = 0;
        for (const VegetationInstanceRange& range : m_dirtyRanges) {
            if (mergedCount > 0 && range.m_first <= m_dirtyRanges[mergedCount - 1].m_first + m_dirtyRanges[mergedCount - 1].m_count) {
                VegetationInstanceRange& last = m_dirtyRanges[mergedCount - 1];
                last.m_count = std::max(last.m_first + last.m_count, range.m_first + range.m_count) - last.m_first;
                continue;
            }
            m_dirtyRanges[mergedCount++] = range;
        }
        m_dirtyRanges.resize(mergedCount);
    }
} // namespace Engine
