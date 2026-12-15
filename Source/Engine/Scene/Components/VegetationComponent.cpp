#include "Engine/Scene/Components/VegetationComponent.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <numbers>
#include <utility>

#include "Engine/Graphics/GpuBuffer.h"
#include "Engine/Graphics/GpuCompute.h"
#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/Vegetation/VegetationCulling.h"
#include "Engine/Render/RenderQueue.h"
#include "Engine/Scene/EngineServices.h"
#include "Engine/Scene/QualitySettings.h"
#include "Engine/Scene/Reflection/ComponentRegistration.h"
#include "Engine/Scene/Reflection/TypeBuilder.h"
#include "Engine/Scene/Transform.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

#if ENGINE_DEBUG_TOOLS
#include "Engine/Scene/IDebugGui.h"
#include "Engine/Utility/DebugLanguage.h"
#endif

namespace Engine {
    namespace {
        /// @brief 変種の番号が variantCount 以上の、最初の 1 本の番号（無ければ instances の数）。
        [[nodiscard]] std::size_t FindVariantOutOfRange(std::span<const VegetationInstance> instances, std::uint32_t variantCount) {
            const auto found = std::find_if(instances.begin(), instances.end(),
                [variantCount](const VegetationInstance& instance) { return UnpackVegetationInstanceExtras(instance.m_packed).m_variant >= variantCount; });
            return static_cast<std::size_t>(found - instances.begin());
        }

        /// @brief 形の境界の箱の、原点からいちばん遠い隅までの長さ（大きさ 1 の 1 本を、根元を中心に、向きと傾きによらず包む球の半径）。
        [[nodiscard]] float ComputeBoundingRadius(const Mesh& mesh) {
            const Vector3& boundsMin = mesh.GetLocalBoundsMin();
            const Vector3& boundsMax = mesh.GetLocalBoundsMax();
            return Vector3(std::max(std::abs(boundsMin.x), std::abs(boundsMax.x)), std::max(std::abs(boundsMin.y), std::abs(boundsMax.y)), std::max(std::abs(boundsMin.z), std::abs(boundsMax.z)))
                .Length();
        }

        /// @brief 段を下げる距離のうち、使う分（lodCount − 1 個）が、有限で 0 以上で小さい順か。
        [[nodiscard]] bool AreValidLodDistances(const std::array<float, kVegetationMaxLodCount - 1>& distances, std::uint32_t lodCount) {
            float previous = 0.0f;
            for (std::uint32_t i = 0; i + 1 < lodCount; ++i) {
                if (!std::isfinite(distances[i]) || distances[i] < previous) {
                    return false;
                }
                previous = distances[i];
            }
            return true;
        }

        /// @brief 予算が埋まっていて写しを次のフレームに回す回数の上限（続けてこれだけ回しても空かなければ、作り直して全部を写す）。
        constexpr std::uint32_t kMaxDeferredFrameCount = 8;

        /// @brief 引数 1 つの、32 ビットの値の数（生のバッファの要素は 4 バイト）。
        constexpr std::uint32_t kDrawArgumentsWordCount = sizeof(VegetationDrawArguments) / sizeof(std::uint32_t);

#if ENGINE_DEBUG_TOOLS
        /// @brief GPU のバッファの大きさ（バイト。無ければ 0。デバッグの窓だけが使う）。
        [[nodiscard]] std::uint64_t GetByteSizeOrZero(const std::shared_ptr<GpuBuffer>& buffer) { return buffer != nullptr ? buffer->GetByteSize() : 0; }
#endif
    } // namespace

    VegetationComponent::VegetationComponent() = default;

    VegetationComponent::~VegetationComponent() = default;

    std::optional<std::uint32_t> VegetationComponent::AddMeshType(const VegetationMeshTypeDesc& desc) {
        if (desc.m_material == nullptr) {
            ENGINE_LOG_ERROR("failed: vegetation mesh type needs a material.");
            return std::nullopt;
        }
        if (desc.m_lodCount < 1 || desc.m_lodCount > kVegetationMaxLodCount || desc.m_variants.empty() || desc.m_variants.size() * desc.m_lodCount > kVegetationMaxGroupCount) {
            ENGINE_LOG_ERROR(std::format("failed: vegetation mesh type has {} variants and {} LODs (1 or more variants, 1 to {} LODs, and at most {} variants x LODs).",
                desc.m_variants.size(), desc.m_lodCount, kVegetationMaxLodCount, kVegetationMaxGroupCount));
            return std::nullopt;
        }
        for (std::size_t variant = 0; variant < desc.m_variants.size(); ++variant) {
            for (std::uint32_t lod = 0; lod < desc.m_lodCount; ++lod) {
                if (desc.m_variants[variant].m_lodMeshes[lod] == nullptr) {
                    ENGINE_LOG_ERROR(std::format("failed: vegetation mesh type needs a mesh for every LOD of every variant (variant {}, LOD {} is null).", variant, lod));
                    return std::nullopt;
                }
            }
        }
        if (!AreValidLodDistances(desc.m_lodDistances, desc.m_lodCount) || std::isnan(desc.m_maxDistance)) {
            ENGINE_LOG_ERROR("failed: vegetation mesh type LOD distances must be finite, 0 or more, and in ascending order, and the draw distance must not be NaN.");
            return std::nullopt;
        }
        if (!IsValidVegetationThinning(desc.m_thinning)) {
            ENGINE_LOG_ERROR("failed: vegetation mesh type thinning distances must be finite and 0 or more, and the kept fraction must be 0 to 1.");
            return std::nullopt;
        }
        if (GetTypeCount() >= kMaxTypeCount) {
            ENGINE_LOG_ERROR(std::format("failed: vegetation type count is already {} (the maximum).", kMaxTypeCount));
            return std::nullopt;
        }
        // 風の重みの流れ（木の形）は、型の全部の形で持つか、全部で持たないか（描くシェーダーを型ごとに 1 つ選ぶため）
        std::size_t treeWindMeshCount = 0;
        for (const VegetationMeshVariant& variant : desc.m_variants) {
            for (std::uint32_t lod = 0; lod < desc.m_lodCount; ++lod) {
                treeWindMeshCount += variant.m_lodMeshes[lod]->HasVegetationWind() ? 1 : 0;
            }
        }
        const std::size_t meshCount = desc.m_variants.size() * desc.m_lodCount;
        if (treeWindMeshCount != 0 && treeWindMeshCount != meshCount) {
            ENGINE_LOG_ERROR(std::format("failed: vegetation mesh type mixes meshes with and without tree wind weights ({} of {} have them).", treeWindMeshCount, meshCount));
            return std::nullopt;
        }
        if (desc.m_shadowLodShift >= kVegetationMaxLodCount) {
            ENGINE_LOG_ERROR(std::format("failed: vegetation mesh type shadow LOD shift must be 0 to {}.", kVegetationMaxLodCount - 1));
            return std::nullopt;
        }
        if (!std::isfinite(desc.m_windBend) || desc.m_windBend < 0.0f) {
            ENGINE_LOG_ERROR("failed: vegetation mesh type wind bend must be finite and 0 or more.");
            return std::nullopt;
        }
        TypeEntry& entry = m_types.emplace_back();
        entry.m_info.m_windBend = desc.m_windBend;
        entry.m_info.m_hasTreeWind = treeWindMeshCount != 0;
        entry.m_info.m_mesh = desc.m_variants.front().m_lodMeshes[0];
        entry.m_info.m_material = desc.m_material;
        entry.m_info.m_variantCount = static_cast<std::uint32_t>(desc.m_variants.size());
        entry.m_info.m_lodCount = desc.m_lodCount;
        entry.m_info.m_lodDistances = desc.m_lodDistances;
        entry.m_info.m_maxDistance = desc.m_maxDistance;
        entry.m_info.m_thinning = desc.m_thinning;
        entry.m_initialCost = { desc.m_lodDistances, desc.m_maxDistance, desc.m_thinning };
        entry.m_info.m_shouldReceiveShadows = desc.m_shouldReceiveShadows;
        entry.m_info.m_shouldCastShadows = desc.m_shouldCastShadows;
        entry.m_info.m_shadowLodShift = desc.m_shadowLodShift;
        // 群（変種 × LOD の数 + LOD）の順に形を並べ、囲む球の半径は、全部の形のうちいちばん大きい物にする（どの変種のどの段でも包む）
        for (const VegetationMeshVariant& variant : desc.m_variants) {
            for (std::uint32_t lod = 0; lod < desc.m_lodCount; ++lod) {
                const std::shared_ptr<Mesh>& mesh = variant.m_lodMeshes[lod];
                entry.m_info.m_boundingRadius = std::max(entry.m_info.m_boundingRadius, ComputeBoundingRadius(*mesh));
                entry.m_info.m_windBendHeight = std::max(entry.m_info.m_windBendHeight, mesh->GetLocalBoundsMax().y);
                entry.m_groupMeshPointers.push_back(mesh.get());
                entry.m_groupMeshes.push_back(mesh);
            }
        }
        return GetTypeCount() - 1;
    }

    std::optional<std::uint32_t> VegetationComponent::AddMeshType(std::shared_ptr<Mesh> mesh, std::shared_ptr<Material> material) {
        if (mesh == nullptr || material == nullptr) {
            ENGINE_LOG_ERROR(std::format("failed: vegetation mesh type needs a mesh and a material (mesh {}, material {}).", mesh != nullptr ? "set" : "null",
                material != nullptr ? "set" : "null"));
            return std::nullopt;
        }
        VegetationMeshTypeDesc desc;
        desc.m_variants.emplace_back().m_lodMeshes[0] = std::move(mesh);
        desc.m_material = std::move(material);
        return AddMeshType(desc);
    }

    void VegetationComponent::ClearTypes() { m_types.clear(); }

    const VegetationTypeInfo* VegetationComponent::FindType(std::uint32_t type) const { return type < m_types.size() ? &m_types[type].m_info : nullptr; }

    bool VegetationComponent::SetTypeCost(std::uint32_t type, const TypeCost& cost) {
        TypeEntry* entry = FindEntryOrLogError(type);
        if (entry == nullptr) {
            return false;
        }
        if (!AreValidLodDistances(cost.m_lodDistances, entry->m_info.m_lodCount) || std::isnan(cost.m_maxDistance) || !IsValidVegetationThinning(cost.m_thinning)) {
            ENGINE_LOG_ERROR("failed: vegetation type cost needs finite, 0 or more, ascending LOD distances, a draw distance that is not NaN, and valid thinning.");
            return false;
        }
        entry->m_info.m_lodDistances = cost.m_lodDistances;
        entry->m_info.m_maxDistance = cost.m_maxDistance;
        entry->m_info.m_thinning = cost.m_thinning;
        return true;
    }

    std::optional<VegetationComponent::TypeCost> VegetationComponent::FindTypeCost(std::uint32_t type) const {
        if (type >= m_types.size()) {
            return std::nullopt;
        }
        const VegetationTypeInfo& info = m_types[type].m_info;
        return TypeCost{ info.m_lodDistances, info.m_maxDistance, info.m_thinning };
    }

    VegetationComponent::TypeEntry* VegetationComponent::FindEntryOrLogError(std::uint32_t type) {
        if (type >= m_types.size()) {
            ENGINE_LOG_ERROR(std::format("failed: vegetation type {} is out of range ({} types).", type, m_types.size()));
            return nullptr;
        }
        return &m_types[type];
    }

    bool VegetationComponent::SetInstances(std::uint32_t type, std::span<const VegetationInstance> instances) {
        TypeEntry* entry = FindEntryOrLogError(type);
        if (entry == nullptr) {
            return false;
        }
        if (const std::size_t invalid = FindVariantOutOfRange(instances, entry->m_info.m_variantCount); invalid < instances.size()) {
            ENGINE_LOG_ERROR(std::format("failed: vegetation instance {} of type {} has a variant outside the type ({} variants).", invalid, type,
                entry->m_info.m_variantCount));
            return false;
        }
        return entry->m_instances.SetInstances(instances); // 数と値の誤りの Error は、表が出す
    }

    bool VegetationComponent::WriteInstances(std::uint32_t type, std::uint32_t first, std::span<const VegetationInstance> instances) {
        TypeEntry* entry = FindEntryOrLogError(type);
        if (entry == nullptr) {
            return false;
        }
        if (const std::size_t invalid = FindVariantOutOfRange(instances, entry->m_info.m_variantCount); invalid < instances.size()) {
            ENGINE_LOG_ERROR(std::format("failed: vegetation instance {} of type {} has a variant outside the type ({} variants).",
                static_cast<std::uint64_t>(first) + invalid, type, entry->m_info.m_variantCount));
            return false;
        }
        return entry->m_instances.WriteInstances(first, instances); // 範囲と値の誤りの Error は、表が出す
    }

    bool VegetationComponent::SetInstanceCount(std::uint32_t type, std::uint32_t count) {
        TypeEntry* entry = FindEntryOrLogError(type);
        return entry != nullptr && entry->m_instances.ResizeInstances(count); // 数の誤りの Error は、表が出す
    }

    std::span<const VegetationInstance> VegetationComponent::GetInstances(std::uint32_t type) const {
        ENGINE_ASSERT(type < m_types.size(), "Vegetation type index is out of range.");
        return type < m_types.size() ? m_types[type].m_instances.GetInstances() : std::span<const VegetationInstance>{};
    }

    std::uint32_t VegetationComponent::GetInstanceCount(std::uint32_t type) const {
        ENGINE_ASSERT(type < m_types.size(), "Vegetation type index is out of range.");
        return type < m_types.size() ? m_types[type].m_instances.GetInstanceCount() : 0;
    }

    std::uint64_t VegetationComponent::GetTotalInstanceCount() const {
        std::uint64_t total = 0;
        for (const TypeEntry& entry : m_types) {
            total += entry.m_instances.GetInstanceCount();
        }
        return total;
    }

    bool VegetationComponent::HasDirtyRanges(std::uint32_t type) const { return type < m_types.size() && m_types[type].m_instances.HasDirtyRanges(); }

    std::uint32_t VegetationComponent::GetGpuInstanceCount(std::uint32_t type) const {
        ENGINE_ASSERT(type < m_types.size(), "Vegetation type index is out of range.");
        return type < m_types.size() ? m_types[type].m_gpuCount : 0;
    }

    void VegetationComponent::Submit(RenderQueue& queue) const {
        for (const TypeEntry& entry : m_types) {
            if (entry.m_gpuCount == 0 || entry.m_gpuInstances == nullptr || entry.m_gpuVisibleInstances == nullptr || entry.m_gpuDrawArguments == nullptr ||
                entry.m_gpuDrawArgumentsTemplate == nullptr) {
                continue;
            }
            VegetationItem item;
            item.m_groupMeshes = entry.m_groupMeshPointers;
            item.m_material = entry.m_info.m_material.get();
            item.m_instances = entry.m_gpuInstances.get();
            item.m_visibleInstances = entry.m_gpuVisibleInstances.get();
            item.m_drawArguments = entry.m_gpuDrawArguments.get();
            item.m_drawArgumentsTemplate = entry.m_gpuDrawArgumentsTemplate.get();
            item.m_instanceCount = entry.m_gpuCount;
            item.m_instanceCapacity = entry.m_gpuCapacity;
            item.m_variantCount = entry.m_info.m_variantCount;
            item.m_lodCount = entry.m_info.m_lodCount;
            // LOD の品質の偏り（地形と LodGroup と同じつまみ。小さいほど早く粗い段。型に置いた距離は変えない）
            item.m_lodDistances = ApplyVegetationLodBias(entry.m_info.m_lodDistances, GetServices().GetQualitySettings().m_lodBias);
            item.m_maxDistance = entry.m_info.m_maxDistance;
            item.m_thinning = entry.m_info.m_thinning;
            // 風で揺れる分だけ包む球を広げる（揺れた先がカリングで切れないように）
            const bool isWindy = entry.m_info.m_hasTreeWind || entry.m_info.m_windBend > 0.0f;
            item.m_boundingRadius = entry.m_info.m_boundingRadius +
                                    (isWindy ? ComputeVegetationWindMargin(entry.m_info.m_boundingRadius, m_wind.m_strength, entry.m_info.m_windBend, entry.m_info.m_hasTreeWind) : 0.0f);
            item.m_windDirection = m_wind.m_direction;
            item.m_windStrength = m_wind.m_strength;
            item.m_windFlow = m_windFlow;
            item.m_windBend = entry.m_info.m_windBend;
            item.m_windBendHeight = entry.m_info.m_windBendHeight;
            item.m_hasTreeWind = entry.m_info.m_hasTreeWind;
            item.m_world = GetTransform().GetWorldMatrix();
            item.m_shouldReceiveShadows = entry.m_info.m_shouldReceiveShadows;
            item.m_shouldCastShadows = entry.m_info.m_shouldCastShadows;
            item.m_shadowLodShift = entry.m_info.m_shadowLodShift;
            queue.SubmitVegetation(item);
        }
    }

    void VegetationComponent::OnStart() { SyncGpuBuffers(); }

    void VegetationComponent::LateUpdate(float deltaTime) {
        m_windFlow = AdvanceVegetationWindFlow(m_windFlow, m_wind, deltaTime);
        SyncGpuBuffers();
    }

    void VegetationComponent::SetWind(const Vector2& direction, float strength) {
        VegetationWindSettings value = m_wind;
        value.m_direction = direction;
        value.m_strength = strength;
        m_wind = SanitizeVegetationWindSettings(value, m_wind.m_direction);
    }

    void VegetationComponent::SetWindSpeed(float metersPerSecond) {
        VegetationWindSettings value = m_wind;
        value.m_speed = metersPerSecond;
        m_wind = SanitizeVegetationWindSettings(value, m_wind.m_direction);
    }

    void VegetationComponent::OnDestroy() {
        // バッファは遅延解放の列へ渡る（GpuBuffer のデストラクタ。このフレームの描画の後に手放される）。表は残す（壊される物なので、もう描かれない）
        for (TypeEntry& entry : m_types) {
            entry.m_gpuInstances.reset();
            entry.m_gpuVisibleInstances.reset();
            entry.m_gpuDrawArguments.reset();
            entry.m_gpuDrawArgumentsTemplate.reset();
            entry.m_gpuCapacity = 0;
            entry.m_gpuCount = 0;
        }
    }

    void VegetationComponent::SyncGpuBuffers() {
        GpuCompute& compute = GetServices().GetGpuCompute();
        const std::uint64_t budget = compute.GetUploadBudgetBytes();
        for (TypeEntry& entry : m_types) {
            if (budget == 0) {
                // 計算の口が初期化されていない（device の無い試し）。写す先が無いので、変わった範囲を捨てる（ためたままにすると、表を変えるたびに増え続ける）。
                // 後から初期化されることは無いが、されても、バッファが無いので全部を写し直す
                (void)entry.m_instances.TakeDirtyRanges();
                continue;
            }
            if (entry.m_hasGpuCreationFailed && !entry.m_instances.HasDirtyRanges()) {
                continue; // 作れなかった型は、表が次に変わるまで作り直さない
            }
            entry.m_hasGpuCreationFailed = false;
            const std::uint32_t count = entry.m_instances.GetInstanceCount();
            std::vector<VegetationInstanceRange> ranges = entry.m_instances.TakeDirtyRanges();
            if (count == 0) {
                entry.m_gpuCount = 0; // 1 本も無い型は描かない（バッファは、また増えるときのために残す）
                entry.m_deferredFrameCount = 0;
                continue;
            }
            const bool hasBuffers = entry.m_gpuInstances != nullptr && entry.m_gpuVisibleInstances != nullptr && entry.m_gpuDrawArguments != nullptr &&
                                    entry.m_gpuDrawArgumentsTemplate != nullptr;
            if (hasBuffers && count <= entry.m_gpuCapacity) {
                if (ranges.empty()) {
                    entry.m_gpuCount = count; // 変わっていない（減らしただけのときも、ここで描く数が減る。次のフレームに回した範囲があれば、空ではない）
                    continue;
                }
                // 変わった範囲だけを写す。使うのは、計算の口の予算の残りの半分まで（Game の計算の頼みの分を残す）。頼みの数も食い過ぎないように、範囲をまとめる
                ranges = CoalesceVegetationInstanceRanges(ranges, kVegetationMaxUploadRangeCount);
                const std::uint64_t uploadBytes = ComputeVegetationUploadBytes(ranges, kGpuComputeUploadAlignment);
                const std::uint64_t pending = compute.GetPendingUploadBytes();
                const std::uint64_t available = pending < budget ? (budget - pending) / 2 : 0;
                if (uploadBytes <= available) {
                    const std::span<const VegetationInstance> instances = entry.m_instances.GetInstances();
                    const bool isUploaded = std::all_of(ranges.begin(), ranges.end(), [&](const VegetationInstanceRange& range) {
                        return compute.Upload(entry.m_gpuInstances, std::as_bytes(instances.subspan(range.m_first, range.m_count)), static_cast<std::uint64_t>(range.m_first) * sizeof(VegetationInstance));
                    });
                    if (isUploaded) {
                        entry.m_gpuCount = count;
                        entry.m_deferredFrameCount = 0;
                        continue;
                    }
                    // 頼みの数がいっぱいで断られた（Warn は計算の口が出す）。下で作り直して、全部を写す（途中まで積んだ頼みは、古いバッファへ写るだけ）
                }
                else if (uploadBytes <= budget / 2 && entry.m_deferredFrameCount < kMaxDeferredFrameCount) {
                    // 空いたフレームなら入る量だが、今はほかの頼みで予算が埋まっている。範囲を戻して、次のフレームに回す（作り直して GPU を待つより軽い）。
                    // 描くのは、もう写してある分まで（増やした分は、写るまで描かない。書き換えた分は、写るまで前の中身で描かれる）
                    for (const VegetationInstanceRange& range : ranges) {
                        entry.m_instances.MarkDirty(range);
                    }
                    entry.m_gpuCount = std::min(entry.m_gpuCount, count);
                    ++entry.m_deferredFrameCount;
                    continue;
                }
            }
            // バッファが無い、容量が足りない、変わった量が予算に入らない、回し続けても空かない: 作り直して全部を写す（GPU を 1 回待つ）
            entry.m_deferredFrameCount = 0;
            if (!RecreateGpuBuffers(entry)) {
                entry.m_hasGpuCreationFailed = true;
            }
        }
    }

    bool VegetationComponent::RecreateGpuBuffers(TypeEntry& entry) {
        GpuCompute& compute = GetServices().GetGpuCompute();
        const std::span<const VegetationInstance> instances = entry.m_instances.GetInstances();
        const std::uint32_t count = entry.m_instances.GetInstanceCount();
        // 容量は減らさない（数が行き来するたびに作り直さない）
        const std::uint32_t capacity = std::max(entry.m_gpuCapacity, ComputeVegetationInstanceCapacity(count));
        const std::uint32_t groupCount = entry.m_info.m_variantCount * entry.m_info.m_lodCount;
        // 初めの中身は容量の全部（余りは大きさ 0 = 描かない 1 本で埋める）
        VegetationInstance hidden;
        hidden.m_scale = 0.0f;
        std::vector<VegetationInstance> contents(capacity, hidden);
        std::copy(instances.begin(), instances.end(), contents.begin());

        GpuBufferDesc instancesDesc;
        instancesDesc.m_kind = GpuBufferKind::Structured;
        instancesDesc.m_elementSize = sizeof(VegetationInstance);
        instancesDesc.m_elementCount = capacity;
        instancesDesc.m_name = L"VegetationInstances";
        // 見える列: 群ごとに容量の数の区画（中身は、計算シェーダーが書いた所だけを読む）
        GpuBufferDesc visibleDesc;
        visibleDesc.m_kind = GpuBufferKind::Structured;
        visibleDesc.m_elementSize = sizeof(std::uint32_t);
        visibleDesc.m_elementCount = capacity * groupCount;
        visibleDesc.m_isUnorderedAccess = true;
        visibleDesc.m_name = L"VegetationVisibleInstances";
        // 引数: 群ごとに 20 バイト（生のバッファ。中身は、草木のパスがカリングの前に、ひな形から写して書き直す）
        GpuBufferDesc argumentsDesc;
        argumentsDesc.m_kind = GpuBufferKind::Raw;
        argumentsDesc.m_elementSize = sizeof(std::uint32_t);
        argumentsDesc.m_elementCount = groupCount * kDrawArgumentsWordCount;
        argumentsDesc.m_isUnorderedAccess = true;
        argumentsDesc.m_name = L"VegetationDrawArguments";
        // 引数のひな形: 群ごとに「形のインデックスの数、描く数 0」（読むだけ。草木のパスが、リングを使わずに、引数のバッファへ GPU の中で写す。FW12-GPU-004）
        GpuBufferDesc templateDesc;
        templateDesc.m_kind = GpuBufferKind::Raw;
        templateDesc.m_elementSize = sizeof(std::uint32_t);
        templateDesc.m_elementCount = groupCount * kDrawArgumentsWordCount;
        templateDesc.m_name = L"VegetationDrawArgumentsTemplate";
        std::vector<VegetationDrawArguments> templateContents(groupCount);
        for (std::uint32_t group = 0; group < groupCount; ++group) {
            const Mesh* const mesh = group < entry.m_groupMeshPointers.size() ? entry.m_groupMeshPointers[group] : nullptr;
            templateContents[group].m_indexCount = mesh != nullptr ? mesh->GetIndexCount() : 0;
        }

        std::shared_ptr<GpuBuffer> gpuInstances = compute.CreateBuffer(instancesDesc, std::as_bytes(std::span<const VegetationInstance>(contents)));
        std::shared_ptr<GpuBuffer> gpuVisibleInstances = gpuInstances != nullptr ? compute.CreateBuffer(visibleDesc) : nullptr;
        std::shared_ptr<GpuBuffer> gpuDrawArguments = gpuVisibleInstances != nullptr ? compute.CreateBuffer(argumentsDesc) : nullptr;
        std::shared_ptr<GpuBuffer> gpuDrawArgumentsTemplate =
            gpuDrawArguments != nullptr ? compute.CreateBuffer(templateDesc, std::as_bytes(std::span<const VegetationDrawArguments>(templateContents))) : nullptr;
        if (gpuDrawArgumentsTemplate == nullptr) {
            // どれかを作れなかった（Error は GpuBuffer が出す）。古いバッファも手放して、この型は描かない
            entry.m_gpuInstances.reset();
            entry.m_gpuVisibleInstances.reset();
            entry.m_gpuDrawArguments.reset();
            entry.m_gpuDrawArgumentsTemplate.reset();
            entry.m_gpuCapacity = 0;
            entry.m_gpuCount = 0;
            return false;
        }
        // 古いバッファは、ここで遅延解放の列へ渡る（前のフレームの描画が使い終わってから手放される）
        entry.m_gpuInstances = std::move(gpuInstances);
        entry.m_gpuVisibleInstances = std::move(gpuVisibleInstances);
        entry.m_gpuDrawArguments = std::move(gpuDrawArguments);
        entry.m_gpuDrawArgumentsTemplate = std::move(gpuDrawArgumentsTemplate);
        entry.m_gpuCapacity = capacity;
        entry.m_gpuCount = count;
        return true;
    }

#if ENGINE_DEBUG_TOOLS
    void VegetationComponent::OnDebugGui(IDebugGui& gui) {
        const DebugLanguage language = gui.GetLanguage();
        std::uint64_t gpuCount = 0;
        std::uint64_t gpuBytes = 0;
        for (const TypeEntry& entry : m_types) {
            gpuCount += entry.m_gpuCount;
            gpuBytes += GetByteSizeOrZero(entry.m_gpuInstances) + GetByteSizeOrZero(entry.m_gpuVisibleInstances) + GetByteSizeOrZero(entry.m_gpuDrawArguments) +
                            GetByteSizeOrZero(entry.m_gpuDrawArgumentsTemplate);
        }
        // ラベルは ID を兼ねるので、日本語の側は "<日本語>###<英語>" と書く（FW12-DBG-002）
        gui.ShowValue(SelectDebugText(language, "型の数###Types", "Types"), static_cast<int>(GetTypeCount()));
        // 合計は kMaxTypeCount × VegetationInstanceTable::kMaxInstances（2^26）以下なので、int に収まる
        gui.ShowValue(SelectDebugText(language, "インスタンスの数###Instances", "Instances"), static_cast<int>(GetTotalInstanceCount()));
        gui.ShowValue(SelectDebugText(language, "GPU に写した数###Instances on GPU", "Instances on GPU"), static_cast<int>(gpuCount));
        // バッファの合計は、型ごとに (32 + 4 × 群の数) × 容量 + 引数。KiB にして int に収める（64 型 × 160 MiB = 約 1,000 万 KiB）
        gui.ShowValue(SelectDebugText(language, "GPU のバッファ (KiB)###GPU buffers (KiB)", "GPU buffers (KiB)"), static_cast<int>(gpuBytes / 1024));
        // 型ごとの重さに効く値（2026-12-11。既定は Scene が置く値。変えた値は保存しない）。ラベルの ### の後ろに型の番号を入れて、型ごとに別の欄にする
        for (std::uint32_t type = 0; type < GetTypeCount(); ++type) {
            TypeEntry& entry = m_types[type];
            VegetationTypeInfo& info = entry.m_info;
            const bool isJapanese = language == DebugLanguage::Japanese;
            gui.ShowText(std::format("{} {}（{} {}）", isJapanese ? "型" : "Type", type, isJapanese ? "本数" : "instances", entry.m_gpuCount).c_str());
            const auto label = [isJapanese, type](const char* japanese, const char* english) {
                return isJapanese ? std::format("{}###{} {}", japanese, english, type) : std::format("{}###{} {}", english, english, type);
            };
            for (std::uint32_t i = 0; i + 1 < info.m_lodCount; ++i) {
                // 小さい順を保つ（前の距離より小さくしない。後ろの距離は、これより小さければ押し上げる）
                const float minimum = i == 0 ? 0.0f : info.m_lodDistances[i - 1];
                if (gui.Edit(label(std::format("LOD {}→{} の距離 (m)", i, i + 1).c_str(), std::format("LOD {}->{} distance (m)", i, i + 1).c_str()).c_str(),
                        info.m_lodDistances[i], 1.0f, minimum, 5000.0f)) {
                    info.m_lodDistances[i] = std::max(info.m_lodDistances[i], minimum);
                    for (std::uint32_t j = i + 1; j < info.m_lodDistances.size(); ++j) {
                        info.m_lodDistances[j] = std::max(info.m_lodDistances[j], info.m_lodDistances[i]);
                    }
                }
            }
            (void)gui.Edit(label("描く距離 (m。0 で限りなし)", "Draw distance (m, 0 = no limit)").c_str(), info.m_maxDistance, 1.0f, 0.0f, 5000.0f);
            (void)gui.Edit(label("間引き始める距離 (m)", "Thinning start (m)").c_str(), info.m_thinning.m_startDistance, 1.0f, 0.0f, 5000.0f);
            (void)gui.Edit(label("間引き終わる距離 (m)", "Thinning end (m)").c_str(), info.m_thinning.m_endDistance, 1.0f, 0.0f, 5000.0f);
            (void)gui.Edit(label("遠くに残る割合 (1 で間引かない)", "Kept far away (1 = no thinning)").c_str(), info.m_thinning.m_endKeep, 0.01f, 0.0f, 1.0f);
            if (gui.Button(label("足したときの値に戻す", "Reset to added values").c_str())) {
                info.m_lodDistances = entry.m_initialCost.m_lodDistances;
                info.m_maxDistance = entry.m_initialCost.m_maxDistance;
                info.m_thinning = entry.m_initialCost.m_thinning;
            }
        }
    }
#endif

    namespace {
        /// @brief 風の向きの角度（ラジアン。0〜2π。0 が +Z、π/2 が +X）。
        [[nodiscard]] float GetVegetationWindAngle(const VegetationWindSettings& wind) {
            const float radians = std::atan2(wind.m_direction.x, wind.m_direction.y);
            return radians < 0.0f ? radians + 2.0f * std::numbers::pi_v<float> : radians;
        }
    } // namespace

    void VegetationComponent::Describe(TypeBuilder<VegetationComponent>& t) {
        // 風だけを表に置く（型と 1 本の表は資産と数の変わる一覧なので、OnDebugGui に出す）。向きは吹いていく先の角度（0 が +Z、90 度が +X。空の雲の風と同じ決め方。ラジアンで持ち、度で出す）。どれも Debug の確かめ用で、保存しない（風はゲームがコードで置く）
        t.Property("windAngle", [](const VegetationComponent& c) { return GetVegetationWindAngle(c.m_wind); }, [](VegetationComponent& c, float radians) { c.SetWind(Vector2(std::sin(radians), std::cos(radians)), c.m_wind.m_strength); }).Label("風の向き", "Wind direction").Angle(1.0f, 0.0, 360.0).NotSaved();
        t.Property("windStrength", [](const VegetationComponent& c) { return c.m_wind.m_strength; }, [](VegetationComponent& c, float strength) { c.SetWind(c.m_wind.m_direction, strength); }).Label("風の強さ", "Wind strength").Speed(0.01f).Range(0.0, 2.0).NotSaved();
        t.Property("windSpeed", [](const VegetationComponent& c) { return c.m_wind.m_speed; }, [](VegetationComponent& c, float speed) { c.SetWindSpeed(speed); }).Label("風の波の速さ (m/秒)", "Wind wave speed (m/s)").Speed(0.1f).Range(0.0, 30.0).NotSaved();
    }

    // 型と 1 本の表は資産と数の変わる一覧なので、OnDebugGui に出す。名前から足せるように登録する（FW12-ARC-008）
    ENGINE_REGISTER_COMPONENT(VegetationComponent, "Rendering");
} // namespace Engine
