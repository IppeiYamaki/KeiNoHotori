#pragma once

namespace Engine {
#if ENGINE_DEBUG_TOOLS
    class DebugDraw;
    class EditorPicking;
#endif
    class RenderSystem;

    /// @brief 標準のパス（どの構成にもあるパスと、ENGINE_DEBUG_TOOLS のときのデバッグ表示のパス）のうち、どの構成にもあるパス（と、ENGINE_DEBUG_TOOLS のときは、
    ///        その間に入る EditorLinePass）を、描く順に RenderSystem の末尾へ足す。標準のパスの並び（上から描く順。1 行に 1 つ）:
    ///        - ShadowPass
    ///        - PunctualShadowPass（点光源とスポットの影の絵。9e5b）
    ///        - SceneTargetPass
    ///        - WetnessFlowPass（頂点の水と流れの計算。場面の束の、不透明の物の前。濡れの仕組みの wt2。滴を GpuParticlePass の粒の列に生む。wt4）
    ///        - OpaquePass
    ///        - HiZPass（視点ごとの深度の山。草木の遮蔽のカリングと、遮蔽のカリングの 2 段目が読む。DOD-2 の ⑦ と ⑧'）
    ///        - OpaqueLatePass（遮蔽のカリングの 2 段目。山で試し、新しく見えた不透明の物を描く。DOD-2 の ⑧'。OpaquePass の遮蔽の部品と HiZPass を借りる）
    ///        - VegetationPass（草木。9e2n。HiZPass を借りる）
    ///        - SkyPass
    ///        - OutlinePass
    ///        - AtmospherePass（霞。9e2w の a⑤。空が on で霞を掛けるフレームの、メインの視点だけに描く）
    ///        - WaterPass（水面と滝の幕。9e2w の c③・c⑤。水か滝の要求があるフレームだけ。場面の色を写して屈折と水際に使い、深度はシェーダーで比べる）
    ///        - TransparentPass
    ///        - ParticlePass
    ///        - AmbientOcclusionPass
    ///        - FireVolumePass（体積の火の計算と描画と、Debug の断面。深度を読むので SceneTargetPass を渡す。AO が炎を暗くしないように AO の後ろ）
    ///        - WeatherParticlePass（雨・雪・火の粉を GpuParticlePass の粒の列に生む。天気の見た目の w2・w5）
    ///        - WaterfallParticlePass（滝つぼのしぶきと霧を GpuParticlePass の粒の列に生む。9e2w の c⑤）
    ///        - GpuParticlePass（GPU の粒の土台。進める・当てる・描く。深度を読むので SceneTargetPass を渡す。AO が水の粒を暗くしないように AO の後ろ。濡れの仕組みの wt4）
    ///        - EditorLinePass（ENGINE_DEBUG_TOOLS のとき、このパスが足す。編集用の視点（Debug の Scene の窓）だけに描く。8c-2c）
    ///        - PathTracePass（ENGINE_DEBUG_TOOLS のとき、このパスが足す。パストレースの視点だけ、平均の絵を PostEffectPass の入力にする。PT0）
    ///        - PostEffectPass
    ///        - WorldTextPass（3D 空間の字。WorldText が積む。場面の深度を読むので SceneTargetPass を渡す）
    ///        - SpritePass
    ///        - DebugLinePass（ENGINE_DEBUG_TOOLS のとき、AddStandardDebugRenderPasses が足す）
    ///        - EditorPickPass（ENGINE_DEBUG_TOOLS のとき、AddStandardDebugRenderPasses が足す。Debug の Scene の窓のクリックで選ぶ物の番号の的を、頼みのあるフレームの
    ///          編集用の視点だけに描く。レーン E）
    ///        - EditorSelectionOutlinePass（ENGINE_DEBUG_TOOLS のとき、AddStandardDebugRenderPasses が足す。Scene の窓で選んだ物の縁を、編集用の視点だけに描く。レーン E）
    ///        - DebugTargetViewPass（ENGINE_DEBUG_TOOLS のとき、AddStandardDebugRenderPasses が足す。途中の的の窓の絵を写す。9e1 の a⑤）
    ///        - ImGuiPass（ENGINE_DEBUG_TOOLS のとき、AddStandardDebugRenderPasses が足す。後の束の最後に描くパス（IsDrawnLast）で、後から足したパスもこの前に入る）
    /// @param renderSystem 足す先の RenderSystem（Initialize の後。足したパスを持ち、Finalize で足したのと逆の順に終える）
    /// @return 全部足せたら true。失敗したパスがあれば、そこで止めて false を返す（足し終えたパスの片付けは、呼ぶ側が RenderSystem::Finalize で行う）
    /// @note  標準のパスの並びと、その理由の正本はここ。並びを変えたら、README の「Material の描き方（両面、切り抜き、半透明）」の「描く順」と、
    ///        各パスのヘッダーの前後の注釈も直す。並びの理由:
    ///        - 影の絵（ShadowPass と PunctualShadowPass）は、それを読む不透明の物より先に描く。
    ///        - 場面の的（SceneTargetPass）は、影の後、不透明の物の前に置く（ShadowPass は影を描いた後に BindBackBuffer で出力へ戻すので、
    ///          その後で描く先を的に切り替える）。PostEffectPass と組で足す（PostEffectPass は SceneTargetPass を借りる。RenderSystem はパスを
    ///          足したのと逆の順に終えるので、借りる側が先に終わる）。
    ///        - 深度の山（HiZPass。DOD-2 の ⑦）は、不透明の物の後、草木の前に作る（遮る物（地形と不透明の物）の深度がそろった後で、草木のカリングが
    ///          同じフレームの山を読み、隠れた 1 本を外すため。木が木を隠す分は取らない）。
    ///        - 草木（VegetationPass。9e2n）は、不透明の物の後、空の前に描く（草木も深度を比べて書く不透明の物なので、空が塗る画素を減らし、輪郭線と透明の物と
    ///          粒は草木の上に混ざる。不透明の物の後にするのは、手前の物に隠れる草木の画素を、深度の比べで先に落とすため）。場面の束で、視点ごとにカリングしてから描く。
    ///        - 空（SkyPass）は、不透明の物の後、輪郭線の前に描く（深度が消したときの 1 のままの画素だけを塗るので、物の後ろの画素は計算しない。
    ///          空は深度を書かないので、輪郭線（色の A が 1 未満の物も）、透明の物、粒は、空の上に混ざる）。
    ///        - 輪郭線（OutlinePass）は、不透明の物と空の後、透明の物の前に描く（透明の物が輪郭線の上に混ざるように）。
    ///        - 霞（AtmospherePass。9e2w の a⑤）は、輪郭線の後、透明の物の前に掛ける（深度を書く物を全部描いた後なので、遠くの輪郭線も自分の深さで霞む。追加の問 13。
    ///          透明の物は深度を書かないので、自分のシェーダーで同じ霞を掛ける（追加の問 10）。粒は霞の後に描き、霞まない）。SceneTargetPass を借りる。
    ///        - 透明の物（TransparentPass）は、不透明の物を全部描いてから、その上に混ぜて描く。
    ///        - 粒（ParticlePass）は、透明の物の後に描く（粒は透明の物の上に混ざる）。
    ///        - 遮蔽（AmbientOcclusionPass。7c-2）は、場面の物を全部描いた後、ポストエフェクトの前に置く（場面の的の深度から遮蔽を作り、場面の色に掛ける。
    ///          ポストエフェクトの前なので、暗くした所もブルームと出口の色の対象になる。透明の物と粒の上にも掛かる（見本の簡略））。SceneTargetPass を借りる。
    ///        - 編集用の線（EditorLinePass。Debug の Scene の窓の格子。8c-2c）は、遮蔽の後、ポストエフェクトの前に描く（場面の的に深度を見て描くので、手前の不透明の物に隠れる。深度を書かない透明の物と粒は線を隠さず、その奥の線が上に出る。
    ///          遮蔽の後なので線は暗くならず、ポストエフェクトの前なので出口の色が掛かる）。編集用の視点だけに描き、メインの視点（Game の窓と Release の画面）には描かない。
    ///        - ポストエフェクト（PostEffectPass）は、粒と遮蔽の後に置く（粒もブルームで光る）。
    ///        - 3D 空間の字（WorldTextPass）は、ポストエフェクトの後、画面の 2D の前に描く（字にブルーム、出口の色、ディザ、FXAA を掛けず、夜でも昼でも同じ色で出す。
    ///          画面の UI は字の上に出る。出力の深度は場面の深度でないので、場面の深度を読んでシェーダーで比べ、物の陰を捨てる）。
    ///        - 画面の 2D（SpritePass）は、ポストエフェクトの後、デバッグの線の前に描く（UI にブルーム、出口の色、ディザ、FXAA を掛けない。
    ///          デバッグの線と ImGui の窓は UI の上に出る）。
    ///        - デバッグの線（DebugLinePass）は、透明の物と粒の後に描く（深度を見ずに描くので、線を透明の物（ガラスなど）と粒の上に出す）。
    ///          さらに、ポストエフェクトの後の出力に描くので、光らない。
    ///        - ImGui の窓（ImGuiPass）は、いつも最後に描く（IsDrawnLast。8c-1）。Debug の出力（最後の的）を読む状態にして Game の窓に出し、本物の裏のバッファに
    ///          ImGui の窓を描くので、ほかの全部のパスの後でなければならない。ポストエフェクトの後なので光らない。
    ///        - Game が IGame::OnInitialize で足したパスは、標準のパスの後に入る（ENGINE_DEBUG_TOOLS のときも ImGuiPass の前。Debug でも出力に描かれ、Game の窓に出る）。
    ///        Core に置くのは、Render 層からは DebugTools 層の ImGuiPass を足せないため（FW12-ARC-001）。
    [[nodiscard]] bool AddStandardRenderPasses(RenderSystem& renderSystem);

#if ENGINE_DEBUG_TOOLS
    /// @brief 標準のパスのうち、デバッグ表示の 2 つ（DebugLinePass → ImGuiPass）を、RenderSystem の末尾へ足す。並びの理由は AddStandardRenderPasses に書く。
    /// @param renderSystem 足す先の RenderSystem（AddStandardRenderPasses の後）
    /// @param debugDraw    DebugLinePass が線を読む DebugDraw（借用。呼ぶ側が持ち、RenderSystem のパスを終えた後に解放する）
    /// @param picking      EditorPickPass が頼みを取り、読み戻しを記録する先（借用。呼ぶ側が持ち、RenderSystem のパスを終えた後に解放する。レーン E）
    /// @return 全部足せたら true。失敗したパスがあれば、そこで止めて false を返す
    /// @note  DebugImGuiSystem::Initialize の後に呼ぶ（ImGuiPass は ImGui のコンテキストが要るため。AddStandardRenderPasses と分けているのは、
    ///        このためと、ImGui を持たない使い手（テストの exe）が、デバッグ表示のパスを除いた標準のパスだけを足せるようにするため）。
    ///        ENGINE_DEBUG_TOOLS のときだけある（FW12-DBG-001）。
    [[nodiscard]] bool AddStandardDebugRenderPasses(RenderSystem& renderSystem, const DebugDraw& debugDraw, EditorPicking& picking);
#endif
} // namespace Engine
