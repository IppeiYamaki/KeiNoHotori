#include "Engine/DebugTools/AssetDebugText.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <format>

#include "Engine/Graphics/Animation/ModelMorphs.h"
#include "Engine/Graphics/Animation/ModelSkeleton.h"
#include "Engine/Graphics/Animation/ModelSpringBones.h"
#include "Engine/Graphics/Animation/MotionClip.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/Shader.h"
#include "Engine/Graphics/Texture.h"
#include "Engine/Platform/Audio/SoundClip.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        constexpr std::uint64_t kBytesPerPixel = 4;  ///< テクスチャの 1 画素のバイト数（R8G8B8A8_UNORM）
        constexpr std::uint32_t kMipNumerator = 4;   ///< ミップの段を全部足すと、1 段目のおよそ 4/3（分子）
        constexpr std::uint32_t kMipDenominator = 3; ///< 同じ（分母）

        /// @brief 形のファイルの形式の表示名（ファイルから読んでいない Mesh は空）。
        [[nodiscard]] std::string_view GetMeshFileFormatName(MeshFileFormat format) {
            switch (format) {
            case MeshFileFormat::Obj:
                return "OBJ";
            case MeshFileFormat::Pmx:
                return "PMX";
            case MeshFileFormat::Gltf:
                return "glTF";
            case MeshFileFormat::Fbx:
                return "FBX";
            case MeshFileFormat::Vrm0:
                return "VRM 0.x";
            case MeshFileFormat::Vrm1:
                return "VRM 1.0";
            case MeshFileFormat::Unknown:
            default:
                return {};
            }
        }
    } // namespace

    std::string ToDisplayPath(const std::filesystem::path& path) { return PathToUtf8(std::filesystem::path(path.generic_wstring())); }

    bool HasTextIgnoringCase(std::string_view text, std::string_view filter) {
        if (filter.empty()) {
            return true;
        }
        const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
        const auto found = std::search(text.begin(), text.end(), filter.begin(), filter.end(), [&](char a, char b) { return lower(a) == lower(b); });
        return found != text.end();
    }

    std::uint64_t EstimateTextureBytes(const Texture& texture) {
        const std::uint64_t base = static_cast<std::uint64_t>(texture.GetWidth()) * texture.GetHeight() * kBytesPerPixel;
        return texture.GetMipLevels() > 1 ? base * kMipNumerator / kMipDenominator : base;
    }

    std::string FormatBytes(std::uint64_t bytes) {
        constexpr double kKilo = 1024.0;
        const double value = static_cast<double>(bytes);
        if (value >= kKilo * kKilo) {
            return std::format("{:.1f} MB", value / (kKilo * kKilo));
        }
        return std::format("{:.1f} KB", value / kKilo);
    }

    Vector2 FitTextureSize(const Texture& texture, float longSide) {
        const float width = static_cast<float>(texture.GetWidth());
        const float height = static_cast<float>(texture.GetHeight());
        const float scale = longSide / std::max({ width, height, 1.0f });
        return Vector2(width * scale, height * scale);
    }

    const char* GetDebugListSeparator(DebugLanguage language) { return SelectDebugText(language, "、", ", "); }

    std::string DescribeMesh(const Mesh& mesh, DebugLanguage language) {
        const char* separator = GetDebugListSeparator(language);
        const MeshFileInfo& fileInfo = mesh.GetFileInfo();
        std::string text;
        if (const std::string_view formatName = GetMeshFileFormatName(fileInfo.m_format); !formatName.empty()) {
            text = std::format("{} {}{}", SelectDebugText(language, "形式", "format"), formatName, separator);
        }
        text += std::format("{} {}{}{} {}{}{} {}", SelectDebugText(language, "頂点", "vertices"), mesh.GetVertexCount(), separator,
            SelectDebugText(language, "三角形", "triangles"), mesh.GetIndexCount() / 3, separator, SelectDebugText(language, "サブメッシュ", "submeshes"), mesh.GetSubMeshes().size());
        if (const std::shared_ptr<const ModelSkeleton> skeleton = mesh.FindSkeleton(); skeleton != nullptr) {
            text += std::format("{} {}", SelectDebugText(language, "、骨", ", bones"), skeleton->GetBones().size());
            // 人型の骨の印のある骨の表は、当たった人型の骨の数を出す（9m7）
            if (const std::size_t humanoidCount = skeleton->GetHumanoidBoneCount(); humanoidCount > 0) {
                text += std::format("{}{} / {}{}", SelectDebugText(language, "（人型 ", " (humanoid "), humanoidCount, kHumanoidBoneCount, SelectDebugText(language, "）", ")"));
            }
        }
        if (const std::shared_ptr<const ModelMorphs> morphs = mesh.FindMorphs(); morphs != nullptr) {
            text += std::format("{} {}", SelectDebugText(language, "、モーフ", ", morphs"), morphs->GetMorphs().size());
            // VRM の表情の数（インスペクターの表情の欄に出る物。9m7）
            if (fileInfo.m_format == MeshFileFormat::Vrm0 || fileInfo.m_format == MeshFileFormat::Vrm1) {
                text += std::format("{} {}", SelectDebugText(language, "、表情", ", expressions"), morphs->GetExpressionOrder().size());
            }
        }
        if (mesh.FindPhysics() != nullptr) {
            text += SelectDebugText(language, "、物理", ", physics");
        }
        // 揺れもの（VRM の SpringBone。鎖・関節・当たりの数。9m7）
        if (const std::shared_ptr<const ModelSpringBones> springs = mesh.FindSpringBones(); springs != nullptr) {
            text += std::format("{} {}{}{} {}{}{} {}", SelectDebugText(language, "、揺れもの 鎖", ", spring chains"), springs->GetChains().size(), separator,
                SelectDebugText(language, "関節", "joints"), springs->GetJoints().size(), separator, SelectDebugText(language, "当たり", "colliders"), springs->GetColliders().size());
        }
        // VRM の meta（題名・作者・ライセンスの欄。値はデータなので訳さない。9m7。1.0 のライセンスは licenseUrl。9m8a）
        if (fileInfo.m_format == MeshFileFormat::Vrm0 || fileInfo.m_format == MeshFileFormat::Vrm1) {
            const auto shownValue = [language](const std::string& value) { return !value.empty() ? value : std::string(SelectDebugText(language, "（なし）", "(none)")); };
            text += std::format("{}{} {}{}{} {}{}{} {}", separator, SelectDebugText(language, "題名", "title"), shownValue(fileInfo.m_title), separator,
                SelectDebugText(language, "作者", "author"), shownValue(fileInfo.m_author), separator, SelectDebugText(language, "ライセンス", "license"),
                shownValue(fileInfo.m_licenseName));
        }
        return text;
    }

    std::string DescribeMotion(const MotionClip& motion, DebugLanguage language) {
        const char* separator = GetDebugListSeparator(language);
        // ファイルの形式と、長さ（秒とフレーム。9m7）
        std::string text;
        if (const std::string_view formatName = motion.GetFileFormatName(); !formatName.empty()) {
            text = std::format("{} {}{}", SelectDebugText(language, "形式", "format"), formatName, separator);
        }
        const float durationFrames = motion.GetDurationFrames();
        text += std::format("{} {:.2f} {}{}{:.1f} {}{}{}", SelectDebugText(language, "長さ", "length"), durationFrames / kMotionFramesPerSecond, SelectDebugText(language, "秒", "s"),
            SelectDebugText(language, "（", " ("), durationFrames, SelectDebugText(language, "フレーム", "frames"), SelectDebugText(language, "）", ")"), separator);
        // 骨とモーフのトラックの数は、クリップの形（VMD か、小数のフレームのキー）によらない口で読む（9m1）
        text += std::format("{} {}{}{} {}{}{} {}",
            SelectDebugText(language, "キー", "keys"), motion.GetKeyCount(), separator, SelectDebugText(language, "骨", "bones"), motion.GetBoneTrackCount(), separator,
            SelectDebugText(language, "モーフ", "morphs"), motion.GetMorphTrackCount());
        // 人型の骨の印のあるトラックの数（別のモデルへ人型の骨で移せる。9m7）
        std::size_t humanoidTrackCount = 0;
        for (std::size_t i = 0; i < motion.GetBoneTrackCount(); ++i) {
            humanoidTrackCount += motion.GetBoneTrackHumanoidBone(i) != HumanoidBone::None ? 1 : 0;
        }
        if (humanoidTrackCount > 0) {
            text += std::format("{}{} {}", separator, SelectDebugText(language, "人型のトラック", "humanoid tracks"), humanoidTrackCount);
        }
        // 元のキーの刻み（VMD は 30。ほかは、キーの最も多いトラックの平均。9m7）
        if (const float keyRate = motion.ComputeSourceKeyRate(); keyRate > 0.0f) {
            text += std::format("{}{} {:.1f} fps", separator, SelectDebugText(language, "元の刻み 約", "source keys about"), keyRate);
        }
        return text;
    }

    std::string DescribeSound(const SoundClip& sound, DebugLanguage language) {
        const char* separator = GetDebugListSeparator(language);
        const SoundFormat& format = sound.GetFormat();
        return std::format("{:.2f} {}{}{} ch{}{} Hz{}{}", sound.GetDuration(), SelectDebugText(language, "秒", "s"), separator, format.m_channelCount, separator,
            format.m_sampleRate, separator, FormatBytes(sound.GetSamples().size()));
    }

    std::string DescribeShader(const Shader& shader, DebugLanguage language) {
        const char* separator = GetDebugListSeparator(language);
        std::string text = std::format("{} {}", SelectDebugText(language, "版", "version"), shader.GetVersion());
        if (shader.HasSkinnedVariant()) {
            text += separator;
            text += SelectDebugText(language, "スキンの版", "skinned");
        }
        if (shader.HasRayTracedShadowVariant()) {
            text += separator;
            text += SelectDebugText(language, "レイの影の版", "ray-traced shadow");
        }
        return text;
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
