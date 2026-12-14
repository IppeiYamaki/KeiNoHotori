#include "Game/River/RiverShallowWater.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace {
    /// @brief 1 つの面の流束（深さ、x の運動量、z の運動量）。
    using Flux = std::array<float, 3>;

    /// @brief 面の法線の向きの HLL の流束（法線の向きの速さを un、横の速さを ut として、[h·un, h·un² + g h²/2, h·un·ut] を返す）。
    [[nodiscard]] Flux ComputeHll(float hL, float unL, float utL, float hR, float unR, float utR) {
        constexpr float g = RiverShallowWater::kGravity;
        if (hL <= RiverShallowWater::kDryDepth && hR <= RiverShallowWater::kDryDepth) {
            return { 0.0f, 0.0f, 0.0f };
        }
        const float cL = std::sqrt(g * std::max(hL, 0.0f));
        const float cR = std::sqrt(g * std::max(hR, 0.0f));
        // 乾いた側の波の速さは、濡れた側から決める（乾いた床へ水が流れ出す面）
        float sL = 0.0f;
        float sR = 0.0f;
        if (hL <= RiverShallowWater::kDryDepth) {
            sL = unR - 2.0f * cR;
            sR = unR + cR;
        }
        else if (hR <= RiverShallowWater::kDryDepth) {
            sL = unL - cL;
            sR = unL + 2.0f * cL;
        }
        else {
            sL = std::min(unL - cL, unR - cR);
            sR = std::max(unL + cL, unR + cR);
        }
        const Flux fL{ hL * unL, hL * unL * unL + 0.5f * g * hL * hL, hL * unL * utL };
        const Flux fR{ hR * unR, hR * unR * unR + 0.5f * g * hR * hR, hR * unR * utR };
        if (sL >= 0.0f) {
            return fL;
        }
        if (sR <= 0.0f) {
            return fR;
        }
        const std::array<float, 3> uL{ hL, hL * unL, hL * utL };
        const std::array<float, 3> uR{ hR, hR * unR, hR * utR };
        Flux flux{};
        for (std::size_t k = 0; k < 3; ++k) {
            flux[k] = (sR * fL[k] - sL * fR[k] + sL * sR * (uR[k] - uL[k])) / (sR - sL);
        }
        return flux;
    }

    /// @brief 深さと運動量から速さ（乾いた所は 0。上限で切る）。
    [[nodiscard]] float Velocity(float h, float momentum) {
        if (h <= RiverShallowWater::kDryDepth) {
            return 0.0f;
        }
        return std::clamp(momentum / h, -RiverShallowWater::kMaxSpeed, RiverShallowWater::kMaxSpeed);
    }
} // namespace

bool RiverShallowWater::Create(const ValleyData& data, float cellSize, float margin, float inflow) {
    const std::size_t count = ValleyData::GetSampleCount();
    if (data.m_heights.size() != count || data.m_waterLevels.size() != count || !(cellSize >= 0.1f && cellSize <= 1.0f) || !(margin >= 0.0f) || !(inflow >= 0.0f)) {
        return false;
    }
    // 水のある範囲（谷の点）
    std::uint32_t minX = ValleyData::kSampleCountX;
    std::uint32_t maxX = 0;
    std::uint32_t minZ = ValleyData::kSampleCountZ;
    std::uint32_t maxZ = 0;
    for (std::uint32_t z = 0; z < ValleyData::kSampleCountZ; ++z) {
        for (std::uint32_t x = 0; x < ValleyData::kSampleCountX; ++x) {
            if (data.m_waterLevels[static_cast<std::size_t>(z) * ValleyData::kSampleCountX + x] != ValleyData::kNoWater) {
                minX = std::min(minX, x);
                maxX = std::max(maxX, x);
                minZ = std::min(minZ, z);
                maxZ = std::max(maxZ, z);
            }
        }
    }
    if (minX > maxX) {
        return false;
    }
    const float maxWorldX = static_cast<float>(ValleyData::kSampleCountX - 1) * ValleyData::kCellSize;
    const float maxWorldZ = static_cast<float>(ValleyData::kSampleCountZ - 1) * ValleyData::kCellSize;
    const float x0 = std::max(0.0f, static_cast<float>(minX) * ValleyData::kCellSize - margin);
    const float x1 = std::min(maxWorldX, static_cast<float>(maxX) * ValleyData::kCellSize + margin);
    const float z0 = std::max(0.0f, static_cast<float>(minZ) * ValleyData::kCellSize - margin);
    const float z1 = std::min(maxWorldZ, static_cast<float>(maxZ) * ValleyData::kCellSize + margin);
    const auto cellsX = static_cast<std::uint32_t>(std::floor((x1 - x0) / cellSize)) + 1;
    const auto cellsZ = static_cast<std::uint32_t>(std::floor((z1 - z0) / cellSize)) + 1;

    // 川床は谷の高さを双一次で補い、初めの深さは一番近い点の水位から
    const auto sampleHeight = [&data](float x, float z) {
        const float fx = std::clamp(x / ValleyData::kCellSize, 0.0f, static_cast<float>(ValleyData::kSampleCountX - 1));
        const float fz = std::clamp(z / ValleyData::kCellSize, 0.0f, static_cast<float>(ValleyData::kSampleCountZ - 1));
        const auto ix = std::min(static_cast<std::uint32_t>(fx), ValleyData::kSampleCountX - 2);
        const auto iz = std::min(static_cast<std::uint32_t>(fz), ValleyData::kSampleCountZ - 2);
        const float tx = fx - static_cast<float>(ix);
        const float tz = fz - static_cast<float>(iz);
        const auto at = [&data](std::uint32_t px, std::uint32_t pz) { return data.m_heights[static_cast<std::size_t>(pz) * ValleyData::kSampleCountX + px]; };
        const float a = at(ix, iz) + (at(ix + 1, iz) - at(ix, iz)) * tx;
        const float b = at(ix, iz + 1) + (at(ix + 1, iz + 1) - at(ix, iz + 1)) * tx;
        return a + (b - a) * tz;
    };
    std::vector<float> bed(static_cast<std::size_t>(cellsX) * cellsZ);
    std::vector<float> depth(bed.size(), 0.0f);
    for (std::uint32_t z = 0; z < cellsZ; ++z) {
        for (std::uint32_t x = 0; x < cellsX; ++x) {
            const float wx = x0 + static_cast<float>(x) * cellSize;
            const float wz = z0 + static_cast<float>(z) * cellSize;
            const std::size_t i = static_cast<std::size_t>(z) * cellsX + x;
            bed[i] = sampleHeight(wx, wz);
            const auto nx = static_cast<std::uint32_t>(std::lround(wx / ValleyData::kCellSize));
            const auto nz = static_cast<std::uint32_t>(std::lround(wz / ValleyData::kCellSize));
            const float level = data.m_waterLevels[static_cast<std::size_t>(std::min(nz, ValleyData::kSampleCountZ - 1)) * ValleyData::kSampleCountX +
                std::min(nx, ValleyData::kSampleCountX - 1)];
            if (level != ValleyData::kNoWater) {
                depth[i] = std::max(0.0f, level - bed[i]);
            }
        }
    }
    return CreateFromGrid(cellsX, cellsZ, cellSize, x0, z0, std::move(bed), std::move(depth), inflow, true);
}

bool RiverShallowWater::CreateFromGrid(std::uint32_t cellsX, std::uint32_t cellsZ, float cellSize, float originX, float originZ, std::vector<float> bed,
    std::vector<float> depth, float inflow, bool hasOutflow) {
    const std::size_t count = static_cast<std::size_t>(cellsX) * cellsZ;
    if (cellsX < 3 || cellsZ < 3 || bed.size() != count || depth.size() != count || !(cellSize > 0.0f) || !(inflow >= 0.0f)) {
        return false;
    }
    m_cellsX = cellsX;
    m_cellsZ = cellsZ;
    m_cellSize = cellSize;
    m_originX = originX;
    m_originZ = originZ;
    m_hasOutflow = hasOutflow;
    m_bed = std::move(bed);
    m_h = std::move(depth);
    m_hu.assign(count, 0.0f);
    m_hv.assign(count, 0.0f);
    m_source.assign(count, 0.0f);
    m_nextH.assign(count, 0.0f);
    m_nextHu.assign(count, 0.0f);
    m_nextHv.assign(count, 0.0f);
    m_outflowVolume = 0.0;
    m_inflowVolume = 0.0;
    // 入口: 北の端（z の大きい側）の帯の、濡れた枡に、量を等しく分ける
    if (inflow > 0.0f) {
        const auto band = std::max(1u, static_cast<std::uint32_t>(std::ceil(kInflowBand / cellSize)));
        std::vector<std::size_t> cells;
        for (std::uint32_t z = cellsZ - std::min(band, cellsZ); z < cellsZ; ++z) {
            for (std::uint32_t x = 0; x < cellsX; ++x) {
                if (m_h[IndexOf(x, z)] > kDryDepth) {
                    cells.push_back(IndexOf(x, z));
                }
            }
        }
        if (!cells.empty()) {
            const float rate = inflow / (static_cast<float>(cells.size()) * cellSize * cellSize);
            for (const std::size_t i : cells) {
                m_source[i] = rate;
            }
        }
    }
    return true;
}

float RiverShallowWater::ComputeStableTimeStep() const {
    float fastest = 1.0e-3f;
    for (std::size_t i = 0; i < m_h.size(); ++i) {
        if (m_h[i] <= kDryDepth) {
            continue;
        }
        const float c = std::sqrt(kGravity * m_h[i]);
        fastest = std::max({ fastest, std::abs(Velocity(m_h[i], m_hu[i])) + c, std::abs(Velocity(m_h[i], m_hv[i])) + c });
    }
    return kCourant * m_cellSize / fastest;
}

std::uint32_t RiverShallowWater::Advance(float seconds) {
    std::uint32_t steps = 0;
    float remaining = seconds;
    while (remaining > 1.0e-6f && steps < 100000) {
        const float dt = std::min(remaining, ComputeStableTimeStep());
        Step(dt);
        remaining -= dt;
        ++steps;
    }
    return steps;
}

void RiverShallowWater::Step(float dt) {
    if (m_h.empty() || !(dt > 0.0f)) {
        return;
    }
    const float ratio = dt / m_cellSize;
    m_nextH = m_h;
    m_nextHu = m_hu;
    m_nextHv = m_hv;
    // 面ごとの流束（静水圧の再構成: 面の高い方の床に合わせて、両側の深さを下げる。下げた分の圧力を、それぞれの枡の側に足す）
    const auto applyFace = [&](std::size_t left, std::size_t right, bool isX) {
        const float zFace = std::max(m_bed[left], m_bed[right]);
        const float hL = std::max(0.0f, m_h[left] + m_bed[left] - zFace);
        const float hR = std::max(0.0f, m_h[right] + m_bed[right] - zFace);
        if (hL <= kDryDepth && hR <= kDryDepth && m_h[left] <= kDryDepth && m_h[right] <= kDryDepth) {
            return;
        }
        const float uL = Velocity(m_h[left], m_hu[left]);
        const float vL = Velocity(m_h[left], m_hv[left]);
        const float uR = Velocity(m_h[right], m_hu[right]);
        const float vR = Velocity(m_h[right], m_hv[right]);
        const Flux flux = isX ? ComputeHll(hL, uL, vL, hR, uR, vR) : ComputeHll(hL, vL, uL, hR, vR, uR);
        const float pressureL = 0.5f * kGravity * (m_h[left] * m_h[left] - hL * hL);
        const float pressureR = 0.5f * kGravity * (m_h[right] * m_h[right] - hR * hR);
        // 法線の運動量は flux[1]、横の運動量は flux[2]
        m_nextH[left] -= ratio * flux[0];
        m_nextH[right] += ratio * flux[0];
        float& normalL = isX ? m_nextHu[left] : m_nextHv[left];
        float& normalR = isX ? m_nextHu[right] : m_nextHv[right];
        float& tangentL = isX ? m_nextHv[left] : m_nextHu[left];
        float& tangentR = isX ? m_nextHv[right] : m_nextHu[right];
        normalL -= ratio * (flux[1] + pressureL);
        normalR += ratio * (flux[1] + pressureR);
        tangentL -= ratio * flux[2];
        tangentR += ratio * flux[2];
    };
    for (std::uint32_t z = 0; z < m_cellsZ; ++z) {
        for (std::uint32_t x = 0; x + 1 < m_cellsX; ++x) {
            applyFace(IndexOf(x, z), IndexOf(x + 1, z), true);
        }
    }
    for (std::uint32_t z = 0; z + 1 < m_cellsZ; ++z) {
        for (std::uint32_t x = 0; x < m_cellsX; ++x) {
            applyFace(IndexOf(x, z), IndexOf(x, z + 1), false);
        }
    }
    // 端の面: 西・東・北は壁（水は通さず、壁の圧力 g h² / 2 だけを返す）。南（z = 0）は出口で、外へ向かう流れは、同じ深さと速さが外へ続くとして
    // 流し出し（物の流束をそのまま使う）、内へ向かう流れは壁にする
    const float halfG = 0.5f * kGravity;
    for (std::uint32_t z = 0; z < m_cellsZ; ++z) {
        const std::size_t west = IndexOf(0, z);
        const std::size_t east = IndexOf(m_cellsX - 1, z);
        m_nextHu[west] += ratio * halfG * m_h[west] * m_h[west];
        m_nextHu[east] -= ratio * halfG * m_h[east] * m_h[east];
    }
    for (std::uint32_t x = 0; x < m_cellsX; ++x) {
        const std::size_t north = IndexOf(x, m_cellsZ - 1);
        m_nextHv[north] -= ratio * halfG * m_h[north] * m_h[north];
        const std::size_t south = IndexOf(x, 0);
        const float h = m_h[south];
        const float v = Velocity(h, m_hv[south]);
        if (m_hasOutflow && h > kDryDepth && v < 0.0f) {
            const float out = std::min(-h * v * ratio, std::max(m_nextH[south], 0.0f));
            m_nextH[south] -= out;
            m_nextHv[south] += ratio * (h * v * v + halfG * h * h);
            m_outflowVolume += static_cast<double>(out) * m_cellSize * m_cellSize;
        }
        else {
            m_nextHv[south] += ratio * halfG * h * h;
        }
    }
    // 入口、摩擦、乾いた所の後始末
    const float manning2 = m_manning * m_manning;
    for (std::size_t i = 0; i < m_nextH.size(); ++i) {
        if (m_source[i] > 0.0f) {
            m_nextH[i] += m_source[i] * dt;
            m_inflowVolume += static_cast<double>(m_source[i]) * dt * m_cellSize * m_cellSize;
        }
        float h = m_nextH[i];
        if (h <= kDryDepth) {
            m_nextH[i] = std::max(h, 0.0f);
            m_nextHu[i] = 0.0f;
            m_nextHv[i] = 0.0f;
            continue;
        }
        const float u = m_nextHu[i] / h;
        const float v = m_nextHv[i] / h;
        const float speed = std::hypot(u, v);
        const float damp = 1.0f / (1.0f + dt * kGravity * manning2 * speed / std::pow(h, 4.0f / 3.0f));
        float hu = m_nextHu[i] * damp;
        float hv = m_nextHv[i] * damp;
        const float limited = std::hypot(hu, hv) / h;
        if (limited > kMaxSpeed) {
            hu *= kMaxSpeed / limited;
            hv *= kMaxSpeed / limited;
        }
        m_nextHu[i] = hu;
        m_nextHv[i] = hv;
    }
    m_h.swap(m_nextH);
    m_hu.swap(m_nextHu);
    m_hv.swap(m_nextHv);
}

double RiverShallowWater::ComputeVolume() const {
    double volume = 0.0;
    for (const float h : m_h) {
        volume += h;
    }
    return volume * m_cellSize * m_cellSize;
}

float RiverShallowWater::ComputeMaxSpeed() const {
    float fastest = 0.0f;
    for (std::size_t i = 0; i < m_h.size(); ++i) {
        fastest = std::max(fastest, std::hypot(Velocity(m_h[i], m_hu[i]), Velocity(m_h[i], m_hv[i])));
    }
    return fastest;
}

bool RiverShallowWater::IsFinite() const {
    for (std::size_t i = 0; i < m_h.size(); ++i) {
        if (!std::isfinite(m_h[i]) || !std::isfinite(m_hu[i]) || !std::isfinite(m_hv[i])) {
            return false;
        }
    }
    return true;
}

float RiverShallowWater::SampleDepth(float x, float z) const {
    const long ix = std::lround((x - m_originX) / m_cellSize);
    const long iz = std::lround((z - m_originZ) / m_cellSize);
    if (m_h.empty() || ix < 0 || iz < 0 || ix >= static_cast<long>(m_cellsX) || iz >= static_cast<long>(m_cellsZ)) {
        return 0.0f;
    }
    return m_h[IndexOf(static_cast<std::uint32_t>(ix), static_cast<std::uint32_t>(iz))];
}

float RiverShallowWater::SampleSurface(float x, float z) const {
    const long ix = std::lround((x - m_originX) / m_cellSize);
    const long iz = std::lround((z - m_originZ) / m_cellSize);
    if (m_h.empty() || ix < 0 || iz < 0 || ix >= static_cast<long>(m_cellsX) || iz >= static_cast<long>(m_cellsZ)) {
        return 0.0f;
    }
    const std::size_t i = IndexOf(static_cast<std::uint32_t>(ix), static_cast<std::uint32_t>(iz));
    return m_bed[i] + m_h[i];
}

std::array<float, 2> RiverShallowWater::SampleVelocity(float x, float z) const {
    if (m_h.empty() || m_cellsX < 2 || m_cellsZ < 2) {
        return { 0.0f, 0.0f };
    }
    const float fx = (x - m_originX) / m_cellSize;
    const float fz = (z - m_originZ) / m_cellSize;
    if (!(fx >= 0.0f && fz >= 0.0f && fx <= static_cast<float>(m_cellsX - 1) && fz <= static_cast<float>(m_cellsZ - 1))) {
        return { 0.0f, 0.0f };
    }
    const auto cellX = std::min(static_cast<std::uint32_t>(fx), m_cellsX - 2);
    const auto cellZ = std::min(static_cast<std::uint32_t>(fz), m_cellsZ - 2);
    const float tx = fx - static_cast<float>(cellX);
    const float tz = fz - static_cast<float>(cellZ);
    const std::array<std::size_t, 4> corners{ IndexOf(cellX, cellZ), IndexOf(cellX + 1, cellZ), IndexOf(cellX, cellZ + 1), IndexOf(cellX + 1, cellZ + 1) };
    const std::array<float, 4> weights{ (1.0f - tx) * (1.0f - tz), tx * (1.0f - tz), (1.0f - tx) * tz, tx * tz };
    float u = 0.0f;
    float v = 0.0f;
    float total = 0.0f;
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const float depth = m_h[corners[i]];
        if (depth <= kDryDepth || weights[i] <= 0.0f) {
            continue;
        }
        u += m_hu[corners[i]] / depth * weights[i];
        v += m_hv[corners[i]] / depth * weights[i];
        total += weights[i];
    }
    return total > 0.0f ? std::array<float, 2>{ u / total, v / total } : std::array<float, 2>{ 0.0f, 0.0f };
}

bool RiverShallowWater::ApplyPackedState(std::span<const float> packed) {
    if (packed.size() != m_h.size() * 4) {
        return false;
    }
    for (std::size_t i = 0; i < m_h.size(); ++i) {
        m_h[i] = packed[i * 4];
        m_hu[i] = packed[i * 4 + 1];
        m_hv[i] = packed[i * 4 + 2];
    }
    return true;
}

namespace {
    /// @brief 落ち着いた水のファイルの頭の目印と、頭の大きさ（バイト）と、1 枡の大きさ（バイト。番号と 3 つの float）。
    constexpr std::array<char, 4> kSettledMagic{ 'G', '0', '1', 'W' };
    constexpr std::size_t kSettledHeaderSize = 48;
    constexpr std::size_t kSettledCellSize = 16;

    /// @brief FNV-1a の 64 ビットに、値のバイトを足す。
    void HashBytes(std::uint64_t& hash, const void* data, std::size_t size) {
        const auto* bytes = static_cast<const std::uint8_t*>(data);
        for (std::size_t i = 0; i < size; ++i) {
            hash ^= bytes[i];
            hash *= 1099511628211ull;
        }
    }

    template <typename T>
    void Append(std::vector<std::uint8_t>& out, const T& value) {
        const std::size_t at = out.size();
        out.resize(at + sizeof(T));
        std::memcpy(out.data() + at, &value, sizeof(T));
    }

    template <typename T>
    [[nodiscard]] T Read(std::span<const std::uint8_t> bytes, std::size_t at) {
        T value{};
        std::memcpy(&value, bytes.data() + at, sizeof(T));
        return value;
    }
} // namespace

std::uint64_t RiverShallowWater::ComputeStateKey() const {
    std::uint64_t hash = 14695981039346656037ull;
    const float inflow = kInflow;
    const float band = kInflowBand;
    const std::uint8_t hasOutflow = m_hasOutflow ? 1 : 0;
    HashBytes(hash, &m_cellsX, sizeof(m_cellsX));
    HashBytes(hash, &m_cellsZ, sizeof(m_cellsZ));
    HashBytes(hash, &m_cellSize, sizeof(m_cellSize));
    HashBytes(hash, &m_originX, sizeof(m_originX));
    HashBytes(hash, &m_originZ, sizeof(m_originZ));
    HashBytes(hash, &inflow, sizeof(inflow));
    HashBytes(hash, &band, sizeof(band));
    HashBytes(hash, &hasOutflow, sizeof(hasOutflow));
    for (const std::vector<float>* values : { &m_bed, &m_h, &m_hu, &m_hv, &m_source }) {
        HashBytes(hash, values->data(), values->size() * sizeof(float));
    }
    return hash;
}

std::vector<std::uint8_t> RiverShallowWater::SaveSettled(std::uint64_t key, float seconds) const {
    std::vector<std::uint8_t> out;
    out.insert(out.end(), kSettledMagic.begin(), kSettledMagic.end());
    Append(out, kSettledVersion);
    Append(out, m_cellsX);
    Append(out, m_cellsZ);
    Append(out, m_cellSize);
    Append(out, m_originX);
    Append(out, m_originZ);
    Append(out, kInflow);
    Append(out, key);
    Append(out, seconds);
    std::uint32_t count = 0;
    for (const float depth : m_h) {
        count += depth > 0.0f ? 1u : 0u;
    }
    Append(out, count);
    for (std::size_t i = 0; i < m_h.size(); ++i) {
        if (m_h[i] <= 0.0f) {
            continue;
        }
        Append(out, static_cast<std::uint32_t>(i));
        Append(out, m_h[i]);
        Append(out, m_hu[i]);
        Append(out, m_hv[i]);
    }
    return out;
}

bool RiverShallowWater::LoadSettled(std::span<const std::uint8_t> bytes, std::uint64_t key) {
    if (bytes.size() < kSettledHeaderSize || std::memcmp(bytes.data(), kSettledMagic.data(), kSettledMagic.size()) != 0 || Read<std::uint32_t>(bytes, 4) != kSettledVersion) {
        return false;
    }
    const bool isSameGrid = Read<std::uint32_t>(bytes, 8) == m_cellsX && Read<std::uint32_t>(bytes, 12) == m_cellsZ && Read<float>(bytes, 16) == m_cellSize &&
        Read<float>(bytes, 20) == m_originX && Read<float>(bytes, 24) == m_originZ && Read<float>(bytes, 28) == kInflow;
    const std::uint32_t count = Read<std::uint32_t>(bytes, 44);
    if (!isSameGrid || Read<std::uint64_t>(bytes, 32) != key || bytes.size() != kSettledHeaderSize + static_cast<std::size_t>(count) * kSettledCellSize) {
        return false;
    }
    std::vector<float> h(m_h.size(), 0.0f);
    std::vector<float> hu(m_h.size(), 0.0f);
    std::vector<float> hv(m_h.size(), 0.0f);
    for (std::uint32_t k = 0; k < count; ++k) {
        const std::size_t at = kSettledHeaderSize + static_cast<std::size_t>(k) * kSettledCellSize;
        const std::uint32_t i = Read<std::uint32_t>(bytes, at);
        const float depth = Read<float>(bytes, at + 4);
        const float momentumX = Read<float>(bytes, at + 8);
        const float momentumZ = Read<float>(bytes, at + 12);
        if (i >= h.size() || !std::isfinite(depth) || depth < 0.0f || !std::isfinite(momentumX) || !std::isfinite(momentumZ)) {
            return false;
        }
        h[i] = depth;
        hu[i] = momentumX;
        hv[i] = momentumZ;
    }
    m_h = std::move(h);
    m_hu = std::move(hu);
    m_hv = std::move(hv);
    return true;
}
