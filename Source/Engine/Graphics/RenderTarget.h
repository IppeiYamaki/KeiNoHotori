#pragma once

#include <array>
#include <cstdint>
#include <string>

#include <d3d12.h>

#include "Engine/Graphics/DescriptorAllocator.h"
#include "Engine/Graphics/GpuDescriptorHeap.h"
#include "Engine/Graphics/ResourceStateTracker.h"

namespace Engine {
    class GraphicsDevice;

    /// @brief RenderTarget の色の形式。
    enum class RenderTargetColorFormat : std::uint8_t {
        None,        ///< 色を持たない（影のような、深度だけの的）
        Rgba8Unorm,  ///< R8G8B8A8_UNORM（裏のバッファと同じ。PostEffectPass の FXAA の中間の的）
        Rgba16Float, ///< R16G16B16A16_FLOAT（1 を超える値と負の値を残す。ポストエフェクトの場面の的とブルームの段）
        Rg16Float,   ///< R16G16_FLOAT（2 つの値。モーションベクトルの的。TAA の t1）
        R32Uint,     ///< R32_UINT（32 ビットの番号。Debug の Scene の窓の物の番号の的と、選んだ物の印の的。表示用の SRV は作れない。レーン E）
    };

    /// @brief RenderTarget の深度の形式（どちらも、シェーダーから深度を読める SRV を持つ）。
    enum class RenderTargetDepthFormat : std::uint8_t {
        None,            ///< 深度を持たない
        Depth24Stencil8, ///< 資源は R24G8_TYPELESS、DSV は D24_UNORM_S8_UINT、SRV は R24_UNORM_X8_TYPELESS（裏のバッファの深度と同じ精度）
        Depth32Float,    ///< 資源は R32_TYPELESS、DSV は D32_FLOAT、SRV は R32_FLOAT（影）
    };

    /// @brief RenderTarget の大きさと形式と、色を消す色。
    struct RenderTargetDesc {
        std::uint32_t m_width = 0;  ///< 1〜16384
        std::uint32_t m_height = 0; ///< 1〜16384
        RenderTargetColorFormat m_colorFormat = RenderTargetColorFormat::Rgba8Unorm;
        RenderTargetDepthFormat m_depthFormat = RenderTargetDepthFormat::Depth24Stencil8;
        std::array<float, 4> m_clearColor = { 0.0f, 0.0f, 0.0f, 0.0f }; ///< 色を消す色（色の資源の最適な消す値。Clear はこの色で消す。消さない的（全部を描き直す段）は既定のまま）
        bool m_hasDisplayView = false;                                  ///< 色の表示用の SRV（A を 1 に固定）も作るか（ImGui::Image で出す的。8c-1。多重サンプルの的では作れない）
        std::uint32_t m_sampleCount = 1;                                ///< 1 画素のサンプルの数（1、2、4、8。2 以上なら多重サンプル（MSAA）の的。GPU が色と深度の形式でこの数を扱えなければ作らない。9aa）
    };

    /// @brief 裏のバッファの代わりに描く先（色の RTV と SRV、深度の DSV と SRV の組。色と深度は、それぞれ無くてもよい）。
    /// @note  画面の大きさを知らない。画面に合わせる的は、持ち主（パス）が IRenderPass::OnResize で Resize を呼ぶ。
    ///        D3D11 では資源と 4 つのビュー（COM オブジェクト）を持った。D3D12 では、RTV と DSV は GraphicsDevice の CPU だけのヒープ（DescriptorAllocator）の枡、
    ///        SRV はシェーダーから見えるヒープ（GpuDescriptorHeap）の枡になる。RTV と DSV の枡は OMSetRenderTargets と Clear*View の記録の時に読まれるので、
    ///        Resize では同じ枡に書き直す。SRV の枡は GPU が実行の時に読むので、Resize と Destroy では FreeDescriptorLater で返して借り直す。
    ///        資源の状態は TrackedResource で持つ（色は RENDER_TARGET、深度は DEPTH_WRITE で作る）。描く前と読む前の遷移は、ResourceStateTracker で張る
    ///        （RenderContext::BindTarget が描く状態へ遷移させてから置く。読む側は、パスが PIXEL_SHADER_RESOURCE へ遷移させる）。休む状態は決めない
    ///        （道によって違い、使わなかった的は作った時の描く状態のまま残る）。読む側は状態を仮定せず、表に置く前にいつも Tracker で PIXEL_SHADER_RESOURCE へ遷移させる。
    ///        色の資源には最適な消す値（pOptimizedClearValue）として desc の m_clearColor を、深度の資源には 1 とステンシル 0 を付ける（付けずに消すと、
    ///        デバッグレイヤーが消すたびに #820（値を渡していないので遅い）の WARNING を出す。付けた値と違う色で消しても #820）。消す色が変わる的
    ///        （カメラの消す色で消す場面の的）は、持ち主が色の変わったときに Create で作り直す。複数の色の的（MRT）は持たない。
    ///        desc の m_hasDisplayView なら、色の表示用の SRV（A を 1 に固定。ImGui の窓に出す的。8c-1 の最後の的）も別の枡に作る。
    ///        desc の m_sampleCount が 2 以上なら、多重サンプル（MSAA）の的にする（色と深度の資源の SampleDesc.Count をその数にし、RTV と DSV と SRV は TEXTURE2DMS。
    ///        シェーダーは Texture2DMS で読む。9aa）。描く PSO の鍵のサンプル数（PipelineStateKey::m_sampleCount）も同じ数にする（RenderContext::GetTargetSampleCount）。
    ///        GPU が形式とその数を扱えるかは GraphicsDevice::IsMultisampleSupported で確かめ、扱えなければ Error で作らない。
    class RenderTarget final {
    public:
        RenderTarget() = default;
        ~RenderTarget(); ///< Destroy を呼ぶ（CPP-OWN-004）
        RenderTarget(const RenderTarget&) = delete;
        RenderTarget& operator=(const RenderTarget&) = delete;

        /// @brief 的を作る。作成済みなら作り直す。
        /// @param device デバイス（借用。Destroy で遅延解放に渡すために覚える）
        /// @param desc   大きさ（1〜16384）と形式（色と深度の両方を None にはできない）
        /// @param name   資源の名前の頭（SetName。色は <name>Color、深度は <name>Depth。Resize でも同じ名前を付ける）
        /// @return 成功したら true（失敗は Error を出し、作ったものを片付けて false。作成済みの物も手放している。CPP-ERR-003）
        [[nodiscard]] bool Create(GraphicsDevice& device, const RenderTargetDesc& desc, const wchar_t* name);

        /// @brief 形式はそのままで、大きさだけを変えて作り直す。同じ大きさなら何もせず true。
        /// @return 成功したら true。失敗したら Create と同じく手放している（やり直すときは Create を呼ぶ）
        /// @note  古い資源は遅延解放の列へ、古い SRV の枡は返す予約へ渡し（GPU がまだ前のフレームで読んでいるかもしれない）、SRV の枡は借り直す。RTV と DSV の
        ///        枡は同じ枡に書き直す（フレームの外で呼ぶので、もう読まれない）。作っていないとき（Create の前、Create か Resize の失敗の後、Destroy の後）に
        ///        呼ぶのはアサート（作る形式を知らないため。Release では false）。失敗した的は、持ち主が IsCreated を見て Create で作り直す。
        [[nodiscard]] bool Resize(GraphicsDevice& device, std::uint32_t width, std::uint32_t height);

        /// @brief 資源を遅延解放の列へ、SRV の枡を返す予約へ渡し、RTV と DSV の枡を返す。何度呼んでもよい。
        void Destroy();

        /// @brief 色の RTV（無ければ 0 枚）と深度の DSV（無ければ無し）を描く先に置き、Viewport とシザーを的の大きさにする。消さない。遷移させない。
        /// @note  ふつうは RenderContext::BindTarget から呼ぶ（描く状態への遷移と、ためたバリアを出してから置く）。D3D12 ではシザーのテストがいつも有効で、
        ///        Viewport を替えてもシザーは替わらないので、両方を置く。作っていないときに呼ぶのはアサート（Release では何もしない）。
        void Bind(ID3D12GraphicsCommandList* commandList) const;

        /// @brief 色の RTV だけを描く先に置き（DSV は置かない）、Viewport とシザーを的の大きさにする。消さない。遷移させない（9e2w の a⑤。同じ的の深度を読みながら色に描く段）。
        /// @note  ふつうは RenderContext::BindTargetColorOnly から呼ぶ。色を持たない的と、作っていないときに呼ぶのはアサート（Release では何もしない）。
        void BindColorOnly(ID3D12GraphicsCommandList* commandList) const;

        /// @brief 色（持っていれば desc の m_clearColor で）と深度（持っていれば 1.0 で。ステンシルを持つ形式はステンシルも 0 で）を消す。
        /// @note  色は RENDER_TARGET、深度は DEPTH_WRITE の状態で呼ぶ（RenderContext::BindTarget の後）。作っていないときに呼ぶのはアサート（Release では何もしない）。
        ///        消す色は作ったときの最適な消す値と同じにする（違う色で消すと #820 が出るので、色を受ける口は持たない）。
        void Clear(ID3D12GraphicsCommandList* commandList) const;

        /// @brief 色と深度の資源と状態（ResourceStateTracker::Transition に渡す。持っていないか、作っていなければ資源は nullptr）。
        [[nodiscard]] TrackedResource& GetColor() { return m_color; }
        [[nodiscard]] TrackedResource& GetDepth() { return m_depth; }

        /// @brief 色と深度の SRV の枡の番号（b9 のテクスチャの番号のルート定数に置く）。持っていないか、作っていなければ値に意味は無い。Resize で変わるので、覚えずに毎回引く。
        /// @note  それを読む Draw の前に、GetColor / GetDepth を Tracker で PIXEL_SHADER_RESOURCE へ遷移させて、バリアを出しておく（休む状態は決めていない）。
        [[nodiscard]] std::uint32_t GetColorSrvIndex() const { return m_colorSrv.m_index; }
        [[nodiscard]] std::uint32_t GetDepthSrvIndex() const { return m_depthSrv.m_index; }

        /// @brief 色の表示用の SRV（A を 1 に固定。desc の m_hasDisplayView）の枡の GPU のハンドルの値（ImGui::Image の ImTextureID に渡す。8c-1）。
        ///        持っていないか、作っていなければ 0。Resize で変わるので、覚えずに毎フレーム引く。
        /// @note  ImGui が読む前に、GetColor を PIXEL_SHADER_RESOURCE へ遷移させておく（最後の的は ImGuiPass が行う）。
        [[nodiscard]] std::uint64_t GetDisplaySrvGpuPointer() const { return m_displaySrv.m_gpu.ptr; }

        /// @brief RTV と DSV の形式（PSO の RTVFormats と DSVFormat。PipelineStateKey の m_renderTargetFormat と m_depthFormat）。持っていなければ DXGI_FORMAT_UNKNOWN。
        [[nodiscard]] DXGI_FORMAT GetColorFormat() const;
        [[nodiscard]] DXGI_FORMAT GetDepthFormat() const;

        /// @brief 1 画素のサンプルの数（PSO の SampleDesc.Count。PipelineStateKey::m_sampleCount。9aa）。作っていなければ 1。
        [[nodiscard]] std::uint32_t GetSampleCount() const { return m_desc.m_sampleCount; }

        /// @brief 作った大きさと形式。作っていなければ、大きさ 0 で形式は両方 None。
        [[nodiscard]] const RenderTargetDesc& GetDesc() const { return m_desc; }
        [[nodiscard]] bool IsCreated() const { return m_desc.m_width > 0; }

    private:
        /// @brief desc の資源を作り、枡（RTV と DSV は持っていなければ借り、SRV はいつも借りる）にビューを書く。失敗したら Error を出して false（片付けは呼ぶ側）。
        [[nodiscard]] bool CreateResources(const RenderTargetDesc& desc);

        /// @brief 資源を遅延解放の列へ、SRV の枡を返す予約へ渡す（RTV と DSV の枡は持ったまま。Resize が使い回す）。
        void ReleaseResources();

        GraphicsDevice* m_device = nullptr;                                                            ///< 借用（Create で覚え、Destroy で忘れる）
        std::wstring m_name;                                                                           ///< 資源の名前の頭（Resize でも同じ名前を付ける）
        TrackedResource m_color;                                                                       ///< 色の資源（既定のヒープ。RENDER_TARGET で作る）
        DescriptorHandle m_rtv;                                                                        ///< RTV の枡（GraphicsDevice の RTV のヒープ。Resize では使い回す）
        GpuDescriptor m_colorSrv;                                                                      ///< 色の SRV の枡（シェーダーから見えるヒープ。Resize では返して借り直す）
        GpuDescriptor m_displaySrv;                                                                    ///< 色の表示用の SRV の枡（A を 1 に固定。m_hasDisplayView のときだけ。Resize では返して借り直す）
        TrackedResource m_depth;                                                                       ///< 深度の資源（TYPELESS。DEPTH_WRITE で作る）
        DescriptorHandle m_dsv;                                                                        ///< DSV の枡（GraphicsDevice の DSV のヒープ。Resize では使い回す）
        GpuDescriptor m_depthSrv;                                                                      ///< 深度の SRV の枡（Resize では返して借り直す）
        RenderTargetDesc m_desc{ 0, 0, RenderTargetColorFormat::None, RenderTargetDepthFormat::None }; ///< 作ったときだけ大きさが 0 でない
    };
} // namespace Engine
