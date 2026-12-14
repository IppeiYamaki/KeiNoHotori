#pragma once

#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>

#include "Engine/Graphics/Mesh.h"
#include "Engine/Graphics/MeshData.h"
#include "Engine/Graphics/VertexTypes.h"

namespace Engine {
    /// @brief MeshSimplifyOptions::m_uvErrorWeight の上限（これより大きい値（無限大も）は、この値にそろえる。UV のずれが 1e-6 でも位置のずれ 1 と同じ重さに
    ///        なるので、UV を変える縮めはほぼしない。float の UV の丸めのずれだけでも重くなり、平らな形でもあまり減らない）。
    inline constexpr float kMaxMeshSimplifyUvErrorWeight = 1.0e6f;

    /// @brief 形を粗くするときの目標と上限（SimplifyMeshIndices、TrySimplifyMesh。DOD-2 の ⑥）。
    struct MeshSimplifyOptions final {
        std::uint32_t m_targetTriangleCount = 0; ///< 目標の三角形の数（0 なら m_targetRatio で決める）
        float m_targetRatio = 0.5f;              ///< 目標の三角形の割合（元の、つぶれていない三角形の数に対する。0〜1）
        /// 誤差の上限（境界の箱の対角線に対する割合。縮めの重さ（位置の誤差と、継ぎ目を動かすときは重みを掛けた UV のずれ）の平方根がこれより大きい縮めは
        /// しない）
        float m_maxError = std::numeric_limits<float>::infinity();
        /// 継ぎ目の上の頂点（端と分かれ目も）を動かすか（DOD-2a の（イ））。true なら、UV のずれを m_uvErrorWeight で縮めの重さに入れ、UV と法線の継ぎ目の
        /// 頂点も動かし、縮めた先に頂点を足すことがある（MeshSimplifyResult::m_addedVertices）。false なら DOD-2 の ⑥ の初めの形（継ぎ目の辺に沿ってだけ両側を
        /// そろえて縮め、継ぎ目の端と分かれ目は動かさず、UV のずれを数えず、頂点を足さない）
        bool m_canMoveSeams = true;
        /// UV のずれの重み（m_canMoveSeams のときだけ使う。UV の 1 を、境界の箱の対角線の何倍の位置のずれと見るか）。大きいほど UV の島の形と縁を守り、減り方は
        /// 少なくなる。NaN は既定の 1、負は 0、kMaxMeshSimplifyUvErrorWeight より大きい値（無限大も）はその値
        float m_uvErrorWeight = 1.0f;
        /// 縮めで足す頂点の UV が、その UV の島の範囲（縮める位置のまわりの、同じ UV の三角形を UV の上に並べた所）から出てよい距離（UV の単位。足した頂点から
        /// 重ねて延ばした分も足した合計。m_canMoveSeams のときだけ使う）。既定の 0 は出さない（隣の島や島の間の隙間の色を読まない。継ぎ目の分かれ目は、ほかの島へ動けないので、UV の島の多い素材は目標の
        /// 数まで減らないことがある）。テクスチャの島の色を隙間へにじませてあれば、その幅（画素の数 / テクスチャの大きさ）まで出してよい。NaN と負は 0、+∞ は
        /// 限り無く出す
        float m_maxUvExtrapolation = 0.0f;
        /// 足す頂点の UV が、出てよい距離（m_maxUvExtrapolation）を超えて島の範囲から出るとき、縮めをやめる代わりに、島の範囲の一番近い点から出てよい距離の所
        /// （0 なら島の範囲の上）へ寄せるか（m_canMoveSeams のときだけ使う）。寄せると、継ぎ目のそばでテクスチャが少し伸びるが、島の外は読まず、減り方は
        /// 大きくなる。寄せた三角形が UV の上で裏返るかつぶれる縮めは、寄せてもしない。島の縁がへこむ所では、継ぎ目に沿った縮めで角を切った三角形が島の外を少し覆い、その中へ寄せることがある（三角形 1 つの中まで）。既定は false（縮めない）
        bool m_shouldClampUvToIsland = false;
    };

    /// @brief 形を粗くした結果（インデックスと、縮めで足した頂点）。
    struct MeshSimplifyResult final {
        /// 粗くしたインデックス（元の頂点の数より小さい番号は元の頂点、それ以上は「元の頂点の数 + m_addedVertices の番号」。サブメッシュの順に並び、
        /// サブメッシュの中は元の三角形の順）
        std::vector<std::uint32_t> m_indices;
        std::vector<SubMesh> m_subMeshes;                         ///< 粗くした後のサブメッシュの範囲（名前は元のまま。数も元と同じ）
        std::vector<VertexPositionNormalTexture> m_addedVertices; ///< 縮めで足した頂点（位置は縮めた先の頂点の物。UV と法線は SimplifyMeshIndices の注）
        std::vector<std::uint32_t> m_addedVertexSources;          ///< 足した頂点ごとに、位置を写した元の頂点（スキンの重みや輪郭線の倍率も、この頂点の物を使う）
        float m_error = 0.0f;                                     ///< 縮めた辺の誤差の最大（縮めの重さの平方根。境界の箱の対角線に対する割合。縮めなければ 0）
    };

    /// @brief 三角形の数を減らす（二次誤差で、誤差の小さい辺から縮める。縮めた辺の片方の端の位置へ寄せる）。
    /// @param vertices  頂点
    /// @param indices   インデックス（3 つで 1 つの三角形）
    /// @param subMeshes サブメッシュの表（範囲は indices の中、数は 3 の倍数）
    /// @param options   目標と上限と、継ぎ目を動かすかと UV のずれの重みと、足す頂点の UV が島から出てよい距離
    /// @return 粗くしたインデックスとサブメッシュの範囲と足した頂点。入力が使えない（インデックスが 3 の倍数でない、頂点の数を超える番号、サブメッシュの
    ///         範囲が外か 3 の倍数でない、位置が有限でない）ときは std::nullopt
    /// @note  純粋な関数（GPU に触れない。働き手で呼んでよい）。同じ入力には同じ結果を返す。
    ///        いつも守る物: 穴の縁（縁の辺に沿ってだけ縮める）、サブメッシュの境と、3 つ以上の三角形が使う辺（動かさない）。縮めた後に裏返る三角形と、
    ///        面積が 0 になる三角形と、つながりが壊れる（同じ 2 頂点を共有する三角形が 3 つ以上になる）縮めはしない。
    ///        継ぎ目を動かさないとき（MeshSimplifyOptions::m_canMoveSeams が false か、有限でない UV を使う頂点がある）: UV と法線の継ぎ目は、継ぎ目の辺に
    ///        沿ってだけ両側をそろえて縮め、継ぎ目の端と分かれ目の頂点は動かさない（DOD-2 の ⑥ の初めの形）。
    ///        継ぎ目を動かすとき: 継ぎ目の上の頂点（端と分かれ目も）も、内の辺と継ぎ目の辺に沿って動かす。縮めた角の頂点は、縮めた先の頂点か、縮めた先の
    ///        位置に足す頂点にする（縮めた先に同じ島（三角形の角でつながる頂点の組）の頂点があれば、それを使う。足す頂点の UV は、法線だけの継ぎ目の向こうの
    ///        UV の続く側があればその UV、無ければ角の UV の島の一次の式の値。法線は、同じ滑らかな面の写す先の法線か、法線の継ぎ目の側なら元の法線で、
    ///        ほかの面の法線を借りない）。UV のずれ（島の一次の式からのずれと、島の縁の線（縁の辺と、両側の UV が違う継ぎ目の辺）から外れる距離）は、
    ///        重みを掛けて縮めの重さに入る。足す頂点の UV が島の範囲から MeshSimplifyOptions::m_maxUvExtrapolation より遠くへ出る縮め（m_shouldClampUvToIsland
    ///        なら、縮めをやめる代わりに UV を島の範囲の側へ寄せる）と、残る三角形が UV の上で裏返るかつぶれる縮めはしない（隣の島や隙間の色を読まない）。縮めた先に法線が 60° 以内の頂点が無い角（はっきりした角の別の面。立方体の角など）と、
    ///        頂点（ウェッジ）が 16 を超える位置（UV 球の極など）は動かさない。
    [[nodiscard]] std::optional<MeshSimplifyResult> SimplifyMeshIndices(std::span<const VertexPositionNormalTexture> vertices, std::span<const std::uint32_t> indices,
        std::span<const SubMesh> subMeshes, const MeshSimplifyOptions& options);

    /// @brief SimplifyMeshIndices で粗くし、残った元の頂点と縮めで足した頂点だけに詰めた材料を作る（LOD の段の Mesh の材料）。
    /// @param source  元の材料
    /// @param options 目標と上限と、継ぎ目を動かすかと UV のずれの重みと、足す頂点の UV が島から出てよい距離
    /// @return 詰めた材料（頂点・輪郭線の倍率・スキンの重みは、残った元の頂点を元の順に並べ、その後に足した頂点を、結果の m_addedVertices の順に続ける。
    ///         足した頂点の輪郭線の倍率とスキンの重みは、位置を写した元の頂点の物。骨の表と物理の表は元のまま）。SimplifyMeshIndices が std::nullopt のとき、頂点モーフを持つ
    ///         （頂点の数が変わると差分が合わない）ときは std::nullopt
    [[nodiscard]] std::optional<MeshSourceData> TrySimplifyMesh(const MeshSourceData& source, const MeshSimplifyOptions& options);
} // namespace Engine
