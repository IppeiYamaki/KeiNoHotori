#include "Engine/Scene/Components/MeshRenderer.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Mesh.h"
#include "Engine/Platform/Time.h"
#include "Engine/Render/RenderQueue.h"
#include "Engine/Scene/Components/Animator.h"
#include "Engine/Scene/Components/LodGroup.h"
#include "Engine/Scene/Components/Wetness.h"
#include "Engine/Scene/GameObject.h"
#include "Engine/Scene/Reflection/ComponentRegistration.h"
#include "Engine/Scene/Scene.h"
#include "Engine/Scene/Transform.h"

#if ENGINE_DEBUG_TOOLS
#include <algorithm>
#include <format>
#include <string>
#include <string_view>

#include "Engine/Graphics/Animation/ModelSkeleton.h"
#include "Engine/Graphics/Texture.h"
#include "Engine/Scene/DebugCode.h"
#include "Engine/Scene/IDebugGui.h"
#include "Engine/Utility/CodeLiteral.h"
#include "Engine/Utility/DebugLanguage.h"
#include "Engine/Utility/Math/Vector4.h"
#endif

namespace Engine {
    namespace {
        /// @brief その番号のサブメッシュを描く Material。
        /// @return 番号の Material。番号が無いか nullptr なら 0 番の Material。どちらも無ければ nullptr
        [[nodiscard]] const Material* FindDrawMaterial(std::span<const std::shared_ptr<Material>> materials, std::size_t subMeshIndex) {
            if (subMeshIndex < materials.size() && materials[subMeshIndex] != nullptr) {
                return materials[subMeshIndex].get();
            }
            return !materials.empty() ? materials[0].get() : nullptr;
        }

        /// @brief mesh をスキンして描く Animator（同じ GameObject に付いていて、骨の表が mesh の骨の表と同じもの）。
        /// @return 無ければ nullptr（Animator が無い、mesh に骨が無い、骨の表が違う、骨が 0 本）
        /// @note  探すのは Submit のたびに 1 回（ポインタは覚えないので、Animator が取り除かれても残らない）。無効の Animator も返す
        ///        （LateUpdate が止まり、最後の行のまま描く）。
        [[nodiscard]] const Animator* FindSkinningAnimator(const GameObject& object, const Mesh& mesh) {
            const Animator* animator = object.FindComponent<Animator>();
            const ModelSkeleton* skeleton = mesh.FindSkeleton().get();
            if (animator == nullptr || skeleton == nullptr || animator->FindSkeleton() != skeleton || animator->GetSkinRows().empty()) {
                return nullptr;
            }
            return animator;
        }

#if ENGINE_DEBUG_TOOLS
        /// @brief Scene の中で material を持つ MeshRenderer の数（同じ MeshRenderer の 2 つの番号は 1 つと数える）。
        /// @note  use_count は、インスペクターの参照の口の表も持つので使わない（エンジン化の E2 ③）。
        [[nodiscard]] std::size_t CountMeshRenderersWith(const Scene& scene, const Material* material) {
            std::size_t count = 0;
            for (const GameObject* object : scene.GetObjects()) {
                for (const Component* component : object->GetComponents()) {
                    const auto* renderer = dynamic_cast<const MeshRenderer*>(component);
                    if (renderer != nullptr && std::ranges::any_of(renderer->GetMaterials(), [material](const std::shared_ptr<Material>& m) { return m.get() == material; })) {
                        ++count;
                    }
                }
            }
            return count;
        }

        /// @brief 1 つの Material の知らせ（ほかの MeshRenderer と共有していればその数、描かないことか透明のパスで描くこと、輪郭線を描かないこと）を出す（値の欄は Material の欄の表）。
        void ShowMaterialNotes(IDebugGui& gui, DebugLanguage language, const Scene& scene, std::size_t index, const std::shared_ptr<Material>& material) {
            const bool isJapanese = language == DebugLanguage::Japanese;
            if (material == nullptr) {
                return;
            }
            const std::size_t rendererCount = CountMeshRenderersWith(scene, material.get());
            if (rendererCount >= 2) {
                const std::string text = isJapanese ? std::format("Material {}: 共有している（MeshRenderer {} 個）", index, rendererCount) : std::format("Material {}: shared ({} mesh renderers)", index, rendererCount);
                gui.ShowText(text.c_str());
            }
            if (material->IsFullyTransparent()) {
                const std::string text = isJapanese ? std::format("Material {}: アルファ 0（描かない）", index) : std::format("Material {}: alpha 0 (not drawn)", index);
                gui.ShowText(text.c_str());
            }
            else if (material->ShouldBlend()) {
                const std::string text = isJapanese ? std::format("Material {}: 透明のパスで描く", index) : std::format("Material {}: drawn in the transparent pass", index);
                gui.ShowText(text.c_str());
            }
            if (material->IsOutlineEnabled() && !material->ShouldDrawOutline() && material->ShouldBlend()) {
                const std::string text = isJapanese ? std::format("Material {}: 輪郭線は描かない（混ぜて描く材質）", index) : std::format("Material {}: outline not drawn (blended material)", index);
                gui.ShowText(text.c_str());
            }
        }
#endif
    } // namespace

    MeshRenderer::MeshRenderer() = default;

    MeshRenderer::~MeshRenderer() = default;

    void MeshRenderer::SetMaterial(std::shared_ptr<Material> material) {
        // 前の一覧を残すと、1 番から後ろが前の Material のまま描かれるので、空にしてから 1 つにする
        m_materials.clear();
        if (material != nullptr) {
            m_materials.push_back(std::move(material));
        }
    }

    void MeshRenderer::Submit(RenderQueue& queue) const {
        if (m_mesh == nullptr || m_materials.empty()) {
            return;
        }
        // 同じ GameObject に骨の合う Animator があれば、その行でスキンして描く（下で行を借りる）。スキンして描く間は、LOD の段を使わない
        const Animator* const animator = FindSkinningAnimator(GetGameObject(), *m_mesh);
        const Matrix& world = GetTransform().GetWorldMatrix(); // サブメッシュがいくつあっても、ワールド行列は 1 回だけ求める
        // 描く段: 同じ GameObject の動いている LodGroup の段を、ここで選び（描くカメラの視点。Scene::CollectRender が積む前に作る。段 0 の Mesh が無ければ
        // 自分の Mesh で測る）、選んだ段の Mesh を積む（替わり目の帯の中は、細かい側と粗い側の 2 つの段を、画素ごとのディザで分けて描く。描かない段（最後の境より
        // 小さい物と、Mesh の無い段）なら何も積まない。DOD-2a の ③④）。LodGroup が無いか動いていなければ（スキンして描く物も）、自分の Mesh を 1 つ
        std::array<LodDrawLevel, 2> levels{};
        levels[0] = LodDrawLevel{ m_mesh.get(), 0, 0.0f, false };
        std::size_t levelCount = 1;
        bool usesLod = false;
        if (animator == nullptr) {
            LodGroup* const lodGroup = GetGameObject().FindComponent<LodGroup>();
            if (lodGroup != nullptr && lodGroup->HasStarted() && lodGroup->IsActiveAndEnabled() && lodGroup->GetLevelCount() > 0 && lodGroup->IsForMesh(m_mesh.get())) {
                lodGroup->UpdateSelectionForView(GetScene().GetLodSelectionView(), m_mesh.get(), world);
                levelCount = lodGroup->FindDrawLevels(m_mesh.get(), levels);
                usesLod = true;
            }
        }
        RenderItem item;
        item.m_world = world;
        // 前のフレームのワールド行列（モーションベクトル。TAA の t1）: 1 つ前のフレームに積んでいれば、その時の行列。同じフレームに 2 回目なら、1 回目と同じ値。
        // 続いて積んでいなければ（最初のフレーム、隠していた後）、今の行列（物の動きは 0）。番号は 0 を「無し」に使うので + 1 する
        const std::uint64_t submitFrame = Time::GetFrameCount() + 1;
        if (m_lastSubmitFrame != submitFrame) {
            m_previousWorld = m_lastSubmitFrame != 0 && m_lastSubmitFrame + 1 == submitFrame ? m_lastSubmittedWorld : world;
            m_lastSubmittedWorld = world;
            m_lastSubmitFrame = submitFrame;
        }
        item.m_previousWorld = m_previousWorld;
        item.m_hasPreviousWorld = true;
        // 濡れ（自分か一番近い祖先の Wetness の値。無ければ 0。濡れの仕組みの wt0）
        item.m_wetness = Wetness::FindWetnessFor(GetGameObject());
        // 頂点の水（同じ GameObject の流れが on の Wetness。描く段の Mesh が流れの Mesh と同じときだけ使う。濡れの仕組みの wt2）
        const Wetness* const flowWetness = GetGameObject().FindComponent<Wetness>();
        const std::uint32_t vertexWaterSrvIndex = flowWetness != nullptr ? flowWetness->GetVertexWaterSrvIndex() : 0u;
        const Mesh* const flowMesh = vertexWaterSrvIndex != 0 ? flowWetness->FindFlowMesh() : nullptr;
        const std::uint32_t flowDownSrvIndex = vertexWaterSrvIndex != 0 ? flowWetness->GetFlowDownSrvIndex() : 0u; // 筋と水滴の向き（wt3）
        item.m_layer = m_layer;
        item.m_orderInLayer = m_orderInLayer;
        item.m_shouldReceiveShadows = m_isShadowReceivingEnabled;
        // 「物ごと」の色分けの番号（Game と Scene の窓の「表示」の「色分け: 物ごと」。この Component の番地から 0〜250 を作るので、動かしても変わらない。
        // 違う物が同じ番号や同じ色（8 色を回す）になることはある。0xFF は使わない）
        item.SetDebugColorKey(kObjectDebugColorKeySlot, static_cast<std::uint8_t>((reinterpret_cast<std::uintptr_t>(this) >> 4u) % 251u));
        // 遮蔽のカリングの履歴の鍵（DOD-2 の ⑧'。持ち主の GameObject から作る）
        item.m_occlusionKey = GetGameObject().GetHandle().ToRenderKey();
#if ENGINE_DEBUG_TOOLS
        // 持ち主（Debug の Scene の窓のクリックで選ぶ口と、選んだ物の縁。レーン E）
        item.m_pickOwner = GetGameObject().GetHandle().ToEditorPickOwner();
#endif
        // スキンの Animator があれば、その行でスキンして描く（行は Animator が持ち、このフレームの Draw まで借りる）。
        // 無ければ行は空のままで、スキンしない。頂点モーフの差分は、材質モーフと同じ条件（CanApplyMorphsTo）のときだけ借りる
        // （頂点と材質の片方だけが効く形を作らない）
        if (animator != nullptr) {
            item.m_skinRows = animator->GetSkinRows();
            item.m_skinnedRaytracing = animator->GetSkinnedRaytracingResources(*m_mesh);
            if (animator->CanApplyMorphsTo(*m_mesh)) {
                item.m_morphOffsets = animator->FindMorphOffsetStream();
            }
        }
        for (std::size_t levelIndex = 0; levelIndex < levelCount; ++levelIndex) {
            const LodDrawLevel& level = levels[levelIndex];
            item.m_mesh = level.m_mesh;
            item.m_vertexWaterSrvIndex = level.m_mesh == flowMesh ? vertexWaterSrvIndex : 0u;
            item.m_flowDownSrvIndex = level.m_mesh == flowMesh ? flowDownSrvIndex : 0u;
            // 替わり目の帯の中の割合の小さい方の段は、影を落とさない（影・輪郭線・レイの場面は、割合の大きい方の段だけ）
            item.m_shouldCastShadows = m_isShadowCastingEnabled && !level.m_isSecondary;
            item.m_isLodFadeSecondary = level.m_isSecondary;
            // 「LOD の段」の色分けの番号（その段。段 0 が一番細かい。段を使わない物は入れず、表示では番号の無い物の灰色）
            if (usesLod) {
                item.SetDebugColorKey(kLodDebugColorKeySlot, static_cast<std::uint8_t>(level.m_level));
            }
            // サブメッシュの番号の順に積む（同じ Material の要求は、並べ替えの後もこの順のまま。サブメッシュより後ろの Material は使わない。段の Mesh の
            // サブメッシュも、同じ番号の Material で描く）
            const std::span<const SubMesh> subMeshes = level.m_mesh->GetSubMeshes();
            for (std::size_t i = 0; i < subMeshes.size(); ++i) {
                const Material* material = FindDrawMaterial(m_materials, i);
                if (subMeshes[i].m_indexCount == 0 || material == nullptr) {
                    continue;
                }
                // 混ぜて描く材質は、ディザで分けない（割合の大きい方の段だけを、帯の外と同じく描く）
                const bool isBlended = material->ShouldBlend();
                if (isBlended && level.m_isSecondary) {
                    continue;
                }
                item.m_lodFade = isBlended ? 0.0f : level.m_fade;
                // 相手の段が無い帯（最後の段が消えていく所など）は本体がディザで欠けるので、輪郭線を描かない（穴から殻の裏面が見えるため）
                item.m_isLodFadeUnpaired = !isBlended && levelCount == 1 && level.m_fade != 0.0f;
                item.m_subMeshIndex = static_cast<std::uint32_t>(i);
                item.m_material = material;
                queue.Submit(item);
            }
        }
    }

#if ENGINE_DEBUG_TOOLS
    void MeshRenderer::OnDebugGui(IDebugGui& gui) {
        const DebugLanguage language = gui.GetLanguage();
        const bool isJapanese = language == DebugLanguage::Japanese;
        const std::span<const SubMesh> subMeshes = m_mesh != nullptr ? m_mesh->GetSubMeshes() : std::span<const SubMesh>();
        // 読めなかった Mesh（nullptr）に画面で気づけるように、頂点と三角形の数を出す
        if (m_mesh == nullptr) {
            gui.ShowText(SelectDebugText(language, "(Mesh なし)", "(no mesh)"));
        }
        else {
            const std::uint32_t vertexCount = m_mesh->GetVertexCount();
            const std::uint32_t triangleCount = m_mesh->GetIndexCount() / 3;
            // std::format の書式は定数でないといけないので、言語ごとに書く
            std::string meshText = isJapanese
                ? std::format("Mesh: 頂点 {}、三角形 {}", vertexCount, triangleCount)
                : std::format("Mesh: {} vertices, {} triangles", vertexCount, triangleCount);
            // 1 つの Material で描いていても、形が分かれていることが分かるように、2 つ以上なら数を足す
            if (subMeshes.size() >= 2) {
                meshText += isJapanese ? std::format("、サブメッシュ {}", subMeshes.size()) : std::format(", {} sub-meshes", subMeshes.size());
            }
            gui.ShowText(meshText.c_str());
        }
        // スキンして描くかは、同じ GameObject の Animator との骨の表の合い方で決まり、Mesh の欄からは見えないので、Animator があるときだけ知らせる
        if (GetGameObject().HasComponent<Animator>()) {
            const Animator* skinningAnimator = m_mesh != nullptr ? FindSkinningAnimator(GetGameObject(), *m_mesh) : nullptr;
            const std::size_t boneCount = skinningAnimator != nullptr ? skinningAnimator->FindSkeleton()->GetBones().size() : 0;
            const std::string skinText = skinningAnimator != nullptr
                ? (isJapanese ? std::format("スキン: Animator の骨 {} 本で描く", boneCount) : std::format("Skin: drawn with the Animator's {} bones", boneCount))
                : std::string(SelectDebugText(language, "スキン: 骨が Mesh と合わないので、スキンせずに描く", "Skin: the bones do not match the mesh, drawn without skinning"));
            gui.ShowText(skinText.c_str());
        }
        // 影の印と、描画の層と順と、Material の値は、欄の表（Describe と Material の欄の表）が出す（エンジン化の E1・E2 ③）
        if (m_materials.empty()) {
            gui.ShowText(SelectDebugText(language, "(Material なし)", "(no material)"));
            return;
        }
        for (std::size_t i = 0; i < m_materials.size(); ++i) {
            ShowMaterialNotes(gui, language, GetScene(), i, m_materials[i]);
        }
    }
#endif
    void MeshRenderer::Describe(TypeBuilder<MeshRenderer>& t) {
        // 描く Mesh（資産の欄。ファイルには Assets からの相対パスか "builtin:cube" などで書く。Material の列は E2 ③。エンジン化の E2 ②）
        t.Property("mesh", [](const MeshRenderer& renderer) { return renderer.m_mesh; }, &MeshRenderer::SetMesh).Label("Mesh", "Mesh").Code("SetMesh");
        // サブメッシュの番号の順の Material（Material の資産は Assets からの相対パス、Scene の中の Material は "#m<番号>"。エンジン化の E2 ③）
        t.Property("materials", [](const MeshRenderer& renderer) { return renderer.m_materials; }, &MeshRenderer::SetMaterials)
            .Label("Material", "Materials")
            .Tooltip("サブメッシュの番号の順。番号の無いサブメッシュと無しの番号は 0 番で描く", "In sub-mesh order. Sub-meshes without a material are drawn with material 0");
        // 影の印（次のフレームの描画から効く）
        ENGINE_PROPERTY(t, "castShadows", IsShadowCastingEnabled, SetShadowCastingEnabled).Label("影を落とす", "Cast shadows");
        ENGINE_PROPERTY(t, "receiveShadows", IsShadowReceivingEnabled, SetShadowReceivingEnabled).Label("影を受ける", "Receive shadows");
        // 描画の層はどの数も並べの鍵として正しい（0 背景、100 既定、200 前景。ScreenFade は 255）ので、列挙の項目でなく 0〜255 の整数の欄にする
        t.Property("layer", [](const MeshRenderer& c) { return static_cast<std::uint8_t>(c.GetLayer()); }, [](MeshRenderer& c, std::uint8_t layer) { c.SetLayer(static_cast<RenderLayer>(layer)); })
            .Label("描画の層", "Render layer")
            .Tooltip("小さい層から描く（0 背景、100 既定、200 前景）", "Drawn from the smallest layer (0 background, 100 default, 200 foreground)")
            .Code("SetLayer(static_cast<Engine::RenderLayer>({layer}))");
        ENGINE_PROPERTY(t, "orderInLayer", GetOrderInLayer, SetOrderInLayer).Label("層の中の順", "Order in layer");
    }

    ENGINE_REGISTER_COMPONENT(MeshRenderer, "Rendering");
} // namespace Engine
