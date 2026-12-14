#include "Engine/Render/RaytracingScene.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <format>
#include <span>

#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/MeshRaytracingResources.h"
#include "Engine/Graphics/MorphOffsetStream.h"
#include "Engine/Graphics/SkinnedRaytracingResources.h"
#include "Engine/Graphics/Texture.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Render/RenderItem.h"
#include "Engine/Render/RenderQueue.h"
#include "Engine/Utility/FileRead.h"
#include "Engine/Utility/Math/ColorSpace.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

#include "ThirdParty/DirectX-Headers/include/directx/d3dx12.h"

namespace Engine {
    namespace {
        /// @brief インスタンスの InstanceID に入る数の上限（24 ビット）。幾何の表の頭の番号をここに入れる。
        constexpr std::uint32_t kMaxInstanceId = (1u << 24) - 1;

        // スキンの計算シェーダー（SkinPositionsCS.hlsl）の計算のルートシグネチャのパラメーターの番号と、1 つのグループの頂点の数
        constexpr UINT kSkinningParameterSkinRows = 0;     ///< b4 の骨の行（ルート CBV。SkinCB の形）
        constexpr UINT kSkinningParameterDispatch = 1;     ///< b10 の頂点の数と、差分があるか（ルート定数 2 つ）
        constexpr UINT kSkinningParameterVertices = 2;     ///< t0 の元の頂点（ルート SRV）
        constexpr UINT kSkinningParameterWeights = 3;      ///< t1 のスキンの重み（ルート SRV）
        constexpr UINT kSkinningParameterMorphOffsets = 4; ///< t2 の頂点モーフの差分（ルート SRV）
        constexpr UINT kSkinningParameterPositions = 5;    ///< u0 のスキンした位置（ルート UAV）
        constexpr UINT kSkinningParameterCount = 6;
        constexpr UINT kSkinningDispatchRegister = 10;   ///< SkinPositionsCS の SkinDispatchBuffer の b の番号
        constexpr std::uint32_t kSkinningGroupSize = 64; ///< SkinPositionsCS の numthreads の x

        /// @brief 2 つの行列が、要素ごとに同じか（同じ物の 2 つ目のサブメッシュの要求を、1 つのインスタンスにまとめるため）。
        [[nodiscard]] bool IsSameMatrix(const Matrix& left, const Matrix& right) {
            for (int row = 0; row < 4; ++row) {
                for (int column = 0; column < 4; ++column) {
                    if (left.Get(row, column) != right.Get(row, column)) {
                        return false;
                    }
                }
            }
            return true;
        }

        /// @brief 行列に NaN の要素があるか（NaN のある行列は、どの行列とも IsSameMatrix にならない）。
        [[nodiscard]] bool HasNaN(const Matrix& matrix) {
            for (int row = 0; row < 4; ++row) {
                for (int column = 0; column < 4; ++column) {
                    if (std::isnan(matrix.Get(row, column))) {
                        return true;
                    }
                }
            }
            return false;
        }

        /// @brief ハッシュに 1 つの値を混ぜる。
        void MixHash(std::uint64_t& hash, std::uint64_t value) { hash ^= value + 0x9E3779B97F4A7C15ull + (hash << 6) + (hash >> 2); }

        /// @brief 開いた番地の表の大きさの最小（要求の少ないフレームでも、表を小さくしすぎない）。
        constexpr std::size_t kMinInstanceSlotCount = 16;

        /// @brief ワールド行列（行ベクトルに右から掛ける形。平行移動は 4 行目）を、インスタンスの 3 × 4 の行列（列ベクトルに左から掛ける形。平行移動は 4 列目）にする。
        void WriteInstanceTransform(const Matrix& world, float (&transform)[3][4]) {
            for (int row = 0; row < 3; ++row) {
                for (int column = 0; column < 3; ++column) {
                    transform[row][column] = world.Get(column, row);
                }
                transform[row][3] = world.Get(3, row);
            }
        }

        /// @brief 幾何の表の 1 つを作る（Material が無いサブメッシュは、影を落とさない）。
        [[nodiscard]] RaytracingGeometryEntry MakeGeometryEntry(const Material* material, const SubMesh& subMesh, const MeshRaytracingResources& resources, std::uint32_t whiteTextureIndex) {
            RaytracingGeometryEntry entry;
            entry.m_vertexBufferSrvIndex = resources.GetVertexBufferSrvIndex();
            entry.m_indexBufferSrvIndex = resources.GetIndexBufferSrvIndex();
            entry.m_startIndex = subMesh.m_startIndex;
            if (material == nullptr) {
                entry.m_mode = RaytracingGeometryMode::NoShadow;
                return entry;
            }
            if (material->GetAlphaMode() != AlphaMode::Cutout) {
                entry.m_mode = RaytracingGeometryMode::Opaque;
                return entry;
            }
            const Texture* const baseColor = material->FindBaseColorTexture();
            entry.m_mode = RaytracingGeometryMode::Cutout;
            entry.m_baseColorTextureIndex = baseColor != nullptr && baseColor->IsCreated() ? baseColor->GetSrvIndex() : whiteTextureIndex;
            entry.m_baseColorAlpha = material->GetBaseColor().w;
            entry.m_alphaCutoff = material->GetAlphaCutoff();
            return entry;
        }

#if ENGINE_DEBUG_TOOLS
        /// @brief Material のテクスチャの線形の SRV の番号（無いか中身の無い Texture なら白。MaterialBindings の GetSrvIndexOrWhite と同じ選び。PT1）。
        [[nodiscard]] std::uint32_t GetPathTraceTextureIndex(const Texture* texture, std::uint32_t whiteTextureIndex) {
            return texture != nullptr && texture->IsCreated() ? texture->GetSrvIndex() : whiteTextureIndex;
        }

        /// @brief Material を、パストレースの材質の表の 1 行にする（MaterialBindings の MakeMaterialConstants と同じ値の選び。計画の「材質の写し方」。PT1）。
        /// @note  Toon は見た目の色の SRV で読むが、パストレースは線形の SRV で読む（基本色の表示の SrgbToLinear(見た目の色) と、双線形の補間の順だけが違う）。
        [[nodiscard]] PathTraceMaterial MakePathTraceMaterial(const Material& material, std::uint32_t whiteTextureIndex) {
            PathTraceMaterial row;
            const bool isPbr = material.IsPbrShading();
            row.m_kind = static_cast<std::uint32_t>(isPbr ? PathTraceMaterialKind::Pbr : PathTraceMaterialKind::Diffuse);
            row.m_baseColorTextureIndex = GetPathTraceTextureIndex(material.FindBaseColorTexture(), whiteTextureIndex);
            row.m_normalTextureIndex = GetPathTraceTextureIndex(material.FindNormalTexture(), whiteTextureIndex);
            row.m_metallicRoughnessTextureIndex = GetPathTraceTextureIndex(material.FindMetallicRoughnessTexture(), whiteTextureIndex);
            row.m_emissiveTextureIndex = GetPathTraceTextureIndex(material.FindEmissiveTexture(), whiteTextureIndex);
            row.m_mossTextureIndex = GetPathTraceTextureIndex(material.FindMossTexture(), whiteTextureIndex);
            row.m_alphaCutoff = material.GetAlphaMode() == AlphaMode::Cutout ? material.GetAlphaCutoff() : 0.0f;
            row.m_baseColor = ToShaderColor(material.GetBaseColor());
            if (material.IsUnlit()) {
                row.m_flags |= kPathTraceMaterialFlagUnlit;
            }
            if (material.IsDoubleSided()) {
                row.m_flags |= kPathTraceMaterialFlagDoubleSided;
            }
            if (!isPbr) {
                // Lit と Toon の発光（Emission.hlsli）: 基本色 × 基本色の絵 × 強さ（× マスク）。強さだけを持つ
                row.m_emissive = Vector3(material.GetEmissionStrength(), 0.0f, 0.0f);
                if (material.GetEmissionMask() == EmissionMask::BaseColorAlpha) {
                    row.m_flags |= kPathTraceMaterialFlagEmissionAlphaMask;
                }
                return row;
            }
            // Pbr の欄（PbrPixel.hlsli の MakeMaterialPbrSurfacePS が読む物）
            const Texture* const normalTexture = material.FindNormalTexture();
            if (normalTexture != nullptr && normalTexture->IsCreated()) {
                row.m_flags |= kPathTraceMaterialFlagNormalMap;
            }
            row.m_emissive = ToShaderColor(material.GetEmissiveColor()) * material.GetEmissionStrength();
            row.m_normalScale = material.GetNormalScale();
            row.m_metallic = material.GetMetallic();
            row.m_roughness = material.GetRoughness();
            if (material.GetTriplanarTileSize() > 0.0f) {
                row.m_flags |= kPathTraceMaterialFlagTriplanar;
                row.m_triplanarTileSize = material.GetTriplanarTileSize();
            }
            const MaterialMossSettings& moss = material.GetMoss();
            if (moss.m_amount > 0.0f) {
                row.m_flags |= kPathTraceMaterialFlagMoss;
                row.m_mossAmount = moss.m_amount;
                row.m_mossColor = ToShaderColor(moss.m_color);
                row.m_mossRoughness = moss.m_roughness;
                row.m_mossUpStart = moss.m_upStart;
                row.m_mossUpFull = moss.m_upFull;
                row.m_mossNoiseScale = moss.m_noiseScale;
                row.m_mossNoiseStrength = moss.m_noiseStrength;
            }
            if (material.IsWetBelowEnabled()) {
                row.m_flags |= kPathTraceMaterialFlagWet;
                row.m_wetBelowY = material.GetWetBelowHeight();
                row.m_wetFade = material.GetWetFade();
            }
            return row;
        }

        /// @brief 材質の表の番号が無い印（幾何の表の m_pad。Material の無いサブメッシュ。不透明の列で描かないので、パストレースのレイも当たらない）。
        constexpr std::uint32_t kPathTraceNoMaterial = 0xFFFFFFFFu;
#endif
    } // namespace

    RaytracingScene::~RaytracingScene() { Finalize(); }

#if ENGINE_DEBUG_TOOLS
    std::uint32_t RaytracingScene::FindOrAddPathTraceMaterial(const Material& material, std::uint32_t whiteTextureIndex) {
        const auto [found, isAdded] = m_pathTraceMaterialIndices.try_emplace(&material, static_cast<std::uint32_t>(m_pathTraceMaterials.size()));
        if (isAdded) {
            m_pathTraceMaterials.push_back(MakePathTraceMaterial(material, whiteTextureIndex));
        }
        return found->second;
    }
#endif

    bool RaytracingScene::Initialize(GraphicsDevice& device, const std::filesystem::path& shaderDirectory) {
        if (m_device != nullptr) {
            return true;
        }
        m_device = &device;
        if (!CreateSkinningPipeline(shaderDirectory)) {
            Finalize();
            return false;
        }
        for (FrameResources& frame : m_frames) {
            const std::optional<GpuDescriptor> accelerationStructureSrv = device.GetGpuDescriptorHeap().TryAllocate();
            const std::optional<GpuDescriptor> geometryTableSrv = accelerationStructureSrv ? device.GetGpuDescriptorHeap().TryAllocate() : std::nullopt;
            if (accelerationStructureSrv) {
                frame.m_accelerationStructureSrv = *accelerationStructureSrv;
            }
            if (!geometryTableSrv) {
                Finalize();
                return false; // Error は GpuDescriptorHeap が出す
            }
            frame.m_geometryTableSrv = *geometryTableSrv;
        }
        return true;
    }

    void RaytracingScene::Finalize() {
        if (m_device == nullptr) {
            return;
        }
        for (FrameResources& frame : m_frames) {
            m_device->FreeDescriptorLater(frame.m_geometryTableSrv);
            m_device->FreeDescriptorLater(frame.m_accelerationStructureSrv);
            m_device->ReleaseLater(std::move(frame.m_scratch));
            m_device->ReleaseLater(std::move(frame.m_accelerationStructure));
            frame = FrameResources{};
        }
        m_instances.clear();
        m_subMeshMaterials.clear();
        m_instanceSlots.clear();
        m_device->ReleaseLater(std::move(m_skinningPipelineState));
        m_device->ReleaseLater(std::move(m_skinningRootSignature));
        m_device = nullptr;
    }

    bool RaytracingScene::CreateSkinningPipeline(const std::filesystem::path& shaderDirectory) {
        // 計算のルートシグネチャ: 骨の行（b4）は描くときと同じ SkinCB の形をルート CBV で、元の頂点・重み・差分はルート SRV で、書く先はルート UAV で置く
        // （どれもバッファの番地をそのまま置けるので、枡が要らない）
        std::array<CD3DX12_ROOT_PARAMETER1, kSkinningParameterCount> parameters{};
        parameters[kSkinningParameterSkinRows].InitAsConstantBufferView(kSkinBufferSlot);
        parameters[kSkinningParameterDispatch].InitAsConstants(2, kSkinningDispatchRegister);
        parameters[kSkinningParameterVertices].InitAsShaderResourceView(0);
        parameters[kSkinningParameterWeights].InitAsShaderResourceView(1);
        parameters[kSkinningParameterMorphOffsets].InitAsShaderResourceView(2);
        parameters[kSkinningParameterPositions].InitAsUnorderedAccessView(0);
        CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC desc{};
        desc.Init_1_1(static_cast<UINT>(parameters.size()), parameters.data(), 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE);
        Microsoft::WRL::ComPtr<ID3DBlob> blob;
        Microsoft::WRL::ComPtr<ID3DBlob> error;
        HRESULT result = D3DX12SerializeVersionedRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1_1, blob.GetAddressOf(), error.GetAddressOf());
        if (FAILED(result)) {
            const std::string reason = error ? std::string(static_cast<const char*>(error->GetBufferPointer()), error->GetBufferSize()) : std::string();
            ENGINE_LOG_ERROR(std::format("failed: D3DX12SerializeVersionedRootSignature for skinning (hr=0x{:08X}). {}", static_cast<unsigned int>(result), reason));
            return false;
        }
        ID3D12Device* const device = m_device->GetDevice();
        result = device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(m_skinningRootSignature.GetAddressOf()));
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateRootSignature for skinning (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            return false;
        }
        (void)m_skinningRootSignature->SetName(L"SkinningRootSignature");
        const std::filesystem::path path = shaderDirectory / "SkinPositionsCS.cso";
        const std::optional<std::string> code = TryReadFile(path);
        if (!code) {
            ENGINE_LOG_ERROR(std::format("failed: cannot read the skinning compute shader ({}).", PathToUtf8(path)));
            return false;
        }
        D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline{};
        pipeline.pRootSignature = m_skinningRootSignature.Get();
        pipeline.CS = { code->data(), code->size() };
        result = device->CreateComputePipelineState(&pipeline, IID_PPV_ARGS(m_skinningPipelineState.GetAddressOf()));
        if (FAILED(result)) {
            ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateComputePipelineState for skinning (hr=0x{:08X}).", static_cast<unsigned int>(result)));
            return false;
        }
        (void)m_skinningPipelineState->SetName(L"PSO SkinPositionsCS");
        return true;
    }

    std::uint64_t HashRaytracingInstance(const Mesh* mesh, const SkinnedRaytracingResources* skinned, bool shouldCastShadows, const Matrix& world) {
        std::uint64_t hash = 0xCBF29CE484222325ull;
        MixHash(hash, static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(mesh)));
        MixHash(hash, static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(skinned)));
        MixHash(hash, shouldCastShadows ? 1u : 0u);
        for (int row = 0; row < 4; ++row) {
            for (int column = 0; column < 4; ++column) {
                // -0 は +0 にそろえる（== では同じ値なので、同じハッシュにする）
                const float value = world.Get(row, column);
                MixHash(hash, std::bit_cast<std::uint32_t>(value == 0.0f ? 0.0f : value));
            }
        }
        // 下のビットで表の番地を選ぶので、全部のビットを下へ混ぜる（splitmix64 の仕上げ）
        hash ^= hash >> 30;
        hash *= 0xBF58476D1CE4E5B9ull;
        hash ^= hash >> 27;
        hash *= 0x94D049BB133111EBull;
        hash ^= hash >> 31;
        return hash;
    }

    bool IsSameRaytracingInstance(const Mesh* mesh, const SkinnedRaytracingResources* skinned, bool shouldCastShadows, const Matrix& world, const Mesh* otherMesh,
        const SkinnedRaytracingResources* otherSkinned, bool otherShouldCastShadows, const Matrix& otherWorld) {
        return mesh == otherMesh && skinned == otherSkinned && shouldCastShadows == otherShouldCastShadows && IsSameMatrix(world, otherWorld);
    }

    void RaytracingScene::CollectInstances(const RenderQueue& queue) {
        m_instances.clear();
        m_subMeshMaterials.clear();
        const std::span<const RenderItem> items = queue.GetOpaqueItems();
        // 開いた番地の表は、要求の数の 2 倍以上の 2 のべき乗にし（埋まりを半分以下にする）、毎フレーム空にする
        const std::size_t slotCount = std::bit_ceil(std::max(items.size() * 2, kMinInstanceSlotCount));
        m_instanceSlots.assign(slotCount, 0);
        const std::size_t slotMask = slotCount - 1;
        for (const RenderItem& item : items) {
            // 不透明の列の全部の物（影を落とす印は、インスタンスのマスクで分ける。7c-2 の遮蔽の光線は、影を落とさない物（DemoScene の地面）にも当たる）。
            // スキンの物は、BLAS の覚え（Animator が持つ）のある物だけ（無ければ休みの姿勢の影にならないように入れない）
            const bool isSkinned = !item.m_skinRows.empty();
            // LOD の段の替わり目の帯の中は、割合の大きい方の段だけを入れる（DOD-2a の ④）
            if ((isSkinned && item.m_skinnedRaytracing == nullptr) || item.m_mesh == nullptr || item.m_material == nullptr || item.m_isLodFadeSecondary) {
                continue;
            }
            SkinnedRaytracingResources* const skinned = isSkinned ? item.m_skinnedRaytracing : nullptr;
            const std::size_t subMeshCount = item.m_mesh->GetSubMeshes().size();
            if (item.m_subMeshIndex >= subMeshCount) {
                continue;
            }
            // 同じインスタンスを表で探す。NaN のある行列はどれとも同じにならないので、表を引かずに新しいインスタンスにする（前の全部と比べる形と同じ結果）
            const bool canShare = !HasNaN(item.m_world);
            std::size_t slot = 0;
            Instance* found = nullptr;
            if (canShare) {
                slot = static_cast<std::size_t>(HashRaytracingInstance(item.m_mesh, skinned, item.m_shouldCastShadows, item.m_world)) & slotMask;
                for (; m_instanceSlots[slot] != 0; slot = (slot + 1) & slotMask) {
                    Instance& candidate = m_instances[m_instanceSlots[slot] - 1];
                    if (IsSameRaytracingInstance(candidate.m_mesh, candidate.m_skinned, candidate.m_shouldCastShadows, candidate.m_world, item.m_mesh, skinned, item.m_shouldCastShadows,
                            item.m_world)) {
                        found = &candidate;
                        break;
                    }
                }
            }
            if (found == nullptr) {
                if (canShare) {
                    m_instanceSlots[slot] = static_cast<std::uint32_t>(m_instances.size() + 1);
                }
                found = &m_instances.emplace_back(
                    Instance{ item.m_mesh, item.m_world, static_cast<std::uint32_t>(m_subMeshMaterials.size()), skinned, item.m_skinRows, item.m_morphOffsets, item.m_wetness,
                        item.m_shouldCastShadows }
                );
                m_subMeshMaterials.resize(m_subMeshMaterials.size() + subMeshCount, nullptr);
            }
            m_subMeshMaterials[found->m_firstSubMeshMaterial + item.m_subMeshIndex] = item.m_material;
        }
    }

    bool RaytracingScene::SkinAndBuildSkinnedInstances(ID3D12GraphicsCommandList4* commandList, std::uint32_t frameIndex) {
        UploadRing& ring = m_device->GetUploadRing();
        // a. 物ごとに、位置のバッファを持ち、計算シェーダーで位置を書く（作れない物は外す）
        bool isPipelineSet = false;
        std::erase_if(m_instances, [&](const Instance& instance) {
            if (instance.m_skinned == nullptr) {
                return false;
            }
            const Mesh& mesh = *instance.m_mesh;
            if (mesh.GetSkinWeightBuffer() == nullptr || !mesh.GetRaytracingResources().EnsureViews(*m_device, mesh) || !instance.m_skinned->EnsurePositionBuffer(*m_device, mesh, frameIndex)) {
                return true; // Error は EnsureViews か EnsurePositionBuffer が出す（重みの無い Mesh は、スキンの要求にならない）
            }
            // 骨の行は、描くときと同じく SkinCB の丸ごと（48 KB）を切り出す（cbuffer の宣言の大きさが全部リングの中にあるように）
            const std::optional<UploadAllocation> rows = ring.TryAllocate(sizeof(SkinCB));
            if (!rows) {
                return true; // リングが溢れた（Error は UploadRing が出す）
            }
            const std::size_t rowCount = std::min(instance.m_skinRows.size(), static_cast<std::size_t>(kMaxSkinBones) * kSkinRowsPerBone);
            std::memcpy(rows->m_cpu, instance.m_skinRows.data(), rowCount * sizeof(Vector4));
            if (!isPipelineSet) {
                commandList->SetComputeRootSignature(m_skinningRootSignature.Get());
                commandList->SetPipelineState(m_skinningPipelineState.Get());
                isPipelineSet = true;
            }
            const std::uint64_t morphAddress = instance.m_morphOffsets != nullptr ? instance.m_morphOffsets->FindGpuAddress(ring.GetFrameNumber()) : 0;
            const std::array<std::uint32_t, 2> dispatch = { mesh.GetVertexCount(), morphAddress != 0 ? 1u : 0u };
            commandList->SetComputeRootConstantBufferView(kSkinningParameterSkinRows, rows->m_gpu);
            commandList->SetComputeRoot32BitConstants(kSkinningParameterDispatch, static_cast<UINT>(dispatch.size()), dispatch.data(), 0);
            commandList->SetComputeRootShaderResourceView(kSkinningParameterVertices, mesh.GetVertexBuffer()->GetGPUVirtualAddress());
            commandList->SetComputeRootShaderResourceView(kSkinningParameterWeights, mesh.GetSkinWeightBuffer()->GetGPUVirtualAddress());
            // 差分の無い物は読まないが、ルート SRV には有効な番地を置く（元の頂点）
            commandList->SetComputeRootShaderResourceView(kSkinningParameterMorphOffsets, morphAddress != 0 ? morphAddress : mesh.GetVertexBuffer()->GetGPUVirtualAddress());
            commandList->SetComputeRootUnorderedAccessView(kSkinningParameterPositions, instance.m_skinned->GetPositionBuffer(frameIndex)->GetGPUVirtualAddress());
            commandList->Dispatch((mesh.GetVertexCount() + kSkinningGroupSize - 1) / kSkinningGroupSize, 1, 1);
            return false;
        });
        // b. 書いた位置を、BLAS の入力として読む状態へ（位置のバッファは COMMON で作ってあり、計算シェーダーの書き込みで UNORDERED_ACCESS へ暗黙に昇格している）
        std::vector<D3D12_RESOURCE_BARRIER> barriers;
        for (const Instance& instance : m_instances) {
            if (instance.m_skinned != nullptr) {
                barriers.push_back(
                    CD3DX12_RESOURCE_BARRIER::Transition(instance.m_skinned->GetPositionBuffer(frameIndex), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)
                );
            }
        }
        if (barriers.empty()) {
            return false;
        }
        commandList->ResourceBarrier(static_cast<UINT>(barriers.size()), barriers.data());
        // c. 位置から BLAS を作るか更新する
        bool isBuilt = false;
        std::erase_if(m_instances, [&](const Instance& instance) {
            if (instance.m_skinned == nullptr) {
                return false;
            }
            const std::vector<std::uint32_t>& geometrySubMeshes = instance.m_mesh->GetRaytracingResources().GetGeometrySubMeshes();
            if (!instance.m_skinned->BuildOrUpdate(*m_device, commandList, *instance.m_mesh, geometrySubMeshes, frameIndex)) {
                return true; // Error は BuildOrUpdate が出す
            }
            isBuilt = true;
            return false;
        });
        return isBuilt;
    }

    bool RaytracingScene::EnsureFrameBuffers(FrameResources& frame, std::uint64_t accelerationStructureSize, std::uint64_t scratchSize) {
        ID3D12Device* const device = m_device->GetDevice();
        if (frame.m_accelerationStructureSize < accelerationStructureSize) {
            // 足りない分を、少し余らせて作り直す（物が少し増えるたびに作り直さないように）
            const std::uint64_t size = accelerationStructureSize + accelerationStructureSize / 2;
            m_device->ReleaseLater(std::move(frame.m_accelerationStructure));
            frame.m_accelerationStructure = CreateRaytracingBuffer(device, size, D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, L"SceneTlas");
            frame.m_accelerationStructureSize = frame.m_accelerationStructure ? size : 0;
        }
        if (frame.m_scratchSize < scratchSize) {
            const std::uint64_t size = scratchSize + scratchSize / 2;
            m_device->ReleaseLater(std::move(frame.m_scratch));
            frame.m_scratch = CreateRaytracingBuffer(device, size, D3D12_RESOURCE_STATE_COMMON, L"SceneTlasScratch");
            frame.m_scratchSize = frame.m_scratch ? size : 0;
        }
        return frame.m_accelerationStructure && frame.m_scratch; // Error は CreateRaytracingBuffer が出す
    }

    std::optional<RaytracingSceneViews> RaytracingScene::Build(const RenderQueue& queue, std::uint32_t whiteTextureIndex, ID3D12GraphicsCommandList4* commandList) {
        ENGINE_ASSERT(m_device != nullptr && m_device->IsRayQuerySupported(), "RaytracingScene::Build needs an initialized scene and a device that supports RayQuery.");
        ENGINE_ASSERT(commandList != nullptr, "commandList is null.");
        ID3D12Device5* const raytracingDevice = m_device->GetRaytracingDevice();
        const std::uint32_t frameIndex = m_device->GetFrameIndex();
        FrameResources& frame = m_frames[frameIndex];

        // 1. 物をまとめ、スキンの物の BLAS を作るか更新し、まだ BLAS の無い Mesh の BLAS を作る（作れない物は、このフレームの TLAS に入れない）
        CollectInstances(queue);
        bool isBlasBuilt = SkinAndBuildSkinnedInstances(commandList, frameIndex);
        std::erase_if(m_instances, [&](const Instance& instance) {
            MeshRaytracingResources& resources = instance.m_mesh->GetRaytracingResources();
            if (instance.m_skinned != nullptr || resources.IsBuilt()) {
                return false;
            }
            if (!resources.Build(*m_device, commandList, *instance.m_mesh)) {
                return true; // Error は Build が出す
            }
            isBlasBuilt = true;
            return false;
        });
        if (isBlasBuilt) {
            // BLAS を書き終えてから TLAS が読む（pResource が nullptr の UAV のバリアは、全部の UAV の書き込みを待つ）
            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
            barrier.UAV.pResource = nullptr;
            commandList->ResourceBarrier(1, &barrier);
        }

        // 2. 幾何の表とインスタンスの記述を、リングに書く
        std::uint32_t entryCount = 0;
        for (const Instance& instance : m_instances) {
            entryCount += static_cast<std::uint32_t>(instance.m_mesh->GetRaytracingResources().GetGeometrySubMeshes().size());
        }
        if (entryCount > kMaxInstanceId) {
            ENGINE_LOG_ERROR(std::format("failed: too many raytracing geometries in the scene ({}).", entryCount));
            return std::nullopt;
        }
        UploadRing& ring = m_device->GetUploadRing();
        // 表は空でも 1 つ分を取る（SRV の要素の数を 0 にしない）
        const std::uint64_t tableBytes = static_cast<std::uint64_t>(std::max(entryCount, 1u)) * sizeof(RaytracingGeometryEntry);
        const std::optional<UploadAllocation> table = ring.TryAllocate(tableBytes);
        const std::uint64_t instanceBytes = static_cast<std::uint64_t>(std::max<std::size_t>(m_instances.size(), 1)) * sizeof(D3D12_RAYTRACING_INSTANCE_DESC);
        const std::optional<UploadAllocation> instances = table ? ring.TryAllocate(instanceBytes, D3D12_RAYTRACING_INSTANCE_DESCS_BYTE_ALIGNMENT) : std::nullopt;
        if (!instances) {
            return std::nullopt; // リングが溢れた（Error は UploadRing が出す）
        }
        auto* const entries = static_cast<RaytracingGeometryEntry*>(table->m_cpu);
        auto* const instanceDescs = static_cast<D3D12_RAYTRACING_INSTANCE_DESC*>(instances->m_cpu);
        std::uint32_t entryBase = 0;
#if ENGINE_DEBUG_TOOLS
        // パストレースの場面の表（頼まれたフレームだけ。PT1）。指紋は、リングへ書く前の手元の値から作る（アップロードヒープを読まない）
        m_pathTraceTables.reset();
        const bool isPathTraceRequested = m_isPathTraceTablesRequested;
        m_pathTraceMaterials.clear();
        m_pathTraceMaterialIndices.clear();
        m_pathTraceWetness.assign(isPathTraceRequested ? entryCount : 0, PathTraceWetness{});
        bool hasPathTraceWetness = false;
        std::uint64_t fingerprint = kPathTraceFingerprintSeed;
#endif
        for (std::size_t index = 0; index < m_instances.size(); ++index) {
            const Instance& instance = m_instances[index];
            const MeshRaytracingResources& resources = instance.m_mesh->GetRaytracingResources();
            const std::span<const SubMesh> subMeshes = instance.m_mesh->GetSubMeshes();
            bool isOpaque = true;
            const std::vector<std::uint32_t>& geometrySubMeshes = resources.GetGeometrySubMeshes();
            for (std::size_t geometry = 0; geometry < geometrySubMeshes.size(); ++geometry) {
                const std::uint32_t subMeshIndex = geometrySubMeshes[geometry];
                const Material* const material = m_subMeshMaterials[instance.m_firstSubMeshMaterial + subMeshIndex];
                RaytracingGeometryEntry entry = MakeGeometryEntry(material, subMeshes[subMeshIndex], resources, whiteTextureIndex);
#if ENGINE_DEBUG_TOOLS
                if (isPathTraceRequested) {
                    entry.m_pad = material != nullptr ? FindOrAddPathTraceMaterial(*material, whiteTextureIndex) : kPathTraceNoMaterial;
                    // 幾何ごとの濡れ（物の濡れと、その材質の濡れの見え方。濡れの仕組みの wt5）
                    if (material != nullptr && instance.m_wetness > 0.0f) {
                        const MaterialWetnessResponse& response = material->GetWetnessResponse();
                        m_pathTraceWetness[entryBase + geometry] = PathTraceWetness{ instance.m_wetness, response.m_porosity, response.m_wetRoughness, response.m_puddle };
                        hasPathTraceWetness = true;
                    }
                    fingerprint = MixPathTraceFingerprint(fingerprint, &entry, sizeof(entry));
                }
#endif
                isOpaque = isOpaque && entry.m_mode == RaytracingGeometryMode::Opaque;
                std::memcpy(&entries[entryBase + geometry], &entry, sizeof(entry)); // アップロードヒープへは書くだけ（読まない）
            }
            D3D12_RAYTRACING_INSTANCE_DESC desc{};
            WriteInstanceTransform(instance.m_world, desc.Transform);
            desc.InstanceID = entryBase;
            // マスク（光線の InstanceInclusionMask と AND）: 影線（Shadow.hlsli）は影を落とす物だけに、遮蔽の光線（AmbientOcclusionLib.hlsl）は全部に当たる
            desc.InstanceMask = instance.m_shouldCastShadows ? (kRaytracingShadowInstanceMask | kRaytracingOcclusionInstanceMask) : kRaytracingOcclusionInstanceMask;
            desc.InstanceContributionToHitGroupIndex = 0;
            // 全部の幾何が不透明なら、候補の loop を通らない速い道。切り抜きか影を落とさないサブメッシュがあれば、候補にして幾何の表で決める
            desc.Flags = isOpaque ? D3D12_RAYTRACING_INSTANCE_FLAG_NONE : D3D12_RAYTRACING_INSTANCE_FLAG_FORCE_NON_OPAQUE;
            desc.AccelerationStructure = instance.m_skinned != nullptr ? instance.m_skinned->GetAccelerationStructureAddress(frameIndex) : resources.GetAccelerationStructureAddress();
            std::memcpy(&instanceDescs[index], &desc, sizeof(desc));
            entryBase += static_cast<std::uint32_t>(geometrySubMeshes.size());
#if ENGINE_DEBUG_TOOLS
            if (isPathTraceRequested) {
                const std::uint64_t morphVersion = instance.m_morphOffsets != nullptr ? instance.m_morphOffsets->GetVersion() + 1 : 0;
                fingerprint = MixPathTraceInstanceFingerprint(fingerprint, desc, instance.m_skinRows, morphVersion);
            }
#endif
        }
#if ENGINE_DEBUG_TOOLS
        if (isPathTraceRequested) {
            // 材質の表は空でも 1 行分を取る（読む側は行の数で外れを見る）
            const std::uint64_t materialBytes = static_cast<std::uint64_t>(std::max<std::size_t>(m_pathTraceMaterials.size(), 1)) * sizeof(PathTraceMaterial);
            const std::optional<UploadAllocation> materials = ring.TryAllocate(materialBytes);
            if (materials) {
                if (!m_pathTraceMaterials.empty()) {
                    std::memcpy(materials->m_cpu, m_pathTraceMaterials.data(), m_pathTraceMaterials.size() * sizeof(PathTraceMaterial));
                }
                fingerprint = MixPathTraceFingerprint(fingerprint, m_pathTraceMaterials.data(), m_pathTraceMaterials.size() * sizeof(PathTraceMaterial));
                PathTraceSceneTables tables{ m_device->GetUploadRingByteOffset(materials->m_gpu), static_cast<std::uint32_t>(m_pathTraceMaterials.size()), 0, 0, 0 };
                // 幾何ごとの濡れの表（濡れた物があるフレームだけ書く。取れなければ濡れの無い絵で足す。濡れが変わったら指紋も変わり、蓄積をやり直す。wt5）
                if (hasPathTraceWetness) {
                    const std::uint64_t wetnessBytes = m_pathTraceWetness.size() * sizeof(PathTraceWetness);
                    if (const std::optional<UploadAllocation> wetness = ring.TryAllocate(wetnessBytes); wetness) {
                        std::memcpy(wetness->m_cpu, m_pathTraceWetness.data(), wetnessBytes);
                        tables.m_wetnessTableOffset = m_device->GetUploadRingByteOffset(wetness->m_gpu);
                        tables.m_wetnessCount = static_cast<std::uint32_t>(m_pathTraceWetness.size());
                        fingerprint = MixPathTraceFingerprint(fingerprint, m_pathTraceWetness.data(), wetnessBytes);
                    }
                }
                tables.m_fingerprint = fingerprint;
                m_pathTraceTables = tables;
            }
            // 取れなければ（リングが溢れた。Error は UploadRing が出す）、このフレームはパストレースの表が無い（PathTracePass は足さない）
        }
#endif

        // 3. TLAS を作る（毎フレーム作り直す。動く物は行列だけが変わる）
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs{};
        inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
        inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
        inputs.NumDescs = static_cast<UINT>(m_instances.size());
        inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
        inputs.InstanceDescs = instances->m_gpu;
        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO prebuild{};
        raytracingDevice->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &prebuild);
        if (!EnsureFrameBuffers(frame, prebuild.ResultDataMaxSizeInBytes, prebuild.ScratchDataSizeInBytes)) {
            return std::nullopt;
        }
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC build{};
        build.Inputs = inputs;
        build.DestAccelerationStructureData = frame.m_accelerationStructure->GetGPUVirtualAddress();
        build.ScratchAccelerationStructureData = frame.m_scratch->GetGPUVirtualAddress();
        commandList->BuildRaytracingAccelerationStructure(&build, 0, nullptr);
        // TLAS を書き終えてから、PS の RayQuery が読む
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        barrier.UAV.pResource = frame.m_accelerationStructure.Get();
        commandList->ResourceBarrier(1, &barrier);

        // 4. 組の枡に、TLAS と幾何の表の SRV を書き直す
        D3D12_SHADER_RESOURCE_VIEW_DESC accelerationStructureView{};
        accelerationStructureView.Format = DXGI_FORMAT_UNKNOWN;
        accelerationStructureView.ViewDimension = D3D12_SRV_DIMENSION_RAYTRACING_ACCELERATION_STRUCTURE;
        accelerationStructureView.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        accelerationStructureView.RaytracingAccelerationStructure.Location = frame.m_accelerationStructure->GetGPUVirtualAddress();
        m_device->GetDevice()->CreateShaderResourceView(nullptr, &accelerationStructureView, frame.m_accelerationStructureSrv.m_cpu);
        D3D12_SHADER_RESOURCE_VIEW_DESC tableView{};
        tableView.Format = DXGI_FORMAT_R32_TYPELESS;
        tableView.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
        tableView.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        tableView.Buffer.FirstElement = table->m_offset / 4; // リングの区画の頭は 256 の倍数なので、生の SRV の 16 バイトの境界も満たす
        tableView.Buffer.NumElements = static_cast<UINT>(tableBytes / 4);
        tableView.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
        m_device->GetDevice()->CreateShaderResourceView(ring.GetResource(), &tableView, frame.m_geometryTableSrv.m_cpu);
        return RaytracingSceneViews{ frame.m_accelerationStructureSrv.m_index, frame.m_geometryTableSrv.m_index };
    }
} // namespace Engine
