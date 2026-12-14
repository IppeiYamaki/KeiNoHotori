#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "Engine/Scene/Component.h"
#include "Engine/Scene/Reflection/TypeBuilderFwd.h"
#include "Engine/Utility/Math/Frustum.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    class Mesh;
    struct LodSelectionView;

    /// @brief LodGroup の段の数の上限（Unity の LOD Group と同じ 8）。
    inline constexpr std::size_t kMaxLodLevels = 8;

    /// @brief 段の番号で「描かない」を表す値（最後の境より小さい物と、替わり目の相手が無いとき）。
    inline constexpr std::uint32_t kLodCulled = 0xFFFFFFFFu;

    /// @brief 替わり目の帯の幅の既定（境に対する割合。境 t の上の [t, t × 1.1) で 2 つの段を混ぜる。仮の値。DOD-2 の ④ で絵を見て決める）。
    inline constexpr float kDefaultLodFadeWidth = 0.1f;

    /// @brief 段を選んだ結果（DOD-2 の ③④。LodGroup::UpdateSelection と SelectLodLevel が作る）。
    struct LodSelection final {
        std::uint32_t m_level = 0;              ///< 描く段（kLodCulled なら何も描かない）
        std::uint32_t m_fadeLevel = kLodCulled; ///< 替わり目の帯の中で一緒に描く、1 つ粗い段（帯の外か、粗い側が「描かない」なら kLodCulled）
        float m_fade = 0.0f;                    ///< 粗い側の割合（0〜1。0 なら帯の外。帯の中では m_level の段を 1 − m_fade、粗い側を m_fade の画素で描く）

        /// @brief 替わり目の帯の中か（m_fade が 0 より大きい。粗い側が「描かない」でも true で、そのときは m_level の段をディザで薄くする）。
        [[nodiscard]] bool IsFading() const { return m_fade > 0.0f; }

        /// @brief 影とレイの場面に使う段（割合の大きい方。m_fade が 0.5 以上なら粗い側で、それが「描かない」なら kLodCulled）。
        [[nodiscard]] std::uint32_t GetDominantLevel() const { return m_fade >= 0.5f ? m_fadeLevel : m_level; }
    };

    /// @brief 描く段 1 つ分（LodGroup::FindDrawLevels が返し、MeshRenderer::Submit が段ごとに描く要求を積む。DOD-2a の ④）。
    struct LodDrawLevel final {
        const Mesh* m_mesh = nullptr; ///< 描く Mesh
        std::uint32_t m_level = 0;    ///< 段の番号（「LOD の段」の色分け）
        float m_fade = 0.0f;          ///< RenderItem::m_lodFade に入れる替わり目の値（0 は帯の外。正は粗い側の段、負は細かい側の段）
        bool m_isSecondary = false;   ///< 替わり目の帯の中の、割合の小さい方の段か（RenderItem::m_isLodFadeSecondary。影・輪郭線・レイの場面に入れない）
    };

    /// @brief 物の囲む球が、画面の高さに占める割合（直径 ÷ 画面の高さ）。
    /// @param radius           球の半径（0 以上）
    /// @param distance         カメラから球の中心までの距離
    /// @param projectionYScale 射影の行列の (1,1)（透視投影では 1 / tan(縦の画角 / 2)）
    /// @return radius × projectionYScale ÷ distance。カメラが球の中か面の上（距離 ≤ 半径）、値が有限でない、半径が負、projectionYScale が 0 以下の
    ///         ときは +inf（一番細かい段を選ぶ。間違って粗くしたり消したりしない）
    [[nodiscard]] float ComputeLodScreenHeight(float radius, float distance, float projectionYScale);

    /// @brief 段の境の列が使えるか。1〜kMaxLodLevels 個、どれも有限で 0〜1、大きい順に並ぶ（狭義の減少。0 は最後の段だけ。最後が 0 なら消さない）。
    [[nodiscard]] bool AreValidLodScreenHeights(std::span<const float> screenHeights);

    /// @brief 段の数 levelCount の既定の境（0.5、0.25、0.125、… と半分ずつ。最後の段は 0.02 か、その 1 つ上の境の半分の小さい方。仮の値）。
    /// @param levelCount 段の数（1〜kMaxLodLevels。範囲の外は収める）
    [[nodiscard]] std::vector<float> MakeDefaultLodScreenHeights(std::size_t levelCount);

    /// @brief 画面の大きさから段を選ぶ（純粋な関数）。
    /// @param screenHeight  ComputeLodScreenHeight の値に品質の偏りを掛けた値（NaN は +inf と同じ）
    /// @param screenHeights 段ごとの境（段 i は screenHeight ≥ screenHeights[i] の間。AreValidLodScreenHeights を満たす列。満たさなければ段 0 を
    ///                      帯なしで選ぶ）
    /// @param fadeWidth     替わり目の帯の幅（境に対する割合。0 以下か有限でなければ帯なし）。境 t の上 [t, t × (1 + fadeWidth)) が帯で、1 つ上の境を
    ///                      超えない。境が 0（消さない段）の所には帯を作らない
    /// @return 段と、帯の中なら 1 つ粗い段と割合（境で 1 になり、帯の上の端で 0 になる。段の替わり目で絵が続く）
    [[nodiscard]] LodSelection SelectLodLevel(float screenHeight, std::span<const float> screenHeights, float fadeWidth);

    /// @brief 細かさの違う形（段）を、画面の大きさで切り替える（Unity の LOD Group と同じ考え。段の中身は子の物ではなく Mesh。DOD-2 の ③）。
    /// @note  MeshRenderer と同じ GameObject に付ける。段 0 の Mesh が nullptr なら、MeshRenderer の Mesh を段 0 に使う。材質は MeshRenderer の物を
    ///        段で共有する（段の Mesh のサブメッシュは、同じ材質の番号を指す）。段の Mesh は同じ物の形（同じ大きさ・向き・原点）にする。
    ///        段は、同じ GameObject の MeshRenderer が描く要求を積むとき（Scene::CollectRender の中）に、描くカメラ（Scene::FindRenderCamera）の視点
    ///        （Scene::GetLodSelectionView）で 1 フレーム 1 回選ぶ（UpdateSelectionForView。描くカメラの無いフレームは段 0。編集用の視点も影もレイの場面も同じ段。
    ///        DOD-2a の ③）。MeshRenderer は、選んだ段の Mesh を積む（FindDrawLevels。替わり目の帯の中は、細かい側と粗い側の 2 つの段を、画素ごとのディザで分けて
    ///        描く。影・輪郭線・レイの場面は割合の大きい方の段だけ。DOD-2a の ④）。
    ///        Update などは上書きしない（毎フレームの呼び出しの列に入らない。DOD-1 の ④）。動いていない（無効か OnStart の前の）LodGroup は段を選ばず、MeshRenderer は
    ///        自分の Mesh を描く。MeshRenderer の無い物（と、MeshRenderer が描かない間）は、段を選ばない（前の段のまま）。
    ///        スキンの物（Animator の骨で描く MeshRenderer）には、まだ使えない（段の Mesh の骨の表とモーフが同じ形であることを確かめる所が無い）。Animator の
    ///        ある GameObject に付けると OnStart で Warn を出し、MeshRenderer は、スキンして描く間は段を使わない。
    class LodGroup final : public Component {
    public:
        /// @brief 段 1 つ（欄の表の段の配列の中身。エンジン化の E2 ②）。
        struct Level {
            std::shared_ptr<Mesh> m_mesh; ///< 段の Mesh（段 0 は nullptr でよい（MeshRenderer の Mesh））
            float m_screenHeight = 0.0f;  ///< 段の境（画面の高さに対する割合。SetLevelScreenHeights と同じ決まり）

            static void Describe(TypeBuilder<Level>& t);
        };

        LodGroup();
        ~LodGroup() override;

        /// @brief 欄の表（段の配列（Mesh と境の組。エンジン化の E2 ②）、替わり目の帯の幅、段の固定。インスペクター、コードとしてコピー、保存に使う。エンジン化の E1）。
        /// @note  段の配列は、段の Mesh（SetLevels）→ 境（SetLevelScreenHeights）の順に入れる。インスペクターでは直さない（境は OnDebugGui の欄で直す）。
        static void Describe(TypeBuilder<LodGroup>& t);

        /// @brief 段の Mesh を置き、境を既定（MakeDefaultLodScreenHeights）にする。
        /// @param meshes 段 0 から粗い順の Mesh（1〜kMaxLodLevels 個。段 0 は nullptr でよい（MeshRenderer の Mesh）。段 1 から後の nullptr は、
        ///               その段を描かない）
        /// @return 数が 0 か kMaxLodLevels より多いときは、Error を出して何も変えず false
        bool SetLevels(std::span<const std::shared_ptr<Mesh>> meshes);

        /// @brief 読み込んだ Mesh の粗い段（glTF の名前の約束 `_LOD0`、`_LOD1`…。Mesh::GetLodMeshes）を段にし、境を既定にする（段 0 は MeshRenderer の Mesh。DOD-2a の ⑤）。
        /// @param mesh 段 0 の Mesh（AssetManager::LoadModel の m_mesh）
        /// @return 粗い段があれば true。mesh が nullptr か粗い段が無ければ、何も変えず false（段の無い Model に付けても、今の形のまま描く）
        bool SetLevelsFromMesh(const std::shared_ptr<Mesh>& mesh);

        /// @brief SetLevelsFromMesh の、MeshRenderer::FindMesh から渡す形（決まりは同じ）。
        bool SetLevelsFromMesh(const Mesh* mesh);

        /// @brief この段を mesh に使ってよいか（SetLevelsFromMesh で置いた段は、その Mesh のときだけ。MeshRenderer の Mesh を替えたら、前の形の段を描かない）。
        ///        SetLevels と SetLevelMesh で置いた段は、どの Mesh でも true。
        [[nodiscard]] bool IsForMesh(const Mesh* mesh) const;

        /// @brief 段ごとの境（段を使う下限の画面の大きさ。直径 ÷ 画面の高さ）を置く。段の数もこの数になる（増えた段の Mesh は nullptr）。
        /// @return AreValidLodScreenHeights を満たさないときは、Error を出して何も変えず false
        bool SetLevelScreenHeights(std::span<const float> screenHeights);

        /// @brief 段 level の Mesh を置く（level は GetLevelCount 未満。範囲の外はアサートで止め、何もしない）。
        void SetLevelMesh(std::size_t level, std::shared_ptr<Mesh> mesh);

        /// @brief 段の数（0 なら段が無く、MeshRenderer の Mesh をいつも描く）。
        [[nodiscard]] std::size_t GetLevelCount() const { return m_levelCount; }

        /// @brief 段ごとの境（GetLevelCount 個）。
        [[nodiscard]] std::span<const float> GetLevelScreenHeights() const { return std::span<const float>(m_screenHeights.data(), m_levelCount); }

        /// @brief 段 level の Mesh（範囲の外か、置いていなければ nullptr。CPP-VOC-015 の Find）。
        [[nodiscard]] const Mesh* FindLevelMesh(std::size_t level) const;

        /// @brief 替わり目の帯の幅（境に対する割合。0 で帯なし、1 まで。範囲の外と有限でない値はアサートで止め、収める）。
        void SetFadeWidth(float width);

        [[nodiscard]] float GetFadeWidth() const { return m_fadeWidth; }

        /// @brief 段を固定する（Debug の確かめと、ゲームが決めた段で描くとき。std::nullopt で外す。段の数以上は「描かない」と同じ）。
        void SetForcedLevel(std::optional<std::uint32_t> level) { m_forcedLevel = level; }

        [[nodiscard]] std::optional<std::uint32_t> GetForcedLevel() const { return m_forcedLevel; }

        /// @brief 描くカメラから段を選ぶ（Scene の集めが 1 フレーム 1 回呼ぶ）。
        /// @param worldSphere      物の囲む球（ワールドの空間。MakeWorldBoundingSphere で段 0 の Mesh の境界の箱から作る）
        /// @param cameraPosition   描くカメラの位置（ワールドの空間）
        /// @param projectionYScale 描くカメラの射影の行列の (1,1)
        /// @param bias             品質の偏り（画面の大きさに掛ける。1 が既定、小さいほど早く粗くなる。0 以下か有限でなければ 1）
        void UpdateSelection(const BoundingSphere& worldSphere, const Vector3& cameraPosition, float projectionYScale, float bias);

        /// @brief 段 0 を帯なしで選ぶ（描くカメラの無いフレーム。N の地形と同じ）。
        void ResetSelection();

        /// @brief 最後に選んだ段。
        [[nodiscard]] const LodSelection& GetSelection() const { return m_selection; }

        /// @brief 最後に UpdateSelection で出した画面の大きさ（偏りを掛けた値。ResetSelection の後は +inf）。
        [[nodiscard]] float GetScreenHeight() const { return m_screenHeight; }

        /// @brief 視点 view で段を選ぶ（MeshRenderer::Submit が、積む前に呼ぶ）。物の囲む球は、段 0 の Mesh（nullptr なら rendererMesh）の境界の箱を world で写した
        ///        箱を包む球（MakeWorldBoundingSphere。段の形は同じ大きさという決まり）。
        /// @param view         LOD の段を選ぶ視点（Scene::GetLodSelectionView。m_hasCamera が false なら ResetSelection で段 0）
        /// @param rendererMesh 同じ GameObject の MeshRenderer の Mesh（段 0 の Mesh が nullptr のときに測る。測る Mesh が無ければ段 0）
        /// @param world        この GameObject のワールド行列
        void UpdateSelectionForView(const LodSelectionView& view, const Mesh* rendererMesh, const Matrix& world);

        /// @brief 最後に選んだ段の、割合の大きい方の段の Mesh（影とレイの場面に使う段の Mesh。CPP-VOC-015 の Find）。
        /// @param rendererMesh 同じ GameObject の MeshRenderer の Mesh（段 0 の Mesh が nullptr のときに描く）
        /// @return 段が無ければ rendererMesh。替わり目の帯の中は割合の大きい方の段（LodSelection::GetDominantLevel）。段 0 の Mesh が nullptr なら rendererMesh。
        ///         描かない段（最後の境より小さい、段の数以上の固定）と、Mesh の無い段 1 から後は nullptr（何も描かない）
        [[nodiscard]] const Mesh* FindDrawMesh(const Mesh* rendererMesh) const;

        /// @brief 最後に選んだ段で描く段の並び（MeshRenderer::Submit が呼ぶ。DOD-2a の ④）。帯の外は 1 つ。替わり目の帯の中は、細かい側（段 m_level。替わり目の値は
        ///        −m_fade で、割合 1 − m_fade の画素）と粗い側（段 m_fadeLevel。値は +m_fade で、割合 m_fade の画素）の 2 つで、割合の小さい方に m_isSecondary を立てる
        ///        （割合が同じなら細かい側。LodSelection::GetDominantLevel と同じ決まり）。
        /// @param rendererMesh 段 0 の Mesh が nullptr のときに描く Mesh（MeshRenderer の Mesh）
        /// @param outLevels    書く先（頭から、返す数だけを書く）
        /// @return 描く段の数（0〜2）。段が無ければ rendererMesh の 1 つ（nullptr なら 0）。描かない段（kLodCulled）と、Mesh の無い段 1 から後は入れない
        std::size_t FindDrawLevels(const Mesh* rendererMesh, std::array<LodDrawLevel, 2>& outLevels) const;

#if ENGINE_DEBUG_TOOLS
        /// @brief インスペクター: 段の数と三角形の数、境（直せる）、今の段と画面の大きさ（帯の幅と段の固定は欄の表 Describe が出す。エンジン化の E1）。
        void OnDebugGui(IDebugGui& gui) override;

        /// @brief コードとしてコピー: 境の setter（段の Mesh はコメント。帯の幅と段の固定は欄の表 Describe が出す。エンジン化の E1）。
        [[nodiscard]] DebugCode BuildDebugCode() const override;
#endif

    protected:
        /// @brief 同じ GameObject に Animator があれば、スキンの物には段を使わないことを Warn で知らせる（MeshRenderer は、スキンして描く間は段を使わない）。
        void OnStart() override;

    private:
        /// @brief 画面の大きさ screenHeight での段（段が無ければ段 0、固定した段があればその段を帯なしで）。
        [[nodiscard]] LodSelection SelectLevel(float screenHeight) const;

        // 段の Mesh と境は、LodGroup の中に持つ（毎フレームの段の選び（MeshRenderer::Submit）で、別の確保を読みに行かない。DOD-2a の ③）
        std::array<std::shared_ptr<Mesh>, kMaxLodLevels> m_meshes;     ///< 段ごとの Mesh（頭の m_levelCount 個を使い、後ろは nullptr）
        std::array<float, kMaxLodLevels> m_screenHeights{};            ///< 段ごとの境（頭の m_levelCount 個を使う。置くときに確かめた列だけを持つ）
        std::uint32_t m_levelSourceMeshId = 0;                         ///< SetLevelsFromMesh の元の Mesh の番号（Mesh::GetId。0 は決まった元が無い）
        std::size_t m_levelCount = 0;                                  ///< 段の数（0 なら段なし）
        float m_fadeWidth = kDefaultLodFadeWidth;                      ///< 替わり目の帯の幅
#if ENGINE_DEBUG_TOOLS
        /// インスペクターの「段を作る」の、段 1 から順の割合（元の三角形に対する。保存しない。問 6）
        std::array<float, kMaxLodLevels - 1> m_buildRatios{ 0.5f, 0.25f, 0.1f, 0.05f, 0.025f, 0.0125f, 0.00625f };
        int m_buildLevelCount = 3;                                     ///< インスペクターの「段を作る」の、作る段の数（1〜kMaxLodLevels − 1）
        std::uint32_t m_waitingBuildMeshId = 0;                        ///< インスペクターの「段を作る」で、できるのを待っている Mesh の番号（Mesh::GetId。0 は無し。DOD-2 の ⑥）
#endif
        std::optional<std::uint32_t> m_forcedLevel;                    ///< 固定した段
        LodSelection m_selection;                                      ///< 最後に選んだ段
        float m_screenHeight = std::numeric_limits<float>::infinity(); ///< 最後の画面の大きさ
    };
} // namespace Engine
