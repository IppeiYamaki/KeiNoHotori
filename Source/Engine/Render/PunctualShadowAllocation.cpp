#include "Engine/Render/PunctualShadowAllocation.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

#include "Engine/Utility/Math/MathConstants.h"

namespace Engine {
    static_assert(PunctualShadows::kMaxCount == kMaxPunctualShadowTiles, "RenderFrame.h's PunctualShadows::kMaxCount must match kMaxPunctualShadowTiles.");

    namespace {
        /// 視野に足す余裕（外側の角度 × この値。枠の縁の画素の比べる読み（3 × 3）が、円錐の縁でも枠の中に収まるように）
        constexpr float kFieldOfViewMargin = 1.08f;
        constexpr float kMinFieldOfView = Math::ToRadians(1.0f);
        constexpr float kMaxFieldOfView = Math::ToRadians(170.0f);
        /// 近い面（範囲 × この値を、kMinNearZ〜kMaxNearZ に収める）
        constexpr float kNearRangeRatio = 0.01f;
        constexpr float kMinNearZ = 0.02f;
        constexpr float kMaxNearZ = 0.5f;
        /// 光の向きが上か下にほぼ平行なら、上の向きに前を使う（ShadowCascadeFitting と同じ値）
        constexpr float kUpParallelThreshold = 0.99f;
        /// 画面での大きさの、カメラからの距離の下限（光の中にカメラがあっても 0 で割らない）
        constexpr float kMinCameraDistance = 0.1f;

        /// 点光源の面の視野の余裕（枠の縁からのテクセルの数。面の継ぎ目で、法線のずらしと 3 × 3 の比べる読みが、隣の面へはみ出さないように 90 度より広げる）
        constexpr float kPointFaceMarginTexels = 4.0f;
        /// 点光源の面ごとの向き（+X、−X、+Y、−Y、+Z、−Z の順。シェーダーの面の選び方 PunctualShadow.hlsli と同じ順）と、上の向き
        constexpr Vector3 kPointFaceDirections[kPointShadowFaceCount] = {
            { 1.0f, 0.0f, 0.0f },
            { -1.0f, 0.0f, 0.0f },
            { 0.0f, 1.0f, 0.0f },
            { 0.0f, -1.0f, 0.0f },
            { 0.0f, 0.0f, 1.0f },
            { 0.0f, 0.0f, -1.0f },
        };
        constexpr Vector3 kPointFaceUps[kPointShadowFaceCount] = {
            { 0.0f, 1.0f, 0.0f },
            { 0.0f, 1.0f, 0.0f },
            { 0.0f, 0.0f, -1.0f },
            { 0.0f, 0.0f, 1.0f },
            { 0.0f, 1.0f, 0.0f },
            { 0.0f, 1.0f, 0.0f },
        };

        [[nodiscard]] bool IsSpot(const PunctualLightData& light) { return light.m_spotCosOuter > -1.0f; }

        /// 近い面と遠い面（スポットと点光源で同じ）
        [[nodiscard]] float ComputeNearZ(const PunctualLightData& light) { return std::clamp(light.m_range * kNearRangeRatio, kMinNearZ, kMaxNearZ); }
        [[nodiscard]] float ComputeFarZ(const PunctualLightData& light, float nearZ) { return std::max(light.m_range, nearZ * 2.0f); }

        /// 枠 tile の記録の 4 つ目の値（xy 枠の左上の UV、z 1 m 先での 1 テクセルの大きさ、w 深度のずらし 0）。fieldOfView は枠の視野（全角。ラジアン）
        [[nodiscard]] Vector4 MakeTileAndBias(std::uint32_t tile, float fieldOfView) {
            // 1 m 先での 1 テクセルのワールドの大きさ（視野の幅 2 tan(視野 / 2) を枠の画素の数で割る）
            const float texelPerMeter = 2.0f * std::tan(fieldOfView * 0.5f) / static_cast<float>(kPunctualShadowTileSize);
            const float tileU = static_cast<float>(tile % kPunctualShadowTilesPerRow) / static_cast<float>(kPunctualShadowTilesPerRow);
            const float tileV = static_cast<float>(tile / kPunctualShadowTilesPerRow) / static_cast<float>(kPunctualShadowTilesPerRow);
            return Vector4{ tileU, tileV, texelPerMeter, 0.0f };
        }
    } // namespace

    float ComputePointShadowFieldOfView() {
        return 2.0f * std::atan(1.0f + kPointFaceMarginTexels * 2.0f / static_cast<float>(kPunctualShadowTileSize));
    }

    Matrix MakePointShadowViewProjection(const PunctualLightData& light, std::uint32_t face) {
        const std::uint32_t index = std::min(face, kPointShadowFaceCount - 1);
        const float nearZ = ComputeNearZ(light);
        const Matrix view = Matrix::LookTo(light.m_position, kPointFaceDirections[index], kPointFaceUps[index]);
        const Matrix projection = Matrix::Perspective(ComputePointShadowFieldOfView(), 1.0f, nearZ, ComputeFarZ(light, nearZ));
        return view * projection;
    }

    float ComputeSpotShadowFieldOfView(float spotCosOuter) {
        const float halfAngle = std::acos(std::clamp(spotCosOuter, -1.0f, 1.0f));
        return std::clamp(halfAngle * 2.0f * kFieldOfViewMargin, kMinFieldOfView, kMaxFieldOfView);
    }

    Matrix MakeSpotShadowViewProjection(const PunctualLightData& light) {
        const float directionLength = light.m_direction.Length();
        const Vector3 direction = directionLength > 0.0f && std::isfinite(directionLength) ? light.m_direction * (1.0f / directionLength) : Vector3{ 0.0f, -1.0f, 0.0f };
        const Vector3 up = std::abs(direction.y) < kUpParallelThreshold ? Vector3::Up() : Vector3::Forward();
        const float nearZ = ComputeNearZ(light);
        const Matrix view = Matrix::LookTo(light.m_position, direction, up);
        const Matrix projection = Matrix::Perspective(ComputeSpotShadowFieldOfView(light.m_spotCosOuter), 1.0f, nearZ, ComputeFarZ(light, nearZ));
        return view * projection;
    }

    void AllocatePunctualShadows(std::span<const PunctualLightData> lights, std::span<const std::uint32_t> sourceIndices, const Vector3& cameraPosition,
        std::span<PunctualLightRecord> records, PunctualShadowAllocation& out) {
        out.m_shadows.m_count = 0;
        out.m_recordCount = 0;
        out.m_unassignedLightCount = 0;
        out.m_unassignedCookieCount = 0;
        // 影を落とす印のある、見えている光（見えている光の番号と、画面での大きさ）
        struct Candidate {
            std::size_t m_visibleIndex = 0;
            float m_screenSize = 0.0f;
        };
        std::vector<Candidate> candidates;
        std::vector<Candidate> cookieCandidates; // 模様のあるスポット（影の枠をもらえなければ、模様だけの記録を配る）
        const std::size_t visibleCount = std::min(sourceIndices.size(), records.size());
        for (std::size_t i = 0; i < visibleCount; ++i) {
            records[i].m_shadowIndex = kPunctualShadowNone;
            records[i].m_cookieTextureIndex = kPunctualShadowNone;
            records[i].m_cookieRecordIndex = kPunctualShadowNone;
            const PunctualLightData& light = lights[sourceIndices[i]];
            const float distance = std::max((light.m_position - cameraPosition).Length(), kMinCameraDistance);
            if (IsSpot(light) && light.m_cookieTextureIndex != kPunctualShadowNone) {
                cookieCandidates.push_back({ i, light.m_range / distance });
            }
            if (!light.m_castsShadows) {
                continue;
            }
            candidates.push_back({ i, light.m_range / distance });
        }
        // 大きい順（同じなら登録の順。見えている光の列は登録の順なので、番号の小さい順）
        std::ranges::stable_sort(candidates, [](const Candidate& lhs, const Candidate& rhs) { return lhs.m_screenSize > rhs.m_screenSize; });
        // スポットは 1 枠、点光源は続いた 6 枠（面の順）。足りない光は飛ばし、後の小さな光に残りを配る
        for (const Candidate& candidate : candidates) {
            const PunctualLightData& light = lights[sourceIndices[candidate.m_visibleIndex]];
            const bool isSpot = IsSpot(light);
            const std::uint32_t needed = isSpot ? 1u : kPointShadowFaceCount;
            if (out.m_shadows.m_count + needed > kMaxPunctualShadowTiles) {
                ++out.m_unassignedLightCount;
                continue;
            }
            const std::uint32_t first = out.m_shadows.m_count;
            if (isSpot) {
                const Matrix viewProjection = MakeSpotShadowViewProjection(light);
                out.m_shadows.m_viewProjections[first] = viewProjection;
                out.m_records[first] = PunctualShadowRecord{ viewProjection, MakeTileAndBias(first, ComputeSpotShadowFieldOfView(light.m_spotCosOuter)) };
            }
            else {
                const float fieldOfView = ComputePointShadowFieldOfView();
                for (std::uint32_t face = 0; face < kPointShadowFaceCount; ++face) {
                    const Matrix viewProjection = MakePointShadowViewProjection(light, face);
                    out.m_shadows.m_viewProjections[first + face] = viewProjection;
                    out.m_records[first + face] = PunctualShadowRecord{ viewProjection, MakeTileAndBias(first + face, fieldOfView) };
                }
            }
            out.m_shadows.m_count += needed;
            records[candidate.m_visibleIndex].m_shadowIndex = first;
        }
        out.m_recordCount = out.m_shadows.m_count;
        // 模様: 影の枠のあるスポットはその記録、無いスポットは枠の後ろの行列だけの記録（大きい順に 16 個まで）
        std::ranges::stable_sort(cookieCandidates, [](const Candidate& lhs, const Candidate& rhs) { return lhs.m_screenSize > rhs.m_screenSize; });
        std::uint32_t cookieOnlyCount = 0;
        for (const Candidate& candidate : cookieCandidates) {
            PunctualLightRecord& record = records[candidate.m_visibleIndex];
            const PunctualLightData& light = lights[sourceIndices[candidate.m_visibleIndex]];
            if (record.m_shadowIndex != kPunctualShadowNone) {
                record.m_cookieRecordIndex = record.m_shadowIndex;
            }
            else if (cookieOnlyCount < kMaxPunctualCookieOnlyRecords) {
                const std::uint32_t index = kMaxPunctualShadowTiles + cookieOnlyCount++;
                out.m_records[index] = PunctualShadowRecord{ MakeSpotShadowViewProjection(light), MakeTileAndBias(0, ComputeSpotShadowFieldOfView(light.m_spotCosOuter)) };
                record.m_cookieRecordIndex = index;
            }
            else {
                ++out.m_unassignedCookieCount;
                continue;
            }
            record.m_cookieTextureIndex = light.m_cookieTextureIndex;
        }
        if (cookieOnlyCount > 0) {
            out.m_recordCount = kMaxPunctualShadowTiles + cookieOnlyCount;
        }
    }
} // namespace Engine
