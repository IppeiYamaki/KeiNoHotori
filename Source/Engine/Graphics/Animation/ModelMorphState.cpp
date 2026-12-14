#include "Engine/Graphics/Animation/ModelMorphState.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

#include "Engine/Graphics/Animation/ModelMorphs.h"
#include "Engine/Utility/Assert.h"

namespace Engine {
    namespace {
        /// @brief モーフに当てる重み（isBinary のモーフは 0.5 以上で 1、ほかは 0。VRM の表情の isBinary。ほかは置いた重みのまま。9m3）。
        [[nodiscard]] float GetAppliedWeight(const ModelMorph& morph, float weight) {
            if (!morph.m_isBinary) {
                return weight;
            }
            return weight >= 0.5f ? 1.0f : 0.0f;
        }

        /// @brief 成分ごとに掛ける（Vector4 の * は数との積だけなので、ここで書く）。
        [[nodiscard]] Vector4 MultiplyComponents(const Vector4& lhs, const Vector4& rhs) { return Vector4(lhs.x * rhs.x, lhs.y * rhs.y, lhs.z * rhs.z, lhs.w * rhs.w); }

        /// @brief 乗算の 1 つの経路の係数（1 から値への補間。重み 0 で 1、重み 1 で値）。
        [[nodiscard]] float LerpFromOne(float value, float weight) { return 1.0f + (value - 1.0f) * weight; }

        /// @brief Vector4 の乗算の 1 つの経路の係数（成分ごとに LerpFromOne）。
        [[nodiscard]] Vector4 LerpFromOne(const Vector4& value, float weight) {
            return Vector4(LerpFromOne(value.x, weight), LerpFromOne(value.y, weight), LerpFromOne(value.z, weight), LerpFromOne(value.w, weight));
        }

        /// @brief 有限なら value、そうでなければ fallback。
        [[nodiscard]] float FiniteOr(float value, float fallback) { return std::isfinite(value) ? value : fallback; }

        /// @brief 成分ごとに FiniteOr。
        [[nodiscard]] Vector4 FiniteOr(const Vector4& value, const Vector4& fallback) {
            return Vector4(FiniteOr(value.x, fallback.x), FiniteOr(value.y, fallback.y), FiniteOr(value.z, fallback.z), FiniteOr(value.w, fallback.w));
        }

        /// @brief 材質モーフの 1 つの値を、対象の材質（-1 は全部）の係数に当てる。
        /// @param apply 1 つの材質の係数を受けて書き換える関数
        template <class TApply>
        void ForEachTargetMaterial(const ModelMaterialMorphOffset& offset, std::span<MaterialMorphFactors> factors, TApply apply) {
            if (offset.m_material < 0) {
                for (MaterialMorphFactors& factor : factors) {
                    apply(factor);
                }
                return;
            }
            // 番号は ModelMorphs が範囲の中であることをアサートで確かめてある（アサートの無いビルドでも、列の外には書かない）
            const std::size_t material = static_cast<std::size_t>(offset.m_material);
            if (material < factors.size()) {
                apply(factors[material]);
            }
        }

        /// @brief 材質モーフ 1 つの乗算の値を、1 つの経路の重みで係数に掛ける（加算の値は飛ばす）。
        void MultiplyMaterialMorph(std::span<const ModelMaterialMorphOffset> offsets, float pathWeight, std::span<MaterialMorphFactors> factors) {
            for (const ModelMaterialMorphOffset& offset : offsets) {
                if (offset.m_operation != ModelMaterialMorphOperation::Multiply) {
                    continue;
                }
                ForEachTargetMaterial(offset, factors, [&](MaterialMorphFactors& factor) {
                    factor.m_baseColorMultiply = MultiplyComponents(factor.m_baseColorMultiply, LerpFromOne(offset.m_baseColor, pathWeight));
                    factor.m_outlineColorMultiply = MultiplyComponents(factor.m_outlineColorMultiply, LerpFromOne(offset.m_outlineColor, pathWeight));
                    factor.m_outlineSizeMultiply *= LerpFromOne(offset.m_outlineSize, pathWeight);
                    factor.m_isActive = true;
                });
            }
        }
    } // namespace

    MaterialMorphValues MaterialMorphFactors::Apply(const MaterialMorphValues& baseValues) const {
        MaterialMorphValues values;
        values.m_baseColor = FiniteOr(MultiplyComponents(baseValues.m_baseColor, m_baseColorMultiply) + m_baseColorAdd, baseValues.m_baseColor);
        values.m_outlineColor = FiniteOr(MultiplyComponents(baseValues.m_outlineColor, m_outlineColorMultiply) + m_outlineColorAdd, baseValues.m_outlineColor);
        values.m_outlineSize = FiniteOr(baseValues.m_outlineSize * m_outlineSizeMultiply + m_outlineSizeAdd, baseValues.m_outlineSize);
        // A は描くかと混ぜ方を決めるので [0, 1] に、太さは負だと殻が内側へ入るので 0 以上に収める（Material::SetOutlineSize のアサートに当たらない）。
        // RGB は収めない（MMD と同じく、1 を超える色も、そのまま描く）
        values.m_baseColor.w = std::clamp(values.m_baseColor.w, 0.0f, 1.0f);
        values.m_outlineColor.w = std::clamp(values.m_outlineColor.w, 0.0f, 1.0f);
        values.m_outlineSize = std::max(values.m_outlineSize, 0.0f);
        return values;
    }

    void ModelMorphState::Reset(const ModelMorphs* morphs) {
        const std::size_t morphCount = morphs != nullptr ? morphs->GetMorphs().size() : 0;
        m_weights.assign(morphCount, 0.0f);
        m_leafWeights.assign(morphCount, 0.0f);
        m_writtenVertexMorphs.clear();
        m_isLeafWeightDirty = false;
    }

    bool ModelMorphState::SetWeight(std::uint32_t morph, float weight) {
        const bool isInRange = morph < m_weights.size();
        ENGINE_ASSERT(isInRange, "The morph index is out of range.");
        const bool isFinite = std::isfinite(weight);
        ENGINE_ASSERT(isFinite, "A morph weight must be finite.");
        // 範囲の外と壊れた値は、Release でも置かない（差分と材質の値まで壊れるため）
        if (!isInRange || !isFinite || m_weights[morph] == weight) {
            return false;
        }
        m_weights[morph] = weight;
        m_isLeafWeightDirty = true;
        return true;
    }

    float ModelMorphState::GetWeight(std::uint32_t morph) const {
        const bool isInRange = morph < m_weights.size();
        ENGINE_ASSERT(isInRange, "The morph index is out of range.");
        return isInRange ? m_weights[morph] : 0.0f;
    }

    void ModelMorphState::RefreshLeafWeights(const ModelMorphs& morphs) {
        if (!m_isLeafWeightDirty) {
            return;
        }
        const std::span<const ModelMorph> table = morphs.GetMorphs();
        // グループのモーフ自身は葉でないので 0。ほかは直に置いた重みから始める（isBinary のモーフは 0.5 で 0 か 1 に切る。9m3）
        for (std::size_t i = 0; i < m_weights.size(); ++i) {
            m_leafWeights[i] = table[i].m_kind == ModelMorphKind::Group ? 0.0f : GetAppliedWeight(table[i], m_weights[i]);
        }
        // VRM 1.0 の表情の上書き（9m8a）: 上書きを持つグループの重み w ごとに、まばたき・視線・口の組の重みに、block は w > 0 なら 0、blend は
        // (1 − w) を掛ける（いくつもあれば小さい方）。上書きを持たない表（PMX、0.x）では、どの係数も 1 のまま
        std::array<float, 4> overrideFactors{ 1.0f, 1.0f, 1.0f, 1.0f };
        for (std::size_t i = 0; i < m_weights.size(); ++i) {
            const ModelMorph& morph = table[i];
            if (morph.m_kind != ModelMorphKind::Group) {
                continue;
            }
            const float weight = GetAppliedWeight(morph, m_weights[i]);
            const auto apply = [&overrideFactors, &morph, weight](ModelMorphOverride kind, ModelMorphOverrideTarget target) {
                // 自分の組は上書きしない（まばたきの表情が、まばたきの組を消さない）
                if (kind == ModelMorphOverride::None || !(weight > 0.0f) || morph.m_overrideTarget == target) {
                    return;
                }
                float& factor = overrideFactors[static_cast<std::size_t>(target)];
                factor = std::min(factor, kind == ModelMorphOverride::Block ? 0.0f : std::clamp(1.0f - weight, 0.0f, 1.0f));
            };
            apply(morph.m_overrideBlink, ModelMorphOverrideTarget::Blink);
            apply(morph.m_overrideLookAt, ModelMorphOverrideTarget::LookAt);
            apply(morph.m_overrideMouth, ModelMorphOverrideTarget::Mouth);
        }
        // グループの子はグループでなく、番号は範囲の中（ModelMorphs がアサートで確かめてある）ので、1 段だけ配れば全部の葉に届く
        for (std::size_t i = 0; i < m_weights.size(); ++i) {
            const float groupWeight = GetAppliedWeight(table[i], m_weights[i]) * overrideFactors[static_cast<std::size_t>(table[i].m_overrideTarget)];
            if (groupWeight == 0.0f || table[i].m_kind != ModelMorphKind::Group) {
                continue;
            }
            for (const ModelGroupMorphChild& child : morphs.GetGroupChildren(static_cast<std::uint32_t>(i))) {
                if (child.m_morph < m_leafWeights.size()) {
                    m_leafWeights[child.m_morph] += groupWeight * child.m_weight;
                }
            }
        }
        m_isLeafWeightDirty = false;
    }

    bool ModelMorphState::WriteVertexOffsets(const ModelMorphs& morphs, std::span<Vector3> outOffsets) {
        ENGINE_ASSERT(morphs.GetMorphs().size() == m_weights.size(), "WriteVertexOffsets needs the morph table given to Reset.");
        ENGINE_ASSERT(outOffsets.size() == morphs.GetVertexCount(), "The vertex offset list must have one offset per vertex of the morph table.");
        if (morphs.GetMorphs().size() != m_weights.size()) {
            return false;
        }
        RefreshLeafWeights(morphs);
        bool hasWritten = false;
        // 前に足した頂点だけを 0 に戻す（全部を 0 にすると、頂点の多いモデルでは触らない頂点の方が多い）。0 にしてから足し直すので、誤差は積もらない
        for (const std::uint32_t morph : m_writtenVertexMorphs) {
            for (const ModelVertexMorphOffset& offset : morphs.GetVertexOffsets(morph)) {
                if (offset.m_vertex < outOffsets.size()) {
                    outOffsets[offset.m_vertex] = Vector3::Zero();
                }
            }
            hasWritten = true;
        }
        m_writtenVertexMorphs.clear();
        const std::span<const ModelMorph> table = morphs.GetMorphs();
        for (std::size_t i = 0; i < table.size(); ++i) {
            const float leafWeight = m_leafWeights[i];
            if (leafWeight == 0.0f || table[i].m_kind != ModelMorphKind::Vertex) {
                continue;
            }
            // 頂点の番号は ModelMorphs が範囲の中であることをアサートで確かめてある（アサートの無いビルドでも、列の外には書かない）
            for (const ModelVertexMorphOffset& offset : morphs.GetVertexOffsets(static_cast<std::uint32_t>(i))) {
                if (offset.m_vertex < outOffsets.size()) {
                    outOffsets[offset.m_vertex] += offset.m_offset * leafWeight;
                }
            }
            m_writtenVertexMorphs.push_back(static_cast<std::uint32_t>(i));
            hasWritten = true;
        }
        return hasWritten;
    }

    void ModelMorphState::ComputeMaterialFactors(const ModelMorphs& morphs, std::span<MaterialMorphFactors> outFactors) {
        ENGINE_ASSERT(morphs.GetMorphs().size() == m_weights.size(), "ComputeMaterialFactors needs the morph table given to Reset.");
        ENGINE_ASSERT(outFactors.size() == morphs.GetMaterialCount(), "The material factor list must have one entry per material of the morph table.");
        std::ranges::fill(outFactors, MaterialMorphFactors{});
        if (morphs.GetMorphs().size() != m_weights.size()) {
            return;
        }
        RefreshLeafWeights(morphs);
        const std::span<const ModelMorph> table = morphs.GetMorphs();
        for (std::size_t i = 0; i < table.size(); ++i) {
            const std::uint32_t morph = static_cast<std::uint32_t>(i);
            if (table[i].m_kind == ModelMorphKind::Material) {
                // 加算は線形なので、葉の重みで 1 回足す（経路ごとに足しても同じ値）
                const float leafWeight = m_leafWeights[i];
                if (leafWeight != 0.0f) {
                    for (const ModelMaterialMorphOffset& offset : morphs.GetMaterialOffsets(morph)) {
                        if (offset.m_operation != ModelMaterialMorphOperation::Add) {
                            continue;
                        }
                        ForEachTargetMaterial(offset, outFactors, [&](MaterialMorphFactors& factor) {
                            factor.m_baseColorAdd += offset.m_baseColor * leafWeight;
                            factor.m_outlineColorAdd += offset.m_outlineColor * leafWeight;
                            factor.m_outlineSizeAdd += offset.m_outlineSize * leafWeight;
                            factor.m_isActive = true;
                        });
                    }
                }
                // 乗算は経路ごとに掛ける（足してから補間すると、値 0.5 に重み 1 の経路が 2 つ来たとき 0 になって消える）。まず直に置いた重みの経路
                if (GetAppliedWeight(table[i], m_weights[i]) != 0.0f) {
                    MultiplyMaterialMorph(morphs.GetMaterialOffsets(morph), GetAppliedWeight(table[i], m_weights[i]), outFactors);
                }
            }
            else if (table[i].m_kind == ModelMorphKind::Group && GetAppliedWeight(table[i], m_weights[i]) != 0.0f) {
                // グループの経路: 子の材質モーフごとに、グループの重み × 子の重み で掛ける
                for (const ModelGroupMorphChild& child : morphs.GetGroupChildren(morph)) {
                    const float pathWeight = GetAppliedWeight(table[i], m_weights[i]) * child.m_weight;
                    if (pathWeight != 0.0f && child.m_morph < table.size() && table[child.m_morph].m_kind == ModelMorphKind::Material) {
                        MultiplyMaterialMorph(morphs.GetMaterialOffsets(child.m_morph), pathWeight, outFactors);
                    }
                }
            }
        }
    }
} // namespace Engine
