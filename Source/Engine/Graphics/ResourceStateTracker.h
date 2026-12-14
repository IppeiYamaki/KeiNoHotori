#pragma once

#include <vector>

#include <d3d12.h>
#include <wrl/client.h>

namespace Engine {
    /// @brief 状態を追う資源（資源と、記録の順の今の状態）。資源の持ち主（RenderTarget の色と深度、GraphicsDevice の裏のバッファ）が持つ。
    /// @note  状態を書き換えるのは ResourceStateTracker::Transition だけ（持ち主は、作ったときの状態を入れ、あとは Transition を呼ぶ）。
    ///        資源を手放すと状態も一緒に消えるので、Tracker に登録も外しも要らない。
    struct TrackedResource {
        Microsoft::WRL::ComPtr<ID3D12Resource> m_resource;
        D3D12_RESOURCE_STATES m_state = D3D12_RESOURCE_STATE_COMMON; ///< 記録の順の今の状態（記録の束のコマンドリストに順に記録し、束の順に出すので、その命令を GPU が実行するときの状態。並べて記録する束の間では、同じ資源の状態を 1 つの束だけが書く。7d の ③）
    };

    /// @brief 遷移のバリアをためて、まとめて 1 回の ResourceBarrier で出す部品。記録の束（コマンドリスト）ごとに 1 つ持つ（RenderSystem の BatchState と RenderContext::m_stateTracker。7d の ③）。裏のバッファと読み戻しの遷移は、GraphicsDevice が自分の物に出す。
    /// @note  D3D11 では、ドライバーが資源の使われ方を見て、書く・読むの間の待ちと形の変換を入れていた。D3D12 では、アプリが資源の今の状態を覚えておき、
    ///        書く前と読む前に遷移のバリア（before → after）を張る（before が今の状態と違うと、デバッグレイヤーが ExecuteCommandLists で止める）。
    ///        テクスチャ（的）は、バッファと違って COMMON へ減衰しないので、状態はフレームをまたいで残る。
    ///        このクラスは状態の表を持たない（状態は持ち主の TrackedResource が持つ）。ためる列だけを持ち、描く先を置くとき（RenderContext::BindTarget /
    ///        BindBackBuffer、GraphicsDevice::BindBackBuffer）と、明示の Flush で出す。Clear / Draw / Copy の前に、ためた物を出してある決まり
    ///        （描く先を変えずに読む状態へ替えたパスは、自分で Flush を呼ぶ。RenderSystem がパスの後にためたままの物が無いかをアサートで見る）。
    ///        資源は全部のサブリソースを 1 つとして追う（影はアトラス 1 枚で、配列のサブリソースごとに状態を変えないため）。
    ///        UAV のバリア（UnorderedAccessBarrier。9e4）も、遷移と同じ列にためて同じ Flush で出す。
    ///        割れたバリア（BEGIN_ONLY / END_ONLY）と Enhanced Barriers（7e）は持たない。
    class ResourceStateTracker final {
    public:
        /// @brief resource を after の状態へ遷移させるバリアをためる（今の状態と同じなら何もしない）。resource の状態は、すぐに after になる（記録の順の状態）。
        /// @note  資源の無い TrackedResource に呼ぶのはアサート（Release では何もしない）。
        void Transition(TrackedResource& resource, D3D12_RESOURCE_STATES after);

        /// @brief resource の UAV のバリアをためる（9e4）。UNORDERED_ACCESS のまま、前の計算の書き込みが終わってから次の計算が読む・書くようにする
        ///        （同じ資源を続けて計算で書くとき）。状態は変えない。
        /// @note  資源の無い TrackedResource に呼ぶのはアサート（Release では何もしない）。UNORDERED_ACCESS でない資源に呼ぶのもアサート（状態を移すときは
        ///        Transition。移す遷移のバリアが、前の書き込みの終わりも待つ）。
        void UnorderedAccessBarrier(const TrackedResource& resource);

        /// @brief ためたバリアを、1 回の ResourceBarrier でコマンドリストに出して空にする（ためた物が無ければ何もしない）。
        void Flush(ID3D12GraphicsCommandList* commandList);

        /// @brief まだ出していないバリアがあるか（RenderSystem が、パスの Draw の後に無いことをアサートで見る）。
        [[nodiscard]] bool HasPendingBarriers() const { return !m_pendingBarriers.empty(); }

    private:
        std::vector<D3D12_RESOURCE_BARRIER> m_pendingBarriers; ///< ためた遷移と UAV のバリア（ためた順。同じ資源の 2 つのバリアも、この順のまま出す）
    };
} // namespace Engine
