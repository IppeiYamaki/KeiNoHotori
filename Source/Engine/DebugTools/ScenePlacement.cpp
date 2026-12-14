#include "Engine/DebugTools/ScenePlacement.h"

#if ENGINE_DEBUG_TOOLS

#include <algorithm>
#include <format>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "Engine/Graphics/Animation/ModelBodyColliders.h"
#include "Engine/Graphics/Animation/ModelMorphs.h"
#include "Engine/Graphics/Animation/ModelPhysics.h"
#include "Engine/Graphics/Animation/ModelSkeleton.h"
#include "Engine/Graphics/Animation/ModelSpringBones.h"
#include "Engine/Graphics/Animation/MotionClip.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/Model.h"
#include "Engine/Graphics/Resources/AssetManager.h"
#include "Engine/Render/RenderSystem.h"
#include "Engine/Scene/Components/Animator.h"
#include "Engine/Scene/Components/MeshRenderer.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Utility/Logger.h"
#include "Engine/Utility/StringConvert.h"

namespace Engine {
    namespace {
        /// @brief パスの拡張子が、extension（英字は小文字。"." 付き）と同じか（英字の大文字と小文字は区別しない）。
        [[nodiscard]] bool HasExtension(const std::filesystem::path& path, std::wstring_view extension) {
            std::wstring actual = path.extension().native();
            std::transform(actual.begin(), actual.end(), actual.begin(), [](wchar_t c) { return c >= L'A' && c <= L'Z' ? static_cast<wchar_t>(c - L'A' + L'a') : c; });
            return actual == extension;
        }

        /// @brief 置いたときのログに書くシェーダーの名前。
        [[nodiscard]] const char* GetPlacedShaderName(StandardShader shader) {
            switch (shader) {
            case StandardShader::Toon:
                return "Toon";
            case StandardShader::MToon:
                return "MToon";
            case StandardShader::Lit:
                return "Lit";
            default:
                return "PBR";
            }
        }
    } // namespace

    bool IsVrmModelPath(const std::filesystem::path& path) { return HasExtension(path, L".vrm"); }

    GameObject* PlaceModelInScene(Scene& scene, AssetManager& assetManager, const RenderSystem& renderSystem, const std::filesystem::path& assetPath, PlacementShader shader) {
        // 自動: PMX の材質（トゥーン、スフィア、輪郭線）は Toon、VRM は MToon（9m4）、ほかの形式は PBR のシェーダーで読む
        StandardShader shaderKind = StandardShader::Pbr;
        switch (shader) {
        case PlacementShader::Toon:
            shaderKind = StandardShader::Toon;
            break;
        case PlacementShader::MToon:
            shaderKind = StandardShader::MToon;
            break;
        case PlacementShader::Lit:
            shaderKind = StandardShader::Lit;
            break;
        case PlacementShader::Pbr:
            break;
        case PlacementShader::Automatic:
        default:
            if (HasExtension(assetPath, L".pmx")) {
                shaderKind = StandardShader::Toon;
            }
            else if (HasExtension(assetPath, L".vrm")) {
                shaderKind = StandardShader::MToon;
            }
            break;
        }
        Model model = assetManager.LoadModel(assetPath, renderSystem.GetStandardShader(shaderKind));
        if (model.m_mesh == nullptr) {
            return nullptr;
        }
        std::shared_ptr<const ModelSkeleton> skeleton = model.m_mesh->FindSkeleton();
        std::shared_ptr<const ModelMorphs> morphs = model.m_mesh->FindMorphs();
        std::shared_ptr<const ModelPhysics> physics = model.m_mesh->FindPhysics();
        std::shared_ptr<const ModelSpringBones> springBones = model.m_mesh->FindSpringBones();
        std::shared_ptr<const ModelBodyColliders> bodyColliders = model.m_mesh->FindBodyColliders();
        const std::size_t boneCount = skeleton != nullptr ? skeleton->GetBones().size() : 0;
        GameObject& object = scene.CreateObject(PathToUtf8(assetPath.stem()));
        if (skeleton != nullptr) {
            // モーフの表と物理の表と揺れものの表（VRM の SpringBone。9m3）と体の当たりの表は、骨の表の後に渡す（Animator の決まり）
            Animator& animator = object.AddComponent<Animator>();
            animator.SetSkeleton(std::move(skeleton));
            animator.SetMorphs(std::move(morphs));
            animator.SetPhysics(std::move(physics));
            animator.SetSpringBones(std::move(springBones));
            animator.SetBodyColliders(std::move(bodyColliders));
        }
        MeshRenderer& renderer = object.AddComponent<MeshRenderer>();
        renderer.SetMesh(std::move(model.m_mesh));
        renderer.SetMaterials(std::move(model.m_materials));
        ENGINE_LOG_INFO(std::format("Placed '{}' in the scene ({}; {} bones; {} shader).", object.GetName(), PathToUtf8(assetPath), boneCount, GetPlacedShaderName(shaderKind)));
        return &object;
    }

    bool AttachMotionToObject(GameObject& object, AssetManager& assetManager, const std::filesystem::path& assetPath) {
        Animator* animator = object.FindComponent<Animator>();
        if (animator == nullptr || animator->FindSkeleton() == nullptr) {
            ENGINE_LOG_WARN(std::format("cannot attach the motion ({}): '{}' has no Animator with a skeleton.", PathToUtf8(assetPath), object.GetName()));
            return false;
        }
        std::shared_ptr<const MotionClip> motion = assetManager.LoadMotion(assetPath);
        if (motion == nullptr) {
            return false;
        }
        animator->SetMotion(std::move(motion));
        animator->SetMotionLooping(true);
        animator->PlayMotion();
        ENGINE_LOG_INFO(std::format("Attached the motion ({}) to '{}'.", PathToUtf8(assetPath), object.GetName()));
        return true;
    }
} // namespace Engine

#endif // ENGINE_DEBUG_TOOLS
