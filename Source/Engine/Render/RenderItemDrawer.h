#pragma once

#include <array>
#include <span>

#include "Engine/Graphics/ConstantBuffer.h"
#include "Engine/Graphics/PipelineStateCache.h"
#include "Engine/Render/IRenderPass.h"
#include "Engine/Render/RenderItem.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Render/SkinnedDrawBindings.h"

namespace Engine {
    class GraphicsDevice;
    class OcclusionCulling;
    class RenderSystem;
    class Shader;
    class Texture;

    /// @brief RenderItem の並びを、並べた順に描く部品（パスではなく、パスが持つ。OpaquePass と TransparentPass が 1 つずつ持つ）。
    /// @note  D3D11 の描く部品は、Material が変わるたびにシェーダー・ラスタライザー・MaterialCB・テクスチャ（t0〜t2）を置き直し、終わりに既定へ戻していた。D3D12 では、
    ///        Material の描き方（シェーダー、両面か）とパスが決める深度とブレンドから PSO の鍵を作って PSO を置き（戻す物は無い）、MaterialCB（b2）を
    ///        UploadRing に書いてルート CBV に置き、物の番号（b1 のルート定数。ワールド行列と影を受ける印は、RenderSystem が書いた物の表からシェーダーが読む。
    ///        DOD-1 の ③）を置く。並べ替えてあるので、同じ PSO・Material・Mesh が続く間は置き直さない。
    ///        Material が変わるたびに、テクスチャの番号 0〜3 と 9〜11（基本色、トゥーン、スフィア、法線マップ、金属と粗さ、遮蔽、発光。3 と 9〜11 は 9e1b）に
    ///        Texture の枡の番号を置く（無い物と中身の無い物は RenderSystem の 1×1 の白）。D3D11 の「描き終わりに nullptr を置いて外す」は無い（番号は次の Material が置き直し、
    ///        枡は Texture::Destroy が遅延して返す）。
    ///        スキンの要求（RenderItem::m_skinRows が空でない）は、Material のシェーダーのスキンの版で描く（PSO の鍵の m_isSkinned。スロット 2・3 と b4 は
    ///        SkinnedDrawBindings で置く）。スキンの版の無いシェーダーなら、スキンせずに描き、この部品ごとに Warn を 1 回出す（FW11 と同じ）。
    ///        同じ Mesh のサブメッシュと Material の、スキンでない要求が、見えていて物の番号が続いて並ぶ間は、頭の要求の番号を置いて 1 回の DrawIndexedInstanced に
    ///        まとめる（自動のインスタンス化。DOD-2a の ②。CountInstanceRun。シェーダーが b1 の番号に SV_InstanceID を足す）。まとめるのは Material の標準の
    ///        シェーダー（Lit・Toon・Unlit・Pbr・MToon）の要求だけ（Game のシェーダーは、インスタンスの番号を物の番号に足さないことがあるので、1 つずつ描く）。
    ///        LOD の段の替わり目の帯の中の、割合の小さい方の段の要求（RenderItem::m_isLodFadeSecondary）は、ディザで分けて描ける標準の Lit・Toon・Pbr・MToon のときだけ描く
    ///        （ほかのシェーダーは、割合の大きい方の段だけを描き、替わり目でポップする。DOD-2a の ④）。
    ///        描く先の形式は、RenderContext の今の描く先（GetTargetColorFormat / GetTargetDepthFormat）から取る。
    class RenderItemDrawer final {
    public:
        RenderItemDrawer() = default;
        ~RenderItemDrawer(); ///< Finalize を呼ぶ（CPP-OWN-004）
        RenderItemDrawer(const RenderItemDrawer&) = delete;
        RenderItemDrawer& operator=(const RenderItemDrawer&) = delete;

        /// @brief PSO の表と、テクスチャの無い Material に置く 1×1 の白と、まとめてよい Material の標準のシェーダーを借りる。
        /// @param device       デバイス（借用。今は使わない。資源を持たないので、リングは Draw で RenderContext から借りる）
        /// @param renderSystem PSO の表の持ち主（RenderSystem はパスを終えてから手放す）
        /// @return 成功したら true
        [[nodiscard]] bool Initialize(GraphicsDevice& device, RenderSystem& renderSystem);

        /// @brief 借りた物を忘れる。何度呼んでもよい。
        void Finalize();

        /// @brief 並びを順に描く（CPP-VOC-006）。
        /// @param context      このフレームの描画に使う借用の束
        /// @param items        描く要求（RenderQueue::Sort で並べ替え済み）
        /// @param depthStencil パスの深度の種類（不透明は ReadWrite、透明は ReadOnly）
        /// @param blend        パスのブレンドの種類（不透明は Opaque、透明は AlphaBlend）
        /// @note  リングが溢れたら、その要求から後は描かずに戻る（Error は UploadRing が 1 フレームに 1 回出す）。PSO を作れない要求は飛ばす（Error は
        ///        PipelineStateCache が鍵ごとに 1 回出す）。
        /// @param occlusion    遮蔽のカリング（DOD-2 の ⑧'。nullptr でなければ、載せられる組（OcclusionCulling::TryAddRun）は描かずに渡し、パスが後で 2 段に描く）
        void Draw(RenderContext& context, std::span<const RenderItem> items, DepthStencilStateType depthStencil, BlendStateType blend, OcclusionCulling* occlusion = nullptr);

        /// @brief 間接の描画の 1 組（DrawIndirect に渡す）。
        struct IndirectDraw final {
            const RenderItem* m_item = nullptr;  ///< 組の頭の要求（状態を置く）
            std::uint64_t m_argumentOffset = 0;  ///< 命令のバッファの中の、組の命令の頭（バイト）
            std::uint32_t m_maxCommandCount = 0; ///< 組の命令の数の上限
            std::uint64_t m_countOffset = 0;     ///< 数のバッファの中の、組の数（バイト）
        };

        /// @brief 組ごとに、頭の要求の状態（PSO、Material、Mesh、物の番号）を置き、ExecuteIndirect で描く（DOD-2 の ⑧'。命令は b1 の物の番号と
        ///        DrawIndexedInstanced の引数）。状態は Draw と同じく組の間で覚え、変わった物だけを置き直す。
        /// @note  PSO を作れない組は飛ばし、リングが溢れたら、その組から後は描かない（Draw と同じ）。
        void DrawIndirect(RenderContext& context, std::span<const IndirectDraw> draws, DepthStencilStateType depthStencil, BlendStateType blend,
            ID3D12CommandSignature* commandSignature, ID3D12Resource* arguments, ID3D12Resource* counts);

        /// @brief MS の道の組を、遮蔽の 2 段目として描く（DOD-2 の ⑪。OcclusionCulling が 1 段目で覚えた組。AS が occlusionOffset の試しの値を読む）。
        /// @note  状態は Draw と同じく組の間で覚える。リングが溢れたら、その組から後は描かない。
        void DrawMeshShaderRuns(RenderContext& context, std::span<const std::span<const RenderItem>> runs, DepthStencilStateType depthStencil, BlendStateType blend,
            std::uint32_t occlusionOffset);

        /// @brief 自動のインスタンス化でまとめてよい（遮蔽のカリングにも載せてよい）Material のシェーダーか。
        [[nodiscard]] bool IsInstancingShader(const Shader& shader) const;

    private:
        /// @brief 置いた状態（同じ物が続く間は置き直さない）。
        struct BoundState {
            ID3D12PipelineState* m_pipelineState = nullptr;
            const Material* m_material = nullptr;
            const Mesh* m_mesh = nullptr;
            bool m_isMeshSkinned = false; ///< m_mesh を、スロット 2 の重みと一緒に置いたか
        };
        /// @brief BindItem の結果。
        enum class BindResult : std::uint8_t {
            Bound, ///< 置けた（描いてよい）
            Skip,  ///< この要求は描かない（PSO を作れない）
            Stop,  ///< リングが溢れた（この要求から後は描かない）
        };
        /// @brief run（まとめた要求。頭が run[0]）を、メッシュシェーダーの道（DOD-2 の ⑩）で描けるか。不透明のパスで、Initialize で選んだ道が on、
        ///        GPU にメッシュシェーダーがあり、シェーダーに増幅シェーダーとメッシュシェーダーの版があり、Mesh に塊があり、どの要求もスキン・モーフで
        ///        無い物（IsMeshShaderPathItem。LOD の替わり目の帯の中の物も載る。⑩c）。
        [[nodiscard]] bool CanDrawWithMeshShader(const RenderContext& context, std::span<const RenderItem> run, BlendStateType blend) const;
        /// @brief run をメッシュシェーダーの道で描く（PSO と Material は BindItem で置き、b10 に塊の範囲と試しを書き、DispatchMesh(ceil(塊 / 32), インスタンスの数, 1)）。
        /// @param occlusionOffset 遮蔽の試しの値（MeshletOcclusionGpu）のリングの位置（kMeshletNoBuffer なら遮蔽で試さない。DOD-2 の ⑪）
        /// @param debugOffset     Debug の塊（MeshletDebugGpu。数え札と止めた視点）のリングの位置（kMeshletNoBuffer なら数えない。DOD-2 の ⑫b）
        [[nodiscard]] BindResult DrawWithMeshShader(RenderContext& context, PipelineStateKey& key, BoundState& bound, std::span<const RenderItem> run, BlendStateType blend,
            std::uint32_t occlusionOffset, std::uint32_t debugOffset);

        /// @brief パスで決まる欄を入れた PSO の鍵を作る。
        [[nodiscard]] static PipelineStateKey MakePassKey(const RenderContext& context, DepthStencilStateType depthStencil, BlendStateType blend);
        /// @brief item の PSO と Material と Mesh とスキンの値を置く（物の番号は置かない）。
        [[nodiscard]] BindResult BindItem(RenderContext& context, PipelineStateKey& key, BoundState& bound, const RenderItem& item, BlendStateType blend);

        PipelineStateCache* m_pipelineStates = nullptr; ///< 借用（RenderSystem が持ち、パスより後に手放す）
        const RenderSystem* m_renderSystem = nullptr;   ///< 借用（メッシュシェーダーの道の選びを Draw ごとに読む。DOD-2 の ⑩）
        const Texture* m_whiteTexture = nullptr;        ///< 借用（テクスチャの無い Material の番号 0〜3 と 9〜11 に置く 1×1 の白。同じ）
        /// 自動のインスタンス化でまとめてよい Material のシェーダー（標準の Lit・Toon・Unlit・Pbr・MToon。借用。RenderSystem が持つ。Debug の読み直しは同じ Shader の
        /// 中身を差し替えるので、指す先は変わらない）
        std::array<const Shader*, 5> m_instancingShaders{};
        /// LOD の段の替わり目を、画素ごとのディザで分けて描ける Material のシェーダー（標準の Lit・Toon・Pbr・MToon。ピクセルシェーダーの入口が LodDither.hlsli を呼ぶ。
        /// ほかのシェーダーの要求は、替わり目の帯の中の割合の小さい方の段を描かない。借用。DOD-2a の ④）
        std::array<const Shader*, 4> m_ditherShaders{};
        ConstantBuffer<MaterialCB> m_materialConstants; ///< b2（Material が変わるたびにリングに書いて置く。資源は持たない）
        ConstantBuffer<MeshletCB> m_meshletConstants;   ///< b10（メッシュシェーダーの道の組ごとに書いて置く。DOD-2 の ⑩）
        SkinnedDrawBindings m_skinBindings;             ///< スキンの要求のスロット 2・3 と b4（資源は持たない）
        bool m_hasWarnedNoSkinnedVariant = false;       ///< スキンの版の無いシェーダーの Warn を出したか（この部品ごとに 1 回）
    };
} // namespace Engine
