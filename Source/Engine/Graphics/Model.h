#pragma once

#include <memory>
#include <string_view>
#include <vector>

namespace Engine {
    class Material;
    class Mesh;

    /// @brief AssetManager::LoadModel が返す、形と、サブメッシュごとの材質の束。
    /// @note  MeshRenderer に渡すときは、m_materials を std::move で渡す（持ち続けると、インスペクターに「共有」と出る）。
    struct Model {
        std::shared_ptr<Mesh> m_mesh;                       ///< 読めなければ nullptr
        std::vector<std::shared_ptr<Material>> m_materials; ///< サブメッシュと同じ数と順（m_mesh が nullptr なら空）

        /// @brief サブメッシュの名前（.obj の usemtl、PMX の材質の日本語の名前、glTF の材質の name。UTF-8）で Material を探す。同じ名前が 2 つ以上あれば最初のもの。
        /// @return 無ければ nullptr
        [[nodiscard]] Material* FindMaterial(std::string_view name);
        [[nodiscard]] const Material* FindMaterial(std::string_view name) const; // CPP-CON-001 の対（前例 Scene::FindByName）
    };
} // namespace Engine
