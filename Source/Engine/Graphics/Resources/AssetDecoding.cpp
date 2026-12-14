#include "Engine/Graphics/Resources/AssetDecoding.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <format>
#include <iterator>
#include <system_error>
#include <utility>

#include "Engine/Graphics/Animation/ModelBodyColliders.h"
#include "Engine/Graphics/Animation/ModelMorphs.h"
#include "Engine/Graphics/Animation/ModelPhysics.h"
#include "Engine/Graphics/Animation/ModelSkeleton.h"
#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/MeshOptimizer.h"
#include "Engine/Graphics/Resources/FbxParser.h"
#include "Engine/Graphics/Resources/ImageData.h"
#include "Engine/Graphics/Resources/ImageLoader.h"
#include "Engine/Graphics/Resources/TextureCache.h"
#include "Engine/Graphics/Resources/VmdParser.h"
#include "Engine/Platform/Audio/MediaFoundationDecoder.h"
#include "Engine/Platform/Audio/WavParser.h"
#include "Engine/Utility/FileRead.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        /// @brief 英字の A〜Z だけを小文字にする（全角の英字とほかの文字は変えない）。
        [[nodiscard]] std::filesystem::path ToLowerAscii(const std::filesystem::path& path) {
            std::filesystem::path::string_type text = path.native();
            for (std::filesystem::path::value_type& character : text) {
                if (character >= L'A' && character <= L'Z') {
                    character = static_cast<std::filesystem::path::value_type>(character - L'A' + L'a');
                }
            }
            return std::filesystem::path(std::move(text));
        }
    } // namespace

    bool TryMakeAssetKey(const std::filesystem::path& path, std::filesystem::path& outRelative, std::filesystem::path& outKey) {
        // is_absolute() では足りない（"/x.png" と "C:x.png" は false になるが、root / path はルートを置き換える）
        if (path.empty() || path.has_root_path()) {
            return false;
        }
        // 正規化した結果も見る（"Textures/../C:/x.png" は、正規化すると "C:\x.png" に戻る）
        const std::filesystem::path normalized = path.lexically_normal();
        if (normalized.empty() || normalized == std::filesystem::path(L".") || normalized.has_root_path() || !normalized.has_filename() || *normalized.begin() == std::filesystem::path(L"..")) {
            return false;
        }
        outRelative = normalized;
        outKey = ToLowerAscii(normalized);
        return true;
    }

    std::filesystem::path ToSlashSeparated(const std::filesystem::path& path) { return std::filesystem::path(path.generic_wstring()); }

    std::string FormatAssetFileNotFound(std::string_view kind, const std::filesystem::path& writtenPath, const std::filesystem::path& key, const std::filesystem::path& fullPath) {
        const std::string_view hint = *key.begin() == std::filesystem::path(L"assets") ? " The path is relative to the Assets folder; remove the leading Assets/." : "";
        return std::format("failed: {} file not found ({}, {}).{}", kind, PathToUtf8(writtenPath), PathToUtf8(fullPath), hint);
    }

    bool IsLoadableMeshExtension(const std::filesystem::path& key) {
        const std::filesystem::path extension = key.extension();
        return extension == std::filesystem::path(L".obj") || extension == std::filesystem::path(L".pmx") || extension == std::filesystem::path(L".gltf") ||
            extension == std::filesystem::path(L".glb") || extension == std::filesystem::path(L".fbx") || extension == std::filesystem::path(L".vrm");
    }

    std::string FormatUnsupportedMeshFileType(std::string_view kind, const std::filesystem::path& writtenPath) {
        return std::format("failed: unsupported {} file type ({}); only .obj, .pmx, .gltf, .glb, .fbx and .vrm can be loaded.", kind, PathToUtf8(writtenPath));
    }

    std::filesystem::path MakeEmbeddedImagePath(const std::filesystem::path& modelPath, std::uint32_t imageIndex) {
        // 「GltfCrate.glb#images」をフォルダの名前のように扱う（鍵を TryMakeAssetKey と同じ形にして、読み直しの頼み（RequestTextureReload）が、資産の窓の
        // 名前から同じ鍵を引けるようにする。Game が LoadTexture に書く名前ではない（その画像の Texture が生きている間だけ当たり、切れると「file not found」）
        return std::filesystem::path(modelPath.native() + std::format(L"#images/{}", imageIndex)).lexically_normal();
    }

    MToonToonRamp MakeMToonToonRamp(const GltfMToonData& mtoon, std::uint32_t height) {
        MToonToonRamp ramp;
        ramp.m_height = std::max(height, 1u);
        const std::array<float, 3> lit{ mtoon.m_color.x, mtoon.m_color.y, mtoon.m_color.z };
        const std::array<float, 3> shade{ mtoon.m_shadeColor.x, mtoon.m_shadeColor.y, mtoon.m_shadeColor.z };
        std::array<float, 3> base{};
        for (std::size_t c = 0; c < 3; ++c) {
            base[c] = std::max({ lit[c], shade[c], 1.0e-4f });
        }
        ramp.m_baseColor = Vector4(base[0], base[1], base[2], std::clamp(mtoon.m_color.w, 0.0f, 1.0f));
        const float shift = mtoon.m_shadeShift;
        const float maxThreshold = 1.0f + (shift - 1.0f) * mtoon.m_shadeToony;
        const float range = std::max(maxThreshold - shift, 1.0e-3f);
        ramp.m_pixels.resize(static_cast<std::size_t>(ramp.m_height) * 4);
        for (std::uint32_t y = 0; y < ramp.m_height; ++y) {
            // 行の真ん中の v から N·L を戻す（v = 0.5 − 0.5 × N·L）
            const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(ramp.m_height);
            const float normalDotLight = 1.0f - 2.0f * v;
            // 1.0 の式（9m8c）は、N·L にずれを足して −1 + 硬さ から 1 − 硬さ までで段にする
            const float edge = -1.0f + mtoon.m_shadeToony;
            const float t = mtoon.m_isVrm1 ? std::clamp((normalDotLight + shift - edge) / std::max(-2.0f * edge, 1.0e-3f), 0.0f, 1.0f)
                                           : std::clamp((normalDotLight - shift) / range, 0.0f, 1.0f);
            for (std::size_t c = 0; c < 3; ++c) {
                const float value = std::clamp((shade[c] + (lit[c] - shade[c]) * t) / base[c], 0.0f, 1.0f);
                ramp.m_pixels[static_cast<std::size_t>(y) * 4 + c] = static_cast<std::uint8_t>(std::lround(value * 255.0f));
            }
            ramp.m_pixels[static_cast<std::size_t>(y) * 4 + 3] = 255;
        }
        return ramp;
    }

    float ToMaterialOutlineSize(const GltfMToonData& mtoon) {
        constexpr float metersPerOutlineSize = 0.0046f; // Material の輪郭線の太さ 1 の、近くでのワールドの太さ
        switch (mtoon.m_outlineWidthMode) {
        case GltfMToonOutlineWidthMode::World:
            return mtoon.m_outlineWidth * 0.01f / metersPerOutlineSize;
        case GltfMToonOutlineWidthMode::Screen:
            return mtoon.m_outlineWidth * 0.01f / kOutlineScreenHeightRatioPerSize; // 百分率 → 比 → 画面の形の太さ（9m8c）
        case GltfMToonOutlineWidthMode::None:
        default:
            return 0.0f;
        }
    }

    bool IsLoadableMotionExtension(const std::filesystem::path& key) {
        const std::filesystem::path extension = key.extension();
        return extension == std::filesystem::path(L".vmd") || extension == std::filesystem::path(L".fbx") || extension == std::filesystem::path(L".gltf") ||
            extension == std::filesystem::path(L".glb") || extension == std::filesystem::path(L".vrma");
    }

    std::string FormatUnsupportedMotionFileType(const std::filesystem::path& writtenPath) {
        return std::format("failed: unsupported motion file type ({}); only .vmd, .fbx, .gltf, .glb and .vrma can be loaded as a motion.", PathToUtf8(writtenPath));
    }

    bool IsLoadableSoundExtension(const std::filesystem::path& key) { return key.extension() == std::filesystem::path(L".wav") || IsMediaFoundationSoundExtension(key); }

    bool IsMediaFoundationSoundExtension(const std::filesystem::path& key) {
        const std::filesystem::path extension = key.extension();
        return extension == std::filesystem::path(L".mp3") || extension == std::filesystem::path(L".flac") || extension == std::filesystem::path(L".m4a") ||
            extension == std::filesystem::path(L".wma");
    }

    std::string FormatUnsupportedSoundFileType(const std::filesystem::path& writtenPath) {
        return std::format("failed: unsupported sound file type ({}); a sound must be .wav, .mp3, .flac, .m4a or .wma (convert OGG to one of them).", PathToUtf8(writtenPath));
    }

    DecodedTexture DecodeTextureFile(const ImageLoader& imageLoader, const AssetFileRequest& request, TextureColorSpace colorSpace, TextureCache* cache) {
        DecodedTexture result;
        // WIC を呼ぶ前に、ファイルが無いことを Game が書いたパスとフルパスで知らせる
        std::error_code error;
        if (!std::filesystem::exists(request.m_fullPath, error)) {
            result.m_error = FormatAssetFileNotFound("texture", request.m_writtenPath, request.m_key, request.m_fullPath);
            return result;
        }
        // 画像の変換の置き場（Backlog の 18）: ファイルの中身の要約で引く。読めないファイルは、下の WIC が今までどおりの Error を出す
        std::optional<std::uint64_t> contentHash;
        if (cache != nullptr && cache->IsEnabled()) {
            const auto hashStart = std::chrono::steady_clock::now();
            if (const std::optional<std::string> bytes = TryReadFile(request.m_fullPath)) {
                contentHash = HashTextureCacheBytes(std::span(reinterpret_cast<const std::uint8_t*>(bytes->data()), bytes->size()));
                const double hashMilliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - hashStart).count();
                if (std::optional<TextureData> cached = cache->TryLoad(*contentHash, colorSpace, true, request.m_writtenPath, hashMilliseconds)) {
                    result.m_data = std::move(cached);
                    return result;
                }
            }
        }
        const auto convertStart = std::chrono::steady_clock::now();
        std::optional<ImageData> image = imageLoader.TryLoad(request.m_fullPath);
        if (!image) {
            return result; // Error は ImageLoader が出す
        }
        // ミップと透ける画素の印まで作る（Texture::Create が主のスレッドで作っていた物）。大きさの誤りの Error は TryPrepareTextureData が出す
        result.m_data = TryPrepareTextureData(image->m_width, image->m_height, std::move(image->m_pixels), true, colorSpace);
        if (cache != nullptr && result.m_data.has_value()) {
            cache->RecordConversion(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - convertStart).count());
            if (contentHash.has_value()) {
                cache->Store(*contentHash, *result.m_data, true, request.m_writtenPath);
            }
        }
        return result;
    }

    GltfMaskAlpha FoldGltfMaskAlpha(float alpha, float alphaCutoff) {
        if (alphaCutoff <= 0.0f) {
            return { .m_baseAlpha = 1.0f, .m_alphaCutoff = 0.0f };
        }
        if (alpha < alphaCutoff) {
            return { .m_baseAlpha = 0.0f, .m_alphaCutoff = alphaCutoff };
        }
        // alpha は境目以上（0 より大きい）なので、割った値は 0〜1（丸めで 1 を超えないように収める）
        return { .m_baseAlpha = 1.0f, .m_alphaCutoff = std::min(1.0f, alphaCutoff / alpha) };
    }

    std::optional<TextureData> TryDecodeEmbeddedImage(const ImageLoader& imageLoader, const GltfImageData& image, const std::filesystem::path& name, TextureColorSpace colorSpace,
        TextureCache* cache) {
        // 画像の変換の置き場（Backlog の 18）: 画像のバイトの要約で引く（同じ画像を埋め込んだ別のモデルとも、同じ置き場のファイルを使う）
        std::optional<std::uint64_t> contentHash;
        if (cache != nullptr && cache->IsEnabled()) {
            const auto hashStart = std::chrono::steady_clock::now();
            contentHash = HashTextureCacheBytes(image.m_bytes);
            const double hashMilliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - hashStart).count();
            if (std::optional<TextureData> cached = cache->TryLoad(*contentHash, colorSpace, true, name, hashMilliseconds)) {
                return cached;
            }
        }
        // 画像の形の誤りは ImageLoader が、大きさの誤りは TryPrepareTextureData が Error を出す（名前は「モデルのパス#images/番号」）
        const auto convertStart = std::chrono::steady_clock::now();
        std::optional<ImageData> decoded = imageLoader.TryLoadFromMemory(image.m_bytes, name);
        if (!decoded) {
            return std::nullopt;
        }
        std::optional<TextureData> data = TryPrepareTextureData(decoded->m_width, decoded->m_height, std::move(decoded->m_pixels), true, colorSpace);
        if (cache != nullptr && data.has_value()) {
            cache->RecordConversion(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - convertStart).count());
            if (contentHash.has_value()) {
                cache->Store(*contentHash, *data, true, name);
            }
        }
        return data;
    }

    namespace {
        /// @brief glTF の外の .bin を読む口（.gltf のフォルダからの相対パス。Assets の外へ出るパスは読まない。.mtl と同じ決まり。形とモーションで同じ口。9m2）。
        ///        読めない理由は、TryParseGltf と TryParseGltfMotion が、どの buffer かと一緒に Error に出す。
        [[nodiscard]] GltfExternalFileReader MakeGltfExternalFileReader(const AssetFileRequest& request) {
            return [folder = request.m_relativePath.parent_path(), fullFolder = request.m_fullPath.parent_path()](const std::filesystem::path& uriPath, std::string& outBytes,
                       std::string& outError) {
                std::filesystem::path relative;
                std::filesystem::path key;
                if (!TryMakeAssetKey(folder / uriPath, relative, key)) {
                    outError = "the path must stay inside the asset folder";
                    return false;
                }
                const std::filesystem::path fullPath = (fullFolder / uriPath).lexically_normal();
                std::error_code existsError;
                if (!std::filesystem::exists(fullPath, existsError)) {
                    outError = std::format("file not found: {}", PathToUtf8(fullPath));
                    return false;
                }
                std::optional<std::string> bytes = TryReadFile(fullPath);
                if (!bytes) {
                    outError = std::format("cannot read {}", PathToUtf8(fullPath));
                    return false;
                }
                outBytes = std::move(*bytes);
                return true;
            };
        }
    } // namespace

    DecodedMesh DecodeMeshFile(const AssetFileRequest& request, std::string_view kind, bool shouldBuildMeshlets) {
        DecodedMesh result;
        // 読む前に、ファイルが無いことを Game が書いたパスとフルパスで知らせる
        std::error_code error;
        if (!std::filesystem::exists(request.m_fullPath, error)) {
            result.m_error = FormatAssetFileNotFound(kind, request.m_writtenPath, request.m_key, request.m_fullPath);
            return result;
        }
        const std::optional<std::string> contents = TryReadFile(request.m_fullPath);
        if (!contents) {
            result.m_error = std::format("failed: cannot read the {} file ({}).", kind, PathToUtf8(request.m_fullPath));
            return result;
        }
        MeshSourceData source;
        std::vector<MeshSourceData> lodSources; // glTF の名前の約束の粗い段（段 1 から順。DOD-2a の ⑤）
        const std::filesystem::path extension = request.m_key.extension();
        if (extension == std::filesystem::path(L".pmx")) {
            // 読めない PMX の Error（パス、理由、バイトの位置）は TryParsePmx が出すので、ここでは重ねて出さない（TryPrepareMeshData も同じ）
            std::optional<PmxModelData> data = TryParsePmx(std::as_bytes(std::span(*contents)), request.m_writtenPath);
            if (!data) {
                return result;
            }
            source.m_vertices = std::move(data->m_vertices);
            source.m_indices = std::move(data->m_indices);
            source.m_subMeshes = std::move(data->m_subMeshes);
            source.m_fileInfo.m_format = MeshFileFormat::Pmx;
            // 頂点のエッジ倍率は、Mesh の 2 本目の頂点バッファにする（全部 1 でも作る。OutlinePass が輪郭線の太さに掛ける）。
            // スキンの重みは 3 本目の頂点バッファにし、骨の表、モーフの表、物理の表も Mesh に持たせる（重み、モーフ、剛体の番号を、骨の表と頂点と食い違わせない）
            source.m_outlineScales = std::move(data->m_outlineScales);
            source.m_skinWeights = std::move(data->m_skinWeights);
            source.m_skeleton = std::move(data->m_skeleton);
            source.m_morphs = std::move(data->m_morphs);
            source.m_physics = std::move(data->m_physics);
            // 骨の行は b4 の定数バッファ（kMaxSkinBones 本）に入れるので、それを超えるモデルは、重みと骨を持たない（動かない）形にする。
            // モーフと物理の表は骨の表と一緒にだけ持つ（モーフはスキンする物にだけ当て、剛体は骨に付いて動き、骨を動かす）ので、どちらも持たない
            if (source.m_skeleton != nullptr && source.m_skeleton->GetBones().size() > kMaxSkinBones) {
                ENGINE_LOG_ERROR(std::format("failed: the model has {} bones, more than the {} that can be skinned; it is loaded without bones, weights, morphs or physics ({}).",
                    source.m_skeleton->GetBones().size(), kMaxSkinBones, PathToUtf8(request.m_writtenPath)));
                source.m_skinWeights.clear();
                source.m_skeleton.reset();
                source.m_morphs.reset();
                source.m_physics.reset();
            }
            // テクスチャのパスは .pmx のフォルダからの相対なので、Assets からの / 区切りにする（.mtl の map_Kd と同じ。外へ出るものと
            // ルートの付いたものは、LoadTexture が Error を出す）
            auto table = std::make_unique<PmxMaterialTable>();
            table->m_folder = request.m_relativePath.parent_path();
            table->m_texturePaths.reserve(data->m_texturePaths.size());
            for (const std::filesystem::path& texturePath : data->m_texturePaths) {
                table->m_texturePaths.push_back(texturePath.empty() ? std::filesystem::path() : ToSlashSeparated((table->m_folder / texturePath).lexically_normal()));
            }
            table->m_materials = std::move(data->m_materials);
            result.m_pmxMaterials = std::move(table);
        }
        else if (extension == std::filesystem::path(L".gltf") || extension == std::filesystem::path(L".glb") || extension == std::filesystem::path(L".vrm")) {
            // .vrm（VRM 0.x）は .glb と同じ形で、拡張は TryParseGltf が読む（9m3）。外の .bin は、.gltf のフォルダからの相対パス。Assets の外へ出るパスは読まない（.mtl と同じ決まり）。読めない理由は、TryParseGltf が
            // どの buffer かと一緒に Error に出す（ここでは重ねて出さない。形の誤りも同じ）
            const std::filesystem::path folder = request.m_relativePath.parent_path();
            std::optional<GltfModelData> data = TryParseGltf(*contents, request.m_writtenPath, MakeGltfExternalFileReader(request));
            if (!data) {
                return result;
            }
            source = std::move(data->m_mesh);
            source.m_fileInfo.m_format = !data->m_vrm0.has_value() ? MeshFileFormat::Gltf : data->m_vrm0->m_isVrm1 ? MeshFileFormat::Vrm1
                                                                                                                   : MeshFileFormat::Vrm0;
            if (data->m_vrm0.has_value()) {
                source.m_fileInfo.m_title = data->m_vrm0->m_meta.m_title;
                source.m_fileInfo.m_author = data->m_vrm0->m_meta.m_author;
                source.m_fileInfo.m_licenseName = data->m_vrm0->m_meta.m_licenseName;
            }
            lodSources = std::move(data->m_lodLevels); // 名前の約束の粗い段（DOD-2a の ⑤）
            // 外の画像のパスは .gltf のフォルダからの相対なので、Assets からの / 区切りにする（PMX と .mtl と同じ。外へ出るものは LoadTexture が Error を
            // 出す。ルートの付いたものは TryParseGltf が Error を出して、その材質のテクスチャだけを諦める（ここには空のパスで来る））
            auto table = std::make_shared<GltfMaterialTable>();
            table->m_materials = std::move(data->m_materials);
            for (GltfMaterialData& material : table->m_materials) {
                // 基本色と、9e1b からの 4 つのテクスチャ（金属と粗さ、法線マップ、遮蔽、発光）
                for (std::filesystem::path* path : { &material.m_baseColorTexturePath, &material.m_metallicRoughnessTexture.m_path, &material.m_normalTexture.m_path,
                         &material.m_occlusionTexture.m_path, &material.m_emissiveTexture.m_path }) {
                    if (!path->empty()) {
                        *path = ToSlashSeparated((folder / *path).lexically_normal());
                    }
                }
                // VRM 0.x の MToon の値のテクスチャ（9m3 の ④。発光、法線マップ、加算のマットキャップ。単位 ② のレビューの C7）
                if (material.m_mtoon.has_value()) {
                    for (std::filesystem::path* path : { &material.m_mtoon->m_emissionTexture.m_path, &material.m_mtoon->m_normalTexture.m_path,
                             &material.m_mtoon->m_sphereAddTexture.m_path, &material.m_mtoon->m_shadeTexture.m_path, &material.m_mtoon->m_outlineWidthTexture.m_path }) {
                        if (!path->empty()) {
                            *path = ToSlashSeparated((folder / *path).lexically_normal());
                        }
                    }
                }
            }
            table->m_images = std::move(data->m_images);
            result.m_gltfMaterials = std::move(table);
        }
        else if (extension == std::filesystem::path(L".fbx")) {
            // 読めない FBX の Error（パス、理由、バイトの位置か物の名前）は TryParseFbxModel が出すので、ここでは重ねて出さない（TryPrepareMeshData も同じ）。
            // 骨が kMaxSkinBones を超える FBX は、TryParseFbxModel が Error を出して、重みと骨を持たない形にする
            std::optional<FbxModelData> data = TryParseFbxModel(std::as_bytes(std::span(*contents)), request.m_writtenPath);
            if (!data) {
                return result;
            }
            source = std::move(data->m_mesh);
            source.m_fileInfo.m_format = MeshFileFormat::Fbx;
            // 材質と埋め込みの画像は、glTF と同じ表に入れる（LoadModel と裏読みは、glTF と同じ道で Material とテクスチャを作る）。外の画像のパスは .fbx の
            // フォルダからの相対なので、Assets からの / 区切りにする（`..` を含むパスは、TryParseFbxModel がファイルの名前だけにしてあるので、外へは出ない）
            const std::filesystem::path folder = request.m_relativePath.parent_path();
            auto table = std::make_shared<GltfMaterialTable>();
            table->m_materials = std::move(data->m_materials);
            for (GltfMaterialData& material : table->m_materials) {
                for (std::filesystem::path* path : { &material.m_baseColorTexturePath, &material.m_normalTexture.m_path }) {
                    if (!path->empty()) {
                        *path = ToSlashSeparated((folder / *path).lexically_normal());
                    }
                }
            }
            table->m_images = std::move(data->m_images);
            result.m_gltfMaterials = std::move(table);
        }
        else {
            // 読めない OBJ の Error（パスと行の番号）は TryParseObj が出すので、ここでは重ねて出さない（TryPrepareMeshData も同じ）
            std::optional<ObjMeshData> data = TryParseObj(*contents, request.m_writtenPath);
            if (!data) {
                return result;
            }
            source.m_vertices = std::move(data->m_vertices);
            source.m_indices = std::move(data->m_indices);
            source.m_subMeshes = std::move(data->m_subMeshes);
            source.m_fileInfo.m_format = MeshFileFormat::Obj;
            result.m_materialLibraries = std::move(data->m_materialLibraries);
        }
        // 体の当たりの表（腕を体から出す押し出し。人型の骨のある、スキンの重みを持つ物だけ。作れなければ nullptr のまま。形式によらず、ここで 1 回作る）
        if (source.m_skeleton != nullptr && !source.m_skinWeights.empty()) {
            source.m_bodyColliders = BuildModelBodyColliders(*source.m_skeleton, source.m_vertices, source.m_skinWeights);
        }
        // 三角形と頂点を GPU に合う順に並べる（スキンとモーフの無い物だけ。絵は変わらない。オフラインのメッシュの最適化。Backlog 19）
        if constexpr (kShouldOptimizeLoadedMeshes) {
            static_cast<void>(OptimizeMeshForGpu(source));
        }
        // 確かめ、輪郭線の平均した法線、メッシュレット、境界の箱（Mesh::Create が主のスレッドで作っていた物）。材料の誤りの Error は TryPrepareMeshData が出す
        result.m_data = TryPrepareMeshData(std::move(source), shouldBuildMeshlets);
        if (!result.m_data) {
            result.m_materialLibraries.clear();
            result.m_pmxMaterials.reset();
            result.m_gltfMaterials.reset();
            return result;
        }
        // 粗い段も同じ形に作る（作れない段があれば、そこから後は持たない。Error は TryPrepareMeshData が出す）
        for (MeshSourceData& lod : lodSources) {
            if constexpr (kShouldOptimizeLoadedMeshes) {
                static_cast<void>(OptimizeMeshForGpu(lod)); // 段も同じく並べる（Backlog 19）
            }
            std::optional<PreparedMeshData> prepared = TryPrepareMeshData(std::move(lod), shouldBuildMeshlets);
            if (!prepared) {
                break;
            }
            result.m_lodLevels.push_back(std::move(*prepared));
        }
        return result;
    }

    namespace {
        /// @brief 輪郭線の太さの絵の m_channel の成分を UV で読む（繰り返しで、線形に補う。有限でない UV は 0 として読む）。
        [[nodiscard]] float SampleOutlineWidth(const OutlineWidthImage& image, const Vector2& texCoord) {
            const auto wrap = [](float value) { return std::isfinite(value) ? value - std::floor(value) : 0.0f; };
            const float x = wrap(texCoord.x) * static_cast<float>(image.m_width) - 0.5f;
            const float y = wrap(texCoord.y) * static_cast<float>(image.m_height) - 0.5f;
            const float floorX = std::floor(x);
            const float floorY = std::floor(y);
            const auto wrapIndex = [](float value, std::uint32_t size) {
                const std::int64_t count = size;
                return static_cast<std::size_t>((static_cast<std::int64_t>(value) % count + count) % count);
            };
            const std::size_t x0 = wrapIndex(floorX, image.m_width);
            const std::size_t x1 = (x0 + 1) % image.m_width;
            const std::size_t y0 = wrapIndex(floorY, image.m_height);
            const std::size_t y1 = (y0 + 1) % image.m_height;
            const std::size_t channel = image.m_channel == OutlineWidthChannel::Green ? 1 : 0;
            const auto value = [&image, channel](std::size_t column, std::size_t row) {
                return static_cast<float>(image.m_pixels[(row * image.m_width + column) * 4 + channel]) / 255.0f;
            };
            const float blendX = x - floorX;
            const float top = value(x0, y0) + (value(x1, y0) - value(x0, y0)) * blendX;
            const float bottom = value(x0, y1) + (value(x1, y1) - value(x0, y1)) * blendX;
            return top + (bottom - top) * (y - floorY);
        }

        /// @brief 輪郭線の太さの絵を解く（埋め込みの画像か、Assets の中の外のファイル。GPU には置かない）。
        /// @return 読めなければ std::nullopt（画像の形の誤りの Error は ImageLoader が出す）
        [[nodiscard]] std::optional<ImageData> TryLoadOutlineWidthImage(const ImageLoader* imageLoader, const AssetFileRequest& request, const GltfMaterialTable& table,
            const GltfTextureRef& texture) {
            if (imageLoader == nullptr) {
                return std::nullopt;
            }
            if (texture.m_image.has_value()) {
                if (*texture.m_image >= table.m_images.size()) {
                    return std::nullopt;
                }
                const GltfImageData& image = table.m_images[*texture.m_image];
                return imageLoader->TryLoadFromMemory(image.m_bytes, ToSlashSeparated(MakeEmbeddedImagePath(request.m_writtenPath, image.m_imageIndex)));
            }
            std::filesystem::path relative;
            std::filesystem::path key;
            if (texture.m_path.empty() || !TryMakeAssetKey(texture.m_path, relative, key)) {
                return std::nullopt;
            }
            const std::filesystem::path fullPath = (request.m_fullPath.parent_path() / relative.lexically_relative(request.m_relativePath.parent_path())).lexically_normal();
            std::error_code existsError;
            if (!std::filesystem::exists(fullPath, existsError)) {
                return std::nullopt;
            }
            return imageLoader->TryLoad(fullPath);
        }
    } // namespace

    std::vector<float> BakeOutlineWidthImages(std::span<const VertexPositionNormalTexture> vertices, std::span<const std::uint32_t> indices, std::span<const SubMesh> subMeshes,
        std::span<const OutlineWidthImage> images) {
        constexpr float untouchedScale = -1.0f; // まだ輪郭線を描くサブメッシュに使われていない頂点の印
        std::vector<float> scales(vertices.size(), untouchedScale);
        for (std::size_t s = 0; s < subMeshes.size(); ++s) {
            const OutlineWidthImage* image = s < images.size() ? &images[s] : nullptr;
            // 輪郭線を描かない材質の頂点は、倍率を決める数に入れない
            if (image != nullptr && !image->m_isOutlined) {
                continue;
            }
            if (image != nullptr && (image->m_width == 0 || image->m_height == 0 || image->m_pixels.size() < static_cast<std::size_t>(image->m_width) * image->m_height * 4)) {
                image = nullptr;
            }
            const std::size_t end = static_cast<std::size_t>(subMeshes[s].m_startIndex) + subMeshes[s].m_indexCount;
            for (std::size_t i = subMeshes[s].m_startIndex; i < end && i < indices.size(); ++i) {
                const std::uint32_t vertex = indices[i];
                if (vertex < vertices.size()) {
                    // 輪郭線を描くサブメッシュで頂点を分け合うなら大きい方（細い方に合わせると、太い材質の輪郭線が途中で切れる）
                    scales[vertex] = std::max(scales[vertex], image != nullptr ? SampleOutlineWidth(*image, vertices[vertex].m_texCoord) : 1.0f);
                }
            }
        }
        std::ranges::replace(scales, untouchedScale, 1.0f);
        return scales;
    }

    bool BakeMToonOutlineWidthTextures(const ImageLoader* imageLoader, const AssetFileRequest& request, DecodedMesh& mesh, const std::atomic<bool>* cancelFlag) {
        if (!mesh.m_data.has_value() || mesh.m_gltfMaterials == nullptr) {
            return true;
        }
        const GltfMaterialTable& table = *mesh.m_gltfMaterials;
        MeshSourceData& source = mesh.m_data->m_source;
        const std::size_t materialCount = std::min(table.m_materials.size(), source.m_subMeshes.size());
        // 同じ絵を使う材質は 1 回だけ解く
        struct LoadedImage final {
            const GltfTextureRef* m_texture = nullptr;
            std::optional<ImageData> m_image;
        };
        std::vector<LoadedImage> loadedImages;
        loadedImages.reserve(materialCount);
        std::vector<OutlineWidthImage> images(source.m_subMeshes.size());
        std::size_t unreadMaterialCount = 0;
        bool hasImage = false;
        for (std::size_t m = 0; m < materialCount; ++m) {
            const std::optional<GltfMToonData>& mtoon = table.m_materials[m].m_mtoon;
            if (!mtoon.has_value() || mtoon->m_outlineWidthMode == GltfMToonOutlineWidthMode::None) {
                images[m].m_isOutlined = false;
                continue;
            }
            if (!mtoon->m_outlineWidthTexture.IsSpecified()) {
                continue;
            }
            const GltfTextureRef& texture = mtoon->m_outlineWidthTexture;
            auto found = std::ranges::find_if(loadedImages, [&texture](const LoadedImage& entry) { return entry.m_texture->m_image == texture.m_image && entry.m_texture->m_path == texture.m_path; });
            if (found == loadedImages.end()) {
                // 絵を解く前ごとに取り消しの印を見る（大きな絵で、Finalize と後ろの仕事を長く待たせない。FW12-THR-001）
                if (cancelFlag != nullptr && cancelFlag->load(std::memory_order_relaxed)) {
                    return false;
                }
                loadedImages.push_back({ &texture, TryLoadOutlineWidthImage(imageLoader, request, table, texture) });
                found = std::prev(loadedImages.end());
            }
            if (!found->m_image.has_value()) {
                ++unreadMaterialCount;
                continue;
            }
            images[m].m_width = found->m_image->m_width;
            images[m].m_height = found->m_image->m_height;
            images[m].m_pixels = found->m_image->m_pixels;
            images[m].m_channel = mtoon->m_isVrm1 ? OutlineWidthChannel::Green : OutlineWidthChannel::Red; // VRM 0.x の MToon は R、1.0 は G を読む（問 12B・9m8c）
            hasImage = true;
        }
        if (unreadMaterialCount > 0) {
            ENGINE_LOG_WARN(std::format("The VRM file {} has {} materials whose outline width texture cannot be read; their outlines keep the uniform width.", PathToUtf8(request.m_writtenPath),
                unreadMaterialCount));
        }
        if (hasImage) {
            source.m_outlineScales = BakeOutlineWidthImages(source.m_vertices, source.m_indices, source.m_subMeshes, images);
        }
        return true;
    }

    MaterialLibraryContents ReadMaterialLibraries(const std::filesystem::path& assetRoot, const std::filesystem::path& objPath, std::span<const std::string> materialLibraries) {
        MaterialLibraryContents contents;
        const std::string objText = PathToUtf8(objPath);
        std::vector<std::filesystem::path> readKeys; // 読んだ .mtl の鍵（同じ .mtl を指す mtllib が 2 行あっても、1 回だけ読む）
        for (const std::string& libraryName : materialLibraries) {
            const std::optional<std::filesystem::path> libraryPath = TryUtf8ToPath(libraryName);
            if (!libraryPath) {
                ENGINE_LOG_ERROR(std::format("failed: material library name is not valid UTF-8 ({}). Save the file as UTF-8.", objText));
                contents.m_hasUnreadLibrary = true;
                continue;
            }
            // ルートの付いたパス（C:/x.mtl、/x.mtl）は、つなぐとルートが残るので、TryMakeAssetKey で断れる
            std::filesystem::path relative;
            std::filesystem::path key;
            if (!TryMakeAssetKey(objPath.parent_path() / *libraryPath, relative, key)) {
                ENGINE_LOG_ERROR(std::format("failed: material library path must be relative and stay inside the asset folder ({}; mtllib in {}). Its materials are drawn white.", libraryName, objText));
                contents.m_hasUnreadLibrary = true;
                continue;
            }
            if (std::ranges::find(readKeys, key) != readKeys.end()) {
                continue;
            }
            readKeys.push_back(key);

            const std::filesystem::path mtlPath = ToSlashSeparated(relative);
            const std::filesystem::path fullPath = assetRoot / relative;
            std::error_code error;
            if (!std::filesystem::exists(fullPath, error)) {
                ENGINE_LOG_ERROR(std::format("failed: material library not found ({}, {}; mtllib in {}). Its materials are drawn white.", PathToUtf8(mtlPath), PathToUtf8(fullPath), objText));
                contents.m_hasUnreadLibrary = true;
                continue;
            }
            const std::optional<std::string> text = TryReadFile(fullPath);
            if (!text) {
                ENGINE_LOG_ERROR(std::format("failed: cannot read the material library ({}). Its materials are drawn white.", PathToUtf8(fullPath)));
                contents.m_hasUnreadLibrary = true;
                continue;
            }
            // 読めない .mtl の Error（パスと行の番号）は TryParseMtl が出す
            std::optional<std::vector<MtlMaterialData>> materials = TryParseMtl(*text, mtlPath);
            if (!materials) {
                contents.m_hasUnreadLibrary = true;
                continue;
            }
            for (MtlMaterialData& material : *materials) {
                // 同じ名前の材質は、先に読んだ .mtl のものを使う
                const std::string_view name = material.m_name;
                if (std::ranges::any_of(contents.m_materials, [name](const MtlMaterialData& found) { return found.m_name == name; })) {
                    continue;
                }
                // map_Kd は .mtl のフォルダからの相対パス。Assets からの相対にする（外へ出るものは、LoadTexture が Error を出す）
                if (!material.m_baseColorTexture.empty()) {
                    material.m_baseColorTexture = ToSlashSeparated((relative.parent_path() / material.m_baseColorTexture).lexically_normal());
                }
                contents.m_materials.push_back(std::move(material));
            }
        }
        return contents;
    }

    std::vector<std::filesystem::path> CollectModelTexturePaths(const std::filesystem::path& assetRoot, std::span<const SubMesh> subMeshes, const PmxMaterialTable* pmxMaterials,
        const MaterialLibraryContents* materialLibraries, const GltfMaterialTable* gltfMaterials) {
        std::vector<std::filesystem::path> paths;
        const auto add = [&paths](const std::filesystem::path& path) {
            if (!path.empty() && std::ranges::find(paths, path) == paths.end()) {
                paths.push_back(path);
            }
        };
        if (pmxMaterials != nullptr) {
            // AssetManager::CreatePmxMaterials と同じ決まり（番号は TryParsePmx が確かめてある。範囲の外は -1。空のパスは無し）
            const auto pathAt = [pmxMaterials](std::int32_t index) {
                return index >= 0 && static_cast<std::size_t>(index) < pmxMaterials->m_texturePaths.size() ? pmxMaterials->m_texturePaths[static_cast<std::size_t>(index)] : std::filesystem::path();
            };
            for (const PmxMaterialData& material : pmxMaterials->m_materials) {
                add(pathAt(material.m_baseColorTextureIndex));
                add(pathAt(material.m_sphereTextureIndex));
                if (material.m_toonTextureIndex >= 0) {
                    add(pathAt(material.m_toonTextureIndex));
                }
                else if (material.m_sharedToonIndex >= 0) {
                    // 共有トゥーン（toon01〜10）は .pmx の隣にあるときだけ使う（無ければ LoadModel が Warn を出す。ここでは集めない）
                    const std::filesystem::path toonPath = pmxMaterials->m_folder / std::format(L"toon{:02}.bmp", material.m_sharedToonIndex + 1);
                    std::error_code error;
                    if (std::filesystem::exists(assetRoot / toonPath, error)) {
                        add(ToSlashSeparated(toonPath));
                    }
                }
            }
        }
        else if (gltfMaterials != nullptr) {
            // AssetManager::CreateGltfMaterials と同じ決まり（材質はサブメッシュと同じ順。埋め込みの画像は、働き手が形と一緒に解くので集めない）。
            // 色の絵（基本色と発光）だけ。データの絵は CollectGltfDataTexturePaths（9e1b）
            for (const GltfMaterialData& material : gltfMaterials->m_materials) {
                if (!material.m_baseColorImage.has_value()) {
                    add(material.m_baseColorTexturePath);
                }
                if (!material.m_emissiveTexture.m_image.has_value()) {
                    add(material.m_emissiveTexture.m_path);
                }
                // VRM の MToon の色の絵（9m4）
                if (material.m_mtoon.has_value()) {
                    for (const GltfTextureRef* texture : { &material.m_mtoon->m_shadeTexture, &material.m_mtoon->m_sphereAddTexture, &material.m_mtoon->m_emissionTexture }) {
                        if (!texture->m_image.has_value()) {
                            add(texture->m_path);
                        }
                    }
                }
            }
        }
        else if (materialLibraries != nullptr) {
            // LoadModel と同じく、サブメッシュの名前で材質を引く（名前の無い組と、見つからない名前は白で描くので、テクスチャは無い）
            for (const SubMesh& subMesh : subMeshes) {
                if (subMesh.m_name.empty()) {
                    continue;
                }
                const auto found = std::ranges::find_if(materialLibraries->m_materials, [&subMesh](const MtlMaterialData& material) { return material.m_name == subMesh.m_name; });
                if (found != materialLibraries->m_materials.end()) {
                    add(found->m_baseColorTexture);
                }
            }
        }
        return paths;
    }

    std::vector<GltfImageUse> CollectGltfImageUses(const GltfMaterialTable& table) {
        std::vector<GltfImageUse> uses;
        const auto add = [&uses, &table](const std::optional<std::uint32_t>& image, TextureColorSpace colorSpace) {
            if (image.has_value() && *image < table.m_images.size()) {
                const GltfImageUse use{ *image, colorSpace };
                if (std::ranges::find(uses, use) == uses.end()) {
                    uses.push_back(use);
                }
            }
        };
        // AssetManager::CreateGltfMaterials と同じ決まり（基本色と発光は色の絵、ほかはデータの絵）
        for (const GltfMaterialData& material : table.m_materials) {
            add(material.m_baseColorImage, TextureColorSpace::Color);
            add(material.m_metallicRoughnessTexture.m_image, TextureColorSpace::Data);
            add(material.m_normalTexture.m_image, TextureColorSpace::Data);
            add(material.m_occlusionTexture.m_image, TextureColorSpace::Data);
            add(material.m_emissiveTexture.m_image, TextureColorSpace::Color);
            // VRM の MToon の絵（陰の色、マットキャップ、発光は色の絵、法線マップはデータの絵。9m4）
            if (material.m_mtoon.has_value()) {
                add(material.m_mtoon->m_shadeTexture.m_image, TextureColorSpace::Color);
                add(material.m_mtoon->m_sphereAddTexture.m_image, TextureColorSpace::Color);
                add(material.m_mtoon->m_emissionTexture.m_image, TextureColorSpace::Color);
                add(material.m_mtoon->m_normalTexture.m_image, TextureColorSpace::Data);
            }
        }
        return uses;
    }

    std::vector<std::filesystem::path> CollectGltfDataTexturePaths(const GltfMaterialTable& table) {
        std::vector<std::filesystem::path> paths;
        for (const GltfMaterialData& material : table.m_materials) {
            for (const GltfTextureRef* texture : { &material.m_metallicRoughnessTexture, &material.m_normalTexture, &material.m_occlusionTexture }) {
                if (!texture->m_image.has_value() && !texture->m_path.empty() && std::ranges::find(paths, texture->m_path) == paths.end()) {
                    paths.push_back(texture->m_path);
                }
            }
            // VRM の MToon の法線マップ（9m4）
            if (material.m_mtoon.has_value()) {
                const GltfTextureRef& normal = material.m_mtoon->m_normalTexture;
                if (!normal.m_image.has_value() && !normal.m_path.empty() && std::ranges::find(paths, normal.m_path) == paths.end()) {
                    paths.push_back(normal.m_path);
                }
            }
        }
        return paths;
    }

    DecodedMotion DecodeMotionFile(const AssetFileRequest& request) {
        DecodedMotion result;
        // 読む前に、ファイルが無いことを Game が書いたパスとフルパスで知らせる
        std::error_code error;
        if (!std::filesystem::exists(request.m_fullPath, error)) {
            result.m_error = FormatAssetFileNotFound("motion", request.m_writtenPath, request.m_key, request.m_fullPath);
            return result;
        }
        const std::optional<std::string> contents = TryReadFile(request.m_fullPath);
        if (!contents) {
            result.m_error = std::format("failed: cannot read the motion file ({}).", PathToUtf8(request.m_fullPath));
            return result;
        }
        // 読めない VMD・FBX・glTF の Error（パス、理由、バイトの位置か物の名前）は、それぞれの読み手が出すので、ここでは重ねて出さない
        const std::filesystem::path extension = request.m_key.extension();
        if (extension == std::filesystem::path(L".fbx")) {
            result.m_clip = TryParseFbxMotion(std::as_bytes(std::span(*contents)), request.m_writtenPath);
        }
        else if (extension == std::filesystem::path(L".gltf") || extension == std::filesystem::path(L".glb") || extension == std::filesystem::path(L".vrma")) {
            // glTF の最初のアニメ（9m2。VRMA は .glb の形。9m8d）。外の .bin は、形と同じ口で読む
            result.m_clip = TryParseGltfMotion(*contents, request.m_writtenPath, MakeGltfExternalFileReader(request));
        }
        else {
            result.m_clip = TryParseVmd(std::as_bytes(std::span(*contents)), request.m_writtenPath);
        }
        return result;
    }

    DecodedSound DecodeSoundFile(const AssetFileRequest& request, const MediaFoundationDecoder* decoder, const std::atomic<bool>* cancelFlag) {
        DecodedSound result;
        // 読む前に、ファイルが無いことを Game が書いたパスとフルパスで知らせる
        std::error_code error;
        if (!std::filesystem::exists(request.m_fullPath, error)) {
            result.m_error = FormatAssetFileNotFound("sound", request.m_writtenPath, request.m_key, request.m_fullPath);
            return result;
        }
        const std::optional<std::string> contents = TryReadFile(request.m_fullPath);
        if (!contents) {
            result.m_error = std::format("failed: cannot read the sound file ({}).", PathToUtf8(request.m_fullPath));
            return result;
        }
        // 読めない音の Error（パス、理由）は、解く関数（TryParseWav と MediaFoundationDecoder::TryDecode）が出すので、ここでは重ねて出さない
        const std::span<const std::byte> bytes = std::as_bytes(std::span(*contents));
        if (request.m_key.extension() == std::filesystem::path(L".wav")) {
            result.m_clip = TryParseWav(bytes, request.m_writtenPath);
        }
        else if (!IsMediaFoundationSoundExtension(request.m_key)) {
            // 呼ぶ側が拡張子を確かめてあるので、ここには来ない（来たら、同じ断りの文を返す）
            result.m_error = FormatUnsupportedSoundFileType(request.m_writtenPath);
        }
        else if (decoder == nullptr) {
            result.m_error = std::format("failed: cannot decode the sound ({}) because no Media Foundation decoder was given.", PathToUtf8(request.m_writtenPath));
        }
        else {
            // 取り消された解きは、音も Error も無い（呼ぶ側が印を見る）
            result.m_clip = decoder->TryDecode(bytes, request.m_writtenPath, cancelFlag);
        }
        return result;
    }
} // namespace Engine
