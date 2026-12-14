#include "Engine/Graphics/Mesh.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <d3d12.h>

#include "Engine/Graphics/Animation/ModelMorphs.h"
#include "Engine/Graphics/Animation/ModelPhysics.h"
#include "Engine/Graphics/Animation/ModelSkeleton.h"
#include "Engine/Graphics/Animation/ModelSpringBones.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/MeshData.h"
#include "Engine/Graphics/MeshRaytracingResources.h"
#include "Engine/Graphics/MeshletResources.h"
#include "Engine/Graphics/OutlineNormals.h"
#include "Engine/Graphics/ResourceUploader.h"
#include "Engine/Graphics/VertexTypes.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    namespace {
        /// @brief 頂点バッファのビュー（GPU の番地、全体の大きさ、ストライド）。
        [[nodiscard]] D3D12_VERTEX_BUFFER_VIEW MakeVertexBufferView(ID3D12Resource* buffer, std::uint64_t sizeInBytes, std::uint32_t strideInBytes) {
            D3D12_VERTEX_BUFFER_VIEW view{};
            view.BufferLocation = buffer != nullptr ? buffer->GetGPUVirtualAddress() : 0;
            view.SizeInBytes = static_cast<UINT>(sizeInBytes);
            view.StrideInBytes = strideInBytes;
            return view;
        }

        /// @brief 手で作った PreparedMeshData の、GPU の外を読む誤り（数と範囲）を探す（O(サブメッシュの数)。骨の番号の全頂点の確かめは TryPrepareMeshData に任せる。
        ///        8e のレビュー B9 / G6）。
        /// @return 誤りの文（無ければ空）
        [[nodiscard]] std::string FindPreparedMeshDataError(const PreparedMeshData& data) {
            const MeshSourceData& source = data.m_source;
            const std::size_t vertexCount = source.m_vertices.size();
            const std::size_t indexCount = source.m_indices.size();
            if (vertexCount == 0 || indexCount == 0) {
                return std::format("{} vertices and {} indices; both must not be empty", vertexCount, indexCount);
            }
            if (source.m_subMeshes.empty()) {
                return "the sub-mesh table is empty";
            }
            for (std::size_t i = 0; i < source.m_subMeshes.size(); ++i) {
                const SubMesh& subMesh = source.m_subMeshes[i];
                if (static_cast<std::uint64_t>(subMesh.m_startIndex) + subMesh.m_indexCount > indexCount || subMesh.m_indexCount % 3 != 0) {
                    return std::format("sub-mesh {} (start {} + count {}) is out of the {} indices or not a multiple of 3", i, subMesh.m_startIndex, subMesh.m_indexCount, indexCount);
                }
            }
            if (data.m_outlineNormals.size() != vertexCount) {
                return std::format("{} outline normals for {} vertices", data.m_outlineNormals.size(), vertexCount);
            }
            if (!source.m_outlineScales.empty() && source.m_outlineScales.size() != vertexCount) {
                return std::format("{} outline scales for {} vertices", source.m_outlineScales.size(), vertexCount);
            }
            if (!source.m_skinWeights.empty() && source.m_skinWeights.size() != vertexCount) {
                return std::format("{} skin weights for {} vertices", source.m_skinWeights.size(), vertexCount);
            }
            if (source.m_skinWeights.empty() != (source.m_skeleton == nullptr)) {
                return "skin weights and a skeleton must be given together";
            }
            if (data.m_meshlets.has_value()) {
                const MeshletData& meshlets = *data.m_meshlets;
                if (meshlets.m_subMeshRanges.size() != source.m_subMeshes.size()) {
                    return std::format("{} meshlet ranges for {} sub-meshes", meshlets.m_subMeshRanges.size(), source.m_subMeshes.size());
                }
                for (std::size_t i = 0; i < meshlets.m_subMeshRanges.size(); ++i) {
                    const MeshletRange& range = meshlets.m_subMeshRanges[i];
                    if (static_cast<std::uint64_t>(range.m_first) + range.m_count > meshlets.m_meshlets.size()) {
                        return std::format("meshlet range {} (first {} + count {}) is out of the {} meshlets", i, range.m_first, range.m_count, meshlets.m_meshlets.size());
                    }
                }
            }
            return {};
        }

        /// @brief 次の Mesh の番号（1 から。Mesh::GetId。どのスレッドで作っても重ならないように、数えるのは atomic で行う）。
        [[nodiscard]] std::uint32_t NextMeshId() {
            static std::atomic<std::uint32_t> s_nextId{ 1 };
            return s_nextId.fetch_add(1, std::memory_order_relaxed);
        }
    } // namespace

    Mesh::Mesh()
        : m_id(NextMeshId()) {}

    Mesh::~Mesh() { Destroy(); }

    bool Mesh::Create(GraphicsDevice& device, std::span<const VertexPositionNormalTexture> vertices, std::span<const std::uint32_t> indices) {
        Destroy();
        if (vertices.empty() || indices.empty()) {
            ENGINE_LOG_ERROR("failed: vertices or indices are empty.");
            return false;
        }
        // 3 の倍数でない数は、サブメッシュの表を渡す Create と同じく断る（頂点シェーダーの道は余りを黙って捨てるが、メッシュレットに分ける道（BuildMeshlets）は
        // 3 の倍数を前提にするので、GPU と構成で振る舞いが変わらないように、どの Create でも同じ確かめにする。7b）
        if (indices.size() % 3 != 0) {
            ENGINE_LOG_ERROR(std::format("failed: index count is not a multiple of 3 ({}).", indices.size()));
            return false;
        }
        // 全体を 1 つのサブメッシュにする（サブメッシュの表を受ける Create は、自分の表で CreateBuffers を呼ぶ）
        const SubMesh wholeSubMesh{ std::string(), 0, static_cast<std::uint32_t>(indices.size()) };
        // 輪郭線の平均した法線（どの Mesh も持つ。使うかは Material の印で決まる）
        const std::vector<VertexOutlineNormal> outlineNormals = BuildOutlineNormals(vertices);
        if (!CreateBuffers(device, vertices, indices, std::span<const SubMesh>(&wholeSubMesh, 1), std::span<const float>(), std::span<const VertexSkinWeights>(), outlineNormals, nullptr)) {
            Destroy();
            return false;
        }
        m_vertexCount = static_cast<std::uint32_t>(vertices.size());
        m_indexCount = static_cast<std::uint32_t>(indices.size());
        m_subMeshes.push_back(wholeSubMesh);
        const MeshLocalBounds bounds = ComputeMeshLocalBounds(vertices);
        m_localBoundsMin = bounds.m_min;
        m_localBoundsMax = bounds.m_max;
        return true;
    }

    bool Mesh::Create(GraphicsDevice& device, std::span<const VertexPositionNormalTexture> vertices, std::span<const std::uint32_t> indices, std::span<const SubMesh> subMeshes) {
        return Create(device, vertices, indices, subMeshes, std::span<const float>());
    }

    bool Mesh::Create(GraphicsDevice& device, std::span<const VertexPositionNormalTexture> vertices, std::span<const std::uint32_t> indices, std::span<const SubMesh> subMeshes, std::span<const float> outlineScales) {
        return Create(device, vertices, indices, subMeshes, outlineScales, std::span<const VertexSkinWeights>(), nullptr);
    }

    bool Mesh::Create(GraphicsDevice& device, std::span<const VertexPositionNormalTexture> vertices, std::span<const std::uint32_t> indices, std::span<const SubMesh> subMeshes,
        std::span<const float> outlineScales, std::span<const VertexSkinWeights> skinWeights, std::shared_ptr<const ModelSkeleton> skeleton) {
        return Create(device, vertices, indices, subMeshes, outlineScales, skinWeights, std::move(skeleton), nullptr);
    }

    bool Mesh::Create(GraphicsDevice& device, std::span<const VertexPositionNormalTexture> vertices, std::span<const std::uint32_t> indices, std::span<const SubMesh> subMeshes,
        std::span<const float> outlineScales, std::span<const VertexSkinWeights> skinWeights, std::shared_ptr<const ModelSkeleton> skeleton, std::shared_ptr<const ModelMorphs> morphs) {
        return Create(device, vertices, indices, subMeshes, outlineScales, skinWeights, std::move(skeleton), std::move(morphs), nullptr);
    }

    bool Mesh::Create(GraphicsDevice& device, std::span<const VertexPositionNormalTexture> vertices, std::span<const std::uint32_t> indices, std::span<const SubMesh> subMeshes,
        std::span<const float> outlineScales, std::span<const VertexSkinWeights> skinWeights, std::shared_ptr<const ModelSkeleton> skeleton, std::shared_ptr<const ModelMorphs> morphs,
        std::shared_ptr<const ModelPhysics> physics) {
        Destroy();
        // 表の誤り（読み込みの誤りなど）で、黙って違う範囲を描かないように、作る前に確かめる（8e の ① から、文と順はそのままで ValidateMeshSource に出した。TryPrepareMeshData も使う）
        if (!ValidateMeshSource(vertices, indices, subMeshes, outlineScales, skinWeights, skeleton.get(), morphs.get(), physics.get())) {
            return false;
        }
        // 輪郭線の平均した法線（どの Mesh も持つ。使うかは Material の印で決まる）。全部のバッファ（倍率と重みも。メッシュシェーダーのある GPU ではメッシュレットも）を
        // 1 回の写しで作る
        const std::vector<VertexOutlineNormal> outlineNormals = BuildOutlineNormals(vertices);
        if (!CreateBuffers(device, vertices, indices, subMeshes, outlineScales, skinWeights, outlineNormals, nullptr)) {
            Destroy();
            return false;
        }
        m_vertexCount = static_cast<std::uint32_t>(vertices.size());
        m_indexCount = static_cast<std::uint32_t>(indices.size());
        m_subMeshes.assign(subMeshes.begin(), subMeshes.end());
        const MeshLocalBounds bounds = ComputeMeshLocalBounds(vertices);
        m_localBoundsMin = bounds.m_min;
        m_localBoundsMax = bounds.m_max;
        m_skeleton = std::move(skeleton);
        m_morphs = std::move(morphs);
        m_physics = std::move(physics);
        return true;
    }

    bool Mesh::Create(GraphicsDevice& device, PreparedMeshData&& data) {
        Destroy();
        MeshSourceData& source = data.m_source;
        // 確かめは TryPrepareMeshData が済ませてある。手で作った data の、GPU の外を読む誤り（数と範囲。O(サブメッシュの数)）だけを断る（骨の番号の全頂点は見ない）
        if (const std::string error = FindPreparedMeshDataError(data); !error.empty()) {
            ENGINE_LOG_ERROR(std::format("failed: prepared mesh data is not valid ({}). Make it with TryPrepareMeshData.", error));
            return false;
        }
        // メッシュレットは、メッシュシェーダーのある GPU でだけ使う（頼んだときに作っていなければ、CreateBuffers が作り、インデックスを塊の順に並べ替える）
        MeshletData* const meshlets = device.IsMeshShaderSupported() && data.m_meshlets.has_value() ? &*data.m_meshlets : nullptr;
        if (!CreateBuffers(device, source.m_vertices, source.m_indices, source.m_subMeshes, source.m_outlineScales, source.m_skinWeights, data.m_outlineNormals, meshlets)) {
            Destroy();
            return false;
        }
        m_vertexCount = static_cast<std::uint32_t>(source.m_vertices.size());
        m_indexCount = static_cast<std::uint32_t>(source.m_indices.size());
        m_subMeshes = std::move(source.m_subMeshes);
        m_localBoundsMin = data.m_localBounds.m_min;
        m_localBoundsMax = data.m_localBounds.m_max;
        m_skeleton = std::move(source.m_skeleton);
        m_morphs = std::move(source.m_morphs);
        m_physics = std::move(source.m_physics);
        m_springBones = std::move(source.m_springBones);
        m_bodyColliders = std::move(source.m_bodyColliders);
        m_fileInfo = std::move(source.m_fileInfo);
        return true;
    }

    bool Mesh::CreateBuffers(GraphicsDevice& device, std::span<const VertexPositionNormalTexture> vertices, std::span<const std::uint32_t> indices,
        std::span<const SubMesh> subMeshes, std::span<const float> outlineScales, std::span<const VertexSkinWeights> skinWeights,
        std::span<const VertexOutlineNormal> outlineNormals, MeshletData* meshlets) {
        m_device = &device;
        // メッシュシェーダーのある GPU で、メッシュレットを作っていなければ、ここで作る。インデックスの三角形を塊の順に並べ替えた写しを、インデックスのバッファにする
        // （DOD-2 の ⑨。頂点シェーダーの道も同じ順で描くので、2 つの道の絵が同じになる）
        std::vector<std::uint32_t> reorderedIndices;
        std::optional<MeshletData> builtMeshlets;
        if (device.IsMeshShaderSupported() && meshlets == nullptr) {
            reorderedIndices.assign(indices.begin(), indices.end());
            builtMeshlets = BuildMeshlets(vertices, reorderedIndices, subMeshes);
            indices = reorderedIndices;
            meshlets = &*builtMeshlets;
        }
        ResourceUploader& uploader = device.GetResourceUploader();
        // 呼ぶ側（AssetManager::LoadModel の UploadBatch）がまとめて Begin / End していれば、それに乗る
        const bool opensHere = !uploader.IsOpen();
        if (opensHere && !uploader.Begin()) {
            return false;
        }
        bool succeeded = true;
        m_vertexBuffer = uploader.CreateBufferWithData(std::as_bytes(vertices), L"MeshVertexBuffer");
        m_indexBuffer = uploader.CreateBufferWithData(std::as_bytes(indices), L"MeshIndexBuffer");
        // 輪郭線の平均した法線（どの Mesh も持つ。作るのは呼ぶ側。8e の ① から、CPU の段で作れるように外に出した）
        m_outlineNormalBuffer = uploader.CreateBufferWithData(std::as_bytes(outlineNormals), L"MeshOutlineNormalBuffer");
        succeeded = m_vertexBuffer && m_indexBuffer && m_outlineNormalBuffer;
        if (succeeded && !outlineScales.empty()) {
            m_outlineScaleBuffer = uploader.CreateBufferWithData(std::as_bytes(outlineScales), L"MeshOutlineScaleBuffer");
            succeeded = m_outlineScaleBuffer != nullptr;
        }
        if (succeeded && !skinWeights.empty()) {
            m_skinWeightBuffer = uploader.CreateBufferWithData(std::as_bytes(skinWeights), L"MeshSkinWeightBuffer");
            succeeded = m_skinWeightBuffer != nullptr;
        }
        // メッシュシェーダーの物（メッシュレットのバッファと、上のバッファの生の SRV。7b）。メッシュシェーダーのある GPU でだけ、同じ写しで作る
        if (succeeded && device.IsMeshShaderSupported()) {
            MeshletSourceBuffers sources;
            sources.m_vertexBuffer = m_vertexBuffer.Get();
            sources.m_outlineScaleBuffer = m_outlineScaleBuffer.Get();
            sources.m_outlineNormalBuffer = m_outlineNormalBuffer.Get();
            sources.m_skinWeightBuffer = m_skinWeightBuffer.Get();
            sources.m_vertexCount = static_cast<std::uint32_t>(vertices.size());
            auto meshletResources = std::make_unique<MeshletResources>();
            // メッシュレットは、CPU の段（TryPrepareMeshData）か、この関数の頭で作ってある（インデックスを並べ替えるので、インデックスのバッファより前に作る）
            succeeded = meshletResources->Create(device, uploader, sources, std::move(*meshlets));
            if (succeeded && meshletResources->IsCreated()) {
                m_meshletResources = std::move(meshletResources); // 三角形の無い Mesh では作られない（持たない）
            }
        }
        // 写しの命令を出して待つ（失敗しても、積んだ分を捨てるために End は呼ぶ）。Error は ResourceUploader が出す
        if (opensHere && !uploader.End()) {
            succeeded = false;
        }
        return succeeded;
    }

    MeshRaytracingResources& Mesh::GetRaytracingResources() const {
        if (!m_raytracingResources) {
            m_raytracingResources = std::make_unique<MeshRaytracingResources>();
        }
        return *m_raytracingResources;
    }

    void Mesh::Destroy() {
        // BLAS は頂点とインデックスから作った物なので、一緒に手放す（GPU がまだ読んでいるかもしれないので、遅延して）
        if (m_raytracingResources && m_device != nullptr) {
            m_raytracingResources->Release(*m_device);
        }
        m_raytracingResources.reset();
        // メッシュシェーダーの物も、頂点とインデックスから作った物なので一緒に手放す（遅延して）
        if (m_meshletResources && m_device != nullptr) {
            m_meshletResources->Release(*m_device);
        }
        m_meshletResources.reset();
        m_physics.reset();
        m_fileInfo = MeshFileInfo{};
        m_springBones.reset();
        m_bodyColliders.reset();
        m_morphs.reset();
        m_skeleton.reset();
        // GPU がまだ読んでいるかもしれないので、遅延解放の列に渡す（Release は、そのフレームのフェンスが進んでから）
        if (m_device != nullptr) {
            m_device->ReleaseLater(std::move(m_vegetationWindBuffer));
            m_device->ReleaseLater(std::move(m_skinWeightBuffer));
            m_device->ReleaseLater(std::move(m_outlineNormalBuffer));
            m_device->ReleaseLater(std::move(m_outlineScaleBuffer));
            m_device->ReleaseLater(std::move(m_indexBuffer));
            m_device->ReleaseLater(std::move(m_vertexBuffer));
        }
        m_vegetationWindBuffer.Reset();
        m_skinWeightBuffer.Reset();
        m_outlineNormalBuffer.Reset();
        m_outlineScaleBuffer.Reset();
        m_indexBuffer.Reset();
        m_vertexBuffer.Reset();
        m_device = nullptr;
        m_vertexCount = 0;
        m_indexCount = 0;
        m_subMeshes.clear();
        m_localBoundsMin = Vector3::Zero();
        m_localBoundsMax = Vector3::Zero();
    }

    void Mesh::Bind(ID3D12GraphicsCommandList* commandList) const {
        const D3D12_VERTEX_BUFFER_VIEW vertexBufferView = MakeVertexBufferView(m_vertexBuffer.Get(), static_cast<std::uint64_t>(m_vertexCount) * sizeof(VertexPositionNormalTexture), sizeof(VertexPositionNormalTexture));
        commandList->IASetVertexBuffers(0, 1, &vertexBufferView);
        D3D12_INDEX_BUFFER_VIEW indexBufferView{};
        indexBufferView.BufferLocation = m_indexBuffer ? m_indexBuffer->GetGPUVirtualAddress() : 0;
        indexBufferView.SizeInBytes = static_cast<UINT>(static_cast<std::uint64_t>(m_indexCount) * sizeof(std::uint32_t));
        indexBufferView.Format = DXGI_FORMAT_R32_UINT;
        commandList->IASetIndexBuffer(&indexBufferView);
        commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    }

    void Mesh::BindOutlineScales(ID3D12GraphicsCommandList* commandList, std::uint64_t fallbackOnesGpuAddress) const {
        // 倍率の無い Mesh は、1 つの 1.0 をストライド 0 で置き、全部の頂点が同じ値を読む（輪郭線は材質の太さのまま）
        const bool hasScales = m_outlineScaleBuffer != nullptr;
        D3D12_VERTEX_BUFFER_VIEW view{};
        view.BufferLocation = hasScales ? m_outlineScaleBuffer->GetGPUVirtualAddress() : fallbackOnesGpuAddress;
        view.SizeInBytes = hasScales ? static_cast<UINT>(static_cast<std::uint64_t>(m_vertexCount) * sizeof(float)) : static_cast<UINT>(sizeof(float));
        view.StrideInBytes = hasScales ? static_cast<UINT>(sizeof(float)) : 0;
        commandList->IASetVertexBuffers(kOutlineScaleSlot, 1, &view);
    }

    void Mesh::BindOutlineNormals(ID3D12GraphicsCommandList* commandList) const {
        const D3D12_VERTEX_BUFFER_VIEW view = MakeVertexBufferView(m_outlineNormalBuffer.Get(), static_cast<std::uint64_t>(m_vertexCount) * sizeof(VertexOutlineNormal), sizeof(VertexOutlineNormal));
        commandList->IASetVertexBuffers(kOutlineNormalSlot, 1, &view);
    }

    bool Mesh::CreateVegetationWind(GraphicsDevice& device, std::span<const VertexVegetationWind> wind) {
        if (m_device != nullptr) {
            m_device->ReleaseLater(std::move(m_vegetationWindBuffer));
        }
        m_vegetationWindBuffer.Reset();
        if (m_vertexBuffer == nullptr || wind.size() != m_vertexCount || wind.empty()) {
            ENGINE_LOG_ERROR(std::format("failed: vegetation wind weights need a created mesh and one weight per vertex (vertices {}, weights {}).", m_vertexCount, wind.size()));
            return false;
        }
        ResourceUploader& uploader = device.GetResourceUploader();
        const bool opensHere = !uploader.IsOpen();
        if (opensHere && !uploader.Begin()) {
            return false;
        }
        m_vegetationWindBuffer = uploader.CreateBufferWithData(std::as_bytes(wind), L"MeshVegetationWindBuffer");
        bool succeeded = m_vegetationWindBuffer != nullptr;
        if (opensHere && !uploader.End()) {
            succeeded = false;
        }
        if (!succeeded) {
            m_vegetationWindBuffer.Reset(); // Error は ResourceUploader が出す
        }
        return succeeded;
    }

    void Mesh::BindVegetationWind(ID3D12GraphicsCommandList* commandList) const {
        if (m_vegetationWindBuffer == nullptr) {
            return;
        }
        const D3D12_VERTEX_BUFFER_VIEW view = MakeVertexBufferView(m_vegetationWindBuffer.Get(), static_cast<std::uint64_t>(m_vertexCount) * sizeof(VertexVegetationWind), sizeof(VertexVegetationWind));
        commandList->IASetVertexBuffers(kVegetationWindSlot, 1, &view);
    }

    void Mesh::BindSkinWeights(ID3D12GraphicsCommandList* commandList) const {
        if (m_skinWeightBuffer == nullptr) {
            return;
        }
        const D3D12_VERTEX_BUFFER_VIEW view = MakeVertexBufferView(m_skinWeightBuffer.Get(), static_cast<std::uint64_t>(m_vertexCount) * sizeof(VertexSkinWeights), sizeof(VertexSkinWeights));
        commandList->IASetVertexBuffers(kSkinWeightSlot, 1, &view);
    }
} // namespace Engine
