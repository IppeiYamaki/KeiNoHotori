#include "Engine/Graphics/Texture.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstring>
#include <format>
#include <optional>
#include <vector>

#include <d3d12.h>

#include "ThirdParty/DirectX-Headers/include/directx/d3dx12.h"

#include "Engine/Graphics/GpuDescriptorHeap.h"
#include "Engine/Graphics/GpuMemoryTracker.h"
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Graphics/ResourceUploader.h"
#include "Engine/Graphics/TextureData.h"
#include "Engine/Graphics/UploadRing.h"
#include "Engine/Utility/Assert.h"
#include "Engine/Utility/Logger.h"

namespace Engine {
    // CPU の段（TextureData.h）の上限は、D3D12 の上限と同じ（CheckTextureSize が断る大きさは、CreateCommittedResource が断る大きさと同じ）
    static_assert(kMaxTextureDimension == D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION, "kMaxTextureDimension must match D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION.");

    namespace {
        constexpr DXGI_FORMAT kRgba8Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        constexpr DXGI_FORMAT kRgba8TypelessFormat = DXGI_FORMAT_R8G8B8A8_TYPELESS; ///< 色の絵の資源（SRV を sRGB の形式と UNORM の 2 つにする。9e1）
        constexpr DXGI_FORMAT kRgba8SrgbFormat = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;   ///< 色の絵の、場面の物が読む SRV（読むと線形の値。9e1）
        constexpr DXGI_FORMAT kR8Format = DXGI_FORMAT_R8_UNORM;
        constexpr std::uint32_t kRgba8BytesPerPixel = 4;
        constexpr std::uint32_t kR8BytesPerPixel = 1;

        /// @brief value を alignment（2 のべき乗）の倍数に切り上げる。
        [[nodiscard]] constexpr std::uint64_t AlignUp(std::uint64_t value, std::uint64_t alignment) { return (value + alignment - 1) & ~(alignment - 1); }

        /// @brief ミップの 1 段（画素は上の行から、行の間に隙間なし）。画素は呼ぶ側の列（Create に渡された画素か、TextureData の段）を指す。
        struct MipLevel {
            std::uint32_t m_width = 0;
            std::uint32_t m_height = 0;
            std::span<const std::uint8_t> m_pixels;
        };

        /// @brief 0 段の画素と、1 段目からの画素の列から、ミップの段の並びを作る（段 i の大きさは max(1, 幅 >> i) × max(1, 高さ >> i)。ミップの作り方
        ///        （BuildRgba8MipLevels）は半分に切り捨てながら 1 まで進むので、同じ大きさになる）。
        [[nodiscard]] std::vector<MipLevel> MakeMipLevels(std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> level0,
            std::span<const std::vector<std::uint8_t>> upperLevels) {
            std::vector<MipLevel> levels;
            levels.reserve(upperLevels.size() + 1);
            levels.push_back(MipLevel{ width, height, level0 });
            for (std::size_t i = 0; i < upperLevels.size(); ++i) {
                const std::uint32_t shift = static_cast<std::uint32_t>(i + 1);
                levels.push_back(MipLevel{ std::max(1u, width >> shift), std::max(1u, height >> shift), upperLevels[i] });
            }
            return levels;
        }

        /// @brief 行の間に隙間の無い画素を、destination に rowPitch の間隔で行ごとに写す（D3D11 の SysMemPitch の画素を、D3D12 の footprint の間隔に並べ直す）。
        void CopyRows(void* destination, std::uint64_t rowPitch, std::span<const std::uint8_t> pixels, std::uint64_t rowBytes, std::uint32_t rowCount) {
            ENGINE_ASSERT(pixels.size() == rowBytes * rowCount, "the pixel data does not match the rows.");
            std::uint8_t* destinationRow = static_cast<std::uint8_t*>(destination);
            const std::uint8_t* sourceRow = pixels.data();
            for (std::uint32_t row = 0; row < rowCount; ++row) {
                std::memcpy(destinationRow, sourceRow, rowBytes);
                destinationRow += rowPitch;
                sourceRow += rowBytes;
            }
        }

        /// @brief テクスチャの休む状態（読める状態）。画素シェーダーと計算シェーダーの両方の読み（D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE = PIXEL_SHADER_RESOURCE |
        ///        NON_PIXEL_SHADER_RESOURCE）。パストレース（PT1）の PathTraceCS が Material のテクスチャを読むので、PIXEL_SHADER_RESOURCE だけから広げた（計算シェーダーが
        ///        PIXEL_SHADER_RESOURCE だけのテクスチャを読むと、GPU ベースの検証が Dispatch ごとに #1358 を出す。計画の問 T16。FW12-GPU-005・009）。
        constexpr D3D12_RESOURCE_STATES kTextureReadState = D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE;

        /// @brief 既定のヒープにテクスチャを COMMON で作り、段ごとの画素を staging に写して、写しのリストに CopyTextureRegion と COPY_DEST → COMMON の遷移を、
        ///        直接のリストに COMMON → 読める状態（kTextureReadState）の遷移を積む（7d の ④。写しのキューと直接のキューの間は COMMON を経由する。FW12-GPU-009）。
        /// @param uploader 開いている ResourceUploader（staging を借り、2 本のリストに命令を積む）
        /// @return 作ったテクスチャ（失敗したら Error を出して nullptr。積んだ命令は End が出す）
        [[nodiscard]] Microsoft::WRL::ComPtr<ID3D12Resource> CreateAndUploadTexture2D(ID3D12Device* device, ResourceUploader& uploader, DXGI_FORMAT format, std::uint32_t bytesPerPixel,
            std::span<const MipLevel> levels, const wchar_t* name) {
            const std::uint32_t mipLevels = static_cast<std::uint32_t>(levels.size());
            // 既定のヒープ（GPU から見て速い。CPU からは直に書けない）。COMMON で作る（写しのキューの CopyTextureRegion で COPY_DEST へ暗黙に昇格する。写しのキューで
            // 触った資源は、その ExecuteCommandLists の終わりに COMMON へ減衰する）。読むのは直接のキューなので、直接のリストで COMMON から読む状態へ遷移させる
            const CD3DX12_RESOURCE_DESC desc = CD3DX12_RESOURCE_DESC::Tex2D(format, levels[0].m_width, levels[0].m_height, 1, static_cast<UINT16>(mipLevels));
            const CD3DX12_HEAP_PROPERTIES defaultHeap(D3D12_HEAP_TYPE_DEFAULT);
            Microsoft::WRL::ComPtr<ID3D12Resource> texture;
            const HRESULT result = device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(texture.GetAddressOf()));
            TrackGpuMemory(texture.Get(), GpuMemoryCategory::Texture); // 見積もりに数える（失敗して空なら何もしない。Backlog 13）
            if (FAILED(result)) {
                ENGINE_LOG_ERROR(std::format("failed: ID3D12Device::CreateCommittedResource for a texture ({} x {}, {} mip levels, hr=0x{:08X}).", levels[0].m_width, levels[0].m_height, mipLevels,
                    static_cast<unsigned int>(result)));
                return nullptr;
            }
            (void)texture->SetName(name);
            // 段ごとの staging の中の置き場所（512 の倍数）と行の間隔（256 の倍数）と、全部を入れる大きさは、デバイスが決める（手で計算しない）
            std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> layouts(mipLevels);
            std::vector<UINT> rowCounts(mipLevels);
            std::vector<UINT64> rowBytes(mipLevels);
            UINT64 totalBytes = 0;
            device->GetCopyableFootprints(&desc, 0, mipLevels, 0, layouts.data(), rowCounts.data(), rowBytes.data(), &totalBytes);
            const std::optional<StagingAllocation> staging = uploader.TryAllocateStaging(totalBytes, L"TextureStaging");
            if (!staging) {
                return nullptr; // Error は ResourceUploader が出す
            }
            ID3D12GraphicsCommandList* const copyList = uploader.GetCopyCommandList();
            for (std::uint32_t level = 0; level < mipLevels; ++level) {
                // 段の画素の並び（幅 × 1 画素のバイト数、高さ）が、デバイスの決めた footprint（1 行のバイト数、行の数）と合うことを確かめてから詰める
                if (rowBytes[level] != static_cast<std::uint64_t>(levels[level].m_width) * bytesPerPixel || rowCounts[level] != levels[level].m_height) {
                    ENGINE_LOG_ERROR(std::format("failed: mip level {} ({} x {}) does not match the copyable footprint ({} bytes per row, {} rows).", level, levels[level].m_width, levels[level].m_height,
                        rowBytes[level], rowCounts[level]));
                    return nullptr;
                }
                CopyRows(static_cast<std::uint8_t*>(staging->m_cpu) + layouts[level].Offset, layouts[level].Footprint.RowPitch, levels[level].m_pixels, rowBytes[level], rowCounts[level]);
                const CD3DX12_TEXTURE_COPY_LOCATION destination(texture.Get(), level);
                const CD3DX12_TEXTURE_COPY_LOCATION source(staging->m_resource, layouts[level]);
                copyList->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
            }
            // 写しのリストの終わりに COMMON へ戻す（減衰で戻るが、内蔵の Intel の GPU ベースの検証は減衰を追わないので明示する。ResourceUploader のバッファと同じ理由）。
            // 写しのリストに張れる遷移は COMMON と COPY の状態の間だけ（PIXEL_SHADER_RESOURCE へは張れない。guide の「壊して確かめる」）
            const CD3DX12_RESOURCE_BARRIER toCommon = CD3DX12_RESOURCE_BARRIER::Transition(texture.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COMMON);
            copyList->ResourceBarrier(1, &toCommon);
            // 直接のリスト（写しの後に実行される）で、画素シェーダーと計算シェーダーから読める状態へ（kTextureReadState）。これを張らないと、デバッグレイヤーが
            // ExecuteCommandLists で段ごとに #538（INVALID_SUBRESOURCE_STATE）、GPU 検証が Draw ごとに #1358（INCOMPATIBLE_TEXTURE_LAYOUT）を出す（guide の「壊して確かめる 1」）
            const CD3DX12_RESOURCE_BARRIER toRead = CD3DX12_RESOURCE_BARRIER::Transition(texture.Get(), D3D12_RESOURCE_STATE_COMMON, kTextureReadState);
            uploader.GetCommandList()->ResourceBarrier(1, &toRead);
            return texture;
        }

        /// @brief 元のバッファ（staging かリング）の sourceOffset から、テクスチャの 0 段の (x, y) に width × height の箱を写す命令と、前後のバリアを積む。
        /// @param rowPitch 元の行の間隔（256 の倍数）
        void RecordRegionCopy(ID3D12GraphicsCommandList* commandList, ID3D12Resource* texture, DXGI_FORMAT format, std::uint32_t x, std::uint32_t y, std::uint32_t width, std::uint32_t height,
            std::uint32_t rowPitch, ID3D12Resource* source, std::uint64_t sourceOffset) {
            // 読める状態（kTextureReadState）から写す先（COPY_DEST）へ戻し、写して、また読める状態へ
            D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
            footprint.Offset = sourceOffset;
            footprint.Footprint.Format = format;
            footprint.Footprint.Width = width;
            footprint.Footprint.Height = height;
            footprint.Footprint.Depth = 1;
            footprint.Footprint.RowPitch = rowPitch;
            const CD3DX12_TEXTURE_COPY_LOCATION destination(texture, 0);
            const CD3DX12_TEXTURE_COPY_LOCATION sourceLocation(source, footprint);
            const CD3DX12_RESOURCE_BARRIER toCopy = CD3DX12_RESOURCE_BARRIER::Transition(texture, kTextureReadState, D3D12_RESOURCE_STATE_COPY_DEST);
            const CD3DX12_RESOURCE_BARRIER toRead = CD3DX12_RESOURCE_BARRIER::Transition(texture, D3D12_RESOURCE_STATE_COPY_DEST, kTextureReadState);
            commandList->ResourceBarrier(1, &toCopy);
            commandList->CopyTextureRegion(&destination, x, y, 0, &sourceLocation, nullptr);
            commandList->ResourceBarrier(1, &toRead);
        }

        /// @brief 作って写したテクスチャと、SRV を書いた枡。
        struct CreatedTexture {
            Microsoft::WRL::ComPtr<ID3D12Resource> m_resource;
            GpuDescriptor m_descriptor;                       ///< 場面の物が読む SRV
            std::optional<GpuDescriptor> m_displayDescriptor; ///< 見た目の値のまま読む 2 つ目の SRV（色の絵だけ。9e1）
        };

        /// @brief 資源の形式と、SRV の形式（2 つ目は色の絵だけ）。
        struct TextureFormats {
            DXGI_FORMAT m_resource = DXGI_FORMAT_UNKNOWN;
            DXGI_FORMAT m_srv = DXGI_FORMAT_UNKNOWN;
            DXGI_FORMAT m_displaySrv = DXGI_FORMAT_UNKNOWN; ///< UNKNOWN なら 2 つ目の SRV を作らない
        };

        /// @brief RGBA8 の絵の、色の空間ごとの形式（Color は TYPELESS の資源に sRGB の形式と UNORM の SRV。Data は UNORM の 1 つ。9e1）。
        [[nodiscard]] TextureFormats MakeRgba8Formats(TextureColorSpace colorSpace) {
            if (colorSpace == TextureColorSpace::Color) {
                return { kRgba8TypelessFormat, kRgba8SrgbFormat, kRgba8Format };
            }
            return { kRgba8Format, kRgba8Format, DXGI_FORMAT_UNKNOWN };
        }

        /// @brief 枡に、resource の全部のミップを読む 2D の SRV を format で書く。
        void WriteTexture2DSrv(ID3D12Device* device, ID3D12Resource* resource, DXGI_FORMAT format, std::uint32_t mipLevels, const GpuDescriptor& descriptor) {
            D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
            srvDesc.Format = format;
            srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; // R8 は (r, 0, 0, 1) で読まれる（D3D11 と同じ）
            srvDesc.Texture2D.MipLevels = mipLevels;
            device->CreateShaderResourceView(resource, &srvDesc, descriptor.m_cpu);
        }

        /// @brief テクスチャを作って全部の段を写し（開いていなければ ResourceUploader を自分で開いて閉じる = 1 回待つ）、枡を借りて SRV を書く（色の絵は 2 つ）。
        /// @return 失敗したら Error を出して std::nullopt（作った資源は遅延解放の列へ）
        [[nodiscard]] std::optional<CreatedTexture> CreateTextureWithView(GraphicsDevice& device, const TextureFormats& formats, std::uint32_t bytesPerPixel, std::span<const MipLevel> levels,
            const wchar_t* name) {
            ResourceUploader& uploader = device.GetResourceUploader();
            // 呼ぶ側（AssetManager::LoadModel）がまとめて Begin / End していれば、それに乗る（Mesh::Create と同じ）
            const bool opensHere = !uploader.IsOpen();
            if (opensHere && !uploader.Begin()) {
                return std::nullopt;
            }
            Microsoft::WRL::ComPtr<ID3D12Resource> resource = CreateAndUploadTexture2D(device.GetDevice(), uploader, formats.m_resource, bytesPerPixel, levels, name);
            // 写しの命令を出して待つ（失敗しても、積んだ分を捨てるために End は呼ぶ）。Error は ResourceUploader が出す
            if (opensHere && !uploader.End()) {
                // 出したリストが参照したまま（待ちの間にデバイスが落ちた）かもしれないので、即座に Release せず遅延解放の列へ（落ちたデバイスなら列ごと捨てられる）
                device.ReleaseLater(resource);
                resource.Reset();
            }
            if (resource == nullptr) {
                return std::nullopt;
            }
            // SRV の枡（固定。描く側が枡の番号をテクスチャの番号のルート定数に置く）。借りられなければ、写した資源は遅延解放の列へ（呼ぶ側の Begin / End に乗っていると、まだ写していないため）
            const std::optional<GpuDescriptor> descriptor = device.GetGpuDescriptorHeap().TryAllocate();
            if (!descriptor) {
                ENGINE_LOG_ERROR("failed: no free shader-visible descriptor for the texture's SRV.");
                device.ReleaseLater(resource);
                return std::nullopt;
            }
            const std::uint32_t mipLevels = static_cast<std::uint32_t>(levels.size());
            WriteTexture2DSrv(device.GetDevice(), resource.Get(), formats.m_srv, mipLevels, *descriptor);
            CreatedTexture created{ std::move(resource), *descriptor, std::nullopt };
            if (formats.m_displaySrv != DXGI_FORMAT_UNKNOWN) {
                // 色の絵の 2 つ目の枡（見た目の値のまま読む UNORM。9e1）。借りられなければ、1 つ目の枡も返して失敗にする（枡を 1 つだけ持つ色の絵を作らない）
                const std::optional<GpuDescriptor> displayDescriptor = device.GetGpuDescriptorHeap().TryAllocate();
                if (!displayDescriptor) {
                    ENGINE_LOG_ERROR("failed: no free shader-visible descriptor for the texture's display SRV.");
                    device.FreeDescriptorLater(created.m_descriptor);
                    device.ReleaseLater(created.m_resource);
                    return std::nullopt;
                }
                WriteTexture2DSrv(device.GetDevice(), created.m_resource.Get(), formats.m_displaySrv, mipLevels, *displayDescriptor);
                created.m_displayDescriptor = *displayDescriptor;
            }
            return created;
        }
    } // namespace

    Texture::Texture() = default;

    Texture::~Texture() { Destroy(); }

    bool Texture::Create(GraphicsDevice& device, std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> rgba8Pixels, bool shouldGenerateMips, const wchar_t* name,
        TextureColorSpace colorSpace) {
        Destroy();
        if (!CheckTextureSize(width, height) || !CheckRgba8PixelCount(width, height, rgba8Pixels.size())) {
            return false;
        }
        // ミップは CPU で作る（D3D12 に GenerateMips は無い。計算シェーダーで作るのは 7 の段）。0 段は写さずに渡された画素を指す（TextureData の道と同じ関数）
        const std::vector<std::vector<std::uint8_t>> upperLevels =
            shouldGenerateMips ? BuildRgba8MipLevels(width, height, rgba8Pixels, colorSpace) : std::vector<std::vector<std::uint8_t>>();
        const std::vector<MipLevel> levels = MakeMipLevels(width, height, rgba8Pixels, upperLevels);
        std::optional<CreatedTexture> created = CreateTextureWithView(device, MakeRgba8Formats(colorSpace), kRgba8BytesPerPixel, levels, name);
        if (!created) {
            return false; // Error は出してある。Destroy の直後なので中身は無いまま
        }
        m_device = &device;
        m_resource = std::move(created->m_resource);
        m_srvCpuPointer = created->m_descriptor.m_cpu.ptr;
        m_srvGpuPointer = created->m_descriptor.m_gpu.ptr;
        m_srvIndex = created->m_descriptor.m_index;
        AdoptDisplayDescriptor(created->m_displayDescriptor);
        m_width = width;
        m_height = height;
        m_mipLevels = static_cast<std::uint32_t>(levels.size());
        m_format = TextureFormat::Rgba8;
        m_isWritable = false;
        m_colorSpace = colorSpace;
        // LoadModel が AlphaMode を選ぶのに使う
        m_hasTransparentPixels = HasAnyTransparentPixel(rgba8Pixels);
        return true;
    }

    bool Texture::Create(GraphicsDevice& device, const TextureData& data, const wchar_t* name) {
        Destroy();
        if (!CheckTextureSize(data.m_width, data.m_height)) {
            return false;
        }
        if (data.m_levels.empty()) {
            ENGINE_LOG_ERROR(std::format("failed: texture data has no levels ({} x {}).", data.m_width, data.m_height));
            return false;
        }
        if (!CheckRgba8PixelCount(data.m_width, data.m_height, data.m_levels[0].size())) {
            return false;
        }
        // 段の数は 1×1 までの数を超えない（段の大きさを半分ずつにするので）。段ごとの画素の数も確かめる（TryPrepareTextureData の物なら合う。手で作った物の誤りを、
        // 写す前に断る。CreateAndUploadTexture2D も footprint と比べるが、そこでは段の画素を読み越す前に気づけない）
        const std::uint32_t fullLevelCount = static_cast<std::uint32_t>(std::bit_width(std::max(data.m_width, data.m_height)));
        if (data.m_levels.size() > fullLevelCount) {
            ENGINE_LOG_ERROR(std::format("failed: texture data has {} levels, more than the {} levels of {} x {}.", data.m_levels.size(), fullLevelCount, data.m_width, data.m_height));
            return false;
        }
        const std::vector<MipLevel> levels = MakeMipLevels(data.m_width, data.m_height, data.m_levels[0], std::span<const std::vector<std::uint8_t>>(data.m_levels).subspan(1));
        for (std::size_t level = 1; level < levels.size(); ++level) {
            const std::uint64_t expectedByteCount = static_cast<std::uint64_t>(levels[level].m_width) * levels[level].m_height * kRgba8BytesPerPixel;
            if (levels[level].m_pixels.size() != expectedByteCount) {
                ENGINE_LOG_ERROR(std::format("failed: texture data level {} has {} bytes, expected {} bytes for {} x {}.", level, levels[level].m_pixels.size(), expectedByteCount,
                    levels[level].m_width, levels[level].m_height));
                return false;
            }
        }
        std::optional<CreatedTexture> created = CreateTextureWithView(device, MakeRgba8Formats(data.m_colorSpace), kRgba8BytesPerPixel, levels, name);
        if (!created) {
            return false; // Error は出してある。Destroy の直後なので中身は無いまま
        }
        m_device = &device;
        m_resource = std::move(created->m_resource);
        m_srvCpuPointer = created->m_descriptor.m_cpu.ptr;
        m_srvGpuPointer = created->m_descriptor.m_gpu.ptr;
        m_srvIndex = created->m_descriptor.m_index;
        AdoptDisplayDescriptor(created->m_displayDescriptor);
        m_width = data.m_width;
        m_height = data.m_height;
        m_mipLevels = static_cast<std::uint32_t>(levels.size());
        m_format = TextureFormat::Rgba8;
        m_isWritable = false;
        m_colorSpace = data.m_colorSpace;
        // 透ける画素の印は、CPU の段（TryPrepareTextureData）が 0 段を見て覚えた物
        m_hasTransparentPixels = data.m_hasTransparentPixels;
        return true;
    }

    bool Texture::CreateWritableR8(GraphicsDevice& device, std::uint32_t width, std::uint32_t height, const wchar_t* name) {
        Destroy();
        if (!CheckTextureSize(width, height)) {
            return false;
        }
        // 初めの画素は全部 0（字のアトラスの空き。SDF の 0 は字から最も遠い外）。1 段だけ、同じ道で写す
        const std::vector<std::uint8_t> zeroPixels(static_cast<std::size_t>(width) * height, 0);
        const MipLevel level{ width, height, zeroPixels };
        std::optional<CreatedTexture> created =
            CreateTextureWithView(device, TextureFormats{ kR8Format, kR8Format, DXGI_FORMAT_UNKNOWN }, kR8BytesPerPixel, std::span<const MipLevel>(&level, 1), name);
        if (!created) {
            return false;
        }
        m_device = &device;
        m_resource = std::move(created->m_resource);
        m_srvCpuPointer = created->m_descriptor.m_cpu.ptr;
        m_srvGpuPointer = created->m_descriptor.m_gpu.ptr;
        m_srvIndex = created->m_descriptor.m_index;
        AdoptDisplayDescriptor(created->m_displayDescriptor);
        m_width = width;
        m_height = height;
        m_mipLevels = 1;
        m_format = TextureFormat::R8;
        m_isWritable = true;
        m_hasTransparentPixels = false;
        return true;
    }

    bool Texture::CreateWritableRgba8(GraphicsDevice& device, std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> rgba8Pixels, TextureColorSpace colorSpace,
        const wchar_t* name) {
        Destroy();
        if (!CheckTextureSize(width, height)) {
            return false;
        }
        // 初めの画素（空なら全部 0）。1 段だけ、読み込みの絵と同じ道で写す（ミップは作らない。範囲を書くたびに作り直せないため）
        std::vector<std::uint8_t> zeroPixels;
        if (rgba8Pixels.empty()) {
            zeroPixels.assign(static_cast<std::size_t>(width) * height * kRgba8BytesPerPixel, 0);
            rgba8Pixels = zeroPixels;
        }
        else if (!CheckRgba8PixelCount(width, height, rgba8Pixels.size())) {
            return false;
        }
        const MipLevel level{ width, height, rgba8Pixels };
        std::optional<CreatedTexture> created = CreateTextureWithView(device, MakeRgba8Formats(colorSpace), kRgba8BytesPerPixel, std::span<const MipLevel>(&level, 1), name);
        if (!created) {
            return false;
        }
        m_device = &device;
        m_resource = std::move(created->m_resource);
        m_srvCpuPointer = created->m_descriptor.m_cpu.ptr;
        m_srvGpuPointer = created->m_descriptor.m_gpu.ptr;
        m_srvIndex = created->m_descriptor.m_index;
        AdoptDisplayDescriptor(created->m_displayDescriptor);
        m_width = width;
        m_height = height;
        m_mipLevels = 1;
        m_format = TextureFormat::Rgba8;
        m_isWritable = true;
        m_colorSpace = colorSpace;
        m_hasTransparentPixels = false;
        return true;
    }

    bool Texture::WriteR8Region(GraphicsDevice& device, std::uint32_t x, std::uint32_t y, std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> pixels) {
        if (!m_isWritable || m_format != TextureFormat::R8 || m_resource == nullptr) {
            ENGINE_ASSERT(false, "WriteR8Region needs a texture created by CreateWritableR8.");
            return false;
        }
        return WriteRegion(device, x, y, width, height, pixels);
    }

    bool Texture::WriteRgba8Region(GraphicsDevice& device, std::uint32_t x, std::uint32_t y, std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> rgba8Pixels) {
        if (!m_isWritable || m_format != TextureFormat::Rgba8 || m_resource == nullptr) {
            ENGINE_ASSERT(false, "WriteRgba8Region needs a texture created by CreateWritableRgba8.");
            return false;
        }
        return WriteRegion(device, x, y, width, height, rgba8Pixels);
    }

    bool Texture::WriteRegion(GraphicsDevice& device, std::uint32_t x, std::uint32_t y, std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> pixels) {
        ENGINE_ASSERT(&device == m_device, "the texture region is written with a different GraphicsDevice than Create.");
        // 写す元の形式は資源の形式（色の RGBA8 は TYPELESS）、1 画素のバイト数は形式で決まる
        const bool isR8 = m_format == TextureFormat::R8;
        const DXGI_FORMAT format = isR8 ? kR8Format : MakeRgba8Formats(m_colorSpace).m_resource;
        const std::uint32_t bytesPerPixel = isR8 ? kR8BytesPerPixel : kRgba8BytesPerPixel;
        // 範囲は 64 ビットで比べる（x + width の桁あふれで、外の範囲を中と見ないため）
        const bool isInside = width > 0 && height > 0 && static_cast<std::uint64_t>(x) + width <= m_width && static_cast<std::uint64_t>(y) + height <= m_height;
        if (!isInside) {
            ENGINE_ASSERT(false, "the texture region to write is empty or outside the texture.");
            return false;
        }
        const std::uint64_t rowBytes = static_cast<std::uint64_t>(width) * bytesPerPixel;
        if (pixels.size() != rowBytes * height) {
            ENGINE_ASSERT(false, "the pixel count does not match the texture region to write.");
            return false;
        }
        // 元の行の間隔は 256 の倍数、置き場所は 512 の倍数（D3D12 の決まり。行の間隔は、1 行のバイト数を切り上げた物）
        const std::uint32_t rowPitch = static_cast<std::uint32_t>(AlignUp(rowBytes, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT));
        const std::uint64_t byteCount = static_cast<std::uint64_t>(rowPitch) * height;
        if (device.IsFrameOpen()) {
            // フレームの中: リングの区画に書き、主の今の束のコマンドリスト（GetCommandList）で写す（待たない。区画は BeginFrame がフェンスを待った後に戻るので、前のフレームの写しを壊さない）
            UploadRing& ring = device.GetUploadRing();
            const std::optional<UploadAllocation> allocation = ring.TryAllocate(byteCount, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);
            if (!allocation) {
                return false; // 区画が足りない（Error はリングが 1 フレームに 1 回出す）。1 ページ全部のような大きな範囲は、フレームの外で書く
            }
            CopyRows(allocation->m_cpu, rowPitch, pixels, rowBytes, height);
            RecordRegionCopy(device.GetCommandList(), m_resource.Get(), format, x, y, width, height, rowPitch, ring.GetResource(), allocation->m_offset);
            return true;
        }
        // フレームの外: ResourceUploader の staging に書いて同じ命令を積み、写し終わるまで待つ（字のアトラスは字が増えたときだけ）
        ResourceUploader& uploader = device.GetResourceUploader();
        const bool opensHere = !uploader.IsOpen();
        if (opensHere && !uploader.Begin()) {
            return false;
        }
        bool succeeded = false;
        if (const std::optional<StagingAllocation> staging = uploader.TryAllocateStaging(byteCount, L"TextureRegionStaging")) {
            CopyRows(staging->m_cpu, rowPitch, pixels, rowBytes, height);
            RecordRegionCopy(uploader.GetCommandList(), m_resource.Get(), format, x, y, width, height, rowPitch, staging->m_resource, 0);
            succeeded = true;
        }
        if (opensHere && !uploader.End()) {
            succeeded = false;
        }
        return succeeded;
    }

    void Texture::Destroy() {
        if (m_device != nullptr) {
            // GPU がまだ読んでいるかもしれないので、資源は遅延解放の列へ、枡は返す予約へ（どちらも、このフレームのフェンスの値が完了してから手放す）
            if (m_srvGpuPointer != 0) {
                GpuDescriptor descriptor;
                descriptor.m_cpu.ptr = static_cast<SIZE_T>(m_srvCpuPointer);
                descriptor.m_gpu.ptr = m_srvGpuPointer;
                descriptor.m_index = m_srvIndex;
                m_device->FreeDescriptorLater(descriptor);
            }
            if (m_displaySrvCpuPointer != 0) {
                GpuDescriptor displayDescriptor;
                displayDescriptor.m_cpu.ptr = static_cast<SIZE_T>(m_displaySrvCpuPointer);
                displayDescriptor.m_gpu.ptr = m_displaySrvGpuPointer;
                displayDescriptor.m_index = m_displaySrvIndex;
                m_device->FreeDescriptorLater(displayDescriptor);
            }
            m_device->ReleaseLater(m_resource);
        }
        m_resource.Reset();
        m_device = nullptr;
        m_srvCpuPointer = 0;
        m_srvGpuPointer = 0;
        m_srvIndex = 0;
        m_displaySrvCpuPointer = 0;
        m_displaySrvGpuPointer = 0;
        m_displaySrvIndex = 0;
        m_width = 0;
        m_height = 0;
        m_mipLevels = 0;
        m_hasTransparentPixels = false;
        m_format = TextureFormat::Rgba8;
        m_isWritable = false;
        m_colorSpace = TextureColorSpace::Data;
    }

    void Texture::AdoptDisplayDescriptor(const std::optional<GpuDescriptor>& displayDescriptor) {
        // 色の絵は 2 つ目の枡を持ち、ほかの絵は 1 つ目の枡を「見た目の値の SRV」としても返す（手放すのは持っている枡だけ）
        if (displayDescriptor) {
            m_displaySrvCpuPointer = displayDescriptor->m_cpu.ptr;
            m_displaySrvGpuPointer = displayDescriptor->m_gpu.ptr;
            m_displaySrvIndex = displayDescriptor->m_index;
            return;
        }
        m_displaySrvCpuPointer = 0;
        m_displaySrvGpuPointer = m_srvGpuPointer;
        m_displaySrvIndex = m_srvIndex;
    }
} // namespace Engine
