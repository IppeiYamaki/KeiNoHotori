#include "Engine/Graphics/Resources/MeshLodBuilder.h"

#include <bit>
#include <cmath>
#include <cstring>
#include <format>
#include <limits>
#include <system_error>
#include <type_traits>
#include <utility>

#include "Engine/Graphics/MeshOptimizer.h"
#include "Engine/Graphics/MeshSimplifier.h"
#include "Engine/Utility/FileRead.h"
#include "Engine/Utility/FileWrite.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        constexpr std::string_view kCacheMagic = "FW12MLOD";
        constexpr std::uint64_t kFnvPrime = 0x100000001b3ull;

        static_assert(std::is_trivially_copyable_v<VertexPositionNormalTexture>, "The cache file writes vertices as bytes.");

        [[nodiscard]] bool IsCancelled(const std::atomic<bool>* flag) { return flag != nullptr && flag->load(std::memory_order_relaxed); }

        /// @brief 頼まれていれば、段の材料を Mesh の材料まで作る（作れない段から後は持たない。Error は TryPrepareMeshData が出す）。
        void PrepareLevelsIfRequested(const MeshLodBuildJob& job, MeshLodBuildResult& result) {
            if (!job.m_shouldPrepare) {
                return;
            }
            result.m_preparedLevels.reserve(result.m_levels.size());
            for (MeshSourceData& level : result.m_levels) {
                if constexpr (kShouldOptimizeLoadedMeshes) { static_cast<void>(OptimizeMeshForGpu(level)); } // 三角形と頂点を GPU に合う順に並べる（Backlog 19）
                std::optional<PreparedMeshData> prepared = TryPrepareMeshData(std::move(level), job.m_shouldBuildMeshlets);
                if (!prepared) {
                    break;
                }
                result.m_preparedLevels.push_back(std::move(*prepared));
            }
            result.m_levels.clear();
        }

        /// @brief 値をバイトのまま終わりに足す。
        template <typename T>
        void AppendValue(std::string& out, const T& value) {
            out.append(reinterpret_cast<const char*>(&value), sizeof(T));
        }

        /// @brief 配列をバイトのまま終わりに足す（数は別に書く）。
        template <typename T>
        void AppendArray(std::string& out, const std::vector<T>& values) {
            if (!values.empty()) {
                out.append(reinterpret_cast<const char*>(values.data()), values.size() * sizeof(T));
            }
        }

        /// @brief バイト列を頭から読む（長さの外は読まない）。
        class CacheReader final {
        public:
            explicit CacheReader(std::string_view bytes) : m_bytes(bytes) {}

            template <typename T>
            [[nodiscard]] bool TryRead(T& out) {
                if (m_bytes.size() - m_position < sizeof(T)) {
                    return false;
                }
                std::memcpy(&out, m_bytes.data() + m_position, sizeof(T));
                m_position += sizeof(T);
                return true;
            }

            template <typename T>
            [[nodiscard]] bool TryReadArray(std::vector<T>& out, std::uint32_t count) {
                if (static_cast<std::size_t>(count) > (m_bytes.size() - m_position) / sizeof(T)) {
                    return false; // 長さを確かめてから確保する（壊れた数で大きく確保しない）
                }
                out.resize(count);
                if (count > 0) {
                    std::memcpy(out.data(), m_bytes.data() + m_position, count * sizeof(T));
                    m_position += count * sizeof(T);
                }
                return true;
            }

            [[nodiscard]] bool TryReadString(std::string& out, std::uint32_t length) {
                if (length > m_bytes.size() - m_position) {
                    return false;
                }
                out.assign(m_bytes.substr(m_position, length));
                m_position += length;
                return true;
            }

            [[nodiscard]] bool IsAtEnd() const { return m_position == m_bytes.size(); }

        private:
            std::string_view m_bytes;
            std::size_t m_position = 0;
        };
    } // namespace

    bool IsValidMeshLodBuildSettings(const MeshLodBuildSettings& settings) {
        if (settings.m_ratios.empty() || settings.m_ratios.size() > kMaxMeshLodBuildLevels) {
            return false;
        }
        float previous = 1.0f;
        for (const float ratio : settings.m_ratios) {
            // NaN もここで断る（比べが偽になる）
            if (!(ratio > 0.0f && ratio < previous)) {
                return false;
            }
            previous = ratio;
        }
        return true;
    }

    std::uint64_t HashMeshLodBytes(std::string_view bytes, std::uint64_t hash) {
        for (const char byte : bytes) {
            hash ^= static_cast<unsigned char>(byte);
            hash *= kFnvPrime;
        }
        return hash;
    }

    std::string MakeMeshLodCacheFileName(std::uint64_t contentHash, const MeshLodBuildSettings& settings) {
        std::string key;
        AppendValue(key, kMeshLodCacheVersion);
        for (const float ratio : settings.m_ratios) {
            AppendValue(key, std::bit_cast<std::uint32_t>(ratio));
        }
        return std::format("{:016x}_{:016x}.meshlod", contentHash, HashMeshLodBytes(key));
    }

    std::optional<std::vector<MeshSourceData>> TryBuildMeshLods(const MeshSourceData& source, const MeshLodBuildSettings& settings, const std::atomic<bool>* cancelFlag) {
        if (!IsValidMeshLodBuildSettings(settings)) {
            ENGINE_LOG_ERROR("failed: the LOD ratios must be 1 to 7 values in (0, 1) and strictly decreasing.");
            return std::nullopt;
        }
        if (!source.m_skinWeights.empty() || source.m_skeleton != nullptr || source.m_morphs != nullptr || source.m_physics != nullptr) {
            ENGINE_LOG_ERROR("failed: LOD levels cannot be built for a skinned mesh or a mesh with morphs or physics.");
            return std::nullopt;
        }
        std::vector<MeshSourceData> levels;
        levels.reserve(settings.m_ratios.size());
        std::size_t previousIndexCount = source.m_indices.size();
        for (const float ratio : settings.m_ratios) {
            if (IsCancelled(cancelFlag)) {
                return std::nullopt;
            }
            MeshSimplifyOptions options;
            options.m_targetRatio = ratio;
            std::optional<MeshSourceData> level = TrySimplifyMesh(source, options);
            if (!level) {
                ENGINE_LOG_ERROR(std::format("failed: the mesh could not be simplified to the ratio {}.", ratio));
                return std::nullopt;
            }
            if (level->m_indices.empty() || level->m_indices.size() >= previousIndexCount) {
                break; // これ以上は減らないか、三角形が残らない（同じ形や空の段を増やさない）
            }
            previousIndexCount = level->m_indices.size();
            levels.push_back(std::move(*level));
        }
        return levels;
    }

    std::string SerializeMeshLods(std::span<const MeshSourceData> levels) {
        std::string out(kCacheMagic);
        AppendValue(out, kMeshLodCacheVersion);
        AppendValue(out, static_cast<std::uint32_t>(levels.size()));
        for (const MeshSourceData& level : levels) {
            AppendValue(out, static_cast<std::uint32_t>(level.m_vertices.size()));
            AppendValue(out, static_cast<std::uint32_t>(level.m_indices.size()));
            AppendValue(out, static_cast<std::uint32_t>(level.m_subMeshes.size()));
            AppendValue(out, static_cast<std::uint32_t>(level.m_outlineScales.size()));
            AppendArray(out, level.m_vertices);
            AppendArray(out, level.m_indices);
            AppendArray(out, level.m_outlineScales);
            for (const SubMesh& subMesh : level.m_subMeshes) {
                AppendValue(out, subMesh.m_startIndex);
                AppendValue(out, subMesh.m_indexCount);
                AppendValue(out, static_cast<std::uint32_t>(subMesh.m_name.size()));
                out.append(subMesh.m_name);
            }
        }
        const std::uint64_t hash = HashMeshLodBytes(out);
        AppendValue(out, hash);
        return out;
    }

    std::optional<std::vector<MeshSourceData>> TryParseMeshLods(std::string_view bytes) {
        if (bytes.size() < kCacheMagic.size() + sizeof(std::uint32_t) * 2 + sizeof(std::uint64_t) || !bytes.starts_with(kCacheMagic)) {
            return std::nullopt;
        }
        const std::string_view body = bytes.substr(0, bytes.size() - sizeof(std::uint64_t));
        std::uint64_t storedHash = 0;
        std::memcpy(&storedHash, bytes.data() + body.size(), sizeof(storedHash));
        if (HashMeshLodBytes(body) != storedHash) {
            return std::nullopt;
        }
        CacheReader reader(body.substr(kCacheMagic.size()));
        std::uint32_t version = 0;
        std::uint32_t levelCount = 0;
        if (!reader.TryRead(version) || version != kMeshLodCacheVersion || !reader.TryRead(levelCount) || levelCount > kMaxMeshLodBuildLevels) {
            return std::nullopt;
        }
        std::vector<MeshSourceData> levels(levelCount);
        for (MeshSourceData& level : levels) {
            std::uint32_t vertexCount = 0;
            std::uint32_t indexCount = 0;
            std::uint32_t subMeshCount = 0;
            std::uint32_t outlineCount = 0;
            if (!reader.TryRead(vertexCount) || !reader.TryRead(indexCount) || !reader.TryRead(subMeshCount) || !reader.TryRead(outlineCount) ||
                !reader.TryReadArray(level.m_vertices, vertexCount) || !reader.TryReadArray(level.m_indices, indexCount) || !reader.TryReadArray(level.m_outlineScales, outlineCount)) {
                return std::nullopt;
            }
            // サブメッシュは 1 つに 12 バイト以上あるので、数を読みながら足す（壊れた数で先に大きく確保しない）
            for (std::uint32_t i = 0; i < subMeshCount; ++i) {
                SubMesh subMesh;
                std::uint32_t nameLength = 0;
                if (!reader.TryRead(subMesh.m_startIndex) || !reader.TryRead(subMesh.m_indexCount) || !reader.TryRead(nameLength) || !reader.TryReadString(subMesh.m_name, nameLength)) {
                    return std::nullopt;
                }
                level.m_subMeshes.push_back(std::move(subMesh));
            }
            // ValidateMeshSource は番号が頂点の数より小さいかを見ないので、ここで見る（範囲の外の番号を GPU に渡さない）
            for (const std::uint32_t index : level.m_indices) {
                if (index >= vertexCount) {
                    return std::nullopt;
                }
            }
            if (level.m_indices.empty() || !ValidateMeshSource(level.m_vertices, level.m_indices, level.m_subMeshes, level.m_outlineScales, {}, nullptr, nullptr, nullptr)) {
                return std::nullopt;
            }
        }
        if (!reader.IsAtEnd()) {
            return std::nullopt;
        }
        return levels;
    }

    MeshLodBuildWorker::~MeshLodBuildWorker() { Finalize(); }

    bool MeshLodBuildWorker::Initialize() {
        if (IsInitialized()) {
            return true;
        }
        return m_threads.Initialize(1, L"FW12 MeshLod");
    }

    void MeshLodBuildWorker::Finalize() {
        m_threads.Finalize();
        const std::lock_guard<std::mutex> lock(m_resultMutex);
        m_results.clear();
    }

    void MeshLodBuildWorker::Submit(MeshLodBuildJob job) {
        if (!IsInitialized()) {
            Execute(job);
            return;
        }
        m_threads.Run([this, job = std::move(job)] { Execute(job); });
    }

    std::vector<MeshLodBuildResult> MeshLodBuildWorker::TakeResults() {
        const std::lock_guard<std::mutex> lock(m_resultMutex);
        return std::exchange(m_results, {});
    }

    void MeshLodBuildWorker::Execute(const MeshLodBuildJob& job) {
        MeshLodBuildResult result;
        result.m_id = job.m_id;
        const std::atomic<bool>* const cancelFlag = job.m_cancelFlag.get();
        const auto finish = [this, &result] {
            const std::lock_guard<std::mutex> lock(m_resultMutex);
            m_results.push_back(std::move(result));
        };
        const auto fail = [&result, &finish](std::string message) {
            ENGINE_LOG_ERROR(message);
            result.m_error = std::move(message);
            finish();
        };
        if (IsCancelled(cancelFlag)) {
            result.m_isCancelled = true;
            finish();
            return;
        }
        if (!IsValidMeshLodBuildSettings(job.m_settings)) {
            fail("failed: the LOD ratios must be 1 to 7 values in (0, 1) and strictly decreasing.");
            return;
        }
        if (job.m_sourceFiles.empty()) {
            fail("failed: the LOD build job has no source file.");
            return;
        }
        // 中身の要約（ファイルごとに長さも入れて、ファイルの境がずれた同じバイト列を別の物にする）
        std::uint64_t contentHash = HashMeshLodBytes({});
        std::vector<std::filesystem::path> sourceFiles = job.m_sourceFiles;
        for (std::size_t fileIndex = 0; fileIndex < sourceFiles.size(); ++fileIndex) {
            const std::optional<std::string> content = TryReadFile(sourceFiles[fileIndex]);
            if (!content) {
                fail(std::format("failed: the source file of the LOD build could not be read ({}).", PathToUtf8(sourceFiles[fileIndex])));
                return;
            }
            if (fileIndex == 0 && job.m_listExtraFiles) {
                const std::vector<std::filesystem::path> extraFiles = job.m_listExtraFiles(*content);
                sourceFiles.insert(sourceFiles.end(), extraFiles.begin(), extraFiles.end());
            }
            const std::uint64_t length = content->size();
            contentHash = HashMeshLodBytes(std::string_view(reinterpret_cast<const char*>(&length), sizeof(length)), contentHash);
            contentHash = HashMeshLodBytes(*content, contentHash);
        }
        const std::filesystem::path cachePath = job.m_cacheFolder / MakeMeshLodCacheFileName(contentHash, job.m_settings);
        std::error_code existsError;
        if (std::filesystem::exists(cachePath, existsError)) {
            const std::optional<std::string> cached = TryReadFile(cachePath);
            std::optional<std::vector<MeshSourceData>> levels = cached ? TryParseMeshLods(*cached) : std::nullopt;
            if (levels) {
                result.m_levels = std::move(*levels);
                result.m_isFromCache = true;
                PrepareLevelsIfRequested(job, result);
                finish();
                return;
            }
            ENGINE_LOG_WARN(std::format("The LOD cache file is broken and will be rebuilt ({}).", PathToUtf8(cachePath)));
        }
        if (!job.m_loadSource) {
            fail("failed: the LOD build job cannot load the source mesh.");
            return;
        }
        const std::optional<MeshSourceData> source = job.m_loadSource();
        if (IsCancelled(cancelFlag)) {
            result.m_isCancelled = true;
            finish();
            return;
        }
        if (!source) {
            fail(std::format("failed: the source mesh of the LOD build could not be loaded ({}).", PathToUtf8(job.m_sourceFiles.front())));
            return;
        }
        std::optional<std::vector<MeshSourceData>> levels = TryBuildMeshLods(*source, job.m_settings, cancelFlag);
        if (IsCancelled(cancelFlag)) {
            result.m_isCancelled = true;
            finish();
            return;
        }
        if (!levels) {
            fail(std::format("failed: the LOD levels could not be built ({}).", PathToUtf8(job.m_sourceFiles.front())));
            return;
        }
        FileWriteError writeError;
        if (!TryWriteFileAtomically(cachePath, std::string_view(SerializeMeshLods(*levels)), {}, &writeError)) {
            ENGINE_LOG_WARN(std::format("The LOD cache file could not be written: {} ({}).", DescribeFileWriteError(writeError), PathToUtf8(cachePath)));
        }
        result.m_levels = std::move(*levels);
        PrepareLevelsIfRequested(job, result);
        finish();
    }
} // namespace Engine
