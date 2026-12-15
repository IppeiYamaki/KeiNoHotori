#pragma once

#include <cstdint>
#include <memory>
#include <span>

#include <d3d12.h>

#include "Engine/Graphics/ConstantBuffer.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Render/SkinnedDrawBindings.h"

namespace Engine {
    class PipelineStateCache;
    class RenderSystem;
    class RenderTarget;
    class Shader;
    class Texture;
    struct RenderContext;
    struct RenderItem;

    /// @brief 影の絵の枠ごとの描く先（ShadowItemDrawer::Draw に渡す。9 の段の 9e5b の b①）。
    /// @note  どの並びも枠の数（m_tileCount）だけ使う。枠の行列の定数は、呼ぶ側がこのフレームのこの視点の分を書き終えた物（置くだけにする）。
    struct ShadowItemTiles final {
        std::uint32_t m_tileCount = 0;                                     ///< 枠の数（1〜32）
        std::span<const D3D12_VIEWPORT> m_viewports;                       ///< 枠（影の絵のアトラスの中の矩形）
        std::span<const D3D12_RECT> m_scissors;                            ///< 枠のシザー（枠と同じ矩形）
        std::span<const ConstantBuffer<ShadowCasterCB>> m_casterConstants; ///< 枠の行列の定数（b5。kRootParameterShadowCasterCB に Bind で置く）
        std::span<const std::span<const std::uint8_t>> m_casterObjects;    ///< 枠ごとの、枠の箱に入る物の印（IsObjectVisible で読む。空なら全部入る）
    };

    /// @brief 物の表の要求のうち、影を落とす物を、影の絵の枠ごとに光から見た深度で描く部品（ShadowPass から分けた。9e5b の b①）。
    /// @note  平行光源の段の影（ShadowPass）と、点の光とスポットの影が、同じ描き方を使うために分けた。描く先（影の絵）を置き、深度を消し、
    ///        終わった後に読む状態へ遷移させるのは、呼ぶ側。ここは PSO と Mesh と Material と骨の行を置いて描くだけ。
    ///        ピクセルシェーダーは切り抜きの Material の物だけに置き（アルファで穴を開ける）、ほかの物は PS を置かない PSO で深度だけを描く。
    ///        物を外、枠を内に回す（物ごとに、PSO、Mesh、Material、骨の行を 1 回だけ置き、枠ごとには Viewport とシザーと b5 の番地だけを替える）。
    ///        同じ Mesh のサブメッシュと Material の、スキンでない、影を落とす要求が、物の番号が続いて並ぶ間は 1 つのまとめにし、枠ごとに、その枠の箱に入る
    ///        要求が続く範囲を、頭の物の番号を置いた 1 回の描画にする（自動のインスタンス化。DOD-2a の ②）。
    ///        骨でスキンする物は、Shadow のスキンの版で描く。版が無ければ、休みの姿勢の影にならないように、その要求は描かない（FW11 と同じ）。
    ///        メッシュシェーダーの道（DOD-2 の ⑩b）が働く時は、載せられる組（スキン・モーフ・LOD の替わり目でない、塊のある Mesh）を ShadowAS と ShadowMS で、
    ///        枠ごとに DispatchMesh(塊の組の数, インスタンスの数, 1) で描く（AS が塊を枠の箱で選ぶ。PSO は深度だけの物と切り抜きの物の 2 つ）。
    ///        影の束（ワーカーのスレッド）で呼ぶ。持ち物（定数の書き先とスキンの覚え）を書き換えるので、1 つの部品を 2 つのスレッドから同時に呼ばない。
    class ShadowItemDrawer final {
    public:
        ShadowItemDrawer() = default;
        ~ShadowItemDrawer() { Finalize(); }
        ShadowItemDrawer(const ShadowItemDrawer&) = delete;
        ShadowItemDrawer& operator=(const ShadowItemDrawer&) = delete;

        /// @brief 標準の Shadow シェーダーと PSO の表と白を、RenderSystem から借り、よく使う PSO を作っておく（最初のフレームの遅れを避ける）。
        /// @param target 描く先の影の絵（形式とサンプルの数だけを見る。覚えない）。
        /// @return 借りられて PSO を作れたら true（Error はここか PipelineStateCache が出す）。
        [[nodiscard]] bool Initialize(RenderSystem& renderSystem, const RenderTarget& target);
        void Finalize();

        /// @brief 不透明の列の、影を落とす要求を、枠ごとに描く。描く先と深度は、呼ぶ前に置いて消しておく。
        /// @return リングか物の表が溢れず、全部の要求を描けたら true（溢れたら、そこから後は描かずに false。Error は UploadRing が出す）。
        [[nodiscard]] bool Draw(RenderContext& context, std::span<const RenderItem> items, const ShadowItemTiles& tiles);

    private:
        /// @brief まとめた組を、メッシュシェーダーの道で描けるか（道の選び、GPU とコマンドリスト、Shadow の AS と MS の版、塊、どの要求も載せられる物か）。
        [[nodiscard]] bool CanDrawWithMeshShader(const RenderContext& context, std::span<const RenderItem> run) const;

        ConstantBuffer<MaterialCB> m_materialConstants; ///< 切り抜きの Material の基本色と境目（b2。切り抜きの物だけ書く）
        SkinnedDrawBindings m_skinBindings;             ///< スキンの要求のスロット 2・3 と b4（この部品で置いた物の覚え）
        ConstantBuffer<MeshletCB> m_meshletConstants;   ///< b10（メッシュシェーダーの道の組ごとに書いて置く。DOD-2 の ⑩b）
        const RenderSystem* m_renderSystem = nullptr;   ///< 借用（メッシュシェーダーの道の選びを Draw ごとに読む）
        std::shared_ptr<Shader> m_shader;               ///< 標準の Shadow シェーダー（RenderSystem と共有する）
        PipelineStateCache* m_pipelineStates = nullptr; ///< 借用（RenderSystem が持ち、パスより後に手放す）
        const Texture* m_whiteTexture = nullptr;        ///< 借用（基本色のテクスチャの無い、切り抜きの Material に置く白）
    };
} // namespace Engine
