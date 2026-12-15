#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "Engine/Graphics/Vegetation/VegetationCulling.h"
#include "Engine/Graphics/Vegetation/VegetationGpuLayout.h"
#include "Engine/Graphics/Vegetation/VegetationInstances.h"
#include "Engine/Graphics/Vegetation/VegetationWind.h"
#include "Engine/Scene/Component.h"
#include "Engine/Scene/IRenderable.h"
#include "Engine/Scene/Reflection/TypeBuilderFwd.h"

namespace Engine {
    class GpuBuffer;
    class Material;
    class Mesh;

    /// @brief 草木の Mesh の型の、1 つの変種の形（LOD の段ごと）。
    struct VegetationMeshVariant final {
        std::array<std::shared_ptr<Mesh>, kVegetationMaxLodCount> m_lodMeshes; ///< 段 0（いちばん細かい形）から。型の LOD の数だけ入れる（残りは見ない）
    };

    /// @brief 草木の Mesh の型の作り方（VegetationComponent::AddMeshType に渡す）。
    struct VegetationMeshTypeDesc final {
        std::vector<VegetationMeshVariant> m_variants;                                          ///< 変種（1 つ以上。インスタンスの変種の番号で選ぶ。変種の数 × LOD の数 は kVegetationMaxGroupCount まで）
        std::uint32_t m_lodCount = 1;                                                           ///< LOD の段の数（1〜kVegetationMaxLodCount。全部の変種で同じ）
        std::array<float, kVegetationMaxLodCount - 1> m_lodDistances = { 20.0f, 40.0f, 80.0f }; ///< 段を下げる距離（m。0 以上で小さい順。使うのは m_lodCount − 1 個）
        float m_maxDistance = 0.0f;                                                             ///< 描く距離（m。カメラから 1 本を包む球までの距離が、これを超えたら描かない。0 以下なら限りなし）
        VegetationThinning m_thinning;                                                          ///< 遠くほど本数を減らす間引き（既定は間引かない。VegetationCulling.h の決まり 3c）
        std::shared_ptr<Material> m_material;                                                   ///< 材質（値とテクスチャを使う。全部の変種と段で同じ）
        bool m_shouldReceiveShadows = true;                                                     ///< 影を受けるか
        bool m_shouldCastShadows = false;                                                       ///< 影を落とすか（既定 false。木の型だけ true にする。b③）
        /// 影の絵に描く形を、本体より何段粗い LOD にするか（0〜kVegetationMaxLodCount − 1。既定 0 = 本体と同じ段。影を落とす型だけに効く。
        /// 段の数 − 1 以上なら、いつもいちばん粗い段。T1 の形 M で、影の絵の重さを下げる）
        std::uint32_t m_shadowLodShift = 0;
        /// 木でない型の、風の曲がりの倍率（0 以上。既定 0 = 揺れない。低木・草の株・シダに 1 前後。根元を動かさず、高さの 2 乗の重みで風下へ曲げる。b③ の風）。
        /// 風の重みの流れを持つ形（CreateVegetationTreeMesh で作った木）の型は使わない（試作の 3 段の風で揺れる）
        float m_windBend = 0.0f;
    };

    /// @brief 草木の型の中身（VegetationComponent が型ごとに持つ）。
    struct VegetationTypeInfo final {
        std::shared_ptr<Mesh> m_mesh;                                    ///< 形（変種 0 の段 0）
        std::shared_ptr<Material> m_material;                            ///< 材質
        std::uint32_t m_variantCount = 1;                                ///< 変種の数（インスタンスの変種の番号は、これより小さい）
        std::uint32_t m_lodCount = 1;                                    ///< LOD の段の数
        std::array<float, kVegetationMaxLodCount - 1> m_lodDistances{}; ///< 段を下げる距離（m）
        float m_maxDistance = 0.0f;                                      ///< 描く距離（m。0 以下なら限りなし）
        VegetationThinning m_thinning;                                   ///< 遠くほど本数を減らす間引き
        float m_boundingRadius = 0.0f;                                   ///< 大きさ 1 の 1 本を、根元を中心に包む球の半径（全部の形の境界の箱から。カリングに使う）
        bool m_shouldReceiveShadows = true;                              ///< 影を受けるか
        bool m_shouldCastShadows = false;                                ///< 影を落とすか（b③）
        std::uint32_t m_shadowLodShift = 0;                              ///< 影の絵に描く形を、本体より何段粗い LOD にするか（T1）
        float m_windBend = 0.0f;                                         ///< 木でない型の風の曲がりの倍率（b③ の風）
        float m_windBendHeight = 0.0f;                                   ///< 曲がりの重みが 1 になる高さ（全部の形の境界の箱の上端のうち、いちばん高い物。m）
        bool m_hasTreeWind = false;                                      ///< 全部の形が風の重みの流れを持つか（木の型。標準の VegetationTree で描く）
    };

    /// @brief 草木（木、低木、草の株、石など、同じ形をたくさん置く物）の型の一覧と、型ごとのインスタンスの表を持ち、GPU でカリングして描く（9 の段の 9e2n の b①・b②）。
    /// @note  1 本ずつ GameObject にしない（roadmap09 の線引き）。インスタンスの位置は、この GameObject のローカルの空間（地形と同じ位置に置けば、地形の高さを
    ///        そのまま使える。描くときは、この GameObject のワールド行列を掛ける）。型は Mesh の型だけ（手続きの木の型は c の段で足す）。
    ///        描き方: 型ごとに GPU のバッファを 3 本（インスタンス、見える列、ExecuteIndirect の引数）持ち、描画の要求（VegetationItem）に載せて積む。
    ///        VegetationPass が、視点ごとに計算シェーダーでカリング（視錐台、描く距離、LOD の段）して描く。CPU は、見える数を知らない。
    ///        バッファは、Game の計算の口（EngineServices::GetGpuCompute）で作る。インスタンスの表を変えると、次の LateUpdate（付けた直後は OnStart）で GPU へ写す:
    ///        - 変わった範囲が 1 フレームの予算（計算の口の予算の残りの半分。16 MiB のリングなら約 65,000 本）に入れば、その範囲だけを写す（待たない）。
    ///        - 空いたフレームなら入る量なのに、ほかの計算の頼みで予算が埋まっているフレームは、次のフレームに回す（8 フレームまで。その間は、前の中身で描く）。
    ///        - 入らないか、数が容量（256 以上の 2 のべき乗）を超えたら、バッファを作り直して全部を写す（GPU を 1 回待つ。読み込みのときや、たまの大きな置き換え用）。
    ///        Debug の停止の間は LateUpdate が呼ばれないので、その間に変えた分は、再生に入ってから写る（描くのは、写し終えた分だけ）。
    ///        草木は、型の印（VegetationMeshTypeDesc::m_shouldCastShadows。既定 false）の立つ型だけ影を落とす（影の束で、段ごとにカリングして深度を描く。
    ///        LOD はメインの視点で選んだ段を、型の m_shadowLodShift だけ粗くした段。b③）。影を受ける。レイの影のフレームでは、影を落とす型だけを影の絵に描き、
    ///        レイの影に重ねる（光の草木の影の距離まで。T1 の形 M）。レイの場面（TLAS）には入らないので、遮蔽（AO）とパストレースには映らない。混ぜて描く材質は、不透明として描く（切り抜きは効く）。
    ///        材質のシェーダーは使わず、草木の標準のシェーダー（PBR の光）で描く。材質の自由な値（Material::SetCustomParameter）の 0〜3 番は、Engine が上書きする。
    ///        風（SetWind・SetWindSpeed）で揺れる: 風の重みの流れを持つ形（CreateVegetationTreeMesh）の型は試作の 3 段の風、ほかは型の曲がりの倍率
    ///        （VegetationMeshTypeDesc::m_windBend。既定 0 = 揺れない）。どちらも流れるノイズで強弱が渡り、影も一緒に揺れる（b③ の風）。
    class VegetationComponent final : public Component, public IRenderable {
    public:
        /// @brief 型の数の最大。
        static constexpr std::uint32_t kMaxTypeCount = 64;

        /// @brief 型の重さに効く値（LOD の段を下げる距離、描く距離、間引き。SetTypeCost で変え、インスペクターでも変えられる）。
        struct TypeCost final {
            std::array<float, kVegetationMaxLodCount - 1> m_lodDistances{}; ///< 段を下げる距離（m。0 以上で小さい順。使うのは型の LOD の数 − 1 個）
            float m_maxDistance = 0.0f;                                      ///< 描く距離（m。0 以下なら限りなし）
            VegetationThinning m_thinning;                                   ///< 間引き
        };

        VegetationComponent();
        ~VegetationComponent() override;

        /// @brief Mesh の型を足す（手続きでない草木や石）。
        /// @return 型の番号（足した順に 0 から）。材質が無い、変種が無い、LOD の数が 1〜kVegetationMaxLodCount の外、変種の数 × LOD の数 が kVegetationMaxGroupCount を
        ///         超える、使う段の形に nullptr がある、段を下げる距離が有限でないか負か小さい順でない、描く距離が NaN、型の数がもう kMaxTypeCount のときは、
        ///         Error を出して std::nullopt
        [[nodiscard]] std::optional<std::uint32_t> AddMeshType(const VegetationMeshTypeDesc& desc);

        /// @brief Mesh の型を足す（変種 1 つ、LOD 1 段、描く距離は限りなし）。
        /// @return 型の番号。mesh か material が nullptr か、型の数がもう kMaxTypeCount なら、Error を出して std::nullopt
        [[nodiscard]] std::optional<std::uint32_t> AddMeshType(std::shared_ptr<Mesh> mesh, std::shared_ptr<Material> material);

        /// @brief 型を全部外す（インスタンスと GPU のバッファも全部消える。次に足す型の番号は 0 から）。
        void ClearTypes();

        [[nodiscard]] std::uint32_t GetTypeCount() const { return static_cast<std::uint32_t>(m_types.size()); }

        /// @brief 型 type の中身（番号が範囲の外なら nullptr）。
        [[nodiscard]] const VegetationTypeInfo* FindType(std::uint32_t type) const;

        /// @brief 型 type の重さに効く値を変える（次の Submit から効く。足したときの値は覚えておき、インスペクターの「足したときの値に戻す」で戻せる）。
        /// @return 型の番号が範囲の外、距離が有限でないか負か小さい順でない、描く距離が NaN、間引きの値が置いてよくない（IsValidVegetationThinning）ときは、
        ///         Error を出して何も変えずに false
        bool SetTypeCost(std::uint32_t type, const TypeCost& cost);

        /// @brief 型 type の今の重さに効く値（番号が範囲の外なら std::nullopt）。
        [[nodiscard]] std::optional<TypeCost> FindTypeCost(std::uint32_t type) const;

        /// @brief 型 type のインスタンスを全部置き換える。
        /// @return 型の番号が範囲の外、数が VegetationInstanceTable::kMaxInstances を超える、置いてよくない 1 本（IsValidVegetationInstance）か、
        ///         変種の番号が型の変種の数以上の 1 本があるときは、Error を出して何も変えずに false
        bool SetInstances(std::uint32_t type, std::span<const VegetationInstance> instances);

        /// @brief 型 type の first 番から、instances の数だけを書き換える。
        /// @return 型の番号か範囲が外、置いてよくない 1 本か、変種の番号が型の変種の数以上の 1 本があるときは、Error を出して何も変えずに false
        bool WriteInstances(std::uint32_t type, std::uint32_t first, std::span<const VegetationInstance> instances);

        /// @brief 型 type の数を変える（増えた分は大きさ 0 = 描かない 1 本で埋める。減らすと後ろを捨てる）。
        /// @return 型の番号が範囲の外か、数が VegetationInstanceTable::kMaxInstances を超えるときは、Error を出して何も変えずに false
        bool SetInstanceCount(std::uint32_t type, std::uint32_t count);

        /// @brief 型 type のインスタンス（番号が範囲の外なら、アサートで止め、空を返す）。
        /// @note  列の場所は SetInstances と SetInstanceCount で変わる（覚えて持ち続けない）。
        [[nodiscard]] std::span<const VegetationInstance> GetInstances(std::uint32_t type) const;

        /// @brief 型 type のインスタンスの数（番号が範囲の外なら、アサートで止め、0 を返す）。
        [[nodiscard]] std::uint32_t GetInstanceCount(std::uint32_t type) const;

        /// @brief 全部の型のインスタンスの数の合計。
        [[nodiscard]] std::uint64_t GetTotalInstanceCount() const;

        /// @brief 型 type に、まだ GPU へ写していない変わった範囲があるか（番号が範囲の外なら false）。
        [[nodiscard]] bool HasDirtyRanges(std::uint32_t type) const;

        /// @brief 型 type の、GPU に写してある 1 本の数（描くのは、この数まで。まだ写していなければ 0。番号が範囲の外なら、アサートで止め、0 を返す）。
        [[nodiscard]] std::uint32_t GetGpuInstanceCount(std::uint32_t type) const;

        /// @brief 風を置く（全部の型に効く。b③ の風。天気の持ち主（R）が来るまでは、ゲームが直に置く）。
        /// @param direction 吹いていく向き（この GameObject のローカルの xz。長さは問わない。長さが 0 か有限でなければ、前の向きのまま）
        /// @param strength  強さ（0 で止まる。試作の 0〜1 の値。負と NaN は 0）
        void SetWind(const Vector2& direction, float strength);

        /// @brief 風の波（流れるノイズ）が渡る速さを置く（m/秒。負と NaN は 0。0 なら波は止まり、揺れは続く）。
        void SetWindSpeed(float metersPerSecond);

        /// @brief 今の風の値（向きは長さ 1）。
        [[nodiscard]] const VegetationWindSettings& GetWind() const { return m_wind; }

        /// @brief 欄の表（風の向き・強さ・速さ。インスペクターとコードとしてコピーと保存。型と 1 本の表は OnDebugGui。FW12-ARC-008・DBG-003）。
        static void Describe(TypeBuilder<VegetationComponent>& t);

        /// @brief GPU に写し終えた型ごとに、描画の要求（VegetationItem）を 1 つずつ積む（1 本も写していない型は積まない）。
        void Submit(RenderQueue& queue) const override;

    private:
        /// @brief 付けた後の最初の更新の前に、インスタンスの表を GPU へ写す（Debug の停止の間でも、置いてある草木が描かれるように）。
        void OnStart() override;

        /// @brief このフレームに変わったインスタンスの表を、GPU へ写す。
        void LateUpdate(float deltaTime) override;

        /// @brief GPU のバッファを手放す。
        void OnDestroy() override;

#if ENGINE_DEBUG_TOOLS
        /// @brief 型の数、インスタンスの数の合計、GPU に写してある数の合計、GPU のバッファの大きさの合計をデバッグの窓に出し、型ごとの重さに効く値
        ///        （LOD の距離、描く距離、間引き）を変えられるようにする（変えた値は保存しない。Scene がコードで置く値が既定）。
        void OnDebugGui(IDebugGui& gui) override;
#endif

        /// @brief 型と、そのインスタンスの表と、GPU のバッファ。
        struct TypeEntry final {
            VegetationTypeInfo m_info;
            TypeCost m_initialCost;                             ///< 足したときの重さに効く値（インスペクターの「足したときの値に戻す」の行き先）
            std::vector<std::shared_ptr<Mesh>> m_groupMeshes;   ///< 群（変種 × LOD の数 + LOD）ごとの形（持ち主）
            std::vector<const Mesh*> m_groupMeshPointers;       ///< 同じ並びの借用（描画の要求に渡す列）
            VegetationInstanceTable m_instances;                ///< CPU の写し
            std::shared_ptr<GpuBuffer> m_gpuInstances;          ///< インスタンスのバッファ（要素の数は m_gpuCapacity）
            std::shared_ptr<GpuBuffer> m_gpuVisibleInstances;   ///< 見える列（要素の数は m_gpuCapacity × 群の数）
            std::shared_ptr<GpuBuffer> m_gpuDrawArguments;      ///< ExecuteIndirect の引数（群ごとに 20 バイト）
            std::shared_ptr<GpuBuffer> m_gpuDrawArgumentsTemplate; ///< 引数のひな形（群ごとに「形のインデックスの数、描く数 0」。作ったときの中身のまま）
            std::uint32_t m_gpuCapacity = 0;                    ///< GPU のバッファの容量（1 本の数。バッファが無ければ 0）
            std::uint32_t m_gpuCount = 0;                       ///< GPU に写してある 1 本の数（描く数）
            std::uint32_t m_deferredFrameCount = 0;             ///< 予算が埋まっていて、写しを次のフレームに回した回数（続けて）
            bool m_hasGpuCreationFailed = false;                ///< バッファを作れなかったか（次に表が変わるまで、作り直さない。毎フレーム Error を出さないため）
        };

        /// @brief 型 type の入れ物（番号が範囲の外なら、Error を出して nullptr）。
        [[nodiscard]] TypeEntry* FindEntryOrLogError(std::uint32_t type);

        /// @brief 全部の型の、変わったインスタンスを GPU へ写す（クラスの注の決まり）。計算の口が初期化されていなければ（device の無い試し）、何もしない。
        void SyncGpuBuffers();

        /// @brief entry の GPU のバッファを、今の数が入る容量で作り直し、インスタンスを全部写す。
        /// @return 作れなければ false（Error は GpuBuffer が出す。バッファは無しになる）
        [[nodiscard]] bool RecreateGpuBuffers(TypeEntry& entry);

        std::vector<TypeEntry> m_types; ///< 型の番号の順
        VegetationWindSettings m_wind;  ///< 風（b③ の風）
        Vector2 m_windFlow;             ///< 流れるノイズのずらし（m。LateUpdate が進める）
    };
} // namespace Engine
