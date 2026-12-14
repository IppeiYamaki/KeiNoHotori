#include "Engine/Graphics/Model.h"

#include <cstddef>
#include <optional>
#include <span>

#include "Engine/Graphics/Mesh.h"

namespace Engine {
    namespace {
        /// @brief 名前が name の最初のサブメッシュの番号（Material の番号と同じ）。
        /// @return サブメッシュが無いか、その番号の Material の枠が無ければ std::nullopt
        [[nodiscard]] std::optional<std::size_t> TryFindMaterialIndex(const Model& model, std::string_view name) {
            if (model.m_mesh == nullptr) {
                return std::nullopt;
            }
            const std::span<const SubMesh> subMeshes = model.m_mesh->GetSubMeshes();
            for (std::size_t i = 0; i < subMeshes.size(); ++i) {
                if (subMeshes[i].m_name == name) {
                    // 同じ名前が 2 つ以上あっても、最初のものだけを見る（Game が m_materials を減らしていれば無い）
                    return i < model.m_materials.size() ? std::optional<std::size_t>(i) : std::nullopt;
                }
            }
            return std::nullopt;
        }
    } // namespace

    Material* Model::FindMaterial(std::string_view name) {
        const std::optional<std::size_t> index = TryFindMaterialIndex(*this, name);
        return index ? m_materials[*index].get() : nullptr;
    }

    const Material* Model::FindMaterial(std::string_view name) const {
        const std::optional<std::size_t> index = TryFindMaterialIndex(*this, name);
        return index ? m_materials[*index].get() : nullptr;
    }
} // namespace Engine
