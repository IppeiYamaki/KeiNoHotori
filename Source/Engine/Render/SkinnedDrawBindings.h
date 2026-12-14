#pragma once

#include <cstddef>
#include <cstdint>

#include "Engine/Utility/Math/Vector4.h"

// <d3d12.h> を含まない（パスのヘッダーが持つ部品なので軽くする。D3D12 の型は前方宣言で受ける。Mesh.h と同じ形）
struct ID3D12GraphicsCommandList;

namespace Engine {
    class Mesh;
    class MorphOffsetStream;
    class UploadRing;
    struct RenderItem;

    /// @brief スキンの要求（RenderItem::m_skinRows が空でない）を描くパスのために、スロット 2 の重み、スロット 3 の頂点モーフの差分、b4 の骨の行を置く部品
    ///        （描く部品（RenderItemDrawer）が 1 つ持つ。影のパス（ShadowPass）と輪郭線のパス（OutlinePass）も 1 つずつ持つ）。
    /// @note  資源を持たない。骨の行と 0 の差分は UploadRing から切り出して書き、差分の列は RenderSystem::Draw が BeginFrame の後に写した物
    ///        （MorphOffsetStream::PrepareGpu）を置く。持つ物は、このパスで置いた物の覚え（b4 に書いた骨の行の場所と数、スロット 3 に置いた差分、
    ///        このパスの 0 の差分の番地）だけ。FW11 の SkinPaletteBuffer（b4 の定数バッファと 48 KB の CPU の写し）は、リングの切り出しに直接写すので要らない。
    ///        持ち主に残す物（FW11 と同じ）: スキンで描くかの判定（シェーダーにスキンの版が無いときの扱いと、その Warn）、PSO の鍵の m_isSkinned、Mesh を
    ///        置き直す時期（(Mesh, スキンか) が変わったら Mesh::Bind）、b1〜b3、描く命令。
    ///        使い方: Draw の始めに NewPass を呼ぶ。スキンで描く要求で Mesh を置き直したら、Mesh::Bind の後で BindSkinWeights を呼ぶ。スキンで描く要求ごとに
    ///        BindItem を呼ぶ（false ならリングが溢れたので、その要求から後を描かずに戻る）。
    ///        FW11 の EndPass（パスの終わりにスロット 2・3 を外す）は無い。D3D12 の頂点バッファのビューはコマンドリストに積む値で資源を握らず、静的な入力レイアウトは
    ///        スロット 2・3 を読まない（リングの区画はフレームのフェンスまで残る）。
    class SkinnedDrawBindings final {
    public:
        SkinnedDrawBindings() = default;
        SkinnedDrawBindings(const SkinnedDrawBindings&) = delete;
        SkinnedDrawBindings& operator=(const SkinnedDrawBindings&) = delete;

        /// @brief パスの Draw の始めに呼び、このパスで置いた物の覚えを消す（Begin と End の対ではないので NewPass。CPP-VOC-012）。
        /// @note  積む側の行の列は、毎フレーム同じ場所で中身だけが変わりうる。前のパスが b4 とスロット 3 に別の物を置いているかもしれない。どちらのためにも消す。
        void NewPass();

        /// @brief スロット 2（Mesh::kSkinWeightSlot）に Mesh のスキンの重みを置く（Mesh::BindSkinWeights）。スキンで描く要求で Mesh を置き直したときに、
        ///        Mesh::Bind の後で呼ぶ。
        /// @param commandList コマンドリスト（借用）
        /// @param mesh        要求の Mesh（借用）
        static void BindSkinWeights(ID3D12GraphicsCommandList* commandList, const Mesh& mesh);

        /// @brief スキンで描く要求の、b4 の骨の行とスロット 3 の差分を置く。
        ///        b4 は、行の場所か数が、このパスで前に書いた物と違えば、リングから SkinCB の丸ごと（48 KB）を 256 の境界で切り出し、使う行だけを写して、
        ///        ルート CBV で置く（同じ物のサブメッシュが続く間は置き直さない）。
        ///        スロット 3 は、差分のポインタが前の要求と違えば置き直す（このフレームに写した差分があればストライド 12、無ければ 0 の差分をストライド 0 で）。
        /// @param ring        切り出す先（GraphicsDevice の物）
        /// @param commandList コマンドリスト（借用）
        /// @param item        スキンで描く要求（借用。m_skinRows が空でなく、kMaxSkinBones × 3 行以下であること。アサート）
        /// @return 置けたら true。リングが溢れたら false（Error は UploadRing が 1 フレームに 1 回出す）
        [[nodiscard]] bool BindItem(UploadRing& ring, ID3D12GraphicsCommandList* commandList, const RenderItem& item);

    private:
        /// @brief このパスの 0 の差分（float3 1 つ）の GPU の番地。まだなら、リングから切り出して 0 を書く。
        /// @return 番地。リングが溢れたら 0
        [[nodiscard]] std::uint64_t FindOrWriteZeroMorphOffset(UploadRing& ring);

        const Vector4* m_writtenSkinRows = nullptr;             ///< このパスで b4 に書いて置いた骨の行の場所（覚え）
        std::size_t m_writtenSkinRowCount = 0;                  ///< その行の数
        const MorphOffsetStream* m_boundMorphOffsets = nullptr; ///< このパスでスロット 3 に置いた差分（nullptr も「差分なし」という正しい値）
        bool m_hasBoundMorphOffsets = false;                    ///< このパスでスロット 3 を置いたか（nullptr の差分と、覚えの初めの値を区別する印）
        std::uint64_t m_zeroMorphOffsetGpu = 0;                 ///< このパスで切り出した 0 の差分の GPU の番地（0 なら、まだ切り出していない）
    };
} // namespace Engine
