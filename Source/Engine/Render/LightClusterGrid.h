#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "Engine/Render/PunctualLightCulling.h"
#include "Engine/Render/ShaderConstants.h"
#include "Engine/Utility/Math/Matrix.h"
#include "Engine/Utility/Math/Vector3.h"

namespace Engine {
    struct RenderView;

    /// @brief 光の箱（クラスター）の格子の値（9e5a）。視錐台を、画面の横と縦と、奥（ビューの深さ）に切った箱の並び。C++（光を箱に振り分ける
    ///        BuildLightClusterLists）と HLSL（画素の箱を引く LightClusters.hlsli）が、同じ値で箱の番号を出す（値は LightCB で渡す）。
    /// @note  箱の番号 = 横 + 横の数 × (縦 + 縦の数 × 奥)。横と縦は、画面の左上が 0（クリップ空間の x ÷ w と y ÷ w から出す）。
    ///        奥の番号 = floor(log2(ビューの深さ) × m_depthScale + m_depthBias) を 0〜奥の数 − 1 に収めた値（近くを細かく、遠くを粗く切る。
    ///        深さ m_sliceNearDepth〜m_sliceFarDepth を、同じ比で奥の数に分ける。手前の位置は最初の 1 枚、奥の位置は最後の 1 枚）。
    ///        TryMakeLightClusterGrid は、kLightClusterNearDepth から遠い面までを分ける形で作り、FitLightClusterDepthRange が、見えている光がある
    ///        深さの範囲に合わせて狭める。
    struct LightClusterGrid {
        std::uint32_t m_countX = kLightClusterCountX; ///< 横の数
        std::uint32_t m_countY = kLightClusterCountY; ///< 縦の数
        std::uint32_t m_countZ = kLightClusterCountZ; ///< 奥の数
        float m_depthScale = 0.0f;                    ///< 奥の番号を出す掛け算の値（奥の数 ÷ log2(m_sliceFarDepth ÷ m_sliceNearDepth)。分けられない範囲なら 0 で、奥は 1 枚）
        float m_depthBias = 0.0f;                     ///< 奥の番号を出す足し算の値（−log2(m_sliceNearDepth) × m_depthScale）
        float m_projectionScaleX = 0.0f;              ///< 投影の行列の (0, 0)（ビューの x ÷ z に掛けると、クリップ空間の x ÷ w）
        float m_projectionScaleY = 0.0f;              ///< 投影の行列の (1, 1)
        float m_farDepth = 0.0f;                      ///< 視点の遠い面の深さ（m。奥の切り方を光に合わせるときの、奥の端の上限）
        float m_sliceNearDepth = 0.0f;                ///< 奥に分ける範囲の、手前の端の深さ（m）
        float m_sliceFarDepth = 0.0f;                 ///< 奥に分ける範囲の、奥の端の深さ（m）

        [[nodiscard]] std::uint32_t GetClusterCount() const { return m_countX * m_countY * m_countZ; }
    };

    /// @brief 見えている光の数から、光の箱を使うかを決める（kMaxUnclusteredPunctualLights 個以下の視点は、箱を作らずに全部回す。箱の表を引く手間の方が重い）。
    /// @param visibleLightCount その視点で見えている点光源とスポットの数。
    /// @return 箱を作って、箱の列で回すなら true。
    [[nodiscard]] constexpr bool ShouldUseLightClusters(std::uint32_t visibleLightCount) {
        return visibleLightCount > kMaxUnclusteredPunctualLights;
    }

    /// @brief 視点の投影から、光の箱の格子を作る。
    /// @param view 視点（投影の行列を使う）
    /// @return 透視投影（左手系、深度 0〜1、中心が画面の真ん中）でなければ std::nullopt（カメラの無い場面の単位行列、平行投影、ずらした投影。
    ///         呼ぶ側は、箱を使わずに、見えている光を全部回す）
    /// @note  遠い面の深さは、投影の行列から読む。遠い面 ÷ 近い面がとても大きい投影（約 1.7e7 以上。行列の値が 1 に丸まって読めない）は、遠い面を
    ///        「どこまでも遠い」として扱う（奥の切り方は、FitLightClusterDepthRange が、見えている光のある深さに合わせる）。
    [[nodiscard]] std::optional<LightClusterGrid> TryMakeLightClusterGrid(const RenderView& view);

    /// @brief 格子の奥の切り方を、見えている光がある深さの範囲に合わせる（9e5a）。BuildLightClusterLists の前に呼ぶ。
    /// @param grid   格子（TryMakeLightClusterGrid で作った物。奥の切り方の値を書き換える）
    /// @param view   視点（ビューの行列を使う）
    /// @param bounds 見えている光の包む球（BuildLightClusterLists に渡す物と同じ）
    /// @note  光のある深さの範囲（球の手前の端の一番近い値から、奥の端の一番遠い値まで）を、同じ比で奥の数に分ける。手前の端は kLightClusterNearDepth より
    ///        近くせず、奥の端は遠い面より遠くせず、比が kLightClusterMinDepthRatio より小さければ、奥の端を広げる。光が、場面の一部の深さにだけあるとき、
    ///        遠い面までを分けるより枚が薄くなり、箱の列が短くなる（遠い面が 1,000 m の視点で、深さ 3〜10 m にだけ光がある場面なら、深さ 6 m の所の
    ///        1 枚の厚さは、約 1.9 m から約 0.3 m になる）。範囲より手前と奥の位置は、端の枚に入る（光の箱の範囲も、同じ式で端の枚に収めるので、
    ///        BuildLightClusterLists の守る決まりは変わらない）。中心か半径が有限でない球と、カメラの面より後ろにしか無い球は、範囲に数えない。
    ///        数える球が 1 つも無ければ、何も変えない（遠い面までを分ける形のまま）。
    void FitLightClusterDepthRange(LightClusterGrid& grid, const RenderView& view, std::span<const PunctualLightBounds> bounds);

    /// @brief 格子を 1 段粗くする（9e5a。BuildLightClusterLists が、光の番号の列が上限に入らないときに使う）。奥の数と、横と縦の数のうち、多い方を半分に
    ///        する（端数は切り上げ。奥を半分にしたら、同じ深さの範囲を、少ない枚に分け直す）。既定の 24 × 14 × 24 からは、24 × 14 × 12、12 × 7 × 12、
    ///        12 × 7 × 6、6 × 4 × 6、6 × 4 × 3、3 × 2 × 3、3 × 2 × 2、2 × 1 × 2、2 × 1 × 1、1 × 1 × 1 の順。
    /// @param grid 格子（数と、奥の番号の式の値を書き換える）
    /// @return もう粗くできなければ（1 × 1 × 1。箱が 1 つで、どの画素も、見えている光を全部回すのと同じ）false
    [[nodiscard]] bool TryCoarsenLightClusterGrid(LightClusterGrid& grid);

    /// @brief ワールドの位置が入る箱の番号（HLSL の ComputeLightClusterIndexPS と同じ式を、同じ順で計算する。Tests12 と、振り分けの確かめに使う）。
    /// @param grid           格子
    /// @param viewProjection ビュー × 投影の行列（FrameCB の g_viewProjection と同じ値）
    /// @param worldPosition  ワールドの位置
    /// @return 箱の番号（0〜箱の数 − 1。画面の外と、範囲の外の深さの位置は、端の箱）
    [[nodiscard]] std::uint32_t ComputeLightClusterIndex(const LightClusterGrid& grid, const Matrix& viewProjection, const Vector3& worldPosition);

    /// @brief 箱ごとの光の列（BuildLightClusterLists が作る。9e5a）。
    /// @note  列は、フレームをまたいで使い回す（毎フレームの確保をしない）。
    struct LightClusterLists {
        std::vector<std::uint32_t> m_table;     ///< 箱ごとの「列の頭の位置 | 数 << kLightClusterCountShift」（箱の番号の順。箱の数だけ）
        std::vector<std::uint32_t> m_indices;   ///< 光の番号（見えている光の列の中の番号）を、箱ごとに続けて並べた列（箱の中は、番号の小さい順 = 登録の順）
        std::uint32_t m_maxCountPerCluster = 0; ///< いちばん光の多い箱の、光の数
        std::uint32_t m_droppedLightCount = 0;  ///< 列の長さの上限を超えたので、箱に入れなかった光の数（0 でなければ、RenderSystem が Warn を 1 回出す）
        /// @brief 作業用（光ごとの、格子によらない広がり。格子を粗くして作り直すときに、使い回す）。
        struct Extent {
            float m_minNdcX = 0.0f;         ///< 球の、クリップ空間の x ÷ w の小さい方（カメラの面より後ろへ回る側と、カメラが球の中にある軸は −inf）
            float m_maxNdcX = 0.0f;         ///< 大きい方（同じく +inf）
            float m_minNdcY = 0.0f;         ///< 球の、クリップ空間の y ÷ w の小さい方
            float m_maxNdcY = 0.0f;         ///< 大きい方
            float m_minDepthLog = 0.0f;     ///< 球の手前の端の深さの log2（深さは kMinClusterDepth で下を止める）
            float m_maxDepthLog = 0.0f;     ///< 球の奥の端の深さの log2
            float m_surfaceDistance = 0.0f; ///< カメラから包む球の表面までの距離
            bool m_isUsed = false;          ///< 箱に入れるか（見えている所に届かない光は false）
            bool m_isWholeGrid = false;     ///< 全部の箱に入れるか（中心か半径が有限でない球）
            bool m_isNearSliceFull = false; ///< 奥の 0 枚目は、横と縦の全部の箱に入れるか（カメラの面より後ろへ届く球）
            bool m_isNearSliceOnly = false; ///< 奥の 0 枚目にだけ入れるか（カメラの面より後ろにしか無い球と、前に出ている所が画面の外の球）
        };
        std::vector<Extent> m_extents; ///< 作業用（光ごとの広がり）
        /// @brief 作業用（光ごとの箱の範囲）。
        struct Range {
            std::uint16_t m_minX = 0;
            std::uint16_t m_maxX = 0;
            std::uint16_t m_minY = 0;
            std::uint16_t m_maxY = 0;
            std::uint16_t m_minZ = 0;
            std::uint16_t m_maxZ = 0;
            bool m_isUsed = false;          ///< 箱に入れるか（見えている所に届かない光と、上限で外した光は false）
            bool m_isNearSliceFull = false; ///< 奥の 0 枚目は、範囲の代わりに、横と縦の全部の箱に入れるか（カメラの面より後ろへ届く球）
            float m_surfaceDistance = 0.0f; ///< カメラから包む球の表面までの距離（上限を超えたときに、近い順に入れるのに使う）
        };
        std::vector<Range> m_ranges;          ///< 作業用（光ごとの箱の範囲）
        std::vector<std::uint32_t> m_cursors; ///< 作業用（箱ごとの、次に書く位置）
        std::vector<std::uint32_t> m_order;   ///< 作業用（上限を超えたときに、近い順に選ぶための番号の列）
    };

    /// @brief 見えている光を、箱に振り分ける（CPU だけ。9e5a）。
    /// @param grid          格子（TryMakeLightClusterGrid と FitLightClusterDepthRange で作った物。列が上限に入らなければ、粗くした格子に書き換える。
    ///                      呼んだ後の値を、LightCB に書く）
    /// @param view          視点（ビューの行列を使う）
    /// @param bounds        見えている光の包む球（VisiblePunctualLights::m_bounds。浮動小数の誤差の分だけ広げてある）
    /// @param maxIndexCount 光の番号の列の長さの上限（kMaxLightClusterIndices）
    /// @param outLists      結果（前の中身は消す）
    /// @note  光ごとに、包む球が届く箱の範囲（横・縦・奥）を出して、その範囲の箱の全部に番号を足す（控えめに、広めに取る。箱の形に切らないので、
    ///        範囲の角の箱には、球が届かない箱も入る）。横と縦の範囲は、カメラから球への接線の向きで出す（カメラの面より後ろへ回る側は、画面の端まで）。
    ///        カメラが球の中にある軸は、その軸の全部。
    ///        列の長さが上限を超えたら、光を外す前に、格子を粗くして作り直す（TryCoarsenLightClusterGrid。入るまで繰り返す。カメラを包む大きい光は
    ///        全部の箱に入るので、数十個で上限に届く。粗くすると、箱の列は長くなるが、光は欠けない。いちばん粗い 1 × 1 × 1 は、見えている光を
    ///        全部回すのと同じ）。1 × 1 × 1 でも入らないとき（上限が、見えている光の数より小さい）だけ、カメラに近い光から先に入れ、入らなかった光は
    ///        丸ごと外す。
    ///        守る決まり: 画面の中に映る位置（クリップ空間の x ÷ w と y ÷ w が −1〜1。深さは、近い面より手前でも、遠い面より先でもよい）と、カメラの面より
    ///        後ろの位置では、その位置を包む球の光は、その位置の箱（ComputeLightClusterIndex）の列に入っている（箱の列で回した結果が、見えている光を
    ///        全部回した結果と同じになる）。カメラの面より後ろの位置（MSAA の縁の画素で、三角形の外へ延ばした位置）は、奥の 0 枚目の、横と縦は
    ///        決まらない箱になるので、カメラの面より後ろへ届く球は、0 枚目の全部の箱に入れる。
    ///        画面の外で、カメラの面より前の位置は、守らない（前に出ている所が画面の外の球は、0 枚目にしか入れない）。ラスタライザーが作る画素の位置は、
    ///        カメラの面より前なら、自分の画素に映るので、画面の中にある。画素の自分の位置でない位置（ずらした位置、体積の光の刻みなど）で箱を引く
    ///        使い方をするときは、この決まりを広げる。
    void BuildLightClusterLists(LightClusterGrid& grid, const RenderView& view, std::span<const PunctualLightBounds> bounds, std::uint32_t maxIndexCount, LightClusterLists& outLists);
} // namespace Engine
