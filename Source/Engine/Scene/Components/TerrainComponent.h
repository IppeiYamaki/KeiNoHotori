#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "Engine/Graphics/Material.h"
#include "Engine/Graphics/Terrain/TerrainChunkMesh.h"
#include "Engine/Graphics/Terrain/TerrainHeightField.h"
#include "Engine/Graphics/Terrain/TerrainLayers.h"
#include "Engine/Graphics/Terrain/TerrainTexelMap.h"
#include "Engine/Scene/Component.h"
#include "Engine/Scene/IRenderable.h"
#include "Engine/Scene/Reflection/TypeBuilderFwd.h"
#include "Engine/Utility/Math/Ray.h"

namespace Engine {
    class GpuBuffer;
    struct TerrainMeshSet;
    class TerrainSurfaceMaps;
    class TerrainValueLayer;

    /// @brief 地形を描き、高さ・法線・レイの問い合わせに答える（9 の段の 9e2n の a②。問 2 の A・問 12 の A・問 14 の A）。
    /// @note  高さの格子（TerrainHeightField）と、同じ格子から作った塊の Mesh の組（TerrainMeshSet。GraphicsDevice が要るので、ゲームが作って渡す）を
    ///        受け取る。塊ごとに 1 つの描画の要求（今の不透明の描き方。影の段、レイの影と AO の加速構造、MSAA、編集用の視点が付いてくる）を積み、
    ///        LOD の段は LateUpdate で、動いているカメラのうち優先度が最大の物（Scene の描画と同じ選び方。ただし OnStart の前のカメラは見分けない）からの
    ///        距離で選ぶ（編集用の視点も、その段を描く）。
    ///        地形の原点は GameObject のワールドの位置。回転と拡大縮小は使わない（描くのも問い合わせも、位置だけをずらす）。
    ///        材質は Material 1 つ（標準の Pbr など）。層の塗り分けと重ね表示を使うときは、標準の Terrain のシェーダーの Material にして、層（SetLayers）と、
    ///        層の重みと重ね表示の絵（SetSurfaceMaps。ゲームが作って渡す）を置く。重みと重ね表示は、WriteLayerWeights と WriteOverlay で書く（変わった所だけが、
    ///        次に描くフレームに GPU へ写る。待たない）。層の値は GPU のバッファに置き（計算の口 GpuCompute で作って写す）、地形 1 つぶんの値は、Material の
    ///        自由欄に書く（絵（SetSurfaceMaps。GPU の側がある物）を置いた地形では、この Component が OnStart と LateUpdate で、描く間だけの値を書き
    ///        （MaterialRuntimeWriter。編集して保存する値は変えない）、絵か Material を外すときと、破棄のときに手放す（0 で描く）。決まりは TerrainLayers.h）。
    ///        Material は地形ごとに分ける（同じ Material を 2 つの地形で使うと、後に書いた方の絵と層で、両方が描かれる。文は出ない）。
    class TerrainComponent final : public Component, public IRenderable {
    public:
        /// @brief 段を下げる距離の既定（m。段 1、段 2、段 3）。
        static constexpr std::array<float, kTerrainLodCount - 1> kDefaultLodDistances{ 48.0f, 96.0f, 192.0f };
        /// @brief 層の高さの混ぜと三平面を切る距離の既定（m）。
        static constexpr float kDefaultLayerDetailDistance = 64.0f;

        TerrainComponent();
        ~TerrainComponent() override;

        /// @brief 欄の表（エンジン化の E1。FW12-ARC-008）: 重ね表示の濃さ、層を細かく貼る距離、濡れ、雪（直したら、すぐ Material の自由欄に書く）、段を下げる距離 3 つ
        ///        （1 つを置くと、前の段は小さく・後ろの段は大きく押して、小さい順を保つ）、影を落とす・受けるの印。資産（高さの格子、Mesh の組、Material、表面の絵、
        ///        層、歩ける範囲の層）と段の上限は表に入れない（OnDebugGui に読むだけの文を出す）。
        static void Describe(TypeBuilder<TerrainComponent>& t);

        /// @brief 地形を置く（高さの格子と、同じ格子から TryCreateTerrainMeshSet で作った Mesh の組）。
        /// @note  どちらかが nullptr か、塊の数が格子と合わなければ Error を出して、地形を外す（描かず、問い合わせに答えない）。
        void SetTerrain(std::shared_ptr<const TerrainHeightField> field, std::shared_ptr<const TerrainMeshSet> meshes);
        /// @brief 地形を外す。
        void ClearTerrain();
        [[nodiscard]] const TerrainHeightField* FindHeightField() const { return m_field.get(); }

        /// @brief 材質（nullptr なら描かない）。層か重ね表示を使うなら、標準の Terrain のシェーダーの Material（ほかのシェーダーは、層と重ね表示を読まない）。
        /// @note  前の Material の自由欄のうち、この地形が最後に書いた欄は手放す（0 で描く。枡の番号を残さない）。前に書いてあったなら、新しい Material にも、その場で書く。
        void SetMaterial(std::shared_ptr<Material> material);

        /// @brief 層の重みと重ね表示の絵（TerrainSurfaceMaps。GraphicsDevice が要るので、ゲームが作って渡す）を置く。nullptr で外す。
        /// @note  地形を置いた後に呼ぶ（SetTerrain と ClearTerrain は外す）。作っていない絵か、絵の大きさが地形の枡の数（x と z）と合わなければ、Error を出して外す。
        ///        前の絵の枡の番号を Material に書いてあったなら、その場で書き直す（外したなら 0 に戻す）。絵を手放す（Destroy する）ときは、先にここで外す。
        void SetSurfaceMaps(std::shared_ptr<TerrainSurfaceMaps> maps);
        [[nodiscard]] TerrainSurfaceMaps* FindSurfaceMaps() const { return m_surfaceMaps.get(); }

        /// @brief 層を置く（0 番から順に、kTerrainMaxLayerCount まで。多ければ、Error を出して何も変えない）。空なら層を外す（Material の PBR の欄で描く）。
        /// @note  描くには、SetSurfaceMaps の絵（重み）も要る。次の LateUpdate（最初は OnStart）で GPU へ渡る（写しが断られたフレームは、渡せるまで前の層で描く）。
        ///        層の絵を読み直して枡の番号が変わったときは、次に描くフレームに渡り直す（Debug の停止の間も。Submit が見る）。
        void SetLayers(std::span<const TerrainLayerDesc> layers);
        /// @brief 層 index を置き換える（置いてある層の番号だけ。外の番号は、アサートで止め、何もしない）。
        void SetLayer(std::uint32_t index, const TerrainLayerDesc& layer);
        [[nodiscard]] std::span<const TerrainLayerDesc> GetLayers() const { return m_layers; }
        /// @brief 層が GPU に届いているか（層を置いてあり、層のバッファと、絵の GPU の側がある。device の無い所では false）。
        [[nodiscard]] bool HasGpuLayers() const;

        /// @brief 層の重みを書く（絵 mapIndex（0 か 1）の四角の範囲。1 枡 1 画素で、R・G・B・A が、絵 0 なら層 0〜3、絵 1 なら層 4〜7 の重み。行 0 は z = 0 の側）。
        /// @return 絵を置いていない、番号か範囲が外、画素の数が合わないときは、Error を出して何も変えずに false
        /// @note  画素ごとに、重みの大きい kTerrainBlendLayerCount 層が混ざる（和は 255 でなくてよい。全部 0 の所は層 0）。前と値が変わった所だけが、
        ///        次に描くフレームに GPU へ写る（大きな範囲は、何フレームかに分かれる）。
        bool WriteLayerWeights(std::uint32_t mapIndex, const TerrainTexelRect& rect, std::span<const TerrainTexel> texels);
        /// @brief 層の重みの四角の範囲を、1 つの値で埋める（返す値と決まりは WriteLayerWeights と同じ）。
        bool FillLayerWeights(std::uint32_t mapIndex, const TerrainTexelRect& rect, TerrainTexel texel);
        /// @brief 重ね表示を書く（RGB が見た目の色、A が濃さ。値を読むための色で、光を受けない。返す値と決まりは WriteLayerWeights と同じ）。
        bool WriteOverlay(const TerrainTexelRect& rect, std::span<const TerrainTexel> texels);
        /// @brief 重ね表示の四角の範囲を、1 つの値で埋める。
        bool FillOverlay(const TerrainTexelRect& rect, TerrainTexel texel);
        /// @brief 重ね表示の全体の濃さ（0〜1。既定 1。0 なら出さない。範囲の外は収め、NaN と無限は 0）。
        void SetOverlayStrength(float strength);
        [[nodiscard]] float GetOverlayStrength() const { return m_overlayStrength; }
        /// @brief 層の高さの混ぜと三平面を切る距離（m。既定 kDefaultLayerDetailDistance。視点からこれより遠い画素は、軽い形で貼る。0 なら切らない。負と NaN と無限は 0）。
        void SetLayerDetailDistance(float distance);
        [[nodiscard]] float GetLayerDetailDistance() const { return m_layerDetailDistance; }
        /// @brief 濡れ（0〜1。既定 0。層を混ぜた表面の色を暗くし、粗さを下げる。範囲の外は収め、NaN と無限は 0）。層を使う地形だけに効く。
        /// @note  ゲームが決める全体の値。濡れの仕組み（wt1）から、Scene の雨（Scene::GetWetness の雨の強さ。雨で濡れきる 30 秒、乾ききる 120 秒）の値も足され、
        ///        描くのは大きい方。さらに、重ねる絵（SetSurfaceMaps）があれば、濡れの絵（しぶき = WetnessSystem::AddWetnessAt と、水面の口より低い水辺の枡。
        ///        乾ききる 120 秒）を画素ごとに足す（大きい方）。次の LateUpdate（最初は OnStart）で効く。重ねる絵を 2 つの地形で分け合うと、乾く分が二重に進む
        ///        （地形ごとに絵を分ける）。水辺は 0.5 秒ごとに全部の枡の水面を問うので、大きな地形と重い水面の口では重くなる。
        void SetWetness(float wetness);
        [[nodiscard]] float GetWetness() const { return m_wetness; }
        /// @brief 雨で濡れた全体の値（0〜1。Scene の雨の強さで上がり、止むと乾く。濡れの仕組みの wt1）。
        [[nodiscard]] float GetRainWetness() const { return m_rainWetness; }
        /// @brief 濡れの絵の、枡 (x, z) の今の濡れ（0〜1。重ねる絵が無いか、外の枡なら 0。テストと Debug 用。濡れの仕組みの wt1）。
        [[nodiscard]] float GetWetnessMapValue(std::uint32_t x, std::uint32_t z) const;
        /// @brief 濡れの絵を 1 フレームぶん進める（乾いた分を進め、水辺を見て、雨の値を進める。LateUpdate が呼ぶ。テスト用に公開）。
        void UpdateWetness(float deltaTime);
        /// @brief 雪の白さ（0〜1。既定 0。上を向いた面ほど白くなり、急な面には積もらない。範囲の外は収め、NaN と無限は 0）。層を使う地形だけに効く。
        void SetSnow(float snow);
        [[nodiscard]] float GetSnow() const { return m_snow; }
        /// @brief 遠景の色むら（9e2n の続きの R3）: 強さ（0〜1。既定 0 = 出さない）と大きさ（m。既定 kDefaultColorVariationSize）。ワールドの xz の値のノイズで、
        ///        層を混ぜた基本色に 1 ± 強さを掛ける（同じ絵の繰り返しを隠す）。範囲の外は収め、NaN と無限は 0（大きさは、0 以下と NaN と無限は今の値のまま）。
        void SetColorVariation(float strength);
        [[nodiscard]] float GetColorVariation() const { return m_colorVariation; }
        void SetColorVariationSize(float size);
        [[nodiscard]] float GetColorVariationSize() const { return m_colorVariationSize; }
        /// @brief 近景の粒（R3）: 強さ（0〜1。既定 0 = 出さない）と大きさ（m。既定 kDefaultGrainSize）。細かい値のノイズの傾きで法線と粗さを少し揺らす。
        ///        「層を細かく貼る距離」より近くだけ（遠くは読まない）。範囲の外は収め、NaN と無限は 0（大きさは、0 以下と NaN と無限は今の値のまま）。
        void SetGrain(float strength);
        [[nodiscard]] float GetGrain() const { return m_grain; }
        void SetGrainSize(float size);
        [[nodiscard]] float GetGrainSize() const { return m_grainSize; }
        /// @brief 遠景の色むらと近景の粒の大きさの既定（m）。
        static constexpr float kDefaultColorVariationSize = 18.0f;
        static constexpr float kDefaultGrainSize = 0.15f;

        /// @brief 段を下げる距離（m。小さい順。そうでなければアサートで止め、置かない）。段を選ぶときは、LOD の品質の偏り（QualitySettings::m_lodBias）を掛けた距離で比べる。
        void SetLodDistances(const std::array<float, kTerrainLodCount - 1>& distances);
        [[nodiscard]] const std::array<float, kTerrainLodCount - 1>& GetLodDistances() const { return m_lodDistances; }

        /// @brief 塊ごとの段の上限（この段より粗い段を描かない。川の溝や崖のように、粗い段で形が崩れる塊に使う。次の LateUpdate から効く）。
        /// @param maxLods 塊の番号の順（chunkZ × x の塊の数 + chunkX）の上限（0〜kTerrainLodCount − 1。大きい値は kTerrainLodCount − 1 に収める）。空なら上限なし
        /// @note  地形を置いた後に呼ぶ（SetTerrain と ClearTerrain は上限を外す）。数が塊の数と合わなければ、Error を出して上限を外す。
        ///        川の塊の上限は ComputeTerrainRiverChunkMaxLods で作れる。
        void SetChunkMaxLods(std::vector<std::uint8_t> maxLods);
        /// @brief 塊ごとの段の上限（置いていなければ空）。
        [[nodiscard]] std::span<const std::uint8_t> GetChunkMaxLods() const { return m_chunkMaxLods; }

        /// @brief 影を落とすか（既定 true。MeshRenderer と同じ印。次のフレームの描画から効く）。
        void SetShadowCastingEnabled(bool isEnabled) { m_isShadowCastingEnabled = isEnabled; }
        [[nodiscard]] bool IsShadowCastingEnabled() const { return m_isShadowCastingEnabled; }
        /// @brief 影を受けるか（既定 true。MeshRenderer と同じ印。次のフレームの描画から効く）。
        void SetShadowReceivingEnabled(bool isEnabled) { m_isShadowReceivingEnabled = isEnabled; }
        [[nodiscard]] bool IsShadowReceivingEnabled() const { return m_isShadowReceivingEnabled; }

        /// @brief ワールドの (x, z) の地面の高さ（ワールドの y）。地形の外か、地形が無ければ std::nullopt。
        [[nodiscard]] std::optional<float> TryGetHeight(const Vector3& worldPosition) const;
        /// @brief ワールドの (x, z) の地面の法線（長さ 1）。地形の外か、地形が無ければ std::nullopt。
        [[nodiscard]] std::optional<Vector3> TryGetNormal(const Vector3& worldPosition) const;
        /// @brief ワールドのレイと地形の一番近い当たり（当たった点はワールド。決まりは TerrainHeightField::TryRaycast と同じ）。
        /// @return 地形が無い、レイが正しくない、当たらない（地形の外を通る、届かない）なら std::nullopt
        [[nodiscard]] std::optional<TerrainRayHit> TryRaycast(const Ray& worldRay, float maxDistance) const;

        /// @brief 歩ける範囲の層（点ごとの値。0 = 歩けない、255 = 歩ける。値を作るのはゲーム）を置く。nullptr で外す。
        /// @note  地形を置いた後に呼ぶ（SetTerrain と ClearTerrain は層を外す）。点の数か枡の大きさが高さの格子と合わなければ、Error を出して層を外す。
        ///        地形の角度と水の深さだけでは止まらない隙間（崖の角、岩の割れ目）をふさぐ、歩く範囲の守りに使う。描画には使わない。
        void SetWalkableLayer(std::shared_ptr<const TerrainValueLayer> layer);
        [[nodiscard]] const TerrainValueLayer* FindWalkableLayer() const { return m_walkableLayer.get(); }
        /// @brief ワールドの (x, z) の歩きやすさ（歩ける範囲の層の値を補った 0〜1。0 = 歩けない、1 = 歩ける。境は 0.5 で切る）。
        /// @return 層を置いていない、地形が無い、地形の外なら std::nullopt
        [[nodiscard]] std::optional<float> TryGetWalkability(const Vector3& worldPosition) const;

        /// @brief 塊 index の今の LOD の段（塊の番号は chunkZ × x の塊の数 + chunkX。地形が無いか、範囲の外なら、アサートで止め、0 を返す）。
        [[nodiscard]] std::uint32_t GetChunkLod(std::uint32_t chunkIndex) const;

        /// @brief 塊ごとに、今の段の Mesh の描画の要求を 1 つずつ積む（地形か材質が無ければ積まない）。層の重みと重ね表示の絵に、まだ GPU へ写していない所が
        ///        あれば、絵も「このフレームに写す物」として積む。
        /// @note  ENGINE_DEBUG_TOOLS のときは、どの塊の要求にも、持ち主（この GameObject）を入れる（Debug の Scene の窓で、地形のどこをクリックしても、
        ///        この GameObject が選ばれ、選んだ物の縁が地形の全体に出る）。
        ///        積む前に、層のバッファの中身（層の絵の枡の番号を含む）が、今の層と違っていれば、写しを頼む（Debug の停止の間は LateUpdate が呼ばれないので、
        ///        層の絵を読み直したときに、古い番号のまま描かないため。変えるのは「GPU に渡した中身の覚え」だけ）。
        void Submit(RenderQueue& queue) const override;

    private:
        /// @brief 最初のフレームの前に、層の値を GPU へ渡す（LateUpdate は、Debug の停止の間は呼ばれないため）。
        void OnStart() override;

        /// @brief 層の値を GPU へ渡してから（SyncSurface。地形を置いていなくても行う）、塊ごとの LOD の段を、描くカメラからの距離で選び直す
        ///        （段の上限があれば、それより粗くしない。動いているカメラが無ければ、どの塊も段 0）。
        void LateUpdate(float deltaTime) override;

        /// @brief Material の自由欄のうち、この地形が最後に書いた欄を手放す（0 で描く。Material は、この Component より長く生きることがある。枡の番号を残さない）。しぶきを聞く口も外す。
        void OnDestroy() override;

        /// @brief しぶきを聞く口を足す・外す（初めて動くときは OnEnable が呼ばれないので OnStart でも足し、Scene を下ろすときは OnDisable が呼ばれないので OnDestroy
        ///        でも外す。濡れの仕組みの wt1）。
        void OnEnable() override;
        void OnDisable() override;
        void RegisterSplashListener();
        void UnregisterSplashListener();

        /// @brief しぶき（WetnessSystem::AddWetnessAt）を、濡れの絵の半径の中の枡に足す（負なら乾かす。濡れの仕組みの wt1）。
        void ApplyWetnessSplash(const Vector3& center, float radius, float amount);

        /// @brief 濡れの絵の、中心から水平の距離で半径の中の枡に、amount × 縁の割合を足す（縁の幅 edgeWidth で 0 へ落ちる。0 なら一様。負なら乾かす）。
        void ApplyWetnessCircle(const Vector3& center, float radius, float edgeWidth, float amount);

        /// @brief 雨の降る場所（WetnessSystem::GetRainAreas）の円の枡を、雨の濡れの速さで濡らす（乾く分も打ち消す。天気の見た目の w1。追加の問 5-1 の A）。
        void ApplyRainAreaWetness(float elapsed);

        /// @brief 水面の口（WetnessSystem::FindWaterHeight）の高さより、枡の真ん中の地面が低い（か、少し上までの）枡を、濡れの絵で濡れきりにする（濡れの仕組みの wt1）。
        void MarkWaterEdgeWetness();

        /// @brief 濡れの絵の全部の画素から、乾いた分の 1（kTerrainWetnessLevelsPerUnit の段）を引き、乾いた分を 1 減らす（濡れの仕組みの wt1）。
        void RebaseWetnessMap();

#if ENGINE_DEBUG_TOOLS
        /// @brief 表に無い物（読むだけ）: 塊の数、段ごとの塊の数、段の上限のある塊の数、歩ける範囲の層があるか、層の数、層が GPU に届いているか
        ///        （地形が無ければ、その文だけ）。直せる値は欄の表（Describe）が出す。
        void OnDebugGui(IDebugGui& gui) override;
#endif

        /// @brief 地形の原点（GameObject のワールドの位置）。
        [[nodiscard]] Vector3 GetOrigin() const;

        /// @brief 層の値を GPU のバッファへ渡し（SyncLayerBuffer）、地形 1 つぶんの値（絵と層のバッファの番号、層の数、重ね表示の濃さ、切る距離）を Material の
        ///        自由欄に書く（描く間だけの値。絵の GPU の側が無ければ書かない。前に書いてあれば、手放して 0 で描く）。
        void SyncSurface();

        /// @brief 層の GPU の値を作り、前に渡した中身と違えば、層のバッファを作るか、中身を写す（計算の口 GpuCompute。層が無ければバッファを手放す）。
        void SyncLayerBuffer();

        /// @brief 今の層の GPU の値（層の無い番号は 0）。
        [[nodiscard]] std::array<TerrainLayerGpuValues, kTerrainMaxLayerCount> MakeLayerGpuValues() const;

        /// @brief 層のバッファがあり、今の層の GPU の値が、渡した中身と違えば、中身の写しを頼む（Submit が呼ぶ。バッファの作成と Material の自由欄は変えない）。
        void RefreshLayerBufferContents() const;

        /// @brief Material の自由欄に地形の値を書いてあれば、手放す（0 で描く。層の数 0 = Material の PBR の欄で描く。編集の値と、ほかの部品が後から書いた欄は変えない）。
        void ClearCustomParameters();

        /// @brief 絵を差し替える（同じ物なら何もしない）。前の絵の番号を Material に書いてあったなら、その場で SyncSurface を呼ぶ。
        void ReplaceSurfaceMaps(std::shared_ptr<TerrainSurfaceMaps> maps);

        /// @brief 重みの絵 mapIndex の CPU の写し（絵を置いていないか、番号が外なら、Error を出して nullptr）。
        [[nodiscard]] TerrainTexelMap* FindWeightMapForWrite(std::uint32_t mapIndex) const;

        /// @brief 重ね表示の絵の CPU の写し（絵を置いていなければ、Error を出して nullptr）。
        [[nodiscard]] TerrainTexelMap* FindOverlayMapForWrite() const;

        std::shared_ptr<const TerrainHeightField> m_field;
        std::shared_ptr<const TerrainMeshSet> m_meshes;
        std::shared_ptr<Material> m_material;
        std::array<float, kTerrainLodCount - 1> m_lodDistances = kDefaultLodDistances;
        std::vector<std::uint8_t> m_chunkLods;    ///< 塊ごとの今の段（LateUpdate が選ぶ）
        std::vector<std::uint8_t> m_chunkMaxLods; ///< 塊ごとの段の上限（空なら上限なし。SetChunkMaxLods）
        std::shared_ptr<const TerrainValueLayer> m_walkableLayer; ///< 歩ける範囲の層（無ければ nullptr。SetWalkableLayer）
        std::shared_ptr<TerrainSurfaceMaps> m_surfaceMaps;        ///< 層の重みと重ね表示の絵（無ければ nullptr。SetSurfaceMaps）
        std::vector<TerrainLayerDesc> m_layers;                   ///< 層（0 番から。空なら層なし。SetLayers）
        std::shared_ptr<GpuBuffer> m_layerBuffer;                 ///< GPU の層のバッファ（TerrainLayerGpuValues が kTerrainMaxLayerCount 個。層が無いか、作れなければ nullptr）
        /// 層のバッファに渡した（か、作れなかったときに渡そうとした）中身と、渡せた層の数（Material の自由欄に書く数）。GPU に渡した物の覚えなので、
        /// const の Submit（RefreshLayerBufferContents）からも直す（CPP-CON-002。外から見える値ではない）
        mutable std::array<TerrainLayerGpuValues, kTerrainMaxLayerCount> m_layerGpuValues{};
        mutable std::uint32_t m_gpuLayerCount = 0;
        float m_overlayStrength = 1.0f;                           ///< 重ね表示の全体の濃さ（0〜1）
        float m_layerDetailDistance = kDefaultLayerDetailDistance; ///< 層の高さの混ぜと三平面を切る距離（m。0 なら切らない）
        float m_wetness = 0.0f;                                    ///< 濡れ（0〜1。ゲームが決める全体の値）
        float m_rainWetness = 0.0f;                                ///< 雨で濡れた全体の値（0〜1。濡れの仕組みの wt1）
        float m_wetnessDryOffset = 0.0f;                           ///< 濡れの絵の乾いた分（0〜1。シェーダーが絵の値から引く。wt1）
        float m_waterCheckElapsed = 0.0f;                          ///< 水辺を最後に見てからの秒（wt1）
        float m_rainAreaElapsed = 0.0f;                            ///< 雨の降る場所の枡を最後に濡らしてからの秒（w1）
        std::uint32_t m_splashListenerId = 0;                      ///< しぶきを聞く口の鍵（WetnessSystem::AddSplashListener。0 なら登録していない。wt1）
        float m_snow = 0.0f;                                       ///< 雪の白さ（0〜1）
        float m_colorVariation = 0.0f;                             ///< 遠景の色むらの強さ（0〜1。R3）
        float m_colorVariationSize = kDefaultColorVariationSize;   ///< 遠景の色むらの大きさ（m。R3）
        float m_grain = 0.0f;                                      ///< 近景の粒の強さ（0〜1。R3）
        float m_grainSize = kDefaultGrainSize;                     ///< 近景の粒の大きさ（m。R3）
        bool m_hasLayerBufferFailed = false;                       ///< 層のバッファを作れなかったか（層の中身が次に変わるまで、作り直さない）
        bool m_hasCustomParameters = false;                        ///< 今の Material の自由欄に、地形の値を書いてあるか（絵を外したら手放すため）
        bool m_isShadowCastingEnabled = true;
        bool m_isShadowReceivingEnabled = true;
        MaterialRuntimeWriter m_materialWriter; ///< 地形の値を描く間だけ書く物（最後に置く: 絵と層のバッファより先に壊れ、OnDestroy が無くても先に手放す）
    };
} // namespace Engine
