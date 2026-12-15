# DirectX12_Framework

C++20 / DirectX12 で、コードで GameObject と Component を組んでゲームを作るためのフレームワーク。DirectX11_Framework（FW11）を元に、描画の層を DirectX12 で作り直す（進み具合は「状態」の節）。

## 元にした物

- DirectX11_Framework（https://github.com/IppeiYamaki/DirectX11_Framework）のコミット `bd2f4da` の作業ツリーを、2026-10-27 に写した。履歴は写していない。`git archive` で追跡されたファイルだけを写したので、`Assets/Private/` の中身は README.md だけ（FW12-AST-001）。
- 写した後に変えた所は、このリポジトリの履歴にある（最初のコミットは、写しと改名だけ）。
- 設計の文書と規範は、GameDevHub の `Projects/DirectX12_Framework/`（architecture.md、project-rules.md）にある（6 の段で作った。FW11 から変えていない設計の決定は、architecture.md から FW11 の `Projects/DirectX11_Framework/architecture.md` を指している）。

## 状態

**開発中です。** DirectX11 版から写したコードはすべてビルドに入り、今は写実的な描画とエディターを作り進めています（2026-11-30 時点）。

| 段 | 主な内容 | 進み具合 |
|---|---|---|
| 1〜3 | DirectX12 の描画の土台を作り、DirectX11 版の機能を戻す | 済み |
| 6 | DirectX11 版との絵の比べ、規範と設計の文書 | 済み |
| 7 | シェーダーモデル 6.6 と Bindless、レイトレーシング、メッシュシェーダー、複数スレッドの記録 | 済み |
| 8 | ゲームを作るための土台（入力、セーブ、裏の読み込み、エディターの画面、配布） | 機能は入っている。改良は続く |
| 9 | 写実的な描画、地形と水と天気、FBX と VRM | 作っている途中 |
| エンジン化 | 場面のファイルへの保存、エディターでの編集 | 作っている途中 |

段ごとに何を作り、どう確かめたかは、[開発の記録](https://github.com/IppeiYamaki/DirectX12_Framework/blob/main/Docs/DevelopmentLog.md) にあります。

### 描画

| 機能 | できること | 使い方の節 |
|---|---|---|
| 標準のシェーダー | Lit、Toon（輪郭線つき）、PBR、MToon。両面・切り抜き・半透明も選べる | [PBR（金属と粗さ）と法線マップ](#pbr金属と粗さと法線マップ)、[Material の描き方（両面、切り抜き、半透明）](#material-の描き方両面切り抜き半透明) |
| 光 | 平行光源と、箱に分けて絞り込むたくさんの点光源・スポット | [光](#光)、[たくさんの光（クラスター）](#たくさんの光クラスター) |
| 影 | 段に分けたシャドウマップか、レイトレーシングの影 | [影](#影) |
| 環境の光と遮蔽 | 空から作る環境の光（IBL）、レイトレーシングの遮蔽（AO） | 「空から作る環境の光（IBL）」、[遮蔽（AO）](#遮蔽ao) |
| 色と仕上げ | 線形の色と HDR、ブルーム、自動の露出、夜の青み | [色の扱い（線形の色と HDR）](#色の扱い線形の色と-hdr)、[ポストエフェクト](#ポストエフェクト)、[自動の露出と夜の青み](#自動の露出と夜の青み) |
| アンチエイリアス | MSAA（既定は 4x）と FXAA | [アンチエイリアス（MSAA）](#アンチエイリアスmsaa) |
| 空 | 手続きの空、大気、雲（体積の雲は見本。既定は off） | [空](#空) |
| 粒 | CPU で動かす粒 | [パーティクル](#パーティクル) |
| 自作のシェーダー | 描画用と計算用の HLSL をゲームに足せる | [Game のシェーダー（Assets/Shaders）](#game-のシェーダーassetsshaders)、[Game の計算シェーダー（Assets/Shaders の *CS.hlsl、GpuCompute）](#game-の計算シェーダーassetsshaders-の-cshlslgpucompute) |
| 速さ | 束に分けた記録、計算と写しのキュー、カリング、自動のインスタンス化、LOD | 「複数スレッドの記録と計算のキュー」、「物の多い場面（データ指向の作り直し）」、「LOD（LodGroup）」 |

### 自然

| 機能 | できること | 使い方の節 |
|---|---|---|
| 地形 | 高さの格子、8 層までの塗り分け、川の彫り込み | 「地形」 |
| 草木と岩 | 手続きの木・草・岩の形、地形への配置、草木の描画 | 「決まりで草木を散らす」、「草木を描く」、「手続きの岩の形」 |
| 水 | 水面、滝、水しぶき | [水面](#水面)、「滝」、[水しぶき（滝つぼと瀬）](#水しぶき滝つぼと瀬) |
| 天気 | 雨、雪、雷、霧、物の濡れ | [天気](#天気)、[霧（高さの霧と霧の箱）](#霧高さの霧と霧の箱)、[濡れの仕組み](#濡れの仕組み) |
| 火 | GPU の流体で動く体積の火、野火の光 | [体積の火](#体積の火)、[燃える火の光（野火）](#燃える火の光野火) |

### モデルと動き

| 機能 | できること | 使い方の節 |
|---|---|---|
| OBJ | 形と材質を読む | [モデル（OBJ）](#モデルobj) |
| PMX と VMD | MMD のモデルを、IK・表情・揺れものつきで動かす | [モデル（PMX）](#モデルpmx) |
| glTF 2.0 | 形、PBR の材質、スキン、アニメ、モーフを読む | [モデル（glTF）](#モデルgltf) |
| VRM 0.x | 表情と揺れものを動かし、MToon で描く | [モデル（VRM 0.x）](#モデルvrm-0x) |
| VRM 1.0 と VRMA | 1.0 のモデル（表情の上書き、カプセルの揺れもの、MToon 1.0）と、VRMA のモーション（人型と表情）を読む | [モデル（VRM 1.0）と VRMA](#モデルvrm-10と-vrma) |
| FBX（バイナリ 7.x） | 形、スキン、アニメを変換せずに読む | [モデルとモーション（FBX）](#モデルとモーションfbx) |
| モーションの移し | Mixamo のモーションを VRoid の VRM に当てる | [人型の移し（Mixamo のモーションを VRoid に）](#人型の移しmixamo-のモーションを-vroid-に) |

### ゲームの土台

| 機能 | できること | 使い方の節 |
|---|---|---|
| 物理 | 剛体の動きと回転、衝突、レイと形での問い合わせ | [物理（剛体）](#物理剛体)、[物理の問い合わせ](#物理の問い合わせ) |
| 入力 | キーボード、マウス、パッド。操作を名前で読む | [入力](#入力)、[パッド](#パッド) |
| 音 | WAV、MP3、FLAC、M4A、WMA の再生 | [サウンド](#サウンド) |
| UI と文字 | 画像、9 スライス、日本語の文字 | 「2D / UI（画面の画像）」、「文字」 |
| 読み込みと保存 | 裏での読み込み、場面の切り替え、JSON でのセーブと設定 | [裏の読み込みとシーンの切り替え](#裏の読み込みとシーンの切り替え)、[セーブとロード（JSON、設定ファイル、利用者のフォルダ）](#セーブとロードjson設定ファイル利用者のフォルダ) |
| 時間の演出 | コルーチンと Tween | 「コルーチン」、「Tween」 |
| 画面 | 枠なしの全画面、DPI、VSync | [全画面と DPI](#全画面と-dpi) |
| 配布 | DLL の要らない Release を zip にまとめる | 「配る（Tools/Package）」 |

### エディターと開発の道具

| 機能 | できること | 使い方の節 |
|---|---|---|
| エディターの画面 | Game と Scene の窓、階層、インスペクター、再生と停止、ギズモ | 「Debug の画面」、[ギズモ（Debug）](#ギズモdebug) |
| 場面の編集 | 場面とプレハブの保存、物の編集、元に戻す・やり直す | 「Scene のファイル（エンジン化の E2）」、「エディターの操作（エンジン化の E3）」 |
| 資産 | プロジェクトの窓、資産の窓、シェーダーの読み直し（F5） | 「プロジェクトの窓（Debug）」、「資産の窓（Debug）」、「シェーダーの読み直し（Debug）」 |
| 描画の調べ | 描画の時間、途中の的、VRAM、Render Graph の窓、パストレースの参照の絵、回帰テスト、スクリーンショット | 「描画の確かめの道具」、[撮影用の Scene（Source/Game/Scenes/Demo）](#撮影用の-scenesourcegamescenesdemo) |
| 起動を速くする仕組み | パイプラインと、変換した画像のキャッシュ | 「PSO のディスクのキャッシュと事前生成」、「画像の変換の置き場」 |

### 対応する GPU が要る機能

起動に必要な環境は、「必要な環境」にあります。下の 3 つは、対応していない GPU でもアプリは動きます。

| 機能 | 必要な GPU | 対応していないとき |
|---|---|---|
| レイトレーシングの影 | DXR 1.1 以上 | シャドウマップで描く |
| レイトレーシングの遮蔽（AO） | DXR 1.1 以上 | 遮蔽なしで描く |
| メッシュシェーダーの輪郭線 | メッシュシェーダーの段 1 以上 | 頂点シェーダーで描く |

> [!NOTE]
> この README は大きく、GitHub の画面では後ろの方が表示されません（表示は 500 KiB まで）。上の表でリンクになっていない節は、手元の `README.md` で見出しの名前を検索してください。

## 動作確認の DemoScene

動作確認の DemoScene のコードは `Source/Game/Scenes/DemoScene.cpp` にある（FW11 から写した物。3 の段のレーン P-1 で Scene がビルドに戻り、`GameMain` が最初の Scene として予約する）。置いてある物の説明は、`Source/Game/Scenes/DemoScene.h` のクラスの注釈（見本ごとの段落）と、各節の「動作確認の DemoScene」の行にある。8 の段の 8e から、DemoScene は見本の流れの Scene を作る口 `SceneFlow`（`Source/Game/SceneFlow.h`）が作り、Backspace で TitleScene、Enter で LoadingScene（DemoScene の資産を裏で読む）を通って DemoScene に戻れる（「裏の読み込みとシーンの切り替え」の節）。

`GameMain` は FW11 と同じ標準の Lit と Toon のシェーダー（9e1b からは、PBR の見本の Pbr も）を、`SceneFlow` を通して渡す（レーン R-1 で戻した。SceneFlow を通すのは 8e から）。3 の段の間に見本を外していた印（`GAME_DEMO_HAS_*`）は、4 つとも戻ったので、レーン P の P-3 で消した（`DemoScene.cpp/.h` は、FW11 の物と比べて、題名（T-2）、G キー（R-2）、`CreateModelObject` の注釈のほかは同じ）。

今の画面: 右の床に Checker を貼った箱 3 つが落ちて積み重なり、左の小さな立方体が投げ上げられて落ちるのを繰り返し、通り道の板（Trigger）が重なっている間だけ色を変える。真ん中の親子の立方体が回る（親は Checker）。傾いたカプセル、形の見本（Checker の球、トゥーンの円柱、Checker のトーラス）、Marker 2 つ（体は Checker。左は .mtl の色のまま止まってカメラを向き、右は鼻を青にして回る）、格子の箱（切り抜きと両面）、ToonBall の球 3 つ（比べる Lit の球、トゥーンの陰と加算のスフィアの橙の Toon の球、乗算のスフィアと段の付いた反射と縁の光の水色の Toon の球）、PMX の球（Toon。材質の値は .pmx から）、影を受ける地面（平面）も出る。Sun の向きの影が、地面と右の床に落ちる（人形の影も、動いた形で落ちる。R-2）。左の PMX の人形（Toon。レーン P の P-2 で戻した）は、左腕を上げ右ひざを曲げた姿勢で、上げた左腕の先で手を振り、上半身と首が動き（VMD のモーション。4 秒のループ）、右腕・頭・左足が振れ（BoneSwing）、2 秒ごとにまばたきし、4 秒のループの中で頭が赤くなって戻り（赤面。2 秒の所で最も赤い）、頭の左右の髪の房とスカートが遅れて揺れる（Jolt の剛体とジョイント）。回る親の立方体の上の奥に、加算の火花（上へ細く噴き、重力で落ちながら小さく暗くなる。ブルームでにじむ）と、アルファの煙（大きくなりながら昇る）が出る（レーン P の P-3 で戻した）。ガラスの箱の組（A が 0.4 の赤と青）は、TransparentPass がカメラから遠い順に混ぜて描く。点光源（手前の球の前の橙）とスポット（カプセルの上から地面を照らす青白い光）は、Lit・Toon・Pbr の陰に足される（LightCB）。明るい所（球のハイライト、白い格子の箱の水色の面、回る Marker の光る鼻）はブルームでにじみ、なだらかな所にはディザが掛かる（R-2）。背景は手続きの空で、上の端に空、地平線より下に地面の色が出る（カメラを上へ向けると、光の向きに太陽の円が光る。R-3）。Toon の球 2 つ（真ん中は黒に近い細い線、右は紺の太い線）、トゥーンの円柱、PMX の球、人形に輪郭線が出る（人形の輪郭線は、手足と頭の箱の角でも途切れず、動きに付いてくる。R-3）。G で、ポストの見本の値（ブルームのやわらかい膝、彩度、粒、ガンマ）を入れる・戻す（R-2）。Debug 構成では、Collider の形、Spinner の軸、床の格子、点光源の範囲の球とスポットの円錐、マウスの下のレイの当たりが、デバッグの線で出る（`DebugDraw` → `DebugLinePass`。深度を見ずに、いつも手前に描く）。BGM と、回る子の立方体の 3D のうなりが鳴る。画面の上に UI（`UiImage` と `UiText`。`SpritePass` がポストエフェクトの後に描く）が重なる: 下の端の半透明の黒い帯、その上の真ん中の青いボタン（左クリックで左上の板と字を出し入れする）、左上の暗い板と折り返しの見本の字、右上の少し回した市松模様のアイコン、上の真ん中の題名（3 の段のレーン T の T-2 で戻した）。題名の字だけは FW11 と違う（FW11 の「DirectX11 Framework のデモ」を「DirectX12 Framework のデモ」にした。FW11 の絵と比べるときは、題名の所を外す）。Debug 構成では、既定の 4 列の配置で、左の列の上に Scene の窓（編集用のカメラから見た場面が UI なしで出る。8c-2。隣のタブに途中の的の窓）、下に場面（デバッグの線と UI を含む）を出す Game の窓、その右の上に階層とプロジェクト、下に資産・「ゲームのデバッグ」・ログのタブ、右の端にインスペクターが並ぶ（8 の段の 8c-1 と配置の頼み 2026-11-25。「Debug の画面」の節）。画面の一番上の帯には再生と停止の印（▷ □ ‖ ▷|）が並び、起動したときは停止している（箱は落ちず、回る物も回らず、音も鳴らない。▷ か Ctrl + P で動き出し、□ でコードの初めの形に戻る。8 の段の 8c-2b）。「階層とインスペクター」で階層とインスペクターとギズモ、「資産の窓」で読んだ資産の表とテクスチャの縮小を出す（どちらも T-2 で戻した）。F9 で画面を PNG に撮り（Debug と Release。Debug は Game の窓の中身）、F5 で標準のシェーダーを読み直す（Debug。どちらも 3 の段のレーン T の T-1 で戻した）。F6 で積む箱と経過時間を利用者のフォルダの `demo_save.json` に書き、F7 で読み戻す（Debug と Release。8 の段の 8b。カメラは 8c-2b から書かない）。Backspace で画面が黒くなって TitleScene（紺の背景に題と案内の字）に移り、Enter で LoadingScene（「読み込み中」、バー、件数、右下の回る四角）に移って、DemoScene の資産を裏で読み終えると、黒から明るくなって DemoScene に戻る（Debug と Release。8 の段の 8e）。M で、右上のガラスの箱の組の下に glTF の見本（市松の箱と、親子の箱と格子の板）を出す・消す（Debug と Release。起動したときは消してある。8 の段の 8f）。B で、上の帯に PBR の見本（粗さ × 金属の球の列、出っ張りの板と、その下で回る glTF の箱、発光の球）を出す・消す（Debug と Release。起動したときは消してある。9 の段の 9e1b）。

| 入力（括弧は「入力」の節の操作の名前） | 構成 | 振る舞い | 持ち主 |
|---|---|---|---|
| Space、パッドの A（Beep） | Debug と Release | 短い効果音を鳴らす（「サウンド」の節） | DemoScene |
| F1（ToggleDebugLines） | Debug | デバッグの線を出す・消す | DemoScene |
| 左クリック（下の真ん中の UI のボタン） | Debug と Release | 左上の UI の板と字を出す・消す（押している間だけボタンが明るい。Alt + 左では反応しない（カメラの操作の回り込みと同じ組み合わせなので、取り合わない決まり）。「2D / UI（画面の画像）」の節） | ボタンの `UiToggleButton` |
| C、パッドの B（Hop） | Debug と Release | 奥の左のマーカーが、跳ねて 1 回転し、弾んで下りる（「コルーチン」と「Tween」の節の見本。時間の倍率は、Debug 構成の「編集 > プロジェクトの設定」の「時間」で変える） | マーカーの `HopSequence` |
| G（TogglePost） | Debug と Release | MainCamera に、ポストの見本の値（ブルームのやわらかい膝 0.5、彩度 0.5、粒 0.03、出口のガンマ 1.2）を入れる。もう一度押すと既定（起動したときの絵）に戻す（「ポストエフェクト」の節） | DemoScene |
| O（ToggleAmbientOcclusion） | Debug と Release | MainCamera の遮蔽（AO）を on / off する（「遮蔽（AO）」の節。DXR の無い GPU では Warn が 1 回出て、絵は変わらない） | DemoScene |
| T（ToggleDissolve） | Debug と Release | 左の Lit の球を、Game のシェーダーの見本（`Assets/Shaders/DissolvePS.hlsl`。縁を光らせながら溶けて戻る）に切り替える・戻す（「Game のシェーダー（Assets/Shaders）」の節。8h） | 球の `DissolveSample`（DemoScene が切り替える） |
| M（ToggleGltfSamples） | Debug と Release | glTF の見本（`Assets/Models/GltfCrate/GltfCrate.glb` の箱と、`GltfPair/GltfPair.gltf` の親子の 2 つの物）を出す・消す（起動したときは消してある。「資産（Assets）」の節の「モデル（glTF）」） | DemoScene |
| L（ToggleEnvironmentLighting） | Debug と Release | MainCamera の空から作る環境の光（9e1c）を on / off する（起動したときは off。on なら、Pbr の拡散と鏡面と Lit の拡散が、環境光の色の代わりに空の光を受ける） | DemoScene |
| B（TogglePbrSamples） | Debug と Release | PBR の見本（上の帯の、粗さ × 金属の球の列、出っ張りの板とその下で回る glTF の箱、発光の球。標準の Pbr シェーダー。濡れの仕組みの見本（濡れの列、材質の違う濡れの球の列、シャワーを通る球、シャワーの中で手を振る人形）も一緒。「濡れの仕組み」の節）を出す・消す（起動したときは消してある。9e1b） | DemoScene |
| H（ToggleComputeSamples） | Debug と Release | Game の計算シェーダーの見本（右の床の手前の左に立つ板。64 × 64 の格子の熱の広がりを、計算シェーダーで毎フレーム進め、色で描く）を出す・消す（起動したときは消してある。「Game の計算シェーダー（Assets/Shaders の *CS.hlsl、GpuCompute）」の節。9e4） | DemoScene |
| J（ToggleTerrainSample） | Debug と Release | 地形の見本（カメラの奥の 64 m 四方の丘と、川の線で彫った小川。`TerrainComponent`。1 m の枡の 32 m の塊 2 × 2 を、カメラからの距離で 4 段の LOD に替えて描く。材質は標準の Terrain のシェーダーで、草・土・岩・砂利の 4 つの層を、傾きと水際からの距離で塗り分ける。草地に、重ね表示の丸い印が出る）と、その上の草木の見本（小川の水際の石と、斜面の低木。`VegetationComponent`。視点ごとに GPU でカリングして描く）を出す・消す（起動したときは消してある。9e2n） | DemoScene |
| U（ToggleUiSamples） | Debug と Release | UI の 9 スライスと入れ子の見本（右の真ん中の、自作の枠の絵 `Assets/Textures/Ui/PanelFrame.png` を 9 スライスで伸ばしたパネル。中に、題名の字、ゆっくり回って字ごと薄くなったり戻ったりする四角、押すと回る四角を出し入れするボタン）を出す・消す（起動したときは消してある。9e4b） | DemoScene |
| I（ToggleManyLights） | Debug と Release | たくさんの光の見本（小さな色の点光源 1,024 個。影の地面のすぐ上に多く置いて、ゆっくり回す）を出す・消す（起動したときは消してある。光は、最初に出したときに作る。Debug 構成では、階層の窓で `ManyLights` を選ぶと、インスペクターで数（64〜4,096 個）、届く範囲、強さ、動かすか、光を置く箱の 2 つの角を変えられ、Game と Scene の窓の「表示」の一覧の「光の数」で、画素が回す光の数を色で見られ、「窓 > 描画 > 光」で、視点ごとの数を見られる。9e5a） | `ManyLights` の `ManyLightsSample`（DemoScene が出し入れ） |
| Y（CycleClouds） | Debug と Release | 雲の見本（9e2w の b⑤）。押すごとに MainCamera の空の雲の量を 0 → 0.35 → 0.7 → 0.95 → 0 と回す。K の時刻の見本と組み合わせて、曇りの夜（星が消える）や夕焼けの雲を見る。雲の影も地面を流れる | MainCamera の SkyComponent（DemoScene が替える） |
| K（CycleTimeOfDay） | Debug と Release | 時刻の見本（9e2w の a⑥。R の時刻の口が入るまでの確かめ用）。押すごとに 既定 → 朝 → 昼 → 夕方 → 夜（月）→ 既定 と段を回す。朝（太陽の高さ 20°）から夜の間は、`Sun` の向き・色・強さと環境光の色を段に合わせる（夜は `Sun` を月の光にして、空には地平線の下の太陽と月の向きを渡す）。既定に戻ると、見本の前の値に戻る | `Sun` の LightComponent と MainCamera の SkyComponent（DemoScene が替える） |
| N（ToggleDarkRoom） | Debug と Release | 暗い部屋の見本（カメラを囲む窓の無い部屋と懐中電灯）を出す・消す。出す間は、カメラの自動の露出と夜の青みを入れる（9e5c。起動したときは消してある） |
| P（CycleWeather） | Debug と Release | 天気の見本（天気の見た目の w2）。押すごとに Scene の天気を、晴れ → 雨 → 雪 → 霧（高さの霧）→ 雨雲の下だけの雨（カメラの右前の円の中だけ降り、そこだけ濡れる）→ 雷雨（雨と、4〜8 秒ごとに 60〜120 m 先の雷）→ 晴れと回す | `Scene::GetWeather()`（DemoScene が替える） |
| F6（SaveDemo） | Debug と Release | 積む箱 3 つの位置と回転と、経過時間を、利用者のフォルダの `demo_save.json` に書く（前の物は `.bak` に残る。MainCamera は動かさないので書かない（8c-2b）。「セーブとロード」の節） | DemoScene |
| F7（LoadDemo） | Debug と Release | `demo_save.json` を読み、積む箱と経過時間を戻す（無ければ Info。壊れていれば `.bak` から読んで Warn。8c-2b の前のセーブのカメラは読まない） | DemoScene |
| Backspace、パッドの Back（BackToTitle） | Debug と Release | 画面を暗くしてから TitleScene へ移る（LoadingScene からも。読み込みの途中なら、裏読みの持ち手を手放して取り消す。「裏の読み込みとシーンの切り替え」の節。8e） | DemoScene、LoadingScene |
| Enter、パッドの X（StartDemo） | Debug と Release | TitleScene から、画面を暗くしてから LoadingScene へ移る（DemoScene の資産を裏で読み終えたら、DemoScene へ。8e） | TitleScene |
| Esc（Quit） | Release | 終わる（Debug と Development のエディターでは何もしない。エディターは「ファイル > 終わる」、窓の ×、Alt + F4 で閉じる。「Debug の画面」の節の「再生と停止」） | GameMain |
| F9、パッドの Start（Screenshot） | Debug と Release | 画面を PNG に撮る（Debug は Game の窓の中身。「表示」で途中の的を出していれば、その絵。実行ファイルの隣の `Screenshots/`。「描画の確かめの道具」の節） | GameMain |
| F11（ToggleFullscreen） | Debug と Release | 全画面（枠なしの最大化）にするか戻す（「全画面と DPI」の節。停止の間も効く） | GameMain |
| Alt + Enter | Debug と Release | 全画面にするか戻す（Engine の窓が受けるので、ゲームの Enter（StartDemo）にならない。`WindowDesc::m_isAltEnterFullscreenEnabled` で切れる） | `Engine::Window` |
| F5（ReloadShaders） | Debug | Engine の標準のシェーダーと Game のシェーダーを、元の .hlsl から読み直す（「シェーダーの読み直し（Debug）」の節） | GameMain |
| Ctrl + P | Debug | 再生と停止を行き来する（一時停止の間に押しても停止になる。停止すると、再生を押した時の形にコードから作り直す。「Debug の画面」の節の「再生と停止」。8c-2b） | `Engine::PlayModeToolbar` |
| Ctrl + Shift + P | Debug | 再生の間に、一時停止と再開を行き来する | `Engine::PlayModeToolbar` |
| Ctrl + Alt + P | Debug | 一時停止の間に、1 フレーム進める | `Engine::PlayModeToolbar` |
| 矢印キー、十字キー、左スティック（Move） | Debug と Release | 手前の橙の点光源を XZ の面で動かす（上で奥へ、右で右へ。斜めでも速さは同じ。倒し方が 1 のとき毎秒 2 m。「入力」の節の Axis2D の見本） | DemoScene |
| Scene の窓の絵の上のマウスと、右ボタン + キー | Debug | Scene の窓の編集用のカメラを動かす（「カメラの操作」の節の表のとおり。Game の窓の MainCamera は 8c-2b から動かない） | `Engine::SceneViewPanel` |
| F、階層のダブルクリック | Debug | インスペクターで選んだ物へ、Scene の窓の編集用のカメラを寄せる（Scene の窓が隠れていても。「カメラの操作」の節の「選んだ物へ寄る」） | `SceneDebugPanel` |
| 左ドラッグ（ギズモの取っ手） | Debug | インスペクターで選んだ物を動かす・回す・大きさを変える（「ギズモ（Debug）」の節） | `SceneDebugPanel` の `Engine::TransformGizmo` |
| Q / W / E / R（右ボタンを押していない間） | Debug | 道具を手・移動・回転・大きさに切り替える（手の間はギズモを出さず、Scene の窓の絵の左ドラッグで平行移動する。停止と一時停止の間はどの窓が前でも、再生の間は Scene の窓が前のときだけ効く。選んだ物が無くても効く。「ギズモ（Debug）」の節。Q は 8c-2c で足した） | `SceneDebugPanel` |
| X（右ボタンを押していない間） | Debug | ギズモの移動と回転の軸を、ワールドとローカルで切り替える（効く条件は Q / W / E / R と同じ。「ギズモ（Debug）」の節） | `SceneDebugPanel` |
| パッドの Y、LB、RB、スティックの押し込み、右スティック、トリガー | ― | 操作には使わない。「窓 > 分析 > 入力の様子」（Debug 構成）に状態が出る（「パッド」の節） | ― |

## テストの Scene と起動の Scene（Source/Game/Scenes/Tests）

新しい機能の手の確かめは、要件ごとのテストの Scene で行う（規範 FW12-SCN-001）。DemoScene・撮影用の Scene・ほかの要件のテストの Scene には足さない。同じ物を使う要件は、同じテストの Scene を共有してよい。

- 置き場と名前: `Source/Game/Scenes/Tests/` に `<要件>TestScene.h/.cpp`（例: `PunctualShadowTestScene`）。`Engine::Scene` を直に継ぎ、その要件に要る物だけを置く。形とシェーダーと字体は、撮影用の Scene の材料 `PhotoKit` を `TestContext` で借りる。
- 説明: テストの Scene は、OnLoad で 1 つの GameObject に `TestSceneHelp`（`Source/Game/Scenes/Tests/TestSceneHelp.h`）を付け、Scene の名前とキーが何をするかの文を入れる。Debug の Game の窓の絵の左上に、撮影用の Scene の説明と同じく重ねて出る（F9 の写真には写らない。帯の「説明」で消せる）。
- 操作: テストの Scene の操作は、組 `Tests`（`GameMain::RegisterInputActions`）の名前で読む（読むのはテストの Scene だけ）。同じキーを違う名前に結んであり、どの名前を読むかは Scene ごとに違う。`TestCamera1`（1）と `TestCamera2`（2）は、カメラを Scene の用意した 1 つ目・2 つ目の置き場所へ移す。`TestVariant1`〜`4`（1〜4）は形の切り替え、`TestNextCamera`（C）はカメラを Scene の用意した次の置き場所へ移す。カメラは Scene が自分で持つ（`MainCamera` と `SceneViewCameraController`）。
- 今あるテストの Scene: `PathTraceTestScene` パストレースの試験（パストレースの PT3）。答えの決まった 2 つの場面で、Debug の「表示」の「パストレース（参照）」の「絵」が 1.0 に見えるかを見る。白い炉（1）: 空も太陽も無く環境光が一様な白で、白い Lit の球・金属でない球（粗さ 0・0.5・1）・金属の球（粗さ 0・0.5・1）・金属が半分の球が、どれも 1.0 に見える。積分球（2）: 内側を向いて見る両面の Lit の球（基本色 0.5・発光 0.5）の中で、どこを見ても 1.0 に見える（解析解 発光 ÷ (1 − 基本色)）。ラスターの絵は答えと合わない（環境光の近似と、照り返しが無いため）
- 今あるテストの Scene: `PunctualShadowTestScene` 点の光とスポットの影、光の模様（9 の段の 9e5b）。夜の床と壁に箱・球・柱・草木の株を置き、影ありのスポット A、模様だけのスポット B、影ありの点光源 C で照らす。1 A の向き（箱 → 柱 → 球）、2 影の印、3 影ありのスポット 16 個の輪（枠が足りなくなる）、4 A を近づける。C で正面 → 真上 → 床の近く。切り替えた後の状態はログに Info で出る
- 今あるテストの Scene: `MaterialEditTestScene` Material の資産の編集（エンジン化の E2 の R1〜R7）。球と立方体が資産 `MaterialEditTestRock` を一緒に使い、トーラスが `MaterialEditTestMoss` を使う。▷ □ の戻し、場面の切り替えと閉じる時の確かめ、保存して終わるを手で見る。プロジェクトの窓で Material の資産を選んでインスペクターで直して保存する事（M1・M2）も、この Scene で見る。キーの動きは無い
- 今あるテストの Scene: `InputRebindTestScene` キーの割り当ての Engine の手順（`InputBindingRules`・`InputBindingStore`・`InputRebinder`）。▷ の間だけ、字の画面で、オプションを開く操作（既定 Esc）と戻る操作（Esc に固定）を分けた試しの割り当てを替える（↑↓ 行、←→ 札、Enter 聞く、Delete 消す、F2 既定、F3 保存、F4 読み直す）。組 `Tests` でなく自分の `InputActions` と `SaveStore`（利用者のフォルダの下の `InputRebindTest/`）を持つので、見本の操作と `input_bindings.json` は変わらない
- 今あるテストの Scene: `ObjectCreateTestScene` 物を作った直後に、階層のその行が名前の欄になる事（エディターの作ると名前の C1）。カメラと光と床と、子を作る試しの親 `Group`（子 `GroupChild`）だけを置く。キーの動きは無い
- 今あるテストの Scene: `PathTraceEnvironmentTestScene` パストレースの環境の重点と光の選び（パストレースの PT4）。1 環境: 低い太陽の空と環境の光が on で、灰色の床と白い拡散の球と粗さ 0.3・0.7 の金属でない球。Debug の「表示」の「パストレース（参照）」の帯の「環境の引き方」（MIS・次イベント推定だけ・BSDF だけ）を替えても、平均は同じでノイズだけが違う。2 光 32 個: 太陽と環境光を 0 にし、環境の光を off にして、床の上の点とスポット 32 個だけで照らす（絵の経路は別名の表から候補を引いて 1 つに絞る）
- 足し方: `TestSceneId` に種類を、`TestSceneCatalog.cpp` の表に名前と定義のファイルを、`CreateTestScene` に作り方を足す。表の順に、プロジェクトの窓の「場面」の「テスト」の組（最初から開いている）に並ぶ。表が空のうちは、組を出さない。
- 起動の Scene（Debug と Development だけ）: 起動の引数 `--scene=<名前>` で、最初に開く Scene を選ぶ。名前は「場面」に並ぶ名前（`TitleScene`・`LoadingScene`・`DemoScene`・撮影用の `Demo<名前>Scene`・テストの `*TestScene`）。引数が無ければ DemoScene。知らない名前なら、ログに Error を 1 行（使える名前の一覧つき）出して DemoScene で始める。`=` が無い・値が空・2 回あるときも、Error を出して DemoScene で始める。Release は引数を読まない。性能と描画の回帰テストの組の `scene` があれば、そちらが先。
- 例: `Build/x64/Debug/DirectX12_Framework.exe --scene=DemoPbrScene`（Visual Studio では、プロジェクトのプロパティの「デバッグ > コマンド引数」に `--scene=<名前>` を書く）。

## 撮影用の Scene（Source/Game/Scenes/Demo）

ポートフォリオの作品ページの写真を撮るための Scene（撮影用の Scene）。技術の項目ごとに 1 つずつある（25 個）。動作確認の DemoScene とは別で、DemoScene・TitleScene・LoadingScene のコードと絵は変えない。作りは、DirectX11_Framework の撮影用の Scene（`ShowcaseScene`）と同じ形にそろえてある（Scene の切り替えと、札を出さないことが違う）。Scene は `Source/Game/Scenes/Demo/`（規範 FW12-SCN-002）、共通の部品は `Source/Game/Photo/`（土台は `PhotoScene`、キーの司令は GameMain が持つ `PhotoController`、一覧は `PhotoSceneCatalog`）。

- 切り替え: Debug 構成で、プロジェクトの窓の「場面（C++ のクラス）」の「撮影」の組（最初は畳んである）の `Demo<名前>Scene` を選んで「この場面に切り替える」を押す（DirectX11_Framework の ← → の代わり。Release には切り替える口が無い）。起動の引数 `--scene=Demo<名前>Scene` でも、その Scene で起動する（「テストの Scene と起動の Scene」の節）。起動したときの場面は、引数が無ければ DemoScene のまま
- 画面に重ねる物: 無い（DirectX11_Framework の札（Scene の名前と使えるキー、切り替えた後の状態を、画面の下に数秒出す）は出さない）。Scene の名前、使えるキー、数字のキーで切り替えた後の状態、カメラの置き場所の番号は、Debug 構成の Game の窓の絵の左上に重ねて出す（ImGui で重ねるので、F9 の写真には写らない。Game の窓の帯の「説明」で消せる。最大表示の間は出ない。配置の頼み 2026-11-25 の問 D3）
- 比べのキー: 数字のキー 1〜5 で、その Scene の見せ方を 1 つずつ切り替える（on と off を同じカメラで撮り比べる。下の表。テンキーの数字は使わない）。切り替えは、一時停止の間も効く（`PhotoController` が、Scene の Update でなく `GameMain::OnUpdate` で読むため）
- カメラ: どの Scene の MainCamera にも `Engine::SceneViewCameraController` を付けてある（「カメラの操作」の節の操作。Game の窓の絵の上で、再生の間に動かせる）。入ったときの視点は、下の表の「写す物」が入る向き。C で、用意した置き場所へ順に移る（動かした後でも、用意した構図へ戻れる）
- 撮り方: Game の窓の上の帯の「撮る大きさ」で 1280 × 720 か 1920 × 1080 を選び、F9 で撮る（ImGui の入らない PNG が、実行ファイルの隣の `Screenshots/` にできる。「Debug の画面」の節の「撮る大きさ」）。撮る前に、Game の窓の上の帯の Gizmos（デバッグの線）を切る（光の範囲などの線も、Game の窓の中身なので PNG に写る）。比べの 2 枚は、一番上の帯の一時停止（‖。Ctrl + Shift + P）で止めてから、F9 → 数字のキー → F9 の順に撮る（変わるのは、そのキーの設定だけ。動く物は時間だけで決まる）。止める時を合わせるには、1 フレーム進める（▷|。Ctrl + Alt + P）を使う。絵を大きく見ながら撮るときは、最大表示（Shift + Space。「Debug の画面」の節の「最大表示」）にする（数字のキーと C と F9 は、最大表示の間も効く）
- 人形の置き場所: 人形の写る Scene には、空の GameObject `DollSlot_*` を置いてある（階層の窓で見える。今は何も描かない）

| 番号 | Scene | 写す物 | 数字のキー |
|---|---|---|---|
| 1（2・13 も） | `DemoShowcaseScene` 全体 | 金属と粗さの違う球、空を映すトーラスの像、発光の柱と球、柱の弧と積んだ箱の影、格子の箱、法線マップの板、空。描画のパスの流れ（途中の的の窓）と、エディターの画面も、この Scene を画面ごと撮る | 1 遮蔽（AO）、2 シャドウマップ ⇄ レイの影、3 ブルーム、4 出口の曲線（S 字 ⇄ 切るだけ） |
| 3 | `DemoRecordingScene` 複数スレッドの記録 | 影を落とす物を 2,500 個。「窓 > 分析 > プロファイラー」を開いて、画面ごと撮る | 1 並べて記録する（on / off） |
| 4 | `DemoRayShadowScene` レイトレーシングの影 | 格子の箱、切り抜きの葉と柵、細い柱と横木の影を、低い太陽で長く落とす | 1 シャドウマップ ⇄ レイの影、2 太陽の高さ（26° ⇄ 52°） |
| 5 | `DemoAoScene` レイトレーシングの AO | 部屋の角、積んだ箱、柱と床 | 1 遮蔽（AO）、2 太陽（消すと、環境光と AO の濃淡だけになる） |
| 6 | `DemoOutlineScene` メッシュシェーダーの輪郭線 | Toon のトーラス・箱・円柱・球の輪郭線 | 1 輪郭線、2 殻の作り方（メッシュシェーダー ⇄ 頂点シェーダー。絵は同じ） |
| 7 | `DemoHdrScene` 線形の色と HDR | 強い発光の球、日なたの白い板、金属の球、小屋の中の暗い箱。露出は固定 | 1 切るだけ、2 肩、3 S 字（出口の曲線を選ぶ）、4 ブルーム |
| 8 | `DemoPbrScene` PBR と法線マップ | 粗さ 5 × 金属 5 の球の並びと、出っ張りの板に横からの光（C で並び・板・斜め） | 1 通常、2 法線、3 粗さ、4 金属（材質の値を色で見る表示を選ぶ） |
| 9 | `DemoMsaaScene` MSAA | 斜めの細い棒の柵、少し傾けた薄い板、格子の箱、輪郭線の球、トーラス。PNG を 2〜4 倍に拡大して比べる | 1 MSAA（4x ⇄ なし）、2 FXAA |
| 10 | `DemoDx11Scene` DirectX11 版から移した描画 | 遠くまで続く柱の列と影（影の段 4、影の距離 120 m）、ブルームの灯り、火花と煙の粒、輪郭線の Toon の物、日本語の字と UI の HUD | 1 UI を出す・消す、2 ブルーム、3 火花と煙、4 輪郭線 |
| 11 | `DemoDissolveScene` ゲーム側のシェーダー | 溶ける見本を 3 つ、溶け方の時を周期の 3 分の 1 ずつずらして（いつ止めても 3 つとも違う）。縁がブルームでにじむ。溶けている間は影を落とさない | 1 溶けるシェーダー ⇄ 元の Lit、2 回す・止める |
| 12 | `DemoGltfScene` glTF のモデル | 台の上に並べた glTF のモデル（リポジトリの見本 3 つと、利用者のフォルダの `photo_gltf.json` に書いたモデル） | 1 回す・止める |
| 12 | `DemoLoadingScene` 読み込み中の画面 | 「読み込み中」の字、バー、件数、回る印（`DemoGltfScene` のモデルを裏で読む。再生の間に進む） | 1 途中（6 割）で止める ⇄ 進める（読み終えると `DemoGltfScene` へ） |
| 14 | `DemoPhysicsScene` 物理の傾きと転がり | 傾いた板（20°）の上の立方体（まっすぐ置いて、傾いて面で載る）・細長い箱と立てたカプセル（倒れる）・球（転がる）、床に 5 段積んだ箱（崩れずに眠る）、跳ねる球。再生して撮る | 1 置き直す、2 摩擦（0.5 ⇄ 0.1）、3 回転を止める（どの軸にも回らず、まっすぐのまま載る。比べ用）、4 落とす球の跳ね返り（0.6 ⇄ 0） |
| 頭の絵・サムネイル | `DemoClassroomScene` Classroom | Blender の公式のデモファイル Classroom（Christophe Seux、CC0）の教室を元の大きさで。窓のブラインドから差す日の光の縞の影、天井の蛍光灯、黒板、木の机と金属の脚。空から作る環境の光（9e1c）で日の当たらない所も照らす。C で 4 か所（Blender の場面のカメラ、教室の後ろから、窓ぎわの机、黒板の側の角から） | 1 レイの影 ⇄ シャドウマップ、2 遮蔽（AO）、3 出口の曲線（S 字 ⇄ 切るだけ）、4 MSAA（4x ⇄ なし） |
| 桜とたき火 | `DemoSakuraScene` 桜とたき火 | ユーザーの絵から。草の生えていない土の開けた所（半径 6 m）に桜が 1 本、花の位置からひらひら散って光を受ける 3D の花びら、幹の左手前のたき火（体積の火 `FireVolumeComponent`。焦げて割れ目が赤く光る薪 9 本の寄せ掛けから立つ炎、照らされて昇る煙、流れに沿って舞う火の粉、熾きと灰の山、割れた石の輪、炎の熱で揺れる橙の明かり。「体積の火」の節）、周りの草、奥の山。桜は手続き生成の木（`PhotoSakuraAssets`）、地面は 2 枚の地形（近くは実行時に作る土の絵（色・法線・遮蔽と粗さ）、砂利、草の層、割れた形の石、地面に積もった花びらの板、遠くは 380〜720 m 先の山並みと森）、草は背の高い草と低い草の 2 種。材料は重いので、この Scene を初めて開いたときに 1 回だけ作る（Debug で約 25 秒）。草木の風の揺れと、大気散乱と雲は、それぞれの段が入った後に on にする。C で 4 か所（絵と同じ正面、たき火に寄った所、桜を見上げる所、引いて山を背にした所） | 1 時間（昼・夕方・流れる（1 日 4 分））、2 花びら（なし・ふつう・多い）、3 風（なし・弱い・強い。花びら・火の粉・煙が流れる）、4 影（レイの影 ⇄ シャドウマップ） |
| 7（カリングと LOD） | `DemoLodScene` カリングと LOD | 約 140 m 四方の地面に、球とトーラスを 55 × 55（3,025 個）の格子に少しずらして並べ、`LodGroup` で 3 段（分け方 48 → 16 → 6）にする。粗い段は角が見える。C で 3 か所（地面の高さ、見下ろし、遠く） | 1 LOD の段の色分け、2 視錐台のカリング（絵は同じ。描く数と切った数は Game の窓に重ねた説明）、3 LOD の品質の偏り（1 → 0.5 → 2）、4 物の数（3,025 ⇄ 6,050） |
| 9（UI） | `DemoUiScene` UI | デモの題名や説明の板なしで、① 9 スライス（大きさの違う 4 枚、枠の倍率 0.5・1・2 の 3 枚、枠だけの 1 枚）、② 入れ子（親の板の中の子の板・字・ボタン）、③ 四隅と真ん中に付けた体力の帯・地図の枠・字の板・3 つの見た目のボタン（通常・指が乗った・押している）。背景は暗い青灰の床と、空に近い色で薄く塗った遠い柱 | 1 見せる物（全部 → ① → ② → ③。① と ② は 1 つだけのとき真ん中に大きく）、2 入れ子の親（元 → 回す 15° → 縮める 0.7 倍 → 透明 0.4）、3 ① の枠の倍率（1 → 2 → 0.5）、4 基準の解像度（1920 × 1080 ⇄ 1280 × 720） |
| 4（人形） | `DemoCharacterScene` 人形 | 直径 6 m の灰色の丸い台に、利用者のフォルダの `photo_characters.json` に書いた人形（X Bot と VRoid など。3 体まで。2 体目が真ん中）を横 1 列に並べ、同じ動きをその場で付ける（腰の前後と左右の移動を 0 にした写し。VRoid には人型の移し）。昼の空と太陽 35°。人形が無ければ台だけで、説明の行に案内を出す。C で 4 か所（全員、右の人形の顔と髪、足元の影、右の人形の腕と胴） | 1 動き（歩く → 回る → 止める。止めるは歩きの決まったフレーム）、2 揺れもの（on ⇄ off）、3 影（シャドウマップ ⇄ レイの影）、4 VRM の材質（MToon ⇄ PBR）、5 腕の押し出し（自動 ⇄ 切る） |
| パストレース | `DemoPathTraceReferenceScene` パストレースの見本 | 灰色の板の上に、拡散の球と、粗さの違う銅の金属の球 2 つ（0.3 と 0.6）。太陽・点の光（暖色）・スポット（青み）で照らし、空・環境光・影・AO なし（直接光だけ）。Debug の「表示」の「パストレース（参照）」の「光だけ（影なし）」と、ラスターの「光だけ」を同じカメラで撮って数で比べる場面（パストレースの PT2）。C で 2 か所（全体、金属の球） | 1 通常、2 光だけ |
| パストレース | `DemoPathTraceRoomScene` パストレースの部屋 | 手前の開いた箱の部屋（白い床・天井・奥の壁、赤い左の壁、緑の右の壁）に、白い背の高い箱と低い箱、低い箱の上に磨いた金属の球。天井の近くの点光源（影あり）と、天井の発光の板。空なし。ラスターと、パストレース（壁の色の照り返しと、板の面の光）を同じカメラで撮り比べる。パストレースは Game の窓の帯のサンプルの数が目標に届いてから撮る。C で 2 か所（正面、寄り） | 1 通常 ⇄ パストレース（Debug と Development だけ。使えない GPU では通常のまま） |
| 点の光とスポットの影 | `DemoPunctualShadowScene` 点の光とスポットの影 | 夜の中庭（暗い石の床と奥の壁、右の低い壁）に、箱・柱・球・低い柵。影を落とす暖かい色のスポットと橙の点光源、奥の壁へ向けた模様（`Textures/CookieFlashlight.png`）付きの青みのスポット（影なし）。C で 2 か所（全体、奥の壁の模様） | 1 影 on ⇄ off（スポットと点光源）、2 模様 on ⇄ off |
| 作品 1 の 1 | `DemoSkyScene` 大気の空 | 桜とたき火の Scene の草地と遠い山と森（桜とたき火は置かない。地形と森はその材料を借りる）の上の大気の空。太陽は小さな円、夜は星と月 | 1 時間（昼 → 夕方 → 夜）、2 雲（なし → 薄い → 厚い）、3 霞、4 雲の影、5 雲の描き方（2D → 積雲 → 積乱雲。内蔵の GPU では、いつも 2D）。カメラの 4 番目は積乱雲を見る向き |
| 作品 1 の 2 | `DemoWaterScene` 水面と滝 | 崖の上の小川が滝になって落ち、下の池に溜まって手前へ流れ出る地形（川の線で彫る。材料は GameMain が `PhotoKit::m_loadWaterAssets` で作る）に、水面、滝の幕、滝つぼのしぶきと霧 | 1 水（水の無い彫った地形と比べる）、2 しぶきと霧、3 昼 ⇄ 夕方 |
| 作品 1 の 3 | `DemoWetnessScene` 濡れ | 石の台の上に、布・木・石・金属・肌の 5 つの物（どれも Wetness と流れを持つ）と、奥に濡れ 0〜1 の 5 段の球 | 1 乾き ⇄ 濡れ、2 雨（乾いた所から濡れていき、筋と水滴が流れる）、3 濡れの 5 段 |
| 作品 1 の 4 | `DemoWeatherScene` 天気 | 大気の空の Scene と同じ遠景の草地に、小屋と石と手続きの木（コナラとスギ） | 1 天気（晴れ → 雨 → 雪 → 霧 → 雷。雷は 4 秒ごと。雷のときは空の露出を下げる）、2 風、3 雷をすぐ落とす、4 稲妻を止める ⇄ 戻す（毎フレーム落とし直すので、稲妻の形は替わる） |
| 作品 1 の 5 | `DemoFireScene` 体積の火 | 夜の開けた所のたき火（桜とたき火の Scene と同じ形）と、照らされる切り株・腰掛けの丸太・木の幹・石。夜は月 | 1 火、2 風（なし・弱い・強い）、3 夜 ⇄ 夕方 |
| 作品 1 の 6 | `DemoLightsScene` たくさんの光 | 柱の並ぶ暗い広間の床の近くに、小さな色の点光源（`ManyLightsSample`）。ほかの点光源は置かない（1 つの視点の上限 4,096） | 1 光の数（0 → 256 → 1,024 → 4,096）、2 光を回す ⇄ 止める |

- しくみ: Scene は `PhotoScene`（`Source/Game/Photo/PhotoScene.h`）の子で、物を組む `BuildScene` と、数字のキーの `OnVariantKey`（見せ方を 1 つ切り替え、`ShowStatus` で切り替えた後の状態の文を入れる）を書く。キーは操作の組 `Photo`（`PhotoVariant1`〜`4` と `PhotoNextCamera`。撮影用の Scene の間だけ有効。`GameMain::RegisterInputActions`）で、`PhotoController` が読む。Scene から届かない RenderSystem の設定（MSAA の数、材質の値を色で見る表示、並べて記録、視錐台のカリング）と LOD の品質の偏りは、Scene が `GetRenderOverrides` で頼み、`PhotoController` が当てて、撮影用の Scene を出るときと終了の前に元へ戻す（切り替えた値を `settings.json` に残さない）。今の Scene の名前とキーの説明と状態は、Game の窓の絵の左上に重ねて出す（`GameMain` が `Application::SetGameViewOverlayTextSource` で渡す。F9 の写真には写らない）
- `photo_gltf.json`（利用者のフォルダ。無ければ見本の 3 つだけ）: `{ "format": "photo_gltf", "version": 1, "data": { "models": [ "<Assets からの相対パス>", ... ] } }`。手元にだけ置くモデル（`Assets/Private/`）のパスを、コミットするコードに書かないための形（規範 FW12-AST-001。DirectX11_Framework は起動の引数で渡す）。モデルは、境界の箱を台の上の 1 辺 1.3 m に収めて置く（24 個まで）
- Classroom（`DemoClassroomScene`）の部屋: git に入れない手元の資産。配布元（Blender の Demo Files）の .blend を、LT12 の `tests/tools/export_classroom.py`（Blender 4.5 の `--background --factory-startup --disable-autoexec` で回す。古い Cycles の材質を Principled に置き換え、窓のガラスを外し、テクスチャを 1024 まで縮めて glTF にする）で `Assets/Private/Classroom/` に書き出し、利用者のフォルダの `photo_classroom.json`（`{ "format": "photo_classroom", "version": 1, "data": { "model": "Private/Classroom/Classroom.gltf" } }`）にパスを書く。無ければ Warn を 1 回出して空だけの Scene になる（「撮影」の見出しに書き方が出る）。部屋は裏で読み、読み終えたフレームに置く（Debug で 10 秒ほど）。灯りは、元の .blend の太陽（レイの影）と、天井の蛍光灯の位置の下向きのスポット 6 個、黒板の灯り、窓ぎわの弱い補いの灯り 3 個（影なし）
- 使えない GPU: レイの影と AO（DXR）、メッシュシェーダーの輪郭線は、対応していない GPU では今までどおり Warn を 1 回出して、シャドウマップ・AO なし・頂点シェーダーの輪郭線で描く（数字のキーを押しても絵は変わらない）
- 簡易にしているところ: 撮影用の Scene へは Debug のプロジェクトの窓からだけ入れる（キーで順に回す口と、Release で起動の Scene を選ぶ口は無い）。カメラは、一時停止と停止の間は動かせない（Scene の Component が進まないため。再生に戻して動かす）。絵の基準（確かめの絵）は持たない（見栄えのために値を直すので。起動して Error と Warn が無いことだけを確かめる）。人形（FBX と VRM）、メッシュレットを色分けする表示、途中の的を並べて見る表示、空からの環境の光は、まだ入っていない

## 資産（Assets）

Game が読むファイル（テクスチャ、モデル、音、Game のシェーダー。資産）の置き方と読み方。Engine が使う標準のシェーダーは `EngineAssets/` にあり、AssetManager を通さない（Game のシェーダーは `Assets/Shaders/` に置き、`AssetManager::LoadShader` で読む。「Game のシェーダー（Assets/Shaders）」の節。8h）。Debug の道具の絵（アイコン）は `EngineAssets/Editor/Icons/` にあり、Debug の出力にだけ写す（配る zip には入れない。作り方と出どころは `EngineAssets/README.md`。8c-2c）。

- 置き場所: リポジトリのルートの `Assets/` の下（例: `Assets/Textures/Checker.png`、`Assets/Models/Marker/Marker.obj`）。ビルドのときに、実行ファイルの隣の `Assets/` に写り、AssetManager はそちらを読む（写り方と、消したファイルが出力に残ることは「ビルドの設定」の節）
- 読み方: Scene と Component からは `GetServices().GetAssetManager()`、GameMain からは `GetAssetManager()`（`Engine::Application`）で AssetManager を取り、テクスチャは `LoadTexture`、モデルは `LoadModel`（形と、`.mtl`・PMX・glTF・FBX の材質から作った Material の束）か `LoadMesh`（形だけ）で読む（`Engine/Graphics/Resources/AssetManager.h` を include する）。Scene の `OnLoad` で読む。`LoadModel` の束は、`MeshRenderer::SetMesh` と `SetMaterials` に `std::move` で渡す。`LoadMesh` の Mesh は `MeshRenderer::SetMesh` で付け、Game が作った Material を `SetMaterial` で付ける（テクスチャは `Material::SetBaseColorTexture` で Material に貼る）。テクスチャの色に Material の基本色を掛けて描く（基本色を白にすると、絵のままの色になる）

```cpp
// Scene の OnLoad の中（m_litShader は、DemoScene と同じく GameMain から受け取る Lit のシェーダー）
Engine::AssetManager& assets = GetServices().GetAssetManager();

// .mtl の色とテクスチャごと読む。読めなければ Error を出し、m_mesh は nullptr（何も描かない）
Engine::Model model = assets.LoadModel("Models/Marker/Marker.obj", m_litShader);
if (Engine::Material* nose = model.FindMaterial("Nose")) { // .obj の usemtl の名前で探す
    nose->SetBaseColor(Engine::Vector4(0.2f, 0.45f, 1.0f, 1.0f)); // LoadModel は呼ぶたびに Material を作るので、この物だけが変わる
}
Engine::GameObject& marker = CreateObject("Marker");
Engine::MeshRenderer& renderer = marker.AddComponent<Engine::MeshRenderer>();
renderer.SetMesh(std::move(model.m_mesh));
renderer.SetMaterials(std::move(model.m_materials)); // サブメッシュごとに 1 つ（同じ順）

// 形だけを読み、Game が作った Material を 1 つ付ける（.mtl は読まない）
auto material = std::make_shared<Engine::Material>(m_litShader, Engine::Vector4(1.0f, 1.0f, 1.0f, 1.0f));
material->SetBaseColorTexture(assets.LoadTexture("Textures/Checker.png")); // 読めなければ nullptr。そのときは基本色だけで描く
Engine::GameObject& plainMarker = CreateObject("PlainMarker");
Engine::MeshRenderer& plainRenderer = plainMarker.AddComponent<Engine::MeshRenderer>();
plainRenderer.SetMesh(assets.LoadMesh("Models/Marker/Marker.obj")); // 読めなければ nullptr。そのときは何も描かない
plainRenderer.SetMaterial(std::move(material)); // Material を 1 つ付けると、モデル全体がその色とテクスチャになる
```

- パスの書き方: `Assets` からの相対パスで書く（`LoadTexture`、`LoadMesh`、`LoadModel` で同じ）。先頭に `Assets/` を付けない（付けると「ファイルが無い」の Error に、外すように書き添える）。区切りは `/` でも `\` でもよい。英字の大文字小文字は区別しない（`textures/checker.png` も同じファイル）。`..` で `Assets` の外に出るパスと、`C:/...` や `/...` のようなルートの付いたパスは、Error を出して読まない
- コミットする資産のファイル名とフォルダ名は ASCII にする。日本語にするときは、`u8"テクスチャ/赤.png"` か `L"テクスチャ/赤.png"` のように書く（ふつうの `"..."` では、止まるか、別の文字に化けて「ファイルが無い」になる）。`Assets/Private/` の中のファイル名は、元の名前のままでよい（「再配布できない素材」の項目）。`.mtl` に書いたテクスチャの名前は、`.mtl` を UTF-8 で書けば、日本語などでもよい（「材質（.mtl）と LoadModel」の節）
- 同じファイルを何回読んでも、使われている間は同じ Texture か Mesh が返る（ファイルを読み直さない。`LoadMesh` と `LoadModel` も、同じ `.obj`、`.pmx`、`.gltf`、`.glb`、`.fbx`、`.vrm` なら同じ Mesh を返す）。誰も使わなくなったら、そのとき解放される。`LoadModel` の Material は、呼ぶたびに新しく作る（`.mtl` は、Mesh が使われている間は最初の `LoadModel` で読んだ中身を Mesh のキャッシュの項目が覚えていて、読み直さない。`.mtl` の Error も 1 回だけ。8e から。PMX の材質の値も、Mesh と一緒に覚えたものを使う）
- Scene を切り替えると、前の Scene だけが使っていたテクスチャと Mesh は解放され、新しい Scene でまた読む。読み直したくないものは、GameMain が `GetAssetManager().LoadTexture(...)` か `GetAssetManager().LoadMesh(...)` で読んで `shared_ptr` を持っておき、`OnFinalize` で手放す（終わるときに手放していないテクスチャか Mesh があると、AssetManager が Warn を出す）。次の Scene の資産を、切り替える前に裏で読んでおくときは、`RequestPreload` の持ち手を `Scene::RequestScene(scene, handle)` に渡す（持ち手は、次の Scene の `OnLoad` が済むまで資産を持つ。「裏の読み込みとシーンの切り替え」の節。8e）
- 読めなかったとき: Error のログを出して nullptr を返す（`LoadModel` は、`m_mesh` が nullptr で `m_materials` が空の `Model` を返す）。止まらない（何が読めないかは「テクスチャ」、「モデル（OBJ）」、「材質（.mtl）と LoadModel」、「モデル（PMX）」、「モデル（glTF）」、「モデルとモーション（FBX）」の節）。ログは Visual Studio の出力の窓に出る（デバッガーを付けずに起動すると見えない）ので、Debug 構成では、インスペクターの MeshRenderer に、Mesh の頂点と三角形の数（「Mesh: 頂点 42、三角形 20」か「(Mesh なし)」。サブメッシュが 2 つ以上なら「、サブメッシュ 3」が付く）と、テクスチャの大きさ（「テクスチャ: 256 x 256」か「テクスチャ: なし」。透ける画素（アルファが 255 でない画素）のあるテクスチャには「（透ける画素あり）」が付く）を出す。Material が 2 つ以上なら、「表示する Material」の欄で番号を選ぶと、その番号のサブメッシュの三角形の数、色、テクスチャを出す。読めなかったことは覚えないので、呼ぶたびに Error が出る
- 出どころの表: コミットする資産を足したら、同じコミットで `Assets/README.md` の表に、ファイル、作り方か入手元、ライセンスを書く（FW12-AST-001）。コミットしてよいのは、自作のものと、規約が再配布を許すものだけ
- 音: WAV と、MP3・FLAC・M4A・WMA（8g）を `AssetManager::LoadSound` で読む（拡張子で、WAV の読み手か Media Foundation かを分ける）。置き場所とパスの書き方は、テクスチャとモデルと同じ（読める形と鳴らし方は「サウンド」の節）
- 字体: `AssetManager::LoadFont(L"Yu Gothic UI")` で、Windows のシステムのフォントの字体を開き、字のアトラス（`Engine::Font`）にする（`Assets/` のファイルは読まない。同じファミリーと太さは、使われている間は同じ Font。誰も持たなくなると、字のアトラスごと消える。「文字」の節）
- 再配布できない素材: 規約が再配布を許さない素材（MMD のモデルなど）と、許すかが分からない素材は、`Assets/Private/<名前>/` に、元の規約の文書と一緒に置く。`.gitignore` で git の対象から外れる（追跡するのは `Assets/Private/README.md` だけ）。ほかの資産と同じく `Assets` からの相対パスで読めるが、その中を指すパスはコミットするコードと文書に書かない（試す行は、コミットする前に消す。FW12-AST-001）。ビルドの出力にも写るので、出力のフォルダはそのまま人に渡さず、「配る（Tools/Package）」の節の台本で作った zip を渡す（台本は `Assets/Private` を入れない。置き方と注意は `Assets/Private/README.md`）

### テクスチャ

- 動作確認の DemoScene: 回る親の立方体と積む箱に、市松模様の `Assets/Textures/Checker.png` を貼る
- 色とデータ（9e1a から）: `LoadTexture(path)` は色の絵として読む（既定の `Engine::TextureColorSpace::Color`。場面の物は線形の値で読み、ミップも光の量で平均する）。法線や粗さのような、値そのものに意味がある絵は `LoadTexture(path, Engine::TextureColorSpace::Data)` で読む。同じパスを両方で読むと別の Texture になり、資産の窓にも 2 行出る（「色の扱い（線形の色と HDR）」の節）
- 読めなかったとき（パスの誤り、ファイルが無い、画像でない、大きすぎる）: nullptr のまま `SetBaseColorTexture` に渡してよく、そのときは基本色だけで描く（テクスチャの無い Material と同じ色）
- 読める形式: Windows の WIC が読めるもの（PNG、JPEG、BMP、GIF の 1 枚目、TIFF、WebP など。拡張子ではなく中身で見分ける）。DDS、TGA、EXR、HDR は読めるとは考えない（使わない）。色はいつも 8 ビットの RGBA にし（16 ビットの PNG も 8 ビットになる）、ミップを作る（D3D12 には GenerateMips が無いので、CPU の 2×2 の箱フィルタで 1×1 まで作って全部の段を写す）。1 辺が 16384 を超える画像は読めない。画素の値は見た目の色（sRGB の値）として扱い（色の絵は、場面の物が sRGB の形式で読んで線形の値にする。9e1a から）、PNG の色の情報（sRGB、gAMA、iCCP）は使わない
- 透ける画素: テクスチャの CPU の段（`TryPrepareTextureData`。ミップを作る所。裏読みなら働き手のスレッド。8e）で、アルファが 255 でない画素があるかを 1 回だけ調べて覚える（`Texture::HasTransparentPixels`。`LoadModel` が材質のアルファの使い方を選ぶのに使う。「材質（.mtl）と LoadModel」の節の「テクスチャのアルファ」）。Game が画素から作るテクスチャも同じ。見つけたら止めるので、全部が不透明の画像がいちばん時間がかかる（4096 × 4096 で Release 7 ms ほど、Debug 13 ms ほど。2026-10 に開発の PC で測った値）
- 簡易にしているところ: 読むのはメインのスレッドだけで、裏での読み込みと、ファイルを変えたときの読み直し（ホットリロード）は無い。Material に貼れるテクスチャは、基本色、トゥーン、スフィアと、9e1b からの PBR の 4 枚（法線マップ、金属と粗さ、遮蔽、発光。Pbr のシェーダーが使い、法線マップと発光は MToon も使う）の 7 枚（トゥーンとスフィアは Toon と MToon のシェーダーが使う。「Material の描き方（両面、切り抜き、半透明）」の節の「標準のシェーダー」）で、サンプラーは 2 種類（線形で繰り返す s0 と、線形で端を伸ばす s1）。テクスチャのアルファは、Material を切り抜き（`Engine::AlphaMode::Cutout`）にしたときの画素の捨て方と、混ぜて描くとき（`Engine::AlphaMode::Blend` か、基本色の A が 1 未満）の透明度と、発光のマスク（`Engine::EmissionMask::BaseColorAlpha`。アルファの使い方によらず読む）に使う（「Material の描き方（両面、切り抜き、半透明）」の節の「切り抜き」「半透明」「発光」）。JPEG の向きの情報（EXIF）は見ない。色の絵のミップは光の量で平均する（9e1a から。前はガンマのまま平均して、遠くの模様が少し暗くなった。データの絵は値のまま平均する）。大文字小文字を区別しないのは英字の A〜Z だけ（全角の英字は区別する）

### モデル（OBJ）

- 動作確認の DemoScene: 自作の `Assets/Models/Marker/Marker.obj` を 2 つ `LoadModel` で置く（体は市松模様、鼻は橙、台は灰）。1 つは前を、読み込んだときのカメラの位置へ向け、1 つは鼻だけを青にして回す
- 読めるのは、OBJ のファイルの形（位置、法線、UV）と、`.mtl` の材質（`LoadModel` だけ。「材質（.mtl）と LoadModel」の節）。`LoadMesh` と `LoadModel` は拡張子が `.obj`、`.pmx`、`.gltf`、`.glb`、`.fbx`、`.vrm` のファイルだけを読み（英字の大文字小文字は区別しない。`.pmx` は「モデル（PMX）」の節、`.gltf` と `.glb` は「モデル（glTF）」の節、`.fbx` は「モデルとモーション（FBX）」の節、`.vrm` は「モデル（VRM 0.x）」の節）、ほかの拡張子（`.3ds` など）は Error を出して読まない
- `LoadMesh` は材質（`.mtl`）を読まない（`.mtl` が無くても何も言わない）。Mesh は `usemtl` の材質の名前ごとのサブメッシュに分かれるが、Game が作った Material を 1 つ付ければ、モデル全体がその Material の色とテクスチャになる。`.mtl` の色とテクスチャを使うなら `LoadModel` で読む
- 置き方: モデルごとにフォルダを作り、`Assets/Models/<名前>/` に、`.obj`、`.mtl`、そのモデルだけが使うテクスチャをまとめる（例: `Assets/Models/Marker/`）。`LoadModel` は、`.mtl` が指すテクスチャを読んで Material に貼る（`LoadMesh` で読むときは、テクスチャを `LoadTexture("Models/<名前>/<ファイル名>")` で読み、Material に貼る）
- Blender の書き出しの設定（File > Export > Wavefront (.obj)）: Path Mode のほかは既定のままでよい（Forward Axis が -Z、Up Axis が Y、Scale が 1、UV Coordinates と Normals に印。Materials の Export に印）
  - Blender では、モデルの前を -Y に向けて作る（Front の視点（テンキーの 1）で正面が見える形）。+Y を前にして作ると、モデルの前が `Transform::Forward()` の逆になり、`LookAt` で背中を向ける
  - 凹んだ面（4 角形以上で、内側にへこんだ角のある面）があるときは、Triangulated Mesh に印を付けて、三角形に分けて書き出す
  - テクスチャを貼ったモデルは、テクスチャをモデルのフォルダ（`Assets` の中）に置き、Path Mode を Relative にして書き出す（既定の Auto は、書き出し先のフォルダの外のテクスチャを、ルートの付いたパスで `.mtl` に書く。ルートの付いたパスは `LoadModel` が読めない）
  - 透かさないテクスチャの画像は、島の外（UV の無い所）もアルファを 255 にして保存する（アルファの要らない画像は RGB で保存する）。アルファが 255 でない画素が 1 つでもあると、`LoadModel` はその材質を混ぜて描き（`Engine::AlphaMode::Blend`）、深度を書かないので、物の中の前後が崩れることがある（「材質（.mtl）と LoadModel」の節の「テクスチャのアルファ」）
- 座標の変換: OBJ（Blender の書き出し）は右手系、このフレームワークは左手系（Y が上、前が +Z）。`LoadMesh` と `LoadModel` は読むときに、位置と法線の X の符号を変え、三角形の順を逆にし、UV の V を `1 - v` にする（OBJ の UV は左下が原点、D3D は左上が原点）。そのため、モデルの前（OBJ の +Z。Blender で -Y に向けた側）は `Transform::Forward()` と同じ向きになり、`GetTransform().LookAt(target)` でモデルの前が target を向く。大きさは変えない（1 を 1 メートルとみなす。大きさは Transform で変える）
- 読める OBJ の範囲
  - `v`（4 つ目から後の値（`w`、頂点の色）は使わない）、`vt`（v の値が無ければ 0）、`vn`（長さを 1 に直す）、`f`（`v`、`v/vt`、`v//vn`、`v/vt/vn` の 4 つの形。角が 3 つ以上の面。番号は正の番号と、負の番号（`-1` はすぐ上の頂点））
  - 行のどこにあってもよい `#` の注釈、空行、先頭の UTF-8 の BOM、LF と CRLF、空白とタブ、数の先頭の `+`
  - `usemtl`（その後の面の材質の名前。名前ごとのサブメッシュにする）、`mtllib`（`LoadModel` が読む `.mtl` の名前）
  - `o`、`g`、`s`、`l`、`p`、曲面の語（`cstype` など）、知らない語は、ログを出さずに読み飛ばす
  - `vt` の無い角の UV は (0, 0) にする。`vn` の無い面は、面の向きから平らな法線を作る
  - 4 角形以上の面は、最初の角から扇形に三角形に分ける
  - 角の番号の組（`v`、`vt`、`vn`）が同じなら、1 つの頂点にまとめる（`vn` の無い面は、平らな法線を持つので、面ごとに別の頂点にする）。サブメッシュをまたいでも、同じ頂点を使う
- サブメッシュ: `usemtl` の名前ごとに 1 つにまとめ、名前が最初に出た順に並べる（同じ名前が何度出ても 1 つ。面の無い名前は入れない）。最初の `usemtl` より前の面と、名前の無い `usemtl` の後の面は、名前の空の 1 つにまとめる（ほかの名前と同じく、最初に出た所に並べる）。名前は書いたまま（UTF-8 のバイトのまま）比べる
- 読めなかったとき（パスの誤り、読めない拡張子、ファイルが無い、ファイルを読めない、形の誤り、Mesh を作れない）: 形の誤り（番号が 0 か範囲の外、数でない値（`3x`、`1,5`）、`nan`・`inf`・大きすぎる数（`1e40`。0 に近すぎる `1e-50` などは 0 として読む）、数の足りない `v`・`vt`・`vn`、角の書き方の誤り（`1/`、`1//`、`/2` など）、1 つの面の中で形が混ざっている、角が 2 つ以下の面、長さ 0 の `vn`、行の継続（行末の `\`）、面が 1 つも無い）があれば、ファイル全体を読まず、パスと行の番号（面が 1 つも無いときは行の番号なし）と理由を Error に書く。nullptr のまま `SetMesh` に渡してよく、そのときは何も描かない
- 凹んだ面: 扇形に分けると裏返る三角形ができる面があると、ファイルごとに Warn を 1 回出す（その面の数と、最初の面の行の番号）。読むのは止めず、崩れたまま描く。Blender で Triangulated Mesh に印を付けて書き出し直す
- 簡易にしているところ: 読めるモデルは OBJ、PMX、glTF、FBX、VRM 0.x だけ（PMX は骨でスキンでき、VMD のモーションの骨とモーフのキーで動かせる。スキンのある FBX は、FBX のモーションで動かせる。PMX と VMD の範囲は「モデル（PMX）」の節、glTF の範囲は「モデル（glTF）」の節、FBX の範囲は「モデルとモーション（FBX）」の節）。1 つの `.obj` の中の物体（`o`、`g`）は、全部 1 つの Mesh にまとまる（分かれるのは材質ごとのサブメッシュだけ。物体ごとに動かすなら、別の `.obj` に書き出す）。凹んだ面は崩れることがある。行の継続、曲面、線、点は読まない。面に 1 つでも誤りがあれば、ファイル全体を読まない。法線の無い面は平らに見える（スムーズのグループは使わない）。インデックスは 32 ビットだけ。Mesh はローカルの境界の箱（休みの姿勢の頂点の最小と最大）を持つ（選んだ物へ寄るときにだけ使う。「カメラの操作」の節）。読むのはメインのスレッドだけで、Debug 構成では遅い（四角形 10 万枚・15 MB の OBJ の解析に 1.3 秒ほど。Release では 0.2 秒ほど。2026-10 に開発の PC で測った値）

### 材質（.mtl）と LoadModel

- `LoadModel(path, shader)` は、形（Mesh）と、サブメッシュごとの Material の束 `Engine::Model`（`Engine/Graphics/Model.h`）を返す。`m_materials` はサブメッシュと同じ数と順で、`.mtl` の材質から、引数のシェーダー（`Engine::StandardShader::Lit` か `Engine::StandardShader::Toon`。「Material の描き方（両面、切り抜き、半透明）」の節の「標準のシェーダー」。DemoScene は GameMain から受け取る Lit と Toon を渡す。nullptr はアサートで止まる）で作る
- Mesh とテクスチャは共有し（2 回目からは `.obj`、`.pmx`、`.gltf`、`.glb` を読まない）、Material は呼ぶたびに新しく作る。そのため、1 つの物の色を変えても、ほかの物は変わらない。同じ `Model` の Material を 2 つの MeshRenderer に渡すと共有になるので、分けたいなら `LoadModel` をもう一度呼ぶ
- MeshRenderer には `std::move` で渡す（`Model` を持ち続けると、Material の持ち主が増える。インスペクターの共有の知らせは MeshRenderer の数で数えるので、知らせには出ない）
- `FindMaterial(name)`: `.obj` の `usemtl` の名前か、PMX の材質の日本語の名前（UTF-8。`/utf-8` でビルドしているので、`FindMaterial("顔")` と書ける）か、glTF の材質の `name`でサブメッシュを探し、その番号の Material を返す（無ければ nullptr。同じ名前が 2 つ以上なら最初のもの）。返すのは所有しないポインタなので、持ち続けるなら `m_materials[i]` の `shared_ptr` を写す
- `.mtl` で読むもの: `newmtl`、`Kd`（基本色の RGB）、`d`（基本色のアルファ。1 が不透明）、`Tr`（`d` の無い材質だけ、アルファを `1 - Tr` にする。`d` があれば、書いた順によらず `d` を使う）、`map_Kd`（基本色のテクスチャ）。ほかの語（`Ns`、`Ka`、`Ks`、`Ke`、`Ni`、`illum`、`map_Bump`、`map_d` など）と知らない語は、ログを出さずに読み飛ばす。キーは書いたまま比べる（`map_kd` は知らない語になる）
- トゥーン、スフィア、輪郭線: `.mtl` に語が無いので読まない（MTL の球の反射マップ `refl -type sphere` も、足すか掛けるかを書けないので読まない）。Toon のシェーダーで読んだモデルの Material を `FindMaterial` で探し、Game のコードで `SetToonTexture`、`SetSphereTexture`、`SetSphereMode`、`SetOutlineEnabled`、`SetOutlineColor`、`SetOutlineSize` を呼ぶ（「Material の描き方（両面、切り抜き、半透明）」の節の例。PMX は材質の値から入る。「モデル（PMX）」の節）
- `Kd` の色: Blender と同じく線形の値として読み、sRGB の式でガンマの値に直す（このフレームワークの Material の色の欄は見た目の色（sRGB の値）で持ち、シェーダーへ書く所で線形に戻す。「色の扱い（線形の色と HDR）」の節）。Blender の色の窓で 16 進の値を `808080`（128 の灰色）にすると、`.mtl` には `Kd 0.215861` と書かれ、読むと 128 に戻る。手で `.mtl` を書くときも、線形の値で書く（`Kd 0.5` は 188 になる）。数は 1 つ（RGB を同じ値にする）か 3 つで、0〜1 に収める。`Kd` が無ければ白（Blender は、基本色にテクスチャを貼った材質には `Kd` を書かない）
- `map_Kd`: `.mtl` のフォルダからの相対パス（区切りは `/` でも `\` でもよく、空白を含んでもよい。前後の `"` は外す）。`-o`、`-s` などの選択肢は使わずに読み飛ばす（`.mtl` ごとに Warn を 1 回）。ルートの付いたパス（`C:/...`、`/...`）は読めない（Error。Blender の書き出しで Path Mode を Relative にする）。`..` で `Assets` の外に出るパスは、`LoadTexture` と同じく Error になる
- `mtllib`: `.obj` のフォルダからの相対パス（何行あってもよい。行の残り全部を 1 つの名前にするので、空白を含んでもよい。前後の `"` は外す）。同じ名前の材質が 2 つの `.mtl` にあれば、先に読んだものを使う
- 文字: `.obj` と `.mtl` は UTF-8 で書く（Shift-JIS などは対象にしない）。テクスチャの名前は日本語や中国語でもよい。材質の名前はバイトのまま比べる。Shift-JIS では、名前によってファイル全体が読めない（2 バイト目が `\` と同じ値の字があると、行の継続とみなす）。`#` を含む名前とパスは読めない（注釈とみなす）
- アルファ: 基本色のアルファ（`d`、または `1 - Tr`）が 0 以下の Material は描かない（MMD の表情の材質のように、アルファで出し入れするもの）。`FindMaterial` で探して A を 0 にすれば、そのサブメッシュは描かれなくなる。0 < A < 1 は、不透明の物を描いた後に、後ろの色と混ぜて描く（「Material の描き方（両面、切り抜き、半透明）」の節）。Game が作った Material も同じで、`Engine::Vector4()`（A が 0）の色で作った Material は描かれない
- テクスチャのアルファ: `map_Kd` のテクスチャに透ける画素（アルファが 255 でない画素）が 1 つでもある材質は、`Engine::AlphaMode::Blend` にする（A が 1 でも、テクスチャのアルファで後ろの色と混ぜて描く。MMD の表情の材質のように、なだらかなアルファで重ねる絵が、A を 0 から 1 にしたときにやわらかく出る）。透ける画素の無いテクスチャの材質と、テクスチャの無い材質は `Engine::AlphaMode::Opaque` のまま。`d` ではモードを変えない（`d` が 1 未満の材質は A で混ぜて描き、透ける画素の無いテクスチャか、テクスチャの無い材質なら、A を 1 に戻すと不透明で描く）。画像全体で調べるので、島の外だけが透明な画像の材質も混ぜて描かれ、深度を書かないので、物の中の前後が崩れることがある。そのときは、画像の島の外を不透明にして保存し直すか、`FindMaterial` で探して `SetAlphaMode(Engine::AlphaMode::Opaque)` にする（Debug 構成では、インスペクターのテクスチャの行に「（透ける画素あり）」が出て、「アルファの使い方」の欄で `Opaque` に直して試せる）
- 欠けたとき（どれも Error か Warn を出し、形は描く。1 つの原因につき 1 回だけ出す）:
  - `.mtl` が無い、読めない、形の誤り（行の番号を出す）、`mtllib` のパスがルート付きか `Assets` の外、`mtllib` の名前が正しくない UTF-8: その `.mtl` の材質は白
  - `usemtl` の名前が、どの `.mtl` にも無い（`mtllib` が無いときも）: その材質は白（数と最初の 3 つの名前を、Error に 1 回出す。読めなかった `.mtl` があるときは、その Error が原因を伝えるので出さない）
  - テクスチャが無い、読めない（同じテクスチャを指す材質がいくつあっても、Error は 1 回）、`map_Kd` のパスがルート付きか正しくない UTF-8（行の番号を出す）: 基本色だけで描く
  - 名前の空のサブメッシュ（最初の `usemtl` より前の面）: 白（ログは出さない）
  - `.obj` が読めない: `LoadMesh` と同じ Error を出し、空の `Model` を返す（そのまま MeshRenderer に渡してよく、何も描かない）
  - Warn: `d` が無く `Tr` でアルファを決めた材質（`.mtl` ごとに 1 回。`Tr` を不透明度の意味（`Tr 1` が不透明）で書くツールの材質は消えるので、`d` を書く）、`map_Kd` の選択肢
- Material の番号（MeshRenderer）: `SetMaterials` はサブメッシュの番号の順に 1 つずつ設定する。番号の無いサブメッシュと nullptr の番号は 0 番の Material で描き、0 番も無ければ描かない。`SetMaterial`（1 つ）は一覧を 1 つにするので、全部のサブメッシュがその Material で描かれる。サブメッシュより後ろの Material は使わない
- 描く順: 不透明の物は、Material を作った順に描く（1 つのモデルの中は、`.mtl` ではなく `.obj` の材質の順）。同じ Material の中は、Mesh を作った順、同じ Mesh の中はサブメッシュの番号の順にまとめて描く（同じ Mesh の物を 1 回の描画にまとめる自動のインスタンス化のため。「物の多い場面（データ指向の作り直し）」の節）。実行中に新しく作った Material に替えた番号は、不透明の物の最後に描かれる。深度は LESS_EQUAL で比べるので、同じ位置に重ねた不透明の面では、後に作った Material が勝ち（替えた番号は、重ねた材質の上に出る）、同じ Material なら後に作った Mesh が勝つ（Material と Mesh は、作った順の番号の下位のビット（Material は 24 ビット、Mesh は 12 ビット）で並べるので、Mesh を 4,096 個作るごとに順が一巡する）。混ぜて描く物（A が 1 未満か `Engine::AlphaMode::Blend`）は、不透明の物を全部描いた後に、物ごとにカメラから遠い順で描き、1 つの物の中はサブメッシュの番号の順（`.obj` の材質の順）のまま描く
- `.mtl` の無い OBJ に、自分で作った Material を付けるなら、`LoadMesh` を使う
- 簡易にしているところ（PMX の材質は「モデル（PMX）」の節）: `.mtl` から読むのは `Kd`、`d`、`Tr`、`map_Kd` だけ（鏡面、放射、法線のマップ、PBR の値、トゥーン、スフィア、輪郭線、`map_Kd` の選択肢は使わない）。`.mtl` には両面、切り抜き、混ぜ方の語が無いので、`LoadModel` の Material はいつも片面で、切り抜きにしない（両面の材質は裏から見ると抜け、テクスチャのアルファで画素を捨てない。両面と切り抜きは、`FindMaterial` で探して設定する。「Material の描き方（両面、切り抜き、半透明）」の節）。アルファの使い方（`Engine::AlphaMode::Opaque` か `Engine::AlphaMode::Blend`）は、テクスチャに透ける画素があるかだけで決める（`map_d` は読まない）。`.mtl` は `LoadModel` のたびに読み直し、読めなかったことは覚えない（ログも毎回出る）。Material の名前の登録簿は無い。大きなテクスチャ（4096 × 4096 など）も、そのままミップ付きで読む

### モデル（PMX）

- 読めるもの: MMD の PMX 2.0 と 2.1 の、頂点（位置、法線、UV、エッジ倍率（輪郭線の太さに掛ける））、面、テクスチャの表、材質、頂点の重み（BDEF1/2/4。SDEF は BDEF2、QDEF は BDEF4 として読み、Warn を出す）と骨（`Engine::Animator` でポーズを置くと、スキンして描く。この節の「骨とスキン」）、モーフ（頂点、材質、グループ。ほかの種類（骨、UV、追加 UV、フリップ、インパルス）は名前だけを持ち、数えて Warn を出す）と、表示枠の「表情」の並び（モーフの表は `Mesh::FindMorphs()`。モーフの無いモデルと骨の無い Mesh は空。`Engine::Animator` の `SetMorphs` に渡すと、重みで当たる。この節の「骨とスキン」の「表情（モーフ）」）、剛体（形、大きさ、位置、向き、付く骨、衝突のグループと当たるグループの印、質量、移動と回転の減衰、反発、摩擦、演算）とジョイント（つなぐ 2 つの剛体、位置、向き、移動と回転の制限、移動と回転のばね）（物理の表は `Mesh::FindPhysics()`。剛体の無いモデルと骨の無い Mesh は空。剛体とジョイントは、骨、モーフ、表示枠の節が読めたときだけ持つ）。骨の節が壊れたファイルは、Error を出して骨とモーフと物理の表無しで読む。モーフの節が壊れたファイルは、Error を出してモーフと物理の表無しで読む。表示枠の節が壊れたファイルは、Warn を出して、表情の並びを、当てる種類（頂点、材質、グループ）のモーフの番号の順にし、剛体とジョイントは読まない（物理の表無し）。剛体とジョイントの節が壊れたファイル（表示枠の節の直後で終わるファイルも）は、Error を出して物理の表無しで読む。柔らかい体（2.1）は読まない（ジョイントの後で読むのをやめるので、その後ろの節だけが壊れたファイルも読める）。文字は UTF-16 と UTF-8 のどちらでもよく、番号の大きさ（1、2、4 バイト）もどれでもよい
- `LoadModel(path, toonShader)` で、形と、材質ごとの Material を読む。Game は GameMain から受け取る Toon のシェーダーを渡す（Lit を渡しても読めるが、トゥーンとスフィアは使われない。輪郭線は出る）。`LoadMesh` は形だけを読む。Mesh は PMX の材質ごとのサブメッシュに分かれ、順は PMX の材質の順

```cpp
// m_toonShader は、DemoScene と同じく GameMain から受け取る Toon のシェーダー
Engine::Model hero = assets.LoadModel("Models/Hero/Hero.pmx", m_toonShader); // 形と、PMX の材質の値（両面、トゥーン、スフィア、輪郭線など）が入る
if (Engine::Material* face = hero.FindMaterial("顔")) {                      // PMX の材質の日本語の名前（UTF-8）で探す
    face->SetOutlineSize(0.3f);                                              // 直したい所だけ、setter で直す
}
```

- 骨とスキン: PMX の Mesh は骨の表（`Mesh::FindSkeleton()`。骨の無い Mesh は空）も持つ。同じ GameObject に `Engine::Animator` を付け、`SetSkeleton` で同じ骨の表を渡すと、MeshRenderer が Animator の骨の行でスキンして描く（Animator が無いか、骨の表が違えば、スキンせずに描く。Animator を付けない物の描き方は変わらない）

```cpp
Engine::Model doll = assets.LoadModel("Models/PmxDoll/PmxDoll.pmx", m_toonShader);
Engine::GameObject& object = CreateObject("Doll");
Engine::Animator& animator = object.AddComponent<Engine::Animator>(); // 骨のポーズを持つ。隣の MeshRenderer は、この行でスキンして描く
animator.SetSkeleton(doll.m_mesh != nullptr ? doll.m_mesh->FindSkeleton() : nullptr); // 読めなければ骨無し（SetSkeleton(nullptr)）
animator.SetMorphs(doll.m_mesh != nullptr ? doll.m_mesh->FindMorphs() : nullptr);     // モーフの表（SetSkeleton の次に。重みは全部 0 で始まる）
Engine::MeshRenderer& renderer = object.AddComponent<Engine::MeshRenderer>();
renderer.SetMesh(std::move(doll.m_mesh));
renderer.SetMaterials(std::move(doll.m_materials));
if (const std::optional<std::uint32_t> arm = animator.TryGetBoneIndex("左腕")) { // 骨の日本語の名前（UTF-8）で探す
    // 左腕を上げる（このフレームワークの軸では Z の周りの負の角度。MMD の Z +60 度に当たる）
    animator.SetBoneRotation(*arm, Engine::Quaternion::FromAxisAngle(Engine::Vector3::Forward(), Engine::Math::ToRadians(-60.0f)));
}
if (const std::optional<std::uint32_t> blink = animator.TryGetMorphIndex("まばたき")) { // モーフの日本語の名前（UTF-8）で探す
    animator.SetMorphWeight(*blink, 1.0f);                                               // 目を閉じる（ふつうは 0〜1。次の LateUpdate で当たる）
}
```

  - ポーズ: `SetBoneRotation` と `SetBoneTranslation` で、骨ごとに、休みの姿勢からの回転と移動（親の空間。骨の休みの位置が回転の中心）を置く。`ResetPose` で全部の骨を休みの姿勢に戻す。骨は名前（同じ名前が 2 つ以上なら番号の小さい方）か PMX の番号で指す
  - 時間: ポーズは Update で置く。Animator は LateUpdate で、ポーズが変わったときだけ計算し（物理で揺らす物は毎フレーム。この節の「揺れもの」）、描くときはそのフレームの値になる（ほかの Component の LateUpdate で置くと、付けた順によっては 1 フレーム遅れる）。Animator を無効にすると、最後に計算したポーズのまま描く。モーションのキーのある骨は、Animator が LateUpdate の最初にモーションの値で置き換えるので、Update で置いても効かない（この節の「モーション（VMD）」）。モーションの時刻は Time の倍率を掛けた deltaTime で進み、Animator を無効にすると止まる
  - 角度の軸: 回転は、このフレームワークの軸（Transform と同じ）。MMD の値とは x と z の符号が逆になる（MMD で左腕を Z の周りに +60 度上げる回転は、Z の周りの -60 度）
  - 回転の付与（D 骨など）と変形階層の順は当てる
  - IK: 足ＩＫ、つま先ＩＫ などの IK は、計算の順で IK の骨の番に CCD で解く（足ＩＫ の骨を動かすと、足首が付いてきて、ひざが曲がる。D 骨は付与で付いてくる）。読み込んだモデルの IK は、既定で全部 on。IK の骨ごとに `SetIkEnabled` で切れ（`if (const std::optional<std::uint32_t> ik = animator.TryGetBoneIndex("左足ＩＫ")) { animator.SetIkEnabled(*ik, false); }`。切った IK のリンクは骨のポーズ（FK）のまま動く）、`IsIkEnabled` で読む。`SetSkeleton` は全部を on に戻すので、`SetIkEnabled` は `SetSkeleton` の後に書く。`ResetPose` はポーズだけを戻し、IK の on/off は変えない。IK が解いている間、IK のリンクに置いた回転は、ひざ（1 つの軸だけに角度の制限があるリンク）では最初の 1 回の向き（どちらへ、どれだけ回すか）にだけ効き（ひざの角度は 0 から解く）、ほかのリンク（足など）では解き始めの値になる。ポーズも on/off も変わらないフレームでは解き直さない（同じ入力からはいつも同じ結果になる）
  - 表情（モーフ）: `SetMorphs` に Mesh のモーフの表（`Mesh::FindMorphs()`）を渡し、`SetMorphWeight(番号, 重み)` で重みを置く（番号は PMX のモーフの番号。`TryGetMorphIndex` で日本語の名前（UTF-8。同じ名前が 2 つ以上なら番号の小さい方）から引き、`GetMorphWeight` で読む）。`SetMorphs` は全部の重みを 0 にするので、重みは `SetMorphs` の後に置く（`SetSkeleton` はモーフの表と重みを変えないので、`SetSkeleton` の次に `SetMorphs` を呼ぶ）。重みは有限の値ならそのまま受ける（0〜1 の外も。有限でない値と範囲の外の番号はアサートで止まり、何もしない）。`ResetPose` は重みを変えない。重みはポーズと同じく Update で置き、Animator が LateUpdate で、重みが変わったときだけ当てる（変わらないフレームは、差分を足し直さない。GPU への写しは、描くフレームごとに 1 回行う。この節の「頂点モーフ」）。モーションにキーのあるモーフは、コードで置いた重みよりモーションの重みが勝つ（この節の「モーション（VMD）」の「モーフ」）
  - モーフの種類: 頂点モーフ（位置に、差分 × 重みを足す。法線は変えない）、材質モーフ、グループモーフ（子のモーフに「グループの重み × 子の重み」を配る）。ほかの種類（骨、UV、追加 UV、フリップ、インパルス）は、重みを置いても何も変わらない
  - 頂点モーフ: Animator が差分を足した列（`Engine::MorphOffsetStream`。物ごと）を持ち、MeshRenderer が描く要求に貸す。スキンの版のシェーダー（LitSkinnedVS、OutlineSkinnedVS）が、スロット 3 の差分を位置に足してからスキンする（輪郭線も付いてくる。輪郭線の技法が MeshShader の物（7 の段の 7b）は、OutlineSkinnedMS が同じ差分を、アップロードのリング全体の生の SRV（`GraphicsDevice::GetUploadRingSrvIndex`）と、リングの頭からの位置と列の大きさ（`MeshletCB`。差分の無い物は無い印で 0）で読む。スロット 3 は置かれるが読まない）。GPU への写しは、`RenderSystem::Draw` が BeginFrame の後に、フレームに 1 回、差分の列を UploadRing へ写す（`MorphOffsetStream::PrepareGpu`。差分が変わらないフレームも写す。D3D11 の DYNAMIC のバッファと違い、リングの区画は数フレームの後に上書きされるので、前のフレームに写した番地は使えない）。スキンの要求を描くパスの `SkinnedDrawBindings` が、その番地をスロット 3 に置く（差分の無い物と、そのフレームに写せなかった物には、リングに書いた 0 の float3 をストライド 0 で置く）
  - 材質モーフ: 同じ GameObject の MeshRenderer の Material（`MeshRenderer::GetMaterials()` の番号。番号が無いか nullptr の材質には当てない）の、基本色（RGBA）、輪郭線の色（RGBA）、輪郭線の太さだけに当てる（反射色、環境色、テクスチャ・スフィア・トゥーンの係数は使わない）。値は 元の値 × 乗算 + 加算 で、乗算はモーフの経路（直に置いた重みと、グループの重み × 子の重みのそれぞれ）ごとに「1 から値への補間」を掛け、加算は 値 × 重み を足す。基本色の A と輪郭線の色の A は 0〜1 に、太さは 0 以上に収める（A が 1 未満になれば混ぜて描き、0 なら描かない。MMD の表情の材質と同じ）。元の値は、その材質に効く材質モーフの重みが全部 0 の状態から変わるときに Material から写して覚え、効く重みが全部 0 に戻ったとき、`SetMorphs` を呼んだとき、当てる条件が外れたとき、Animator を取り除いたときに書き戻す。効いている間に Game とインスペクターでその 3 つの値を直しても、重みが変わると、覚えた元の値から作り直した値で上書きされ、書き戻すときも覚えた元の値に戻る（効いていない間は触らない）。1 つの MeshRenderer の 2 つの番号に同じ Material を置いても、二重には当たらず、書き戻すと元の値に戻る（当てる値は後の番号のものになる）。1 つの Material を 2 つの物で共有すると、片方の表情がもう片方にも移り、書き戻しても元の値に戻らないことがある（`LoadModel` は呼ぶたびに Material を作るので、ふつうは起きない）
  - モーフを当てる条件: 頂点モーフも材質モーフも、MeshRenderer の Mesh の骨の表とモーフの表が、どちらも Animator に渡したものと同じときだけ当たる（`Animator::CanApplyMorphsTo`。片方だけが効く形にはならない。`SetSkeleton` で別の骨の表にするか、`MeshRenderer::SetMesh` で別の Mesh にすると、材質は元の値に戻り、合う形に戻すと当て直す）
  - 描き方（D3D12）: スキンの要求（骨の行のある描く要求）は、Material のシェーダーのスキンの版（Lit・Toon・Unlit は LitSkinnedVS。`Shader::LoadSkinnedVariant`）で描く（PSO の鍵の `PipelineStateKey::m_isSkinned`。スキンの版の無いシェーダーなら、スキンせずに描き、Warn を 1 回出す）。描く部品が持つ `SkinnedDrawBindings` が、スロット 2 に Mesh のスキンの重みを、b4 に骨の行（UploadRing から `SkinCB` の丸ごと 48 KB を 256 の境界で切り出し、使う行だけを写して、ルート CBV で置く）を、スロット 3 に頂点モーフの差分を置く。資源を持たないので、FW11 の `SkinPaletteBuffer` と、パスの終わりにスロットを外す `EndPass` は無い。UploadRing の区画は 1 フレームに 16 MiB（DOD-1 の ③ で 4 MiB から上げた）で、人形 1 体の DemoScene の Debug では、1 フレームに約 230 KB を使う（232,016 バイト。4 MiB の区画の約 5.5%。3 の段の R-3 の時点。骨の行は描くパス（影、不透明、輪郭線）ごとに 48 KB、差分は約 11 KB）
  - インスペクター（Debug 構成）: Animator の欄で、骨の数、骨を選ぶ欄（「番号: 名前」）、選んだ骨の親、変形階層、付与、IK（IK の骨なら、ターゲット、回数（256 を超えれば「256 で止める」）、単位角、リンクごとの骨と角度の制限の文、「IK を解く」の欄、前の計算（回数と残りの距離。off ならターゲットとの距離）。モーションが on/off を決める IK の骨なら「この IK の on/off はモーションが決める（欄で直しても、次のフレームに戻る）」。データが使えない IK の骨なら、解かないことの 1 行。on の IK のリンクなら、欄の回転が解き始めにしか効かないことの 1 行）、回転（度）、移動（移動できる骨だけ）を出して直せる。「骨を線で出す」で、骨から親への線と、選んだ骨の軸を出す（既定は off）。モーションを付けているときだけ、モーションの名前とパス、トラックの数（当たった数）、キーの数、長さ（フレーム）、骨に無い名前（あれば数とキーの数と最初の 5 つ）、IK の on/off のトラックの数（あるときだけ。当たった数）、モーフのトラックの数（あるときだけ。当たった数と、モーフに無い名前（あれば数とキーの数と最初の 5 つ））の文と、「再生する」「フレーム」「ループ」「速さ」（−4〜4。負は逆に再生する）の欄を出し、選んだ骨がモーションで動く骨なら「この骨はモーションが動かす（欄で直しても、次のフレームに戻る）」を出す。`CrossFadeMotion` で混ぜている間は、モーションの欄の前に「混ぜ: 前のファイルの名前（割り込みの後は「混ぜ始めの姿勢」）→ 次のファイルの名前（外す途中は「なし」）、重み、経過と混ぜる秒数」の 1 行を出す（外す途中は、この 1 行だけ）。混ぜている骨・IK・モーフにも「モーションが動かす」の文を出す。モーフの表を渡しているときだけ、モーションの欄の後（骨を選ぶ欄の前）に「モーフ: N 個」と、表情の並び（PMX の表示枠の「表情」の順。表示枠が無いか壊れていれば番号の順）の、当てる種類（頂点、材質、グループ）のモーフの重みの欄（0〜1。名前は訳さない）を出して直せる。モーションが動かすモーフの欄の後には「このモーフはモーションが動かす（欄で直しても、次のフレームに戻る）」を出す。物理の表を渡しているときだけ、表情の欄の後（骨を選ぶ欄の前）に、物理の欄を出す（この節の「揺れもの」）。MeshRenderer の欄には、Animator があるときだけ、スキンして描くか（骨の数）、骨が合わないのでスキンしないかの 1 行が出る
- モーション（VMD）: MMD の VMD（`Vocaloid Motion Data 0002`）の骨のキー、モーフのキー（表情の重み）、表示/IK の節の IK の on/off を `AssetManager::LoadMotion` で読み（拡張子は `.vmd`。パスの決まりは `LoadTexture` と同じ。同じファイルが使われている間は、同じ `Engine::MotionClip` を返す）、同じ GameObject の Animator に `SetMotion` で付けて、`PlayMotion` で再生する

```cpp
// 骨のキーを骨の名前で、モーフのキーをモーフの名前で（どちらも cp932 の先頭 15 バイト）結びつける（モデルに無い名前は Warn を 1 回出し、そのキーは使わない）
animator.SetMotion(GetServices().GetAssetManager().LoadMotion("Models/PmxDoll/PmxDollWave.vmd"));
animator.SetMotionLooping(true); // 既定は false（最後のフレームで止まる）
animator.PlayMotion();           // SetMotion だけでは始まらない（0 フレームで止めたまま、キーのある骨とモーフに置く）
```

  - 再生: `PlayMotion`（ループしないモーションが再生の向きの終わりにいれば、反対の端から（速さが 0 以上で最後のフレームにいれば 0 フレームから、負で 0 フレームにいれば最後のフレームから）。モーションが無ければ何もしない）、`PauseMotion`（時刻はそのまま）、`IsMotionPlaying`。時刻はフレーム（30 fps。小数可）で、`SetMotionFrame` と `GetMotionFrame`（0〜最後のフレームに収める。最後のフレームは、全部のキー（表示/IK とモーフのキーも含む）の最大のフレーム）。0 フレームに戻して止めるなら、`PauseMotion()` と `SetMotionFrame(0.0f)` の 2 行。`SetMotionLooping(true)` で、最後のフレームに着くと 0 に戻って続ける（既定の false では、最後のフレームで止まり、`IsMotionPlaying` が false になる）。`SetMotionSpeed`（既定は 1。0 なら進まない）。`SetMotion` は時刻を 0 にして止め、`SetMotion(nullptr)` で外す。`FindMotion` は付けているモーション（無ければ nullptr）
  - 時間: 時刻は、LateUpdate のたびに、Time の倍率を掛けた deltaTime × 30 × 速さ のフレームだけ進む（速さが負なら戻る。`Engine::Time::SetTimeScale(0.0f)` で止まる。Animator を無効にしても止まる）
  - 逆再生: `SetMotionSpeed` に負の値（`-1.0f` など）を渡すと、逆に再生する。ループするモーションは、0 フレームの手前で最後のフレームの側へ回って続ける（ループの継ぎ目なので、揺れものの剛体は置き直さない）。ループしないモーションは 0 フレームで止まり、`IsMotionPlaying` が false になる。そこで `PlayMotion` を呼ぶと、最後のフレームから逆に再生する（剛体を骨の姿勢へ置き直す）。同じ時刻なら、前向きに着いても逆向きに着いても同じポーズと重みになる
  - 混ぜ（クロスフェード）: `CrossFadeMotion(motion, 秒数)` で、今の姿勢から次のモーションへ、前のモーションを進めながら、決めた秒数で混ぜて切り替える。次のモーションは再生の向きの始め（速さが 0 以上なら 0 フレーム、負なら最後のフレーム）から再生を始める（`SetMotion` と違い、`PlayMotion` は要らない）。`nullptr` を渡すと、今のモーションが動かしている骨・IK・モーフを休みの値へ混ぜてから外す。0 秒は、`SetMotion` の後に、時刻を再生の向きの始めに置いて `PlayMotion` を呼ぶのと同じ（剛体も置き直す）。負と有限でない秒数はアサートで止まり、何もしない。`IsMotionCrossFading` で混ぜている途中か、`GetMotionCrossFadeWeight` で次のモーションの重み（0〜1。混ぜていなければ 1）を読む

```cpp
// 今のモーションから人形の手を振るモーションへ、0.5 秒で混ぜる（前のモーションの動きは、混ぜている間も進む。髪とスカートの揺れは途切れない。
// 速さとループは Animator の値のまま、次のモーションに効く）
animator.CrossFadeMotion(GetServices().GetAssetManager().LoadMotion("Models/PmxDoll/PmxDollWave.vmd"), 0.5f);
animator.CrossFadeMotion(nullptr, 0.5f); // 0.5 秒で休みの姿勢へ混ぜて、モーションを外す
```

    - 重み: 経過の秒数 ÷ 混ぜる秒数（線形）。経過は Time の倍率を掛けた deltaTime を足した物で、モーションの速さは掛けない（倍率 0 と、Animator を無効にしている間は進まない）
    - 混ぜる物と値: 両方のモーションにキーのある骨とモーフは、前のモーションのその時刻の値から次のモーションの値へ混ぜる（回転は球面の線形補間で短い方を回り、移動とモーフの重みは線形）。前のモーションだけにキーのある物は、休みの値（回転なし、移動 0、モーフ 0。`SetMotion` で付け替えたときに戻る値と同じ）へ混ぜる。次のモーションだけにキーのある物は、混ぜ始めの値（呼んだときにコード、`BoneSwing`、インスペクターが置いていた値）から混ぜる（混ぜている間は、その骨とモーフにコードで置いた値は効かない）。どちらにもキーの無い物には触らない。移動は「移動できる」骨だけ。重みが 1 のフレームは、補間を通さずに次の値と休みの値を置き、前のモーションを外す
    - IK の on/off（混ぜられない）: 重みが 0.5 より小さい間は前の値、0.5 以上で次の値（前のモーションだけが on/off を決める IK は on へ。次のモーションだけなら、混ぜ始めの値から）。足ＩＫ などの IK の目標は、ふつうの骨と同じく混ぜるので、両方のモーションで IK が on なら、脚は混ぜた目標へ付いてくる
    - 揺れもの: 0 秒より長い混ぜでは、剛体を置き直さない（`SetMotion` の付け替えと違い、揺れが途切れない）
    - ほかの口: `PlayMotion`、`PauseMotion`、`SetMotionFrame`、`SetMotionLooping`、`SetMotionSpeed` は、次のモーションにだけ効く（前のモーションは、混ぜ始めの時刻、再生の状態、速さ、ループのまま進む。次のモーションの速さとループは、呼ぶ前の値を引き継ぐ）。混ぜている間の `SetMotion` は、混ぜをやめ、次と前のどちらかが動かしていた骨・IK・モーフを全部、休みの値に戻してから付け替える。`SetSkeleton` と `SetMorphs` は混ぜを終える（前のモーションだけが動かしていた物は休みの値になる）。`ResetPose` は混ぜ始めの値を変えない
    - 割り込み: 混ぜている途中にもう一度 `CrossFadeMotion` を呼ぶと、その時の姿勢（前のフレームに置いた、混ぜた骨・IK・モーフの値。同じフレームの Update でコードが置いた値は使わない）を凍らせて混ぜ始めの値にし、前のモーションを外す（3 本目は持たない。凍らせた物のうち、新しい次のモーションにキーの無い物は休みの値へ混ぜる）。ただし、混ぜ始めから LateUpdate を 1 回も通っていない間（同じフレームに 2 回呼んだときと、Animator を無効にしている間）は、呼んだときの値（その Update でコードが置いた値も含む）を凍らせる
    - 重さ: 混ぜ始めに、全部の骨のポーズとモーフの重みを写し、混ぜる物の表を作る（毎フレームの確保は無い）。混ぜている間は重みが毎フレーム変わるので、止めている間も、ポーズの計算とモーフの書き直しが毎フレーム起きる
  - 慣性化（Backlog 21）: `InertializeMotion(motion, 秒数)` で、前のモーションを外し、今の姿勢と次のモーションの差を、決めた秒数で 0 へ減らして切り替える（骨は次のモーションの標本だけを取る）。口と骨の表の決め方、`PlayMotion` などの扱い、揺れものを置き直さないことは `CrossFadeMotion` と同じ。0 秒は `CrossFadeMotion` の 0 秒と同じ。Game の `MotionSwitcher` の欄「切り替えの形」で、混ぜと慣性化を選んで比べられる（既定は混ぜ。要件のテストの Scene `InertializationTestScene`（`Source/Game/Scenes/Tests/`。Debug のプロジェクトの窓の「場面」の「テスト」の組か、起動の引数 `--scene=InertializationTestScene` で開く）に、混ぜの人形と慣性化の人形を左右に並べてある）
    - 差と速さ: 呼んだ時に、骨ごとに、今の姿勢（前のフレームに置いた値。混ぜか慣性化の途中なら、その出力）と次のモーションの最初の標本（キーの無い骨は休みの値）の差を作る（回転は軸と角度、移動は向きと長さ）。前のフレームの姿勢との差を前のフレームの秒数で割って、始めの速さにする（前のフレームが無い、秒数が 0・有限でない・0.25 秒より長いときは 0）
    - 減らし方: 差を 5 次の多項式で減らし、秒数の終わりで値・速さ・加速度をちょうど 0 にする（差を広げる向きの速さは 0 にして行き過ぎない。速い骨は秒数より早く 0 に着く）。毎フレーム、次のモーションの標本に足して置く。経過が秒数に着いたフレームは、次の標本と休みの値をそのまま置いて終える
    - IK とモーフ: IK の on/off は始めから次の値（前のモーションだけの IK は on）。モーフは `CrossFadeMotion` と同じく、前のモーションのモーフの標本だけを進めながら、重み（経過 ÷ 秒数）で線形に混ぜる
    - 割り込み: 途中でもう一度 `InertializeMotion` を呼ぶと、その時の出力と、その前のフレームの出力から、差と速さを作り直す（凍らせないので、速さが続く）。途中の `CrossFadeMotion` は、その時の出力を混ぜ始めの値にする
    - クロスフェードとの違い: 次の値へ向かって動いている骨は、速さが途切れない（クロスフェードは、前のモーションの値を次の値へ混ぜるので、混ぜ始めに速さが跳ぶ）。標本は 1 本だけ取る。インスペクターの Animator に、経過と秒数、差の残る骨の数と、残る角度の最大を出す
  - どちらが勝つか: モーションにキーのある骨は、Animator が LateUpdate の最初に、その時刻の値で置き換える（再生中も止めている間も、Update で置いた値、`BoneSwing`、インスペクターの値に勝つ）。キーの無い骨には触らないので、コードとインスペクターで置いた値のまま。移動のキーは、PMX の「移動できる」の印のある骨（センター、足ＩＫ など）にだけ置く（ほかの骨の 0 でない移動は置かず、Warn を出す）。`SetMotion` で付け替えると（nullptr も）、前のモーションが動かしていた骨だけを休みの値に戻す（回転は回転なし、移動は「移動できる」骨だけ 0）。骨をモーションから外したいときは `SetMotion(nullptr)` にする
  - IK の on/off: モーションの表示/IK の節に名前のある IK の骨は、骨のキーと同じく、Animator が LateUpdate の最初に、その時刻の on/off で置き換える（そのフレーム以前の最後のキーの値。最初のキーより前は最初のキーの値。補間しない。再生中も止めている間も、`SetIkEnabled` とインスペクターの「IK を解く」に勝つ）。名前の無い IK の骨は、コードとインスペクターの値のまま（DemoScene の人形の足ＩＫ の off は、人形の VMD に表示/IK のキーが無いので残る）。`SetMotion` で付け替えると（nullptr も）、前のモーションが on/off を決めていた IK の骨だけを on に戻す（コードで置いた off には戻らない）
  - モーフ: モーションのモーフの節に名前のあるモーフは、骨のキーと同じく、Animator が LateUpdate の最初に、その時刻の重みで置き換える（キーとキーの間は線形に混ぜる。VMD のモーフのキーには補間の曲線が無い。最初のキーより前は最初のキー、最後のキーより後は最後のキーの値。再生中も止めている間も、`SetMorphWeight` とインスペクターの重みに勝つ。重みが変わらないフレームは、差分の足し直しも Material の書き直しもしない。ただし、モーションが動かすモーフに Game のコードが毎フレーム `SetMorphWeight` で別の重みを置くと、重みがフレームの中でモーションの値との間を行き来するので、見た目は変わらないのに、毎フレーム差分の足し直し（材質モーフなら Material の書き直し）が起きる）。名前の無いモーフは、コードとインスペクターの重みのまま（DemoScene の人形の青白いとにっこり）。モーフのキーを結びつけるのは、Animator にモーフの表（`SetMorphs`）とモーションの両方があるときだけ。`SetMorphs` もモーションのモーフを新しい表に結び直すので、`SetMorphs` は `SetMotion` の前でも後でも呼べる（同じ結果になる）。`SetMotion` で付け替えると（nullptr も）、前のモーションが動かしていたモーフだけを重み 0 に戻す（コードで置いたほかのモーフの重みは残る）。重み 0 のキーが 1 つだけのモーフも、モーションを付けている間はずっと 0 になる（MMD と同じ。そのモーフをコードやインスペクターで動かすときは、モーションを外す）
  - 名前の照合: 骨の日本語の名前を cp932（Shift-JIS の Windows の形）にして先頭の 15 バイトに切り、VMD の骨の名前（cp932 の 15 バイト）とバイトで比べる（書き手が 2 バイトの字の途中で切った名前も当たる）。モーフも同じく、日本語の名前を cp932 の先頭 15 バイトに切り、VMD のモーフの名前（cp932 の 15 バイト）とバイトで比べる。表示/IK の節の IK の名前は、鎖のある IK の骨の名前を cp932 の先頭 20 バイトに切って比べる（IK でない骨の名前と、無い名前は Warn）。切った名前が 2 本以上の骨で同じなら、番号の小さい骨に当てる（Warn。モーフも、番号の小さいモーフに当てる）。cp932 にできない字（簡体字、波ダッシュ（U+301C）など）を含む名前の骨とモーフと、名前が空の骨とモーフは、どのトラックにも当たらない。似た名前（半角の `IK` と全角の `ＩＫ` など）では当てない。VMD のモデルの名前の欄は使わない（インスペクターに出すだけ）
  - 座標と補間: 読むときに、位置を (-x, y, -z) × 0.08、回転を (-x, y, -z, w) にする（PMX と同じ Y の周りの 180 度）。キーとキーの間は、VMD の補間の曲線（3 次 Bezier。移動の X、Y、Z と回転の 4 本。後ろのキーの曲線を使う）で補い、回転は球面の線形補間（短い方を回る）。最初のキーより前は最初のキー、最後のキーより後は最後のキーの値。インスペクターとコピーの角度は、このフレームワークの軸（MMD の値とは x と z の符号が逆）
  - 読めなかったとき: `LoadMotion` は、拡張子が `.vmd`・`.fbx`・`.gltf`・`.glb`・`.vrma` のどれでもない（`.fbx` の誤りは「モデルとモーション（FBX）」の節、`.gltf`・`.glb`・`.vrma` の誤りは「モデル（glTF）」の節）、ファイルが無い、読めない、形の誤り（54 バイトより短い、先頭が `Vocaloid Motion Data 0002` でない（古い形の `Vocaloid Motion Data file` は専用の文）、骨のキーの数が残りの大きさを超える、骨の節の途中で終わる）なら、Error を出して nullptr を返す（パス、理由、バイトの位置。nullptr のまま `SetMotion` に渡してよく、何も付かない）。骨の節の後ろ（モーフ、カメラ、照明、セルフ影、表示/IK）が無いファイルと、節の境目で終わるファイルは、そのまま読める
  - Warn（読むのは止めず、直して使う。原因ごとに 1 回。数も出す）: 有限でない位置（0 にする）、有限でないか長さ 0 に近い回転（回転なしにする）、127 より大きい補間の値（127 にする）、有限でないモーフの重み（0 にする）、同じ骨・同じフレームのキーと、同じモーフの名前・同じフレームのキーと、同じ IK の名前・同じフレームのキー（ファイルの後の方を使う）、骨のキーもモーフのキーも IK のキーも 0（再生するものが無い）、骨の節の後ろの節の、数か節の途中で終わる（どの節か。そこから後ろは読まず、骨のキーと、切れる前に全部読めたモーフと表示/IK のキーを使う。モーフの節の途中で切れていれば、モーフのキーは使わない）。結びつけるとき（`SetMotion` と `SetSkeleton`）に、骨に無い名前（数、そのキーの数、最初の 5 つの名前）、どの骨にも当たらない、15 バイトで切って同じになる名前の骨に当たった、移動できない骨の 0 でない移動、IK の骨に無い IK の名前（数と最初の 5 つの名前）。モーフに結びつけるとき（`SetMotion` と `SetMorphs`）に、モーフに無い名前（数、そのキーの数、最初の 5 つの名前）、15 バイトで切って同じになる名前のモーフに当たった（数）、当てない種類（骨、UV など）のモーフに当たった（数。重みは置くが、何も変わらない）
  - 簡易にしているところ: 再生するのは骨のキー、モーフのキー、表示/IK の節の IK の on/off だけ（カメラ、照明、セルフ影の節は数で飛ばす。表示/IK の節の「表示」の値は使わない。IK の on/off は補間せず、モーフの重みは線形に混ぜる）。足ＩＫ のキーは IK の目標になり、IK が on なら脚が付いてくる（モデルの脚がモーションの元のモデルより短いと、足が足ＩＫ に届かない所や、つま先が床に少し沈む所がある）。読めるのは `Vocaloid Motion Data 0002` だけ。補間の物理の切り替えのバイトは使わない。名前は cp932 の先頭 15 バイト（IK の名前は 20 バイト）で比べる。移動のキーは「移動できる」骨にだけ置く。キーのある骨、キーのあるモーフの重み、表示/IK の節に名前のある IK の骨の on/off は、再生中も止めている間も、コード、`BoneSwing`、インスペクターの値を上書きする。モーションは 1 つの Animator で混ぜられるのは、全身の 2 本まで（`CrossFadeMotion`。上半身だけを混ぜるマスクと、足し算の層は無い。混ぜの重みは線形だけ。IK の on/off が違う 2 本を混ぜると、重みが 0.5 のフレームで脚が飛ぶ）。時刻は倍率を掛けた deltaTime で進み、1 フレームの deltaTime は 0.1 秒までなので、止まった後は遅れる（音には合わせない）。2^24 フレーム（155 時間）を超えるフレームは扱わない。再生中は、モーションが動かす骨の回転の欄が毎フレーム変わり、オイラー角の表し方が跳ねることがある。コピーは、モーションが動かす骨と、モーションが on/off を決める IK の骨の `SetIkEnabled` と、モーションが動かすモーフの `SetMorphWeight` を出さない（混ぜている間は、前のモーションが動かす物も出さず、混ぜている途中であることをコメントに書く）
- 揺れもの（PMX の剛体とジョイント）: PMX の Mesh は剛体とジョイントの表（`Mesh::FindPhysics()`。剛体の無いモデルと骨の無い Mesh は空）も持つ。同じ GameObject の Animator に `SetPhysics` で渡すと、Animator が LateUpdate で、剛体を物理エンジン Jolt Physics（「外部のライブラリ」）で動かし、髪やスカートなどの骨を剛体に合わせる（MMD に近い揺れで、同じ揺れではない。この項の「簡易にしているところ」）。ゲームの物理（`PhysicsSystem`、`Rigidbody`、`Collider`）とは別の物で、互いに当たらない

```cpp
animator.SetSkeleton(model.m_mesh != nullptr ? model.m_mesh->FindSkeleton() : nullptr);
animator.SetPhysics(model.m_mesh != nullptr ? model.m_mesh->FindPhysics() : nullptr); // 剛体とジョイントの表（SetSkeleton の後に。剛体の無いモデルは nullptr で、揺らさない）
```

  - 1 フレームの順: モーション → 物理の前の骨（付与と IK も）→ 骨に付いて動く剛体を骨の姿勢へ動かしながら、剛体を刻む → 物理で動く骨に剛体の姿勢を置き、その子孫と付与の先を計算し直す → 物理後変形の骨 → スキンの行（`ModelPose` の `EvaluateBeforePhysics`、`ApplyPhysics`、`EvaluateAfterPhysics` と、物ごとの世界 `ModelPhysicsWorld`）
  - 剛体の演算: 0（骨に付いて動く）は骨の姿勢に付いて動き、ほかの剛体を押す（押し返されない）。1（物理）は剛体の位置と回転を骨に写す。2（物理と骨の位置）は回転だけを骨に写し、骨の位置は今の親から計算した位置にする（親が物理で動けば、その結果から）。固定のジョイントの鎖で骨に付けた 1 と 2 の剛体（「ジョイントの写し方」の溶接）も、同じく剛体の姿勢を骨に写す（剛体が骨に付いて動くので、骨も付いて動く）。骨が -1 の剛体は骨 0 番に付く（物理で動く剛体でも、骨は動かさない）
  - どちらが勝つか: 物理で動く骨（演算 1 と 2 の剛体が付く骨）では、物理の結果が、モーション、Update で置いた値、インスペクターの値に勝つ（`GetBonePose`、インスペクターの回転と移動の欄、コピーの行は、置いた値のまま。`GetBoneModelMatrix` とスキンの行が物理の結果）。その子孫のうち剛体の無い骨（髪の先など）は、物理で動いた親に付いて動く（その骨の自分の回転と移動は、モーション、コード、インスペクターの値のまま効く）。演算 2 の骨の位置は、今の親から計算した位置（親が物理で動けば、その結果から）
  - 世界と単位: 物ごとに 1 つの小さな世界で、ほかの物の剛体とは当たらない。床も無い。世界の向きはモデルの空間のまま、長さは PMX の単位（1 単位 8 cm）。重力は 98 PMX の単位/s²（MMD と同じ。7.84 m/s²）で、向きは GameObject のワールドの回転から決める（寝かせた物でも、ワールドの下へ落ちる）。Transform の位置と大きさは使わず、Transform を動かしても揺れない（揺れるのは、モーションやコードで骨が動いたとき）
  - 刻み: 1/120 秒の固定の刻み。Animator が時間をためて、たまった分だけ刻む（60 Hz の画面ならおおむね 2 回、144 Hz なら 0 回か 1 回。1 フレームに 12 回まで。超えた分の時間は捨てる）。骨に付いて動く剛体は、刻みの時刻の骨の姿勢（前と今のフレームの間を補ったもの）へ動かす。物理で動く剛体の絵は、最後の刻みの姿勢を、その速度で余りの時間だけ前へ進めたもの（今のフレームの時刻にそろい、刻みが 0 回のフレームでも動く。MMD の Bullet と同じ形）。時間は Time の倍率を掛けた deltaTime（倍率 0 では刻まない）
  - 止めている間: 物理で揺らす物は、モーションを止めている間も毎フレーム刻むので、揺れが続き、落ち着いていく（物理で揺らさない物は、今までどおり、止めている間の計算が 0 回）。Animator を無効にすると、物理も止まる
  - リセット: 剛体を骨の姿勢へ置き直して速度を 0 にし、骨を止めたまま 30 刻み（0.25 秒）温めて、もう一度速度を 0 にする。`SetPhysics`、`SetSkeleton`、`ResetPose`、`SetMotion`、`SetMotionFrame`（時刻が変わったとき）、終わりからの `PlayMotion`（逆に再生するなら 0 フレームからの `PlayMotion`）、`SetPhysicsEnabled(true)`（off から on）、`ResetPhysics` の次の LateUpdate でする。ループの継ぎ目（逆向きも）と、0 秒より長い `CrossFadeMotion` ではしない（揺れが途切れない。0 秒の `CrossFadeMotion` はする）。骨に付いて動く剛体が 1 フレームで 1 m より大きく動いたとき（ループの継ぎ目で姿勢が大きく違うモーション、コードでの瞬間移動）と、剛体が有限でない姿勢になったとき（Warn を 1 回）もリセットする
  - on/off: `SetPhysicsEnabled(false)` で揺らすのをやめ、次の LateUpdate から物理なしで計算する（止めている間でも、物理の結果の行は残らない。揺れものの骨は親に固く付いて動く）。`IsPhysicsEnabled`（既定は true）、`GetPhysicsStepCount`（前のフレームの刻みの数）、`FindPhysicsWorld`（剛体の姿勢を読む口。テストとデバッグ用）
  - 調整の口（倍率）: Animator の `SetPhysicsDampingScale`（減衰）、`SetPhysicsLinearSpringScale`（移動のばね）、`SetPhysicsAngularSpringScale`（回転のばね）、`SetPhysicsRotationLimitScale`（回転の制限）で、揺れの柔らかさを好みで変えられる（`GetPhysicsDampingScale` などで読む）。既定はどれも 1 で、PMX の値のまま（MMD に近い揺れ）。倍率は、減衰と 2 つのばねは 0 以上、回転の制限は 1 以上の有限の値（外れた値はアサートで止まり、値を変えない）。setter は値を持つだけで、次の LateUpdate で、刻む前に物理の世界へ当てる（剛体を置き直さないので、揺れは途切れない。`SetPhysics` と `SetSkeleton` で作り直す世界も、この値で作る。物理の表が無い間と off の間も、値は持つ）。減衰の倍率は、剛体の移動と回転の減衰（「剛体の写し方」の換算をした値）に掛ける。下げると速度が残り、スカートなどがゆったり大きく揺れる（減衰 0.999999 の剛体は、1 刻みで残る速度が約 89% から、倍率 0.5 で約 95% になる）。減衰がちょうど 1 の剛体は、1 刻みで速度の「1 − 倍率」（負なら 0）が残る（倍率 1 では毎刻み速度が 0 なので、剛体 306 のモデルの帽子の花やリボンは、回っている間に傾いたままになりやすい（帽子の花の、物理なしの向きからのずれの平均は約 49 度）。倍率を下げると戻りやすくなる。帽子の花のずれの平均は、倍率 0.5 で約 40 度、0.2 で約 23 度、0.1 で約 13 度）。0 なら減衰なし。移動のばねと回転のばねの倍率は、ジョイントのばねの硬さに掛ける。下げると休みの姿勢へ引く力が弱まり、スカートなどが広がる。0 なら、そのばねを切る。回転の制限の倍率は、範囲のある回転の軸（下限 < 上限）の、Bullet と同じ向きに読んだ範囲を、広げる向きにだけ掛ける（下限は min(下限, 下限 × 倍率)、上限は max(上限, 上限 × 倍率)。固定と自由の軸は変えない。範囲は [−π, π] に収める。0 を含む範囲は両端が倍率倍になり、0 を含まない範囲（下限と上限が同じ符号）は、0 に近い端をそのままにして、遠い端だけが倍率倍になる。PMX の値で [10°, 30°] の軸は、倍率 2 で [10°, 60°] になる）。上げると髪がよく回って大きく揺れるが、MMD のデータ（PMX の回転の制限）から離れ、髪だけでなく、範囲のある軸の全部が大きく回る。剛体 306 のモデルで倍率 2 にすると、前髪の先の、物理なしの位置からのずれの平均が 4.5 cm から 8.0 cm になり、帽子の花の向きのずれの平均が約 49 度から約 71 度に増え、胸のリボンも大きく振れる（制限を大きく超える重りのような振れは戻らない。倍率 2 の制限からの外れの平均は約 3.4 度で、倍率 1 の約 3.3 度とほぼ同じ）
  - 剛体の写し方: 形は球（半径 = 大きさの x）、箱（半分の大きさ = 大きさ。角の丸みは 0.05 PMX の単位と、半分の大きさのいちばん小さい辺の小さい方）、カプセル（半径 = x、両端の球の中心の間 = y）。質量は PMX の値。慣性は MMD（Bullet 2.75）と同じ式（箱は箱のまま。カプセルは、局所の X と Z は半径、長さの向き（Y）は半径 + 両端の球の中心の間の半分に、0.04 PMX の単位の余白を足した値を半分の大きさとする箱。球は 0.4 × 質量 × 半径²）。箱と球は Jolt が形から求める慣性と同じで、カプセルはそれより大きく、ジョイントの周りに回りにくい。眠らせない。減衰は、PMX（Bullet）の、1 刻みごとに速度へ (1 − 減衰)^刻みの時間 を掛ける形に合わせる（減衰は 0〜1 に収める。1.0 ちょうどは毎刻み速度が 0 になり、重力でも落ちない。1 に近い 0.999999 なら、1 刻みで速度の約 89% が残り、重力の下の速さは約 6.7 PMX の単位/s で止まる。調整の口の減衰の倍率は、換算した値に掛ける）。摩擦と反発は、2 つの剛体の値の積（摩擦は 0〜10 に収める）。2 つの剛体は、互いのグループが相手の当たるグループの印にあるときだけ当たる。ジョイントでつないだ剛体どうしも、印が許せば当たる
  - ジョイントの写し方: 6 軸の拘束（Jolt の `SixDOFConstraint`）を休みの姿勢で作る。軸ごとに、下限 = 上限は固定、下限 < 上限は範囲、下限 > 上限は自由。回転の X はねじれ、Y と Z は振り（上下が非対称の範囲を持てるピラミッドの形。分ける順は Bullet と同じ）で、範囲は [−π, π] に収める。回転の制限は、MMD の物理（Bullet 2.75 の 6DOF）と同じ向きに読む: Bullet の角は B から見た A の回転（`btGeneric6DofConstraint` の角）、Jolt の角は A から見た B の回転で、回転の 3 軸とも符号が逆に効くので、回転の X・Y・Z の下限と上限を、符号を変えて入れ替えて Jolt へ渡す（[下限, 上限] → [−上限, −下限]。移動の制限は、どちらも A の枠で測るので、そのまま。物理の表は PMX の値のまま持ち、換えるのは Jolt へ渡す所（`ModelPhysicsWorld.cpp` の `ToJoltLimits`）だけ）。前提は、MMD が PMX の値をそのまま Bullet 2.75 に渡すこと（MMD の中は確かめられない。PMX の値をそのまま Bullet に渡すと、この向きになる）。剛体 306 のモデルでは、この読み方でスカートの縦のジョイント（回転の X が [0, 90〜100] 度）が外へ開く向きになり、MMD で再生したときに近い形に裾が広がる（逆の向きでは内へだけ回れて、休みの形より外へ開かない）。逆に見える材料もある: 同じモデルの後ろ髪は頭の側へだけ回れる向きになる（絵では物理なしに近い形にまとまり、頭へのめり込みは見えない）。別のモデルのスカートの横の輪は、内へだけ回れる向きになる。MMD では前が閉じて見える場面で、スカートの前の合わせ目が少し開く。逆に見えるモデルが見つかれば、`ToJoltLimits` の回転の 2 行を戻す。ばね（0 より大きい値の、固定でない軸）は、休みの姿勢へ引く力（力 = 値 × ずれ。減衰なし。向きによらない）。調整の口のばねの倍率はばねの値に掛け、回転の制限の倍率は、範囲のある回転の軸の、読んだ後の範囲を広げる向きにだけ掛ける（[−π, π] に収めるのは掛けた後）。6 軸とも固定のジョイントだけで演算 0 の剛体へつながる、演算 1 と 2 の剛体（その剛体を経てつながる物も）は、つながる元の剛体に休みの姿勢の形のまま付けて動かす（溶接。骨に付いて動く剛体として扱い、元の剛体の姿勢に、休みの姿勢での元の剛体からの相対の姿勢を重ねた所へ置く。自分の骨のモーションは使わない。Jolt の解き方では、固定のジョイントの鎖を固く保てず、髪の束などが倒れるため。MMD の Bullet では固定のジョイントもわずかに伸びるが、溶接した剛体は伸びない）。演算 1 と 2 の剛体どうしで、演算 0 の剛体に届かない固定の鎖は溶接しない。両方が骨に付いて動く剛体（溶接した剛体を含む）のジョイントは作らない。解きの反復は、1 刻みに速度 30 回、位置 8 回（Jolt の既定は 10 回と 2 回。根が重く先が軽い髪の束などの制限を守るための値で、MMD に寄せる値ではない）
  - 準備: Jolt のプロセスに 1 回の準備（`ModelPhysicsRuntime`。版の確かめ、型の登録など）は Application が持ち、Animator は物理の世界を作るときに `GetServices().GetModelPhysicsRuntime()` で借りる。準備に失敗しても Application は止まらない（Error を出し、Animator は揺らさない）
  - 揺らせないとき: 骨の表の骨の数が物理の表と違う、準備が初期化されていない、物理の世界を作れないときは、Error を 1 回出し、表は持つが揺らさない（物理なしで計算する）。剛体の組と接触が Jolt の容量（印で当たり得る組の数。64〜65,536）を超えたときは、原因ごとに Warn を 1 回出す（その接触は捨てられ、剛体が通り抜ける）
  - インスペクター（Debug 構成）: 物理の表を渡しているときだけ、Animator の欄の表情の欄の後（骨を選ぶ欄の前）に、「物理で揺らす」（on/off）と「剛体を線で出す」（既定は off。球、箱、カプセルの線を、PMX の演算ごとに、骨に付いて動く（演算 0）は青、物理は赤、物理と骨の位置は黄で出す。固定の鎖で骨に付けた（溶接した）剛体も、PMX の演算の色。揺らしていれば剛体の絵の姿勢、揺らしていなければ骨の姿勢。ジョイントの線は出さない）の欄、調整の口の「減衰の倍率」「移動のばねの倍率」「回転のばねの倍率」（0〜2）と「回転の制限の倍率」（1〜3）の欄（どれも 0.01 ずつ動き、既定は 1.000。動かすと、剛体を置き直さずに、次のフレームから効く）と、「剛体 306（骨に付いて動く 42、物理 83、物理と骨の位置 181。うち固定でつないで骨に付けた 22）、ジョイント 333、刻み 2」の形の文（「うち」の後は溶接した剛体の数で、物理の世界を作ってあり、1 つ以上のときだけ出す。揺らしていなければ、刻みの代わりに「揺らしていない（off）」のように理由）を出す。コピーは、物理を off にしていれば `SetPhysicsEnabled(false)` の行を、調整の倍率が 1 でなければ `SetPhysicsDampingScale(0.7f)` の形の行を倍率ごとに出す（どれも貼れば効く行。既定の値（on と 1）の行は出さない。剛体とジョイントの表は Mesh から渡すので、`SetPhysics` の行は出さない）
  - 費用: 剛体 306、ジョイント 333 のモデルで、60 Hz の 1 フレーム（刻み 2 回）に、Release で約 5 ms（ポーズの計算を含む）、Debug で約 11 ms。リセットは 30 刻み温めるので、Release で約 60 ms、Debug で約 90 ms かかる（インスペクターの「フレーム」を動かしている間は、毎フレームかかる）。Debug 構成でも Jolt の .cpp は最適化する（「ビルドの設定」）。メモリは、物ごとの世界が作るときに 1 回だけ取る（Jolt の世界と、刻みの一時のメモリ。一時のメモリは、刻みのたびに接触の拘束の列を取る分を容量（当たり得る組の数）に合わせて先に取るので、1 組あたり約 0.5 KB。このモデル（12,106 組）で世界ごとに約 12 MB）
  - 簡易にしているところ: MMD に近い揺れで、同じ揺れではない（Jolt のジョイントは、ばね（本物のばね）が MMD の Bullet と違う。回転の制限をねじれ（X）と振り（Y と Z）に分ける形は、振りの Y か Z が固定なら Bullet と同じ範囲になるが、Y と Z の両方に範囲があるときは、振りをピラミッドの形で見るので、Bullet の範囲と少し違う。MMD の刻みの長さも確かめていない）。柔らかい体（2.1）は読まない。ジョイントの種類は見ず、どれも 6DOF ばねとして写す。下限 = 上限の軸は、値によらず休みの姿勢に固定する。0 以下のばねは使わない。物理で動く剛体の絵は、最後の刻みから前へ進めるので、当たりと制限の手前で最大 1 刻み分はみ出すことがある（次の刻みで戻る）。物理後変形の骨は、骨を動かす剛体があっても物理の結果を置かず、物理の後の計算（付与、ポーズ、IK）の値になる。物理後変形の IK の骨は、物理の後に解くときに、鎖の道と、解いた後に計算し直す骨（道に頭が入る IK なら髪など）を、ポーズと IK から計算し直すので、それらの骨では物理が勝たない。VMD の物理の on/off の印は使わない。床、人どうしの当たり、ゲームの Collider との当たりは無い。速い小さな剛体は、ほかの剛体を通り抜けることがある
- 座標の変換: PMX（MMD）は左手系で、モデルの前が -Z、1 単位が 8 cm。`LoadMesh` と `LoadModel` は、位置を (-x, y, -z) × 0.08、法線を (-x, y, -z) にする（Y の周りの 180 度。鏡にしないので、三角形の順と UV はそのまま）。そのため、モデルの前は `Transform::Forward()` と同じ向きになり、1 を 1 メートルとして置ける。頂点と面は、PMX の番号と順のまま（まとめも並べ替えもしない）。骨の休みの位置も、頂点と同じ (-x, y, -z) × 0.08 にする（付与の比はそのまま使う）。剛体とジョイントの位置も (-x, y, -z) × 0.08 にし、向き（PMX のオイラー角。Z → X → Y の順に回す）は、PMX の座標の向きの後に Y の周りの 180 度を掛ける（局所の軸は PMX と同じ物を指すので、剛体の大きさとジョイントの移動の制限は 0.08 倍だけで符号はそのまま、ジョイントの回転の制限とばね、質量、減衰、反発、摩擦は PMX の値のまま、物理の表に持つ。ジョイントの回転の制限は、物理の世界へ渡すときに、MMD の Bullet と同じ向きに読む（「揺れもの」の「ジョイントの写し方」））
- 材質の写し方（PMX の材質の 1 項目を、Material の 1 つの setter に写す）:
  - 名前（日本語の名前の欄）: サブメッシュの名前（`FindMaterial` で引く）。英語の名前の欄は使わない
  - 拡散色の RGBA: `SetBaseColor`（0〜1 に収める。A が 0.98 以上 1 未満なら 1 にする。A が 0 の材質は描かない）
  - フラグの bit0（両面）: `SetDoubleSided`。bit4（エッジ）: `SetOutlineEnabled`。エッジの色とサイズ: `SetOutlineColor`、`SetOutlineSize`
  - 通常のテクスチャ: `SetBaseColorTexture`（透ける画素（アルファが 255 でない画素）があれば `Engine::AlphaMode::Blend` にする。OBJ と同じ決め方）
  - スフィアのテクスチャとモード: `SetSphereTexture`、`SetSphereMode`（0 は `None`、1 は `Multiply`、2 は `Add`。3 のサブテクスチャと知らない値は `None`）
  - 自前のトゥーン: `SetToonTexture`。共有トゥーン（toon01〜10）: `.pmx` と同じフォルダに `toon01.bmp`〜`toon10.bmp`（番号 0 が `toon01.bmp`）があれば `SetToonTexture`。無ければトゥーン無し（陰が付かない）にし、`LoadModel` のたびに Warn を 1 回出す（使う材質の数と、置けば使われるファイルの名前）
  - 反射色と反射の強さ: `SetSpecularColor`（0〜1 に収める）、`SetSpecularPower`。反射の印は off のまま（「Material の描き方」の「反射」）
  - 環境色、メモは使わない
- 共有トゥーンの置き方: MMD の toon01〜10.bmp は、再配布を許す規約が見つかっていないので、コミットしない。使うときは、`Assets/Private/<名前>/` のモデルの `.pmx` の隣に置き、MMD の規約の文書（readme）も同じフォルダに置く（FW12-AST-001。`Assets/Private/README.md`）
- テクスチャのパス: `.pmx` のフォルダからの相対パス（`\` 区切り、サブフォルダ、日本語や中国語の名前、`Assets` の中に留まる `..` も読める）。`Assets` の外へ出るパスとルートの付いたパスは、Error を出して読まない。無いテクスチャ、読めないテクスチャ（TGA など）は、それを指す材質がいくつあっても Error を 1 回出し、その材質は基本色だけで描く。通常とスフィアに同じテクスチャを使っても、読むのは 1 回
- 2 回目から: 材質の表（テクスチャのパスと材質の値。数 KB）も Mesh のキャッシュの項目が覚えるので、2 回目の `LoadModel` は `.pmx` を読まない（Material は呼ぶたびに作る）。材質の表は、Mesh が解放されても、同じパスを読み直すか AssetManager の Finalize まで残る
- 読めなかったとき: 形の誤り（先頭が `PMX ` でない、版が 2.0 と 2.1 以外、ファイルの終わりより先を読む、数が負か大きすぎる、頂点・面・材質の数が 0、知らない重みの種類、面の番号が範囲の外、材質の面の数の合計が合わないなど）があれば、ファイル全体を読まず、パス、理由、バイトの位置を Error に書く（`LoadMesh` は nullptr、`LoadModel` は空の `Model`。OBJ と同じ）
- Warn（読むのは止めず、直して描く。原因ごとに、ファイルごとに 1 回。数も出す）: 対になっていない UTF-16 のサロゲート（U+FFFD にする）、負か有限でないエッジサイズと頂点のエッジ倍率、有限でない色（どれも 0 にする）、有限でない反射色と、負か有限でない反射の強さ（0 にする）、拡散色の A が 0.98 以上 1 未満（1 にする）、スフィアのモードが 3 以上（使わない）、範囲の外のテクスチャの番号（無しにする）、材質のフラグの bit5〜7（頂点の色、点、線。三角形で描く）、9 より大きい共有トゥーンの番号（無しにする）、`.pmx` の隣に無い共有トゥーン（`LoadModel` が出す）。モーフの癖（モーフの節が読めたときだけ）: 当てない種類のモーフ（名前だけを持つ。種類ごとの数も出す）、4 より大きいパネルの番号（その他にする）、有限でない頂点の差分（0 にする）、材質モーフの有限でない拡散色・エッジの色・エッジサイズ（乗算は 1、加算は 0 にする）、材質モーフのテクスチャ・スフィア・トゥーンの係数（使わない）、有限でないグループの子の重み（0 にする）、グループのモーフを指すグループの子（入れ子と自分自身。使わない）。剛体とジョイントの癖（剛体とジョイントの節が読めたときだけ）: 3 以上の形（球にする）、3 以上の演算（骨に付いて動く物にする）、15 より大きい衝突のグループ（どの剛体とも当たらない物にする）、剛体の有限でない値（位置と向きは 0、形が使う大きさは 0.001 m、質量は 1、減衰、反発、摩擦は 0 にする）、形が使う大きさ（球とカプセルの半径、箱の 3 辺の半分）が 0.001 m より小さい（0.001 m にする）、物理で動く剛体の 0 以下の質量（骨に付いて動く物にする）、物理で動く剛体が、前の剛体と同じ骨に付く（その剛体は骨を動かさない）、剛体が -1 か、同じ剛体どうしをつなぐジョイント（使わない）、種類が 6DOF ばね（0）でないジョイント（6DOF ばねとして読む）、ジョイントの有限でない値（0 にする）
- 動作確認の DemoScene: 自作の `Assets/Models/PmxBall/PmxBall.pmx`（上の半球の材質「本体」と下の半球の材質「下」）を、Toon のシェーダーで `LoadModel` して、手前の下の 3 つの球の左に置く（Game のコードで材質の値を入れない）。球の左の側の輪郭線は、頂点のエッジ倍率で、左の端に向かって細くなり、左の端で消える。Debug 構成のインスペクターで `PmxBall` を選ぶと、Mesh の行に「サブメッシュ 2」が付き、「表示する Material」の欄に「0: 本体」と「1: 下」が出る。その上に、自作の `Assets/Models/PmxDoll/PmxDoll.pmx` の人形（骨 70 本。標準の骨の名前の 28 本で、脚の頂点は足D、ひざD、足首D にだけ重みがあり、D 骨は回転の付与で足、ひざ、足首についてくる。後ろに、頭の左右の髪の房 2 本（3 段）と、ひざ丈のスカート（12 列 × 3 段）の揺れものの骨 42 本）を Toon のシェーダーで読んで置き、読み込んだときのカメラの位置へ向ける。人形の 4 つの材質の輪郭線は、平均した法線で押し出す（`Material::SetOutlineAveragedNormalsEnabled` の既定の on。見本として `LoadModel` の後に Game のコードでも on にする。箱の形の手足、頭、髪の房の角でも、殻が割れず線がつながる。「Material の描き方」の節の「輪郭線」）。人形のモーフの表（まばたき、赤面、青白い、にっこり）も Animator に渡すが、コードでは重みを置かない（まばたきと赤面はモーションのモーフのキーで動き、青白いとにっこりは 0 のまま。まばたきとにっこりは同じ目の頂点を動かすので、両方を強く当てると目の箱が裏返る）。両方の足ＩＫ はコードで off にする（脚はコードのポーズ、`BoneSwing`、モーションの FK で動かすため。on にすると、足首が足ＩＫ（休みの姿勢の足首の位置）に引き戻され、右ひざの曲げと左脚の振りが消える）。コードで左腕を上げ（Z の周りに -60 度）、右ひざを曲げ（X の周りに 60 度）、Game の `BoneSwing`（`Source/Game/Components/`）で、右腕を上下に振り、頭を左右に回し、左足を前後に振る（2 秒で 1 往復）。さらに、自作の `Assets/Models/PmxDoll/PmxDollWave.vmd` を `LoadMotion` で読んで `SetMotion` で付け、ループで再生する（120 フレーム。4 秒でつながってループする）。モーションは、コードと `BoneSwing` が触らない骨だけを動かす（センターを上下させ、上半身をひねり、首をかしげ、上げた左腕の先で手を振り（左ひじ）、右ひじと左ひざを曲げる）ので、首と頭、右腕と右ひじ、左足と左ひざは、親子で重なって動く。モーションのモーフのキーで、2 秒ごとにまばたきし（43 フレームと 103 フレームで閉じる）、頭が赤面で赤くなっては戻る（60 フレームで重み 0.8）。どの骨も 0 フレームは休みの姿勢で、まばたきと赤面も 0 フレームは重み 0 なので、時間を止めた画面は、モーションを付ける前と同じ。インスペクターで `PmxDoll` を選び、Animator の欄で「右足」を回すと、右の脚が付け根から回る（右足D が付与でついてくる。右足にはモーションのキーが無いので、欄の値のまま残る。`BoneSwing` が揺らす右腕、頭、左足と、モーションが動かす 6 本の骨は、欄で直してもすぐ上書きされる）。Animator の欄の「再生する」を外すとモーションが止まり（`BoneSwing` の揺れは続く）、「フレーム」を動かすとポーズと表情が付いてくる。表情の欄（まばたき、赤面、青白い、にっこり）で「青白い」を 1 にすると、頭が青白くなる（まばたきと赤面はモーションが動かすので、欄で直しても次のフレームに戻る）。「左足ＩＫ」を選ぶと、IK の文（ターゲット 左足首、回数 40、単位角、リンクは左ひざ（ひざの平面）と左足（制限なし））と「IK を解く」の欄が出る。欄を入れると、左脚の振りと左ひざの曲げが消え、足首が足ＩＫ の位置に戻る（外すと元に戻る）。人形の剛体とジョイントの表（剛体 51: 頭、上半身、下半身、左右の太ももとすね、左右の上腕の 9 つは骨に付いて動き、髪の房 6 つとスカート 36 枚は物理で動く。ジョイント 78）も `SetPhysics` で Animator に渡すので、房は頭の振りに遅れて揺れ、スカートは前後に振る左足に押されて揺れる（「揺れもの（PMX の剛体とジョイント）」の項）。Animator の欄の物理の欄で、揺らすかどうかと調整の倍率を変えられ、「剛体を線で出す」で剛体の形が見える。Animator の欄の「速さ」を負にすると、モーションが逆に進む。人形には Game の `MotionSwitcher`（`Source/Game/Components/`。同じ GameObject の Animator のモーションを、選んだ物へ `CrossFadeMotion` で混ぜて切り替える Component の例）も付けてある。インスペクターでその欄の「モーション」を「なし」にすると、0.5 秒で、モーションが動かす 6 本の骨が休みの姿勢へ、まばたきと赤面が 0 へ混ざり（髪とスカートの揺れは途切れない。コードのポーズと `BoneSwing` の骨はそのまま動く）、「PmxDollWave」に戻すと 0 フレームから混ぜながら再生する。「選んだモーションへ始めから混ぜ直す」を入れると、再生している所から 0 フレームの姿勢へ混ぜて戻る（チェックは残らない）。「混ぜる秒数」（0〜2）で混ぜる長さを変えられる（0 にすると、`SetMotion` と同じく付け替えて、揺れものの剛体を置き直す）。起動したときは切り替えないので、絵は `MotionSwitcher` の無いときと同じ
- 簡易にしているところ: 読めるのは PMX の形、材質、重み、骨（IK を含む）、モーフ（頂点、材質、グループ）、表示枠の表情の並び、剛体とジョイントだけで（柔らかい体（2.1）は読まない。ジョイントの種類は見ず、どれも 6DOF ばねとして読む。剛体とジョイントのデータの癖は、知らない形は球、知らない演算と質量の無い物理の剛体は骨に付いて動く物、使えないジョイントは使わない、のように直して読む（Warn の項））、モデルは骨（FK、回転の付与、IK）で曲げられ、VMD のモーションの骨のキーで時間に沿って動かせる（足ＩＫ のキーでは IK で脚が付いてくる）。表情は、頂点と材質のモーフ（グループを含む）を、コードで置いた重みと VMD のモーフのキーの重みで当てる（VMD の範囲は「モーション（VMD）」）。揺れものは剛体とジョイントで揺れるが、MMD と同じ揺れではない（この節の「揺れもの」の「簡易にしているところ」）。頂点モーフは位置だけを動かし（法線は変えない）、材質モーフは基本色、輪郭線の色、輪郭線の太さだけに当てる（材質モーフのテクスチャ・スフィア・トゥーンの係数、反射色、環境色は使わない）。モーフはスキンして描く物にだけ当たる（骨が 1,024 本を超えて骨を持たない Mesh は、モーフも持たない）。追加 UV と SDEF の C・R0・R1 は読み飛ばす。IK は CCD で解く。角度の制限は 1 つの軸だけのもの（ひざ）を平面で回し、2 つ以上の軸の制限は制限なしとして解く（Warn）。ひざは平面の角度を 0 から解くので、解いた後のひざのローカルの回転は平面の角度だけになり、ひざのポーズ（コード、インスペクター、VMD のキー）は最初の 1 回の向きにだけ効く（平面の外の目標では、ひざのポーズで結果が少し変わる。目標が足首のすぐ近くでも、ひざは一度ほぼまっすぐになってから曲げ直すので、回数の少ない IK では届かないことがある）。ターゲットが IK の骨から 1e-5 m より近いフレームでは解かないので、ひざもポーズの回転のまま。1 回に回す角度は単位角 ×（リンクの番号 + 1）まで。回数は PMX の値と 256 の小さい方で、距離が良くならなければ、いちばん良かった値に戻して止める。届かない目標には届かないまま止まり、ログは出さない（インスペクターの「前の計算」に出る）。長い鎖の IK は重くなることがある。解いた後に作り直すのは、親子でつながる先に計算された骨だけ（付与だけでつながる骨は作り直さない）。IK の骨より先に計算され、IK のリンクを付与の元にする骨は、解く前の値を読む。移動の付与、ローカル付与、外部親は使わない（Warn）。固定軸とローカル軸は使わない。SDEF は BDEF2、QDEF は BDEF4 として描く（Warn）。BDEF4 の重みの和は直さない。骨は 1,024 本まで（超えたら Error で、動かない Mesh になり、モーフと物理の表も持たない）。親か付与の元が後に計算される骨は、前のフレームの値を使う（Warn）。物理後変形の骨は、ほかの骨を全部計算した後に、変形階層と番号の順に計算する。骨の節が壊れたファイルは、骨無しで描く（Error）。ポーズは Update で置く（ほかの Component の LateUpdate で置くと、1 フレーム遅れることがある）。インスペクターとコピーの角度は、このフレームワークの軸（MMD とは x と z の符号が違う）。インスペクターの回転の欄は、コードで回し続けている骨（`BoneSwing` が揺らす骨など）を選ぶと、毎フレーム読み直すので、欄で直してもすぐ上書きされる。物理の表を渡していない物と、物理を off にした物の揺れものの骨（髪、スカートなど）は、親に固く付いて動くので、脚や肩に刺さることがある。写るものを選んで外すこと（カリング）とポーズの範囲は無く、透明の物の並べ方は、ポーズによらず物の原点で測る。スフィアのモード 3（サブテクスチャ）は使わない。環境色は使わない（拡散色が 1 でない材質は、MMD より暗く出ることがある）。反射色と反射の強さは Material に入るが、反射の印は off のまま（MMD の反射は出ない）。共有トゥーンは `.pmx` の隣の `toonNN.bmp` だけを使う。拡散色の A が 0.98 以上 1 未満の材質は不透明として描き、0 < A < 0.98 の材質は混ぜて描く（MMD とは前後の見え方が違うことがある）。材質のフラグの地面の影、セルフ影、頂点の色、点、線は使わない。TGA のテクスチャは読めない（WIC が読めない）。大きさは 0.08 倍に固定（PMX の 1 単位を 8 cm とする）。名前は日本語の名前の欄だけを使い、メイリオに無い字（簡体字の一部など）はインスペクターで「?」になる。有限でない位置と UV、長さ 0 の法線は直さない

### モデル（glTF）

- 動作確認の DemoScene: Blender で作って glTF 2.0 で書き出した 2 つの見本を、Lit のシェーダーで `LoadModel` して、右上のガラスの箱の組の下に 0.7 倍で並べる（左は `Assets/Models/GltfCrate/GltfCrate.glb`。`Checker.png` を .glb に埋め込んだ 1 m の箱で、回る。右は `Assets/Models/GltfPair/GltfPair.gltf` と `.bin`。親の箱（Y の周りに 30 度、高さ半分）と、親の上 1 m の子の格子の板（切り抜き（MASK）と両面）の 2 つのノード）。2 つは空の親 `GltfSamples` の子で、起動したときは止めてあり（撮る絵を変えない）、M（操作 `ToggleGltfSamples`）で出す・消す（9e1b の PBR の glTF の見本 `Assets/Models/GltfPbr/GltfPbr.glb` は、B で出す PBR の見本の組にある）。箱の横の 4 面は、外から見て市松の暗いマスが左上に来る（鏡に映ると右上になる）。格子の板は表が奥を向くので、読み込んだときの視点では裏が見える（両面なので描かれる）
- 読み方: OBJ と同じく `LoadModel(path, shader)`（形と、材質ごとの Material）か `LoadMesh(path)`（形だけ）。拡張子が `.gltf` か `.glb` のファイルを glTF として読む（`LoadMesh` と `LoadModel` と裏読みの `RequestPreload` で同じ。英字の大文字小文字は区別しない）。Mesh とテクスチャは OBJ と同じく使われている間は共有し、Material は呼ぶたびに作る。`FindMaterial` は glTF の材質の `name` で探す
- 読める物: glTF 2.0 の `.gltf`（JSON。buffers は隣の `.bin` か data: の URI）と `.glb`（12 バイトの頭と、JSON と BIN のチャンク）。どちらかは拡張子でなく中身（頭の 4 バイトが `glTF` か）で見分ける。`scene`（無ければ 0）の nodes の木を辿り、ノードの行列（`matrix` か `translation` / `rotation` / `scale`）を頂点に焼き込む（法線は逆転置の行列で掛ける。行列式が負のノード（鏡に映す）の下は三角形の順をもう一度逆にし、面が裏返らない）。同じ mesh を 2 つのノードが指せば 2 回焼き込む
  - プリミティブは TRIANGLES（`mode` 4。書かなければ 4）だけ。`POSITION`、`NORMAL`（無ければ面ごとの法線にし、面ごとに頂点を分ける。OBJ と同じ）、`TEXCOORD_0`（float か、正規化した u8 / u16。無ければ (0, 0)）、`indices`（u8 / u16 / u32。無ければ並びの順）を読む
  - 材質ごとに 1 つのサブメッシュにまとめ、材質が最初に出た順に並べる（材質の無いプリミティブは、白の不透明の材質の 1 つ）
- 座標の変換: glTF は右手系で Y が上、このフレームワークは左手系。読むときに、位置と法線の X の符号を変え、三角形の順を逆にする（OBJ と同じ。モデルの前（glTF の +Z、Blender の前の −Y）は `Transform::Forward()` と同じ）。UV は glTF も左上が原点なので変えない
- 材質（`LoadModel`）: 1 つの項目を Material の 1 つの setter に写す
  - `baseColorFactor`: RGB は線形の値なので、OBJ の `Kd` と同じく見た目の色（sRGB の値）に直して基本色にする。A はそのまま
  - `baseColorTexture`: 外の画像は、`.gltf` のフォルダからの相対パスを `Assets` からのパスにして `LoadTexture` で読む（`Assets` の外へ出るものは Error）。`.glb` の BIN や `.bin` の中の画像（`bufferView`）と data: の URI の画像は、埋め込みの画像として下の決まりで読む。`texCoord` が 0 でなければ Warn を 1 回出して `TEXCOORD_0` で貼る
  - `alphaMode`: OPAQUE は基本色の A を 1 にする（テクスチャのアルファも使わない）。MASK は `AlphaMode::Cutout` にし、基本色の A を切り抜きの境目（`alphaCutoff`。既定 0.5。0〜1 に収める。1 より大きい値は、仕様どおりどの画素も描かない）に畳み込む（A が境目以上なら A を 1 にして境目を A で割り、境目より小さければ描かない）。BLEND は `AlphaMode::Blend`。OBJ と PMX と違い、テクスチャの透ける画素では Blend にしない（`alphaMode` が決める）
  - `doubleSided`: `Material::SetDoubleSided`
  - 発光: PBR の欄を読むシェーダー（標準の Pbr。9e1b）では、`emissiveFactor`（見た目の色に直す）を `Material::SetEmissiveColor` に、`emissiveTexture` を `SetEmissiveTexture` に、`KHR_materials_emissive_strength` の強さ（無ければ 1）を `SetEmissionStrength` に写す（発光の色が黒なら光らない）。PBR の欄を読まないシェーダー（Lit）では、前と同じく `emissiveFactor` の 3 つの成分の最大 × 強さを発光の強さにし、基本色のまま光らせる（`emissiveTexture` が書いてある材質は、読めなかった物も、光る場所を表せないので光らせず、`LoadModel` のたびに Warn を 1 回出す）。PBR の欄を読むシェーダーでも、`emissiveTexture` が書いてあるのに読めなかった材質（ファイルが無い、画像が壊れている、型が読めない）は、白で全体を光らせずに光らせない（`LoadModel` のたびに Warn を 1 回）。`emissiveFactor` の 1 を超える成分（仕様の外）は、色を成分の最大で割って色合いを残し、その最大を強さに掛ける
  - 金属と粗さ（9e1b）: `metallicFactor` と `roughnessFactor`（無ければ 1。0〜1 に収める）を `SetMetallic` / `SetRoughness` に、`metallicRoughnessTexture`（G が粗さ、B が金属）を `SetMetallicRoughnessTexture` に写す
  - 法線マップ（9e1b）: `normalTexture` を `SetNormalTexture` に、`scale`（負も可）を `SetNormalScale` に写す。glTF の決まり（緑が上）のまま使い、`TANGENT` は読まない（接ベクトルはシェーダーが画面の導関数から作る）
  - 遮蔽（9e1b）: `occlusionTexture`（R）を `SetOcclusionTexture` に、`strength`（0〜1 に収める）を `SetOcclusionStrength` に写す
  - 光を当てない（9e1b）: `KHR_materials_unlit` のある材質は `SetUnlit(true)`（Pbr と Lit が読む。拡張の値は仕様どおりオブジェクト（`{}`）のときだけ読み、null や数は無い物として扱う）
  - テクスチャの色の空間（9e1b）: 基本色と発光は色の絵（`TextureColorSpace::Color`）、金属と粗さ・法線マップ・遮蔽はデータの絵（`Data`）。同じ画像を色とデータの両方で使う材質は、テクスチャを 2 つ作る（キャッシュはパスと色の空間の組で引く）。PBR のテクスチャ（金属と粗さ、法線マップ、遮蔽、発光）は、PBR の欄を読むシェーダーで `LoadModel` したときだけ読む
  - 読まない物: `TANGENT`、`KHR_materials_unlit` と `KHR_materials_emissive_strength` のほかの材質の拡張（clearcoat、transmission など）、`KHR_texture_transform`
- スキン・アニメ・モーフ（9 の段の 9m2）: 場面に、skin のある形のノード（`JOINTS_0` と `WEIGHTS_0` のプリミティブ）か、`targets` のある形か、アニメの曲線の的のノードがあれば、ノードを骨にした一般の骨の表（`ModelSkeletonKind::General`。「骨の表とモーションの形」の節）を作り、形は動かせる形で読む（`Mesh::FindSkeleton` と `FindMorphs`。PMX と同じく `Animator` に渡すと動かせる）。skin も `targets` もアニメも無いファイル（DemoScene の見本）は、前と同じくノードの行列を焼き込む形で、絵は変わらない
  - 骨: skin の `joints`、skin の無い形のノード、アニメの曲線の的のノードと、その先祖（場面の木の前順。親が先）。骨の名前はノードの `name`（空か、先に同じ名前があれば「`<name>#<ノードの番号>`」）。休みの姿勢はノードの既定の値で、ワールドの一様な大きさは位置に焼く（骨の表は大きさを持たない。FW12-AST-003）
  - skin の形は、仕様どおりノードの行列を掛けない（バインドの空間のまま）。逆バインド行列（無ければ単位）は、左手系に直してから骨の大きさを掛け、回転と移動だけにする。重みは `JOINTS_0` / `WEIGHTS_0`（と `_1`）の重い 4 本で、和を 1 にする（重みの無い頂点は skin の最初の joint に付ける）。skin の無い形のノードは、ワールドを焼いて、そのノードの骨に重み 1 で付ける
  - モーフ: `targets` の `POSITION` の差分を、(形のノード, targets の番号) ごとの頂点モーフにする（`Animator::SetMorphWeight` で動かせる。法線の差分は読まない）。名前は mesh の `extras.targetNames`、無ければ最初のプリミティブの `extras.targetNames`（VRoid の形）、無ければ「`target<番号>`」。ファイルの中で重なる名前は「`<ノードの名前>/<名前>`」
  - アニメ（`LoadMotion`。`.gltf` と `.glb`）: 最初のアニメ（`animations[0]`）の `translation` と `rotation` の曲線を、ノードごとに 1 本の骨のトラックにした、小数のフレームのキーのクリップ（`MotionClipKind::Sampled`）。値は同じファイルの骨の休みの姿勢からの差で、骨の名前（上の決まり）で結びつく。`LINEAR` は線形と球面の線形補間、`STEP` は段、`CUBICSPLINE` は 1/60 秒ごとの標本にする。最初のキーをフレーム 0 にする。`weights` の曲線は、モーフの名前の決まりでモーフのトラックにする。`scale` の曲線は読まない
  - 同じ `.gltf` / `.glb` を、`LoadModel`（形）と `LoadMotion`（アニメ）の両方で読める（キャッシュは別）。読み方は FBX と同じ（「モデルとモーション（FBX）」の節の例の`.fbx` を `.glb` にする）
  - 同じノードの中で、属性と `targets` の accessor が同じプリミティブ（VRoid の形は、髪の 46〜60 のプリミティブが 1 組の頂点を分け合う）は、頂点を 1 回だけ積む
  - 骨が 1,024 本を超えるモデルは、Error を出して、重みと骨を持たない（ワールドを焼いた）形で読む
- 埋め込みの画像: PNG と JPEG だけ（`mimeType` で見る。`image/jpg` も JPEG として受ける）。テクスチャのキャッシュに「モデルのパス#images/番号」の名前と色の空間の組で入れ（例: `Models/GltfCrate/GltfCrate.glb#images/0`。資産の窓にもこの名前で並ぶ）、同じモデルを何度読んでも、解くのは使われている間に 1 回
  - 画像のバイト（PNG か JPEG のまま）は、Mesh のキャッシュの項目が、Mesh が生きている間だけ持つ（テクスチャが解放されていれば、2 回目からの `LoadModel` はファイルを読まずにこのバイトから解き直す。Mesh が消えた次の `AssetManager::Update` で手放し、その後の `LoadModel` はファイルから読み直す）
  - 読み直せない（ファイルの中にある）。資産の窓の「読み直す」を押すと、Warn「`The texture is not reloaded because it is embedded in a model file (glTF or FBX) (...)`」を出して何もしない（VRM の MToon の値から作ったトゥーンのランプ（「モデルのパス#mtoon/番号」）も同じ）
  - 「#images」の名前は `LoadTexture` に書く名前ではない（その画像の Texture が生きている間だけ当たり、切れると「file not found」の Error になる。埋め込みの画像は `LoadModel` で読む）。Assets に、名前に `#` を含むフォルダは置かない
- 裏読み（`RequestPreload` の `Model`）: 働き手が、形と、材質が使う埋め込みの画像（使い道の色の空間ごとに WIC とミップ。9e1b）を 1 件の仕事で解き、値で返す（FW12-THR-001）。外の画像は、OBJ と同じく 1 枚ずつ別の仕事で読む（データの絵は Data で頼む。裏読みはシェーダーを知らないので、PBR のテクスチャも頼む）
  - 1 件の結果で、形と全部の埋め込みの画像の資源を同じフレームで作る（「1 フレームの量」の予算は結果の単位なので、大きな画像を何枚も埋め込んだ .glb は、そのフレームを長く止める）
  - 取り消しの印は、仕事を始める前と、埋め込みの画像を 1 枚解くたびに見る（途中で取り消すと、解いた物を捨てる）
  - Mesh がキャッシュにあっても、埋め込みの画像のテクスチャが 1 つでも解放されていれば、ファイルから全部読み直す（画像だけを解く仕事は無い）。解けない埋め込みの画像のあるモデルは、頼むたびに読み直し、Error もそのたびに出る
- 読めなかったとき（Error。どのファイルか、どの物か（`meshes[1].primitives[0]` など）、理由。そのモデルは描かれず、ほかは動く）: ファイルが無い・読めない、JSON の誤り（行と桁）、.glb の頭とチャンクの誤り、`asset.version` が 2 でない、`extensionsRequired` にある読めない拡張（Draco など。9e1b からは `KHR_materials_unlit` と `KHR_materials_emissive_strength` は読める）、sparse の accessor、`bufferView` の無い `POSITION` とインデックス（`NORMAL` と `TEXCOORD_0` は仕様どおり 0 で埋める）、範囲の外を読む accessor と bufferView（要素は、数と範囲を確かめてから確保する）、TRIANGLES でないプリミティブ、ノードの木の輪と、親を 2 つ持つノード（scene に 2 回並ぶノードも）、float に収まらない数、ノードの行列で無限大になる位置
  - その材質のテクスチャだけを諦める物（Error を 1 つの画像につき 1 回。形は読む）: 外の画像の uri の誤り（ルートの付いたパス、`:` を含むもの（`http:`、ドライブ名）、制御文字、誤った `%XX`）、PNG と JPEG でない埋め込みの画像、WIC が解けない画像
  - Warn（ファイルごとに 1 回。読むのは止めない）: `texCoord` が 0 でないテクスチャ（9e1b からは PBR のテクスチャも）、読める画像の無いテクスチャ（拡張だけの画像。テクスチャ無し）、骨の一様でない大きさと鏡、回転と移動だけにならない逆バインド行列、同じ骨を違う行列で指す 2 つの skin、重みの無い頂点、既定の重み（mesh の `weights`）が 0 でない `targets`（読まない）、2 つ目からのアニメと、休みと違う `scale` の曲線と、場面の外のノードのチャンネル、モーフの無いノードの `weights` の曲線（どれも読まない。9m2）、skin を指すノードの形に `JOINTS_0` と `WEIGHTS_0` が無い（スキンしない）、`JOINTS_n` と `WEIGHTS_n` の片方だけの組（読まない）、有限でない姿勢になるアニメのキー（飛ばす）。`LoadMotion` は、アニメの無いファイルと、読める channel の無いアニメを Error にする。8f の「スキン、アニメーション、モーフ（動かない姿勢で形だけを読む）」の Warn は、9m2 でやめた。発光のテクスチャを光らせない Warn は、9e1b から、ファイルごとでなく、`LoadModel` のたびに 1 回出す（光るはずだった材質があるときだけ。上の「発光」）
- 壊して確かめたこと（手元の道具の `tests/scripts/break08f.py`。Debug。見本のビルドの出力の写しを壊して、M で出して撮った。8 件とも見込みどおり）
  - `.gltf` の隣の `.bin` を消す: Error「`Engine::TryParseGltf: failed: cannot read the glTF file (Models/GltfPair/GltfPair.gltf: buffers[0]: cannot read "GltfPair.bin" (file not found: <フルパス>)).`」が 1 行。M で箱だけが出る
  - `extensionsRequired` に `KHR_draco_mesh_compression` を書く: 「`... (Models/GltfPair/GltfPair.gltf: the required extensions are not supported (KHR_draco_mesh_compression)).`」
  - 親の箱のプリミティブの `mode` を 1（LINES）にする: 「`... (Models/GltfPair/GltfPair.gltf: meshes[1].primitives[0]: mode 1 is not supported (only TRIANGLES)).`」
  - `.glb` の頭の長さを 1 大きくする: 「`... (Models/GltfCrate/GltfCrate.glb: not a glTF binary (the header says 3173 bytes, but the file has 3172 bytes)).`」（頭の `glTF` を壊すと、全体を .gltf の JSON として読み、「the JSON is broken (line 1, column 1: ...)」になる）
  - `.gltf` の JSON の最後の `}` を消す: 「`... (Models/GltfPair/GltfPair.gltf: the JSON is broken (line 260, column 1: unexpected end of text)).`」
  - 親のノードの大きさを (−1, 0.5, 1) にする: ログは出ない。親子の物が鏡に映った形で描かれ（箱の手前の面の暗いマスが右上）、面は外を向いたまま
  - `.glb` に埋め込んだ PNG の頭（IHDR）を壊す: Error「`Engine::ImageLoader::TryLoadFromMemory: failed: IWICImagingFactory::CreateDecoderFromStream (hr=0x88982F07, Models/GltfCrate/GltfCrate.glb#images/0).`」が 1 行。箱は画像なし（白）で描かれる
- 置き方: モデルごとにフォルダを作り、`Assets/Models/<名前>/` に、`.glb`、または `.gltf` と `.bin` を置く。外の画像は、そのフォルダか `Assets` の中のほかのフォルダに置き、`.gltf` から相対パスで指す（見本の `GltfPair.gltf` は `../../Textures/Checker.png` を指す）。コミットするなら `Assets/README.md` の表に足す（FW12-AST-001）
- Blender の書き出しの設定（File > Export > glTF 2.0 (.glb/.gltf)）: Format は glTF Binary（.glb。画像は埋め込み）か glTF Separate（.gltf と .bin。画像は外のファイル）。Include の Selected Objects、Transform の +Y Up（既定）、Data の Mesh の UVs と Normals、Material の Export は既定のまま
  - モデルの前は、OBJ と同じく Blender の −Y に向けて作る
  - Material の Images を Keep Original（外の画像のまま）にするときは、画像を `Assets` の中に置いてから書き出す（`.gltf` には相対パスで書かれる）
  - シェーダーのノードの Mapping で UV を動かすと、`KHR_texture_transform` が必須の拡張（`extensionsRequired`）として書かれ、モデルごと Error になる。Mapping を外して、UV を直に直す
  - Punctual Lights（光の書き出し）は off のまま（on にすると `KHR_lights_punctual` が必須の拡張として書かれ、Error になる）。アニメーション、スキン、シェイプキーも読める（9m2。アニメは `LoadMotion` で読む。シェイプキーは位置の差分だけ）
  - アルファをつないだ材質は BLEND で書き出される。切り抜き（MASK）にしたいときは、書き出した `.gltf` の `materials` の `alphaMode` を `"MASK"` に、`alphaCutoff` を書き直す（見本の `GltfPair.gltf` は、作る台本が直した）
  - Emission だけの材質（Principled BSDF でない物）は、基本色が黒で書き出されるので、Lit で読むと発光も基本色を掛けて黒く見える（Pbr で読むと、発光の色で光る）
  - 金属と粗さ・法線マップ・遮蔽（9e1b）: Principled BSDF の Metallic と Roughness には、画像を色を分ける節点（Separate Color）で分けて B と G をつなぎ、Normal には接空間の Normal Map の節点を、遮蔽は節点の組「glTF Material Output」の Occlusion に R をつなぐと書き出される（書き出しは、遮蔽と金属と粗さを 1 つの画像（R 遮蔽、G 粗さ、B 金属）にまとめることがある）。データの絵の画像は Color Space を Non-Color にする。見本の `GltfPbr.glb` を作る台本は、手元の道具の `tests/tools/make_gltf_pbr_sample.py`
- 簡易にしているところ: スキンは 1 頂点 4 本まで。モーフは位置の差分だけ（法線の差分は読まない）。アニメは最初の 1 つの移動と回転と重みの曲線だけ（大きさのアニメは無い。3 次の曲線は 1/60 秒ごとの標本で、標本の間は線形）。人型の骨の対応で別のモデルに移す形は「人型の移し」の節。UV は `TEXCOORD_0` の 1 組。PBR の欄（金属と粗さ、法線マップ、遮蔽、発光の色とテクスチャ）は、PBR の欄を読むシェーダーで読んだときだけ使う（Lit は基本色のテクスチャだけで、発光の色は基本色のまま）。頂点の色（`COLOR_0`）は読まない（Blender は材質で使わなくても白の `COLOR_0` を書くことがある）。属性と `targets` の accessor を分け合う複数のプリミティブは、同じノードの中なら頂点を 1 回だけ積む（9m2 から。ノードが違えば積み直す）。ファイルの全部をメモリに読む（PMX と同じ）

### モデル（VRM 0.x）

VRoid Studio などが書き出す VRM 0.x（`.vrm`。glTF のバイナリ（`.glb`）に VRM の拡張 `extensions.VRM` を足した形）を、変換せずに読む（9 の段の 9m3 の ①〜④ と、MToon で描く 9m4）。

- 読み方: `LoadModel(path, shader)` と `LoadMesh(path)` が `.vrm` を glTF として読む（「モデル（glTF）」の節と同じ道。スキン・モーフは 9m2 の形）。プロジェクトの窓の「場面に置く」でも置ける。モーションは読まない（VRM のアニメの形式 VRMA は「モデル（VRM 1.0）と VRMA」の節）
- 向き: VRM 0.x のモデルは、glTF の決まり（前が +Z）と違い、前が −Z を向く。読むときに、X でなく Z の符号を変えて左手系にする（形・骨・逆バインド行列・モーフの全部。前が +Z（`Transform::Forward()`）になり、モデルの左手は −X）
- meta: 題名、作者、版、ライセンス（`licenseName` と `otherLicenseUrl`）、使ってよい人、商用・暴力・性的な利用、ほかの条件の URL を、Info に 1 行で出す（例: 「`VRM 0.x Models/Avatar/Avatar.vrm: title '...', author '...', ...`」）。読むのは止めない（配る前に、条件を自分で確かめる。FW12-AST-001）
- humanoid: 人型の骨の名前とノードを読み、骨の表の骨に人型の骨の印を付ける（9m6。Mixamo などのモーションを人型の骨で当てる。「人型の移し」の節）。VRM 1.0 で必須の 15 本（hips、spine、head と、左右の upperArm・lowerArm・hand・upperLeg・lowerLeg・foot）が無ければ Warn を 1 回出す
- 表情（9m3 の ②）: `blendShapeMaster` の表情を、モーフの表（`Mesh::FindMorphs`）の後ろのグループのモーフにする（`Animator::SetMorphWeight` で動かす）。名前は VRM 1.0 の表情の名前（`aa`・`ih`・`ou`・`ee`・`oh`、`blink`・`blinkLeft`・`blinkRight`、`happy`・`angry`・`sad`・`relaxed`、`neutral`、`lookUp` など）で、0.x の表情の name（`Joy` など）でも引ける（preset の無い表情は name のまま）。bind は、その mesh の targets の頂点モーフを、重み（0〜100 を 0〜1 に）で動かす。`isBinary` の表情は、重みを 0.5 で 0 か 1 に切って当てる。材質の値は `_Color`（基本色を targetValue へ近づける。見た目の色として読む。推測）だけを当て、MToon の欄（`_ShadeColor`、`_OutlineColor` など）の材質モーフは持たない（数を Warn に出す。VRoid の見本は使わない）。インスペクターの表情の並びは、表情だけ（preset の順。preset でない名前は、ファイルの順で後ろ）
- 揺れもの（9m3 の ③）: `secondaryAnimation` の揺れもの（髪、スカート、胸など）を、揺れものの表（`Mesh::FindSpringBones`。`ModelSpringBones`）にする。`Animator::SetSpringBones` に渡すと、`LateUpdate` でモーションと骨の計算の後に揺らす（`SpringBoneSolver`。VRM 0.x の揺れものの手順: 惰性、元の向きへ戻す硬さ、重力、骨の長さ、当たりの球からの押し出し）。ワールドで計算するので、物を動かすと揺れる（PMX の Jolt の揺れものとは別の道）。1 フレームを 1/60 秒以下の刻みに分け、関節の頭が 1 フレームで 1 m より大きく動いたら置き直す。時間の倍率 0 では止まる。調整は `SetSpringBoneEnabled` と、硬さ・重力・抵抗の倍率（`SetSpringBoneStiffnessScale`・`SetSpringBoneGravityScale`・`SetSpringBoneDragScale`）。インスペクターの「揺れもの（SpringBone）」の欄と、関節と当たりを線で出す欄（Debug）。プロジェクトの窓の「場面に置く」も、揺れものの表を渡す
- MToon のシェーダー（9m4）: `Engine::StandardShader::MToon` で読むと、VRM 0.x の MToon の値で描く。光の当たる所の色（`_Color` × `_MainTex`）と陰の色（`_ShadeColor` × `_ShadeTexture`）を、半ランバートに影を掛けた値のしきい値（`_ShadeShift`、`_ShadeToony`）で混ぜ、光の色を掛ける。点光源とスポットは、同じ混ぜ方の色に光の色と減衰を掛けて足す（裏の側は N·L で弱め、影は掛けない。推測）。環境の光は法線の向きと上下の平均を `_IndirectLightIntensity` で混ぜて足し（環境の光が off なら環境光の色）、ここまでの色は光の当たる所の色で頭を打つ。その後に加算のマットキャップ（`_SphereAdd`）と発光を足す。線形の色で計算する。輪郭線の「光と混ぜる」（`_OutlineColorMode` が 1）は、`Material::SetOutlineLightingMix` の割合で、色に光の色と環境光の色（1 で切る）を掛ける（法線を見ない近似で、空から作る環境の光は見ない。どのシェーダーの輪郭線でも効く）。VRM の中の MToon でない材質（`VRM/UnlitTexture` など）は、陰を付けずに基本色のまま描く（光を当てない印があれば光も当てない）。輪郭線の太さの絵（`_OutlineWidthTexture` の R）は、読むときに頂点の輪郭線の倍率へ焼く（どのシェーダーの輪郭線でも効く。輪郭線を描く材質で頂点を分け合うなら大きい方。参照が壊れた絵と読めない絵は Warn を出して一定の太さ）。Material の欄は `SetShadeColor`、`SetShadeShift`、`SetShadeToony`、`SetIndirectLightIntensity`、`SetOutlineLightingMix`。陰の色の絵はトゥーンのテクスチャ（`SetToonTexture`）、マットキャップはスフィア（`SetSphereTexture` と加算）に置く（テクスチャの枡は増やしていない）。インスペクターに MToon の欄が出る。簡易にしているところ: 読むのは VRoid の見本が使う値だけ。陰の濃さ（`_ShadingGradeRate` と絵）、影を受ける割合（`_ReceiveShadowRate` と絵）、光の色を弱める値（`_LightColorAttenuation`）、パラメトリックのリム、UV の動き、深度を書く半透明、描く順のずらし、MToon の色の材質モーフは読まない。画面の太さの輪郭線（`MTOON_OUTLINE_WIDTH_SCREEN`。9m8c）は、遠くでも画面の上で同じ太さに描く（`_OutlineWidth` は画面の高さの百分率で、Material の太さ 1 = 画面の高さの 0.2% に直す。`Material::SetOutlineWidthSpace(OutlineWidthSpace::Screen)`。近くの最小と遠くの上限は無い）。見え方は VRoid Studio と少し違う（推測）
- ほかのシェーダーで読むときの材質（9m3 の ④）: `materialProperties` の MToon（`VRM/MToon`）の値を、`LoadModel` に渡したシェーダーに合わせて写す。Toon（`StandardShader::Toon`）では、陰の色と境目（`_ShadeColor`、`_ShadeShift`、`_ShadeToony`）を 1 本のトゥーンのランプ（「モデルのパス#mtoon/番号」の名前のテクスチャ）に焼き、基本色を光の色と陰の色の成分ごとの大きい方にする（陰の絵が主の絵と同じ VRoid の形で、MToon の色になる。推測）。加算のマットキャップ（`_SphereAdd`）はスフィア（加算）に、縁の光（`_RimColor`、`_RimFresnelPower`）はリムに写す。PBR（`StandardShader::Pbr`）では、金属 0・粗さ 1（推測）、発光の色と絵、法線マップと強さを写す。どのシェーダーでも（MToon も）、輪郭線（`MTOON_OUTLINE_WIDTH_WORLD` は cm を Material の太さに直す。SCREEN は画面の太さの輪郭線にする。9m8c）と、面を消さない `_CullMode` 0 を写し、輪郭線の平均した法線は明示して on にする（UV の継ぎ目で殻が割れないように）。色は、ファイルの値を見た目の色として読む（推測）
- 読まない物: firstPerson と lookAt（一人称の視点と、目の向き）は、Info に 1 行出して読まない。VRM 1.0（`VRMC_vrm`）は「モデル（VRM 1.0）と VRMA」の節
- 置き方: 利用の条件で再配布を許さない VRM は `Assets/Private/<名前>/` にだけ置き、素材のフォルダに、配布元と条件のページの URL と確かめた日を書いた `SOURCE.md` を置く（FW12-AST-001）

### モデル（VRM 1.0）と VRMA

VRM 1.0 のモデル（`.vrm`。glTF のバイナリに `extensions.VRMC_vrm` などを足した形）と、VRM のアニメの形式 VRMA のモーション（`.vrma`。glTF のバイナリに `extensions.VRMC_vrm_animation` を足した形）を、変換せずに読む（9 の段の 9m8）。0.x の拡張（`extensions.VRM`）と両方あるファイルは 1.0 を読む（Info に 1 行）。

- 読み方: モデルは 0.x と同じ口（`LoadModel`・`LoadMesh`・プロジェクトの窓の「場面に置く」）。1.0 の値は 0.x と同じ形に写すので、人型の移し・表情・揺れもの・MToon のシェーダー・ほかのシェーダーで読むときの材質は、「モデル（VRM 0.x）」の節の道のまま動く。資産の窓とプロジェクトの窓の形式は「VRM 1.0」
- 向き: 1.0 は glTF の決まりのまま前が +Z なので、glTF と同じく X の符号を変えて左手系にする（0.x の Z の直しはしない）
- meta（9m8a）: name・version・authors・references・licenseUrl・avatarPermission・commercialUsage・暴力と性的な利用の許し・otherLicenseUrl を 0.x と同じ欄に写し、Info に 1 行で出す（例: 「`VRM 1.0 Models/Avatar/Avatar.vrm: title '...', author '...', ...`」）。読むのは止めない（配る前に、条件を自分で確かめる。FW12-AST-001）
- humanoid（9m8a）: humanBones を 1.0 の名前のまま読み、骨の表の骨に人型の骨の印を付ける。範囲の外の node と、人型の骨でない名前は、数えて Warn
- 表情（9m8a）: preset と custom の表情を、0.x と同じグループのモーフにする（名前は 1.0 の名前のまま。custom はファイルの名前）。morphTargetBinds は重み 0〜1 で頂点モーフを動かし、materialColorBinds は基本色（`color`）だけを材質モーフにする（ほかの型と textureTransformBinds は数を Warn）。isBinary は 0.x と同じ。上書き（overrideBlink・overrideLookAt・overrideMouth）は、Animator がモーフの重みを当てるとき（`ModelMorphState`）に当てる: 上書きを持つ表情の重み w ごとに、まばたき（`blink`・`blinkLeft`・`blinkRight`）・視線（`lookUp`・`lookDown`・`lookLeft`・`lookRight`）・口（`aa`・`ih`・`ou`・`ee`・`oh`）のグループの重みに、`block` は w が 0 より大きければ 0、`blend` は (1 − w) を掛ける（いくつもあれば小さい方。自分と同じ組は上書きしない。0.x のファイルは上書きを持たない）
- 揺れもの（9m8b）: `VRMC_springBone` の springs を、1 本ずつの鎖にする。関節ごとの値（stiffness・gravityPower・gravityDir・dragForce・hitRadius）と center をそのまま使い、最後の joint は尾としてだけ使う（値は使わない）。joints の間のノードと、尾から先の骨は、いちばん近い関節の祖先に付いて行く（0.x は関節の子孫が全部関節なので、動きは変わらない）。当たりは球とカプセル（offset から tail までの線分の、いちばん近い点から押し出す。端は球）。骨でない joint、前の joint の子孫でない joint、ほかの鎖の関節で鎖を切る（数を Warn）。Animator の当たりの線にカプセルも出る（Debug）
- MToon 1.0（9m8c）: 材質の `VRMC_materials_mtoon` を読み、MToon の欄に写す（色は線形の値を見た目の色に直す（FW12-COL-001）。環境の光の向きの強さは 1 − giEqualizationFactor。陰の絵は shadeMultiplyTexture、マットキャップは matcapTexture（matcapFactor が黒なら置かない）。輪郭線の太さの絵は G の成分）。Material の式の版（`Material::SetMToonFormula(MToonFormula::Vrm1)`。材質の印 `MATERIAL_FLAG_MTOON_VRM1`）で、陰の割合を 1.0 の式（N·L にずれを足してから、−1 + toony から 1 − toony の間で段にする）で出す。影は段の前に掛ける（0.x と同じ。推測）。0.x の材質は 0.x の式のまま。輪郭線の太さは、world は m を、screen は画面の高さの比を、Material の太さに直す（screen は「モデル（VRM 0.x）」の節の画面の太さの輪郭線）。読まない物（shadingShiftTexture、リムの絵と光の混ぜと parametricRimLift、uvAnimation、深度を書く半透明、描く順のずらし、白でも黒でもない matcapFactor、1 でない発光の強さ）は、ファイルごとに名前と材質の数を Warn に 1 行
- 読まない物: firstPerson と lookAt は、0.x と同じく Info に 1 行出して読まない
- VRMA（9m8d）: `.vrma` は `LoadMotion`・裏読み・プロジェクトの窓（「試しに読む」「選んだ物に付ける」）で、glTF のモーションと同じ道で読む（最初のアニメ。資産の窓の形式は「VRMA」）。人型の骨の印は humanBones で付ける（骨の名前の表は使わない）ので、人型の移しで VRoid（0.x と 1.0）や X Bot に当たる。表情のノードの translation の X（0〜1 に収める）を、表情の名前（preset は 1.0 の名前、custom は名前のまま）のモーフのトラックにする（VRM のモデルの表情のグループのモーフに名前で当たる）。表情と視線のノードは骨のトラックにしない。視線（lookAt）は読まない（Info に 1 行）。範囲の外の node、人型の骨でない名前、場面の骨でない node は、数えて Warn
- 簡易にしているところ: T ポーズでない休みの姿勢の VRMA は、休みの姿勢の違いを直さない（「人型の移し」の節と同じ）。MToon 1.0 の読まない物は上のとおり
- 確かめ: 本物の VRM 1.0 のモデルと VRMA のファイルでの手の確かめは、まだしていない（確かめたのは Tests12 の自動のテストだけ）
- 置き方: 0.x と同じ（利用の条件で再配布を許さない物は `Assets/Private/<名前>/` に置き、`SOURCE.md` を書く。FW12-AST-001）

### 骨の表とモーションの形（一般の骨、小数のフレームのクリップ）

FBX と VRM のモデルを変換せずに読んで動かす段（9 の段の 9m）の土台（9m1）。読み手は FBX（9m5。「モデルとモーション（FBX）」の節）、glTF（9m2。「モデル（glTF）」の節）、VRM（9m3・9m8。「モデル（VRM 0.x）」と「モデル（VRM 1.0）と VRMA」の節）。骨の表とモーションの形を 2 つずつにし、Animator の口は変えていない。

- 骨の表（`Engine::ModelSkeleton`）の形は 2 つ（`GetKind()`）
  - `ModelSkeletonKind::Pmx`: PMX の骨（休みの位置だけを持ち、休みの回転は無い。付与、IK、変形階層、物理後変形を使う）。計算は 9m1 の前の式のまま
  - `ModelSkeletonKind::General`: 一般の骨（glTF、VRM、FBX）。骨ごとに、親の空間での休みの回転と位置（`ModelBone::m_restRotation`、`m_restTranslation`）と、逆バインド行列（`m_inverseBindMatrix`。読み手が入れなければ、休みの姿勢の逆）を持つ。大きさは持たない（ファイルの骨の大きさと単位は、読み手が位置と頂点に焼く）。計算の順は親が先で、付与と IK は無い（`SetIkEnabled` は何もしない）。PMX の剛体とジョイントの表（`SetPhysics`）は使えない。スキンの行は、逆バインド行列 × 骨の行列
- ポーズの軸: `SetBoneRotation` と `SetBoneTranslation` の値（`BoneLocalPose`）は、どちらの形でも「休みの姿勢のモデルの軸」で書く（親がポーズで回れば、一緒に回る軸。PMX の骨は休みの回転が無いので、親の空間の値と同じ）。一般の骨は、休みの回転を持っていても、同じ値で同じ向きに動く（T ポーズの人形の腕を Z の周りに回すと、骨の向きの決め方が違うモデルでも、腕が同じく上下する）。`ModelPose` が、骨の休みのモデルの空間の回転 W で挟んで親の空間の値に直す（ローカルの回転 = W × ポーズの回転 × 親の W の逆。ローカルの位置 = 休みの位置 + 親の W の逆で回したポーズの移動）。ファイルのローカルの値（親の空間の回転と位置）からポーズを作るときは `Engine::MakeBoneLocalPose`
- モーション（`Engine::MotionClip`）の形は 2 つ（`GetKind()`）
  - `MotionClipKind::Vmd`: VMD のクリップ（整数のフレームのキーと補間の曲線。名前は cp932。「モデル（PMX）」の節の「モーション（VMD）」）
  - `MotionClipKind::Sampled`: 小数のフレームのキーのクリップ（glTF、VRMA、FBX のモーションを、読み手が読むときに休みの姿勢からの差にした物）。キーの時刻は 30 fps のフレーム（小数可。読み手が 秒 × 30 にする）、キーの間は線形（回転は球面の線形補間で短い方を回る）か段、名前は UTF-8。IK の on/off のトラックは無い。移動のキーの無い骨も、移動 0（休みの位置）のキーとして持つ（トラックのある骨は、回転も移動もモーションの値になる）。コードで作るときは `MotionClip::CreateSampled(パス, 名前, 骨のトラック, モーフのトラック, 休みの hips の高さ)`（後ろの 2 つは省ける。高さは人型の移しの腰の縮めに使い、既定は 0）（VMD のクリップのコンストラクターとは別の、名前付きの作り方）
  - どちらの形も、標本は休みの姿勢からの差なので、`SetMotion`・`PlayMotion`・`CrossFadeMotion` などの口は同じで、2 つの形のクリップの間でも混ぜられる。時刻の端とループの折り返しは、クリップの長さ（`MotionClip::GetDurationFrames`。小数のフレームのクリップでは小数もある。`SetMotionFrame` はこの長さに収める。VMD のクリップでは最後のフレームと同じ値）
- 名前の照合（小数のフレームのクリップ）: 骨のトラックは、UTF-8 の名前の全部で当て、当たらなければ、骨とトラックの両方から名前空間の印（最後の `:` まで。FBX の `mixamorig:` など）を外した名前で当てる（`mixamorig:Hips` のトラックは、`Hips` や `mixamorig1:Hips` の骨にも当たる）。同じ名前の骨が 2 本以上なら番号の小さい骨に当てる（Warn）。1 本の骨に当たるトラックは 1 本だけ（後のトラックは、骨に無い名前として数える）。モーフのトラックは、UTF-8 の名前の全部で当てる（切らない）。無い名前などの Warn は VMD のクリップと同じ
- インスペクター（Debug 構成）: 一般の骨の表の Animator は、骨の数の次に「骨の形: 一般の骨（…）」の 1 行を出し、変形階層の行を出さない。小数のフレームのクリップは、長さを小数のフレームと秒で出す
- 簡易にしているところ: 名前で当てる再生は、モーションのファイルの骨の休みの姿勢と、モデルの骨の休みの姿勢が、モデルの空間で同じ（同じリグ）ときに元の動きになる（骨の長さが違うモデルに当てると、移動のキーのある骨の位置がずれる。名前の違うモデルへは、人型の骨の対応で移す。「人型の移し」の節）。骨の大きさのキーは持たない。キーの間の 3 次の補間は持たない（読み手が線形の標本にする。FBX は曲線の接線を読まず、キーの値を線形と球面の線形補間で結ぶ）

### 人型の移し（Mixamo のモーションを VRoid に）

骨の名前と向きの決め方が違うモデルの間で、人型の骨の対応でモーションを移す（9 の段の 9m6）。使う側のコードは要らない（`SetMotion`・`CrossFadeMotion` などの口のまま）。

- 人型の骨（`Engine::HumanoidBone`。`Engine/Graphics/Animation/HumanoidBones.h`）: VRM 1.0 の humanoid の 55 本（hips、spine、chest、upperChest、neck、head、目とあご、左右の脚 4 本・肩と腕 4 本・指 15 本）。名前は `GetHumanoidBoneName`、親は `GetHumanoidBoneParent`（VRM 1.0 の決まりの親）
- 印（読み手が付ける。骨は `ModelBone::m_humanoidBone`、トラックは `MotionSampledBoneTrack::m_humanoidBone`）:
  - VRM 0.x: humanoid の骨。0.x の親指 3 本は 1.0 の名前に直す（thumbProximal → thumbMetacarpal、thumbIntermediate → thumbProximal、thumbDistal はそのまま）
  - VRM 1.0: humanoid の骨（1.0 の名前のまま。9m8a）
  - VRMA: humanBones の骨（名前の表で付いた印を消してから付ける。9m8d）。トラックへの写しと休みの hips の高さは、下の FBX と glTF と同じ
  - FBX と glTF: Mixamo の名前の表（`TryGetMixamoHumanoidBone`。名前空間の印を外した名前。`Spine`・`Spine1`・`Spine2` → spine・chest・upperChest、`LeftArm`・`LeftForeArm` → leftUpperArm・leftLowerArm、`LeftUpLeg`・`LeftLeg` → leftUpperLeg・leftLowerLeg、`LeftToeBase` → leftToes、`LeftHandThumb1〜3` → 親指の 3 本、`LeftHandIndex1〜3` など（`Pinky` は little）→ 指の 3 本。端の骨（`HeadTop_End`、`LeftHandIndex4` など）は人型でない）。名前で hips に当たる骨の無い骨の表には付けない。モーションのファイルは、ファイルの骨の印をトラックに写し、休みの hips の高さをクリップに持たせる（`MotionClip::GetHumanoidHipsHeight`）
  - 引き方: `ModelSkeleton::TryGetHumanoidBoneIndex`、`GetHumanoidBoneCount`、`GetHumanoidHipsHeight`（hips の休みの位置の Y）。PMX の骨の表と VMD のモーションは印を持たない（今までどおり名前で当たる）
- 当て方（`MotionBinding`）: まず名前で当てる（同じリグの X Bot と Mixamo のモーションは、今までどおり名前で当たり、動きは変わらない。名前で当たった骨は同じリグとみなし、下の hips の縮めと親の回転の移しをしない。名前は同じで体の大きさが違うモデルでは、hips の移動を縮めない）。名前で当たらないトラックのうち印のあるトラックを、骨の表の同じ人型の骨に当てる。ポーズの回転は「休みの姿勢のモデルの軸」の値なので（「骨の表とモーションの形」の節のポーズの軸）、標本の回転をそのまま置く（元と先の休みの姿勢がどちらも T ポーズなら、同じ向きに動く）
  - hips の移動は、休みの hips の高さの比（先 ÷ 元。VRoid の β の 1 と X Bot のモーションなら約 0.87）で縮める。ほかの人型の骨の移動は置かない（休みの位置）
  - 先の骨の表に無い人型の骨（upperChest など）のトラックの回転は、子の人型の骨（neck と左右の肩）の回転に掛ける。元のモーションに無い人型の骨（目など）は動かさない（休みのまま）
  - 人型の骨で当てたトラックがあれば、結びつけるたびに Info を 1 行出す（「`52 tracks of the motion ... are retargeted by humanoid bones (hips translation x 0.873; 0 tracks of missing parents fold into children).`」）
- 見る所（Debug）: 資産の窓の Mesh の行に形式、骨と人型の骨の数（「人型 54 / 55」）、表情と揺れものの数、VRM の題名・作者・ライセンス、モーションの行に形式、長さ（秒とフレーム）、人型のトラックの数、元のキーの刻み。インスペクターの Animator に、人型の骨の数と、モーションを人型で当てたトラックの数と腰の比、「人型の骨の対応を出す」（当たった骨の一覧）、モーションの形式と元の刻み、骨を選ぶ欄に人型の骨の名前。VRM の表情の欄は preset の順
- 簡易にしているところ: 元と先の休みの姿勢の違い（A ポーズ、腕や脚の角度の違い）は直さない（Mixamo と VRoid はどちらも T ポーズ）。腕のねじれの骨の分け、指の向きの違い、手と足の IK（足の滑り）、体の大きさの違いによる手足の位置のずれは直さない（腕が胴と胸に入るずれだけは、下の「腕を体から出す」で逃がす）

#### 腕を体から出す（体の当たりの押し出し）

体の形の違うモデルへ移した動きで、腕が胴と胸に食い込むのを、腕を外へ逃がして消す。使う側のコードは要らない（`Animator::SetModel` が Mesh の表を受け取る）。

- 体の当たりの表（`Engine::ModelBodyColliders`。`Engine/Graphics/Animation/ModelBodyColliders.h`）: 人型の骨のある、スキンの重みを持つモデルを読むときに 1 回、頂点から作る（`Mesh::FindBodyColliders`。形式は選ばない。作れなければ持たない）。頂点は、4 本の重みのうちいちばん大きい骨で分ける
  - 胴: spine・chest・upperChest に付いた頂点を、spine の高さから脇の下（上腕の付け根の高さ − 上腕の太さ）まで 5 cm ずつ輪切りにし、輪ごとの左右の幅と前後の奥行き（2〜98 % の値）から、水平のカプセル（長い方の向きの線分。半径 = 短い方の半分）を作る。幅は肩の関節より外に出さず（脇の下の上着や袖の付け根の頂点が胴の骨に付いていても、腕の中に胴を作らない）、上の端（高さ + 半径）が脇の下を越える輪は作らない（肩の関節と上腕の付け根を胴の中に入れない）
  - 出っ張り: chest か upperChest の下の人型でない骨（VRoid の胸の骨など）に付いた頂点を、骨の組ごとに 1 つの球にする（中心は平均、半径は 90 % の値）。胴の輪切りには入れない
  - 腕: 上腕・前腕・手と指に付いた頂点の、骨の線分からの距離の中ほど（50 %）の値を、線分ごとの半径にする（広い袖は布で体に当たると潰れ、親指は手の線分から外れるので、外の端で測らない）。上腕は付け根の側の 3 割（肩の頂点）を除いて測る。手の先は、前腕から手の向きに、手と指の頂点の 90 % の値の長さだけ伸ばした点
- 押し出し（`Engine::ArmBodySolver`。`Animator::LateUpdate` が、モーションを置いた後、物理と揺れものの前に回す）: 左右の腕ごとに、腕の 3 本の線分（上腕は付け根の側の 3 割を除く）と体の当たりの、いちばん深い食い込み（半径の和 + 余白 − 距離）を求め、肩を中心に、その点が離れる向きへ動く回転を上腕に掛ける（最大 3 回。肘と手首はそのまま）。補正の角度は 45 度まで。増える向きはすぐ当て、減る向きは時定数 0.025 秒で緩める（約 0.1 秒で 0 に近づく）。モーションが上腕を書き直さないフレーム（止めている間など）は、前に書いた補正を重ねない
- 欄（Animator のインスペクターの「腕と体」。体の当たりの表があるときだけ出る）: 「腕を体から出す」（`SetArmBodyPushMode`。自動（既定）: 今のモーションに人型の骨で移したトラックがあるときだけ / 常に / しない）、「体の当たりの余白」（`SetBodyMargin`。既定 0.01 m）、「腕の補正（左・右。度）」（読むだけ。保存しない）。効かなくなったら（しないにする、人型で移していないモーションに替える、表を外す）、前に書いた補正をポーズから外す
- 見る所（Debug）: インスペクターの「体の当たりを線で出す」（胴と出っ張りは緑、腕は桃色のカプセル）と、胴のカプセル・出っ張りの球・腕の数と押し出しているか
- 簡易にしているところ: 回すのは上腕だけ（肘を開く、肩から回すことはしない）。胸の前で腕が交わる動き（拍手、腕組み）では、手が胸の前で止まる。胸の当たりは胸の揺れを追わない（胴の骨に付く）。体の当たりは腕どうし・脚とは見ない。スキンの崩れ（脇と肩で袖が潰れる）は直さない。PMX の骨の表（人型の印が無い）と物理で揺らす物には効かない

### モデルとモーション（FBX）

FBX（バイナリの 7.x。Mixamo、Maya、Blender などが書き出す形）のモデルとモーションを、変換せずに読む（9 の段の 9m5）。読み手は自作で、外部のライブラリは使わない。

- 読めるもの（形）: Mesh の形の全部（1 つの Mesh にまとめる。材質ごとのサブメッシュ）、多角形（3 角・4 角・5 角以上。三角形に分ける。凹んだ多角形も分けられる）、法線と UV の 1 組目（割り当ての形は、角ごと・制御点ごと・多角形ごと・全部同じ。法線が無ければ面の法線）、多角形ごとの材質、スキン（クラスターの重み。1 頂点 4 本まで）、骨（クラスターが指す Model、LimbNode と Root の Model、スキンのあるファイルのスキンの無い形の Model と、その先祖）、材質（Lambert と Phong）、テクスチャ（外のファイルと、埋め込みの PNG・JPEG）
- 読めるもの（モーション）: 最初の AnimationStack の最初の層の、移動と回転の曲線（`Lcl Translation`・`Lcl Rotation`）
- 座標と単位: ファイルの軸（GlobalSettings の UpAxis・FrontAxis・CoordAxis）で右手系の Y が上の形にしてから、X の符号を変えて左手系にし、三角形の順を逆にする（glTF と同じ直し方。Z が上のファイルも読める）。単位は UnitScaleFactor で m にする（cm のファイルは 0.01 倍）。モデルの前（+Z）は Transform の前と同じ。UV は下が原点なので、V を 1 − V にする
- `LoadModel(path, shader)` で、形と、材質ごとの Material を読む。スキンのあるファイルは、PMX と同じく `Animator` に骨の表を渡すと動かせる（骨の表は一般の骨の形。「骨の表とモーションの形」の項）。`LoadMotion(path)` で読んだクリップは、`SetMotion` か `CrossFadeMotion` に渡して、`PlayMotion` で再生する（VMD のクリップと同じ口）

```cpp
// m_pbrShader は、GameMain から受け取る PBR のシェーダー（Lit や Toon でも読める）
Engine::Model robot = assets.LoadModel("Models/Robot/Robot.fbx", m_pbrShader);
Engine::GameObject& object = CreateObject("Robot");
Engine::Animator& animator = object.AddComponent<Engine::Animator>();
animator.SetSkeleton(robot.m_mesh != nullptr ? robot.m_mesh->FindSkeleton() : nullptr); // スキンの無いファイルは骨無し
Engine::MeshRenderer& renderer = object.AddComponent<Engine::MeshRenderer>();
renderer.SetMesh(std::move(robot.m_mesh));
renderer.SetMaterials(std::move(robot.m_materials));
// アニメ（モデルと同じファイルでも、アニメだけのファイルでもよい。骨の名前で結びつく）
animator.SetMotion(assets.LoadMotion("Models/Robot/Run.fbx"));
animator.SetMotionLooping(true);
animator.PlayMotion();
```

- 骨と休みの姿勢: 骨の休みの姿勢は、バインドのときの姿勢（クラスターの `TransformLink`、無ければ BindPose、無ければ Model の既定の値）。軸と単位と、親の Model の一様な大きさは、頂点と骨の位置に焼く（骨の表は大きさを持たない）。変換は、PreRotation・PostRotation・回転の順（6 通り）・ピボットと offset を読む（`RotationActive` が 0 の Model は、PreRotation・PostRotation・回転の順を使わない）。スキンのあるファイルの、スキンの無い形は、その Model を骨にして重み 1 で付ける（親の骨に付いて動く）
- モーションの値: 骨ごとに、その骨の曲線のキーの時刻を合わせた時刻で、ローカルの変換を作り、そのファイルの骨の休みの姿勢（モーションだけのファイルは、Model の既定の値の姿勢）からの差にする（小数のフレームのキーのクリップ。時刻は、最初のキーを 0 にした 30 fps のフレーム）。曲線の接線は読まない（キーの間は線形と球面の線形補間で補う。毎フレームのキーなら元の動きになる。キーがフレームより空いた 3 次の曲線は Warn）。段の補間のキーは、次のキーの少し前にも標本を置いて、値が飛ぶ形を保つ。骨ごとに、移動と回転の全部の成分のキーの時刻を合わせてから、1 フレームの 1/1000 より近い時刻は 1 つの標本にまとめる（長いクリップで、前の標本と同じ float のフレームに丸まった標本は、後の値で上書きする）。腰の移動は、そのまま骨の移動に置く（物の Transform は動かさない）
- 骨の名前の結びつけ: トラックの名前は Model の名前（UTF-8。`mixamorig:Hips` など）。モデルの骨に、名前の全部か、名前空間の印（最後の `:` まで）を外した名前で当たる。モデルとモーションの骨の休みの姿勢が少し違っても（同じリグで、関節の向きの持ち方が違うファイルなど）、休みの姿勢からの差を当てるので、モデルの休みの姿勢からの同じ動きになる
- 材質: glTF と同じ形の表に写してから Material にする。基本色は DiffuseColor × DiffuseFactor（見た目の色としてそのまま入れる。推測: FBX の色の空間は書き手で違い、Blender は線形の値を書く見込みで、そうなら暗く濃く出る。Blender で書き出した FBX と glTF の同じ色の見比べで確かめる）、不透明度（`Opacity` か、1 − TransparentColor の平均 × TransparencyFactor）が 1 より小さければ Blend、金属は 0、粗さは Phong の Shininess から（指数 n のとき (2 / (n + 2)) の 4 乗根。Lambert と、鏡面の無い材質は 1）、発光は EmissiveColor × EmissiveFactor、Model の Culling が CullingOff なら両面。テクスチャは、基本色（DiffuseColor）と法線マップ（NormalMap）につながる物を読む。外のファイルは `.fbx` のフォルダからの相対パス（`..` を含むパスとルートの付いたパスは、Assets の中に留まる物でもファイルの名前だけにして `.fbx` の隣を探す。名前が空・`.`・`..` になるパスはテクスチャ無し）、埋め込みの画像は、glTF と同じく「モデルのパス#images/番号」の名前でテクスチャのキャッシュに入る
- 読まないもの: ASCII の FBX と、7.0 より古い版（Error。バイナリの 7.x で書き出し直す）、ブレンドシェイプ、2 組目からの UV、頂点の色、NURBS などの Mesh でない形、カメラと光（どれも Warn）、2 つ目からの AnimationStack と層（Warn）、大きさの曲線（Warn）、骨が 1,024 本を超えるモデルのスキン（Error を出して、動かない形で読む）
- 誤りと癖: 形の誤り（頭が FBX でない、範囲の外を指す位置と長さ、解けない圧縮の列、範囲の外の制御点を指す多角形、三角形が 1 つも無い）は、パスと理由（とバイトの位置）を Error に出して読まない。データの癖（5 本以上の重み（重い 4 本にして和を 1 に直す）、重みの無い頂点（最初の骨に付ける）、範囲の外の重みの番号、3 角より少ない多角形、親が輪になった Model、正しい UTF-8 でない名前、0 から遠すぎる時刻・有限でない値・時刻が増える順でない曲線のキー（捨てる）など）は、直して、原因ごとに Warn を 1 回出す。壊れた入力で大きく確保せず止まらないように、形の多角形の角の数の合計（形を指す Model ごとに数える）と、モーションの曲線のキーの数の合計（曲線をつなぐ Model ごとに数える）は、どちらも 2^24 を上限にして、超えれば Error で読まない。耳を切る作業にもファイルごとの予算を置き、使い切ったら残りの多角形は扇の形に分ける（Warn）
- 簡易にしているところ: 親の Model の大きさが一様でないか、鏡に映す（行列式が負の）親の下の骨は、位置がずれることがある（Warn。鏡の親の下では、移動の軸が 1 本食い違う見込み。推測）。キーの間の 3 次の補間と、大きさのアニメは持たない。テクスチャのアルファからは Blend にしない（不透明度の値で決める）。根の動きを物の Transform へ移す口は無い

### Material の描き方（両面、切り抜き、半透明）

- 動作確認の DemoScene: 自作の `Assets/Textures/Lattice.png` を貼った格子の箱を、切り抜きと両面にして回し、A を 0.4 にした赤と青のガラスの箱を回す。自作の `Assets/Models/ToonBall/ToonBall.obj` の球を手前の下に 3 つ並べる（左は比べるための Lit で、やわらかい反射を付ける。真ん中は縁の光を足し、黒に近い輪郭線を付けた Toon。右はやわらかい陰を掛け、紺の太い輪郭線と、光の側の段の付いた白い反射と、縁のリムを付けた Toon。「反射」と「リム」の項目）。その左の PMX の球は「モデル（PMX）」の節。右奥の回る Marker（`SpinningMarker`）の青い鼻は、発光の強さを 1 にして光らせ、MainCamera のブルームでにじませる（発光の見本。左奥の止まった Marker の橙の鼻は光らない。「発光」の項目）。インスペクターで格子の箱（`LatticeCube`）の「アルファの使い方」を `Opaque` にしてから「発光の強さ」を上げ、「発光のマスク」を `BaseColorAlpha` にすると、格子の棒だけが光る（`Cutout` のままでは穴が捨てられるので、マスクの違いは見えない）
- 両面: `Material::SetDoubleSided(true)` で、裏の面も描く（既定は false で、裏を消す。表は時計回り）。PMX の材質のフラグ（bit0）と同じ意味
- 切り抜き: `Material::SetAlphaMode(Engine::AlphaMode::Cutout)` で、テクスチャのアルファ × 基本色の A が、切り抜きの境目（`Material::SetAlphaCutoff`。0〜1 で、既定は 0.5。範囲の外と有限でない値はアサートで止まる）より小さい画素を描かない。境目ちょうどの画素は描く。捨てた画素は深度も書かないので、穴から後ろの物が見える。柵や葉のように、アルファが 0 か 1 の絵に使う（なだらかなアルファの縁は、硬い縁になる。MSAA のときは、縁が 1 画素ほどの幅でなめらかになる。「アンチエイリアス（MSAA）」の節）。既定の `Engine::AlphaMode::Opaque` は、アルファで画素を捨てない
- 半透明: 基本色の A が 1 未満の Material と、`Material::SetAlphaMode(Engine::AlphaMode::Blend)` の Material は、テクスチャのアルファ × 基本色の A で、後ろの色と混ぜて描く（乗算済みでないアルファ）。A が 0 以下なら、どのモードでも描かない。描くかと混ぜるかは毎フレーム決めるので、A を動かすと（フェード、MMD の材質のモーフ）、モードを変えなくても描き方が移る。`Engine::AlphaMode::Blend` は、A を 1 にしてもテクスチャのアルファで混ぜたい絵（なだらかなアルファで重ねる、MMD の表情の材質など）に使う（`LoadModel` は、テクスチャに透ける画素のある材質を `Engine::AlphaMode::Blend` にする）
- 混ぜて描く物の順と深度: 不透明の物を全部描いた後に、物ごと（MeshRenderer ごと）にカメラから遠い順で描く（距離は、物の原点のワールドの位置（`Transform::GetWorldPosition`。子の物は親の動きを含む）とカメラの間の長さ）。1 つの物の中は、サブメッシュの番号の順のまま描く。描画の層（`MeshRenderer::SetLayer`）は、不透明の物と混ぜて描く物の、それぞれの中の順だけを決める（層の小さい混ぜて描く物も、不透明の物の後に描く）。深度は LESS_EQUAL で比べ、書かない（不透明の物の奥では隠れ、混ぜて描く物どうしは消し合わない）。デバッグの線は、混ぜて描く物の上に出る
- OBJ の `LoadModel` は両面と切り抜きを選ばない（`.mtl` に語が無い）ので、Material はいつも片面で、切り抜きにしない（PMX は材質のフラグの bit0 で両面を決め、切り抜きにはしない）。アルファの使い方は、テクスチャに透ける画素（アルファが 255 でない画素）があれば `Engine::AlphaMode::Blend`、無ければ `Engine::AlphaMode::Opaque` にする（`d` が 1 未満の材質は、モードによらず A で混ぜて描く。「材質（.mtl）と LoadModel」の節の「テクスチャのアルファ」）。変えるときは `FindMaterial` で探して設定する。Game が作った Material の既定は、片面で `Engine::AlphaMode::Opaque`
- 標準のシェーダー: Material は、作るときか `LoadModel` に渡したシェーダーで描く。Engine の標準のシェーダーは、GameMain で `GetRenderSystem().GetStandardShader(...)`（`Engine::Application`）から取る。両面、切り抜き、半透明は、どのシェーダーでも同じに効く
  - `Engine::StandardShader::Lit`: テクスチャの色 × 基本色に、平行光源（ランバート）と環境光で陰影を付け、点光源とスポット（ランバート × 減衰。「光」の節）の光を足す。トゥーンとスフィアのテクスチャは使わない。Material の光を当てない印（`Material::SetUnlit`。9e1b）が立っていれば、テクスチャの色 × 基本色をそのまま出す
  - `Engine::StandardShader::Toon`: MMD の標準の材質の式。基本色 × 光の色（1 で切る）× テクスチャの色に、スフィアのテクスチャ（`Material::SetSphereTexture`。ビュー空間の法線で読む）を `Material::SetSphereMode` で掛けるか（`Engine::SphereMode::Multiply`）足し（`Engine::SphereMode::Add`）、トゥーンのテクスチャ（`Material::SetToonTexture`。縦のランプで、上が光の側、下が影の側）を掛ける。ランバートの陰は付けず（陰はトゥーンだけで付くので、トゥーンの無い Material は平らに見える）、場面の環境光は使わない。スフィアは、既定の `Engine::SphereMode::None` と、スフィアのテクスチャの無い Material では使わない。頂点のシェーダーは Lit と同じ
  - `Engine::StandardShader::Pbr`（9e1b）: 金属と粗さの PBR。基本色と、Material の PBR の欄（金属、粗さ、法線マップ、金属と粗さ・遮蔽・発光のテクスチャ、発光の色）を読み、平行光源と点光源とスポットと環境光で陰影を付ける。頂点のシェーダーは Lit と同じ。「PBR（金属と粗さ）と法線マップ」の節
  - `Engine::StandardShader::MToon`（9m4）: VRM 0.x の MToon。光の色と陰の色をしきい値で混ぜるトゥーン（線形の色で計算する）。使い方は「モデル（VRM 0.x）」の節
  - テクスチャは、描く部品が Material ごとに b9 のルート定数の番号に置く（Bindless。0 基本色、1 トゥーン、2 スフィア、3 法線マップ、9 金属と粗さ、10 遮蔽、11 発光。正本は `ShaderConstants.h`）。無いものは 1×1 の白にする（法線マップは、無ければ印を立てず、読まない）。サンプラーは s0（線形で繰り返す。基本色と PBR のテクスチャ）と s1（線形で端を伸ばす。トゥーンとスフィア）の 2 つ
- 輪郭線: `Material::SetOutlineEnabled(true)` の Material は、OutlinePass が、頂点を法線の向きに押し出した殻を、表を消して（裏の面だけを）輪郭線の色（`Material::SetOutlineColor`。既定は (0, 0, 0, 1)。基本色の A は掛けない）で描く。PMX の材質のフラグ（bit4）、エッジの色、エッジサイズと同じ意味。どのシェーダー（Lit でも Toon でも）の Material にも描き、テクスチャは読まない（シェーダーは Engine の `Engine::StandardShader::Outline` で、Material には使わない）。殻の作り方は `Material::SetOutlineTechnique`（既定は `Engine::OutlineTechnique::VertexShader`。`MeshShader` にすると、メッシュシェーダーのある GPU では、Mesh を作るときに分けたメッシュレットからメッシュシェーダーが同じ殻を作る。無い GPU では Warn を 1 回出して頂点シェーダーのまま。7 の段の 7b。「設計と規約」の節）
  - 太さ（`Material::SetOutlineSize`。既定は 1。0 以上で、負の値と有限でない値はアサートで止まる）: 太さ 1 あたり、ワールドの長さ 4.6 mm（0.0046）と、画面の 2 px 分のワールドの長さの、大きい方だけ押し出す（近くではワールドの長さ、遠くでも 2 px。`EngineAssets/Shaders/ModelVertex.hlsli`（OutlineVS と OutlineSkinnedVS が include する）の `OUTLINE_WORLD_PER_SIZE` と `OUTLINE_MIN_PIXELS_PER_SIZE`）。法線はワールドで長さ 1 に直すので、物を拡大しても、輪郭線のワールドの太さは変わらない
  - 頂点ごとの倍率: PMX のモデルは、頂点のエッジ倍率も太さに掛ける（0 の頂点は押し出さないので、そこで線が消える）。OBJ と `MeshPrimitives` の形は倍率を持たず、全部の頂点が 1（材質の太さのまま）
  - 平均した法線（`Material::SetOutlineAveragedNormalsEnabled`。既定は true。false なら頂点の法線で押す（MMD と同じ））: true の Material は、殻を、頂点の法線の代わりに、同じ位置（どの成分の差も 1e-5 以下。`Engine::kOutlineNormalWeldDistance`）の頂点の法線を平均した向きに押し出す。法線の分かれる所（箱の角と辺、円柱の蓋の縁、髪の先、服の縁）でも殻が割れず、輪郭線がつながる。平均した向きと太さの倍率は、`Mesh::Create` が、どの Mesh にも 4 本目の頂点バッファとして作る（`Source/Engine/Graphics/OutlineNormals.h` の `BuildOutlineNormals`。OBJ、PMX、`MeshPrimitives` の形のどれも）。法線がなめらかにそろった所（球、PMX のモデルの大部分）は、印が on でも頂点の法線のまま（ビットまで同じ）
    - 殻の形: 太さに 1 / dot(平均した向き, 頂点の法線) の倍率（1〜2）を掛け、殻の面が、元の面の平面から太さの分だけ離れるようにする（殻は、面の平面から太さの分だけ大きい形になり、角は丸くならない）。そのため、斜めから見る硬い辺の線は、頂点の法線で押したときより太くなる。2 つの面の法線の間の角が 120 度を超える縁（面と面の間が 60 度より鋭い、とがった縁）など、内積が 0.5 未満の頂点は、倍率が 2 で止まり、その面の線は太さより細くなる。円柱は、側面の頂点がどれも蓋の縁と同じ位置にあるので、側面の殻全体が 45 度の向き（側面と蓋の法線の平均）に押し出される。3 つ以上の向きがばらばらな束では、頂点ごとに倍率が違い、殻が少しずれる（割れよりは小さい）
    - 平均しない束: 束の頂点の、平均した向きとの内積の最小が 0.25（`Engine::kOutlineNormalMinDot`）より小さい束（裏表の板や、ほぼ反対の向きを含む束）は、打ち消し合うので、束の全部を頂点の法線のまま（倍率 1）にする（そこでは割れが残る）
    - 材質の境目: 束は材質をまたいで作る（PMX は全部の材質が 1 本の頂点バッファを使う）。そのため、材質の境目の殻が閉じるのは、境目の両側の材質が on で、太さ（`Material::SetOutlineSize`）が同じときだけ。片側だけ on の境目は、すき間が小さくなるが残る（on の側の向きには、off の側の法線も入る）
    - 前提: 大きさが一様な拡大縮小だけ（今の輪郭線と同じ）。大きさの違う拡大縮小の物（例: (1.4, 0.1, 1.4) の箱）では、平均した向きが傾き、薄い向きの面の線が細くなるので、印を off のままにする。スキンの物は、休みの姿勢で平均した向きを骨で回す。頂点モーフは位置だけを動かすので、平均した向きは休みの姿勢のまま
    - PMX の `LoadModel` は off のまま（MMD は頂点の法線で押す）。割れを直したい材質と、それに接する材質をそろえて、Game のコード（`FindMaterial`）かインスペクターで on にする
    - 費用: 頂点ごとに 16 バイト（約 10 万頂点の PMX で約 1.6 MB）と、読み込むときの、頂点の数にほぼ比例する時間（約 10 万頂点の PMX で 30〜40 ms ほど。Release。メッシュの CPU の段（`TryPrepareMeshData`）で作るので、裏読みなら働き手のスレッドにかかる。8e）。印が off の Material の物にもかかる
  - 描かないとき: 輪郭線が false、太さが 0、輪郭線の色の A が 0 以下、混ぜて描く Material（基本色の A が 1 未満か `Engine::AlphaMode::Blend`）。混ぜて描く物は深度を書かないので、殻の裏がシルエットの内側に見えてしまうため（`Material::ShouldDrawOutline` が、OutlinePass と同じ判定を返す）。輪郭線の色の A が 1 未満なら、後ろの色と混ぜる
  - 描く順: 影の絵（ShadowPass。「影」の節）→ 場面の的への切り替え（SceneTargetPass。9e1a からは、効果と MSAA の有無によらず、いつも。「色の扱い（線形の色と HDR）」、「ポストエフェクト」と「アンチエイリアス（MSAA）」の節）→ 不透明の物（OpaquePass）→ 草木（VegetationPass。VegetationComponent が草木を積んだときだけ。「地形」の節の「草木を描く」）→ 空（SkyPass。カメラに SkyComponent があるときだけ。「空」の節）→ 輪郭線（OutlinePass）→ 霞（AtmospherePass。カメラに SkyComponent があり、霞の距離の倍率が 0 より大きいときだけ。メインの視点だけ。9e2w の a⑤）→ 水面（WaterPass。WaterSurface があるときだけ。「水面」の節。9e2w の c）→ 混ぜて描く物（TransparentPass。Engine の標準のシェーダーは自分で霞を掛ける）→ 粒（ParticlePass。「パーティクル」の節）→ 遮蔽（AmbientOcclusionPass。カメラの AO が on のときだけ。「遮蔽（AO）」の節）→ 体積の火（FireVolumePass。FireVolumeComponent があるときだけ。AO が炎を暗くしないように AO の後ろ。「体積の火」の節）→ 編集用の線（EditorLinePass。Debug 構成の Scene の窓の格子だけ。「Debug の画面」の節）→ ポストエフェクト（PostEffectPass）→ 3D 空間の字（WorldTextPass。WorldText があるときだけ。メインの視点だけ。「文字」の節）→ 画面の 2D と字（SpritePass。UiImage か UiText があるときだけ。「2D / UI（画面の画像）」と「文字」の節）→ デバッグの線（DebugLinePass。Debug 構成）→ ImGui の窓（ImGuiPass。Debug 構成。Game が足したパスより後の、いつも最後。8c-1）。このパスを並べるのは `Source/Engine/Core/StandardRenderPasses.h` の `AddStandardRenderPasses` と `AddStandardDebugRenderPasses` で、並びの理由もそこに書く。輪郭線は深度を書くので、混ぜて描く物は、輪郭線の奥では隠れ、手前では輪郭線の上に混ざる
  - D3D12 の形（3 の段のレーン R の R-3）: OutlinePass は、鍵（Outline、`CullFront`、`ReadWrite`、`AlphaBlend`、三角形、今の描く先の形式）の PSO で描く（起動時の表で作る）。頂点の入力は、スロット 0（頂点）、スロット 1（頂点ごとの倍率）、スロット 4（平均した法線）の 3 本で、(Mesh, スキンか) が変わるたびに一緒に置く。倍率を持たない Mesh のスロット 1 には、Draw の頭でアップロードのリングに書いた 1.0 を 1 つ、ストライド 0 で置く（全部の頂点が同じ 1.0 を読む。D3D11 版は、パスが持つ 4 バイトの IMMUTABLE のバッファだった）。人形（スキンの要求）は Outline のスキンの版（`OutlineSkinnedVS`。PSO の鍵の `m_isSkinned`）で描き、スロット 2・3 と b4 は `SkinnedDrawBindings` が置く。D3D11 版のように、終わりに状態を既定へ戻したり、スロットを外したりしない（状態は PSO の中にあり、後のパスは自分の PSO を置く。後の PSO の入力レイアウトはスロット 1 と 4 を読まない）。1 フレームの数（FW12。3 の段の R-3 の時点。DOD-1 の ③ で ObjectCB は無くなり、輪郭線は b1 に物の番号を置くだけになった）: DemoScene の輪郭線は、アップロードのリングを 1 フレームに約 54 KB 使う（Debug で 53,696 バイト。人形の骨の行が 49,152 バイト、輪郭線の 9 つの要求の ObjectCB と 9 つの Material の OutlineCB が 256 の境界で 18 枠（最後の ObjectCB は大きさの 80 バイトまでなので 4,432 バイト）、残りの 112 バイトは前のパス（空）の最後の枠の残り（Draw の頭の 1.0 の 4 バイトはこの中に入る。量は前のパスの終わる位置で変わる））

- 発光: `Material::SetEmissionStrength`（0 以上。既定は 0 で光らない。負の値と有限でない値はアサートで止まる）の Material は、Lit でも Toon でも（Pbr は 発光の色 × 発光のテクスチャ × 強さ。「PBR（金属と粗さ）と法線マップ」の節）、光と影（Toon はトゥーンも）を掛けた後の色に、材質の色（基本色 × 基本色のテクスチャの色）× 強さ を足す（`EngineAssets/Shaders/Emission.hlsli` の `ComputeEmissionPS`）。光の色、影、トゥーンのランプには左右されず、影の側でも同じだけ明るくなる。材質モーフで基本色が変わると、足す色も変わる
  - にじみ: 足した後の色（光と影の後の色 + 材質の色 × 強さ）が、カメラのブルームの閾値（既定 1。「ポストエフェクト」の節）を超えた所だけが、周りへにじむ。ブルームが off のカメラでは、明るくなるだけでにじまない。材質の色 × 強さ が閾値を超えれば、光の向きや影によらずどこでも光る。それより小さくても、光の当たる側では和が閾値を超えて光ることがあるので、強さが小さいと明るい側だけがにじむ（暗い色の材質、光の弱い場面、影の側ほど強さが要る）。動作確認の DemoScene の回る Marker の鼻は、青 1.0 × 強さ 1 で、足す色だけでは青がちょうど 1 だが、光の後の青（環境光の分 0.25 以上）に足すので、影の側でも閾値を超える
  - マスク（`Material::SetEmissionMask`。既定は `Engine::EmissionMask::None` で、材質の全体が同じ強さで光る）: `Engine::EmissionMask::BaseColorAlpha` にすると、基本色のテクスチャのアルファを強さに掛け、アルファの大きい所（模様）だけが光る（テクスチャの無い Material は全体が光る）。テクスチャのアルファは切り抜きと透明度にも使われたままなので、マスクに使う Material は、アルファの使い方を `Engine::AlphaMode::Opaque` にし、基本色の A を 1 にする（そのときだけ、アルファは発光だけに効く。`LoadModel` は、透ける画素のあるテクスチャの材質を `Engine::AlphaMode::Blend` にするので、`Opaque` に直す。A を下げる材質モーフやフェードの間は、アルファが透明度にも効き、光らない所が透ける）
- 反射（段の付いたスペキュラ）: `Material::SetSpecularEnabled(true)`（既定は false）の Material は、Lit でも Toon でも、光と影（Toon はトゥーンも）の後の色に、反射の色（`Material::SetSpecularColor`。RGB。既定 (1, 1, 1)）× 光の色 × 段 を足す（`EngineAssets/Shaders/Highlight.hlsli` の `ComputeSpecularPS`）。段は、Blinn-Phong の pow(N·H, 強さ)（`Material::SetSpecularPower`。0 以上。既定 30。大きいほど光る所が小さい）を、硬い段（0.17〜0.18 でほぼ 0 か 1 になる）となだらかな段（0〜0.64）で切り、やわらかさ（`Material::SetSpecularSoftness`。0〜1。既定 0 で硬い段）で混ぜた物。平行光源の反射は、光の当たらない側（N·L が 0 以下）と影の中には出ない（影の強さが 1 未満なら、その分だけ残る）。点光源とスポットごとにも、反射の色 × 光の色 × 段 × 減衰 を足す（`ComputeSpecularFromPunctualLightPS`。Toon は `ComputeSpecularFromPunctualLightColorPS`。その光の当たらない側には出ないが、影は掛けないので、平行光源の影の中でも出る。「光」の節）。強さが 0 か、色の成分が全部 0 以下なら、何も足さない（負の強さと有限でない値、範囲の外のやわらかさはアサートで止まる）
  - 使い道: 髪の天使の輪、金属や濡れた面の光沢。加算のスフィアで反射の代わりをしている材質に on にすると、二重に光る
  - PMX: `LoadModel` は材質の反射色と反射の強さを入れるが、印は off のまま（MMD の見え方を変えない）。反射色が黒の材質は、on にしても色を入れるまで光らない
- リム（N·V）: `Material::SetRimEnabled(true)`（既定は false）の Material は、Lit でも Toon でも、視線と面が平行に近い縁に、リムの色（`Material::SetRimColor`。RGB。既定 (1, 1, 1)）× 光の色 × 段 を足す（`Highlight.hlsli` の `ComputeRimPS`）。段は、pow(1 − |N·V|, 鋭さ)（`Material::SetRimPower`。0 より大きい。既定 3。大きいほど縁が細い）を、硬い段（0.4 で切る）となだらかな段（0.2〜0.7）で切り、やわらかさ（`Material::SetRimSoftness`。0〜1。既定 0.5）で混ぜた物。影と光の向きは見ない（影の側の縁も光る）。両面の Material の裏の面も、表と同じに光る（|N·V| で見る）
  - 反射とリムの足した色は、1 を超えれば、ブルームが on のカメラでにじむ。平行光源の光の色が 0 の場面（平行光源の無い場面を含む）では、リムと平行光源の分の反射は 0（点光源とスポットの反射は残る）。反射の色とリムの色は 1 を超えてもよいが、インスペクターの色の欄は 0〜1 に収めるので、1 を超える色はコードで入れる

```cpp
Engine::Model model = assets.LoadModel("Models/Player/Player.obj", m_litShader);
if (Engine::Material* cape = model.FindMaterial("Cape")) {
    cape->SetDoubleSided(true); // 裏も描く
}
if (Engine::Material* leaves = model.FindMaterial("Leaves")) {
    leaves->SetAlphaMode(Engine::AlphaMode::Cutout); // テクスチャのアルファ × 基本色の A が 0.5 より小さい画素を描かない
}
if (Engine::Material* glass = model.FindMaterial("Glass")) {
    Engine::Vector4 color = glass->GetBaseColor();
    color.w = 0.4f; // A を 1 より小さくすると、モードによらず混ぜて描く（0 以下なら描かない）
    glass->SetBaseColor(color);
}
// テクスチャに透ける画素がある材質は、LoadModel が Engine::AlphaMode::Blend にする（A が 1 でも、テクスチャのアルファで混ぜて描く）
if (Engine::Material* body = model.FindMaterial("Body")) {
    body->SetAlphaMode(Engine::AlphaMode::Opaque); // 島の外だけが透明な画像で Blend になった材質を、混ぜずに描く（深度を書く）
}
// 光る材質（Lit でも Toon でも効く。「発光」の項目）。ブルームが on のカメラで、周りがにじむ
if (Engine::Material* lamp = model.FindMaterial("Lamp")) {
    lamp->SetEmissionStrength(2.0f);                             // 材質の色 × 2 を、光と影の後の色に足す（既定 0 で光らない）
    lamp->SetEmissionMask(Engine::EmissionMask::BaseColorAlpha); // 基本色のテクスチャのアルファの大きい所（模様）だけを光らせる（既定 None は全体）
    lamp->SetAlphaMode(Engine::AlphaMode::Opaque);               // マスクに使うアルファを、透明度に使わない（基本色の A も 1 のまま）
}
// 段の付いた反射とリム（Lit でも Toon でも効く。「反射」と「リム」の項目）
if (Engine::Material* hair = model.FindMaterial("Hair")) {
    hair->SetSpecularEnabled(true);                            // 段の付いた反射を足す（既定 false）
    hair->SetSpecularColor(Engine::Vector3(1.0f, 1.0f, 1.0f)); // 反射の色 × 光の色を足す（PMX は材質の反射色が入る）
    hair->SetSpecularPower(40.0f);                             // 大きいほど光る所が小さい（PMX は材質の反射の強さが入る）
    hair->SetRimEnabled(true);                                 // 視線と平行に近い縁を光らせる（既定 false）
    hair->SetRimPower(3.0f);                                   // 大きいほど縁が細い
}

// Toon のシェーダーで読み、トゥーン、スフィア、輪郭線を Game のコードで入れる（.mtl には語が無い。m_toonShader は、DemoScene と同じく
// GameMain が GetRenderSystem().GetStandardShader(Engine::StandardShader::Toon) で取って渡す）
Engine::Model ball = assets.LoadModel("Models/ToonBall/ToonBall.obj", m_toonShader);
if (Engine::Material* body = ball.FindMaterial("Body")) {
    body->SetToonTexture(assets.LoadTexture("Textures/ToonRamp.png"));    // 縦のランプ（上が光の側、下が影の側）。無ければ陰を付けない
    body->SetSphereTexture(assets.LoadTexture("Textures/SphereRim.png")); // ビュー空間の法線で読む（真ん中が正面、縁が輪郭の向き）
    body->SetSphereMode(Engine::SphereMode::Add);                         // 足す（掛けるなら Engine::SphereMode::Multiply）
    body->SetOutlineEnabled(true);                                        // 輪郭線（法線の向きに押し出した殻）を描く。Lit の Material にも効く
    body->SetOutlineColor(Engine::Vector4(0.05f, 0.04f, 0.04f, 1.0f));    // A が 1 未満なら後ろの色と混ぜ、0 以下なら描かない
    body->SetOutlineSize(1.5f);                                           // 1 で、近くでは 4.6 mm、遠くでも 2 px
    body->SetOutlineAveragedNormalsEnabled(true);                         // 既定と同じ。法線の分かれる所でも殻を割らない（false で頂点の法線で押す。MMD と同じ）
}
```

- インスペクター（Debug 構成）: MeshRenderer の見出しに、Material ごとの「アルファ」（基本色の A。0〜1。色の欄は A を変えない）、「両面」、「アルファの使い方」（`Opaque`、`Cutout`、`Blend`）、「切り抜きの境目」（`Cutout` のときだけ）の欄がある。色、両面、境目、切り抜き（`Opaque` と `Cutout` の切り替え）は直したフレームの描画から効く。描くかと、どのパスで描くか（アルファと `Blend` で決まる）は、次のフレームの描画から変わる（次に要求を積むときに決めるため）。混ぜて描く Material には「透明のパスで描く」が出て、Material が 2 つ以上なら、番号を選ぶ欄の項目に「（半透明）」が付く。テクスチャの行には、透ける画素があれば「（透ける画素あり）」が付く（`LoadModel` が `Blend` にした理由が分かる）。動作確認の DemoScene の格子の箱（`LatticeCube`）で、片面にすると奥の面が消え、`Opaque` にすると穴がふさがることを、ガラスの箱（`RedGlass`、`BlueGlass`）で、アルファを 1 にすると混ぜずに描くことを試せる。トゥーンのテクスチャのある Material には「トゥーン: 16 x 64」のような大きさの行が、スフィアのテクスチャのある Material には「スフィア: 128 x 128」のような大きさの行と「スフィアの使い方」（`None`、`Multiply`、`Add`）の欄が出る（どれも、テクスチャの無い Material には出ない。スフィアの使い方は、直したフレームの描画から効く）。どの Material にも「輪郭線」の欄があり、輪郭線のときだけ「輪郭線の色」（RGB。A は変えない）と「輪郭線の太さ」（0〜10）と「輪郭線に平均した法線」の欄が出る（どれも、直したフレームの描画から効く）。輪郭線にした混ぜて描く Material には「輪郭線は描かない（混ぜて描く材質）」が出る。DemoScene の Toon の球（`ToonBall`、`ToonBallSoft`）で、スフィアの使い方と、輪郭線の色と太さを替えて試せる。どの Material にも「発光の強さ」（0〜10）の欄があり、基本色のテクスチャのある Material には「発光のマスク」（`None`、`BaseColorAlpha`）の欄も出る（どちらも、直したフレームの描画から効く）。どの Material にも「反射」と「リム」の欄があり、反射のときだけ「反射の色」（RGB。0〜1）、「反射の強さ」（0〜200）、「反射のやわらかさ」（0〜1）の欄が、リムのときだけ「リムの色」（RGB。0〜1）、「リムの鋭さ」（0.1〜16）、「リムのやわらかさ」（0〜1）の欄が出る（どれも、直したフレームの描画から効く）。マスクが `BaseColorAlpha` で、`Cutout` か混ぜて描く Material には「テクスチャのアルファは透明度にも使われる」が出る
- 簡易にしているところ: Lit と Toon は、裏の面も頂点の法線のまま陰を付ける（裏の法線を逆にしない）ので、1 枚の板の裏は、表と同じ明るさになる（Pbr は、裏の面で法線を裏返す。9e1b）。切り抜きは、テクスチャ × 基本色のアルファで比べるので、`Cutout` の Material の A を下げると、捨てる画素も増える。ミップの遠い段では、アルファが平均されるので、格子が細ったり太ったりする。切り抜きの縁は、MSAA（既定 4x）ではアルファ・トゥ・カバレッジでなめらかになるが、サンプルの数の段（4x なら 5 段）までで、MSAA を切ると（1 サンプル）硬い縁に戻る（「アンチエイリアス（MSAA）」の節。1 サンプルでは、カメラの FXAA を on にすると和らぐ）。混ぜて描く物の前後は、物の原点とカメラの距離だけで決める（Mesh の境界の箱は、選んだ物へ寄るときにだけ使う）ので、大きな物や交わる物は、前後が崩れることがある。1 つのサブメッシュの中の三角形はファイルの順に描くので、両面で混ぜて描く物は、裏と表の順が崩れることがある。混ぜて描く物は深度を書かないので、1 つの物を全体で半透明にすると（体全体の A を下げるなど）、物の中の前後が崩れる。不透明の物を全部描いてから混ぜて描く物を描くので、同じ位置にある「混ぜて描く材質の後の、不透明の材質」（MMD のモデルのスカートの裏地など）は、MMD と重なり方が逆になる（MMD では後の裏地が上に描かれるが、ここでは模様が裏地の上に見える）。A が 1 より少しだけ小さい材質（0.98 など）も、混ぜて描き、深度を書かない（OBJ と Game が作った Material。PMX の材質は、A が 0.98 以上 1 未満なら、読むときに 1 にして不透明で描く（Warn））。テクスチャの透ける画素は、画像全体で調べる（UV で使う所だけを見ない）ので、島の外だけが透明な画像の材質も、`LoadModel` は `Engine::AlphaMode::Blend` にする。透けるかどうかは、アルファが 255 かどうかだけで決める（254 の画素が 1 つでもあれば、混ぜて描く）。混ぜ方は乗算済みでないアルファだけなので、ミップの遠い段では、縁にアルファ 0 の画素の色が混ざる。色を書く Component（DemoScene の `TriggerGate` の TriggerIndicator など）が持つ Material は、アルファの欄で下げても、その Component が色を書いたときに A が戻る
- 簡易にしているところ（Toon）: Toon の式は、MMD の式から環境色を除いたもの（スペキュラは、段の付いた反射として印で足せる。既定 off。「反射」の項目）。環境色を使わず、光の色はフレームの値（LightComponent の色。既定 1）なので、明るさが MMD と違うことがある（環境色が拡散色の 0.4 倍より小さい材質は明るく、大きい材質は暗く出る。拡散色 1、環境色 0.5 の材質は、どちらも 1 になり同じ）。Toon は場面の環境光を使わない。トゥーンの無い Toon の Material は平らに見える（MMD と同じ）。トゥーンは u = 0 の列を、ミップの 0 段だけで読む。スフィアのサブテクスチャ（MMD のスフィアのモード 3）は無い（PMX のモード 3 の材質は、スフィアを使わない）。MMD の共有トゥーン（toon01〜10）は、`.pmx` の隣の `toonNN.bmp` だけを使う（「モデル（PMX）」の節）。環境色は PMX から読まない（反射色と反射の強さは、反射の印が off のまま Material に入る）。影は、Lit と同じ平行光源の影を受け、影の所がトゥーンの暗い端の色になる（MMD のセルフ影の見え方。トゥーンの無い Toon の Material には、トゥーンの陰としての影は見えない（反射の印が on なら、影の中で平行光源の反射が消えるので、その反射の当たる所だけ影が分かる）。使い方は「影」の節）。MMD の地面影（モデルを平らに潰して床に落とす影）は無い
- 簡易にしているところ（輪郭線）: 太さの 2 つの値（4.6 mm と 2 px）は固定で、メートルで作った人の大きさのモデルに合わせてある（とても大きい物や小さい物では、最小のピクセル数が効くことが多くなる）。頂点ごとの輪郭線の倍率は、PMX の頂点のエッジ倍率だけを使う（OBJ は全部 1 で、顔の内側などの細い線も、材質の太さのまま出る）。輪郭線は、なめらかな法線の閉じた形を前提にする（面ごとの法線の形（立方体など）は、頂点の法線で押すと角で殻が割れて線が切れる。平均した法線の印（`Material::SetOutlineAveragedNormalsEnabled`）が既定の on なので割れないが、3 つ以上の向きがばらばらな束では殻が少しずれ、束ねるのは 1e-5 以内の位置の頂点だけ（それより離れた割れは残る）。開いた形（1 枚の板、片面の布）を裏から見ると、殻の裏が輪郭線の色で見える）。輪郭線はテクスチャを見ないので、`Cutout` の Material に輪郭線を付けると、穴の向こうに殻の裏の色が見えることがある。混ぜて描く Material には輪郭線を描かないので、フェード中（A が 1 未満）の物は輪郭線が消える。輪郭線は混ぜて描く物より先に描く（MMD は全部の材質の後）ので、混ぜて描く面が輪郭線に重なる所だけ、MMD と重なり方が違う。輪郭線の縁は、MSAA（既定 4x）でなめらかになる（「アンチエイリアス（MSAA）」の節）。MSAA を切ると、1 px の輪郭線は斜めでぎざぎざになる（カメラの FXAA を on にすると和らぐが、線は少しぼける。「ポストエフェクト」の節）
- 簡易にしているところ（発光）: 発光の色は材質の色（基本色 × 基本色のテクスチャの色）だけで、別の色は持たない（白い所を青く光らせるには、基本色を青にする）。マスクは基本色のテクスチャのアルファだけで、別のマスクのテクスチャは無い。`.mtl` の `Ke`（発光の色）と PMX には使える欄が無いので、`LoadModel` は発光を設定しない（Game のコードで `FindMaterial` から入れる）。発光は周りを照らさない（光源ではない。にじみはブルームの見え方だけ）。にじむのはブルームが on のカメラだけで、off のカメラでは明るくなるだけ。マスクの材質を A でフェードすると、光らない所（アルファ 0）も透ける（テクスチャのアルファが透明度にも効くため）
- 簡易にしているところ（反射とリム）: 反射は平行光源と点光源とスポットごとに、リムは平行光源だけで光り、場面の環境光では光らない。段の定数（反射 0.17〜0.18 と 0〜0.64、リム 0.4 と 0.2〜0.7）は固定で、反射の光る所の広さは強さで決める。リムは、縁の出る向きを変えるずらしを持たず、深度を比べる画面のリムでもないので、平らな面（箱の形の物）では、縁に沿った細い線にならず、視線が面と平行に近い所ほど光る（視線は画素ごとに求めるので、箱の形の髪のような小さな面はほぼ面ごとに光るか光らないが、床のような大きな面は遠くの帯だけが光り、やわらかさ 0 では光る所の境目の線が面を横切る）。材質モーフは反射とリムを動かさない。環境色は無い（「簡易にしているところ（Toon）」）。反射は、裏の面の法線を逆にしない（陰と同じ）が、リムは |N·V| で、裏の面も表と同じに光る。`.mtl` の `Ks` と `Ns` は読まない（OBJ の `LoadModel` の Material は、反射も既定の値のまま）

### Game のシェーダー（Assets/Shaders）

Game が自分の .hlsl を持ち、Engine の標準のシェーダー（Lit など）と同じ描く部品で描く口（8 の段の 8h）。Engine の 1 本のルートシグネチャの表に従う決まり（GameDevHub の project-rules.md の FW12-GPU-001）と、Game が自由に使える値 `g_custom` が対になっている。

- 色（9e1a から）: シェーダーの中の色は線形の値（Common.hlsli の cbuffer の色、sRGB の形式で読む色のテクスチャ）で、場面の的（線形の HDR）に線形の値を出す。`g_custom` に色を入れるときは、Component が `Engine::ToShaderColor` で線形に直して書く（Engine は `g_custom` を直さない。見本の溶ける表現の縁の色）。Toon のように見た目の色で計算するときは、`ShaderDesc::m_isDisplayColorShading` を true にし、cbuffer の色を `ColorSpace.hlsli` の `LinearToSrgb` で見た目の色に戻して計算し、出口で `SrgbToLinear` を掛ける（「色の扱い（線形の色と HDR）」の節）
- 置き場所とビルド: Game の .hlsl（と .hlsli）は `Assets/Shaders/` に置き、Engine の `EngineAssets/Shaders/` と同じく `.vcxproj` に `CustomBuild` の項目として並べる（`.filters` のフィルターは `Assets\Shaders`）。ビルドの規則（`Directory.Build.targets`）は Engine と同じ（DXC の SM 6.6、HLSL 2021、名前の終わりで種類を決める: `VS.hlsl` は頂点、`PS.hlsl` はピクセル、`CS.hlsl` は計算（「Game の計算シェーダー（Assets/Shaders の *CS.hlsl、GpuCompute）」の節））で、出し先だけ、実行ファイルの隣の `Assets/Shaders/` の下に、.hlsl と同じフォルダの形で `<名前>.cso` を出す（`Assets/Shaders/Effects/GlowPS.hlsl` は `Assets/Shaders/Effects/GlowPS.cso`）。Engine の .hlsli（`Common.hlsli`、`LitPixel.hlsli` など）は `-I` で `EngineAssets/Shaders` を足してあるので、名前だけで `#include` できる（自分のフォルダを先に探す）。Engine の .hlsli を直すと Engine と Game の .hlsl が全部、Game の .hlsli を直すと Game の .hlsl だけがコンパイルし直る。元の .hlsl と .hlsli は資産の写しから外してあり、出力には .cso だけが出る（配る物にも入れない。8i）
- 読み方: `Engine::ShaderDesc`（頂点シェーダーとピクセルシェーダーの .hlsl の `Assets/Shaders` からの相対パス（必須）、無くてもよいスキンの版の頂点シェーダーとレイの影の版のピクセルシェーダー、頂点の形 `Engine::StandardVertexLayout`（今は `PositionNormalTexture` だけ。Lit と同じ `POSITION` / `NORMAL` / `TEXCOORD`。Game の Material を描くのは MeshRenderer（Mesh の頂点は `VertexPositionNormalTexture`）だけなので））を `GetServices().GetAssetManager().LoadShader(desc)` に渡すと `std::shared_ptr<Engine::Shader>` が返る（読めなければ Error を出して nullptr。nullptr は Material に渡さない（アサートで止まる））。テクスチャのような `Assets` からの書き方（`"Shaders/..."`）や `"Assets/Shaders/..."` とは書かない（書くと、ファイルが無いの Error に、頭を外すように書き添える）。Engine の標準の .hlsl と組むときは、頭に `EngineAssets/Shaders/` を付けて指す（`"EngineAssets/Shaders/LitVS.hlsl"`。AssetManager が Engine のシェーダーのフォルダに読み替える）。同じ desc（4 つのパスと頂点の形）なら、いつも同じ Shader が返る（AssetManager が Finalize まで持ち、使われなくなっても手放さない。PSO の表の鍵が Shader の番地と版なので、手放した後に同じ番地へ別の Shader が作られると、古い PSO を引くため。Shader はバイトコードを持つだけで小さい）。Material を作るときに渡せば（`std::make_shared<Engine::Material>(shader, 色)`。今の Material の値のまま替えるなら `material->CloneWithShader(shader)`）、`MeshRenderer` がその Material を Game のシェーダーで描く（スキンの版があれば `Animator` の物も描け、レイの影の版があれば `ShadowTechnique::RayTraced` のときにそちらで描く。7c）

```cpp
Engine::ShaderDesc desc;
desc.m_vertexShader = "EngineAssets/Shaders/LitVS.hlsl";              // Engine の標準の頂点シェーダーと組む
desc.m_skinnedVertexShader = "EngineAssets/Shaders/LitSkinnedVS.hlsl"; // スキンの版（無くてもよい）
desc.m_pixelShader = "DissolvePS.hlsl";                                // Assets/Shaders/DissolvePS.hlsl
desc.m_rayTracedShadowPixelShader = "DissolveRtShadowPS.hlsl";         // レイの影の版（無くてもよい）
if (std::shared_ptr<Engine::Shader> shader = GetServices().GetAssetManager().LoadShader(desc)) { // 読めなければ nullptr（Error は LoadShader が出す）
    auto material = std::make_shared<Engine::Material>(shader, Engine::Vector4(1.0f, 0.6f, 0.25f, 1.0f));
    material->SetCustomParameter(0, Engine::Vector4(0.5f, 0.06f, 6.0f, 0.0f)); // g_custom[0]（意味は Game のシェーダーが決める）
    renderer.SetMaterial(std::move(material));
}
```

- 決まり（FW12-GPU-001）: 描画の Game のシェーダー（`LoadShader` で読む VS と PS）も Engine の 1 本のルートシグネチャの表に従う（計算シェーダーは別で、標準の計算のルートシグネチャに従い、自分の定数の cbuffer を b11 に 1 つ書く。「Game の計算シェーダー（Assets/Shaders の *CS.hlsl、GpuCompute）」の節）。cbuffer は `Common.hlsli` の物だけを読み（`FrameBuffer`、`ObjectBuffer`、`MaterialBuffer` など。`#include "Common.hlsli"` か、それを含む Engine の .hlsli。描く物のワールド行列と影を受ける印は、DOD-1 の ③ から物の表にあり、`LoadObjectWorld()` と `LoadObjectReceiveShadows()` で読む。前の名前 `g_world` と `g_receiveShadows` も、同じ関数を呼ぶ名前として残してある。Game のシェーダーの Material の要求は、自動のインスタンス化（DOD-2a の ②）でまとめず 1 つずつ描くので、物の番号に足すインスタンスの番号（`g_objectInstance`）は入れなくてよい。`LitPixel.hlsli` などの `PS_IN` の `ObjectInstance` も読まなくてよい）、テクスチャは `Get*Texture()`（Bindless）で引き、サンプラーは static sampler の 3 つ（`g_LinearWrapSampler`、`g_LinearClampSampler`、`g_ShadowComparisonSampler`）を使う。`register(...)` と自分の cbuffer を、描画の Game の .hlsl に書き足さない。表に無い番号（t、u、b11 以上、s3 以上など。register を書かない cbuffer も、DXC が空いている番号を振る）を使うと、その PSO はルートシグネチャと合わずに作れない。表にある番号（b0〜b10、s0〜s2）に重ねると、PSO は作られ、Engine の cbuffer の値を文も無く読む。Game が描くときに渡す値は、`MaterialBuffer` の `g_custom`（`float4 g_custom[4]`。`Material::SetCustomParameter(i, Vector4)`。既定は全部 0。`SetCustomParameter` は保存する編集の値。GPU の資源の番号など、保存してはいけない値は、部品が `MaterialRuntimeWriter`（`Engine/Graphics/Material.h`）で描く間だけ書く（編集の値は変えない。同じ欄は後から書いた方で描き、手放した欄は次に書くまで 0 で描く）。標準のシェーダーで読むのは、地形（`StandardShader::Terrain`。絵を置いた `TerrainComponent` が上書きする）と草木（描くときの写しの 0 番と 1 番の x だけを上書きする）だけ）で渡す。足せない物: cbuffer、register、サンプラー、Game のテクスチャ（番号 0〜3 と 9〜11 は Material の物）、メッシュシェーダーの版（Outline だけ）
- Engine の光の式を使う: include の前に `#define ENGINE_LIT_PIXEL_DEFINE_MAIN 0` を置いて `LitPixel.hlsli` の入口（`main`）を外し、自分の `main` でテクスチャを読み、`albedo.a = ApplyAlphaCutoutPS(albedo.a)` で切り抜いてから `ShadeLitPixelPS(In, texColor, albedo)` を呼ぶと、Lit と同じ陰影（平行光源と影、反射とリム、発光、点光源とスポット）になる（`PS_IN` も `LitPixel.hlsli` の物。`ShadeLitPixelPS` は切り抜きをしない。`ApplyAlphaCutoutPS`（`AlphaCutout.hlsli`。`LitPixel.hlsli` が include する）は、1 サンプルの的では、境目より小さい画素を `clip` で捨てて A をそのまま返し、多重サンプルの的の切り抜きの Material では、捨てずに、アルファ・トゥ・カバレッジ用の A を返す（「アンチエイリアス（MSAA）」の節。自分で `clip(albedo.a - g_alphaCutoff)` するだけだと、多重サンプルの的で、A が 1 より小さい所が薄く見える）。レイの影の版は、`ENGINE_RAY_TRACED_SHADOW` を 1 にしてから include する。見本は `Assets/Shaders/Dissolve.hlsli`）。Toon の式（`ToonPixel.hlsli`）には、まだ `main` を外す印が無い（要るときに同じ形で足す）
- Engine の PBR の式を使う（9e1b）: include の前に `#define ENGINE_PBR_PIXEL_DEFINE_MAIN 0` を置いて `PbrPixel.hlsli` を include し、自分の `main` で `albedo.a = ApplyAlphaCutoutPS(albedo.a)` の後に `ShadePbrPixelPS(In, albedo)` を呼ぶ（PS の入力は `PbrPixel.hlsli` の `PS_IN`。`SV_IsFrontFace` を含む）。`ShaderDesc::m_isPbrShading` を true にする（インスペクターの PBR の欄と、glTF の PBR のテクスチャを読むかと発光の写し方が見る）。材質の値を色で見る表示も、`ShadePbrPixelPS` か `ShadeLitPixelPS` を呼んでいれば付いてくる。Material の PBR の欄を使わずに、表面の値（基本色、法線、幾何の法線、金属、粗さ、遮蔽、発光）を自分で作るシェーダーは、`PbrSurface` を埋めて `ShadePbrSurfacePS(surface, In.WorldPosition)` を呼ぶ（`ShadePbrPixelPS` も、Material から `PbrSurface` を作ってこれを呼ぶ。光、影、環境の光、材質の値を色で見る表示は同じ。自分で読んだ法線マップを当てるときは `ApplyTangentNormalPS`。9e2n）
- 見本: `Assets/Shaders/Dissolve.hlsli`（本体。Lit の式に、UV から作る値ノイズが `g_custom[0].x` の閾値より小さい画素を `clip` で捨てる溶ける表現を足し、縁に `g_custom[1]` の色を足す）、`DissolvePS.hlsl`（include するだけ）、`DissolveRtShadowPS.hlsl`（レイの影の版）。DemoScene が `LoadShader` で読み、Game の Component `DissolveSample`（`Source/Game/Components/`）を左の Lit の球（LitBall）に付ける。`DissolveSample` は MeshRenderer の Material の一覧を、元の一覧と、溶ける写しの一覧（`Material::CloneWithShader` で、値とテクスチャはそのまま、シェーダーだけを替えた物）で切り替え、閾値を時間で動かして `SetCustomParameter` で渡す。DemoScene では T で切り替える（Release でも効く。既定は Lit のまま。Debug ではインスペクターの `DissolveSample` の有効・周期・縁の幅と色・模様の大きさも直せる）。溶けた穴は影には出ない（影は切り抜きの Material のテクスチャのアルファだけで開く）
- 読み直し（Debug）: F5 で Engine の標準のシェーダーと一緒に、Game のシェーダー（`LoadShader` で読んだ物）も元の .hlsl（リポジトリの `Assets/Shaders/`）から読み直す（「シェーダーの読み直し（Debug）」の節）。資産の窓の「シェーダー」の表に、読んだ Game のシェーダー（`Shaders/<VS の名前>+<PS の名前>`）と版が出る（持ち主の数には、Finalize まで持つ AssetManager の 1 つを含む）
- 壊して確かめた物（Debug。8h。どれも確かめた後に戻した）:
  - 表に無い register: `Dissolve.hlsli` に `Texture2D g_extraTexture : register(t7);` を足して読むと、ビルドは通り、見本を on にしたときに PSO が作れない（見本の球は描かれない）。出力の窓の文は `D3D12 ERROR #690 (category 5): ID3D12Device::CreateGraphicsPipelineState: Root Signature doesn't match Pixel Shader: Shader SRV descriptor range (BaseShaderRegister=7, NumDescriptors=1, RegisterSpace=0 ) is not fully bound in root signature` と、`PipelineStateCache::Create: failed: ID3D12Device::CreateGraphicsPipelineState (shader=LitVS+DissolvePS, …, hr=0x80070057).`
  - `-I` を外す: ビルドの規則から Game の .hlsl の `-I EngineAssets\Shaders` を消すと、`Assets\Shaders/Dissolve.hlsli(14,10): fatal error : 'LitPixel.hlsli' file not found` と、.hlsl ごとの `error MSB8066`（カスタム ビルドの失敗）でビルドが止まる
  - VS と PS のつなぎの違い（F5）: Game の PS の入力に、VS が出さない `TEXCOORD2` を足して F5 を押すと、組ごとに `LitVS.hlsl -> DissolvePS.hlsl: pixel shader input TEXCOORD2 is not written by the vertex shader.` の行（スキンの版の VS とレイの影の版の PS の組も。4 行）が出て、`The shaders are not reloaded; the previous shaders are kept (errors: 4).` で全部前のまま
  - cbuffer の大きさ（F5）: `Common.hlsli` の `MATERIAL_CUSTOM_PARAMETER_COUNT` を 5 にして F5 を押す（8h の時。9e1b の後の MaterialBuffer は 176 バイト）と、MaterialBuffer を読む Engine の 6 本は `LitPS.hlsl: cbuffer MaterialBuffer: size 144 -> 160. This change does not match the C++ side; rebuild and restart the application.`、Game の 2 本は `DissolvePS.hlsl: cbuffer MaterialBuffer: size 144 -> 160. This change does not match the built .cso of Shaders\LitVS+DissolvePS; rebuild and restart the application.` の行で断り、全部前のまま（`errors: 8`）
  - desc の名前の種類: VS の欄に `EngineAssets/Shaders/LitPS.hlsl` を書くと、`AssetManager::LoadShader: failed: the vertex shader file name must end with VS.hlsl (EngineAssets/Shaders/LitPS.hlsl).` で nullptr になる（DemoScene は見本を付けない）

### Game の計算シェーダー（Assets/Shaders の *CS.hlsl、GpuCompute）

Game が自分の計算シェーダーを持ち、GPU のバッファを計算で書き、その結果を描画の Game のシェーダーで読む口（9 の段の 9e4a）。Game は D3D12 の型を見ずに、`GetServices().GetGpuCompute()`（`Engine::GpuCompute`。`Engine/Graphics/GpuCompute.h` は D3D12 と Windows のヘッダを読まない）でバッファを作り（その場で作る。OnStart など）、Update で「写す・流す・読み戻す」の頼みを積むだけにし、Engine（`RenderSystem`）が次に描くフレームの前の束で、頼みの順に直接のキューへ記録する（計算のキューは使わない。内蔵の Intel でも動く）。Engine のパスから使う土台（バッファ、標準の計算のルートシグネチャ、計算の PSO、読み戻し）は「計算の土台（GpuBuffer、計算のルートシグネチャ、読み戻し）」の節。

- 置き場所とビルド: `Assets/Shaders/<名前>CS.hlsl`。描画の Game のシェーダーと同じく `.vcxproj` に `CustomBuild` の項目として並べると、名前の終わりの `CS` で、ビルドの規則が `cs_6_6` にして、実行ファイルの隣の `Assets/Shaders/<名前>CS.cso` に出す
- 書き方（標準の計算のルートシグネチャ。FW12-GPU-001）: `#include "ComputeCommon.hlsli"`（`EngineAssets/Shaders/` の物。`-I` で探す）。CS ごとの定数は、自分の cbuffer を `register(ENGINE_COMPUTE_CONSTANTS_REGISTER)`（b11。8192 バイトまで）に 1 つだけ書く。C++ の構造体は、cbuffer `XxxBuffer` に対して `struct alignas(16) XxxCB` とし、メンバーは HLSL と同じ名前（`g_` + lowerCamelCase。パディングも）と並びにして、`static_assert` で大きさを確かめる（DX11-CB-001・002。どちらかを変えたら同じコミットでもう一方も直す）。C++ は cbuffer と同じ大きさのバイト列を渡す（渡した分の後ろは 256 の境界まで 0 が入る。cbuffer より短い物は、Debug では `Dispatch` が断る）。資源は `ResourceDescriptorHeap[GetComputeIndex(番号)]` で引く（b12 のルート定数 16 個。C++ が `GpuBuffer::GetSrvIndex` / `GetUavIndex` の番号を置く）。FrameCB（b0。メインの視点の物）が要れば `Common.hlsli` も include する（計算シェーダーが読めるのは `FrameBuffer` と s0・s1 だけ。`Common.hlsli` のほかの cbuffer（b1〜b10）、`Get*Texture()`、`g_ShadowComparisonSampler`（s2）を使うと、計算の PSO が作れない）。サンプラーは `g_LinearWrapSampler` と `g_LinearClampSampler`（s0・s1）。ほかの register（t、u、b1〜b10、b13 以上、s2 以上）は書かない（計算の PSO が作れない）。自分の cbuffer は必ず `register(ENGINE_COMPUTE_CONSTANTS_REGISTER)` で書く: register を書かない cbuffer（DXC が空いている b0 を振る）と、b0・b12 に重ねた cbuffer は、PSO は作れても、FrameCB か資源の番号を自分の定数として文も無く読む（Debug の読み込みが、この形を Error で知らせる）。スレッドの数は CS の `[numthreads]` が決め、C++ は群の数を渡す
- 読み方: `GetServices().GetAssetManager().LoadComputeShader("<名前>CS.hlsl")` が `std::shared_ptr<Engine::ComputeShader>` を返す（`Assets/Shaders` からの相対パス。名前の終わりが `CS.hlsl` でなければ Error を出して nullptr。`EngineAssets/Shaders/<名前>CS.hlsl` と書けば、Engine の計算シェーダーも読める。同じパスはいつも同じ物で、AssetManager が Finalize まで持つ。計算の PSO の鍵が `ComputeShader` の番地と版なので、Game が自分で `ComputeShader` を作って手放すと、同じ番地に作られた別の物が古い PSO を引く。読んだ計算シェーダーは、資産の窓（Assets）の一覧には出ない）
- 頼み（`Engine::GpuCompute`）:
  - `CreateBuffer(desc, 初めの中身)` → `std::shared_ptr<Engine::GpuBuffer>`: `Engine::GpuBufferDesc` の種類（`GpuBufferKind::Structured` は要素の大きさが 4〜2048 バイトの 4 の倍数、`Raw` は 4 バイトの並び）、数、計算で書くか（`m_isUnorderedAccess`）、名前。全体は 256 MiB まで。頼みではなく、その場で作る。初めの中身は読み込みの写しで GPU を 1 回待つので、作るのは OnStart など、毎フレームではない所で
  - `Upload(buffer, bytes, offset)`: 次の描くフレームの頭で、UploadRing から写す。1 回の写しは、1 フレームの予算（UploadRing の 1 フレームの区画の 1/4。今は 1 MiB）まで（超える物は Error を出して断る。大きい中身は `CreateBuffer` の初めの中身で渡すか、フレームに分けて写す）
  - `Dispatch(GpuComputeDispatch)`: 計算シェーダー、b11 の定数のバイト列、b12 の番号、この計算が書くバッファ（`m_writeBuffers`）と読むバッファ（`m_readBuffers`）、群の数。CS が番号で触る `GpuBuffer` は、全部をどちらかの一覧に並べる（Engine は、並べたバッファだけ状態を移し、UAV のバリアを置く。番号だけを置いて並べないと、同じ段の後の頼みの遷移が食い違う。Bindless の読み書きはふつうのデバッグ層に見えないので、この誤りは GPU ベースの検証にしか出ない）。読み込んでいない計算シェーダー、4096 バイトを超える定数、CS の cbuffer より短い定数（Debug。大きさがリフレクションで分かるときだけ）、1 つの次元で 65535 を超える群の数、UAV を許さない書くバッファ、書くと読むの両方に並べたバッファは、Error を出して断る
  - `RequestReadback(buffer)` → 札（`GpuComputeReadbackHandle`）。`PollReadback(札, 出力)` は待たずに `Pending`・`Ready`（出力に写した）・`Lost` を返す（結果は 2〜3 フレーム後。FW12-GPU-006）。読まない札は `DiscardReadback` で捨てる（Component が待つ間に壊れるときも）。読んでいない札は 64 個まで（超えた読み戻しは記録されず、`Lost` になる。Warn は溢れの間に 1 回）。デバイスが落ちたための `Lost` は `IsDeviceLost()` で見分ける（落ちた Error は Engine が出すので、重ねて Error を出さない）
  - ためる頼みは 1024 個まで、UploadRing から切り出す量（`Upload` の中身と `Dispatch` の定数。256 の境界に切り上げて数える）は合わせて 1 フレームの予算（1 MiB）まで（超えたら新しい頼みを断る。Warn は、溢れてから次に記録されるまでに 1 回だけ）。主のスレッドだけで使う（アサート）
- 記録する所: `RenderSystem::Draw` の前の束で、FrameCB の後、影の束と場面の束の前（描画の時間の道具の区切りは `GameCompute`）。Debug の Scene の窓で視点が 2 つあっても 1 回だけ。描けなかったフレーム（FrameCB を書けないときなど）と、ためた量が UploadRing の区画の残りに入らないフレーム（ほかの物が先に多く切り出したとき。Warn を 1 回）は、頼みを全部、次の描くフレームに持ち越す（順は変えない。持ち越したフレームの描画は、1 フレーム前の中身を読む）
- 資源の状態: 計算の段の中で、書くバッファを `UNORDERED_ACCESS`、読むバッファを `NON_PIXEL_SHADER_RESOURCE` へ移し（流す前に出し切る）、流した後に書いたバッファへ UAV のバリアを置き、段の終わりに触ったバッファを `COMMON` へ戻す。描画のシェーダーは、その後の束で `COMMON` のまま読める（読む状態へ暗黙に昇格し、フレームの終わりの減衰で `COMMON` に戻る。次のフレームの計算は、また `COMMON` から移す）
- 描画で読む: `GpuBuffer::GetSrvIndex()` を Material の `g_custom` に float で入れ（枡の番号は 2^24 より小さいので、そのまま戻る）、Game の PS が `StructuredBuffer<float> cells = ResourceDescriptorHeap[(uint)g_custom[0].x];` で読む。番号は、保存しない描く間だけの値として `MaterialRuntimeWriter` で書く（`SetCustomParameter` で書くと、編集の値としてファイルに保存される）。番号を入れる前（`g_custom` の既定の 0）は読まない形にする（0 番の枡は別の資源）。番号を渡した Component を外すときは、書いた欄を手放して 0 で描く形にする（手放した枡は、遅延解放の後にほかの資源へ貸し直されるので、残した番号で別の資源を読む。見本の `HeatGridSample::OnDestroy`）
- 再生と停止（Debug）: 流す頼みは Component の Update で積む（停止と一時停止の間は Update が呼ばれないので、積まれず、計算も止まる。FW12-DBG-004）。OnStart と `IGame::OnUpdate` は停止の間にも呼ばれるので、そこで積んだ頼みは停止の間にも流れる
- 読み直し（Debug）: F5 で、読んだ Game の計算シェーダーも元の .hlsl から読み直す（「シェーダーの読み直し（Debug）」の節。cbuffer、資源、`[numthreads]` が起動したときの .cso と違えば断る）

```cpp
// OnStart: 計算シェーダーを読み、64 × 64 の格子を 2 本作る（計算で書くので UAV を許す。初めの中身は 0）
m_shader = GetServices().GetAssetManager().LoadComputeShader("HeatDiffusionCS.hlsl");
Engine::GpuBufferDesc desc;
desc.m_kind = Engine::GpuBufferKind::Structured;
desc.m_elementSize = sizeof(float);
desc.m_elementCount = 64 * 64;
desc.m_isUnorderedAccess = true;
const std::vector<float> zeros(64 * 64, 0.0f);
for (std::shared_ptr<Engine::GpuBuffer>& buffer : m_buffers) {
    buffer = GetServices().GetGpuCompute().CreateBuffer(desc, std::as_bytes(std::span<const float>(zeros)));
}

// Update: 1 歩の頼みを積む（今の格子を読み、もう 1 本に書く）
Engine::GpuComputeDispatch dispatch;
dispatch.m_shader = m_shader;
dispatch.m_constants.resize(sizeof(HeatDiffusionCB)); // b11（CS の cbuffer と同じ並びと大きさ）
std::memcpy(dispatch.m_constants.data(), &constants, sizeof(HeatDiffusionCB));
dispatch.m_indices[0] = m_buffers[m_current]->GetSrvIndex();     // CS の GetComputeIndex(0)
dispatch.m_indices[1] = m_buffers[1 - m_current]->GetUavIndex(); // CS の GetComputeIndex(1)
dispatch.m_readBuffers = { m_buffers[m_current] };
dispatch.m_writeBuffers = { m_buffers[1 - m_current] };
dispatch.m_groupCountX = (64 + 7) / 8; // CS の [numthreads(8, 8, 1)] で割った数
dispatch.m_groupCountY = (64 + 7) / 8;
if (GetServices().GetGpuCompute().Dispatch(std::move(dispatch))) {
    m_current = 1 - m_current;
}
// 描画の Material に、今の格子の番号を渡す（このフレームの描画は、計算の後に読む）
m_materialWriter.Write(0, Engine::Vector4(static_cast<float>(m_buffers[m_current]->GetSrvIndex()), 64.0f, 64.0f, 0.5f)); // MaterialRuntimeWriter（描く間だけ。保存しない）
```

```hlsl
#include "ComputeCommon.hlsli"

cbuffer HeatDiffusionBuffer : register(ENGINE_COMPUTE_CONSTANTS_REGISTER) // b11（C++ の HeatDiffusionCB と同じ並びと名前）
{
    uint g_heatWidth;
    uint g_heatHeight;
    // …
};

[numthreads(8, 8, 1)]
void main(uint3 DispatchThreadId : SV_DispatchThreadID)
{
    StructuredBuffer<float> sourceCells = ResourceDescriptorHeap[GetComputeIndex(0)];
    RWStructuredBuffer<float> destinationCells = ResourceDescriptorHeap[GetComputeIndex(1)];
    // …
}
```

- 見本（DemoScene。Release でも効く）: H（ToggleComputeSamples）で、右の床の手前の左に立つ板を出す・消す（起動したときは消してある）。板の `HeatGridSample`（`Source/Game/Components/`）が、64 × 64 の格子 2 本を交互に使って、熱の広がり（`Assets/Shaders/HeatDiffusionCS.hlsl`。隣の 4 つと混ぜて少し冷やし、円を描いて動く源の点に熱を足す）を毎フレーム 2 歩流し、板の PS（`Assets/Shaders/HeatGridPS.hlsl`。Engine の LitVS と組む）が格子を番号で直に読んで、紺 → 赤 → 黄 → 白の色にし、Lit と同じ光の式で描く（熱い所は少し光り、ブルームでにじむ）。式は、C++ の `StepHeatDiffusionCpu`（`Source/Game/HeatDiffusion.h`）と CS で同じ順の演算にしてある
- 自己確かめ（DemoScene がいつも置く `ComputeSelfCheck`。描かない）: 読み込んでから 3 回目の Update で、8 × 8 の格子に初めの中身を写す頼み（`Upload`。もう 1 本の格子は `CreateBuffer` の初めの中身で 0 を入れ、写しの道を両方通す）と、4 歩進める頼み（構造化のバッファ）と、生のバッファの i 番目に i × 2 + 1 を書く頼み（`Assets/Shaders/ComputeSelfCheckRawCS.hlsl`）を積んで読み戻し、CPU で同じ式で計算した答えと比べる（許しは、差が 1e-4 × max(1, |CPU の値|) 以下。GPU の掛けて足す命令は最後の桁が違うことがある）。合えば Info の `GPU compute self-check passed (8 x 8 grid, 4 steps; 16 raw values; read back in N frames).`、合わなければ場所と値の入った Error、300 フレームで読み戻せなければ Error。手元の確かめ（LT12 の `app_log.py`）では、Warn 0 / Error 0 に加えて、この Info の行があることも見る（停止のまま起動したときと、3 回目の Update と読み戻しの前に閉じたときは、Info も Error も出ない。Debug は再生してから流れる）

## 裏の読み込みとシーンの切り替え

8 の段の 8e で入れた、Scene の切り替えで止まらないための形。次の Scene の資産を裏のスレッドで読み（`AssetManager::RequestPreload`）、済んでから切り替え（`Scene::RequestScene(scene, handle)`）、その間は画面を `Engine::ScreenFade` で黒く覆う（規範は FW12-THR-001。考え方は GameDevHub の `Knowledge/Engine/engine-guide-async-loading.md`）。

```cpp
// 読み込み中の Scene の OnLoad（見本は Source/Game/Scenes/LoadingScene.cpp。頼む列は DemoScene::CollectPreloadRequests）
const std::vector<Engine::AssetRequest> requests = {
    { Engine::AssetRequestKind::Texture, "Textures/Checker.png" },
    { Engine::AssetRequestKind::Model, "Models/Marker/Marker.obj" },
    { Engine::AssetRequestKind::Motion, "Models/PmxDoll/PmxDollWave.vmd" },
    { Engine::AssetRequestKind::Sound, "Sounds/DemoBgm.mp3" },
};
m_preload = GetServices().GetAssetManager().RequestPreload(requests); // すぐ返る。ファイルを読んで解くのは働き手のスレッド

// 同じ Scene の OnUpdate
const Engine::PreloadProgress progress = m_preload.GetProgress(); // 済んだ数 / 頼んだ数（GetRatio() で 0〜1）
if (m_preload.IsComplete()) {
    // 持ち手を付けて頼む。次の Scene の OnLoad の LoadTexture などは、キャッシュに当たって止まらない
    RequestScene(std::make_unique<NextScene>(), m_preload);
}
```

- 2 つの段: 資産の読み込みを、ファイルを読んで解く CPU の段（テクスチャの WIC とミップ、OBJ と PMX と glTF の解析とメッシュレット、glTF の埋め込みの画像、VMD、WAV、Media Foundation で解く MP3 などの音）と、D3D12 の資源を作って写す GPU の段に分けてある（同期の `Load*` は、その場で 2 つを続けて行う）。`RequestPreload` は CPU の段を働き手のスレッド（`AssetLoadWorker`。1 本。自分の COM（MTA）と WIC の工場と Media Foundation の解き手を持つ）に渡し、結果は値で返る。GPU の段は、`Application` が毎フレームの頭（フレームの外。Scene の切り替えの前）に呼ぶ `AssetManager::Update` が主のスレッドで行う（Game から呼ぶことは無い）。働き手は D3D12 の物、資産のキャッシュ、Material、Scene に触れない（FW12-THR-001）
- 頼める物（`AssetRequestKind`）: `Texture`、`Mesh`（形だけ）、`Model`（形と、材質が使うテクスチャ。OBJ は .mtl も、glTF と FBX は埋め込みの画像も（形と同じ仕事で解く）。Material は作らず、後の `LoadModel` が主のスレッドで作る）、`Motion`、`Sound`。パスは `Load*` と同じ決まり。シェーダーと字体は裏で読まない（.cso は小さく、字は使うときにアトラスに入れる）
- 持ち手（`PreloadHandle`。写せる）: `GetProgress()`（済んだ数と頼んだ数。Model は形と材質のテクスチャが全部済んで 1 つ）、`IsComplete()`、`GetFailedCount()`、`Cancel()`、`IsCancelled()`、`IsValid()`。読み終えた資産を強く持つので、持ち手がある間の `Load*` はキャッシュに当たり、ファイルを読まない。全部の写しを手放すと、まだ始めていない仕事は次の `Update` で取り消され（働き手は始める前に印を見て何もしない）、使われていない資産はそのとき解放される。持ち手は主のスレッドだけで使う
- 重なり: キャッシュに生きている物は、頼んだときに済んだに数える。2 つの持ち手が同じ物を頼むと、1 つの仕事を分け合う。裏読みの途中に同じ物を同期の `Load*` で読むと、待たずにその場で読み（そのフレームは止まる）、後で届いた結果は捨てる（資源を二重に作らない）。`LoadMesh` だけで読んだ OBJ を `Model` で頼むと、.mtl を覚えていないので .obj から読み直す
- 失敗: ファイルが無い・形が誤っている物は、働き手が Error を 1 行出し、失敗として済んだに数える（バーは止まらない。`GetFailedCount` に入る）。パスと拡張子の誤りは `RequestPreload` がその場で Error を出す。失敗は覚えないので、後で Scene が同期で読めば、同じ Error がもう 1 回出る
- 1 フレームの量: `Update` は届いた結果を順に GPU の段にかけ、1 つの束（`ResourceUploader` の `Begin` / `End` が 1 回）にまとめる。主の時間が 4 ms（`AssetManager.cpp` の `kPreloadMainBudgetMilliseconds`。定数）を超えたら、残りは次のフレームに回す（少なくとも 1 件は行うので、大きな 1 件は予算と関係なくそのフレームを止める）。Texture か Mesh を作ったフレームは、束を閉じる `End` が、写しの終わりと、直接のキューに積まれた前のフレームの仕事が済むまで CPU で待つ（予算の外。重い場面では、裏読みの間にフレームが落ちうる。「複数スレッドの記録と計算のキュー」の節の写しのキュー）
- glTF と FBX の Model（8f。FBX は 9m5）: 働き手が形と埋め込みの画像を 1 件の仕事で解き、主は 1 件の結果で形と全部の埋め込みの画像の資源を同じフレームで作る（予算は結果の単位なので、大きな画像を何枚も埋め込んだ .glb は、そのフレームを長く止める。外のファイルの画像は、1 枚ずつ別の仕事）。取り消しの印は、埋め込みの画像を 1 枚解くたびにも見る。解けない埋め込みの画像のあるモデルは、頼むたびにファイルから読み直し、Error もそのたびに出る（「資産（Assets）」の節の「モデル（glTF）」）
- 済んだときの Info（持ち手ごとに 1 行）: `Preloaded 13 assets (0 failed, 0.55 MB of files) in 65.4 ms (worker 5.8 ms; main 15.0 ms + End wait 4.0 ms over 4 frames).`（件数、失敗の数、読んだファイルのバイト、頼んでから済むまでの時間、働き手の時間、主の GPU の段の時間と End の待ち、フレームの数）
- 切り替え: `Scene::RequestScene(scene, handle)`（Scene の外からは `SceneManager::Request(scene, handle)`）は、持ち手が済むまで切り替えず、済んだフレームの頭で切り替える（その間、今の Scene は動いて描かれる）。持ち手は次の Scene の `OnLoad` の後に手放す（前の Scene が先に壊れても、持ち手が資産を持つ）。守られるのは次の Scene の `OnLoad`（とその中の `OnAwake`）で読む物だけで、`OnStart` や `OnUpdate` で初めて読む物は同期で読み直す。切り替えのたびに Info「`Loaded the scene class DemoScene in 0.3 ms (OnLoad, after its preload).`」を出す（持ち手の無い切り替えは `(OnLoad)`）
- 取り消し: 待っている予約の持ち手を `Cancel` しても、切り替えは止まらない（取り消した持ち手は済んだに数えるので、次のフレームで切り替わり、次の Scene が同期で読む。Info は `(OnLoad, after its cancelled preload)`）。切り替えをやめるときは、別の `RequestScene` で置き換える（前の予約と持ち手は捨てられ、Warn「A scene change with a preload handle was already requested. The earlier request is discarded and its preload handle is released.」が出る）
- 画面を覆う（`Engine::ScreenFade`。`Engine/Scene/Components/ScreenFade.h`）: GameObject に付けると、同じ GameObject の全画面の `UiImage`（層 255、層の中の順 0xFFFF。ほかの UI の上で、Debug の線と ImGui の窓はその上。Debug では Game の窓の絵の中だけを覆う。8c-1）の黒の A を動かす。`StartFadeOut(秒)` で真っ黒へ、`StartFadeIn(秒)` で透明へ、`SetOpaque()` ですぐ真っ黒に、`IsFading()` で動いている途中か。時間の倍率を掛けない（自分のコルーチンの `TweenValueRealtime`。倍率 0 の間も動く）。Component のコルーチンから待つときは、`GameObjectHandle` と `co_await Engine::WaitUntil(...)` で `IsFading` を見る（ほかの Component のコルーチンを co_await しない。「コルーチン」の節）。ScreenFade か GameObject を止めている間は A が進まず、`IsFading` も true のまま
- 見本の流れ（動作確認の DemoScene。`Source/Game/`）: DemoScene → Backspace（パッドの Back）→ TitleScene → Enter（パッドの X）→ LoadingScene（DemoScene の資産 20 件（8f で glTF の見本の 2 件、9e1b で PBR の見本のテクスチャの 4 件と glTF の箱の 1 件を足した）を裏で読み、「読み込み中」、バー、件数「n / 20」、右下の回る印を出す。Backspace で持ち手を手放して TitleScene に戻る）→ DemoScene。`SceneFlow` は Scene を作る口（DemoScene の材料の形の Mesh とシェーダー、UI の字体の Font を持つ。GameMain が持つ）、`Engine::SceneTransition`（`Source/Engine/Scene/SceneTransition.h`。9z で見本の Game から Engine に上げ、どのゲームも使える）は ScreenFade で暗くしてから `RequestScene` を 1 回だけ頼む手順（Scene はコルーチンを持てないので、毎フレームの `Update()` で `IsFading` を見る。黒から明るくし始めるのは `OnLoad` の次のフレームから。`OnLoad` の時間は次のフレームの経過時間に入り（1 フレーム 0.1 秒まで）、すぐ始めると頭が 1 フレームで飛ぶため）。資産の列 `DemoScene::CollectPreloadRequests` は `OnLoad` の `Load*` と同じ定数で書く（ずれたら、その物だけ `OnLoad` が同期で読む。止まるが壊れない）。最初の Scene は今までどおり DemoScene で、ScreenFade を作らない（撮る絵は変わらない）
- 時間（手元の RTX 4060 Laptop。見本の流れ。手元の道具の `tests/scripts/flow08e.sh`）: Release では、最初の DemoScene の `OnLoad` が 100.5 ms、TitleScene が 46.4 ms、LoadingScene が 37.9 ms、裏読み 13 件（0.55 MB）が頼んでから済むまで 65.4 ms（LoadingScene の `OnLoad` の残りを含む。働き手 5.8 ms、主の GPU の段 15.0 ms と End の待ち 4.0 ms、4 フレーム）、裏読みの後の DemoScene の `OnLoad` が 0.3 ms。Debug（GPU ベースの検証 on）では、298.1 ms、77.3 ms、66.7 ms、136.4 ms（働き手 45.3 ms、主 20.8 ms と End の待ち 10.0 ms、5 フレーム）、3.5 ms。字体を Scene ごとに `LoadFont` していた形（8e の ④ のレビューの前。Debug）では、TitleScene 170.3 ms、LoadingScene 76.3 ms、裏読みの後の DemoScene 261.6 ms で、`OnLoad` の大半は字をアトラスに入れる時間だった。手元の再配布できない大きな PMX（形の .pmx とテクスチャで 18.3 MB）を 1 件だけ裏で読むと（Release）、頼んでから済むまで 3851.0 ms で、そのうち働き手の CPU の段が 3773.8 ms（読み込みの画面は、その間も動き続ける）、主の GPU の段が 176.7 ms と End の待ちが 304.7 ms で、10 フレームに分かれた（その 10 フレームは平均 48 ms ほど長くなる。大きな 1 件は予算の 4 ms を超えても分けられないため）。8f で裏読みが 15 件になった後（glTF の見本の 2 件を足した。手元の `flow08e.sh`）は、Release で裏読み 115.2 ms（働き手 7.8 ms、主 20.0 ms と End の待ち 28.8 ms、4 フレーム）、裏読みの後の DemoScene の `OnLoad` 0.6 ms、Debug で裏読み 219.5 ms（7 フレーム）、5.0 ms（glTF の見本の形と埋め込みの画像もキャッシュに当たる）
- 字体を持つ所: 字のアトラス（`Engine::Font`）は、AssetManager が `weak_ptr` で覚えるので、誰も持たなくなると消える。Scene ごとに `LoadFont` すると、切り替えのたびにアトラスを作り直し、字を 1 字ずつ入れ直す（Debug では 1 字 5〜20 ms。「文字」の節）。見本は、Scene をまたいで使う字体を SceneFlow が持つ（裏読みの後の DemoScene の `OnLoad` は、字を足さないので Release で 1 ms もかからない）
- 壊して確かめたこと（手元の道具の `tests/scripts/break08e.py`。Debug。5 件とも見込みどおり）
  - 資産の列に無いファイルを 1 つ足す: 働き手が Error「`Engine::AssetLoadWorker::Execute: failed: texture file not found (Textures/NoSuchBreak8e.png, <フルパス>).`」を 1 行出し、失敗として済み（`Preloaded 14 assets (1 failed, ...)`）、バーは最後まで進んで DemoScene に切り替わる（DemoScene の `OnLoad` はそのパスを読まないので、Error は 1 回）
  - 列の Texture の 1 つを PMX のパスにする: WIC が解けず、Error「`Engine::ImageLoader::TryLoad: failed: IWICImagingFactory::CreateDecoderFromFilename (hr=0x88982F50, <フルパス>).`」が 1 行。同じく失敗として済んで切り替わる（裏読みの仕事の鍵は種類とパスなので、同じ .pmx の Model の仕事とは別に読む）
  - 「読み込みを遅くする」を 500 ms にして、読み込みの途中で Esc: 終わりの取り消し → join が待つのは途中の 1 件だけで、Esc から 1 秒ほどで終わる。終わるときの「使われている」の Warn と、D3D12 の誤りは出ない（裏読みの Info は出ない）
  - 同じく 500 ms で、読み込みの途中で Backspace → もう一度 Enter: 持ち手を手放した後に届いた結果は黙って捨て、Warn も Error も出ない。2 回目の LoadingScene は、取り消しの印が立った仕事を分け合わずに新しく頼み、最後まで済む（`Preloaded 13 assets (0 failed, 0.55 MB of files) in 10223.7 ms (... over 13 frames)`。待ちは 500 ms × 仕事の数）
  - GPU の段の予算を 0 にする: 1 フレームに 1 件ずつ進み、13 フレームで済んで切り替わる
- 気を付けること: 裏読みの後も、切り替えのフレームの `OnLoad` で初めて出す字（1 字ずつ SDF を作ってアトラスに写す）と、物理の世界の作成では止まる（黒で覆っている間に済ませる）。資産の列にある物の Error は、裏読みの働き手が出す（同期の `Load*` と発生元の名前が違う）。束を閉じる `End` が失敗したとき（記録の誤りか、待つ間のデバイスの落ち）は、`ResourceUploader` が Error を出すが、そのフレームに作った Texture と Mesh は中身が写っていないまま済んだに数える（持ち手は失敗を知らない。束の成否を返す口は後の段）
- 簡易にしているところ: 働き手は 1 本で、頼んだ順に読む（優先度は無い）。写しのキューで直接のキューを待たずに写す形（束を閉じる `End` の待ちを無くす）は無い。字体の裏読みは無い。予算は定数（場面の重さで変えない）。進み具合は件数だけ（バイトの割合は無い）

## 基本形状

コードで作る形の Mesh（`Engine/Graphics/MeshPrimitives.h`）。ファイルを読まずに、立方体、球、カプセル、円柱、平面、トーラスを作る。作るには GraphicsDevice が要るので、Scene の中では作れない（EngineServices に GraphicsDevice は無い）。GameMain の `OnInitialize` で `GetGraphicsDevice()` を渡して作り、Scene に渡す（動作確認の DemoScene では、GameMain が `DemoScene::TryCreateMeshes` を呼んで作る）。

| 関数 | 形 | 引数（既定） | 頂点 / 三角形（既定） |
|---|---|---|---|
| `CreateCubeMesh` | 立方体（面ごとに 4 頂点と法線） | 1 辺 `size`（1） | 24 / 12 |
| `CreateSphereMesh` | UV 球 | 半径 `radius`（0.5）、`segments`（32） | 559 / 960 |
| `CreateCapsuleMesh` | カプセル（ローカルの Y 軸の向き） | 半径 `radius`（0.5）、両端の半球を含む高さ `height`（2）、`segments`（32） | 592 / 1024 |
| `CreateCylinderMesh` | 円柱（ローカルの Y 軸の向き） | 半径 `radius`（0.5）、高さ `height`（2）、`segments`（32） | 132 / 128 |
| `CreatePlaneMesh` | 正方形の平面（y = 0 で +Y を向く。片面） | 1 辺 `size`（1） | 4 / 2 |
| `CreateTorusMesh` | トーラス（輪は XZ 平面、穴は Y 軸） | 輪の半径 `majorRadius`（0.5）、管の半径 `minorRadius`（0.2）、`segments`（32） | 1089 / 2048 |

```cpp
// GameMain の OnInitialize の中で作り、Scene に渡す
Engine::GraphicsDevice& device = application.GetGraphicsDevice();
std::shared_ptr<Engine::Mesh> capsuleMesh = Engine::CreateCapsuleMesh(device, 0.3f, 1.2f); // 失敗したら nullptr（値の誤りは Error を出す）
std::shared_ptr<Engine::Mesh> groundMesh = Engine::CreatePlaneMesh(device);                // 長方形にするときは、Transform の大きさで伸ばす

// Scene の OnLoad の中（m_capsuleMesh は GameMain から受け取った Mesh、m_litShader は Lit のシェーダー）
Engine::GameObject& capsule = CreateObject("Capsule");
Engine::MeshRenderer& renderer = capsule.AddComponent<Engine::MeshRenderer>();
renderer.SetMesh(m_capsuleMesh);
renderer.SetMaterial(std::make_shared<Engine::Material>(m_litShader, Engine::Vector4(0.6f, 0.62f, 0.66f, 1.0f)));
capsule.AddComponent<Engine::Collider>().SetCapsule(0.3f, 1.2f); // Mesh と同じ数にすると、Collider の線（Debug 構成の F1）と面が重なる
```

- 数の意味: 半径と高さは Collider（`SetSphere`、`SetCapsule`）と同じ。カプセルの高さは両端の半球を含み、半径の 2 倍以下なら球と同じ形になる（Collider と同じ）。円柱とカプセルの中心は、高さの真ん中
- 細かさ: `segments` は円周を分ける数（3〜1024。既定 32）。球の緯度はその半分、カプセルの半球は 4 分の 1、トーラスの管の周りは同じ数に分ける
- 向きと UV: 外から見て時計回りが表（ほかの Mesh と同じ）。UV は左上が (0, 0) で、外から見て u が右へ、v が下へ増える（立方体の面と同じ。鏡に映らない）。球、カプセル、円柱の側面は、テクスチャ 1 枚を Y 軸の周りに 1 周貼り、継ぎ目（u = 0 と 1）は +Z の側にある（DemoScene の、読み込んだときのカメラから見て奥）。トーラスは、輪の周りに u、管の周りに v を貼る（v の継ぎ目は穴の側）。円柱の蓋と平面は、立方体の上と下の面と同じ向きに、平らに貼る
- 極: 球とカプセルの上下の極では、テクスチャの上の行と下の行が 1 点に集まって縮む（UV 球の性質）
- 輪郭線: 頂点ごとの輪郭線の倍率は持たない（全部の頂点が 1。OBJ と同じ）。球、カプセル、トーラスは法線がなめらかにつながるので、輪郭線が割れない。円柱は蓋と側面で法線が分かれるが、Material の平均した法線の印（`Material::SetOutlineAveragedNormalsEnabled`）が既定の on なので、立方体も円柱も割れない。印を off にすると、蓋の縁と立方体の角で輪郭線の殻が割れ、見る向きによっては線が欠ける（円柱は、側面の殻全体が 45 度の向きに押し出される。「Material の描き方」の節の「輪郭線」）
- 平面は片面: 下からは見えない。両面にするなら `Material::SetDoubleSided(true)`
- 頂点を受け取る口: `TryBuild<形>Geometry`（`TryBuildSphereGeometry` など。引数は Create と同じで、device は要らない）は、頂点とインデックス（`Engine::MeshGeometry`）を返す。`Create<形>Mesh` は、これを Mesh にするだけ
- 値の誤り: 大きさ・半径・高さが 0 以下か有限でない（カプセルの高さだけは 0 も受ける）、`segments` が 3〜1024 の外、トーラスの管の半径が輪の半径以上のときは、Error を 1 行出して、`TryBuild` は `std::nullopt` を、`Create` は nullptr を返す
- 動作確認の DemoScene: 真ん中の下の傾いたカプセル（`TiltedCapsule`）に、Collider と同じ半径と高さのカプセルの Mesh を付けた（Debug 構成の F1 の線が、面に沿って重なる）。影の地面（`ShadowGround`）は、1 辺 1 の平面を Transform の大きさで伸ばした物。人形と右の床の間の地面に、形の見本の球（`SampleSphere`。Checker.png）、円柱（`SampleCylinder`。Toon と輪郭線。輪郭線を平均した法線で押し出すので、蓋の縁でも殻が割れない。インスペクターで「輪郭線に平均した法線」を off にすると、蓋の縁で割れる）、トーラス（`SampleTorus`。Checker.png。ゆっくり回る）を並べた
- 簡易にしているところ: 分割の数は 1 つだけ（球の緯度だけを細かくする、のような分け方はできない）。円錐、ジオ球、正多面体は無い。UV は 1 周に 1 枚を貼るだけで、繰り返しの倍率は無い

## 物理（剛体）

`Engine::Rigidbody` と `Engine::Collider` を同じ GameObject に付けると、`PhysicsSystem`（World が持つ）が固定ステップ（既定 1/60 秒）ごとに動かす。Rigidbody の無い Collider は静的（床や壁）。物は接点ごとに押し戻されるので、坂では傾いて面で載り、細長い物は倒れ、球やカプセルは転がる。

```cpp
Engine::GameObject& box = CreateObject("Box");
box.GetTransform().SetLocalPosition(Engine::Vector3(0.0f, 2.0f, 0.0f));
box.AddComponent<Engine::Collider>().SetBox(Engine::Vector3(0.5f, 0.5f, 0.5f));
box.AddComponent<Engine::Rigidbody>().SetMass(2.0f);

// 人の形のカプセルなど、立っていてほしい物は回転を止める
Engine::GameObject& player = CreateObject("Player");
player.AddComponent<Engine::Collider>().SetCapsule(0.3f, 1.7f);
player.AddComponent<Engine::Rigidbody>().SetFreezeRotation(true);
```

- 回転: 既定で回る（Unity と同じ）。慣性と重心は、同じ GameObject の Trigger でない Collider の形から作る（同じ密度として、体積で質量を分ける。形を組み合わせるときは Collider を複数付ける）。重心は `SetCenterOfMass` で決めてもよい（起き上がりこぼしなど）。`SetFreezeRotation(x, y, z)` でワールドの軸ごとに止める。角速度は `SetAngularVelocity`、角の減衰は `SetAngularDamping`（既定 0.05）
- 速度: `GetVelocity` は重心の速度。上限は `PhysicsSystem::SetMaxSpeed`（50 m/s）と `SetMaxAngularSpeed`（50 rad/s）
- 摩擦と跳ね返り（Collider の値）: 摩擦 `SetFriction`（既定 0.5。組は 2 つの積の平方根。坂の角度 θ で tan θ が係数より小さければ止まる）、跳ね返り `SetBounciness`（既定 0。組は大きいほう。近づく速さが 1 m/s より遅い接触では跳ねない）、転がりの抵抗 `SetRollingFriction`（既定 0.01。平らな床を転がる球が、いつか止まる。強さは 係数 × 押す力 × 動く側の重心から接点までの長さ）
- 眠り: 速さと角速度が小さいまま 0.5 秒（`SetSleepDelay`）続くと、接触でつながった物ごと眠り、物理で動かさなくなる（`IsSleeping`）。起きるのは、起きた物とぶつかったとき、動いている Kinematic の物に触れたとき、深くめり込んだとき、セッター（`SetVelocity` など。`WakeUp` も）、コードで Transform を書き換えたとき、同じ GameObject や触れている静的な Collider の形や値を変えたとき、支えていた物が無くなったとき、重力を変えたとき。眠っている間も OnCollisionStay は続く。眠らせない物は `SetSleepEnabled(false)`
- Kinematic: `SetKinematic(true)` の物は物理で動かさない（コードで Transform を動かす）。前の固定ステップからの位置と回転の変わりを速さとして、接触の押しと摩擦に使う（動く床に載った物が運ばれる）。一度に遠くへ動かすときは `Teleport(位置, 回転)`（その動きを速さにしないので、載った物を飛ばさない）
- コールバック: OnCollisionEnter / Stay / Exit と OnTriggerEnter / Exit（Component の仮想関数）。`CollisionInfo` は、相手、接触点、法線、めり込み（TryGetContact と同じ 1 点）と、その固定ステップで押した衝撃の合計 `m_impulse`（音の大きさなどに。Exit、Trigger の組、解かなかった組（眠っている物どうしなど）は 0）
- 1 固定ステップの流れ: 重力と減衰 → 起きている物を、その速度で 1 固定ステップ進めた形で重なりを調べる（その形で重なる組は、この固定ステップで当たる）→ 接点の組（`TryGetContactManifold`。面で接すると 2〜4 点）ごとに、逐次の衝撃で速度を解く（法線、摩擦、転がりの抵抗。前の固定ステップの衝撃から温めて始める）→ 位置と回転を進める → 残っためり込みが `SetAllowedPenetration`（0.005 m）を超える分を、位置と回転で押し戻す → 止まった物を眠らせる → Transform へ書き戻し、コールバックを呼ぶ
- Debug: インスペクターで、Rigidbody の質量・減衰・回転の減衰・重力・Kinematic・回転の止め・眠り・速度・角速度、Collider の摩擦・跳ね返り・転がりの抵抗を直せる。Collider の線は、眠っている間は暗い緑。見本は撮影用の Scene の `DemoPhysicsScene`（傾いた板の上の箱・カプセル・球）
- 簡易にしているところ: 形は球・箱・カプセルだけ（凸包や地形の高さの格子は無い）。速い物の抜け（CCD）は無い（速さの上限で抑える。小さく速い物は薄い板を抜けることがある）。速く近づく物は、1 固定ステップ分の手前で跳ね返ることがある。組は全部の組み合わせを調べる（空間の分けは無い。Collider が数百までの見込み）。箱を隙間なく並べた床では、滑る箱が継ぎ目で引っかかることがある（床は 1 つの箱にする）。回る物のジャイロの効果（こまの首振り）は入れていない

## 物理の問い合わせ

Collider の形に、レイを当てる（`Engine::TryRaycast`）か、形を重ねる（`Engine::OverlapSphere` / `OverlapBox` / `OverlapCapsule`）問い合わせ。`Engine/Scene/Physics/PhysicsQuery.h` を include して、Scene か Component から使う（Debug と Release のどちらでも動く）。当たる相手は、物理が当たりを調べる相手と同じ（OnStart が済んで動いていて、破棄や取り除きの予約が無い Collider。静的な物も含む）。レイの型 `Engine::Ray`（`Engine/Utility/Math/Ray.h`）は、始点と長さ 1 の向きを持つ（向きは作るときに長さ 1 にするので、距離はいつもワールドの長さ）。

```cpp
// Component の Update の中。足元の地面を調べる（自分と、自分の子の Collider は除く）
Engine::PhysicsQueryFilter filter;
filter.m_excluded = GetGameObject().GetHandle(); // この GameObject と、その子孫の Collider は調べない
const Engine::Ray down(GetGameObject().GetTransform().GetWorldPosition(), -Engine::Vector3::Up()); // 向きは長さ 1 でなくてよい
if (const std::optional<Engine::RaycastHit> hit = Engine::TryRaycast(GetScene(), down, 2.0f, filter)) { // 2 m まで（省くと上限なし）
    // hit->m_point（当たった点）、hit->m_normal（面の外向きの法線）、hit->m_distance（始点からの距離）
    // hit->m_collider はそのフレームの中だけ使える。覚えるなら hit->m_gameObject（GameObjectHandle）
}

// 画面の点（マウス）からのレイ。カメラの行列は CameraComponent::BuildView で作る（縦横比は画面の幅 / 高さ）
// 画面の大きさは窓でなく GetViewport から読む（Debug は Game の窓の中身。マウスの位置も同じ画素。Engine/Scene/ViewportInfo.h を include する。FW12-ARC-007）
const Engine::ViewportInfo& viewport = GetServices().GetViewport();
const Engine::Vector2 screenSize(static_cast<float>(viewport.m_width), static_cast<float>(viewport.m_height));
const Engine::RenderView view = camera.BuildView(screenSize.x / screenSize.y);
if (const std::optional<Engine::Ray> ray = Engine::Ray::TryFromScreenPoint(GetInput().GetMousePosition(), screenSize, view.m_view, view.m_projection)) {
    // 始点は近い面の点。画面の大きさが 0 のときや、逆行列が無いときは nullopt
}

// 重なり（球の中の Collider。Trigger も含める）
filter.m_shouldHitTriggers = true;
for (const Engine::Collider* collider : Engine::OverlapSphere(GetScene(), center, 1.0f, filter)) {
    // そのフレームの中だけ使える。覚えるなら collider->GetGameObject().GetHandle()
}
```

- 絞り込み（`Engine::PhysicsQueryFilter`）: `m_shouldHitTriggers`（既定 false。Trigger の Collider にも当てるか。地面や視線を調べるときに、領域の印で止まらないように）、`m_excluded`（この GameObject と、その子孫の Collider を除く。空なら除かない。キャラクター全体を除くなら根を渡す）
- 箱の引数は、中心、向き、中心から各面までの距離（半分の大きさ）。カプセルは線分の両端と半径（`CollisionShape::FromBox` / `FromCapsule` と同じ。`Collider::SetBox` の全体の大きさや `SetCapsule` の高さとは違う）
- 当たる相手の時点: 問い合わせは、呼んだときの Transform から形を作る。`Update` の中で呼ぶと、そのフレームの物理の結果より新しい位置（先に回った Update が動かした分）で調べる。固定ステップが 0 回のフレームでは、前の物理の結果のまま。そのフレームに付けた Collider は区切りまで登録簿に無く、OnStart（次のフレーム）の前は当たらない（`IGame::OnUpdate` は OnStart の前、Debug の階層とインスペクターは区切りの後）。`FixedUpdate` の中では、その固定ステップの積分の前の位置（前の固定ステップの押し戻しの後）、`OnCollision*` / `OnTrigger*` の中では、押し戻しを書き戻した後の位置（渡される接触の情報は、押し戻す前に調べたもの）で調べる。調べる相手は、どこで呼んでも物理と同じ
- 始点が形の中にある形には当てない。面の上の始点は、中へ向かえば距離 0 で当たり、外へ向かえば当たらない。押し戻しの後に残るめり込み（`PhysicsSystem::SetAllowedPenetration`。既定 5 mm）のため、物の底の面から下へ撃つと、床の中から始まって床に当たらない。中心から撃ち、`m_excluded` に自分を渡す。中にいるかは Overlap で調べられる
- 返すのは最も近い 1 つだけ（同じ距離なら登録簿で先の物）。Overlap は登録簿の順で、接しているだけ（めり込みが 0）は重ならない（`TryGetContact` と同じ）
- 誤った値: 負か NaN の距離、0 以下の半径、0 以下の半分の大きさ、0 の回転は、アサート（Error のログ）で空。Release では黙って空。+inf の距離は上限なし。向きが 0 のレイは作るときにアサートし、問い合わせでは空
- 動作確認の DemoScene では、MainCamera の `MouseRayProbe`（`Source/Game/Components/`。Game の Component）が、毎フレームの LateUpdate でマウスの下へレイを打つ（100 m まで）。Debug 構成では、当たった点の小さな球と法線の線（当たらなければ 20 m 先の終点の印）を、マウスの下にデバッグの線で描き（F1 で消す・出す）、インスペクターの「Trigger にも当てる」で、真ん中の回る親の立方体（Trigger の球）にも当てられる。Release では問い合わせるだけで、絵は変わらない
- 簡易にしているところ: 当たった物を全部返す形（RaycastAll）、掃いた球（SphereCast）、レイヤーの印は無い。当たるのは Collider の形だけで、Mesh の三角形には当たらない（Collider の無い形の見本や地面は素通りする）。空間を分ける仕組みは無く、全部の Collider を回す（囲む球で先に外す）。形の中から撃ったレイは、その形を無視する（壁の中から始めると壁を抜ける）

## カメラの操作

カメラ（`Engine::CameraComponent` を付けた GameObject）に、Engine の標準の Component `Engine::SceneViewCameraController`（`Engine/Scene/Components/SceneViewCameraController.h`）を付けると、マウスとキーボードでカメラを動かせる。遠くの小さな物を、その物の Transform を変えずに近くで見るための物で、Debug と Release のどちらでも動く（インスペクターで選んだ物へ F と階層のダブルクリックで寄るのは Debug 構成だけ）。動作確認の DemoScene の MainCamera には、8 の段の 8c-2b から付けていない（Game の窓のカメラは置いた位置から動かない。場面を見回すのは Debug 構成の Scene の窓で、この節の表と同じ操作で動く。この節の「Scene の窓」）。

```cpp
// Scene の OnLoad の中
const Engine::Vector3 cameraPosition(0.0f, 2.5f, -5.0f);
Engine::GameObject& camera = CreateObject("MainCamera");
camera.GetTransform().SetLocalPosition(cameraPosition);
camera.GetTransform().LookAt(Engine::Vector3::Zero()); // 原点を見る
camera.AddComponent<Engine::CameraComponent>();
// 注視点（回り込みとホイールの寄りの中心）を、見ている原点にする（注視点の距離の既定は 5 m）
camera.AddComponent<Engine::SceneViewCameraController>().SetPivotDistance(cameraPosition.Length());
```

| 操作 | 振る舞い |
|---|---|
| 右ドラッグ | 見回す。左右はワールドの上の軸、上下はカメラの右の軸の周りに回す（1 ピクセルで 0.003 rad。約 0.17 度）。カメラの位置で回り、注視点はカメラの前で振れる（距離は保つ） |
| 右ボタン + W / S / A / D | 前 / 後ろ / 左 / 右に進む（移動の速さ。既定は 3 m/s。斜めでも同じ速さ）。注視点も一緒に動く |
| 右ボタン + Q / E | 下 / 上に進む（カメラの上の向き） |
| 右ボタン + Shift | 進む速さを 5 倍にする（速くする倍率） |
| 右ボタン + ホイール | 移動の速さを変える。奥へ回すと 1 ノッチで 1.2 倍に速くし、手前へ回すと 1/1.2 倍に遅くする（0.01〜100 m/s）。カメラは寄らない |
| ホイール | 注視点へ寄る・離れる。奥へ回すと 1 ノッチで距離を 0.9 倍にして寄り（ホイールの寄りの割合 0.1）、手前へ回すと 1/0.9 倍にして離れる。注視点は動かさず、注視点の手前 0.05 m で止まり、注視点から 1000 m（カメラの既定の遠い面）より離れない（注視点を越えて前へ進むのは、右ボタン + W） |
| 中ドラッグ（Alt + 中ドラッグも） | 平行移動する。注視点の深さの点がカーソルに付いてくる。Shift で 4 倍。注視点も一緒に動く |
| Alt + 左ドラッグ | 注視点の周りを回る（感度は見回しと同じ。距離は保つ） |
| 左ドラッグ（Debug 構成の Scene の窓で、左の帯の手（Q）を選んでいる間だけ） | 中ドラッグと同じく平行移動する（8c-2c。Alt + 左ドラッグは、手の間も回り込み。Component の `SceneViewCameraController` には無い） |
| Alt + 右ドラッグ | 寄る・離れる。右か下へ動かすと寄り、左か上へ動かすと離れる（縦と横の動きの大きい方の向きで決まるので、斜めに動かしても打ち消し合わない。1 ピクセルで距離の 0.3%）。注視点の手前 0.05 m で止まり、1000 m より離れない |
| F（Debug 構成） | インスペクターで選んでいる物へ寄る。向きは変えず、物の大きさの球が画面に収まる所へすぐ移る。注視点は物の中心になる（この節の「選んだ物へ寄る」） |
| 階層の項目のダブルクリック（Debug 構成） | その物を選び、F と同じく寄る（木の開閉は矢印だけ） |

- 注視点: カメラの前の、注視点の距離（`SetPivotDistance`。既定は 5 m）の所の点。回り込み、ホイール、Alt + 右ドラッグの中心になる。見ている物が注視点になるように、カメラからその物までの距離を `SetPivotDistance` で置く
- 書くのは操作したフレームだけ: 操作の無いフレームは、カメラの Transform に何も書かない（Game のコードとインスペクターで置いた位置と向きは、そのまま残る）。動かすのは LateUpdate で、操作したフレームだけ、Game が Update で書いた値を上書きする。位置と向きはワールドの値で書くので、親の下のカメラにも付けられる
- 向き: 見回しと回り込みは、今の前の向きから左右（yaw）と上下（pitch）を出し直して回す。そのため、回した後は roll（前の軸の周りの傾き）が 0 になり（インスペクターで roll を入れても、次に見回すと 0 に戻る）、上下は ±89 度で止まる（真上と真下は越えない。±89 度の外を向いたカメラは、最初に見回したときに ±89 度へ跳ぶ）。平行移動、飛ぶ、寄るは位置だけを変えるので、roll は残る
- ドラッグの決まり: ドラッグの型は、ボタンを押したフレームに決まり、そのボタンを離すまで変わらない（途中で Alt を離しても回り込みは続く。ドラッグの間に押したほかのボタンは使わない）。押したフレームのマウスの動きは使わない
- 選んだ物へ寄る（Debug 構成）: 階層で物を選んで F を押す（ImGui の入力欄を使っている間は効かない）か、階層でその物をダブルクリックすると、Scene の窓の編集用のカメラが（8 の段の 8c-2b から、Scene の窓が隠れていても。ゲームのカメラは動かない）、向きを変えずに、その物を囲む球が画面に収まる所へすぐ移る（選んだ物の Transform は変わらない）。注視点は球の中心になるので、続けて Alt + 左ドラッグで物の周りを回り、ホイールで寄れる。カメラが動くのは次のフレームの絵から。ゲームのカメラ（DemoScene の MainCamera）を選んだときも、ほかの物と同じく下の決まりの球（Mesh も Collider も無いので、位置の周りの球）へ寄る（8c-2b の前に、ゲームのカメラの Component で寄っていた間は、カメラ自身を選ぶと何もしなかった）
  - 物の大きさ（球）は、次の順で最初に見つかったものから決める: 物と子孫の、動いている MeshRenderer の Mesh の境界の箱をワールドで合わせた箱を囲む球（中心は箱の中心、半径は対角線の長さの半分。空の親を選ぶと、子を全部収める。止まっている物の MeshRenderer は入れない）→ 物の Collider の形を囲む球（Mesh の無い、Collider だけの物）→ 物のワールドの位置を中心に、ワールドの大きさの最大 × 0.5 を半径にした球。半径は 0.01 m 以上にする。Mesh の境界の箱は休みの姿勢の頂点の値なので、骨とモーフで動く物（PMX の人形など）は少しずれる
  - 距離は 半径 ÷ sin(縦と横の画角の小さい方の半分)（縦の画角 60 度の横長の窓なら、半径の 2 倍）。手前が近い面で切れないように、半径 + 近い面 × 2（既定の近い面 0.1 m なら、半径 + 0.2 m）より近づかない。そのため、小さな物（縦の画角 60 度の横長の窓と既定の近い面では、半径が 0.2 m より小さな物）は、画面に小さめに出る（もっと大きく見るには、`CameraComponent::SetClipPlanes` で近い面を下げる）
  - 寄るのは、Scene の窓の編集用のカメラ（8c-2b から。Component を付けたゲームのカメラは、F とダブルクリックでは寄らない）。Game のコードからは、Release でも `Frame(gameObject)`（物へ寄る）と `FrameSphere(center, radius)`（球へ寄る）を呼べる（`Engine::SceneViewCameraController::FindActive(scene)` で、動いている最初のものを引ける。無ければ nullptr）
- ImGui とのかかわり（Debug 構成で、Component を付けたゲームのカメラ。8 の段の 8c-1 から、場面は Game の窓に出る。「Debug の画面」の節）
  - 操作は Game の窓の絵の上で行う。絵の上で押したドラッグは、ボタンを全部離すまで、絵の外や ImGui の窓の上へ出ても続く（その間はキーもカメラに届き、ImGui のほかの窓は反応しない）。ImGui の窓（階層、インスペクター、Game の窓の上の帯、Game の窓に重なった窓など）の上で押したドラッグと、窓の上で回したホイールは、カメラに届かない（窓のスクロールなどに使われる）
  - ImGui のメニュー（見出しの右クリックの「コードとしてコピー」など）が開いている間に Game の窓の絵で押したドラッグは、メニューを閉じるだけで、カメラは動かない（もう一度押す）
  - ImGui の入力欄（数の欄をダブルクリックして打つ所など）を使っている間は、キー（W、Shift、F など）も、Game の窓の絵の上のマウスも、カメラに届かない（8c-1 の前は、見回しとホイールは効いた）。Game の窓の絵を左クリックすると入力欄が外れ（そのクリックはカメラに届かない）、その後は効く
  - ギズモ（「ギズモ（Debug）」の節）の取っ手の上でも、右ドラッグ、中ドラッグ、ホイールは効く。取っ手の上の Alt + 左ドラッグは回り込みになる（ギズモは掴まない）。ギズモで掴んでいる間は、マウスがカメラに届かない。右ボタンを押している間の Q / W / E は飛ぶ操作で、道具の切り替え（Q / W / E / R）は効かない
- 日本語入力: on のままでも効く（9e4b から、ゲームの窓は IME を外し、Debug の ImGui の字の入力の欄を使っている間だけ結び付ける。「入力」の節の「日本語入力」。前は、キーが IME の印（VK_PROCESSKEY）で届き、右ボタン + W / S / A / D / Q / E が効かなかった）
- フォーカスと窓の外: ドラッグの途中でほかの窓へ移る（Alt + Tab など）か、窓の外でボタンを離すと、ドラッグは終わる。右ドラッグでカーソルが画面の端に着くと、見回しもそこで止まる（ボタンを離して持ち直す）
- 時間: 飛ぶ速さには、LateUpdate の deltaTime（Time の倍率を掛けた値）を使う。見回し、平行移動、寄るは、マウスの動きとホイールの量だけで決まる。Debug 構成の停止と一時停止の間（8c-2b）は、LateUpdate が呼ばれないので、どの操作でも動かない（場面を見回すのは Scene の窓）
- ほかの操作と一緒に使うとき: 追従などのほかのカメラの操作と一緒に付けるときは、片方を無効にする（`SetEnabled(false)`。操作したフレームは、後に動いた方が勝つ）。Game の操作（`InputActions` の操作に WASD を割り当てた主人公など。「入力」の節）と右ボタン + W / S / A / D が重なるときは、Game の側で `GetInput().IsMouseDown(Engine::MouseButton::Right)` の間はその操作を読まない（か、その操作を矢印キーとスティックに割り当てる。`SceneViewCameraController` は生の `Input` を読むので、操作の組を止めてもカメラは動く）
- インスペクター（Debug 構成）: `SceneViewCameraController` の見出しに、「移動の速さ」（m/s。0.01〜100）、「速くする倍率」（1〜20）、「見回しの感度」（1 ピクセルあたりの度。0.01〜1）、「ホイールの寄り」（1 ノッチの割合。0.01〜0.5）、「注視点の距離」（m。0.05〜1000。カメラは動かさず、次の操作から、その距離の点を注視点にする）の欄と、操作の 1 行が出る。右ボタン + ホイールで変えた速さと、ホイールで変わった注視点の距離も、ここで見る。「コードとしてコピー」では、`SetMoveSpeed`、`SetFastMultiplier`、`SetLookSensitivity`、`SetZoomStep` の 4 行と、`//` を付けた `SetPivotDistance` の行（その瞬間の値）が出る。カメラの位置と向きは、Transform のコピーで写す（「コードとしてコピー」の節）
- Scene の窓（Debug 構成。8 の段の 8c-2）: 同じ操作の中身（`Engine::SceneViewCameraMotion`。`Engine/Scene/SceneViewCameraMotion.h`。Component は、自分の Transform の位置と向きを渡して動かす）で、Scene の窓の編集用のカメラも動く（「Debug の画面」の節の「Scene の窓」）。違いは、飛ぶ速さの時間（倍率を掛けない。停止と一時停止の間も飛べる）と、F とダブルクリックの行き先（いつも編集用のカメラ。8c-2b から、Scene の窓が隠れていても。ゲームのカメラは動かない）。Scene の窓の絵の上で押したドラッグの間は、キーもゲームに届かない（右ボタン + W がゲームのカメラと編集用のカメラの両方を動かさない）
- 動作確認の DemoScene: 8 の段の 8c-2b から、MainCamera に付けていない（Game の窓のカメラは置いた位置から動かない。場面を見回すのは Debug 構成の Scene の窓）。DemoScene のキーとボタンは「動作確認の DemoScene」の節の表
- 簡易にしているところ: 加速とイージングが無い（いつも同じ速さで進む。速さは右ボタン + ホイールで変える）。画面の端でカーソルが反対側に出ない（見回しが端で止まる）。カーソルを隠さない。矢印キーでは動かない。移動の速さを画面に出さない（Debug 構成のインスペクターで見る）。ホイールの寄りは 1 ノッチで 10% と大きく、0.05 m で止まる。Alt + 右ドラッグは注視点を越えず、Shift で速くならない。上下は ±89 度で止まる（真上を越えて裏返らない）。Alt + ホイールでカーソルの下へ寄ること、中クリックで注視点を決めること、2D と正射影の操作は無い。選んだ物へはすぐ移る（なめらかには移らない）。もう一度 F を押しても、さらには寄らない。選んだ物を追い続ける操作は無い。この Component の画面の物をクリックして選ぶことは無い（物は階層か、Debug の Scene の窓のクリックで選ぶ。「Debug の画面」の節）。注視点の距離がとても大きいとき（ホイールで離れ続けた後など）、平行移動や寄りの後の位置か向きが float で表せる範囲を越える操作は、捨てて何も変えない（位置も向きも注視点の距離も、その操作の前のまま。知らせは出さない）

## ギズモ（Debug）

Debug 構成のインスペクターで選んだ物を、Scene の窓（絵が見えているとき。見えていなければ Game の窓。8c-2）の中の取っ手を掴んで動かす・回す・大きさを変える（`Engine::TransformGizmo`。`Engine/DebugTools/TransformGizmo.h`。8 の段の 8c-1 から、取っ手は Game の窓の絵の中に描き、絵の外は切る。8c-2 から、Scene の窓の絵が見えていれば Scene の窓に描いて、そこで掴む）。変えた値は保存しないので、残すときは「コードとしてコピー」で Scene の `OnLoad` に戻す。

- 出す窓（8c-2）: Scene の窓の絵が見えている間は Scene の窓（編集用のカメラの絵）に出し、見えていなければ Game の窓に出す。出す窓が替わったら（Scene のタブを前にした、Scene の窓を閉じたなど）、掴んでいたドラッグは終わる（前の窓のカメラで掴んだ物を、別のカメラで動かさない）
- 切り替え: Scene の窓の左の帯（手・移動・回転・拡大）と上の帯（軸の向き）、インスペクターの「コードとしてコピー」の下の 1 行（「移動 (W)」「回転 (E)」「大きさ (R)」と「ローカルの軸 (X)」）、キーの Q / W / E / R と X は、同じ値を切り替える（`SceneEditTools`。8c-2c）。手（Q）の間はギズモを出さない（Scene の窓の絵の左ドラッグは、カメラの平行移動になる）。X は大きさのときは効かない。キーは、ImGui の入力欄を使っておらず、Ctrl・Shift・Alt と右ボタンを押していない間だけ効き（右ボタン + Q / W / E はカメラの飛ぶ操作のまま）、停止と一時停止の間はどの窓が前でも、再生の間は Scene の窓が前のときだけ効く（再生の間の W などはゲームの物。選んだ物が無くても効く）。右ボタンより先に W か E を押してから飛び始めると、ギズモも切り替わる。ドラッグの間は切り替わらない。起動したときは移動・ワールドの軸・物の原点（保存しない）。キーは Game にも届く（今の DemoScene は、右ボタン無しの Q / W / E / R / X を使わない）
- 取っ手: 選んだ物の位置（置く所が中心なら、物の Mesh の中心。下の「置く所」）に、X（赤）・Y（緑）・Z（青）の取っ手を出す。画面の上でいつも同じ大きさ（矢印の長さと輪の半径が 100 px）。カーソルが当たっている取っ手は、黄みの橙になる
  - 移動: 3 本の矢印と、2 軸の間の小さな四角（YZ・ZX・XY の面）
  - 回転: 3 つの輪（その軸の周りに回す）の、カメラに向いた半分（軸が物からカメラへの向きにそろう輪は全周。画面の端の物では、画面で円に見える輪でも外側が欠ける）
  - 大きさ: 3 本の軸の先の丸と、中心の丸（一様）
- 軸の向き: ワールドの軸か、「ローカルの軸」なら物の向き（`Transform::Right` / `Up` / `Forward` と同じ向き。親の回転も入る）。大きさは、いつもローカルの軸（ワールドの大きさを置く口が無いため）
- 置く所（8c-2c）: Scene の窓の上の帯の印で、物の原点（既定）か中心（物と子孫の、動いている MeshRenderer の Mesh の境界の箱をワールドで合わせた箱の中心。Mesh が無ければ原点）を選ぶ。中心で回すと、物の位置も、掴んだときの中心の周りに同じだけ回る（子を持つ親を回すと、子の Mesh も含めた中心の周りに回る）。移動はどちらでも同じ量だけ動かし、大きさはどちらでも物の原点を中心に変わる（位置は変えない）。Mesh の境界の箱は休みの姿勢の頂点の値なので、骨とモーフで動く物は少しずれる
- 動かし方（移動）: 矢印を左ドラッグすると、その軸の向きにだけ動く。四角を左ドラッグすると、その面の上だけで動く。掴んだ所がカーソルの下に残る。離すと止まる。四角が重なって見える所では、上に描いた（手前の）四角を掴む
- 回し方（回転）: 輪を左ドラッグすると、その軸の周りに回る。輪がカメラの方を向いているときは、輪に沿ってなぞると、掴んだ所がカーソルの下に残り、1 周を越えても回り続ける。輪が真横に近い（画面で細い楕円か線に見える）ときは、掴んだ所の輪の向きにまっすぐ動かすと回る（100 px で約 57 度。掴んだ所はカーソルから離れる）。ドラッグの間は、掴んだ輪と、回した角度の扇を出す
- 変え方（大きさ）: 軸の先の丸を左ドラッグすると、その軸の大きさが、中心からの距離が掴んだときの何倍になったかで変わる（先を 2 倍の所へ動かすと 2 倍）。中心の丸を左ドラッグすると、3 つの成分が同じ倍率で変わる（右へ 100 px で 2 倍、左で小さくなる）。倍率は 0.001 より小さくならない（0 にも負にもならない）。0 の成分は 0 のまま。ドラッグの間は、元の長さの灰色の線を残し、倍率の長さの線を出す。Collider の形は大きさと一緒に変わる（ほかの Collider に重なれば押し戻される）
- 刻み: Ctrl を押している間は、掴んだときからの差を、移動・回転・大きさの刻みずつにそろえる（既定は 0.25 m、15 度、倍率 0.1。Scene の窓の上の帯の刻みの印の小さな窓で、0.001〜100 m、0.1〜180 度、0.001〜10 の範囲で直す。保存しない。8c-2c）。途中で Ctrl を離すと、そろえない値に戻る
- 掴めない所: 移動の矢印の付け根（中心の近く。大きさでは、そこは中心の丸（一様）の取っ手になる）、視線とほぼ平行な矢印と軸と、真横を向いた四角（どれも出さない）、輪の奥の半分（描かない）、取っ手を出している窓（Scene か Game）の絵の外と、その窓に重なったほかの ImGui の窓の上（その窓が取っ手の上に出る）、カメラの後ろの物、MainCamera 自身。インスペクターの数の欄に打っている間の最初の左は、欄を外すだけで掴まない（もう一度押すと掴む）
- カメラが動くとき: ドラッグの間は、掴んだときのカメラで動きを解く。MainCamera が動かす物の子のときや、物を追うカメラのときも、物は飛ばない（カメラが動いた分だけ、掴んだ所はカーソルの下から離れる）
- カメラの操作とのかかわり: 取っ手の上でも、右ドラッグ（見回し）、中ドラッグ、ホイールは今までどおり効く。Alt + 左ドラッグは回り込みになり、ギズモは掴まない。右か中のボタンを押している間の左では掴まない。掴んでいる間は、マウスがカメラの操作に届かない（F で寄る操作も効かない）
- 動かない所: カーソルを消失点や地平線の近くへ動かしたとき、物がカメラの後ろか遠い面の外へ出る所では、物は止まったまま（見えない所へ飛ばない）。回転では、輪の平面とカーソルのレイが平行に近いフレームは回さない。祖先の大きさが 0 の物は、移動では掴めない（回転と大きさは掴める）
- 変えた値: 移動はワールドの位置を、回転はワールドの回転（置く所が中心なら、位置も）を書き、大きさはローカルの大きさを書く。離したときに、ローカルの位置を 0.001 m、ローカルの回転を度（pitch、yaw、roll）で 0.01、ローカルの大きさを 0.001 刻みに丸める（インスペクターの欄と同じ桁。回転は、丸めると 0.02 度より変わる所（pitch が ±90 度のごく近く。オイラー角の分け方が変わる所）では丸めない）。インスペクターの欄は、同じフレームで新しい値を出す
- インスペクターの回転の度: 回転が変わったときは、出していた度に最も近い度（同じ回転になる 2 通りのオイラー角と 360 度の倍数から選ぶ。`Engine::ToEulerNearest`。`Engine/Utility/Math/EulerAngles.h`）を出すので、ギズモで回しても (100, 20, 0) が (80, -160, 180) に飛ばず、179 度の次は 181 度になる。回り続ける物（DemoScene の ParentCube）は、度が 360 を越えて増え続ける（100 周を越えたら、-180〜180 度の値に戻る）
- Rigidbody の付いた物: Kinematic でない物は、掴んでいる間は速度を 0 にする（離すと、止まった状態から落ち始める）。ほかの Collider に重なれば押し戻される。Kinematic の物は速度を変えず、押し戻されもしない。動作確認の DemoScene の物を y < -6.5 へ動かすと、投げる立方体は元の位置から投げ直され、積む箱は元の位置から落とし直される
- 毎フレーム位置や向きを書く物: 親が回っている子（DemoScene の ChildCube）は、ワールドの軸で動かしても、離した後は親と一緒に回る。回っている物（ParentCube と ChildCube の Spinner）を回転で掴むと、掴んでいる間は回るのが止まって見え（ギズモが毎フレーム、掴んだときの回転から回した値を書く）、離すと続きから回る。奥の左のマーカー（HopSequence）は、C を押すと、起動したときの位置へ戻って跳ねる
- 回った親の下の大きさ: 取っ手の向きは物のワールドの回転から作るので、回った子の親が軸ごとに違う大きさを持つとき（ゆがみのある変換）は、取っ手の向きと実際に伸びる向きがずれる
- 光: DemoScene の `Sun`（平行光源。位置は原点）を回すと、光と影の向きが変わる。`SpotLight`（スポット）を回すと照らす向きが変わり、`PointLight` と `SpotLight` を動かすと照らす所が動く（「光」の節）
- Release 構成には無い（絵も変わらない）
- 簡易にしているところ: 移動の中心の取っ手（画面の平面で動かす）、画面の平面で回す外の輪、大きさの面（2 軸を同時に変える）の取っ手、刻みの値を変える欄、取り消し、ドラッグの間の値の文字、骨のギズモは無い

## 入力

キーとマウスとパッドは `Engine::Input`（Component は `GetInput()`）で読めるが、ゲームの操作（跳ぶ、進む、撃つ、終わる）は、キーとボタンを直に見ずに、名前付きの操作 `Engine::InputActions`（`Engine/Platform/InputActions.h`。8 の段の 8a）で読む（規範 FW12-INP-001。考え方は GameDevHub の `Knowledge/Engine/engine-guide-input-actions.md`）。Game が `IGame::OnInitialize` で組と操作と割り当てを登録し、Component と Scene は操作の持ち手で読む。キーとパッドのどちらで押しても同じ 1 行で読め、割り当ての変更（キー設定の画面）もゲームのコードを変えずに行える。

```cpp
// GameMain::OnInitialize の中（Scene より先に登録する。名前の定数は 1 つのヘッダーに置く。見本は Game/GameActions.h）
Engine::InputActions& actions = application.GetInputActions();
const Engine::InputActionMapId play = actions.AddMap("Play");
const Engine::InputActionId jump = actions.AddAction(play, "Jump", Engine::InputActionKind::Button);
actions.AddBinding(jump, Engine::InputBinding::FromKey(Engine::Key::Space));
actions.AddBinding(jump, Engine::InputBinding::FromGamepadButton(Engine::GamepadButton::A));
const Engine::InputActionId move = actions.AddAction(play, "Move", Engine::InputActionKind::Axis2D);
actions.AddBinding(move, Engine::InputBinding::FromKey(Engine::Key::W, Engine::InputAxisPart::PositiveY));
actions.AddBinding(move, Engine::InputBinding::FromKey(Engine::Key::S, Engine::InputAxisPart::NegativeY));
actions.AddBinding(move, Engine::InputBinding::FromKey(Engine::Key::D, Engine::InputAxisPart::PositiveX));
actions.AddBinding(move, Engine::InputBinding::FromKey(Engine::Key::A, Engine::InputAxisPart::NegativeX));
actions.AddBinding(move, Engine::InputBinding::FromGamepadStick(Engine::GamepadSide::Left));

// Component の OnStart（持ち手を名前から 1 回引いて覚える。毎フレーム文字で引かない）
m_jump = GetInputActions().FindAction("Jump").value_or(Engine::InputActionId{});
m_move = GetInputActions().FindAction("Move").value_or(Engine::InputActionId{});

// Component の Update(float deltaTime) の中
if (GetInputActions().IsPressed(m_jump)) {
    // ジャンプ（Space でもパッドの A でも。2 つを同時に押しても 1 回）
}
const Engine::Vector2 move = GetInputActions().GetAxis2D(m_move); // WASD の斜めは長さ 1。スティックは長さ 0〜1
```

| 種類（`InputActionKind`） | 読む口 | 値 |
|---|---|---|
| `Button` | `IsDown` / `IsPressed` / `IsReleased` | 押している / このフレームで押された / このフレームで離された |
| `Axis1D` | `GetAxis` | float（押す物の複合は −1〜1） |
| `Axis2D` | `GetAxis2D` | `Vector2`（押す物の複合は長さ 1 まで） |

| 元（`InputBinding` の作り方） | 値 |
|---|---|
| キー `FromKey`、マウスのボタン `FromMouseButton`、パッドのボタン `FromGamepadButton`（押す物） | 0 / 1（倍率を掛ける）。部分（`InputAxisPart`）の `PositiveX` / `NegativeX` / `PositiveY` / `NegativeY` で複合の 1 部分にする（WASD、十字キー）。`Whole` と `X` は +x、`Y` は +y |
| スティック `FromGamepadStick` | 遊びの後の倒し方（長さ 0〜1。y は上が正）。部分 `X` / `Y` で 1 成分だけ（Axis1D に） |
| トリガー `FromGamepadTrigger` | 遊びの後の引き方（0〜1） |
| マウスの動き `FromMouseMove` | 1 フレームの動き（ピクセル。y は下が正。倍率で感度を決める） |
| ホイール `FromMouseWheel` | ノッチの数（奥へ回すと正） |

- 組: 全部の操作は組（`AddMap`）に属する。`SetMapEnabled(map, false)` で組の操作をまとめて止める（押していない・0 になり、押していた操作は離されたになる）。メニューを開いている間は `Play` を止めて `Menu` を有効にする、など
- 値の決め方: 押す物の複合は、操作の中で足してから長さ 1 に収める（Axis1D は −1〜1。斜めでも速くならない）。スティックは倒し方のまま（長さ 0〜1、成分は −1〜1）、トリガーは 0〜1、マウスの動きとホイールはそのまま（見回しを 1 ピクセルまでに潰さない）。足した後は収めない（スティックとマウスの動きを 1 つの操作に混ぜるときは、単位が違うので倍率 `m_scale` で合わせる）。Button に押す物でない元（トリガー、スティックの成分）を割り当てると、0.5（`InputActions::kButtonPressPoint`）以上で押している
- 押された・離された: 2 本の割り当てを同時に押しても、押されたは 1 回（Space を押したままパッドの A を押しても、もう一度は跳ばない）。押されたは新しい押し（このフレームで押された元か、押す点を越えたトリガー）があるときだけで、押したまま組を有効に戻したとき、ImGui の取られている印が外れたとき、割り当てを聞き終えた次のフレームは、押しているが押されたにならない（メニューを閉じたボタンで、そのまま跳ばない）。1 フレームの中で押して離したタップは押された・離されたの両方、1 フレームの中で離して押し直したときは 3 つとも true（`Input` と同じ）
- パッドの番号: 既定は「どれでも」（`InputBinding::kAnyGamepad`。ボタンはつながっている全部の OR、スティックとトリガーは最も大きい倒し方）。2 人用のゲームは、番号を決めた割り当て（`FromGamepadButton(button, part, 1)` など）で作る
- 割り当てを変える: `ListenForNextBinding(action, 割り当ての番号)` で、次に押されたキー・マウスのボタン・パッドのボタンに置き換わる（部分と倍率は前のまま。既定では Esc で取り消し。聞いている間は全部の操作が効かない）。スティックとトリガーは聞けない（コードで `SetBinding` する）。`SetBinding` と `ClearBindings` でコードからも変えられる。保存は「割り当ての保存と決まり」、キーの割り当ての画面で替える手順は「割り当てを替える手順」の節
- 名前の文字: `DescribeBinding(binding)`（"Space"、"D +X"、"Pad A (any)"、"Left stick (any)" などの英語）。`Key`・`MouseButton`・`GamepadButton` の名前は `Engine/Platform/InputNames.h`（`ToString` / `TryParseKey` など。大文字と小文字を区別する）
- 読む口: Component は `GetInputActions()`（`EngineServices` の const の口。読むだけ）、Scene の外（`GameMain`）は `Application::GetInputActions()`（登録、組の切り替え、割り当ての変更）。毎フレームの値は、Application が ImGui の取られている印を立てた後、Scene の更新の前に `InputActions::Update` で決める（Game から呼ぶことは無い）
- ImGui とのかかわり（Debug 構成）: ImGui の入力欄を使っている間はキーの操作が、ImGui の窓の上のマウスはマウスの操作が、押していない・0 になる（`Input` の取られている印のまま。押したままだった操作は離されたになる）。パッドの操作は効く。8 の段の 8c-1 から、Game の窓の絵の上は ImGui の窓の上に数えず（絵の上で押したボタンは、全部離したフレームまでゲームの物）、マウスの位置（`Input::GetMousePosition`）は Game の窓の絵の左上からの画素になる（`Input::SetPointerOffset`。動きとホイールの量は変わらない。「Debug の画面」の節）
- 生の `Input` のままの物（FW12-INP-001 の除く物）: マウスの位置と、画面の座標で決まる物（UI の当たり `UiImage::IsScreenPointInside` とそのクリック（`UiToggleButton`）、`Ray::TryFromScreenPoint` のマウスの位置（`MouseRayProbe`））、Engine の標準の Component（`SceneViewCameraController`）、デバッグの道具（道具の Q / W / E / R / X、F と、生の入力の値を出す窓（`Engine::InputDebugWindow`。「窓 > 分析 > 入力の様子」））。マウスの位置と合わせる画面の大きさは、窓でなく `GetServices().GetViewport()` で読む（規範 FW12-ARC-007。8c-1）
- 「編集 > プロジェクトの設定」の「入力」（Debug 構成）: IME の結び付き（9e4b。「日本語入力（IME）」）、組ごとの有効のチェック、操作ごとの値、割り当て（1 行に 1 本）と「変える」のボタン
- 動作確認の DemoScene: 組 `Play`（`Beep`、`Hop`、`TogglePost`、`ToggleAmbientOcclusion`、`ToggleDissolve`、`ToggleGltfSamples`、`TogglePbrSamples`、`ToggleEnvironmentLighting`、`ToggleComputeSamples`、`ToggleTerrainSample`、`ToggleUiSamples`、`ToggleManyLights`、`ToggleDarkRoom`、`CycleTimeOfDay`、`CycleClouds`、`CycleWeather`、`SaveDemo`、`LoadDemo`、`Move`）と `System`（`Quit`、`Screenshot`、`ToggleDebugLines`、`ReloadShaders`）と `Flow`（`StartDemo`、`BackToTitle`。見本の流れの TitleScene、LoadingScene、DemoScene が読む。8e）。名前は `Source/Game/GameActions.h`（名前の定数と、持ち手を引く `GameActions::Find`）、割り当ては `GameMain::RegisterInputActions`。キーとパッドは「動作確認の DemoScene」の節の表
- `Key`（97 個。値は Windows の仮想キーコード）: Backspace、Tab、Enter、Shift、Ctrl、Alt、Pause、CapsLock、Escape、Space、PageUp、PageDown、End、Home、Left、Up、Right、Down、Insert、Delete、Digit0〜Digit9、A〜Z、Numpad0〜Numpad9、NumpadMultiply、NumpadAdd、NumpadSubtract、NumpadDecimal、NumpadDivide、F1〜F12、NumLock、ScrollLock と、記号 12 個（次の表）。Shift・Ctrl・Alt は左右を分けない（Windows が左右をまとめて送る）。テンキーの Enter は Enter と同じ値で届く。無い物: PrintScreen（WM_KEYDOWN が来ない）、Windows キー、IME のキー（変換、無変換、半角/全角など。9e4b から、日本語入力が on でも、ふつうのキーは IME に取られずに届く。「日本語入力（IME）」）

| 名前 | 仮想キー | US 配列の刻印 | JIS 配列の刻印 |
|---|---|---|---|
| `Semicolon` | `VK_OEM_1` | `;` | `:` |
| `Equals` | `VK_OEM_PLUS` | `=` | `;` |
| `Comma` | `VK_OEM_COMMA` | `,` | `,` |
| `Minus` | `VK_OEM_MINUS` | `-` | `-` |
| `Period` | `VK_OEM_PERIOD` | `.` | `.` |
| `Slash` | `VK_OEM_2` | `/` | `/` |
| `Backquote` | `VK_OEM_3` | `` ` `` | `@` |
| `LeftBracket` | `VK_OEM_4` | `[` | `[` |
| `Backslash` | `VK_OEM_5` | `\` | `¥`（Backspace の左） |
| `RightBracket` | `VK_OEM_6` | `]` | `]` |
| `Quote` | `VK_OEM_7` | `'` | `^` |
| `IntlBackslash` | `VK_OEM_102` | `\`（102 キーの左の Shift の右） | `\`（右の Shift の左。「ろ」） |

- 簡易にしているところ: 相互作用（長押し、連打）、処理器（反転、正規化）、イベントのコールバック、複数の利用者、操作と組を取り除く口は無い（長押しと連打は Game が時間で作る。2 人用は番号を決めた割り当てで作る）。スティックとトリガーは聞いて割り当てられない。割り当ての保存は 8a-2。JIS 配列の刻印の表は、手元の日本語の配列で `MapVirtualKeyW` を引いて確かめた物

### 割り当ての保存と決まり

遊ぶ人が替えた割り当てを書く・読む・既定に戻すのは `Engine::InputBindingStore`、決まり（何を替えてよいか、何を断るか、オプションを開く操作が使えるか）は `Engine::InputBindingRules`（どちらも `Engine/Platform/`。どの構成にもある）。画面はゲームごとに作る。見本（DemoScene など）では使っていないので、見本の操作と保存は変わらない。細かい場合は、2 つのヘッダーの説明にある。

規範: 遊ぶ人が割り当てを替えられるゲームは、オプションを開く操作（既定は Esc の 1 本。替えてよいが必ず 1 本残す）と、画面を戻る操作（Esc に固定）を分け、オプションの画面にマウスだけで選べる「ゲームを終わる」を置く（FW12-INP-002。SHOULD。本文は Hub の `Projects/DirectX12_Framework/project-rules.md`）。

```cpp
// ゲームのサービスが持つ。rules と store は、Application の InputActions と SaveStore より先に壊す
Engine::InputBindingRulesDesc desc;
desc.m_fixedActions = { "MenuClick", "MenuBack" }; // 替えず、保存しない操作
desc.m_optionsAction = "Options";                 // 既定のキーは Esc の 1 本だけにする
desc.m_backAction = "MenuBack";                   // Esc に登録し、上にも並べる。Options と一緒に渡す
m_rules = std::make_unique<Engine::InputBindingRules>(std::move(desc));
m_store = std::make_unique<Engine::InputBindingStore>(application.GetInputActions(), application.GetSaveStore(), *m_rules);

m_store->CaptureDefaults(); // 全部の操作を登録した後に 1 回
m_store->Load();            // その後に 1 回
// 替えた後と、終わるとき
if (!m_store->TrySave()) {
    // 書けなかった（理由は Error のログ。前の本体はそのまま）
}
```

- ファイル: 利用者のフォルダの `input_bindings.json`（format `input_bindings`、version 1）。版が違えば、全部を既定にする。書くのは、替えてよい操作のキーとマウスのボタンだけ（画面に行が無くても書く）。パッド・マウスの動き・ホイールは書かず、起動した版の既定を使う（動いている間は残る。ファイルにあっても使わず、次の保存で無くなる）。替えていない既定も書くので、後の版で既定を変えても、保存した値を使う。
- 順番の約束: 登録 → `CaptureDefaults` → `Load` → `TrySave`。`Load` の前の `TrySave` は、読んでいないファイルを消さないように、書かずに Error を出して false を返す（アサートはしない）。`Load` をもう一度呼ぶと、初めに既定へ戻すので、**保存していない割り当ては消える**。前の `Load` が付けた `.broken` に退かす印は、`SaveStore` に残る。
- 使えない値: その操作だけを既定にし、ほかは読む。前の保存の Alt と、ふつうの操作どうしの重なりは、そのまま読む（新しく付けてよいかは `CheckNew` で見る。Alt は断る）。
- 重なりの印: 画面の行に印を出すかは `HasOverlap` で見る。画面に行が無い操作は `m_unlistedActions` に、重なってよい組は `m_allowedOverlaps` に並べる（どちらも印だけに効き、保存や `CheckNew` は変わらない）。
- オプションを開く操作の守り（`m_optionsAction` と `m_backAction` を渡したとき）: 読んだ後と書く前に調べる。Esc を使うほかの操作を既定に戻した後、オプションを開く操作に、使えるキーが無い・マウスのボタンか Alt がある・ほかの操作とキーが重なる、のどれかがあれば、それだけを既定（Esc）に戻す。この順の直しで守りに合う形に戻せるのは、登録した既定が決まりに合い（`InputBindingRules::AreDefaultsValid`。ほかの操作は Esc を使わない、など）、`CaptureDefaults` の後に操作の登録・既定・決まりと、替えない操作の割り当てを変えないときだけ。**守れないとき:** 登録した既定が決まりに合わないとき（`CaptureDefaults` が、どれが合わないかを Error に出す。Debug と Development ではアサートもする）は、直しても合わないことがあり、オプションを開く操作の守りは効かない（書くときは、Error を出してそのまま書く）。読んだ後に `InputActions` を直に替えたとき（エディターの「プロジェクトの設定」など）は、次に書くときまで調べない。戻る操作を直に替えたときは、直さない。
- 断る物が一時的に入るとき: 割り当てを聞く口（`ListenForNextBinding`）は、断る物も先に入れる。聞いた側が `CheckNew` で調べて戻すまで（⏸ で画面の `Update` が動かない間など）は、断る物が入ったままになる。聞いている間は、やめてから `Load`・`TrySave`・`ResetToDefaults` を呼ぶ。
- 登録の無い操作の記録: 使わないが、JSON の読み手が返した値のまま書き戻す（同じ名前の記録も全部。既定に戻しても残す）。知っている操作の後ろに並ぶ。空白や数の書き方は変わることがあり、2^53 を超える数は同じとは限らず、1 つの物の中に同じ鍵があれば最後の値だけが残る。読んだ後にその操作を登録し、書くようになったときは、書き戻すのをやめる。
- `.bak` と `.broken`: 使えない値を捨てると、`SaveStore::MarkUnreadable` を呼ぶ。次の保存では、本体を `.bak` でなく `.broken` に写してから、新しい本体に置き換える。保存が成功するまで本体は変わらないが、最後の置き換えだけに失敗したときは、`.broken`（ふつうの保存なら `.bak`）が先に替わっていることがある。**捨てた値が、いつも残るわけではない。**
  - `.broken` は 1 つだけで、次に退かすときに替わる。この保存では `.bak` は前のままなので、今の本体の 1 つ前より古いことがある。
  - `.bak` から読んで、その中の値も捨てたときは、2 回目の保存の後、その値は `.bak` にも `.broken` にも残らない（`.broken` に残るのは、読めなかった本体）。
  - 知っている操作の記録と `data` の余分な鍵、パッドなどの割り当ては、`.broken` に退かさずに、次の保存で無くなる。固定の操作の記録を捨てたときは、退かす。
- 前の版に戻したとき: `Options` を知らない版が保存すると、替えたオプションのキーは消える（新しい版に戻すと Esc）。登録の無い操作の記録を書き戻さない版なら、その記録も消える。
- 変えない物: 向き（部分）が足りない保存は、足りない向きを足さずに読む（操作の割り当てを、まるごと置き換えるため）。

### 割り当てを替える手順

キーの割り当ての画面で、次に押した物を割り当てる・断って戻す・消すのは `Engine::InputRebinder`（`Engine/Platform/InputRebinder.h`。どの構成にもある）。画面の見た目・案内の字・音はゲームで作る。見本では使っていない。細かい場合は、ヘッダーの説明にある。

```cpp
// 画面の Component が持つ。rules は「割り当ての保存と決まり」の InputBindingRules、actions は Application の InputActions（ゲームのサービスから渡す）
m_rebinder = std::make_unique<Engine::InputRebinder>(actions, rules);

// 札を押したとき（slot は 0 が主、1 が副。まだ無い札なら GetSlots(action, part).size() を渡す）
if (m_rebinder->TryBegin(action, part, slot)) {
    // 「キーを押す」の案内を出す
}

// 毎フレーム（InputActions::Update の後。Component の Update でよい）
if (const std::optional<Engine::InputRebindResult> result = m_rebinder->Update()) {
    // Accepted / Cancelled / Refused（m_refusal が理由）に合わせて、案内を替える
}

// 右クリックなどで札を消すとき（None なら消えた。LastBinding なら「最後の 1 本」と出す）
const Engine::InputBindingRefusal refusal = m_rebinder->TryRemove(action, part, slot);

// 画面を閉じるとき: 先に聞くのをやめてから保存する
m_rebinder->Cancel();
const bool isSaved = store.TrySave();
```

- やめる形: ふつうの操作は Esc。オプションを開く操作は Esc も割り当てられるので、マウスのどのボタンでもやめる。前と同じ物を押したときも `Cancelled`（割り当ては前のまま）。聞いている間は、全部の操作が止まる。
- 断るとき: `InputBindingRules::CheckNew` の決まりで断り、前の割り当て（部分と倍率と並びも）に戻す。足した札なら、その札だけを消す。どちらも、聞いている間に割り当てを直に替えず、別の待ちも無いとき（そうでないときは「見分けられないとき」）。
- `Cancel` と、壊したとき: 前の割り当てに戻す（断るときと同じ条件）。押した物を受け取っていても、`Update` が調べる前なら、断らない物でも戻す（今の Game00 は、断らない物なら残す）。`Update` が `Accepted` を返した後なら、戻さない。
- 消すとき: 行（操作と向き）の最後の 1 本は `LastBinding` で断る。空の札は数えない。オプションを開く操作は `CheckNew` で断らない物だけを数えるので、マウスのボタンや、ほかの操作と重なったキーは 1 本に数えず、いつでも消せる。使えるキーが初めから無ければ、消しても守りは戻らない（`Load` か `TrySave` が直す）。
- `TryRemove` の `NotRebindable` は、替えない操作のほか、札が無いときと、今は替えられないとき（聞いている間。別の待ちも）にも返る。`TryBegin` も、そのときは false を返す（どちらも、何も変えない）。
- 約束: 1 つの `InputActions` に、同時に使う `InputRebinder` は 1 つまで。`InputActions` と `InputBindingRules` より先に壊す。聞いている間は、`Cancel` してから `InputBindingStore` の `Load`・`TrySave`・`ResetToDefaults` を呼び、割り当てを直に替えない。
- 断る物が一時的に入るとき: `InputActions` は押した物を先に割り当てへ入れ、`Update` がそれを調べて戻す。画面の `Update` が動かない間（⏸、無効の Component など）は、断る物が入ったままになる。
- **見分けられないとき:** `InputActions` の待ちには、だれの物かの印が無い。エディターの「プロジェクトの設定」などが別の待ちを始めると、次のようになることがある。
  - こちらの札が変わる前に `Cancel` すると、別の待ちも止まる（札が変わった後に始まった別の待ちは止めない。前と同じ物を押したときは札が変わらないので、見分けられない）。
  - 別の待ちが同じ札の元かコードだけを替えると、こちらが受け取った物として調べ、断るときと `Cancel` では前の値に戻す。
  - 別の待ちが続く間は、こちらも聞いたままになる。
  - 割り当てを直に替えて、数・部分・倍率が同じまま、並びか、札と同じ番号の割り当てが替わると、こちらが受け取ったとみなすことがある。断るときと `Cancel` では、ほかの人の値を前の値で上書きしたり、足した札でない物を消したりすることがある。聞いている間は、割り当てを直に替えない。
  - 聞いている間に、札の部分か倍率、操作の割り当ての数が変わると、ほかの人が替えたとみなして触らず、`Cancelled` を返す。足した空の札が残ることがある（空の札は保存されず、使えるキーにも数えない）。

### マウスの固定（一人称の視点）

一人称の視点では、Component から `GetServices().SetMouseLocked(true)` を呼ぶ。カーソルを隠して窓の真ん中に留め、`Input::GetMouseDelta` と `FromMouseMove` の値を生のマウスの動きにする（画面の端で止まらない）。Scene を離れるとき（`OnDestroy` など）に `SetMouseLocked(false)` を呼ぶ。

- フォーカスを失う・最小化すると外れ、戻ると自動でかけ直す。
- Debug と Development では、再生中に Game の窓を最大表示している間だけ効く。編集の間と Alt を押している間は外れるので、道具を触れる。
- リモート デスクトップなど絶対座標だけを送る機器では、固定の間の動きは 0 になる。

### 日本語入力（IME）

ゲームの窓は、IME を外して作る（`Engine::Window::SetImeEnabled(false)`。`ImmAssociateContextEx` に 0。9 の段の 9e4b。規範 FW12-WIN-002）。日本語の PC で日本語入力が on（ひらがな）のままゲームを始めても、キーは IME に取られずにゲームに届き（`InputActions` の操作、カメラの操作）、変換の窓も出ない。

- Debug の字の入力: ImGui が字の入力の欄を使っている間（インスペクターの名前の欄、数の欄を打つ所など）だけ、`DebugImGuiSystem` が IME を結び付け直す（ImGui の `Platform_SetImeDataFn` を差し替え、ImGui が IME の窓を要るかで `SetImeEnabled` を切り替えてから、元の関数を呼ぶ）。欄から出ると外れる。日本語を打って変換できる
- Game の字の入力の欄（名前の入力など）は、今は作る口が無い（Component から窓の IME を切り替える口と、打った字を受け取る口（WM_CHAR）が無い。`EngineServices::GetWindow()` は読むだけ）。作るときは、その 2 つを足し（FW12-ARC-005 の口）、その欄を使っている間だけ IME を結び付け、Debug の ImGui の切り替えと取り合わない形を決める
- 「編集 > プロジェクトの設定」の「入力」に、今の IME の結び付き（`IsImeEnabled`）を出す
- 確かめ: 手で（日本語入力を on にして、M・B・H・U を押すと見本が出入りし、変換の窓が出ない。Debug の欄で日本語を変換できる）。IME の状態は環境（TSF の IME の種類）で変わるので、Tests12 では見ない

## パッド

XInput のパッド（Xbox のパッドと、XInput として見えるパッド）を 4 台まで読める。Component では `GetInput()`、Scene の外（`GameMain`）では `Application::GetInput()` から、キーとマウスと同じ `Engine::Input` で読む。番号（0〜3）は XInput の枠の番号で、ふつう 1 台目は 0。

```cpp
// ゲームの操作（跳ぶ、進む）は、パッドを直に見ず、「入力」の節の InputActions で読む（FW12-INP-001）。パッドは登録の所で割り当てる:
//   actions.AddBinding(move, Engine::InputBinding::FromGamepadStick(Engine::GamepadSide::Left));    // GameMain::RegisterInputActions の中
//   actions.AddBinding(jump, Engine::InputBinding::FromGamepadButton(Engine::GamepadButton::A));
// 生の状態（つながっているか、倒し方）は Input で読める。デバッグの道具で値を見るときに使う（Component の OnDebugDraw(Engine::DebugDraw& draw) const の中）
const Engine::Input& input = GetInput();
if (input.IsGamepadConnected(0)) {
    const Engine::Vector2 stick = input.GetGamepadLeftStick(0); // 長さ 0〜1。右と上が正
    draw.Ray(GetTransform().GetWorldPosition(), Engine::Vector3(stick.x, 0.0f, stick.y), Engine::Vector4(1.0f, 1.0f, 0.0f, 1.0f)); // 倒した向きを線で見る
}
```

- ボタン: `Engine::GamepadButton` の A、B、X、Y、LeftShoulder（LB）、RightShoulder（RB）、Back、Start、LeftStick と RightStick（スティックの押し込み）、DPadUp / DPadDown / DPadLeft / DPadRight（十字キー）。`IsGamepadButtonDown`（押されている）、`IsGamepadButtonPressed`（このフレームで押された）、`IsGamepadButtonReleased`（このフレームで離された）。ガイドボタン（真ん中の Xbox のボタン）は読めない
- スティック: `GetGamepadLeftStick` と `GetGamepadRightStick`。丸い遊びを引き、遊びの外を 0〜1 に伸ばした値（ゆっくり倒すと 0 から増え、端まで倒すと長さ 1。斜めでも 1 を超えない）。y は上が正（マウスの y は下が正なので逆）
- トリガー: `GetGamepadLeftTrigger` と `GetGamepadRightTrigger`。遊びを引いた 0〜1
- 遊び: 既定は XInput の勧める値（スティックは左 7849、右 8689（32767 のうち。約 24% と 27%）、トリガーは 30（255 のうち。約 12%））。`Application::GetInput().SetGamepadDeadZones(...)` で変えられる（`Engine::GamepadDeadZones` の割合。0 以上 1 未満。全部のパッドに効く）。Component の `GetInput()` は読むだけなので、変えるのは `GameMain` から
- つながっていないパッド: `IsGamepadConnected` が false で、ボタンは false、スティックとトリガーは 0。抜くと、押していたボタンは離されたことになる。差し直すと、Windows が機器のつなぎ替えを窓に知らせたフレームから読める（つないでいない枠は、毎フレームは問い合わせない。XInput は、つないでいない枠の問い合わせが遅いため）
- フォーカス: ほかの窓を使っている間は、パッドは何も押していないことになる（押していたボタンは離されたことになり、戻った後も押したままのボタンは、また押されたことになる）。ImGui の入力欄を使っている間（キーが効かない間）も、パッドは効く（FW は ImGui のパッドの操作（`ImGuiConfigFlags_NavEnableGamepad`）を立てないので、ImGui の窓はパッドで動かない。ImGui のデモの窓の設定で立てると、ImGui とゲームの両方にパッドが効く）
- 毎フレームの読み取り: Application が `Window::ProcessMessages` の後に `Input::UpdateGamepads` で読む。Game から呼ぶことは無い
- 「窓 > 分析 > 入力の様子」（Debug 構成）: 4 つの枠ごとに、つながっているか、押しているボタン、スティック（L、R）とトリガー（LT、RT）の値が出る
- 簡易にしているところ: XInput だけ（PlayStation のパッドなどは、Steam Input などで XInput として見える形にする）。振動と生の値は無い。ボタンとキーの名前づけ（「ジャンプ」をキーとパッドにまとめる形）は、「入力」の節の `InputActions` で行う

## 体積の火

`Engine::FireVolumeComponent`（`Engine/Scene/Components/FireVolumeComponent.h`）を置くと、GameObject の位置を底の真ん中にした 1.6 × 2.4 × 1.6 m の箱の中で、
火の流体を GPU で解いて描く（計算と描画は `Engine/Render/FireVolumePass`。値の決まりと Tests12 で試す関数は `Engine/Graphics/FireVolume/`）。1 フレームに描く火は 1 つ。

- 計算: 64 × 96 × 64 マスの 3D テクスチャ（速度、温度・燃料・煙、渦、圧力、発散。合わせて約 20 MB。火が初めて積まれたフレームの前に作るので、火の無いアプリは使わない）。
  1/60 秒の固定の刻みで、燃料を足す → 運ぶ → 燃やす → 浮力・渦の強調・風 → 圧力を解く（赤黒ガウス・ザイデル 20 回）→ 速度を直す、の順に進める（1 フレームに 2 刻みまで。
  停止の間と、火の箱が見えない間は進めない）。
- 燃料と障害物: `FireVolumeSettings::m_logs` に薪を「線分と半径」のカプセルで渡す（最大 10 本。位置は箱の角からの m）。燃料は薪の表の帯から、時間で昇る 3D のノイズの
  むらを掛けて出し（炎が舌に分かれて千切れる）、薪の中は流れも熱も 0 にする。薪が無ければ、箱の底の楕円から出す。
- 描画: 場面の深度をカメラからの距離に写し、半分の解像度で箱の中を 64 歩レイマーチして、温度から光る色（1,000〜5,000 K の黒体の色の表。CPU で 64 段を作る。明るさは熱の 1.5 乗に芯で伸びる分を掛け、芯は出口の曲線で白に飛ぶ）と、
  煙の吸収と煙が受ける光（空の明るさの色と炎の照り返し）を足す。深度を見た 4 点の混ぜで全解像度へ戻し、「光 + 後ろ × 透過」で場面の的へ混ぜる（ブルームは
  PostEffectPass がそのまま掛ける）。多重サンプル（MSAA）の場面では、AO を使えない GPU でも、火があるときは深度の解決の的を作る。
- 明かりと火の粉: 格子の熱を 4 フレームに 1 回、群ごとに足して読み戻し（`GetHeatStats`。合計と熱の中心。数フレーム遅れる）、Scene が点光源の強さと位置に使える。
  火の粉は 384 粒を GPU で、薪の表の近くの熱い所に生み、格子の速度に寄せて運び、速度の向きに伸ばした光る板で描く。
- 値: `FireVolumeSettings`（風、燃料の速さ、燃える速さ、浮力、渦、薪など）と `FireVolumeRenderSettings`（明るさ、光り始める温度、いちばん熱い色の温度、芯の伸び、歩数、煙の濃さと色と
  照り返し、火の粉の明るさと太さ）。Debug のインスペクターで、明るさ・温度の範囲・煙・火の粉の明るさと、温度か速度の断面（火の箱の中の板）を選べる。
- 重さ: 1280 × 720、MSAA 4x、Release、RTX の PC で、たき火に寄った絵の `FireVolumePass` の GPU の時間は中央値 1.9 ms、p95 2.5 ms（計算と描画を合わせて
  4 ms 以内の目安。LT12 の回帰テストの組 `fire`）。
- 見本: 撮影用の Scene の `DemoSakuraScene`（薪 9 本の寄せ掛けと、熱で揺れる明かり。炎は昼ほど明るくする）。
- 簡易にしているところ: 火の箱は動かせても回せない。2 つ目の火は描かない（Warn を 1 回）。計算の刻みは 1 フレームに 2 つまでで、それより遅いフレームの分は捨てるので、
  同じ場面でも走らせるたびに炎の形は少し違う。火の粉は薪の近くでだけ生まれる（薪の無い火では出ない）。進めた時間を float で持つので、数時間を超えて動かし続けると、
  燃料のむらの動きが粗くなる。火の箱がどの視点にも映らない間は計算が止まるので、熱から決める明かりも止まる。

## 濡れの仕組み

物や地形を、場所ごと・物ごとに濡らし、時間で乾かす（`Engine/Scene/WetnessSystem`、`Engine/Scene/Components/Wetness`・`WetnessVolume`。描くのは標準の Pbr・Lit・Toon・
MToon・地形のシェーダーと、`Engine/Render/WetnessFlowPass`・`GpuParticlePass`）。濡れた面は色が暗くなり（吸い込む材質ほど）、つやが出て、くぼみに水が溜まる。
流れを on にした物は、水が表面を伝って下へ流れ、筋と水滴の模様が出て、下の縁から滴が落ちる。

```cpp
// 物を濡らす（Wetness を付けた物と、その子孫の MeshRenderer が濡れる）
Engine::Wetness& wetness = object.AddComponent<Engine::Wetness>();
wetness.SetWetness(0.5f);          // 0〜1。既定は 0 で、雨と箱で上がり、乾ききる秒（既定 90 秒）で乾く
wetness.SetFlowEnabled(true);      // 頂点ごとの水と流れ（同じ GameObject の MeshRenderer の Mesh。筋と水滴と滴）

// 材質ごとの濡れの見え方（置かなければ「普通の物」の値）
Engine::MaterialWetnessResponse response;
response.m_porosity = 0.2f;        // 吸い込み（布・土・木は 1、肌と樹脂は 0.2〜0.3、金属とガラスは 0）
response.m_wetRoughness = 0.15f;   // 濡れ 1 のときの粗さの上限（小さいほどつやが鋭い）
material->SetWetnessResponse(response);
```

- つなぎ方（ほかの仕組みから濡れを動かす口。どれも Scene ごとの `Scene::GetWetness()`）:
  - 雨: `SetRainIntensity(0〜1)`。天気（`Scene::GetWeather()`。下の「天気」）か Game が毎フレームか変わったときに書く。雨の降る場所の列 `SetRainAreas` があれば、
    その円の中だけに降る（`GetRainIntensityAt`）。雨の当たる Wetness（`SetRainExposure` で当たり方）と地形が濡れ、
    `WetnessVolume` の雨よけの箱（`RainShelter`）の中は濡れない。
  - 水面: `AddWaterSurface([](const Engine::Vector3& point) -> std::optional<float> { ... })`。点の真上か真下の水面の高さ（ワールドの y）を返し、無ければ
    `std::nullopt`。川のように場所で高さが違う水は、点ごとの高さを返す。物の原点が水面より下なら浸かって濡れ、流れが on の物は水面より下の頂点が濡れ、
    地形は水辺が濡れる。外すときは返った鍵で `RemoveWaterSurface`。
  - しぶき: `AddWetnessAt(中心, 半径, 量)`。半径の中に原点がある Wetness を濡らし（負の量は乾かす）、流れが on の物は半径の中の頂点に足し、地形の濡れの絵にも足す。
  - 場所の箱: `Engine::WetnessVolume`（Transform の箱。`Wet` は毎秒の濡れ `SetWettingRate`、`RainShelter` は雨よけ）。
  - 粒の土台: `GpuParticlePass` は濡れの滴だけでなく、ほかの粒も乗れる形（`Engine::GpuParticleKind` に種類を足し、`GpuParticles.hlsli` の種類の値、
    `GpuParticleUpdateCS` の動き、`GpuParticleVS` / `GpuParticlePS` の形を同じコミットで直す）。粒を生むのは、ほかのパスの計算シェーダーが `EmitGpuParticle` で行う。
- 頂点の水と流れ: 流れが on の物ごとに、同じ位置の頂点をまとめ、三角形の辺の高い方から低い方へ水を渡す（ワールドの下へ。腕を上げれば流れも向きを変える）。
  筋と水滴の模様は休みの姿勢の位置で作るので、体が動いても肌から滑らない。下を向いた面で溢れた水は滴の粒になり、体の動きの速さを受け継いで落ち、
  場面の深度で面に当たると小さなしぶきになって、当たった所を濡らす（数フレーム遅れる）。
- 地形: 地形の全体の濡れ（`TerrainComponent::SetWetness`）に、場所ごとの濡れの絵が重なる（雨で全体が、しぶきと水辺で場所ごとに濡れ、乾く）。
- Debug: 「窓 > 分析 > 濡れ」で雨の強さのつまみと、Wetness・箱・水面の口・流れの物・粒の数を見られる。Game と Scene の窓の「表示」の「濡れ」で、画素の濡れを白黒で見る。
- 見本: DemoScene の B（PBR の見本）の、濡れの列（左から濡れ 0〜1 の球と、濡れ 1 の Lit と Toon の球）、材質の違う 5 つの球の列（布・木・石・金属・肌）、
  縦の円を回ってシャワーの箱を通る球（流れ on）、シャワーの中で手を振る人形（流れ on。筋と水滴と滴）。J の地形の見本の小川は、水面の口の見本。
- 重さ: 1280 × 720、MSAA 4x、Release で、DemoScene の B の見本（流れが on の物はシャワーの球と人形の 2 つ）の GPU の時間の中央値は、RTX の PC で `WetnessFlowPass` 0.04 ms・`GpuParticlePass` 0.07 ms、内蔵の Intel で 0.37 ms・0.22 ms（LT12 の回帰テストの組 `demo` に B の見本を出す差分を当てて測った）。流れの計算は物の頂点の数に比例するので、人形 1 体（数万頂点）ごとに、内蔵の GPU では 0.1〜0.2 ms ほどを見込む（推測）
- 簡易にしているところ: 物の濡れは原点の 1 点で決める（大きな物の半分だけが水に浸かる、は流れを on にしたときだけ頂点ごと）。流れは同じ GameObject の
  MeshRenderer の Mesh だけで、頂点モーフの差分は足さない。頂点の数は 1 物 2^20 まで。滴が当たるのは画面に映っている面だけで、画面の外へ落ちた滴は時間で消える。
  パストレースの視点では物の濡れの暗さとつやだけが写る（頂点の水・筋と水滴・くぼみの水・滴は写らない）。

## 天気

Scene ごとの天気の値（`Engine/Scene/WeatherSystem`。`Scene::GetWeather()`）。雨と雪の強さ、高さの霧、風、降る場所（雨雲の下など）を持つ。
雨は濡れの仕組み（`Scene::GetWetness()`）へ毎フレーム渡り、降る場所がある間は、その円の中の物と地形だけが濡れる。Scene を読み直すと晴れに戻る。

```cpp
Engine::WeatherSystem& weather = GetScene().GetWeather();
weather.SetRainIntensity(0.8f);                              // 0〜1（雪は SetSnowIntensity）
weather.SetWind(Engine::Vector3{ 1.0f, 0.0f, 0.5f }, 3.0f);  // xz の向きと強さ（m/秒）

// 雨雲の下にだけ降らせる（上から見た円。最大 16 個。外すときは RemoveArea、動かすときは SetArea）
Engine::WeatherArea area;
area.m_center = cloudPosition;   // y は使わない
area.m_radius = 30.0f;
area.m_edgeWidth = 5.0f;         // 縁で弱まる幅
area.m_intensity = 1.0f;         // 全体の雨の強さに掛ける
area.m_kind = Engine::WeatherAreaKind::Rain;
area.m_ceilingHeight = cloudBaseY; // 降り始める高さの上限（ワールドの y。既定は上限なし）
const Engine::WeatherAreaId id = weather.AddArea(area);
```

- 降る場所が 1 つも無ければ、どこにでも降る。雨の場所が 1 つでもあれば、雨はその円の中だけ（雪の場所は雪だけに効く）。点の強さは `GetIntensityAt(種類, 点)`。
- 降り始める高さの上限（`m_ceilingHeight`）: 雨と雪の粒を、これより下だけで生む（雲より上のカメラの周りに降らせない）。場所が重なると、高さごとに、それより上に上限がある場所のうち一番強い物で決める。
  粒だけに効き、濡れと `GetIntensityAt` は変わらない。カメラが上限より上でも、差が雨で 10 m、雪で 4 m までなら、上限より下に粒が出る。上限を下げたときは、もう生まれた粒が残る（最大 8.5 秒）。
  上限のすぐ下は少し薄い（1 フレーム 1/30 秒の測りで、すぐ下の 2 m の粒が、上限なしと比べて雨 83 %、雪 98 %）。
- 濡れとのつなぎ: 天気の雨の強さか雨の場所を一度でも書くと、`Scene::LateUpdate` の頭で、雨の強さと雨の場所の列（場所の強さ × 全体の雨の強さ）を
  `WetnessSystem::SetRainIntensity` と `SetRainAreas` へ渡す。書く前は、Game か Debug の窓「濡れ」が濡れの仕組みへ直に書いた雨の強さに触れない。
  場所がある間、`Wetness` は自分の位置の雨（`GetRainIntensityAt`）で濡れ、地形は 1 秒ごとに場所の円の枡を濡らす（縁は弱く。全体の雨の濡れは上がらない）。
- 風は、値だけを持つ（草木と雲の風は後の段）。

### 雨と雪の粒

- 天気の雨と雪の強さ（`SetRainIntensity`・`SetSnowIntensity`）と降る場所で、GPU の粒の土台（`GpuParticlePass`。濡れの仕組みの滴と同じ列。枠 16,384）に雨と雪が降る。
  生むのは `WeatherParticlePass`（計算シェーダー `WeatherEmitCS`。GpuParticlePass のすぐ前）。カメラの周りの箱（横 40 m、雨は高さ 30 m、雪は 10 m）の中に、
  1 秒あたり雨 6,000 × 強さ、雪 2,500 × 強さの候補を置き、その点の強さ（降る場所の円と縁）の割合だけ生む（1 フレーム 512 まで）。風（`SetWind`）で流れる。
- 雨は速さの向きに伸ばした薄い筋。場面の深度に当たると小さなしぶきに替わる（画面の中だけ。当たりは濡れに使わない。濡らすのは天気の雨の値）。雪は横に揺れながら落ち、
  面に当たると止まって 1.5 秒で消える。カメラから横に 24 m より離れた雨と雪は消す。カメラの 0.6〜2 m は薄くする（前をかすめる粒が大きな丸に見えないように）。
- 空きが 2,560 を切ったフレームは生まない（滴の枠を残し、土台の「いっぱい」の Warn を出さない）。霧は粒に掛けない。パストレースの視点には出ない。

### 雷

```cpp
GetScene().GetWeather().TriggerLightning(Engine::Vector3{ 40.0f, 0.0f, 90.0f }); // 地面の点（雷の途中で呼ぶと置き換える）
```

- 0.6 秒の明るさの曲線（光る → 落ちる → もう一度光る → 消える。強さは 0.5 + 0.5 × 雨の強さ）で、平行光源と環境光に青白い光を足し、地面の点の 40 m 上に
  点光源 1 つ（範囲 150 m）を足す。最初の 0.2 秒は、地面から 150 m 上までの稲妻の帯（`LightningPass`。折れ線 12 点、加算、ブルームで光る）を出す。
- 空から作る環境の光（IBL）の作り直しには入れない（一瞬なので）。雷の音は Game が鳴らす。

### 燃える火の光（野火）

```cpp
// 地形の上の野火など、燃えている点の列（ワールド）を渡す（変わったときに渡し直す。空なら消える）
Engine::FireLightComponent& fire = object.AddComponent<Engine::FireLightComponent>();
fire.SetBurningPoints(burningPoints);
fire.SetIntensity(2.0f);     // 点光源の強さは「強さ × √まとまりの点の数」
fire.SetEmberAmount(1.0f);   // 火の粉の多さ（0 で出さない）
```

- 点を 2 m の格子でまとめ、まとまりごとに、ちらつく橙の点光源（範囲 6 m、0.6 m 上。64 個まで）を置き、火の粉（GPU の粒の Ember。上へ舞って 1.5〜2.5 秒で消える。
  まとまり 32 個まで、毎秒 6 × 点の数（60 まで））を出す。体積の火（写真の火。熱の値から光を出す）とは別の、広い火の形。燃える点の列は保存しない。
- 見本: DemoScene の地形の見本（J）の斜面に、燃える点 30 個の野火（夜（K を 4 回）にすると見やすい）。

### 水しぶき（滝つぼと瀬）

```cpp
// 滝つぼ・瀬・岩に当たる流れなど、出どころの列を渡す（変わったときに渡し直す。出どころは保存しない）
Engine::WaterSpraySource source;
source.m_position = poolCenter;                          // 出す所（泡の輪はこの高さの水平な面に寝かせる）
source.m_velocity = Engine::Vector3{ 0.0f, 3.0f, 1.5f }; // しずくを飛ばす向きと速さ（m/秒）
source.m_dropletRate = 120.0f;                           // 層ごとの毎秒の数（しずく・密なしぶき・泡の輪・霧）
source.m_cloudRate = 60.0f;
source.m_foamRate = 4.0f;
source.m_mistRate = 3.0f;
source.m_intensity = flowStrength;                       // 0〜1（流れの速さと段差から Game が決める）
object.AddComponent<Engine::WaterSprayComponent>().SetSources(std::span(&source, 1));

// 線と奥行き（川幅いっぱいに出す）: 出す所を、真ん中 ± 線の半分の線の上と、± 奥行きの半分の帯から、粒ごとに一様に選ぶ（どちらも既定 0 で、今までの点）
Engine::WaterSpraySource line;
line.m_position = impactCenter;                          // 線の真ん中
line.m_halfLine = across * 1.5f;                         // 線の半分（m。向きも長さも Game が決める。斜めや傾いた線でもよい）
line.m_halfDepth = downstream * 0.5f;                    // 奥行きの半分（m。流れや水面の傾きに合わせて Game が向きを決める）
line.m_cloudRate = 20.0f * 3.0f;                         // 毎秒の数は出どころ全体の数（1 m あたりの数 × 線の長さを渡す）
line.m_cloudSizeScale = 0.5f;                            // 密なしぶきの板の大きさの倍率（既定 1。0.125〜255/64 に収め、1/64 刻み。近くから見る時に小さく）
```

- 4 つの層を、GPU の粒の土台（`GpuParticlePass`）に生む（生むのは `WeatherParticlePass`。出どころはカメラに近い 64 個まで。1 フレーム 384 まで）。
- 距離（r1）: 出す距離（欄）と近い順は、カメラから線への最短の距離で比べる（奥行きの分は数えない。点なら出す所までの距離）。長い線の端が近ければ、真ん中が遠くても出す。
  線か奥行きのある出どころは、境目（その Component の出す距離と、64 個から外れた中で一番近い出どころの距離の、近い方）の手前で、毎秒の数をなめらかに 0 まで
  減らす（幅は 8 m と境目の 1/4 の短い方。出す距離 60 m なら 52〜60 m）。点は今までどおり、境目で急に出入りする。
  64 個を超える時に、Game が近くの出どころを急に足すか消すと、境目も急に動く（Game は、どこに立っても出す距離の中が 64 個以内になるように選ぶとよい）。
- 線と奥行きの出し方: 粒ごとに、線の上と奥行きの中から一様に選んだ所に、点と同じ層ごとの散らばりを足す。点の出どころはこの乱数を使わないので、点の絵は変わらない。
  - しずく（種類 5。W の滝のしぶきと同じ）: 速さの向きに伸ばした板が、強い重さで落ちる（命 0.25〜0.35 秒）。
  - 密なしぶき（7）: 柔らかい板を、手続きの細胞の模様で削って消す（絵の並びの代わり。命 0.6〜1.0 秒）。
  - 泡の輪（8）: 水平に寝かせた板が広がって薄れる（命 1〜2 秒）。
  - 霧（6。W の滝の霧と同じ）: 大きく遅い板が、ゆっくり昇る（命 3.5〜4.5 秒）。
- 柔らかい縁: 霧・密なしぶき・泡の輪は、GPU の粒の 2 回目の描画で、色だけを置き、1 サンプルの場面の深度を読んで、面との距離の差で縁を消す（面より奥は消える。粒の側の距離は画素ごと）。縁の幅は 0.6 m。
  泡の輪だけは 0.1 m（水は深度を書かず、輪は川底との距離で薄まるため）。
  柔らかい縁の種類が最後に生まれてから 600 フレームの間だけ、2 回目の描画をする（天気と火の粉だけのときは増えない）。内蔵の GPU は柔らかい縁を使わず、
  1 回目に深度で比べて描く（Iris Xe で、W の滝 2 本の場面の粒が 0.3 → 1.55 ms になり、滝の粒の決まり 1.0 ms を超えたため）。
- 霧と密なしぶきの光: ふつうの照らしに、逆光で明るく抜ける前方散乱（前向きと後ろ向きの Henyey-Greenstein を混ぜた位相）を足す。内蔵の GPU は、霧の板の半径を 0.7 倍にする（W の問 c5-5）。
- 落差（`ComputeFallSprayScale(落差)`）: 高い所から落ちた水ほど、霧と白いしぶきを多く、高く飛ばす。高さの倍率 H = 落差 ÷ 0.5 m を 0.3〜4 に収め、
  1 m あたりの数に、霧は H、密なしぶきは H^0.75、しずくは H^0.5、泡の輪は H^0.25 を掛ける（細かい物ほど多く増える）。上へ飛ばす速さは、水面に着く速さ
  √(2 × 9.8 × 落差) の 0.7 倍を 1.5〜6 m/秒に収める。返った値を、使う側が毎秒の数（× 線の長さ）と飛ばす速さに入れて渡す（欄は増やさない）。
  水の量は今までどおり `m_intensity`（0〜1）で渡す。上限 4 は、重さを測って決める仮の値。
- 見本: DemoScene の地形の見本（J）の小川の滝つぼ。滝の幕が水面に当たる線（`GetWaterfallImpactCenter` と `GetWaterfallImpactHalfWidth`）に沿って、
  川幅いっぱいの線で出す（奥行きは落ちる向きに ± 0.5 m。毎秒の数は、落差 0.5 m の線 1 m あたり しずく 40・密なしぶき 20・泡の輪 1.5・霧 1 に、
  落差 0.9 m の掛ける値と線の長さを掛ける。霧は 1.8 倍、密なしぶきは約 1.55 倍。上へは約 2.9 m/秒）。

### 霧（高さの霧と霧の箱）

```cpp
// 高さの霧（場面の全体。基準の高さで濃さ、上へ行くほど薄い）
weather.SetFogDensity(0.02f);        // 1 m あたりの消える割合（0 で無し）
weather.SetFogBaseHeight(0.0f);      // この高さで SetFogDensity の濃さ
weather.SetFogHeightFalloff(0.2f);   // 1 m 上がるごとに exp(-0.2) 倍
weather.SetFogTint(Engine::Vector3{ 0.8f, 0.85f, 1.0f }); // 霧の色の掛け値（見た目の色）

// 置いた場所の霧（川霧、滝の周り、森の境）。Transform の箱 × 大きさの中に霧を置く
Engine::FogVolumeComponent& fog = object.AddComponent<Engine::FogVolumeComponent>();
fog.SetSize(Engine::Vector3{ 12.0f, 3.0f, 20.0f });
fog.SetDensity(0.12f);         // 箱の底での 1 m あたり
fog.SetEdgeSoftness(0.7f);     // 縁で薄くなる幅（箱の半分の大きさに比べて）
fog.SetHeightFalloff(0.8f);    // 箱の底から上へ薄くなる
```

- 描き方: 霞のパス（`AtmospherePass`。不透明の物の後、透明の物の前）の同じ全画面の三角形で、霞の後に掛ける（霞が off でも霧が on なら描く）。カメラから画素までの線に
  沿った解析の式（高さの霧の指数の積分と、線と箱の交わりの長さ）で、光の歩みはしない。空の画素は `SetFogMaxDistance`（既定 1,000 m）までの霧。透明の物
  （標準のシェーダー）も同じ式で自分で掛ける。
- 霧の色は、平行光源の色 × 0.25 + 環境光の色に、霧の色の掛け値を掛けた値（露出の前。夜は暗くなる）。霧の箱は、メインの視点でカメラに近い 16 個まで。
- 霧を掛けない物: 編集用の視点（Debug の Scene の窓）、粒（`ParticlePass`・`GpuParticlePass`）、パストレースの視点。箱の縁と高さの落ち方は、線と箱の交わりの
  真ん中の点で決める簡易の形（箱をかすめる線と、箱を長く通る線で、少し違って見えることがある）。
- 見本: DemoScene の地形の見本（J）の小川に沿って、霧の箱 3 つ（川霧）。

## パーティクル

粒（火花、煙など）は、Engine の標準の Component `Engine::ParticleEmitter`（`Engine/Scene/Components/ParticleEmitter.h`）で出す。粒は CPU で動かし、カメラを向く板（ビルボード）にして、Engine の `ParticlePass` が透明の物の後に描く。Debug と Release のどちらでも動く。動作確認の DemoScene では、回る親の立方体の上の奥に、加算の火花（`Sparks`）とアルファの煙（`Smoke`）を置いてある。

```cpp
// Scene の OnLoad の中
Engine::GameObject& sparks = CreateObject("Sparks");
sparks.GetTransform().SetLocalPosition(Engine::Vector3(0.0f, 1.0f, 2.0f));
Engine::ParticleEmitter& emitter = sparks.AddComponent<Engine::ParticleEmitter>();
emitter.SetEmissionRate(60.0f);                                 // 毎秒 60 個
emitter.SetLifetime(0.6f, 1.0f);                                // 寿命の幅（秒）
emitter.SetSpeed(2.0f, 3.0f);                                   // 速さの幅（m/s）
emitter.SetConeAngle(Engine::Math::ToRadians(20.0f));           // 局所の +Y の周りの円錐の半角
emitter.SetAcceleration(Engine::Vector3(0.0f, -9.8f, 0.0f));    // 重力
emitter.SetStartColor(Engine::Vector4(1.0f, 0.3f, 0.0f, 0.8f)); // 色は始めと終わりを線形に混ぜる
emitter.SetEndColor(Engine::Vector4(1.0f, 0.35f, 0.0f, 0.0f));
// 煙のように光らない粒は、アルファで混ぜる
// emitter.SetBlendMode(Engine::ParticleBlendMode::AlphaBlend);
```

| 値 | 意味（既定） |
|---|---|
| `SetEmissionRate` | 毎秒に出す数（20）。端数はためて次のフレームに出す。0 なら `Emit` の分だけ |
| `SetLifetime(min, max)` | 寿命の幅（1〜1.5 秒）。粒ごとに乱数で選ぶ |
| `SetSpeed(min, max)` | 出す速さの幅（1〜2 m/s） |
| `SetConeAngle` | 出す向きの円錐の半角（0.4 rad）。向きは GameObject の局所の +Y の周り。0 でまっすぐ、π で全部の向き |
| `SetSpawnRadius` | 出す所の球の半径（0）。中心は GameObject の位置 |
| `SetAcceleration` | 加速度（ワールドの向き。0） |
| `SetDamping` | 速度の減衰（0。Rigidbody と同じ式） |
| `SetStartSize` / `SetEndSize` | 板の 1 辺の長さの始めと終わり（0.2 → 0.2） |
| `SetStartColor` / `SetEndColor` | 色の始めと終わり（白 → 白の A 0）。RGB は 1 を超えてもよい |
| `SetBlendMode` | `Additive`（加算。既定）か `AlphaBlend`（アルファ） |
| `SetTexture` | 粒のテクスチャ（nullptr なら、中心から縁へ滑らかに薄くなる丸い粒） |
| `SetMaxParticles` | 同時に生きる粒の最大の数（1,000。1〜65,536）。着いたら、それ以上は出さない |
| `SetSeed` | 乱数の種（1）。同じ種と同じ deltaTime の列なら、同じ粒になる |
| `Play` / `Stop` / `Emit(n)` / `Clear` | 出し始める / 出すのをやめる（残りは寿命まで動く）/ n 個をすぐ出す / 全部消す |

- 粒はワールドの空間に置く: 出した後に GameObject を動かしても、出した粒はその場で動き続ける。粒を進めて出すのは LateUpdate（Update で動かした後の位置から出す）。GameObject か Component を無効にすると、粒は全部消える
- 混ぜ方: 加算は、粒の色 × A を後ろの色に足す（重なった所が明るくなる。順によらず同じ絵）。アルファは、乗算済みでないアルファで混ぜ、`ParticlePass` が粒をカメラから遠い順に並べて描く。出す物どうしも、出す物の位置でカメラから遠い順に描く
- 前後: 深度は比べて書かない。不透明の物の奥の粒は隠れる
- 1 フレームの数（FW12）: 粒ごとの頂点（32 バイト）は、毎フレーム、アップロードのリングの今の区画から 1 回で切り出す（`ParticlePass`。D3D11 版は 16,384 粒分の動的な頂点のバッファを回して使い、数の上限が無かった）。区画の残りは、終わりの 256 バイト（定数の 1 枠）を除いて数える（Debug で Scene の窓も描くフレームの Game の視点は、編集用の視点の分も除く。「Debug の画面」の節の「Scene の窓」。8c-2。粒の後のポストエフェクトは、区画の残りを数えずに定数を切り出し、切り出せないと場面が消えるので、粒で区画を使い切らない。粒とポストエフェクトの間の遮蔽（AO。7c-2）は、自分の 1 枠とポストエフェクトの 1 枠の 2 枠に足りなければ描かない）。1 フレームに描く粒は 16,384 粒（512 KiB）まで（前のパスが区画をあまり使わないフレームで、後の画面の 2D の四角とデバッグの線の分を残す）。それより多い分と、区画の残りに入らない分は、描く順の後ろ（カメラに近い出す物）から描かず、最初の 1 回だけ、どちらで切ったかを Warn で出す。粒の PSO は混ぜ方ごとに 2 つで、描く先の形式とサンプルの数ごと（場面の的。的を作れないときだけ出力。9e1a から）に、最初に粒を描くときに作る
- インスペクター（Debug 構成）: 「再生中」、「粒の数」、毎秒の数、寿命、速さ、円錐の角（度）、出す所の半径、加速度、減衰、大きさ、色（アルファも同じ欄）、混ぜ方の欄と、最大の数（出すだけ。インスペクターで増やすと、そのフレームの描く値の列が動くため。コードで変える）が出る。「コードとしてコピー」では、セッターの行（止めていれば `//` を付けた `Stop()`）が出る
- 簡易にしているところ: 透明の物（ガラスなど）の奥の粒も、透明の物の手前に描かれる（粒は透明の物を全部描いた後に描く）。粒の色は見た目の色で持ち、頂点シェーダーで線形に直して、線形の値で混ぜる（「色の扱い（線形の色と HDR）」の節）。場面はいつも場面の的（16 ビットの浮動小数）に描くので、1 を超えた分も残り、ブルームが on なら閾値（既定 1）を超えた分がにじむ。最後は 8 ビットの画面で 1 に切れる（出口の曲線が肩か S 字なら、1 へ近づくように縮める。「ポストエフェクト」の節）。どちらでも、明るい背景の上の加算の粒は白に近くなる。粒は影を落とさず、受けもしない（影の絵に描くのは不透明の物だけで、粒のシェーダーは影の絵を読まない）。色と大きさは始めと終わりの線形だけで、曲線、回転、伸びる板、ほかの出す形（箱、メッシュの面）、ローカルの空間、不透明の物との交わりを薄くすること（柔らかい粒）は無い。インスペクターの色の欄は 0〜1 なので、1 を超える色はコードで入れる。粒どうしの当たりと、ほかの物との当たりは無い

## サウンド

Windows に入っている XAudio2（XAudio2.9。Windows 10 から）で音を鳴らす。読める音は、WAV と、Windows の Media Foundation で解ける MP3・FLAC・M4A（AAC）・WMA（8g）。どちらも Windows の部品で、外部のライブラリは使わない。

- 読み方: `AssetManager::LoadSound("Sounds/Jump.wav")`（Scene と Component からは `GetServices().GetAssetManager()`、GameMain からは `GetAssetManager()`）。パスは Assets からの相対で、ほかの資産と同じく、使われている間は同じ `Engine::SoundClip` を返す。拡張子で読み手を分ける（`.wav` は WAV の読み手、`.mp3`・`.flac`・`.m4a`・`.wma` は Media Foundation。英字の大文字小文字は区別しない。ほかの拡張子は Error）。全部を解いてメモリに置く（1 分のステレオ 44.1 kHz 16 ビットで約 10 MB）。読めなければ Error を出して nullptr（nullptr のまま渡してよい。鳴らない）
- 読める WAV: PCM の 8、16、24、32 ビットと、32 ビットの浮動小数（WAVE_FORMAT_EXTENSIBLE で包んだ物も）。モノラルかステレオ。標本の周波数は 1,000〜200,000 Hz。ADPCM、xWMA、MP3 を包んだ WAV、3 チャンネル以上は読まない
- MP3・FLAC・M4A（AAC）・WMA（8g）: Windows の Media Foundation（`Engine::MediaFoundationDecoder`。`Engine/Platform/Audio/MediaFoundationDecoder.h`）が、ファイルのバイトを 16 ビットの PCM に解く。標本の周波数とチャンネルは元のまま（24 ビットの FLAC も 16 ビットになる。WAV は元のビットの数のまま）。モノラルかステレオ（3 チャンネル以上は Error。ステレオで書き出す）。OGG は読まない（Error。WAV か MP3 にする）。Media Foundation に回した後は、拡張子でなく、ファイルの中身で形式が決まる（`.mp3` の名前の FLAC も解ける）。解いた音が 2 GiB を超える曲（44.1 kHz のステレオで約 3 時間）は Error。マイクロソフトの文書にある形は MP3（MPEG-1 と MPEG-2 の Layer III）で、MPEG-2.5 の MP3 と FLAC は、文書に無いが、確かめた PC（Windows 11 Home 10.0.26300）で解けた。HE-AAC の M4A（解き始めてから、出る周波数やチャンネルが決まる形）は、形を読み直す道を入れたが、材料が無く確かめていない
- MP3 のループのつなぎ目: MP3 は、形式の決まりで、頭に遅れ（無音）が、終わりに詰め物が付き、Media Foundation はそれを切らない（そのままループすると、1 周ごとに 60〜74 ms の無音が入る）。エンジンは、MP3 の頭のタグ（Xing / Info と、その後ろの LAME の続き）に書かれた遅れと詰め物の数で、頭と終わりを切る（`Engine/Platform/Audio/Mp3GaplessInfo.h`）。LAME のタグを書くエンコーダー（LAME、Audacity、FFmpeg、Blender など）の MP3 は、タグの数が中身と合えば、元の音と同じ長さになり、つなぎ目に無音が入らない（確かめた範囲は、次の箇条）。切る前に、MP3 のフレームを数えた数がタグの数と同じかと、解いた長さがタグの数の式に合うかを確かめ、合わなければ、切らずに Warn を 1 回出す（途中で切れた、つないだ、書き換えたファイル）。タグの無い MP3（Windows のエンコーダーの物や、LAME で作って頭のタグを書かなかった物。配られている MP3 にもある）と、M4A、WMA は切らない（短い無音が入ることがある）。頭の ID3v2 の後ろにすぐ MP3 のフレームが無い MP3（頭に余分なバイトがある物）と、タグに MP3 のフレームの数が無い MP3（パイプに書き出した物など）も、タグを使えないので切らない（どれも Warn は出ない）。MP3 は音を削る形式なので、切っても、大きな波形がつなぎ目をまたぐと小さな段差が残ることがある。確実につなぎたいループは WAV か FLAC にする
- 切る決まりは、Windows 11 の MP3 のデコーダーの出し方（頭の 528 フレームを落とす。Info の印のタグのフレームは無音の 1 フレームとして解き、Xing の印の物は解かない）に合わせてある（マイクロソフトの文書には無い。別の版で出し方が違えば、長さが合わず、切らずに Warn になる）。確かめたのは、Blender 4.5（中は FFmpeg と libmp3lame）の書いた MP3（MPEG-1 / MPEG-2 / MPEG-2.5 × モノラル / ステレオの 10 個）と、それを書き換えた物（印を Xing にした物、フレームごとに大きさの違う並びにつないだ物）と、Audacity（中は LAME 3.100）で書き出した 2 分 31 秒のステレオ 44.1 kHz の MP3 が 2 個（192 kbps の CBR で印は Info の物と、VBR で印は Xing の物。手の確かめで使った手持ちの曲で、リポジトリには入れていない）。Audacity の 2 個は、頭で 1,729 フレーム（CBR。39 ms）と 577 フレーム（VBR。13 ms）、終わりでどちらも 47 フレームを切り、2 個とも、タグの数どおりの 6,681,600 フレーム（元にした MP3 の 5,800 フレーム × 1,152 と同じ長さ）になった（切った所は完全な無音で、元にした MP3 を解いた音と重ねた位置も 2 個で同じ。Warn は出ない）。元にした曲は、LAME 3.100 で作られて頭のタグの無い MP3（256 kbps の CBR）で、切らずにそのまま鳴る（Warn は出ない）。LAME のコマンド（`lame`）で書いた MP3 と、CRC の付いたフレームの MP3 は、確かめていない（決まりが当たらなければ、切らずに Warn になる）
- Media Foundation の無い PC（Windows の N エディションで Media Feature Pack を入れていない物など）: アプリは起動し、WAV は鳴る。MP3 などを読もうとしたときに Error（Media Feature Pack を入れるか、WAV にする）を出して nullptr を返す。exe は Media Foundation の DLL を import せず、`MediaFoundationDecoder` が起動のときに System32 から読んで関数を引く（配る台本が、exe が Media Foundation の DLL を import していたら止める。「配る（Tools/Package）」の節）。本物の N エディションでは確かめていない（DLL の名前を、無い名前に書き換えたビルドで、まねをして確かめた）
- 読めないとき（壊して確かめた。どれもアプリは続き、その音だけが鳴らない。同期の `LoadSound` と裏の前読みで、同じ文が出る）: ファイルが無い（`failed: sound file not found (Sounds/DemoBgm.mp3, <フルパス>).`）。読めない拡張子（`failed: unsupported sound file type (Sounds/DemoBgm.ogg); a sound must be .wav, .mp3, .flac, .m4a or .wma (convert OGG to one of them).`）。Media Foundation が解けない中身（文字のファイルなど。`failed: cannot decode the sound (Sounds/DemoBgm.mp3) with Media Foundation (MFCreateSourceReaderFromByteStream, hr=0xC00D36C4); the file may be broken or in an unsupported format, or its codec may be missing (Windows N editions: install the Media Feature Pack).`）。3 チャンネル以上（`… 6 channels are not supported (only mono and stereo can be read; export the sound in stereo).`）。Media Foundation の無い PC（DLL の名前を書き換えたまね。`… because Media Foundation is not available (LoadLibraryExW(<DLL の名前>) failed with error 126); install the Media Feature Pack (Windows N editions) or convert the file to WAV.`）。途中で切れた MP3 は、短く鳴って Warn（`the MP3 (Sounds/DemoBgm.mp3) was not trimmed: it has 13 MP3 frames but its LAME tag says 309; a looped sound may have a short gap (the file may be truncated or edited).`）
- メモリと時間: 全部を解いてメモリに置く（ファイルから少しずつは読まない）。3 分のステレオ 44.1 kHz の MP3 で約 32 MB、解くのに約 0.4〜0.5 秒で、同期の `LoadSound` はその間、主のスレッドを止める。長い曲は、裏の前読み（`RequestPreload`。「裏の読み込みとシーンの切り替え」の節）で読む。起動のときに Media Foundation を始めるのに約 3〜10 ms。プロセスで最初の Media Foundation の解きは、コーデックを読む分、約 30〜60 ms 余分に掛かる（小さな材料の MP3 で 37〜71 ms、2 回目からは約 10 ms）。見本の DemoScene の起動（Release の OnLoad）は、BGM が WAV だった時と差が見えない（どちらも約 200 ms。1 回ずつの値）
- 音の土台: `Engine::AudioSystem`（`Engine/Platform/Audio/AudioSystem.h`）。Application が持ち、Scene と Component からは `GetServices().GetAudioSystem()`、GameMain からは `GetAudioSystem()`（`Engine::Application`）で取る
- 音量: 主の音量（`SetMasterVolume`）と、バス（`Engine::AudioBus::Music`（BGM）と `Effects`（効果音））ごとの音量（`SetBusVolume`）。どれも 0〜1 の倍率で、鳴らす音の音量 × バスの音量 × 主の音量 になる。Debug 構成の「編集 > プロジェクトの設定」の「音」で直せる（終了のときに `settings.json` に残り、次の起動で当たる。「セーブとロード」の節）
- GameObject の無い効果音（UI の音など）: `GetAudioSystem().PlayOneShot(clip)`（バス、音量、高さを選べる）。止める口は無く、鳴り終わると声を使い回す（Debug の □（停止）では、鳴っている使い切りの声を全部止める。8c-2b）。同時に 32 まで（超えると一番古い音を止める）
- 1 つの音を持って鳴らし続ける（シーンをまたぐ BGM など）: `Engine::AudioPlayback`（`Engine/Platform/Audio/AudioPlayback.h`）を Game のサービスが持つ。`Initialize(audioSystem, clip, Engine::AudioBus::Music)`、`SetLooping(true)`、`Play()`。`Stop`、`Pause`、`Resume`、`IsPlaying`、`SetVolume`（0〜1）、`SetPitch`（0.25〜4）もある。`IGame::OnFinalize` までに手放す（残っていると、終わるときに Warn が出る）

```cpp
// GameMain が持つ BGM（Scene を切り替えても鳴り続ける）
m_bgm.Initialize(application.GetAudioSystem(), application.GetAssetManager().LoadSound("Sounds/Title.wav"), Engine::AudioBus::Music);
m_bgm.SetLooping(true);
m_bgm.Play();
// GameMain::OnFinalize で m_bgm.Reset();
```

- 止める、一時停止、鳴っている音の鳴らし直し、鳴っている音の破棄（`AudioSource` を無効にする、破棄する、Scene を下ろすときも）は、音量を 0 に下げてから 30 ms 後（`AudioSystem::kFadeTime`）に行う。波形が途中で切れて、ぷつっと鳴らないようにするため。鳴らし直しの音は、その分だけ遅れて鳴る
- 時間の倍率（`Time::SetTimeScale`）では、音は止まらず、遅くならない（止めるなら `Pause`）。窓が後ろに回っても鳴り続ける
- 音の機器が無い PC では、起動のときに Warn を 1 回出し、音を鳴らさずに動く（鳴らす口は何もしない）。鳴らしている途中で機器が抜けたとき（イヤホンを抜くなど）は、Error を 1 回出して鳴らなくなる（作り直さない。起動し直す）
- ライブラリ（`xaudio2.lib`、Media Foundation の GUID の `mfuuid.lib`、メモリの上の流れを作る `shlwapi.lib`）は、使う .cpp の `#pragma comment(lib, ...)` でリンクする（`.vcxproj` には書かない）。Media Foundation の DLL（`mfplat.dll`、`mfreadwrite.dll`）のライブラリはリンクしない（上の「Media Foundation の無い PC」）

### AudioSource と AudioListener

音を鳴らす Component と、3D の音を聞く位置の Component（`Engine/Scene/Components/AudioSource.h`、`AudioListener.h`）。GameObject に付けて鳴らす。

```cpp
// Scene の OnLoad の中
Engine::AssetManager& assets = GetServices().GetAssetManager();
camera.AddComponent<Engine::AudioListener>();                 // 聞き手（MainCamera に 1 つ）

Engine::AudioSource& bgm = CreateObject("BgmPlayer").AddComponent<Engine::AudioSource>();
bgm.SetClip(assets.LoadSound("Sounds/Stage.wav"));           // SetClip と SetBus は AddComponent の後に呼ぶ
bgm.SetBus(Engine::AudioBus::Music);
bgm.SetLooping(true);
bgm.SetPlayOnStart(true);                                     // OnLoad の後の最初のフレームの OnStart で鳴り始める

Engine::AudioSource& engine = car.AddComponent<Engine::AudioSource>();
engine.SetClip(assets.LoadSound("Sounds/Engine.wav"));       // 3D の音はモノラルの WAV にすると、左右がはっきり分かる
engine.SetSpatial(true);                                      // 自分の位置から鳴る（聞き手からの左右と距離で変わる）
engine.SetDistanceRange(1.0f, 30.0f);                         // 1 m までは減らず、そこから 1/距離 で減り、30 m で聞こえなくなる
engine.SetLooping(true);
engine.Play();
// 足音などは、同じ AudioSource から重ねて鳴らす: engine.PlayOneShot(assets.LoadSound("Sounds/Step.wav"), 0.5f);
```

- 口: `Play`（頭から）、`Stop`、`Pause`、`Resume`、`IsPlaying`、`SetVolume`（0〜1）、`SetPitch`（0.25〜4）、`SetLooping`、`SetPlayOnStart`、`SetBus`、`SetSpatial`、`SetDistanceRange`、`PlayOneShot`
- 有効と無効: 無効にする（`SetEnabled(false)`、`GameObject::SetActive(false)`）と止まり、有効に戻すと、`SetPlayOnStart(true)` なら頭から鳴り直す。破棄（Scene を下ろすときも）で止まる
- ループ: `SetLooping(true)` は次の `Play` から効く。鳴っている間に `false` にすると、今の回の終わりで止まる
- 3D: 左右の振りと距離の減りだけ（ドップラーと、音の向きと、壁で遮ることは無い）。ステレオの音も 3D にできる（2 つのチャンネルを出どころに重ねる）。`AudioListener` が無いフレームは、3D の音を 3D にせずに鳴らす（Warn を 1 回）。2 つ以上あると Warn を 1 回出し、後に動いた物を使う
- 動作確認の DemoScene: BgmPlayer が和音の BGM をループで鳴らし、親の周りを回る子の立方体が 3D のうなりを鳴らす（カメラの左右を回るように聞こえる）。Space で短い効果音を鳴らす（音は自作。`Assets/README.md`）
- インスペクター（Debug 構成）: `AudioSource` の見出しに、音の名前と長さ、再生中（on で鳴らし、off で止める）、音量、高さ、ループ、OnStart で鳴らす、バス、3D、近い距離、遠い距離。「コードとしてコピー」で、`SetBus` から `SetDistanceRange` までの行と、音のパスのコメントが出る

## セーブとロード（JSON、設定ファイル、利用者のフォルダ）

8 の段の 8b で入れた、設定とセーブを書く・読む形（規範は FW12-SAV-001、002）。自分の書式は JSON（`Engine/Utility/Json.h`。自作）にし、中身の包み（`format` と `version` の項目）で「何のファイルか」と「どの版か」を表す。拡張子は `.json`（独自の拡張子は付けない。編集ソフトの色分けが効き、Python や Blender と行き来できる）。

- 置き場所（利用者のフォルダ）: `%LOCALAPPDATA%\<ゲームの名前>\`（このリポジトリでは `%LOCALAPPDATA%\DirectX12_Framework\`。名前は `Source/Game/GameVersion.h` の `kGameName`（8i。「配る（Tools/Package）」の節）。`ApplicationSettings::m_userDataDirectory`。`Source/Main.cpp` が決める）。配った物を書けない所（Program Files など）に置いても動き、利用者ごとに分かれる。`%LOCALAPPDATA%` を引けなければ、実行ファイルの隣の `UserData\`。環境変数 `FW12_USER_DATA_DIR` があれば、そのフォルダにする（Release でも効く。手元の道具（LT12 の `app_log.py` と `snap_shot.sh`）が空の一時のフォルダを渡し、手元の設定を読まず、書かないようにする）。Debug 構成では、メニューの帯の「ファイル > 利用者のフォルダを開く」でエクスプローラーが開く
- ファイルの形: `{ "format": <形式の名前>, "version": <整数>, "data": <中身> }`（2 文字の字下げ、UTF-8、BOM なし、LF）。読むときは format を確かめ（違えば Error で読まない）、version は、その形式を持つ側（Game のセーブは Game）が見て読み替える（SaveStore は移さない）。項目は足す方向にだけ変え、無い項目は既定の値にする
- 書き方と読み方（`Engine::SaveStore`。`Engine/Platform/SaveStore.h`。Scene と Component からは `GetServices().GetSaveStore()`、GameMain からは `GetSaveStore()`（`Engine::Application`））:

```cpp
// 書く（<利用者のフォルダ>/save_0.json。前の物は save_0.json.bak に残る。書けたら Info、書けなければ Error のログ）
Engine::JsonValue data = Engine::JsonValue::MakeObject();
data.Set("stage", m_stage).Set("player_name", m_playerName);
data.Set("items", Engine::JsonValue::MakeArray().Add("key").Add("lamp"));
if (!GetServices().GetSaveStore().TrySave("save_0", "my_game_save", 1, std::move(data))) {
    // 書けなかった（理由は SaveStore が Error のログに出してある）。画面に「保存できませんでした」を出すなど
}

// 読む（無ければ std::nullopt。壊れていれば Error を出して .bak を読み、Warn を出す）
if (std::optional<Engine::SaveDocument> save = GetServices().GetSaveStore().TryLoad("save_0", "my_game_save")) {
    if (save->m_version == 1) {                                   // 版の読み替えは Game の仕事
        m_stage = save->m_data.GetMemberInt("stage", 1);          // 無い項目と型の違う項目は、既定の値（ここでは 1）
        m_playerName = std::string(save->m_data.GetMemberString("player_name", "Player"));
    }
}
```

- 読む口の名前: 値を返す口は `Get`（`GetBool`、`GetInt`、鍵で引く `GetMemberInt` など。型が違えば既定の値を返して止まらない）、無ければ nullptr を返す口は `Find`（`Find(key)`、`FindArray`、`FindObject`）と `At(index)`。返す文字列（`std::string_view`）とポインタは、その値が生きている間だけ使える（取っておくなら `std::string` に写す）
- name と format: 1〜64 文字の ASCII の英数字と `_` だけ（パスの区切り、`.`、空白と、Windows の予約名（con、nul、com1 など）は使えない）。スロットは `save_0`、`save_1` のように name で分け、形式の名前（format）は同じにする。ほかに `HasFile(name)`、`TryDelete(name)`（`.json`、`.bak`、`.broken` を消す）。主のスレッドからだけ使う
- 大きなセーブを主のスレッドの外で書く（`Engine/Platform/SavePlan.h`。Game00 の 0.1.1 の頼み）: `TrySave` を 3 つに分けた口。`TryPrepareSave(name, format, version, data)`（主。確かめて、書き先と退かし先（`.bak` か `.broken`）を決め、包みを作った `SavePlan` を返す）→ `WriteSavePlan(plan)`（どのスレッドでもよい自由な関数。Pretty の文字にして原子的に書き、結果を `SaveWriteResult` の値で返す。ログを出さず `SaveStore` に触れない）→ `FinishSave(plan, result)`（主。ログを出し、書けたら読めなかった本体の印を外す）。同じ name の支度は `FinishSave` まで 1 つだけ（2 つ目の `TryPrepareSave` と `TrySave` は Warn を出して断る）。支度は、書けても書けなくても必ず `FinishSave` に渡す。アプリを閉じる前に、呼んだ側が働き手を待って `FinishSave` まで済ませる（Engine は働き手を持たない）。書いている途中に同じ name を `TryLoad` すると、前の本体か新しい本体のどちらかを読む。`TrySave` は、この 3 つを主のスレッドでそのまま呼ぶ

```cpp
// 主: 支度（中身は値で渡す）
std::optional<Engine::SavePlan> plan = saveStore.TryPrepareSave("save_0", "my_game_save", 1, std::move(data));
// 働き手: 文字にして書く（plan は shared_ptr などで働き手に渡し、結果を値で返してもらう）
const Engine::SaveWriteResult result = Engine::WriteSavePlan(*plan);
// 主: 終える（書けなければ Error。印は残る）
const bool isSaved = saveStore.FinishSave(*plan, result);
```
- 原子的な書き: 一時ファイル（`<name>.json.tmp`）に書いてディスクに書き切ってから、1 回の名前替え（`MoveFileExW`）で本体と置き換える（`Engine/Utility/FileWrite.h` の `TryWriteFileAtomically`）。途中で落ちても前のファイルが残る（同じボリュームの NTFS で）。置き換える前に、前の物を `.bak` に残す（`.bak` も一時ファイルに写して書き切ってから置き換えるので、途中で壊れない）。`std::ofstream` などで直に書かない（FW12-SAV-001）
- 壊れたとき: 本体が壊れていれば（手で直して壊した、外から途中で切られた、16 MiB を超える）、`TryLoad` が Error を出して `.bak` を読み、Warn を出す。読めなかった本体は、次の保存で `<name>.json.broken` に退く（`.bak` の良い物は潰さず、壊れた物も消さない）。形式（format）の違う本体は、`.bak` を見ずに Error で読まない（別の物を写した事故なので）。本体だけを消すと「無い」として扱う（`.bak` は見ない。手で既定に戻す使い方のため）
- JSON（`Engine::JsonValue`、`Engine::TryParseJson`、`Engine::WriteJson`）: null、bool、数（double）、文字列（UTF-8）、配列、オブジェクト（書いた順を保つ）。書く口（`Add`、`Set`）は、型が違えばアサートする。bool はちょうど bool だけを受け（列挙やポインタは、黙って true にならずにコンパイルの誤りになる。`static_cast<bool>` で渡す）、文字（`'a'`）は数にしない。注釈と末尾のコンマは書けない（読むと誤り）。数は double なので、2^53 を超える整数（ID など）は文字列で持つ。NaN と無限大は書けない（アサートして null）。誤りは行と列（列は UTF-8 のバイト）と理由で返る（`DescribeJsonParseError` が「line 3, column 14: unexpected character ','」の形にする）。深さは 64 まで。頭の BOM は読み飛ばす。重なった鍵は後の物で置き換える
- Engine の設定ファイル `settings.json`（format `engine_settings`、version 1。`Engine/Core/EngineSettings.h`）: 窓のクライアント領域の幅と高さ、全画面と最大化（8d。起動のときに窓の形として当てる）、VSync、場面の的の MSAA のサンプルの数（`graphics.msaa`。1・2・4・8。既定 4。9aa）、LOD の品質の偏り（`graphics.lodBias`。0.1〜4。既定 1。小さいほど早く粗い段になる。LodGroup の画面の大きさに掛ける。Debug の窓の「描画」のつまみ。DOD-2a の ③）、入力の遅れを抑える DXGI のフレーム待機（`graphics.frameLatencyWaitable`。既定 false。次の起動から効く）と、その最大の先行フレーム数（`graphics.maxFrameLatency`。1〜3。既定 1。範囲の外は収めて Warn。Backlog 14。「描画の確かめの道具」の節の「フレームの流れの窓（Debug）」）、後処理を Render Graph の道で描くか（`graphics.renderGraph`。既定 false。Backlog 16。「描画の確かめの道具」の節の「Render Graph の窓（Debug）」）、物の表を GPU Upload Heap に置くか（`graphics.gpuUploadHeap`。既定 false。次の起動から効く。GPU と OS が対応していなければ使わない。Backlog 15。「描画の確かめの道具」の節の「VRAM の窓（Debug）」）、VSync のときに画面の書き換えの何回に 1 回出すか（`graphics.presentInterval`。0 が自動、1 が毎回、2 が 2 回に 1 回。既定 0。範囲の外は自動にして Warn。節「フレームの速さをそろえる」）、主と BGM と効果音の音量、デバッグ表示の言語、Debug のプロジェクトの窓の既定のエディター（`debug.codeEditor`。レーン J）。起動のとき、窓を作る前に読んで当てる。無ければ `ApplicationSettings` の値で 1 回書く（`Source/Main.cpp` の窓の大きさと言語は、settings.json が無いとき（初回）の既定にすぎない。2 回目からは settings.json の値で起動する。全画面の既定は、ゲームが `Source/Game/GameVersion.h` の `kIsFullscreenByDefault` で決める（9z。このリポジトリは false。settings.json が無いときと、全画面の項目が無いときだけ使い、`FW12_USER_DATA_DIR` がある起動と回帰テストでは使わない。定数が無いとビルドが止まる））。壊れていれば Error を出して `settings.json.bak` を読み（Warn）、`.bak` も読めないか、形式か版が違えば `ApplicationSettings` の値で起動する（どれも上書きせず、読めなかった本体は次の保存で `settings.json.broken` に退く）。範囲の外の値は収めて Warn（窓は 320〜16384、音量は 0〜1、MSAA は 1・2・4・8（16 は 8、3 は 2））。書くのは `Application::SaveSettings()`（窓の大きさは、ふつうの大きさ（最大化・全画面・最小化でないとき）の最後の大きさ。最大化していたか（全画面の間は入る前の形）、全画面、VSync、今の MSAA の数、音量、言語を集めて書く（8d）。いつ書くかは Game が決め、見本の GameMain は終了のとき（`OnFinalize`）に呼び、Debug 構成ではメニューの帯の「ファイル > 設定を保存」でも書く（書く前に `IGame::OnBeforeSaveSettings` を呼ぶ。GameMain は撮影用の Scene が変えた描画の設定を戻す）） `graphics.meshShaderPath`（DOD-2 の ⑩）は、不透明の物をメッシュシェーダーの道（増幅シェーダーが塊を視錐台と法線の錐と、遮蔽のカリングが入っていれば 2 段の Hi-Z（前のフレームの山で 1 段目、今の山で 2 段目。⑪）で選んでから、メッシュシェーダーで描く）で描くか（影の絵の物も、増幅シェーダーが塊を影の枠の箱で選んで描く。⑩b。地形の塊と LOD の段の替わり目の物も載る。⑩c。スキンと頂点モーフの物は頂点シェーダーの道のまま。`"auto"`・`"on"`・`"off"`。`auto` は、既定を決めるまで `off` と同じ（⑪ の測りの後にユーザーが決める）。知らない文字は `auto` にして Warn。メッシュシェーダーの無い GPU では、どれでも頂点シェーダーの道。Debug のプロファイラーの窓の「メッシュシェーダーの道」で変えられ、終了時と保存で残る。載るのは標準の Lit・Toon・Unlit・Pbr・MToon・Terrain の、スキン・頂点モーフの無い物）。

```json
{
  "format": "engine_settings",
  "version": 1,
  "data": {
    "window": {
      "width": 1280,
      "height": 720,
      "fullscreen": false,
      "maximized": false
    },
    "vsync": true,
    "graphics": {
      "msaa": 4,
      "lodBias": 1,
      "frameLatencyWaitable": false,
      "maxFrameLatency": 1,
      "gpuUploadHeap": false,
      "renderGraph": false,
      "presentInterval": 0,
      "meshShaderPath": "auto"
    },
    "audio": {
      "master": 1,
      "music": 1,
      "effects": 1
    },
    "debug": {
      "language": "japanese",
      "codeEditor": "auto"
    }
  }
}
```

- 動作確認の DemoScene: F6 で、積む箱 3 つの位置と回転と、経過時間を `demo_save.json` に書き（出力の窓に `Saved 'demo_save'` の行）、F7 で読み戻す（Release でも効く。`DemoScene.cpp` の `SaveDemoState` と `LoadDemoState`。Vector3 と Quaternion は数の配列にする。読む値は、位置の各成分を 1e6 までに収める。8c-2b から MainCamera は書かず、前のセーブの `camera` も読まない）
- 読めないとき・書けないときの文（壊して確かめた本物の文。LT12 の `tests/scripts/break08b.py`。行の頭の関数の名前と、利用者のフォルダのパスは略す）:
  - `settings.json` が壊れていて `.bak` も無い（`{` だけ）: `[Error] failed: the save file could not be parsed (line 1, column 2: unexpected end of text): ...\settings.json` と `[Error] failed: the save 'settings' is broken and the backup could not be loaded either: ...\settings.json.bak` が出て、既定の値で起動する。終えると `[Warn] The unreadable save file 'settings' is kept as ...\settings.json.broken (the backup .bak is not overwritten).` が出て、`settings.json` は今の値で書き直される
  - `settings.json` が壊れていて、良い `.bak` がある: 読めない Error の後に `[Warn] Loaded the backup of the save 'settings' because the save file is broken: ...\settings.json.bak` が出て、`.bak` の値で起動する。終えると壊れた物は `settings.json.broken` に退き、`.bak` は潰れない
  - 途中で切れた `demo_save.json` で F7: `[Error] failed: the save file could not be parsed (line 11, column 14: the string is not closed): ...\demo_save.json` の後に `.bak` を読む Warn が出て、前の保存に戻る
  - 範囲の外の値（窓 10 × 10、音量 5.0）: `[Warn] settings: window.width 10 is out of range (320 to 16384) and is clamped to 320.`（height も同じ形）と `[Warn] settings: audio.master 5 is out of range (0 to 1) and is clamped to 1.`
  - name に `../x` を渡す: `[Error] failed: the name '../x' or the format 'demo_save' is invalid (1 to 64 ASCII letters, digits and '_' only, and not a reserved name).` が出て、ファイルは書かれない
  - 利用者のフォルダが書けない所（`C:\Windows\System32\` の下）: 起動のときの既定の書き、F6、終了のときの書きのそれぞれで `[Error] failed: the save 'settings' could not be written (could not create the parent directory (error 5)): ...\settings.json`（F6 は `'demo_save'`）が出て、アプリは続く
- しないこと: Scene の配置の書き出し（Component の値を読み書きする仕組みが要る。後の候補）、暗号化と改ざんの検出、少しずつ書く・読む、版の自動の移し、同じファイルを同時に書くほかのプロセスとの順番（後に置き換えた方が残る）

## ログのファイル（log.txt）

配った物の不具合を、利用者から送ってもらえるように、Debug と Release のどちらでも、利用者のフォルダ（「セーブとロード」の節の `m_userDataDirectory`）に `log.txt` を書く（9 の段の 9e4b。`Engine::Logger::OpenFile` / `CloseFile`。`Application` が初期化の頭で開き、終わりの最後で閉じる。規範 FW12-DBG-005）。前の回の物は `log.old.txt` に置き換えて 1 世代だけ残す。

- 書く物: 頭の行（ゲームの名前と版、構成、始めた時刻）、起動のときの機器の情報（OS の版、CPU の名前と論理の数、メモリ、画面の数と大きさ・リフレッシュレート・拡大率、使うアダプターの名前・ベンダーとデバイスの番号・専用と共有のビデオメモリ・ドライバーの版、機能レベルとシェーダーモデル、使わなかったアダプター、レイとメッシュシェーダーの段、VSync を切ったときのティアリングの対応、DPI、エンジンの設定）と、Warn と Error の行。Info は書かない（Game も、ファイルに残したい Info は `ENGINE_LOG_INFO_TO_FILE(文)` で書ける。毎フレームや操作ごとの Info には使わない）
- 行の形: `HH:MM:SS.mmm [Warn] 発生元: 文`（時刻は地方時。UTF-8、BOM なし、CRLF）。開く前（`Application::Initialize` の頭より前）の Warn と Error は、64 行まで溜めて、開いたときに書く
- 利用者の名前: 文の中のホームのフォルダ（`%USERPROFILE%`。`C:\Users\<名前>`）のパスは `%USERPROFILE%` の字に置き換える（`\` と `/`、英字の大小を問わない。直後がフォルダの名前の続きなら置き換えない（ホームが `C:\Users\Al` のときの `C:\Users\Alice`））。ホームの外のパス（ほかのドライブ、8.3 の短い名前）は置き換えないので、ログの文に、ホームの外の利用者の名前の入ったパスを書かない。PC の名前やシリアル番号は書かない。落ちたときの行のモジュールも、ファイルの名前だけ
- 大きさ: 1 MiB で止め、止めた後の行の数を、閉じるときに 1 行で書く（上限に着いた後は、短い行も書かない。`LogFileSettings::m_maxBytes`。`Application` は既定の値で開くので、今は Game から変える口は無い）
- 落ちたとき: 扱われない例外（スタックの溢れも。主とワーカーのスレッドに 32 KiB のスタックの保証を置く）、`std::terminate`（主とワーカーのスレッド）、純粋仮想関数の呼び出し、C ランタイムの不正な引数は、`Platform/CrashLog` が `[Error] Engine::CrashLog: crashed (exception 0xC0000005 at DirectX12_Framework.exe+0x108C6B). The process ends.`（`std::terminate` などは `terminated (std::terminate was called). The process ends.`）の形の 1 行を書く（ヒープを使わず、ログの鍵は試しに取るだけ。モジュール + ずれは、配った exe と同じビルドの PDB で行が引ける。モジュールが分からない所は番地のまま書く）。fail-fast で終わる物（/GS の検査、ヒープの壊れ、`abort` や `__fastfail` を直に呼ぶ物）は、残らない。デバッガーの下では、デバッガーが先に止める
- 開けないとき（書けないフォルダ、ほかの起動中の物が掴んでいる）: Warn を 1 回出して、ファイルなしで続ける（ゲームは止めない）
- 書く口は `Utility/FileWrite` の `AppendOnlyFile`（開く・足す・閉じる）と `TryMoveFileReplacing`（前の回の置き換え）。JSON の包みと原子的な置き換え（FW12-SAV-001）は使わない（足していくだけの文の記録）
- 見方: Debug 構成ではメニューの帯の「ファイル > 利用者のフォルダを開く」で、利用者のフォルダが開く。LT12 の `app_log.py` は利用者のフォルダを `tests/logs/userdata/<ログの名前>/` にするので、そこの `log.txt` に残る
- 確かめ: Tests12 の組 logger-file（前の回の控えへの名前替え、上限と書かなかった行の数（上限の後の短い行も書かない）、ホームのフォルダの置き換え（境目を含む）、開く前の溜め、Info を書かず頭の行を書く、CRLF と UTF-8）と system-info（OS・CPU・メモリ・画面の行の形と、集めた値が埋まること）。落ちたときの行は、LT12 の `tests/scripts/break09e4b.sh`（Release を 120 回目の Update で落とし、`log.txt` に落ちた行が 1 つあり、利用者の名前が無いことを見る）

## 全画面と DPI

8 の段の 8d。Debug と Release のどちらにもある（「編集 > プロジェクトの設定」の「画面」だけは Debug）。

- 全画面: 枠なしの最大化（窓の形から枠の印を外し、窓のある画面の矩形いっぱいにする。`Application::SetFullscreen(bool)` / `IsFullscreen()`。中身は `Engine::Window::SetFullscreen`）。DXGI の排他の全画面（画面のモードの切り替え）は使わないので、切り替えで画面が暗転せず、Alt+Tab でも落ちない。戻すと、入る前の窓の形と位置（最大化していたかも）に戻る。重なりの順は変えず、前面にも出さない（最大化に戻すときは、Windows の最大化なので前に出ることがある）。全画面の間は最大化の印を外し、戻すときに Windows に最大化させる（作業領域の大きさになる）。全画面の間に別の画面へ移したとき（拡大率が違っても同じでも）と、画面の解像度が変わったときは、その画面いっぱいに埋め直す。拡大率の違う画面から戻すときは、入る前の位置と大きさに戻す
- キー: F11（Game の操作 `ToggleFullscreen`。組 System。`GameMain::OnUpdate`）と Alt+Enter（Engine の `Window` がメッセージの一番先で受けて、全画面の切り替えの頼みにし、ImGui と Input に渡さない。ゲームの Enter にならないので、TitleScene で押しても StartDemo は動かない。`ApplicationSettings::m_window.m_isAltEnterFullscreenEnabled` を false にすると、今までどおり Input に渡る）。どちらも、Debug の停止の間も効く
- DPI: プロセスは Per-Monitor V2 の DPI に対応する（`Application::Initialize` が、窓と COM を作る前に宣言する。`ApplicationSettings::m_isDpiAware`（既定 true）。出力の窓に `DPI awareness: per-monitor v2. The window is on a display at 96 DPI (100%).` の行）。100 % より大きい画面でも、Windows が絵を引き伸ばさない（ぼけない）
- 窓の大きさの単位: 物理の画素。settings.json の幅と高さ = クライアント領域の画素 = 描く解像度（撮る絵の大きさも、画面の拡大率で変わらない）。拡大率が 100 % より大きい PC では、前（DPI を知らずに引き伸ばされていた形）より窓が小さく見える（settings.json の幅と高さか、「画面」の見出しの大きさの選びで大きくする）。窓を拡大率の違う画面へ動かすと、Windows が勧める大きさになる（見た目の大きさを保ち、描く画素の数が変わる）
- Debug の画面の倍率: Debug の ImGui は、窓のある画面の拡大率（DPI / 96）で、字（`style.FontScaleDpi`）と余白と太さ（元の形からの `ScaleAllSizes`）を広げ、道具の印は倍率 1.25 以上で 32 px の絵を使う。配置を作ったときの倍率は imgui.ini の `[FW12Display][Main]` の `DpiScale` に残り、その倍率と違う倍率で起動すると、選んでいる配置を 1 回作り直す（手で直した配置も、その時だけ戻る。Info の行 `The debug UI scale 1.00 differs from 1.50 that the layout was built for. The layout "Default" is rebuilt once.`。9l から、選んでいる配置の名前が出る）。実行中に倍率が変わったときは、字と余白だけを替える（配置の倍率は変わらないので、別の拡大率の画面へ動かして終えても、元の画面での起動では作り直さず、移した先の画面での起動で1 回作り直す。配置は右上の配置の一覧でも合わせられる）
- VSync: 実行中に切り替えられる（`Application::SetVSyncEnabled(bool)` / `IsVSyncEnabled()`。次の Present から効く）。ティアリングを許す旗（`DXGI_FEATURE_PRESENT_ALLOW_TEARING`）が使える PC では、スワップチェーンをその旗で作り、VSync を切った Present に `DXGI_PRESENT_ALLOW_TEARING` を付ける（画面の更新を待たずに出す。出力の窓に `Tearing with VSync off: supported.` の行）。使えない PC では旗を付けない（VSync を切っても、Windows の合成の間は画面の更新に合わせて出ることがある）
- 窓の大きさの口: `Application::SetWindowClientSize(width, height)`（窓のある画面の DPI の外枠で、クライアント領域をその画素にする。位置は変えない。全画面と最大化と最小化の間は何もしない）
- 設定の保存: settings.json の `window` の `fullscreen` と `maximized`（8d で足した。無ければ false）、幅と高さ（ふつうの大きさ。最大化と全画面の前の大きさ）、`vsync` は、終えたときの値で残る（`Application::SaveSettings`。「セーブとロード」の節）。起動のときは、幅と高さで窓を作り、最大化していれば最大化で出し（起動の形が既定のときだけ）、全画面ならスワップチェーンを作る前に全画面にする。幅と高さが、窓が出る画面の作業領域（タスクバーを除いた所）に収まらないときは、収まる大きさに縮め（Info の行。縮めた大きさが次の保存に残る）、はみ出す位置なら作業領域の中へ動かす（8 の段の書き残し）。窓の位置は残さない（Windows 任せ）
- 「編集 > プロジェクトの設定」の「画面」（Debug）: 全画面と VSync のチェック（VSync の横に、ティアリングを許す旗が使えるか）、窓の大きさの選び（1280 x 720 / 1600 x 900 / 1920 x 1080。全画面と最大化の間は押せない）、今のクライアント領域・拡大率と DPI・窓のある画面の大きさ
- 簡易にしているところ: 描く解像度の倍率（場面を少ない画素で描いて広げる）は無い（後の段）。窓の位置と、どの画面に出すかは残さない。Debug の窓の中の決め打ちの大きさ（縮小の絵の大きさなど）は、倍率で広げない。拡大率 100 % より大きい画面と、拡大率の違う画面の間を動かす形は、拡大率 100 % の画面 1 枚の PC でしか確かめていない（Debug の画面の倍率は、一時のコードで 1.5 にして確かめた）

## 光

光は、GameObject に `Engine::LightComponent` を付けて置く。種類（`LightComponent::SetType`）は 3 つ。

- 平行光源（`Engine::LightType::Directional`。既定）: 向きだけを持ち（Transform の前（+Z）が光の進む向き）、場所によらず同じ光。環境光の色（`SetAmbientColor`）も持ち、影を落とす（「影」の節）。Scene は、動いている平行光源のうち最初の 1 つを使う
- 点光源（`Engine::LightType::Point`）: Transform の位置から全部の向きへ、届く範囲（`SetRange`。m。0 より大きい有限の値。既定 10）まで光る
- スポット（`Engine::LightType::Spot`）: 位置から前の向きの円錐へ、範囲まで光る。円錐は外側の全角（`SetSpotAngle`。ラジアン。0 より大きく π より小さい。既定 30 度）と内側の全角（`SetSpotInnerAngle`。0 以上 π より小さい。既定 20 度）で決め、内側の中は角度で暗くならず、外側までなめらかに暗くなる（内側が外側より大きければ、外側の所で硬い縁になる）。範囲の外と有限でない値はアサートで止まる

```cpp
// 松明（橙の点光源。影は落とさない）
Engine::GameObject& torch = CreateObject("Torch");
torch.GetTransform().SetLocalPosition(Engine::Vector3(0.0f, 1.5f, 0.0f));
Engine::LightComponent& light = torch.AddComponent<Engine::LightComponent>();
light.SetType(Engine::LightType::Point);
light.SetColor(Engine::Vector3(1.0f, 0.6f, 0.25f));
light.SetIntensity(1.5f);
light.SetRange(4.0f); // 4 m より遠くは照らさない
```

- 色と強さ: `SetColor`（RGB）と `SetIntensity`（色に掛ける）は、どの種類でも使う。環境光の色と影の設定は、平行光源だけが使う
- 環境光の色と、空から作る環境の光（9e1c）: 環境光の色（`SetAmbientColor`）は、どの向きも同じ明るさの空として、Lit と MToon の拡散と、Pbr の拡散と鏡面に足す（Toon は読まない）。メインのカメラの SkyComponent で環境の光を on にすると、Lit と Pbr と MToon は、環境光の色の代わりに、空の向きごとの明るさを受ける（on の間、環境光の色は使わない。2 つを足さない）。off のとき、SkyComponent の無いカメラ、強さ 0 のときは、今までどおり環境光の色を使う（「空から作る環境の光（IBL）」の節）
- 点光源とスポットの明るさ: 色 × 強さ × 減衰。減衰は、範囲の窓 saturate(1 − (d / 範囲)⁴)² ÷ (d² + 1)（d は光からの距離（m）。光の中心で 1、1 m で約 0.5、範囲でなめらかに 0）× スポットの角度の減衰（`EngineAssets/Shaders/PunctualLights.hlsli`）
- Lit の物: 光ごとに、基本色 × テクスチャ × 光 × N·L × 減衰 を足す（ランバート）。Toon の物: 光ごとに、光の当たる側（N·L > 0）だけ、saturate(基本色 × 光 × 減衰) × テクスチャ × トゥーン（ランプを v = 0.5 − 0.5 N·L で読む）を足す（陰の段は平行光源と同じランプで付く。スフィアは掛けない）
- 反射とリム: 段の付いた反射（「Material の描き方（両面、切り抜き、半透明）」の「反射」。印が on の Material）は、点光源とスポットごとにも足す（減衰を掛け、点の光の影（その光が影を落とすとき）も掛ける。平行光源の影は掛けない）。リムは平行光源の色だけ
- 数: 場面に置く点光源とスポットの数に、上限は無い（9e5a）。1 つの視点（カメラ）で使うのは 4,096 個までで、視点ごとに、届く光だけに絞る（視錐台の外の光と、遠くの小さい光を外す）。画素は、自分に届く光だけを計算する（「たくさんの光（クラスター）」の節）
- 平行光源の無い場面: 動いている LightComponent があるのに平行光源が無ければ、平行光源の光と環境光を 0 にする（置いた光だけで照らす。夜の場面）。光の届かない所は暗い。加算のスフィア、材質の発光、粒、背景の空は光によらずに見え、空の太陽の円は消える。LightComponent が 1 つも無い場面は、既定の白い平行光源と環境光で照らす
- デバッグの線（Debug 構成で、デバッグの線が on のとき）: 点光源は範囲の球を、スポットは外側の円錐と範囲の球の重なり（円、頂点から円への 4 本、球の帽子の 2 つの弧）を、光の色で描く（平行光源は描かない）。光ごとに `LightComponent::SetDebugLinesEnabled(false)` で消せる（光をたくさん置く場面で、線が多すぎるとき。点光源 1 個の球が 96 本の線を使い、デバッグの線は 1 フレームに 65,536 本まで）
- 影（9e5b）: `LightComponent::SetPunctualShadowEnabled(true)`（インスペクターの「影を落とす」。既定 false）を呼んだ点光源とスポットは、物の影を落とす。平行光源の「影を落とす」（`SetShadowCastingEnabled`。既定 true。保存の欄 `shadowCasting`）とは別の口と欄（保存の欄 `punctualShadow`）。影の絵は、平行光源の影とは別の 2048 × 2048 の絵を 512 × 512 の枠 16 個に分けた物で、スポット 1 つが 1 枠、点光源 1 つが 6 枠（+X、−X、+Y、−Y、+Z、−Z の 6 面。面の継ぎ目で読み外さないよう、面の視野は 90 度より 4 テクセル分広い）を使う。影を落とす光が枠より多いときは、画面での大きさ（範囲 ÷ カメラからの距離）の大きい順に配り、もらえなかった光は影なしで照らす（最初のフレームに Warn を 1 回。点光源の 6 枠が残りに入らないときは、その点光源を飛ばし、後の小さなスポットに残りを配る）。視錐台の外の光には配らない。物は、MeshRenderer の「影を落とす」の印のある物と、草木（影を落とす型）が落とす。受ける側は 3 × 3 の比べる読みでぼかす。平行光源の影がレイのフレームでも、点の光の影は影の絵で付ける。Debug の途中の的の窓に `PunctualShadowMap` が出る
- 光の模様（9e5b の b④）: `LightComponent::SetCookie(テクスチャ)`（インスペクターの「模様」。既定は無し）を付けたスポットは、テクスチャの模様を光の色に掛けて映す（色の付いた模様もそのまま。点光源と平行光源では効かない）。外側の角度の円がテクスチャの縁に内接するように映し、円の外は端の画素を伸ばす（端は黒にしておく）。ミップ 0 だけを読む（遠くで細かい模様がちらつくときは、粗い模様にする）。影の行列と同じ投影なので、影を落とすスポットは影の枠の記録を使う。影を落とさないスポットにも付く（枠は使わず、行列だけの記録をもらう。1 つの視点で 16 個まで、画面での大きさの順。足りない光は模様なしで照らし、最初のフレームに Warn を 1 回）。テクスチャは LightComponent が持つ（描く側は SRV の枡の番号だけを使う）。パストレースの視点では模様を付けない（影も付けない）。影のパス（`PunctualShadowPass`）を登録しない描き方の組では、影も模様も付かない。見本は `Assets/Textures/CookieFlashlight.png`（自作）
- インスペクター（Debug 構成）: LightComponent の見出しの先頭に「種類」（`Directional`、`Point`、`Spot`。コードの識別子なので訳さない）の欄が出る。点光源とスポットでは「色」「強さ」の後に「範囲」、スポットではさらに「外側の角度」「内側の角度」（度）、その後に「遠くで薄める」（`SetDistanceFadeEnabled`）と「範囲の線を出す」（`SetDebugLinesEnabled`）と「影を落とす」（`SetPunctualShadowEnabled`。9e5b）が出て、スポットだけ最後に「模様」（`SetCookie`。テクスチャの資産。9e5b の b④）が出る（環境光と影の欄は平行光源だけ）。「コードとしてコピー」には、`SetType`、色、強さと、その種類で出ている欄の行が、既定の値でも出る（点光源は範囲、遠くで薄めるか、範囲の線を出すか、影を落とすか（9e5b）の 7 行、スポットはさらに 2 つの角度の 9 行（模様のテクスチャがあれば `LoadTexture` の式で `SetCookie` の 1 行を足して 10 行。無ければコメントに出す）、平行光源は環境光の色と影の 7 行の 11 行。出ていない欄は書かない。エンジン化の E0b）
- 動作確認の DemoScene: 平行光源は `Sun`。手前の 3 つの球の少し上の前に橙の点光源（`PointLight`。強さ 0.133、範囲 3 m。9e1a で、前の強さ 0.4 を sRGB の式で光の量に直した）を、人形の右手の側の影の地面の上に青白いスポット（`SpotLight`。強さ 8.35（前の 2.5 を同じく直した）、範囲 8 m、外側 40 度・内側 25 度）を置く（`DemoScene.cpp` の `CreatePunctualLights`）。インスペクターで種類、範囲、角度を変えると、照らし方と範囲の線が変わる。I（`ToggleManyLights`）で、小さな色の点光源 1,024 個の見本を出せる（「たくさんの光（クラスター）」の節）。`Sun` の LightComponent を止めると、点光源とスポットの所だけが照らされる（加算のスフィアの球の縁、Marker の光る鼻、粒、背景の空は光によらずに残る）
- 簡易にしているところ（点光源とスポット）: 影は、印を立てたスポットだけが落とす（点光源と、印の無い光は、物を通り抜けて当たる。平行光源の影は掛けない）。光は線形の値で足す（9e1a から。前はガンマのまま足して、明るい所が早く白くなった）。強さは光の量の倍率（「色の扱い（線形の色と HDR）」の節）。遠くの小さい光は、薄めてから外す（カメラからの距離が、範囲の 100〜120 倍の所。光ごとに切れる。「たくさんの光（クラスター）」の節）。粒、輪郭線、空は照らさない。光の大きさを持たない（光の中心で強さ 1 で、光のすぐ近くの面は白く飛ぶことがある）

## たくさんの光（クラスター）

点光源とスポットは、場面に好きな数だけ置ける（9e5a）。数が増えても重くなりにくいように、画素ごとに、**その画素に届く光だけ**を計算する。設定は要らない（`LightComponent` を付けるだけ。「光」の節）。

- 数の上限: 場面に置く数に上限は無い。1 つの視点（カメラ）で使うのは 4,096 個まで（`Engine::kMaxVisiblePunctualLights`）。超えたら、カメラに近い光（光の届く球の表面までの距離）を残し、超えた最初のフレームに Warn を 1 回出す
- 視点ごとに絞る（`Source/Engine/Render/PunctualLightCulling.h`）: 視錐台の外の光は使わない（スポットは、円錐を包む球で見る）。遠くの小さい光は、薄めてから外す（カメラからの距離が、範囲の 100 倍で薄まり始め、120 倍で消える。範囲 10 m の光は 1,000 m 先から。光ごとに `LightComponent::SetDistanceFadeEnabled(false)` で切れる）。Debug の Scene の窓は、自分のカメラで絞る
- 光の箱（クラスター。`Source/Engine/Render/LightClusterGrid.h`、`EngineAssets/Shaders/LightClusters.hlsli`）: 視錐台を、画面の横 24 × 縦 14 と、奥 24 枚（ビューの深さ）の 8,064 個の箱に切る。RenderSystem が、視点ごとに毎フレーム、見えている光を CPU で箱に振り分けて、箱ごとの「届く光の番号の列」を作る。Lit・Toon・Pbr のピクセルシェーダーは、画素のワールドの位置から箱を引いて、その箱の列の光だけを回す
  - 奥の切り方: 見えている光がある深さの範囲（手前は 0.5 m より近くしない。奥は遠い面まで）を、同じ比で 24 枚に分ける（近くを細かく、遠くを粗く）。光の無い深さは細かく切らない
  - 箱の列は、控えめに広めに作る（箱には届くが、その画素には届かない光も入る）。シェーダーは、届かない光（減衰がちょうど 0）の先の式を飛ばす
  - 結果は、見えている光を全部回したときと、ビットまで同じ（箱の中の光の順は、登録の順のまま。カメラが動いても、足す順が変わらないので、ちらつかない）
  - 列の長さの合計の上限は、1 つの視点で 65,536（`Engine::kMaxLightClusterIndices`）。カメラを包む大きい光が多くて上限を超えるときは、そのフレームだけ、格子を粗くして作り直す（光は外れない。いちばん粗い形は、全部の光を回すのと同じ）
  - 見えている光が 2 個以下の視点（`Engine::kMaxUnclusteredPunctualLights`）は、箱を作らずに、見えている光を全部回す（箱の表を引く手間は、届かない光 1 個強の式と同じ重さなので、光が 1〜2 個の場面は、全部回す方が軽い。足す値は同じ）。透視投影でない視点（カメラの無い場面など）も、箱を使わずに全部回す
- GPU に渡す形: 光の記録（1 個 64 バイト。9e5b で影の番号を足した）、箱の表（箱 1 つに 4 バイト）、光の番号の列（1 個 4 バイト）を、毎フレーム UploadRing に書き、シェーダーは、リング全体の生の SRV から読む。視点ごとの定数（b8 の LightBuffer）には、数と位置と格子の値だけを書く（光の数を、cbuffer の大きさで決めない）
- 重さの目安（Release、1280 × 720、MSAA 4x、動作確認の DemoScene で測った、不透明のパスの GPU の時間）: RTX 4060 Laptop は、既定の場面（点の光 2 個）0.06 ms、見本の小さな光（届く範囲 0.35 m）256 個で 0.14 ms、1,024 個で 0.33 ms、4,096 個で 1.2 ms（箱を使わずに 1,024 個を全部回すと 17.5 ms）。内蔵の Intel Iris Xe は、既定の場面 3.7 ms、256 個で 5.1 ms、1,024 個で 8.8 ms、4,096 個で 24 ms。重さを決めるのは、場面の光の総数ではなく、1 画素に重なる光の数（内蔵の GPU で、画面いっぱいに届く光 1 個につき約 0.35 ms。RTX は、64 個重ねて約 1 ms）。カメラを包む大きい光（範囲 12 m）64 個は、RTX で 1.8 ms、内蔵の GPU で 30 ms
- 光の数を色で見る（Debug）: Game と Scene の窓の上の帯の「表示」の一覧の、「光」の「光の数」（`Engine::MaterialDebugView::PunctualLightCount`。「描画の確かめの道具」の「表示」）。その窓の絵が、画素が回す光の数（箱の列の長さ）の色になる（黒 0、青 1、緑 4、黄 8、橙 16、赤 32 以上。箱ごとに同じ色。箱を使わない視点（光が 2 個以下。動作確認の DemoScene は、I で見本を出すまで）は、画面の全体が 1 色。値を出す表示なので、その窓には、ブルーム・AO・出口の曲線を掛けない）。赤い所が広いときは、光が大きすぎるか、多すぎる
- Debug の窓（「窓 > 描画 > 光」の「点光源とスポット」）: 「光の箱を使う」（外すと、見えている光を全部回す。絵は変わらず、重くなる。確かめ用）と、視点ごと（Game と Scene）の数の表（場面の光、見えている光、外した理由ごとの数、箱を使っているか（光が 2 個以下の視点は使わない）、使った格子の数、列の長さ、一番多い箱の光の数、箱の奥の範囲）。CPU の時間（絞り込みと振り分け）は、「描画の時間」の区切り `PunctualLights` に出る
- 見本（動作確認の DemoScene。Release でも効く）: I（`ToggleManyLights`）で、小さな色の点光源 1,024 個（届く範囲 0.35 m）を出す・消す。Debug 構成では、階層の窓で `ManyLights` を選ぶと、インスペクターで数（64〜4,096 個）、届く範囲、強さ、動かすか、光を置く箱の 2 つの角を変えられる（`Source/Game/Components/ManyLightsSample.h`。4,096 個にすると、DemoScene の点光源とスポットの 2 個と合わせて 4,098 個になり、全部が 1 つの視点に入ると、上限を超えた Warn が 1 回出て、遠い 2 個が外れる）
- 自分のシェーダー（Game の Assets/Shaders）で点光源とスポットを回すとき: `PunctualLights.hlsli` の形にそろえる

```hlsl
const PunctualLightList lightList = GetPunctualLightListPS(In.WorldPosition); // 画素の箱の列
[loop] for (uint i = 0; i < lightList.count; ++i)
{
    const PunctualLight light = LoadPunctualLightInListPS(lightList, i);
    float3 toLight;
    const float attenuation = ComputePunctualAttenuationPS(light, In.WorldPosition, toLight);
    [branch]
    if (IsPunctualLightReachingPS(attenuation)) // 届かない光は飛ばす
    {
        color += light.colorAndSpotCosOuter.rgb * (saturate(dot(normal, toLight)) * attenuation);
    }
}
```

  - **光のループの中では、画面の微分（`ddx`・`ddy`・`fwidth` と、勾配を自動で取る `Sample`）を使わない。** 微分は 2 × 2 の画素の組の差なので、組の中の画素が同じ光を同じ順に回していないと、値が決まらない（箱の境をまたぐ組で食い違って、箱の境に線が出る）。画面の上の変化の幅が要るときは、ループの外で隣の画素の法線と位置を 1 回作り（`MakePixelNeighborsPS`）、ループの中で、光ごとの値を隣の画素の値で計算し直して差を取る（`ComputeNeighborWidthPS`。標準の Toon のランプと、段の付いた反射がこの形）
- 簡易にしているところ: 箱への振り分けは CPU で、毎フレーム、視点ごとに行う（絞り込みと振り分けで、見えている光 1,024 個で約 0.3 ms、4,096 個で約 1 ms。Release）。光は、箱の形に切らずに、球が届く箱の範囲（横・縦・奥の箱）の全部に入れるので、箱の列は、本当に届く光より長い。光を 1 個ずつ GameObject として置くので、数千個では、Scene の更新と集める時間も増える（集めるだけで、4,096 個で約 0.8 ms）。影は落とさない（「光」の節の「簡易にしているところ」）。光のループの中で画面の微分を使わない形にしたので、Lit と Toon のシェーダーは、隣の画素の法線と位置を持つ。その分、点の光が少ない場面でも、内蔵の GPU では、9e5a の前より少し重い（既定の場面の不透明のパスが、Intel Iris Xe で 3.4 → 3.7 ms。RTX 4060 Laptop は 0.05 → 0.06 ms。反射が off の Material の画素でも掛かる）

## 影

平行光源（`Engine::LightComponent` の `Engine::LightType::Directional`。「光」の節）は、既定で影を落とす。影は、カメラから「影の距離」までを段（カスケード）に分けたシャドウマップで付く（Engine の `ShadowPass` が描き、標準の Lit・Toon・Pbr のシェーダーが読む）。Game は何もしなくても、MeshRenderer で描く物は影を落とし、受ける。

```cpp
// 光の影の設定（どれも、場面を作るときに 1 回置けばよい）
Engine::LightComponent& light = sun.AddComponent<Engine::LightComponent>();
light.SetShadowDistance(30.0f); // カメラからこの深さ（m）まで影を付ける（既定 20）
light.SetShadowStrength(0.8f);  // 影の所の光を 1 − 強さ まで下げる（0〜1。既定 1）
light.SetShadowTechnique(Engine::ShadowTechnique::RayTraced); // 影の付け方（既定 ShadowMap。RayTraced は DXR の段 1.1 以上の GPU だけ。無ければシャドウマップ）

// 物ごとの印
Engine::MeshRenderer& renderer = object.AddComponent<Engine::MeshRenderer>();
renderer.SetShadowCastingEnabled(false);    // 影を落とさない（既定 true）
renderer.SetShadowReceivingEnabled(false); // 影を受けない（既定 true）
```

- LightComponent の影の設定: `SetShadowCastingEnabled`（影を落とすか。`IsShadowCastingEnabled` で読む）、`SetShadowDistance`（影の距離。0 より大きい値）、`SetShadowStrength`（強さ）、`SetShadowCascadeCount`（段の数。1〜4。既定 4。近くほど細かい影の絵を使う）、`SetShadowDepthBias` と `SetShadowNormalBias`（影のずらし。影の絵の 1 テクセルを単位にする。既定 1。物の上に縞が出るなら大きく、影が物から離れて浮くなら小さくする）、`SetShadowTechnique`（影の付け方。`Engine::ShadowTechnique::ShadowMap`（既定）か `RayTraced`。下の「レイの影」）。場面の最初の動いている平行光源（`Directional`）の設定が使われる
- 落とす物: 不透明の物と切り抜き（`Engine::AlphaMode::Cutout`）の物（テクスチャのアルファで穴の形の影）。半透明の物（透明のパスで描く物）は、印によらず落とさない。骨と表情（モーフ）で動く PMX の物（同じ GameObject の Animator でスキンする物）は、Shadow のスキンの版（ShadowSkinnedVS）で、動いた形の影を落とす（Animator の無い PMX は、休みの形のまま描いて影も落とす）
- 受け方: Lit の物は、平行光源の光が影の所で弱まる（環境光は残る）。Toon の物は、影の所がトゥーンのテクスチャの暗い端の色になる（MMD のセルフ影の見え方）
- レイの影（7 の段の 7c-1）: `SetShadowTechnique(Engine::ShadowTechnique::RayTraced)` にすると、シャドウマップを描かずに、Lit・Toon・Pbr・MToon のピクセルシェーダーが、画素から光の向きへの影線を場面の加速構造（TLAS）に `RayQuery` で問い合わせる（当たれば影）。影の距離と強さと法線のずらし（影線の原点を法線の向きにずらす量の倍率）はシャドウマップと同じ値を使い、段の数と深度のずらしは使わない。落とす物と受ける物の印、切り抜きの穴、人形（Animator でスキンする物。骨と表情で動いた形の影）はシャドウマップと同じ。縁はシャドウマップより硬い（PCF の無い 1 本の影線）。DXR の段 1.1 以上（`RayQuery`）の GPU が要り、無い GPU では RenderSystem が Warn を 1 回出してシャドウマップで描く（インスペクターの「影の付け方」で切り替えて、両方の見え方を比べられる）。動作確認の DemoScene は既定のシャドウマップのまま（LT12 の `tests/patches/shot12_rt.patch` が光をレイの影にして撮る）
- 動作確認の DemoScene: 手前の球、人形、Marker の下に、影を受ける灰色の地面（`ShadowGround`。平面の Mesh を伸ばした物で、描くだけ。物理の床ではない）を敷いた。浮いている物の影が地面に、積む箱の影が右の床に落ちる
- インスペクター（Debug 構成）: LightComponent の見出しに、平行光源のとき、影の設定の欄（「影を落とす」「影の付け方」（`ShadowMap` / `RayTraced`。コードの識別子なので訳さない）「影の距離」「影の強さ」「影の段の数」「影の深度のずらし」「影の法線のずらし」）と、確かめ用の「影の段を色で見る」（段ごとに赤、緑、青、黄の色を付ける。コピーの行には出さない）が出る。MeshRenderer の見出しに「影を落とす」「影を受ける」の欄が出る。「コードとしてコピー」には、影の設定が既定の値でも全部出る（LightComponent は影の 7 行、MeshRenderer は 2 行）
- D3D12 の形（3 の段のレーン R の R-2）: 影の絵は 2048 × 2048 の Depth32Float のアトラス（`Engine::RenderTarget`。資源は R32_TYPELESS、DSV は D32_FLOAT、SRV は R32_FLOAT）で、段 i の枠は左上から (i % 2, i / 2)。描く前に DEPTH_WRITE、描いた後に PIXEL_SHADER_RESOURCE へ遷移させる（`Engine::ResourceStateTracker`。7 の段の 7d の ③ からは影の束のコマンドリストで、ワーカーのスレッドが記録する。読む場面の束は別のリストで、`ExecuteCommandLists` の順で後）。その枡の番号は、`ShadowPass` が `Initialize` で `RenderSystem` に渡し（`SetShadowPassAvailable`）、各束の頭でテクスチャの番号 4 に置かれる。切り抜きでない物は PS を置かない PSO（`PipelineStateKey::m_isPixelShaderOmitted`。D3D11 の `PSSetShader(nullptr)` の代わり）で深度だけを描く。段の行列（b5）は Draw のたびにリングに書き（Debug で編集用の視点も描くフレームは、視点ごとに 1 回ずつ。8c-2）、物ごとに段の数だけ、Viewport とシザーを段の枠にして描く（D3D12 ではシザーがいつも効き、Viewport を替えてもシザーは替わらない）。段は `RenderSystem::Draw` の中、`BeginFrame` の後で FrameCB を書く前（CPU の計算だけ）に作る。Animator でスキンする物は、Shadow のスキンの版で描き、スロット 2・3 と b4 を `SkinnedDrawBindings` で置く（物ごとに段のループの前で 1 回。4 つの段で同じ骨の行を使う）
- D3D12 の形（7 の段の 7c-1。レイの影）: `RenderSystem::Draw` が、影を落とす光の付け方が `RayTraced` で GPU が `RayQuery` を使える（`GraphicsDevice::IsRayQuerySupported`。起動時に `D3D12_FEATURE_D3D12_OPTIONS5` の段を調べ、1.1 以上なら `ID3D12Device5` と `ID3D12GraphicsCommandList4` を持つ）フレームだけ、頂点モーフの差分を写した後、パスの前に `RaytracingScene::Build` で場面の加速構造を作る: ① スキンの物（Animator の人形）ごとに、計算シェーダー `SkinPositionsCS`（`cs_6_6`。計算のルートシグネチャは `RaytracingScene` が別に 1 本持つ）が骨の行（b4）と頂点モーフの差分を当てた位置を物ごとのバッファに書き、その位置から BLAS を作る（最初は `ALLOW_UPDATE` で作り、以後は `PERFORM_UPDATE` でその場で更新。`SkinnedRaytracingResources`。Animator が Mesh ごとに持つ）、② まだ BLAS の無い Mesh の BLAS を作る（`MeshRaytracingResources`。Mesh が持ち、Destroy で遅延解放。サブメッシュごとに 1 つの幾何、全部 OPAQUE）、③ UAV のバリアを 1 回張り、④ 不透明の列の全部の物を、同じ Mesh・同じワールド行列・同じ BLAS・同じ影を落とす印ごとに 1 つのインスタンスにまとめて（影を落とす印はインスタンスのマスクのビットにし、影線は影を落とす物だけに、遮蔽（AO。7c-2）の光線は全部に当たる。切り抜きの Material か、不透明の列で描かないサブメッシュのあるインスタンスは `FORCE_NON_OPAQUE`）、インスタンスの記述と幾何の表（`RaytracingGeometryEntry`。種類、基本色の番号、頂点とインデックスの生の SRV の番号、最初のインデックス、アルファ、境目）をアップロードのリングに書き、フレームの組ごとの TLAS を作り直して UAV のバリアを張り、⑤ 組ごとの固定の枡に TLAS と幾何の表の SRV を書き直して、その番号をテクスチャの番号のルート定数の 7 と 8 に置く（ルートシグネチャは 7a の Bindless のまま。`RestoreFrameBindings` も置き直す）。描く部品は PSO の鍵の `m_isRayTracedShadow` でレイの影の版の PS（`LitRtShadowPS` / `ToonRtShadowPS`。本体は `LitPixel.hlsli` / `ToonPixel.hlsli` で、`Shadow.hlsli` の `ENGINE_RAY_TRACED_SHADOW` で影の関数だけが替わる）を選び、ShadowPass は描かない。FrameCB の段は 0 個にして、影の距離・強さ・法線のずらしだけを書く。`Shadow.hlsli` の `TraceShadowRayPS` は `RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES>` で、不透明でない候補の三角形は `IsShadowCandidateHitPS` が幾何の表から UV と基本色を読んで（`ByteAddressBuffer`。表から読んだ頂点とインデックスの生の SRV の番号と基本色のテクスチャの番号は候補ごとに違うので `NonUniformResourceIndex` で包む。表そのものの番号はルート定数で一様なので包まない）、`ShadowCutoutPS` と同じ式で当たりを決める（DXR の専用のパイプラインの any hit のシェーダーに当たる所）
- 簡易にしているところ: 影を落とすのは平行光源 1 つだけ（点光源とスポットの影は無い。「光」の節）。影の距離より遠い所には影が無い（最後の 1 割で薄める）。影の絵は 2048 × 2048 を 4 つの段で分けるので、影の縁は少しぼける（3 × 3 の PCF）。トゥーンのテクスチャの無い Toon の材質は、影が見えない（陰の色をトゥーンだけで付けるため。MMD と同じ。反射の印が on の Material は、影の中で反射が消えるので、反射の当たる所だけ影が分かる）。輪郭線は影を落とさず、受けない（影の中でも輪郭線の色のまま）。半透明の物は影を落とさない。光から見て薄い板が自分に落とす影は、ずらしの値で見え方が変わる。レイの影は、1 画素に 1 本の影線なので縁が硬く、やわらかい影（面の光源）は無い。影の距離はシャドウマップと同じ制限（距離を大きくすれば遠くまで出る）。スキンの物の BLAS は毎フレーム更新するだけで作り直さないので、大きく動く（休みの姿勢から遠い）形では、問い合わせが少し遅くなる。TLAS は毎フレーム作り直す（動かない物だけの場面でも）。粒と透明の物は影を落とさない（シャドウマップと同じ）。Toon のトゥーンの無い材質の影が見えないのも同じ

## 色の扱い（線形の色と HDR）

9 の段の 9e1a から、色の計算を線形の値（光の量）で行う。場面の物は 16 ビットの浮動小数の場面の的（線形の HDR。1 を超える明るさを残す）に描き、露出 → 出口の曲線 → sRGB への直しは、合成（PostEffectPass）の 1 か所で行う。

- C++ の色の欄は見た目の色（sRGB の値）: Material（基本色、輪郭線、反射、リム）、光、環境光、背景、空の地面、粒、UI、字、デバッグの線のどの色の欄も、前と同じ数で同じ色を指す。インスペクター、「コードとしてコピー」、セーブの値も変わらない
- シェーダーへ書く所で 1 回だけ線形に直す: cbuffer と頂点に色を書く所（描く部品の MaterialCB、輪郭線の OutlineCB、光の FrameCB と LightCB、空の地面、場面の的を消す値、Scene の窓の格子の線）は、`Engine::ToShaderColor`（`Utility/Math/ColorSpace.h`。sRGB の式の逆の `GammaToLinear`）を通す。粒の色だけは、頂点シェーダー（`ParticleVS`）で直す
- 強さは光の量の倍率: 光の強さ（`LightComponent::SetIntensity`）と発光の強さは、線形に直した色に掛ける（強さ 2 は光の量が 2 倍。画面の明るさは 2 倍にならない）。9e1a の前の強さの値と同じ見た目にしたいときは、前の値を sRGB の式で光の量に直した値にする（`Engine::GammaToLinear(前の値)`。動作確認の DemoScene は、点光源 0.4 → 0.133、スポット 2.5 → 8.35 にした）
- テクスチャは色とデータで分ける: `AssetManager::LoadTexture(path, colorSpace)` の色の空間（`Engine::TextureColorSpace`）。既定の `Color`（基本色、粒、UI、トゥーン、スフィア）は、資源を `R8G8B8A8_TYPELESS` で作り、SRV を 2 つ持つ（場面の物が読む sRGB の形式 = 読むと線形の値、見た目の値のまま読む UNORM）。ミップは光の量で平均する（白と黒の市松の 1 段目は 188。前は 128 で、遠くの模様が暗かった）。`Data`（法線、粗さなど、値そのものに意味がある絵）は UNORM の SRV 1 つで、ミップは値のまま平均する。同じパスを両方で読むと、別の Texture になる
- Lit は線形のランバート: 陰の中間が前より明るく、なだらかになる（白い面の N·L 0.25 は、画面の値で 0.45 → 0.57）
- Toon は見た目の色で計算する島: MMD の式はガンマの値が前提なので、式は前のまま、見た目の色で計算する（入口で cbuffer の線形の色を見た目の色に戻し、テクスチャは見た目の値の SRV で読み、出口で線形の値にして場面の的に書く。`ToonPixel.hlsli`）。出口の曲線が切るだけのカメラで、光の強さが 1 か、前の強さを sRGB の式で光の量に直した値なら、白い光の不透明の面は前とほぼ同じ色になる（DemoScene の PMX の球で、前の絵と差 2 以下の画素が 99 %）。強さを前の数のまま使うと、強さは線形の光の量の倍率なので、見え方が変わる（白い光の強さ 0.5 は、前は 0.5、今は約 0.735 の明るさ）。Game のシェーダーで同じ形にするときは、`ShaderDesc::m_isDisplayColorShading` を true にする（描く部品が、Material のテクスチャに見た目の値の SRV を置く）
- 半透明と粒は線形の値で混ぜる: 暗い色の重ねは薄く、明るい色の重ねは濃く見える（A 0.4 の赤いガラスの後ろの灰色は、前より明るく透ける）。加算の粒は白く飛びにくく、煙は薄く見える
- 合成の後に描く物は見た目の色: UI（`SpritePass`）、字、デバッグの線（`DebugLinePass`）、ImGui、Game が足したパスは、合成の後の 8 ビットの出力に、見た目の色で混ぜる（UI と ImGui の絵は、見た目の値の SRV を読む）。Game が足したパスで、Engine の Lit などで 3D の物を描くと、線形の値を出すので暗く見える
- 出力の形式は今までどおり `R8G8B8A8_UNORM`（sRGB の形式の的に GPU で直させる形にしない）。合成の PS が sRGB の式で直して書く（`ColorSpace.hlsli` の `LinearToSrgb`）。スクリーンショット（F9）と Debug の Game の窓も、見た目の色の値を持つ
- HLSL の中で sRGB と線形を直すのは、Toon の入口と出口、合成の出口、粒の頂点シェーダー、途中の的の窓の表示（Debug）、材質の値を色で見る表示（`MaterialDebugView.hlsli`。9e1b）だけ（`git grep -n "SrgbToLinear(\|LinearToSrgb(" EngineAssets` で見張る）。MSAA の解決は、直さずに式を出口の曲線に合わせる（「アンチエイリアス（MSAA）」の節）
- 簡易にしているところ: 出口の曲線と露出はカメラの手で決める値で、自動の露出（目の慣れ）は無い。HDR の画面への出力（scRGB、HDR10）は無い。Toon の島の中は前の式のままなので、基本色 × 光の色は 1 で切れる。1 を超える足し分（スフィアの加算、反射、リム、発光）は、出口で sRGB の式で線形に伸ばすので、同じ材質の Lit より強く光る（見た目の値 2.0 は約 4.95）。A が 1 未満の Toon の材質（PMX の透ける材質）は、線形の値で後ろと混ざるので、MMD と見え方が少し違う。出口の曲線が S 字のカメラでは、人形も S 字の色になる。場面の的を作れないとき（大きい窓の MSAA 8x でメモリが足りないなど）は、場面の物を出力へ直に描くので、sRGB への直しを通らず、絵が暗く出る（Warn に出る。数を下げるか窓を小さくする）。`Texture::Create`（画素から作る口）の色の空間の既定は `Data` で、`LoadTexture` の既定（`Color`）と違う（手で作った色の絵を場面の物に貼るときは、`TextureColorSpace::Color` を渡す）

## PBR（金属と粗さ）と法線マップ

9 の段の 9e1b から、標準のシェーダーに `Engine::StandardShader::Pbr`（金属と粗さの PBR）を足した。光の単位は Lit と同じ（強さ 1 の光に正対した白い拡散の面が 1.0）で、今の光（平行光源、点光源、スポット、環境光）と影（シャドウマップとレイの影）のまま使える。

- 使い方: GameMain で `GetRenderSystem().GetStandardShader(Engine::StandardShader::Pbr)` を取り、Material に渡す。PBR の欄: `SetMetallic`（0〜1。既定 0）、`SetRoughness`（0〜1。既定 1）、`SetNormalTexture`（法線マップ。`TextureColorSpace::Data` で読む。glTF の決まりで緑が上。DirectX の形の絵は緑を裏返してから使う）と `SetNormalScale`（既定 1。負の値で凹凸が逆）、`SetMetallicRoughnessTexture`（G が粗さ、B が金属。glTF の形。Data）、`SetOcclusionTexture`（R。Data。環境光（と、空から作る環境の光）にだけ掛かる）と `SetOcclusionStrength`（0〜1。既定 1）、`SetEmissiveColor`（見た目の色。既定 白）と `SetEmissiveTexture`（色の絵）と `SetEmissionStrength`（既定 0 で光らない）、`SetUnlit`（光を当てない。Lit も読む）。範囲の外はアサートで前の値のまま。インスペクターの Material の欄と「コードとしてコピー」にも出る（PBR の欄を読むシェーダーの Material だけ。光を当てない印は、Lit も読むので全部の Material に出し、コピーでは描き方の行に入る）
- 式（`EngineAssets/Shaders/PbrPixel.hlsli` の `ShadePbrSurfacePS`。表面の値を受ける。標準の Pbr の `ShadePbrPixelPS` は、Material から表面の値を作ってこれを呼ぶ。9e2n）: 拡散は Lambert（基本色 ×（1 − 金属））、鏡面は GGX の分布 × Smith の見え方の項（高さの相関のある形）× Schlick のフレネル。金属でない物の正面の反射率は 0.04、金属は基本色。粗さは 0.05 より小さくしない（点の光の映り込みが消えたりちらついたりしないように）。Lambert の 1/π を光の側に入れた単位なので、鏡面に π を掛ける。平行光源の影は幾何の法線（法線マップの前）でずらし、影の中では鏡面も消える
- 環境光: 既定では、LightComponent の環境光の色を一様な空として、拡散と、粗さで斜めの上限を下げたフレネルの鏡面に使う（空から作る環境の光（9e1c）を on にすると、環境光の色の代わりに、拡散は球面調和から、鏡面は粗さで畳んだキューブマップから、空の向きごとの明るさを受け、金属に空と地平線が映る。フレネルと、下の拡散の引き方は同じ。「空から作る環境の光（IBL）」の節）。拡散は、鏡面に回った分を引く（1 − 金属でない側の環境の反射率 を掛ける。金属の分は、拡散の色の（1 − 金属）が弱める）ので、白い金属でない物は、どの粗さ・どの向きでも環境光の色ちょうどになり、Lit の環境光（基本色 × 環境光）とそろう。滑らかな金属は環境光の色だけを映すので暗い
- 法線マップ: 接ベクトルを頂点に持たず、ワールドの位置と UV の画面での導関数から作る（2 × 2 の連立を解いた ∂P/∂u を法線に直交させ、従法線は N × T に v の減る向きの符号を掛ける。glTF の接ベクトルの決まりの MikkTSpace と同じく直交）。UV が潰れた三角形（導関数のなす角の sin が 1e-4 未満）は頂点の法線のまま。両面の Material の裏の面は、表の向きで法線を作ってから最後に裏返す（凹凸の左右と上下が保たれる）
- 発光: 発光の色 × 発光のテクスチャ × 発光の強さ（基本色は掛けない。Lit と Toon の発光は、前と同じく基本色 × 強さ）
- テクスチャの番号と定数: b9 のルート定数は 15 個（0 基本色、1 トゥーン、2 スフィア、3 法線マップ、4 影の絵、5 ポストエフェクトの入力、6 ブルームの 0 段、7 場面の TLAS、8 場面の幾何の表、9 金属と粗さ、10 遮蔽、11 発光、12 環境のキューブマップと 13 環境の球面調和（9e1c）、14 苔の絵（岩 R2）。正本は `ShaderConstants.h`）。MaterialCB は 224 バイト（岩 R2 で、三平面・苔・濡れの float4 を 3 つ後ろに足した。その前は 176 バイト。`g_emissiveColor`、`g_metallic`、`g_roughness`、`g_normalScale`、`g_occlusionStrength`、`g_materialFlags`（光を当てない、法線マップがある）を足した）
- 動作確認の DemoScene: B（`TogglePbrSamples`）で上の帯に PBR の見本を出す（起動したときは消してある）。粗さ × 金属の球の列（5 × 2。上の段が金属の金色、下の段が金属でない青。左から粗さ 0、0.25、0.5、0.75、1）、出っ張りの板（自作の `Assets/Textures/PbrBump*.png` の法線マップ、金属と粗さ、遮蔽。光（Sun）の来る左上の側が明るく、照り返しが上の真ん中に出れば、法線マップの向きが合っている。右の 2 列の出っ張りは金属）、その下で回る glTF の箱（`Assets/Models/GltfPbr/GltfPbr.glb`。材質の値は glTF から入る）、発光の球（`PbrEmissiveStripes.png` の縞。ブルームでにじむ）
- Game のシェーダーから使う形は「Game のシェーダー（Assets/Shaders）」の節。glTF の材質の写し方は「モデル（glTF）」の節
- 簡易にしているところ: 環境の光は、既定では一様な色（空から作る形は 9e1c から。「空から作る環境の光（IBL）」の節）。直接光（平行光源、点光源、スポット）は、拡散と鏡面を足すだけで、拡散から鏡面に回った分を引かない（UE4・Filament・Unity の既定と同じ。半ベクトルのフレネルで拡散を弱めても、この分はほとんど減らない）ので、滑らかな面に浅い角で光が当たる所では、反射の合計が入った光より大きくなる（白い金属でない粗さ 0.05 の面に、面とほぼ平行な光（N·L = 0.1）が当たると約 1.6 倍）。鏡面のちらつきを抑える処理（法線の変化で粗さを上げる形など）は無い。透明の PBR（屈折、厚さ）、クリアコートなどの拡張、頂点の接ベクトル（glTF の `TANGENT`）は無い。光を当てない印を読むようにした Lit は、印の無い Material でも、前と比べて丸めの 1 段だけ違う画素が出ることがある（シェーダーの形が変わり、GPU のドライバーの計算の並べ方が変わるため）

## ポストエフェクト

カメラ（`Engine::CameraComponent`）のポストエフェクト（ブルーム、露出と出口の曲線（トーンマップ）、ディザ、FXAA。遮蔽（AO）は「遮蔽（AO）」の節）。場面は、効果と MSAA の有無によらず、いつも一度「場面の的」（16 ビット浮動小数の色。1 を超える明るさを残す）に描き、効果を掛けてから画面に出す（Engine の `SceneTargetPass` と `PostEffectPass`。9 の段の 9e1a から。前は、効果が全部 off で MSAA を切ったカメラは出力に直に描いていた）。既定は全部 off（露出 1、出口の曲線は切るだけ）。MSAA が 2 以上（既定 4x。「アンチエイリアス（MSAA）」の節）のときは、多重サンプルの色を 1 サンプルへ解決してから合成する。合成の順は「場面 + ブルーム → 露出 → 出口の曲線 → 彩度 → 粒 → ガンマ → ディザ → 画面」（FXAA が on なら「… → ディザ → 8 ビットの中間の的 → FXAA → 画面」）。

```cpp
Engine::CameraComponent& camera = mainCamera.AddComponent<Engine::CameraComponent>();
camera.SetBloomEnabled(true);             // ブルーム（明るい所を周りへにじませる）を使う（既定 false）
camera.SetBloomThreshold(1.0f);           // RGB の最大がこれを超えた分だけが光る（0 以上。既定 1 = 8 ビットの白）
camera.SetBloomIntensity(0.5f);           // にじみの強さ（0 以上。既定 0.5）
camera.SetBloomSoftKnee(0.5f);            // やわらかい膝（0〜1。既定 0 で硬い閾値。閾値 × この値の幅で、閾値の少し下から光り始める）
camera.SetExposure(1.0f);                 // 露出（0 以上。既定 1。いつも効く。ブルームの閾値と比べる明るさと、出口の曲線の前の色に掛ける倍率）
camera.SetToneMappingMode(Engine::ToneMappingMode::Shoulder); // 出口の曲線（None = 切るだけ（既定）、Shoulder = 肩、Filmic = 有理式の S 字）
camera.SetToneMappingShoulderStart(0.8f); // 肩の始まり（0〜1。既定 0.8。これ以下の色は変えない。1 なら 1 で切るだけ。Shoulder のときだけ使う）
camera.SetSaturation(0.8f);               // 彩度（0 以上。既定 1 で元の色、0 で灰色）
camera.SetFilmGrain(0.02f);               // 粒の強さ（0 以上。既定 0 で粒なし）
camera.SetOutputGamma(1.1f);              // 出口のガンマ（0 より大きい。既定 1。1 より大きいと暗い所が明るくなる）
camera.SetDitherEnabled(true);            // ディザ（8 ビットの縞を消す揺らぎ）を使う（既定 false）
camera.SetFxaaEnabled(true);              // FXAA（縁のぎざぎざを和らげる）を使う（既定 false）
```

- ブルームで光る物: 白より明るい所（光の強さを 1 より上げた面、Toon のスフィアの足し算、加算の粒の重なり、発光の強さを上げた Material（「資産（Assets）」の節の「Material の描き方（両面、切り抜き、半透明）」の「発光」）、足した後の色が 1 を超えた反射とリム（同じ節の「反射」と「リム」））。1 以下の色は光らない
- やわらかい膝: 膝の幅 = 閾値 × 膝。「閾値 − 膝」から「閾値 + 膝」の間を 2 次の曲線でつなぎ、閾値の少し下から光り始める（明るい所の縁が、急に切れずになだらかになる）。0 なら硬い閾値の式のまま（絵がビットまで同じ）
- 彩度・粒・ガンマ: 肩の曲線の後、ディザの前に、彩度（BT.601 の重みの灰色と混ぜる）→ 粒（画面に固定の -1〜1 の乱数 × 強さを足す。時間では動かない）→ ガンマ（1 / ガンマ 乗）の順に掛ける。既定の値（1、0、1）では式を通さない（既定の値のカメラの絵は、この 3 つの式を入れる前とビットまで同じ）
- 出口の曲線（`Engine::ToneMappingMode`）: どの方式も RGB の成分ごとに、露出を掛けた後の色に掛ける。`None`（既定）は何もせず、1 を超える値は 8 ビットの画面で 1 に切れる。`Shoulder`（肩）は、肩の始まり（既定 0.8）以下の値はそのままで、それより明るい値は 1 へ近づくようになめらかに縮める（白 1.0 は 0.926 に、1.5 は 0.994 になり、sRGB に直した後の 8 ビットでは約 1.56 から白）。1 を超えて切れていた面に階調が戻る代わりに、白が少し沈む（気になれば、肩の始まりを 0.9 にするか、露出で上げる）。`Filmic`（有理式の S 字 x(ax + b) / (x(cx + d) + e)）は、中間の灰色 0.18 を変えず、暗い所を少し沈め、明るさ 8 で白になる（定数は、灰色の傾き 1.2、0 での傾き 0.6、明るさ 8 で白、の決めから解いた値。写実の屋外向け）。どの方式も、曲線の後に sRGB の式で見た目の色に直してから、彩度・粒・ガンマ・ディザを掛ける
- 露出: 9e1a から、出口の曲線の方式によらず、いつも効く（前は「トーンマップの露出」で、トーンマップが on のときだけ効いた）。ブルームの抽出は、露出を掛けた明るさで閾値と比べ、にじみの色には露出を掛けない（合成が、場面とにじみの和に 1 回だけ掛ける）
- ディザ: 8 ビットに丸める前に、画素の位置だけで決まる ±1 段の揺らぎを足す（時間では揺れない）。ブルームの暈のようななだらかな所の縞が消える。ちょうど 0 と 1 の色（黒い輪郭線、白）は変えない
- FXAA: 合成の後に、輝度の差で縁を見つけ、縁に直角の向きへ少しずらして読み直して、斜めの縁のぎざぎざを和らげる（全画面のパス 1 つ。MSAA とは別の手法で、一緒にも使える。「アンチエイリアス（MSAA）」の節）。輝度は RGB から出し、アルファは変えない。縁の無い所（輝度の差が小さい所）の色は変えない。ディザは 8 ビットに丸める合成で掛け終わっていて、その ±1 段の揺らぎは FXAA が縁と見ない。1 px の輪郭線、目のハイライト、細かい模様、テクスチャの境も少しぼけるので、既定は off
- 描く順: PostEffectPass は粒の後、画面の 2D（SpritePass）の前（全体の並びは「資産（Assets）」の節の「Material の描き方（両面、切り抜き、半透明）」の「描く順」）。3D 空間の字（WorldText）、画面の 2D（UiImage）と字（UiText）、デバッグの線、ImGui の窓は効果の後に描くので、光らず、ディザと FXAA も掛からない。遮蔽（AO）が on のカメラは、粒の後、ポストエフェクトの前に `AmbientOcclusionPass` が場面の色に掛ける（「遮蔽（AO）」の節。暗くした所もブルームと出口の色の対象）
- 動作確認の DemoScene: MainCamera のブルーム（強さ 0.3。9e1a で 0.5 から下げた）とディザは on（出口の曲線は切るだけ、FXAA は off。ディザは空のなだらかな所の縞を消す。「空」の節）。G を押すと、膝 0.5、彩度 0.5、粒 0.03、出口のガンマ 1.2 の見本を入れ（色が薄くなり、細かい粒が出て、全体が明るくなり、にじみの縁がなだらかになる）、もう一度押すと既定に戻す。回る Marker の光る鼻（発光の強さ 1。「資産（Assets）」の節の「Material の描き方（両面、切り抜き、半透明）」の「発光」）、火花と、白より明るい面（Toon の球のハイライトなど）がにじむ。煙は光らない
- インスペクター（Debug 構成。窓はレーン T の T-2 で戻る）: CameraComponent の見出しに「ブルーム」「ブルームの閾値」「ブルームの強さ」「ブルームのやわらかい膝」、確かめ用の「ブルームだけを見る」（光る所だけを黒の上に出す。コピーの行には出さない）、「露出」「出口の曲線」（`None` / `Shoulder` / `Filmic`。コードの識別子なので訳さない）「トーンマップの肩の始まり」「彩度」「粒」「出口のガンマ」「ディザ」「アンチエイリアス（FXAA）」の欄が出る。「コードとしてコピー」には、ブルームの 4 行と、露出と出口の曲線の 3 行、彩度・粒・ガンマの 3 行、ディザの 1 行、FXAA の 1 行が、既定の値でも全部出る
- D3D12 の形（3 の段のレーン R の R-2）: 場面の的、ブルームの段 5 つ、FXAA の中間の的は `Engine::RenderTarget`。段を描く前に、読む的を PIXEL_SHADER_RESOURCE へ遷移させ、`RenderContext::BindTarget` が、描く的の RENDER_TARGET への遷移と一緒に 1 回の `ResourceBarrier` で出してから、描く先に置く（D3D11 の「描く先から外してから入力に置く」の代わり）。t5 と t6 の表は、読む的を読む状態にした後に置く。休む状態は決めず（使わなかった的は、作った時の描く状態のまま残る）、読む側がいつも Tracker で PIXEL_SHADER_RESOURCE へ遷移させてから表に置く。PSO の鍵の形式とサンプルの数は、今の描く先（`RenderContext::GetTargetColorFormat` / `GetTargetDepthFormat` / `GetTargetSampleCount`）から取るので、不透明と透明の物は、場面の的に描くので（9e1a からは、効果と MSAA の有無によらず、どのカメラも）、場面の的の形式（R16G16B16A16_FLOAT と D24_UNORM_S8_UINT）とサンプルの数の PSO で描く。場面の的は背景の色を最適な消す値に持つので（違う色で消すと、デバッグレイヤーが #820 の WARNING を出す）、背景の色を変えたフレームだけ作り直す（1920 × 1080 の 1 サンプルで約 25 MB、4x で約 100 MB。背景の色を毎フレーム変えると、毎フレーム作り直すので重い）
- 簡易にしているところ: 効果はブルーム（やわらかい膝を含む）、露出と出口の曲線、彩度・粒・ガンマ、ディザ、FXAA だけ（被写界深度、TAA、自動の露出などは無い。MSAA は「アンチエイリアス（MSAA）」の節）。色は線形の値で計算する（「色の扱い（線形の色と HDR）」の節）。出口の曲線が切るだけか、肩の始まりが 1 なら、最後は 8 ビットの画面で 1 に切れる。にじみの段の数（5）と広がりは固定。抽出と縮小が読む値の上限（64。1 画素の大きな値が広く光らないように）は、露出を掛ける前の値に掛かるので、露出を小さくした絵では、とても明るい物（場面の値が 64 を超える物）のにじみが頭打ちになる（9e2 の空と太陽で見直す）。小さく明るい物が動くと、光がちらつくことがある。場面はいつも場面の的（16 ビット）に描くので、透明の物と加算の粒の重なりの色は、1 で切られずに混ざる。ImGui の後に Game が足したパスは、場面の深度を使えない（場面の深度は場面の的の中にある）。ディザの 1 段は 8 ビットの裏のバッファと FXAA の中間の的（どちらも R8G8B8A8_UNORM）の物で、形式を変えたら直す。FXAA の閾値と細部のぼかしの強さと、縁を探す歩数（10 歩と推測 8）は固定。FXAA を使わないカメラも、中間の的（裏のバッファと同じ大きさ。1920 × 1080 で約 8 MB）を持つ
- 効果を足すときの形: 近くの画素を出口の色の前の値（1 を超える値を含む）で読む効果は合成の前の段に、画素ごとの効果は合成のピクセルシェーダー（出口の色の前）に足す。出口の色を掛けた後の 8 ビットの色で近くの画素を読む効果は、FXAA と同じく 8 ビットの中間の的を挟んで合成の後に置く。場面の色は線形の値で、合成の出口で sRGB に直すので（9e1a。「色の扱い（線形の色と HDR）」の節）、効果は合成の前（線形の値）か、出口の後（見た目の色）のどちらで掛けるかを決めて置く

## 自動の露出と夜の青み

カメラ（`Engine::CameraComponent`）の 2 つのポストエフェクト（9e5c）。どちらも既定は off で、off の間は絵が変わらない（9e5c の前とビットまで同じ）。

```cpp
Engine::CameraComponent& camera = mainCamera.GetComponent<Engine::CameraComponent>();
camera.SetAutoExposureEnabled(true);    // 自動の露出（既定 false）。場面の明るさを測って、露出の倍率をゆっくり合わせる
camera.SetAutoExposureMinScale(0.125f); // 倍率の下限（0 より大きく 1 以下。既定 0.125 = 3 段暗く）
camera.SetAutoExposureMaxScale(8.0f);   // 倍率の上限（1 以上。既定 8 = 3 段明るく。暗い場面でも、これより明るくしない）
camera.SetAutoExposureSpeedUp(3.0f);    // 明るくなる速さ（0 以上。既定 3。1 秒あたりの、倍率の log2 の差を縮める割合。0 ならすぐ合わせる）
camera.SetAutoExposureSpeedDown(1.0f);  // 暗くなる速さ（同じ。既定 1）
camera.SetNightTintStrength(0.8f);      // 夜の青みの強さ（0〜1。既定 0 で色を変えない）
camera.SetNightTintColor(Engine::Vector3(0.6f, 0.7f, 1.0f)); // 青みの色（見た目の色。既定 (0.6, 0.7, 1.0)）
camera.SetNightTintStart(0.05f);        // 青みが始まる明るさ（露出の前の明るさ。既定 0.05）
camera.SetNightTintFull(0.005f);        // 全部青みになる明るさ（既定 0.005。その間は明るさの log2 でなめらかにつなぐ）
```

- 自動の露出の測り方: `PostEffectPass` が、MSAA を解決した後、ブルームと合成の前に、計算シェーダーを 2 回流す。1 回目（`AutoExposureCellsCS`）は、画面を 64 × 36 の枠に分け、枠の中の 4 × 4 の点の明るさ（Rec.709 の重み）の log2 を平均する。2 回目（`AutoExposureAdaptCS`）は、全部の枠の平均から目標の倍率（中間の灰色 0.18 ÷ 平均の明るさ。上限と下限で切る）を出し、今の倍率を目標へ近づける。明るさは下限 1e-4 で守る（真っ黒の画素の log2 で壊れない）
- 倍率の持ち方と掛け方: 倍率は、視点ごと（Game と Debug の Scene の窓）の小さなバッファ（`Engine::GpuBuffer`）に、フレームをまたいで持つ（読み戻さない）。ブルームの抽出と合成が、手の露出（`SetExposure`）に掛ける（手の露出は「補正」として残る）。on にした最初のフレームと、前のフレームにその視点を描かなかったフレームは、すぐ合わせる。MSAA の解決の重みは、手の露出だけで決める（解決は測る前なので）
- 夜の青み: 合成で、露出を掛ける前の明るさが「始まる明るさ」より暗い所ほど、色を薄くして、同じ明るさの青みの色へ寄せる。露出の前の明るさで決めるので、自動の露出が夜を明るくしても、夜の色は残る
- 式の写しと確かめ: 決まった値と合わせる式は `Source/Engine/Render/AutoExposure.h`（GPU の式は `EngineAssets/Shaders/AutoExposure.hlsli`。式を変えたら両方を直す）。合成とブルームの抽出が読む所は `PostEffectExposure.hlsli`
- Debug の窓: 「光」の窓の見出し「自動の露出」に、視点ごとの今の倍率と平均の明るさ（数フレーム遅れて読み戻した値。`RenderSystem::RegisterDebugReadback`）。インスペクターでは、カメラの欄の「自動の露出」と「夜の青み」の組
- 見本（動作確認の DemoScene。Release でも効く）: N（`ToggleDarkRoom`）で、カメラを囲む窓の無い部屋（6 枚の壁）と、床の上の箱と、カメラの横の懐中電灯（スポット）を出す・消す。出す間は、カメラの自動の露出と夜の青み（強さ 0.8）を入れる（消すと戻す）。部屋の中は、壁の影で太陽の光が当たらず、環境光と懐中電灯だけ。自動の露出が暗さに合わせて明るく見せ（出した最初のフレームは、すぐ合わせる）、夜の青みで暗い壁が青みを帯びる。ゆっくり合わせる様子は、出したまま「光」の窓やインスペクターで速さや懐中電灯を変えると見える
- 簡易にしているところ: 平均は明るさの log2 の平均（画面の中の小さな強い光に、少し引っ張られる。明るい端と暗い端を捨てるヒストグラムは使っていない）。測る点は 64 × 36 × 16 個で、画素を全部は読まない

## アンチエイリアス（MSAA）

場面の物の縁（物の輪郭、輪郭線の殻の外の縁と本体との境）のぎざぎざを、多重サンプル（MSAA）で消す（9 の段の 9aa）。場面の的を、1 画素に複数のサンプルを持つ的にして描き、ポストエフェクトの前に 1 サンプルへ解決する。線や縁をぼかさずに、縁の画素だけが、覆われた割合の色になる。既定は 4x（1 画素に 4 サンプル）。描き方の設定で、全部のカメラに同じ数が効く。

```cpp
Engine::RenderSystem& renderSystem = application.GetRenderSystem();  // Engine::Application（GameMain から）
renderSystem.SetMsaaSampleCount(8);                                  // 1、2、4、8（1 は MSAA なし。フレームの外で呼ぶ。この GPU が扱えない数は、扱える数に下げて Warn）
const std::uint32_t sampleCount = renderSystem.GetMsaaSampleCount(); // 今の数（下げた後の数）
const bool canUse8x = renderSystem.IsMsaaSampleCountSupported(8);    // 起動のときに調べた印（場面の的の色と深度の形式の両方で扱えるか）
```

- 設定: 起動のときの数は、`settings.json` の `graphics.msaa`（無ければ `ApplicationSettings::m_msaaSampleCount`。既定 4。「セーブとロード（JSON、設定ファイル、利用者のフォルダ）」の節）。1・2・4・8 のほかの数は収めて Warn（16 は 8、3 は 2）。GPU が場面の的の形式（R16G16B16A16_FLOAT と D24_UNORM_S8_UINT）で扱えない数は、起動のときに、それ以下で扱える一番大きい数に下げて Warn。`SetMsaaSampleCount` で変えた数は、`Application::SaveSettings()` が書く（見本の GameMain は、終了のときと「設定を保存」）
- 見本: Debug 構成の「編集 > プロジェクトの設定」の「品質」で、1x / 2x / 4x / 8x を選ぶ（この GPU が扱えない数は選べない）。「窓 > 分析 > プロファイラー」に、解決の GPU の時間（`MsaaResolve`。遮蔽（AO）が on なら `MsaaDepthResolve` も）が出る
- 仕組み: `SceneTargetPass` が、場面の的（色 R16G16B16A16_FLOAT、深度 D24_UNORM_S8_UINT）を多重サンプルで作り、不透明の物・空・輪郭線・混ぜて描く物・粒をそこへ描く。`PostEffectPass` の頭で、1 サンプルの色の的へ解決し（`SceneTargetPass::ResolveColor`）、ブルームの抽出と合成はそれを読む。出力（裏のバッファと、Debug 構成の最後の的）と、そこに描く UI・字・デバッグの線・ImGui は 1 サンプルのまま。場面はいつも場面の的に描く（9e1a から。フリップモデルの裏のバッファは、多重サンプルにできない）
- 自作の解決（`EngineAssets/Shaders/MsaaResolvePS.hlsl`。全画面の三角形 1 つ）: 画面に出る色に合わせて平均する（場面の色は線形の値。9e1a から）。出口の曲線が切るだけか肩のカメラは、サンプルの色に露出を掛けて 0〜1 に切り（画面に出るときに切られる範囲）、その平均を露出で割って戻す。1 を超える分（ブルームの元）と 0 より下の分は、全部のサンプルに共通な分だけを足し戻す。出口が S 字のカメラは、サンプルの色に露出を掛けて S 字を掛け（白の明るさ 8 までに収めて）、その平均を S 字の逆で戻す（サンプルごとに曲線を掛けて平均した色と同じ。8 を超える分と 0 より下の分は、上と同じく共通な分だけを足し戻す）
  - 場面の色は線形の値（光の量。9e1a）なので、0〜1 に切った値の平均がそのまま光の量の平均になる（白と黒が半々の画素は 0.5 で、画面の値で約 0.74。9aa の、ガンマの値を光の量に直して平均した式とほぼ同じ線の重さ）。光の量で平均するので、暗い輪郭線が太く重く見えたり、明るい細い線（リム）が暗く途切れて見えたりしない（線が画素の境をまたぐ所でも、またがない所でも、線の重さが同じに見える）
  - 1 を超える値のまま平均すると、明るい物（Toon のハイライト、光る面、加算の粒の重なり）の縁の画素がほとんど白になり、縁の段が残る。0〜1 に切ってから平均するので、明るい物の縁もなめらかになる。全部のサンプルが同じ色の画素は、その色のまま（1 を超える値も残り、ブルームの元になる）
  - D3D12 の決まった解決（`ResolveSubresource`）は使わない（1 を超える値も切らずに平均するので、明るい物の縁が白く残る。出口の曲線にも合わせられない）
- 遮蔽（AO）: AO のレイ生成は 1 サンプルの深度を読むので、AO が on のフレームだけ、深度のサンプル 0 を 1 サンプルの深度の的へ写す（`MsaaDepthResolvePS.hlsl`。`SV_Depth` に出す。`SceneTargetPass::ResolveDepth`）。遮蔽は、多重サンプルの場面の的の、画素の全部のサンプルに同じ値を掛ける。AO を使えない GPU（DXR が無い）では、深度の解決の的を作らない
- 切り抜き（`Engine::AlphaMode::Cutout`）: 多重サンプルの的では、不透明の切り抜きの Material を、アルファ・トゥ・カバレッジで描く（PSO の `AlphaToCoverageEnable`）。ピクセルシェーダーは、`clip` で捨てる代わりに、画素の中心が穴の縁から何画素だけ内側にあるか（アルファと境目の差 ÷ アルファの 1 画素あたりの変化 `fwidth`）から、縁の上で 0.5、半画素だけ内側で 1 になる A を出し（`AlphaCutout.hlsli` の `ApplyAlphaCutoutPS`）、D3D12 が、画素のサンプルのうち、その割合だけの数を覆う。穴の縁が、サンプルの数の段（4x なら 5 段）でなめらかになる。アルファが画素の中でほとんど変わらない所は、`clip` と同じく、境目以上なら全部を覆う。1 サンプルの的と、影の切り抜きは、今までどおり `clip`
- 陰の中の硬い境: MSAA は、ピクセルシェーダーを画素に 1 回しか走らせないので、三角形の縁でない境（反射の硬い段、リムの段、トゥーンのランプの明暗の境）は消せない。これらは、画面の上の値の変化（平行光源の分は `fwidth`。点光源とスポットの分は、光のループの中で `fwidth` を使えないので、隣の画素の値との差。「たくさんの光（クラスター）」の節）から、境の前後を 1 画素ほどの幅でつなぐ（`Highlight.hlsli` の `ComputeEdgeStepPS`・`ComputeEdgeStepWithWidthPS` と、`ToonPixel.hlsli` の `SampleToonRampPS`。MSAA を切っても効く）
- FXAA（カメラごと。「ポストエフェクト」の節）とは別の手法で、一緒にも使える（MSAA で消えない、テクスチャの絵の中の境やレイの影の縁も和らげるが、細い線は少しぼける。既定は off のまま）
- 重さ（DemoScene、1920 × 1080、Release、VSync off。GPU の 1 フレームの時間。2026-11-11 に測った数）: RTX 4060 Laptop は、1x が約 0.4〜0.5 ms、4x が約 0.8 ms、8x が約 0.9 ms（解決は 0.1〜0.3 ms。遮蔽（AO）が on のときの深度の解決は 0.04〜0.05 ms）。内蔵の GPU（Intel Iris Xe）は、1x が約 7.9 ms、2x が約 11.6 ms、4x が約 14.1 ms、8x が約 21.4 ms（解決は 4x で約 2.6 ms、8x で約 4.2 ms。GPU の時間だけで決まるなら、毎秒のフレームは、およそ 127、86、71、47）。内蔵の GPU では、4x で描画の時間が 2 倍近くになるので、重いときは `graphics.msaa` を 2 か 1 に下げる
- メモリ（1920 × 1080）: 4x の場面の的は、色 約 66 MB + 深度 約 33 MB（1 サンプルは約 17 MB + 8 MB）。解決の的は、色 約 17 MB + 深度 約 8 MB。8x は、場面の的が 4x の 2 倍
- D3D12 の形: 多重サンプルの的は、資源の `SampleDesc.Count` を立てて作る（`RenderTargetDesc::m_sampleCount`。GPU がその形式とその数を扱えるかは、`CheckFeatureSupport` の `D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS` で確かめる。`GraphicsDevice::IsMultisampleSupported`）。RTV と色の SRV は、資源の形から多重サンプルのビューになる。深度の DSV と SRV は、ビューの次元を `TEXTURE2DMS` にする（シェーダーは `Texture2DMS` を `Load` で読む）。PSO の `SampleDesc` は、描く先と同じ数でなければ描けない（デバッグレイヤーが Draw ごとに誤りを出す）ので、PSO の鍵にサンプルの数を入れ（`PipelineStateKey::m_sampleCount`）、鍵を作る所は、形式と一緒に、今の描く先から取る（`RenderContext::GetTargetSampleCount`）。数を変えると、場面の物を描く PSO は、次に描くときに新しい数で作る（起動のときに作っておくのは、起動のときの数の分）。解決は、多重サンプルの色を PIXEL_SHADER_RESOURCE へ遷移させて読み、次のフレームで場面の的を描く先に置くとき（`RenderContext::BindTarget`）に RENDER_TARGET へ戻る
- 動作確認の DemoScene: 既定の 4x で、手前の球と人形の輪郭線、箱の縁、格子の箱の穴の縁がなめらかになる。「編集 > プロジェクトの設定」の「品質」で 1x にすると、ぎざぎざに戻る。LT12 の絵の基準は `shots12_9aa_*`（4x）と `shots12_9aa_1x`（MSAA を切った形）
- 壊して確かめたこと（手元の道具の `tests/scripts/break09aa.py`。Debug、GPU ベースの検証 on、4x。7 件とも見込みどおり。どれも確かめた後に戻した）
  - 描く部品の PSO の鍵にサンプルの数を入れない（多重サンプルの的に 1 サンプルの PSO で描く）: 場面の物を描くたびに、`D3D12 ERROR #614 (category 9): ID3D12CommandList::DrawIndexedInstanced: The render target sample desc in slot 0 does not match that specified by the current pipeline state.(pipeline state = count 1 quality 0, render target view = count 4 quality 0, ...)` と、深度の DSV の同じ文の `#616` が出て、その物は描かれない（40 秒で 88,784 回ずつ）
  - 色の解決の前に、多重サンプルの色を読む状態へ遷移させない: GPU ベースの検証が `D3D12 ERROR #1358 (category 9): GPU-BASED VALIDATION: Draw, Incompatible texture barrier layout: Resource: ...:'SceneTargetColor', ..., Layout: D3D12_BARRIER_LAYOUT_RENDER_TARGET(0x2), Shader Stage: PIXEL, ..., Shader Code: ...MsaaResolvePS.hlsl(31,30-30)` を、解決のたびに出す
  - `settings.json` の `graphics.msaa` に 16 を書く: Warn「`settings: graphics.msaa 16 is not 1, 2, 4 or 8 and 8 is used.`」を 1 行出して、8x で起動する
  - 解決の式を、値のままの平均にする（0〜1 に切らず、光の量にも直さない。D3D12 の `ResolveSubresource` と同じ）: 文は出ない。4x の絵の 3.6〜4.0 % の画素が変わり、明るい黄色の球（1 を超える値）と暗い輪郭線の縁の画素が、橙の色の付いた画素か白のまま残って、縁に段が戻る
  - 遮蔽（AO）を on にして、深度の解決を外す（多重サンプルの深度を、そのまま読む）: GPU ベースの検証が `D3D12 ERROR #940 (category 9): GPU-BASED VALIDATION: Dispatch, SRV resource dimensions differs from that expected by shader: SRV Dimension Expected: D3D12_SRV_DIMENSION_TEXTURE2D, SRV Dimension In Descriptor: D3D12_SRV_DIMENSION_TEXTURE2DMS, ..., Shader Code: ...AmbientOcclusionBlurCS.hlsl(23,25-25)` を出す（深度を読むぼかしの計算シェーダー）
  - 解決の PSO を作れない形にして、4x で起動する: Warn「`the post effect scene target cannot be created with 4 samples at startup; post effects and MSAA are skipped until the size, the clear color or the sample count changes.`」を 1 行出して起動を続け、効果と MSAA を飛ばして出力に直に描く（Error は出ない）
  - 走らせながら、90 フレームごとに数を替える（4 → 1 → 8 → 2 → …。AO も on）: 75 秒で 65 回替えて、Warn も Error も出ない（替えるたびに Info「`MSAA: <数>x for the scene target.`」）
- 簡易にしているところ: 解決は、画素の中のサンプルだけを平均する（隣の画素のサンプルは使わない）。解決の式は出口の曲線に合わせる（出口の色の扱いを変えるときは、解決の式も見直す。肩の曲線では、どのサンプルも露出後 1 以上の縁が暗い側の色になる。差は小さく、肩の始まり 0.8 で 3.0 と 1.0 の半々の画素は 247 / 255、理想は 251）。半透明の混ぜとテクスチャの拡大は、値のままの平均なので、MSAA の縁だけ混ぜ方が違う。深度の解決はサンプル 0 だけなので、物の縁の画素の遮蔽（AO）が 1 画素ずれることがある。ピクセルシェーダーの中の縁（レイの影の縁、Game のシェーダーが `clip` で開けた穴（見本の溶ける表現）、テクスチャの絵の中の境）は、MSAA では消えない。混ぜて描く物と粒は、三角形の縁だけがなめらかになる。Unlit は切り抜きを見ない（多重サンプルの的でも不透明のまま描く）。Game のシェーダーが自分で `clip(albedo.a - g_alphaCutoff)` するだけだと、多重サンプルの的の切り抜きの Material で、A が 1 より小さい所が薄く見える（`ApplyAlphaCutoutPS` を呼ぶ。「Game のシェーダー（Assets/Shaders）」の節）。大きい窓の 8x などで的を作れないとき（GPU のメモリが足りないなど）は、Warn を出して、作り直せるまで効果と MSAA を飛ばす（数は下げないので、「描画」か settings.json で下げる。起動のときも同じで、起動は止めない）。数はカメラごとには変えられない。時間をまたぐ手法（TAA）は無い（動かしたときの、細い物のちらつきは残る）。描く解像度の倍率（8d）とは別の設定。場面は MSAA を切っても 16 ビットの場面の的に描く（9e1a から）

## 遮蔽（AO）

カメラ（`Engine::CameraComponent`）の遮蔽（AO。アンビエントオクルージョン）を on にすると、場面の物を描いた後、ポストエフェクトの前に、物の接する所と隅（光が届きにくい所）を暗くする（Engine の `AmbientOcclusionPass`。7 の段の 7c-2）。DXR の専用のパイプライン（状態オブジェクト、シェーダーテーブル、`DispatchRays`）の見本で、場面の的の深度から画素ごとの位置と法線を作り、レイ生成のシェーダーが法線の半球に短い光線を数本飛ばし、半径の中で何にも当たらなかった割合（ミスのシェーダーが返す）をぼかして、場面の色に掛ける。既定は off で、off のカメラの絵は前と同じ。DXR の GPU（DXR の段 1.1 以上。この PC では RTX 4060）だけで、無い GPU（内蔵の Intel）では Warn を 1 回出して off として描く。

```cpp
Engine::CameraComponent& camera = mainCamera.AddComponent<Engine::CameraComponent>();
camera.SetAmbientOcclusionEnabled(true);  // 遮蔽（AO）を使う（既定 false。DXR の GPU だけ）
camera.SetAmbientOcclusionRadius(1.0f);   // 光線の長さ（m。0 より大きい。既定 1。これより近い物だけが遮る。物の大きさの程度にする）
camera.SetAmbientOcclusionStrength(1.0f); // 暗くする割合（0〜1。既定 1。1 で遮られた所が黒まで）
camera.SetAmbientOcclusionRayCount(4);    // 画素ごとの光線の数（1〜16。既定 4。多いほどなめらかで重い）
```

- 遮る物: 不透明の列の全部の物（影を落とさない印の物も。半透明の物と粒は遮らない）。切り抜きの Material は塗りつぶしとして遮る（any hit のシェーダーを持たない見本の簡略）。スキンの人形は、動いた形で遮る（7c-1 の BLAS）
- 暗くなる物: 場面の色（不透明の物、空の上の輪郭線、透明の物、粒を描いた後の色）に掛けるので、透明の物と粒の上にも掛かる。空（深度が 1 のまま）は暗くならない。ポストエフェクトの前なので、暗くした所もブルームと出口の色の対象
- 光線の向き: 法線は深度から作る（左右と上下のそれぞれで、深度の差の小さい方の隣の位置との外積。画面の端の画素は、的の外の隣を候補にしない。外積が 0 ならカメラへ向く法線）。画素の位置だけで決まる 4 × 4 の模様で散らし、時間では動かさない（撮った絵が決まる。動かしても尾を引かない）。ぼかしは 4 × 4 の箱で、深さ（ビューの深さの差が半径の 1/4 より小さい画素）だけを平均する（物の縁をまたいでぼかさない）
- 動作確認の DemoScene: 既定は off。O を押すと MainCamera の AO が on / off になる（Release でも）。on にすると、球の下の地面、積んだ箱の間、人形の足元、格子の箱の中が暗くなる。LT12 の `tests/patches/shot12_ao.patch` が AO を on にして撮る（基準 `shots12_9aa_ao`。RTX。9aa の前の基準は `shots12_7c2_ao`）
- インスペクター（Debug 構成）: CameraComponent の見出しに「遮蔽（AO）」「AO の半径」「AO の強さ」「AO の光線の数」と、確かめ用の「AO だけを見る」（遮蔽を白黒で出す。コピーの行には出さない）が出る。「コードとしてコピー」には、AO の 4 行が既定の値でも全部出る
- D3D12 の形（7 の段の 7c-2）: 専用のパイプラインは、PSO ではなく状態オブジェクト（`ID3D12StateObject`。`ID3D12Device5::CreateStateObject`）で作る。サブオブジェクトは、DXIL のライブラリ（`AmbientOcclusionLib.cso`。`lib_6_6`。`[shader("raygeneration")]` と `[shader("miss")]` の関数を export する）、シェーダーの無い空のヒットグループ（光線は `RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_CLOSEST_HIT_SHADER` で、当たってもどのシェーダーも呼ばない）、シェーダーの設定（ペイロード 4 バイト、属性 8 バイト）、パイプラインの設定（再帰 1）、大域のルートシグネチャ（計算のルートシグネチャ。ルート CBV 1 本（b11 の `AmbientOcclusionCB`）+ `CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED`。深度、TLAS、AO の的は枡の番号で `ResourceDescriptorHeap` から引くので、記述子テーブルも局所のルートシグネチャも無い）。シェーダーテーブルは、アップロードのヒープのバッファ 1 本（192 バイト。レイ生成 0、ミス 64、ヒットグループ 128。記録は `GetShaderIdentifier` の 32 バイトだけ。表の頭は 64 の倍数、記録の幅は 32 の倍数）に起動で 1 回書く（`TraceRay` の幾何ごとのヒットグループの番号の倍率は 0。記録が 1 つなので、サブメッシュが 2 つ以上の BLAS に当たっても表の外を指さない）。AO の定数（`AmbientOcclusionCB`。b11）は、フレームごとにアップロードのリングの今の区画から切り出す。切り出す前に区画の残りを数え、自分の 1 枠と後のポストエフェクトの 1 枠（256 バイト × 2）に足りなければ、そのフレームは AO を描かない（Warn を 1 回。粒が区画の終わりに残す定数の 1 枠を、間に入った AO が使わないように）。フレームでは、場面の的の深度（多重サンプルなら、解決した深度の的。9aa）を `NON_PIXEL_SHADER_RESOURCE` へ、生の AO（R8_UNORM。UAV を許すテクスチャ）を `UNORDERED_ACCESS` へ遷移させ、`SetComputeRootSignature` → `SetPipelineState1` → `SetComputeRootConstantBufferView` → `DispatchRays`（幅 × 高さ）→ 生の AO を読む状態に、ぼかした AO を書く状態にして、ぼかしの計算シェーダー（`AmbientOcclusionBlurCS`。同じルートシグネチャ）を `Dispatch` → ぼかした AO を `PIXEL_SHADER_RESOURCE` にして場面の的を描く先に置き直し、番号 5 に置いて、掛け算のブレンド（`BlendStateType::Multiply`。描く先 × 出した色）の全画面の三角形（`AmbientOcclusionApplyPS`）で掛ける。AO の的の遷移は `ResourceStateTracker` で張る（テクスチャはバッファと違って減衰しない）。場面の TLAS は 7c-1 の `RaytracingScene` が作る物で、レイの影が off でも AO が on なら作る。F5 の読み直しに入るのは掛ける PS だけ（ライブラリと計算シェーダーは表に無いので、直したらビルドして起動し直す）
- MSAA（9aa）: 場面の的が多重サンプルのときは、深度のサンプル 0 を 1 サンプルの深度の的へ写してから読む（遮蔽は 1 サンプルで求め、多重サンプルの場面の色に掛ける。「アンチエイリアス（MSAA）」の節）
- 空から作る環境の光（9e1c）との組み合わせ: AO は、光を足し終えた場面の色の全体に掛ける（環境の光だけを遮る形ではない）ので、環境の光が on でも off でも同じように暗くなる。環境の光を on にすると、陰の所が空の色で明るくなる分、物の接する所の暗さが目立ちやすい。材質ごとの遮蔽（PBR の遮蔽のテクスチャ。「PBR（金属と粗さ）と法線マップ」の節）は別の物で、環境光か環境の光にだけ掛かる
- 暗さの見え方（9 の段の 9e1a から）: AO は線形の色（光の量）に掛けるので、同じ強さでも、色をガンマのまま計算していた前より暗さが薄く見える（0.5 を掛けた所は、画面の値で約 0.73〜0.75 倍）。光の量としては正しい見え方なので、掛け方（指数など）は足していない。暗くしたいときは、強さを上げるか、光線の長さ（半径）を伸ばす
- 簡易にしているところ: 光線の数は画素ごとに 1〜16 本で、ぼかしは 4 × 4 の箱 1 段（遮蔽の縁は 4 画素ほどぼける。光線が少ないと模様が残る）。透明の物と粒の上にも掛かる（場面の色に掛けるため）。切り抜きは塗りつぶしとして遮る。半透明の材質のサブメッシュを持つ Mesh は、そのサブメッシュも遮る（幾何の表を読まないため）。AO は線形の色に掛ける（上の「暗さの見え方」）。カメラの「AO だけを見る」は、遮蔽の値を場面の的に色として書くので、合成の sRGB の直しが掛かり、値より明るい灰色で出る（0.5 は約 0.735。途中の的の窓の `AmbientOcclusionBlurred` は値のまま出る）。AO の的は画面と同じ大きさ（1920 × 1080 で約 2 MB × 2）。光線の向きの模様は固定で、時間で積まない（動いても尾を引かないが、少ない本数ではざらつく）

## 空

カメラ（`Engine::CameraComponent`）と同じ GameObject に `Engine::SkyComponent` を付けると、そのカメラの背景が、光の向きにそろった太陽のある空になる（Engine の `SkyPass`）。空は、前もって計算シェーダーで作る大気の表（Rayleigh・Mie・オゾンの吸収と多重散乱。カメラの高さで空が変わる）を画素ごとに引く。地平線より下は、地面の色を反射率にした大気の色。星と月、遠くの物の霞（`AtmospherePass`）もある（下の「大気の表」）。SkyComponent の無いカメラと、SkyComponent を止めたカメラは、背景の色（`CameraComponent::SetClearColor`）の 1 色のまま（絵は前と同じ）。

```cpp
Engine::GameObject& mainCamera = CreateObject("MainCamera");
mainCamera.AddComponent<Engine::CameraComponent>();
Engine::SkyComponent& sky = mainCamera.AddComponent<Engine::SkyComponent>();
sky.SetSunSize(0.04f);                                       // 太陽の大きさ（0〜1。既定 0.04。0 で太陽の円はほぼ見えない）
sky.SetSunSizeConvergence(5.0f);                             // 太陽の集まり（1〜10。既定 5。大きいほど円が小さい）
sky.SetAtmosphereThickness(1.0f);                            // 大気の厚さ（0〜5。既定 1。大きいほど散乱が強く、夕方の赤みが強い）
sky.SetSkyTint(Engine::Vector3(0.5f, 0.5f, 0.5f));           // 色味（各成分 0〜1。既定 0.5 の灰色。散乱の波長をずらして空の色を変える）
sky.SetGroundColor(Engine::Vector3(0.369f, 0.349f, 0.341f)); // 地面の色（ガンマの値。0 以上。既定は暗い灰褐色。大気の表の地面の反射率）
sky.SetExposure(1.3f);                                       // 空と地面の色に掛ける露出（0〜8。既定 1.3。太陽の円には掛けない）
```

- 太陽: 向きは光（`Engine::LightComponent`。Scene が使う最初の動いている平行光源）の向きの逆、色は光の色 × 強さ（LightComponent の無い場面は既定の光。点光源とスポットだけで平行光源の無い場面は、光の色が 0 なので太陽の円は消え、空の散乱は残る）。SkyComponent は太陽の向きと色を持たない（陰、影、空の太陽が必ず合う）。太陽を低くすると、空は朝夕の色になり、地平線より下に行くと暗くなる。光が暗くても、太陽の円は見える明るさにする（光の色の長さを 0.25〜1 に収めて割る）
- 描く順: SkyPass は不透明の物の後、輪郭線の前（全体の並びは「資産（Assets）」の節の「Material の描き方（両面、切り抜き、半透明）」の「描く順」）。深度が消したときのまま（何も描かれていない）の画素だけを、遠い面に塗る（物の後ろの画素は計算しない）。空は深度を書かないので、輪郭線（色の A が 1 未満の物も）、透明の物、粒は、空の上に混ざる。デバッグの線と ImGui の窓は、その後に描く
- D3D12 の形（3 の段のレーン R の R-3）: SkyPass は、鍵（Sky、`CullBack`、`ReadOnly`、`Opaque`、三角形、今の描く先の形式）の PSO（起動時の表で作る）で、頂点バッファを置かずに全画面の三角形を 1 つ描く（`DrawInstanced(3, 1, 0, 0)`。`SkyVS` が `SV_VertexID` から z = w の遠い面に作る）。空の値（SkyCB。176 バイト）は、空が on の視点を描くたびに（ふつうはフレームに 1 回。Debug で編集用の視点も描くフレームは視点ごとに。8c-2）、アップロードのリングに書いてルート CBV（b7）に置く。D3D11 版のように、描いた後に深度の状態を既定へ戻すことはしない（状態は PSO の中にあり、後のパスは自分の PSO を置く）。空が off のフレームの SkyPass は、D3D12 を 1 回も呼ばずに戻る（コマンドリストに積まれるのは、RenderSystem がパスを囲むマーカーの対だけで、PIX では中身の無い `SkyPass` の区切りになる。「パス名のマーカー」の節）
- 明るさ: 空の色は線形の値で出す（9e1a から。前は中を 2 乗で近似した線形で計算し、最後に平方根でガンマに戻していた。地面の色は sRGB の式で線形に直して大気の表に渡す）。太陽の円は 1 を超えるので、場面の的に残ってブルームで光り、出口の曲線が肩か S 字なら縮む。切るだけなら 8 ビットの画面で 1 に切れる。空のなだらかな所は 8 ビットで縞が出やすいので、カメラのディザを on にするとよい（「ポストエフェクト」の節）
- 動作確認の DemoScene: MainCamera に SkyComponent を付け、地面の色を背景の色に近い明るい青みの灰色にしている（`DemoScene.cpp` の `kSkyGroundColor`。黒に近い輪郭線と暗い物が埋もれないように）。読み込んだときの視点では、空は上の端の帯だけで、背景の大半は地平線より下の地面の色（カメラを上へ向けると青い空が見える）。カメラのディザも on
- インスペクター（Debug 構成）: SkyComponent の見出しに「太陽の大きさ」「太陽の集まり」「大気の厚さ」「空の色味」「地面の色」「空の露出」の欄と、「環境の光（空から作る）」のチェック（on のときは、その下に「環境の光の強さ」。9e1c）が出る（色の欄は 0〜1）。見出しのチェックを外すと、背景の色の 1 色に戻る（環境の光も使わない）。「コードとしてコピー」には、見えている欄の行（既定で 16 行。環境の光の強さ、太陽の向き、月の値は、その印が on のときだけ）が、既定の値でも全部出る。下の「大気の表」の欄も同じ見出しに出る
- 簡易にしているところ: キューブマップの空と雲は無い（雲は 9e2w の b）。写実寄りなので、アニメ調の場面では、色味、地面の色、露出で寄せる。太陽の円とその周りの光は、地平線で切れる（太陽が地平線の近くにあると、円が地平線で欠ける）。空の色から作る環境の光は、既定では off（環境光は LightComponent の値。on にする形は「空から作る環境の光（IBL）」の節。9e1c）。色は線形の値で計算する（9e1a から。「色の扱い（線形の色と HDR）」の節）。9e2w の a⑥ までは、大気の散乱の簡易形（Unity の Skybox-Procedural の式）の空が既定で、大気の表の空は欄で選ぶ形だった（その式と on と off の欄 `SetAtmosphereEnabled` は消した。前のファイルの欄 `physicalAtmosphere` は、知らない欄として飛ばす）

### 大気の表（9e2w の a）

9 の段の 9e2w の a から、空は前もって計算シェーダーで作る大気の表から引く（a⑥ からいつも）。欄は上の空の欄と同じ SkyComponent に並ぶ。表がまだ作れていないフレーム（作れなかったときも）は、空と環境の光が黒になる（落ちない）。

```cpp
Engine::SkyComponent& sky = mainCamera.AddComponent<Engine::SkyComponent>();
sky.SetAtmosphereRayleighScale(1.0f);    // Rayleigh の散乱の倍率（0〜5。既定 1。大きいほど空が青く、夕方が赤い）
sky.SetAtmosphereMieScale(1.0f);         // Mie の散乱と吸収の倍率（0〜5。既定 1。大きいほど地平線と太陽の周りが白く霞む）
sky.SetAtmosphereOzoneScale(1.0f);       // オゾンの吸収の倍率（0〜5。既定 1。大きいほど夕暮れの天頂が青く残る）
sky.SetPlanetRadius(6360.0f);            // 惑星の半径（km。1000〜20000。既定 6360。大気の上端は半径 + 100 km）
sky.SetSunDirectionOverrideEnabled(true); // 太陽の向きを自分で決める（既定 false で、平行光源の逆向き）
sky.SetSunElevation(-20.0f);             // 太陽の高さ（度。-90〜90）
sky.SetSunAzimuth(90.0f);                // 太陽の方位（度。0〜360。0 が +Z、90 が +X）
sky.SetMoonEnabled(true);                // 月（既定 false）
sky.SetMoonElevation(35.0f);             // 月の高さと方位（度）
sky.SetMoonAzimuth(200.0f);
sky.SetMoonIntensity(1.0f);              // 月の明るさ（0〜8。既定 1）
sky.SetStarIntensity(1.0f);              // 星の明るさ（0〜8。既定 1。昼は空の明るさで消える）
sky.SetStarRotation(0.0f);               // 星の回り（度。0〜360）
sky.SetHazeDistanceScale(1.0f);          // 霞の距離の倍率（0〜100。既定 1 = 現実どおり。0 で霞を掛けない）
```

- 上の欄との関係: 大気の厚さは密度の倍率、色味は Rayleigh の波長のずれ、地面の色は地面の反射率として、表に効く。太陽の大きさと集まり、露出は太陽の円と空の明るさに効く。どれも保存する欄で、インスペクターの SkyComponent の見出しの下に出る。
- 表: 透過（256 × 64）、多重散乱（32 × 32）、空の見え方（192 × 108。太陽との方位の差で持つ）、月の向きの空の見え方（月が on のときだけ）、霞の散った光と透過（どちらも 32 × 32 × 32 の 3D。カメラの錐台を、カメラから 32 km まで奥行きの二乗で 32 枚に分ける）。どれも `Engine::ComputeTexture` で、Engine の中だけで使う。
- 作り直す時: 透過と多重散乱は、大気の値か惑星の半径が変わったときだけ。空の見え方と霞は、カメラの高さ（前に作った高さから 10 m か高さの 1% の大きい方より動いたとき）、太陽か月の向き、大気の値が変わったフレーム（霞はカメラの向きと投影も）だけ。作るのはメインの視点の 1 組で、編集用の視点（Debug）の空もそれを読む。作り直すフレームは「描画の時間」に区切り `AtmosphereTables` が出る。空から作る環境の光の作り直しは、0.25 秒に 1 回までに間引く（間引いた変更は後で追いつく）。
- カメラの高さ: ワールドの 1 単位 = 1 m として km に直し、y = 0 で地面から 0.2 km の見え方にする。高さは 0.01〜99.9 km に収める。
- 星と月: 星は向きを格子に分けたハッシュで手続きに置く点（地平の近くで薄く、少しきらめく）。月は円盤（満ち欠けは 1 つに固定）と手続きの模様と周りの光の輪で、月の散乱は 2 枚目の空の見え方の表で足す。環境の光には月の散乱を入れ、星と月の円盤は入れない。夜は、Game が平行光源を月にして、空には `SetSunDirectionOverrideEnabled(true)` で地平線の下の太陽を渡す（時刻は持たない。時刻から向きを出すのは R の時刻の口）。DemoScene の K（`CycleTimeOfDay`）で、朝・昼・夕方・夜の見本を順に見られる。
- 霞（`AtmospherePass`）: 輪郭線の後、混ぜて描く物の前に全画面で、場面の深度から位置を作り、霞の表を引いて不透明の物に掛ける（色 × 透過（RGB）+ 散った光を、2 つの出力の混ぜ方で。場面の色は写さない）。多重サンプルの場面は深度のサンプル 0 を直に読み（`Texture2DMS`。深度の解決の的は頼まない）、1 サンプルは描いた深度を読む。空の画素には掛けない。Engine の標準のシェーダー（Lit・Pbr・Toon・Unlit・MToon）の混ぜて描く物は、自分のシェーダーで同じ表を引く（`AtmosphereHaze.hlsli` の `ApplyTransparentAtmosphereHazePS`）。粒、スプライト、編集用の線には掛けない。編集用の視点（Debug）にも掛けない。霞の値は FrameCB の末尾（表の番号 2 つ、距離の倍率、露出）で渡す。
- 速さ（Release。DemoScene の既定のカメラ）: 霞のパスは RTX 4060 Laptop で約 0.09 ms、Iris Xe で約 1.35 ms。

### 体積の雲（9e2w の d。見本）

空に見える雲を、厚みのある体積で描く見本。**既定は off。** 影・水の反射・環境の光とは位置がそろわないので、ゲームで使う前に、それをそろえる別の段が要る。

```cpp
sky.SetCloudCoverage(0.4f);             // 雲の量が 0 なら描かない
sky.SetVolumetricCloudsEnabled(true);   // 体積の雲で描く（既定 false）
sky.SetStormCloudEnabled(true);         // 積乱雲を足す（既定 false）
sky.SetCloudLayerDepth(7.5f);           // 雲底から雲頂までの厚み（km。0.1〜12。既定 1.6。積乱雲は 7.5 くらい。既定の厚みのままだと平たい）
```

- 内蔵の GPU では、on でも 2D の層で描き、Info を 1 回出す（設定の値は変えない）。
- **制限:** 地面の影、水の反射、環境の光は、2D の層（下の「雲」）のまま。空に見える体積の雲とは、形も場所も合わない。
- **制限:** 月が出ていると、太陽が 0 度を下回る時に、雲を照らす光が太陽から月へ一度に切り替わる（2D の層は、月が出ている間は両方を足す）。日の入りと日の出で明るさが急に変わるかもしれない（絵では未確認）。
- 雲底の高さ、量、厚さ（濃さ）、大きさ、風は、2D の層と同じ欄を使う。風で流れたずれは 2D の層と別に double で持ち、模様の幅の 32 倍で巻き戻す（体積の雲が off の間も進む。保存しない）。
- 歩数の上限は、視線が 320 歩、光が 1 点ごとに 8 歩。重いので、画素の多い窓で使う前に重さを測る。
- 空のピクセルシェーダーは 2 つ（d6）。体積の雲を描くフレームだけ、行進の入った版（`SkyVolumetricPS`）を使い、ほかのフレームは行進の無い版（`SkyPS`）で描く。1 つのシェーダーの分岐にすると、分岐に入らないフレームでも空が重くなった（Intel の Release で、雲なしの空の描画が 1.79 → 2.62 ms）。
- 見本: 撮影用の Scene「大気の空」。初めは 2D の層で、5 のキーで 2D → 積雲 → 積乱雲と切り替わる。C のキーのカメラ 4 が、積乱雲を見る向き。

### 雲（9e2w の b）

9 の段の 9e2w の b から、空に高さ 1 枚の雲の層を重ねられる（既定は雲の量 0 で雲なし。0 の間は雲の絵も作らず、絵も GPU の仕事も変わらない）。

```cpp
Engine::SkyComponent& sky = mainCamera.AddComponent<Engine::SkyComponent>();
sky.SetCloudCoverage(0.35f);       // 雲の量（0〜1。既定 0。0.35 で点々と、0.7 で空のほとんど、0.95 で一面の曇り）
sky.SetCloudHeight(1500.0f);       // 雲の層の高さ（m。100〜10000。既定 1500。大気の高さで、ワールドの y = 0 は高さ 200 m）
sky.SetCloudThickness(1.0f);       // 雲の厚さ（0〜4。既定 1。大きいほど濃く、陰が暗い）
sky.SetCloudScale(8.0f);           // 雲の模様の 1 枚の幅（km。0.5〜50。既定 8。大きいほど雲が大きい）
sky.SetWindDirection(45.0f);       // 風の向き（度。0〜360。0 が +Z、90 が +X へ流れる。既定 45）
sky.SetWindSpeed(10.0f);           // 風の速さ（m/s。0〜100。既定 10。R の天気の口が入るまでの仮の欄）
sky.SetCloudShadowStrength(0.7f);  // 雲の影の強さ（0〜1。既定 0.7。0 で雲の影なし）
```

- 模様: 雲の量が初めて 0 より大きくなったときに、タイルする 256² の模様の絵（R8G8。Perlin-Worley の形と細かい Worley）を計算シェーダーで 1 回だけ作る（大気の表と同じ `AtmosphereTables` が持つ）。
- 雲の層: 空の式（`Sky.hlsli` の `EvaluateSkyRadiance`）の中で、視線と層（惑星の球面）の交わりで模様を引き、雲の量で削る。太陽と月へ 3 歩進んだ陰（形だけの濃さ）、層の高さでの透過率、前後に散る 2 つの位相、真上の空の明るさで照らす。遠く（10〜80 km）は空に溶かす。雲は太陽の円、星、月を隠す。風で流れたずれは `SkyComponent` が毎フレーム足して、模様の幅で巻き戻す。模様はこのずれの分だけ逆に引くので、雲は風の向きへ流れる（空・影・水の反射とも同じ）。カメラの水平の位置でも模様が動く（地面に対して止まっている）。
- 雲の影: 平行光源の影（`Shadow.hlsli` の `ComputeShadowPS`）に、物の位置から光の向きに層まで進んだ点の雲の濃さ × 影の強さを掛ける（`CloudShadow.hlsli`）。影を受ける物にだけ掛け、影の距離の外にも掛ける。太陽が地平線の下と、光が寝ているときは掛けない。
- 環境の光: 雲は空の式に入るので、空から作る環境の光にも入る。雲の量・高さ・大きさ・厚さが変わると作り直し、風で流れても作り直さない（映り込みの雲の模様は、次の作り直しまで止まる）。
- 簡易にしているところ: 雲は厚みの無い 1 枚の層（横から見ると薄い。厚みのある雲は、上の「体積の雲」）。地平の近くの遠い雲は、模様が細かくちらつくことがある。

## 水面

9 の段の 9e2w の c から、池・川・湿地の水面を描ける（`Engine::WaterSurface`。標準のパスの `WaterPass` が、霞の後・透明の物の前に描く）。
水は「水の高さ場」1 つで渡す。高さ場は 2D の格子で、点ごとに水面の高さ・水の深さ・流れ・泡を持つ（`Engine::WaterSample`。深さ 0 以下の点は水が無い。水の無い点の水面の高さには、川床（地面）の高さを入れる）。
- 格子の水深を持つゲーム: CPU の配列で渡す。
- 浅い水を GPU で計算するゲーム: 結果のバッファを GPU のまま渡す。

```cpp
// 1. CPU の点（ゲームの格子の水深や、川の線から作った点）
Engine::GameObject& waterObject = CreateObject("Water");
Engine::WaterSurface& water = waterObject.AddComponent<Engine::WaterSurface>();
Engine::WaterGridDesc grid;
grid.m_origin = Engine::Vector3(-256.0f, 0.0f, -256.0f); // 点 (0, 0) のワールドの x と z（y は使わない）
grid.m_cellSize = 2.0f;                                  // 点の間隔（m）
grid.m_width = 256;                                      // 点の数（2〜1024）
grid.m_height = 256;
water.SetGrid(grid);
std::vector<Engine::WaterSample> samples(256 * 256);     // 行は z の順
// ...（水のある点に、水面の高さ m_surfaceHeight と深さ m_depth、流れ m_flowX・m_flowZ、泡 m_foam を置く）...
water.SetSamples(samples);                               // 一部の行だけ変わったときは SetSampleRows(最初の行, 行の点)

// 2. 川の線から点を作る（地形を彫った後の高さを川床にする。滝の上流と落ち口の近くは泡）
std::vector<Engine::WaterSample> river = Engine::MakeWaterSamplesFromRivers(grid, rivers, [&](float x, float z) { return GroundHeight(x, z); });

// 3. GPU の点（StructuredBuffer<WaterSample>。20 バイト × 幅 × 高さ。画素と頂点のシェーダーが読む状態にしておく）
water.SetGpuSamples(buffer->GetSrvIndex());
water.SetHeightQuery([&](const Engine::Vector3& p) { return MyWaterHeight(p); }); // 濡れの仕組みに渡す高さ（あれば）

// 見た目（保存する欄。色は見た目の色）
water.SetShallowColor(Engine::Vector3(0.55f, 0.75f, 0.70f)); // 浅い所の色（底の色に掛ける）
water.SetDeepColor(Engine::Vector3(0.02f, 0.16f, 0.14f));    // 深い所の色
water.SetClarity(3.0f);                                      // 透けて見える深さ（m）
water.SetWaveStrength(0.35f);                                // さざ波の強さ（0 で鏡）
water.SetWaveScale(1.5f);                                    // さざ波の模様の大きさ（m）
water.SetFoamStrength(1.0f);                                 // 泡の強さ
water.SetReflectionStrength(1.0f);                           // 反射の強さ（0〜1）
water.SetEdgeBlendDepth(0.05f);                              // 水際の溶け込みの深さ（m。浅瀬が灰色の板に見える谷は 0.3 などに広げる）
```

- 形: 頂点のバッファを持たず、頂点シェーダー（`WaterVS`）が格子の枡ごとに 2 つの三角形を高さ場から置く。
  - 隅のどれかに水のある枡を張る。
  - 乾いた隅は、水のある隅の平均の高さにする。面が岸の地面にもぐるので、地面との交わりで水際がなめらかになる。
  - ただし乾いた隅の位置は、その平均と、その点の川床の高さの低い方にする（9e2w の w1）。斜面の下側で、面が地面から浮いて角ばった板に見えないため。川床より下へは沈めない。
  - 自分で点を作るときは、水の無い点にも川床の高さを入れる（0 のままだと、岸の乾いた隅が y = 0 まで下がる）。`MakeWaterSamplesFromRivers` は、水の無い点に `groundHeight` を入れる。
  - 傾きの法線も、高さ場から作る。
- 見え方（`WaterPS`）:
  - 水を描く前の場面の色を写し、法線でずらして屈折させる。
  - 底までの道の長さで、深い所の色に沈める。
  - 流れの向きに、さざ波の模様を 2 つの位相で流す。
  - 画面の反射: 反射の向きに場面の深度の中を辿り、当たった所の写した色を映す（16 歩 + 細かく 4 歩、最長 60 m。内蔵の GPU は 8 歩 + 2 歩）。
    画面の外と外れは、空（雲入り）を反射する。フレネルを掛ける。
  - 太陽のきらめきを足す（雲の影つき）。
  - 点光源とスポット（懐中電灯など）は、さざ波の法線での照り返し（太陽より広く柔らかい）と、水の中と泡への拡散を足す。影は掛けない（模様は掛ける）。光の列は、ほかの物と同じ画素の箱の列（F の川の頼みの R3）。
  - 泡は、高さ場の泡と岸の浅い所に出す。岸の泡は最大 0.3 で、岸のごく近くに寄せる（浅い所が一枚の膜に見えないように）。泡の多い所（滝の区間の近くなど）も、まだらの模様の低い所に平均 3 割ほどの隙間を残す。白（日と周りの光 × 1.0）で、流れに乗せたまだらに、水と同じ速さで流れる細かい粒の模様を重ねる。泡の多い所は、細かく速い波で面を荒らす（面は上下させない。R4）。
  - 浅い水際は、写した色へなめらかに戻す（視線の当たった底との高さの差が、水際の溶け込みの深さ `SetEdgeBlendDepth`（既定 0.05 m）より小さい所）。浅瀬が広く、灰色の角ばった板に見える所（Game01 の谷）は、その水の面だけ 0.3 m などに広げる。広げると、その深さより浅い水は全部透ける（浅い小川が見えなくなる）ので、全部の水の面には広げない（9e2w の w1）。
  - 霞を掛ける。
  - 深度は置かず、場面の深度（多重サンプルならサンプル 0）と比べて、物の後ろを捨てる。
- 濡れの仕組みとのつなぎ: `WaterSurface` は動いている間、`Scene::GetWetness()` の水面の口に自分の高さを登録する。浸かった物と水辺の地形が、ゲームが何もしなくても濡れる。
- 描く順: 霞の後、透明の物の前。水は深度を書かないので、水の中の透明の物は水の上に描かれる。
- 動作確認の DemoScene: 地形の見本（J）の小川に、川の線から作った水面と滝がある。
- まだ無い物（9e2w の c の後の塊。ゲームで要るとなったときに作る）:
  - 足元の波紋
  - カメラの水面の押し出し
  - 水の中の透明の物の並べ替え


### 滝

9e2w の c⑤ から、落ちる水の幕と、滝つぼの泡・しぶき・霧を描ける（`Engine::Waterfall`）。滝 1 本に 1 つ置く（二股の滝なら筋ごとに 2 つ）。
ゲームが、落ち口の線・落ちる向き・滝つぼの水面の高さ・量を渡す。値はワールドに置く（`WaterSurface` と同じく Transform は使わない）。

```cpp
Engine::Waterfall& fall = CreateObject("Waterfall").AddComponent<Engine::Waterfall>();
Engine::WaterfallDesc desc;
desc.m_lipStart = Engine::Vector3(79.8f, 48.0f, 322.0f); // 落ち口の線の両端（y は落ち口の水面の高さ）
desc.m_lipEnd = Engine::Vector3(87.0f, 48.0f, 322.0f);
desc.m_direction = Engine::Vector3(0.0f, 0.0f, -1.0f);   // 落ちる向き（水平に直す。0 なら線に直交: 線の始まり → 終わりを右としたときの前）
desc.m_poolHeight = 30.0f;                               // 滝つぼの水面の高さ（落ち口より 0.2 m 以上低い）
desc.m_amount = 1.0f;                                    // 量（0〜1。0 で消える）
fall.SetDesc(desc);
fall.SetAmount(flowRate); // 量は毎フレームか間をあけて渡してよい（幕の厚み・飛び出す速さ・広がり・粒の数が追う）

// 川の線から置く（滝の印 RiverPathPoint::m_isWaterfall の点が落ち口、次の点の水位が滝つぼ）
for (const Engine::WaterfallDesc& riverFall : Engine::MakeWaterfallsFromRivers(rivers)) {
    CreateObject("RiverFall").AddComponent<Engine::Waterfall>().SetDesc(riverFall);
}

// 見た目（保存する欄）
fall.SetColor(Engine::Vector3(0.93f, 0.96f, 0.97f)); // 白い水の色
fall.SetStreakScale(1.0f);   // 筋の模様の大きさの倍率
fall.SetFoamStrength(1.0f);  // 滝つぼの泡の強さ
fall.SetSprayStrength(1.0f); // しぶきの多さ
fall.SetMistStrength(1.0f);  // 霧の多さ
fall.SetDensity(1.0f);       // 覆いの濃さ（0〜1。下げると幕が薄くなり、後ろが透けて筋が残る）
```

- 形: 落ち口の線から前へ飛び出し、重力で放物線に落ちて、滝つぼの水面で止まる（`Engine::TryComputeWaterfallShape` と `EvaluateWaterfallPoint`。
  飛び出す速さは量 0 で 0.4 m/秒、量 1 で 2.4 m/秒）。落ちるほど横へ広がる（落差 1 m あたり片側 0.08 m。量 0 で半分）。
- 幕（`WaterPass` が水面の後に描く。`WaterfallVS` / `WaterfallPS`）:
  - 頂点のバッファを持たず、横 24 × 縦 40 の枡の帯を 2 層（本体と、少し前の砕けた薄い層。内蔵の GPU は本体の 1 層だけ）、道の上に置く。量が変わっても作り直さない。
  - 模様は「落ち口を出た時刻」と横の距離のノイズ。同じ時に出た水は同じ模様のまま落ちるので、筋は落ちる速さで流れ、下ほど伸びる。
  - 下へ行くほど穴があいて砕け、白くなる。滝つぼの近くは白い泡の塊。量が少ないと、落ち口は透き通る。
  - 覆いの濃さ（`SetDensity`、既定 1 で今の見た目）を下げると、模様の閾が上がって穴が増え、残った所も薄くなる（0 で、模様の高い所の筋だけが薄く残り、後ろが透ける）。
  - 薄い所は、水面と同じ場面の色の写しを少し屈折して透かす。白い所は太陽（雲の影つき）と空の光（どちらも頂点で計算）で照らし、太陽の逆から見ると透けて明るい。霞を掛ける。
  - アルファで混ぜる。深度は置かず、場面の深度と比べて物の後ろを捨てる。
- 滝つぼの泡: 幕が水面に当たる線（8 本まで）を水面のシェーダーへ渡し、その周りに速く湧く泡と細かい波立ちを足す（線から離れるほど薄れる）。
  滝つぼの水面の高さから 1.5 m より離れた水には足さない。滝が無いフレームの水面の絵は、前と同じ。
- しぶきと霧（`WaterfallParticlePass` が、天気の粒と同じ GPU の粒の土台 `GpuParticlePass` に生む）:
  - しぶき: 当たる線の上から跳ね上がって落ちる白い粒（当たる線 1 m・量 1 で毎秒 40 個）。遠くでは 1.5 画素より細くならないように太らせて薄くする。
  - 霧: 大きな板（半径 0.8 m から 2 m へ広がる）。ゆっくり上って前へ流れ、消える。大きな板の重なりは重いので、数は少なく（毎秒 0.6 個/m）1 つを濃くする。カメラの近くで薄くなる。
  - カメラから 60 m を超えると減り、150 m で生まない。1 フレームに全部の滝で 256 個まで。粒の空きが少ないフレームは生まない。
- 動作確認の DemoScene: 地形の見本（J）の小川の滝（`StreamWaterfall`）。
- 重さ（Release。落差 18 m・幅 7.2 m と 8 m の滝 2 本を約 20 m 先から見上げ、画面の大半を覆う所）: RTX 4060 で 水のパス +0.1 ms、粒 +0.1 ms。
  Iris Xe で 水のパス +1.6 ms、粒 +0.8 ms、粒を生む所 +0.1 ms。
- まだ無い物: 幕に当たる光の影（幕は影を落とさない）、幕の裏の空洞、岩に当たって割れる流れ。

## 空から作る環境の光（IBL）

9 の段の 9e1c から、場面の空（「空」の節の `Engine::SkyComponent`）から環境の光を作り、Pbr の拡散と鏡面と、Lit の拡散に当てられる（IBL。既定は off で、off の絵は前と同じ）。on にすると、LightComponent の環境光の色（どの向きも同じ明るさの空）の代わりに、空の向きごとの明るさを受ける（陰の所が空の青みを帯び、金属の物に、上の青い空、明るい地平線、下の地面の色が映る。粗い物ほどぼけて映る）。

```cpp
Engine::SkyComponent& sky = mainCamera.AddComponent<Engine::SkyComponent>();
sky.SetEnvironmentLightingEnabled(true); // 空から環境の光を作って使う（既定 false）
sky.SetEnvironmentIntensity(1.0f);       // 環境の光の強さ（0〜8。既定 1。0 なら使わず、環境光の色に戻る）
```

- 使い方: メインのカメラの GameObject の SkyComponent で `SetEnvironmentLightingEnabled(true)`。強さは `SetEnvironmentIntensity`（0〜8 の有限の値。範囲の外はアサートで前の値のまま）。インスペクターの SkyComponent の欄（「環境の光（空から作る）」と、on のときの「環境の光の強さ」）と「コードとしてコピー」にも出る。SkyComponent の無いカメラ、止めた SkyComponent、強さ 0 のときは、今までどおり環境光の色を使う
- 作り方（`Render/EnvironmentLighting`。RenderSystem の持ち物）: 空の式（`EngineAssets/Shaders/Sky.hlsli` の `EvaluateSkyRadiance`。空のパスと同じ式。太陽の円は入れない。太陽は平行光源の光として当たる）を計算シェーダーで評価し、鏡面のキューブマップ（`Graphics/EnvironmentMap`。64 × 64 の 6 面、ミップ 7、`R16G16B16A16_FLOAT`。ミップ = 粗さ × 6。`EnvironmentPrefilterCS.hlsl` が、その粗さの GGX の分布に沿った点（ミップ 1 は 8 点、ミップ 2 以降は 32 点）で畳む。ミップ 0 は向きそのもの）と、拡散の球面調和（9 係数。9 × 1 のテクスチャ。`EnvironmentHarmonicsCS.hlsl` が、球の上のほぼ一様な 256 点から作る）を書く（資源は合わせて約 0.26 MB）。空を面に描かず、ほかのミップも読まないので、資源は「書く状態」と「読む状態」の 2 つを行き来するだけ
- 作り直す時: 環境の光に効く値（SkyComponent の大気の厚さ、色味、地面の色、露出と、太陽の向き）が、前に作ったときと同じフレームは作り直さない（太陽が動かない場面では、作るのは最初の 1 回だけ）。太陽の大きさと集まり、光の色と強さは、太陽の円にしか効かない（空の散乱の明るさは光の色によらない）ので、変えても作り直さない。作り直すフレームは「描画の時間」に区切り `EnvironmentLight` が出る
- 重さ（9e1c の c③ で測った。Release、1280 × 720、MSAA 4x、DemoScene の `Sun` を毎フレーム少し回して毎フレーム作り直す形。区切り `EnvironmentLight` の GPU の時間）: 作り直し 1 回は、RTX 4060 Laptop で約 0.06 ms、内蔵の Intel Iris Xe で約 0.23 ms（コミットした形で 3 回ずつ測って同じ数）。Intel でも 1 フレーム 0.5 ms の目安に収まるので、環境の光に効く値（上の「作り直す時」）が変わったフレームごとに、全部を 1 回で作り直す（フレームに分けて作らず、間もあけない）。太陽が動かない場面では、最初の 1 回の後は 0。読む側（Lit と Pbr の画素が球面調和の 9 画素を読み、Pbr はキューブも読む）は、DemoScene の既定の視点で、`OpaquePass` が Intel で +0.11 ms（3.07 → 3.18 ms）、RTX で +0.01 ms ほど
  - 最初の形は、作り直し 1 回が Intel で 2.2 ms、RTX で 0.31 ms かかった。うち Intel の 2.1 ms は球面調和の計算シェーダーで、256 スレッドが 1 点ずつ評価した空を共有の記憶（groupshared）に置き、9 スレッドが 256 回ずつ順に読んで足す形だった。同じ `Dispatch` を 3 回流しても時間が変わらなかったので、仕事の量ではなく、1 スレッドの中の順番待ちの長さだと分かった（内蔵の Intel では、共有の記憶の読みが 1 回ごとに待つ）。144 スレッド（係数 9 × 16）がそれぞれ 16 点を自分で評価して足し、係数ごとに 16 個だけ読んで足す形にして、球面調和だけなら 0.18 ms になった
  - ミップ 1（32 × 32 × 6 面）は画素の数で決まり、点を 32 から 8 にして 0.30 → 0.10 ms（粗さ 1/6 の反射の広がりは、ミップ 1 の 1 画素と同じくらいで、点を増やしても絵がほとんど変わらない）。画素の少ないミップ（16 × 16 以下）は、1 スレッドが 32 点を順に評価する長さで決まり、1 回 約 0.2 ms（5 回流しても重なって走るので、合わせて約 0.2 ms）
  - 流す順は、長く順に走る物（球面調和、小さいミップ）を先に、画素の多いミップを後にした。書く先がどれも違うので `Dispatch` は重なって走り、長い物を先に始めると Intel で 0.29 → 0.23 ms になった。速さの直しは、数を測って決める（FW12-GPU-011）
- 単位: 球面調和は、評価した値が環境光の色と同じ単位になるように書く（余弦の畳み込みを π で割る。一様な空の明るさ L なら、どの向きの面も L を受け、白い拡散の面が L に見える）。鏡面は、環境光と同じフレネル（粗さで斜めの上限を下げた形。`ComputeEnvironmentReflectancePS`）を、キューブマップの空の明るさに掛ける。拡散は、金属でない側の鏡面に回った分を引く（「PBR（金属と粗さ）と法線マップ」の節の環境光と同じ）
- 使う所: Pbr（拡散と鏡面）、Lit（拡散だけ。鏡面は前と同じ段の付いた反射）、`ShadeLitPixelPS` か `ShadePbrPixelPS` を呼ぶ Game のシェーダー。Toon は使わない（見た目の色で計算する島で、環境光の色も読まない）。PBR の遮蔽のテクスチャは、環境の光にも掛かる
- 番号と定数: テクスチャの番号 12（環境のキューブマップ。`TextureCube`）と 13（球面調和）。FrameCB の `g_environmentIntensity`（使わないフレームは 0。シェーダーは前の式のまま環境光の色を使い、番号 12・13 を引かない。使わないフレームの番号には白の 2D が置いてあり、`TextureCube` としては引けない）と `g_environmentMaxMipLevel`（一番下のミップの番号 6）。Game のシェーダーから直に読むときは、`Environment.hlsli` の `EvaluateEnvironmentDiffusePS(法線)` と `SampleEnvironmentSpecularPS(反射の向き, 粗さ)` を、`g_environmentIntensity > 0` の分かれ道の中で呼ぶ
- D3D12 の形: キューブマップは、6 枚の配列の 2D のテクスチャ（UAV を許す）に、読む側の `TEXTURECUBE` の SRV 1 つと、書く側のミップごとの UAV（`TEXTURE2DARRAY`）7 つを作った物（D3D11 の `MISC_TEXTURECUBE` の旗は無い。ミップは自分で埋める）。作るのは前の束の頭（FrameCB を書く前）で、資源を `UNORDERED_ACCESS` へ遷移 → 計算のルートシグネチャ（ルート CBV 2 本: b7 の空の値と b12 の作る側の定数。書く先の UAV は枡の番号で引く。AO と同じ形）→ 球面調和の `Dispatch` 1 回と、ミップごとの 7 回（小さいミップから）→ `PIXEL_SHADER_RESOURCE` へ遷移。影と場面の束は読むだけ。計算シェーダーの .cso は標準のシェーダーの表に無いので、F5 の読み直しには入らない（直したらビルドして起動し直す）
- 動作確認の DemoScene: L（`ToggleEnvironmentLighting`）で on / off（起動したときは off）。B の PBR の見本と一緒に見るとよい（金属の球に空が映り、粗い球ほどぼける）。Debug では、`Sun` を選んでインスペクターの回転を動かすと、環境の光と映り込みが付いてくる
- Debug: 途中の的の窓に、環境のキューブマップ（面とミップを選ぶ）と球面調和の 9 係数が出る（「描画の確かめの道具」の節の「途中の的の窓（Debug）」）
- 簡易にしているところ: 環境の光は場面に 1 つ（メインのカメラの空。Debug の編集用の視点も同じ物を使う）。周りの物は映らず、空と地面の色だけが映る（物の映り込みと反射のプローブは無い。屋内でも空の明るさを受ける）。キューブマップは 64 × 64 なので、粗さ 0 の滑らかな面には、空が少しぼけて映る。太陽の円は映らない（太陽の照り返しは、平行光源の鏡面で出る）。鏡面の反射率は、前もって積分した表を持たず、式で近似する。平行光源の無い場面（環境光の色が 0 になる場面）でも、空の散乱は残るので、on なら空の明るさを受ける。off にしても資源は残す（もう一度 on にしたとき、空が同じなら作り直さない）。off の間に空を変えても作り直さないので、Debug の途中の的の窓には、最後に作った中身が出る

## 地形

高さの格子（`Engine::TerrainHeightField`）から、塊（既定は 32 枡四方。1 m の枡なら 32 m）ごとに 4 段の LOD の Mesh を作り、GameObject に付けた `Engine::TerrainComponent` で描く（9 の段の 9e2n の途中）。同じ Component が、高さ・法線・レイの問い合わせにも答える。材質は Material 1 つで、標準の Terrain のシェーダーにすると、表面を層（草、土、岩など）で塗り分けられる（下の「地形の層（塗り分け）と重ね表示」）。

```cpp
// 1. 読み込みのとき（GraphicsDevice に届く所。DemoScene::TryCreateMeshes の形）: 高さの格子と、塊ごと・段ごとの Mesh の組を作る
std::vector<float> heights(513 * 513); // 高さ（m）。z の行ごとに x の順（番号 = iz × x の点の数 + ix）
// ...（heights を埋める）...
std::optional<Engine::TerrainHeightField> field = Engine::TerrainHeightField::TryCreate(std::move(heights), 513, 513, 1.0f); // 1 m の枡が 512 × 512
if (!field) {
    return std::nullopt; // Error は TryCreate が出す
}
std::optional<Engine::TerrainMeshSet> meshSet = Engine::TryCreateTerrainMeshSet(device, *field); // 全部の塊 × 4 段の Mesh
if (!meshSet) {
    return std::nullopt; // Error は作る所が出す
}
auto sharedField = std::make_shared<const Engine::TerrainHeightField>(std::move(*field));
auto sharedMeshes = std::make_shared<const Engine::TerrainMeshSet>(std::move(*meshSet));

// 2. Scene の OnLoad: 地形の点 (0, 0) は GameObject のワールドの位置。そこから +x と +z へ広がる
Engine::GameObject& terrain = CreateObject("Terrain");
terrain.GetTransform().SetLocalPosition(Engine::Vector3(-256.0f, 0.0f, -256.0f));
Engine::TerrainComponent& component = terrain.AddComponent<Engine::TerrainComponent>();
component.SetTerrain(sharedField, sharedMeshes);     // 格子と Mesh の組が合わなければ、Error を出して地形を外す
component.SetMaterial(material);                     // 標準のシェーダーの Material 1 つ（nullptr なら描かない）
component.SetLodDistances({ 48.0f, 96.0f, 192.0f }); // 段 1・2・3 に下げる距離（m。小さい順。これは既定の値）

// 3. 問い合わせ（ワールドの空間。地形の外と、地形を置いていないときは std::nullopt）
const std::optional<float> groundY = component.TryGetHeight(position);           // position の x と z の所の地面の高さ（ワールドの y）
const std::optional<Engine::Vector3> normal = component.TryGetNormal(position);  // 地面の法線（長さ 1。上向き）
const std::optional<Engine::TerrainRayHit> hit = component.TryRaycast(ray, 100.0f); // 一番近い当たり（m_point、m_normal、m_distance）

// 4. 歩ける範囲の層（使うときだけ。高さの格子と同じ点の数の値。0 = 歩けない、255 = 歩ける）。値は自分で作るか、決まりから作る
Engine::TerrainWalkableRule walkableRule; // 既定は、傾き 35 度まで、水の深さ 0.2 m まで
std::optional<Engine::TerrainValueLayer> walkable = Engine::TryBuildTerrainWalkableLayer(*sharedField, nullptr, {}, walkableRule); // 川の値と範囲の線は、あれば渡す
component.SetWalkableLayer(std::make_shared<const Engine::TerrainValueLayer>(std::move(*walkable))); // SetTerrain の後に置く
const bool canWalk = component.TryGetWalkability(position).value_or(0.0f) >= 0.5f;                   // 周りの 4 点を補った 0〜1
```

- 高さの格子: 点 (ix, iz) は、地形のローカルの空間で (ix × 枡の大きさ, 高さ, iz × 枡の大きさ)。点の数は軸ごとに 2〜4097、枡の大きさは 0 より大きく 10,000 m 以下、高さは絶対値が 100,000 m 以下（外れていれば、`TryCreate` が Error を出して `std::nullopt`）。枡は、対角線が 00 → 11 の 2 つの三角形に分ける（上から見て時計回りが表。`MeshPrimitives` の平面と同じ向き）。D3D12 に触れない CPU の値なので、どのスレッドで作って読んでもよい。作った後に高さを書き換える口は無い（作り直すなら `TryCreate` から）
- 塊と LOD: 塊は、既定で 32 枡四方（端の塊は小さいことがある。`TryCreateTerrainMeshSet` の 3 つ目の引数で、8〜256 枡の 8 の倍数を選べる）。段 k の点の間隔は 2^k 枡（1・2・4・8 枡）で、塊の縁の点は必ず置く。段は、毎フレームの LateUpdate で、描くカメラ（動いているカメラのうち優先度が最大の物）から塊の箱までの距離で選ぶ（`SetLodDistances`。箱の中なら距離 0。比べるのは、この距離に LOD の品質の偏り `graphics.lodBias` を掛けた値で、小さいほど早く粗い段になる。置いた距離は変わらない）。隣の塊と段が違うと縁の高さがずれるので、塊の 4 辺に、下へ垂らす帯（スカート）を付けて隙間を隠す（縁の頂点は合わせない）。段はその場で替わる（混ぜない）。Debug の編集用の視点も、ゲームのカメラで選んだ段を描く
- 描き方: 塊ごとに、不透明の描画の要求を 1 つ積む（`MeshRenderer` と同じ道）。影（シャドウマップとレイの影）、遮蔽（AO）、MSAA はそのまま効く。`SetShadowCastingEnabled`・`SetShadowReceivingEnabled` で、影を落とす・受けるを切り替える。法線は、その段の間隔での高さの中心差分。UV は地形の全体で 0〜1（u = x ÷ x の大きさ、v = z ÷ z の大きさ）なので、Material のテクスチャは地形の全体に 1 枚で貼られる。画面の外の塊を省く処理は無い
- Mesh の組: `TryCreateTerrainMeshSet(device, 格子, 塊の 1 辺の枡の数)` は、全部の塊 × 4 段の Mesh を作る（主のスレッド。アップロードは 64 個の Mesh ごとに区切る）。Scene と Component からは GraphicsDevice に届かない（規範 FW12-ARC-005）ので、ゲームが作って渡す
- 大きな地形: Mesh は塊と段ごとに 1 つで、Mesh 1 つは GPU のバッファを 3〜4 本（1 本は 64 KiB 刻み）持ち、メッシュシェーダーのある GPU ではシェーダーから見える枡を 3 つ借りる（容量は 4,096）。レイの影か遮蔽（AO）を使うフレームは、描く要求に積んだ Mesh ごとに、加速構造 1 つと枡 2 つが増える。513 × 513 の点（1 m の枡。中身は約 22〜24 MB）の地形は、既定の 32 枡の塊だと 1,024 の Mesh（バッファ約 192〜256 MiB、枡 3,072、レイの影か AO で最大 +2,048）になり、枡が足りなくなる。64 枡の塊で作る（`TryCreateTerrainMeshSet(device, *field, 64)`。256 の Mesh、バッファ約 64〜84 MiB、枡 768、レイの影か AO で最大 +512）。塊を大きくすると、LOD の段が大きな四角ごとに替わる。川の塊の段の上限（`ComputeTerrainRiverChunkMaxLods`）にも、同じ塊の大きさを渡す
- 問い合わせ: 一番細かい形（段 0）の三角形で答える（遠くの粗い段を描いていても、値は変わらない）。`TryRaycast` は、三角形の表からも裏からも当たり、返す法線はいつも上向き。地形の原点は GameObject のワールドの位置で、回転と拡大縮小は使わない（描くのも問い合わせも、位置だけをずらす）。高さの格子だけがあればよい所では、`TerrainHeightField` の同じ名前の関数（地形のローカルの空間）を直に呼べる。物理（Rigidbody と Collider）とは、まだつながっていない（地形に物は乗らない）
- 歩ける範囲の層: 高さの格子と同じ点の数の 8 ビットの値（`Engine::TerrainValueLayer`。0 = 歩けない、255 = 歩ける。値を作るのはゲーム）を `SetWalkableLayer` で置くと、`TryGetWalkability(ワールドの位置)` が、周りの 4 点の値を補った 0〜1 を返す（0.5 を境に使う。境が枡の形の階段にならない）。層を置いていない、地形が無い、地形の外なら `std::nullopt`。地形の角度と水の深さだけでは止まらない隙間（崖の角、岩の割れ目）をふさぐ、歩く範囲の守りに使う。点の数か枡の大きさが高さの格子と合わない層は、Error を出して外す。地形を置き直すと外れる。描画には使わない（GPU に送らない）。値を決まりから作るときは `TryBuildTerrainWalkableLayer(高さ, 川の値か nullptr, 範囲の線, 決まり)` を使う: 範囲を囲む閉じた線（地形のローカルの x と z の角の列。空なら地形の全部）の外の点、周りの枡に決まりより急な三角形のある点（急な面の縁の点も入るので、境は急な面の半枡ほど手前）、水の中で決まりより深い点（川の値の水位 − 高さ）が、歩けない点（0）になる。値を自分で書くなら、`TerrainValueLayer::TryCreate(値, 点の数 x, 点の数 z, 枡の大きさ)` で作る
- インスペクター（Debug 構成）: TerrainComponent の見出しに、欄の表（`Describe`。「Component の欄の表」の節）の段を下げる距離 3 つ（1 つを直すと、前の段は小さく・後ろの段は大きく押して小さい順を保つ）と「影を落とす」「影を受ける」、読むだけの塊の数、段ごとの塊の数、段の上限のある塊の数、歩ける範囲の層があるかが出る。資産（高さの格子、Mesh の組、Material、表面の絵、層）は表に入らず、保存されない。`VegetationComponent` は登録だけで、欄の表は無い。Game と Scene の窓の「表示」の「色分け: LOD の段」を選ぶと、塊が今の段の色（段 0 赤、1 緑、2 青、3 黄）で塗られる（「色分け: 物ごと」では、どの塊も、その地形の 1 色）
- 動作確認の DemoScene: J（ToggleTerrainSample）で、カメラの奥の 64 m 四方の丘（1 m の枡。塊 2 × 2）を出す・消す（起動したときは消してある）。段の替わり目が見えるように、段を下げる距離を 16・32・48 m にしている（`DemoScene.cpp` の `kTerrainSampleLodDistances`）。右の列の塊には、川の線で彫った小川が通る（下の「川の線で地形を彫る」）。表面は 4 つの層で塗り分けてある（下の「地形の層（塗り分け）と重ね表示」）
- 簡易にしているところ: 高さはファイルから読まない（ゲームが値を作って渡す）。Mesh は読み込みのときに全部作る（裏の読み込みには乗せていない）

### 地形の層（塗り分け）と重ね表示

地形の表面を、8 つまでの層（草、土、岩、砂利など）で塗り分ける（9 の段の 9e2n）。Material を標準の Terrain のシェーダー（`Engine::StandardShader::Terrain`）にして、層（`SetLayers`）と、層の重みと重ね表示の絵（`Engine::TerrainSurfaceMaps`）を置く。重みは 1 枡 1 画素で、後から四角の範囲を書き換えられる（待たない）。

```cpp
// 1. 読み込みのとき（GraphicsDevice に届く所）: 層の重みと重ね表示の絵を作る（1 枡 1 画素。513 × 513 の点の地形なら 512 × 512）
auto surfaceMaps = std::make_shared<Engine::TerrainSurfaceMaps>();
if (!surfaceMaps->Create(device, 512, 512)) {
    return std::nullopt; // Error は作る所が出す
}

// 2. Scene の OnLoad: 標準の Terrain のシェーダーの Material と、絵と、層を置く（terrainShader は RenderSystem::GetStandardShader(StandardShader::Terrain)）
component.SetMaterial(std::make_shared<Engine::Material>(terrainShader, Engine::Vector4(1.0f, 1.0f, 1.0f, 1.0f)));
component.SetSurfaceMaps(surfaceMaps); // SetTerrain の後に置く（大きさが枡の数と合わなければ、Error を出して外す）
std::array<Engine::TerrainLayerDesc, 3> layers;
layers[0].m_baseColorTexture = assets.LoadTexture("Textures/Terrain/Grass_BaseColor.png");                              // 基本色（色の絵）
layers[0].m_surfaceTexture = assets.LoadTexture("Textures/Terrain/Grass_Surface.png", Engine::TextureColorSpace::Data); // R 遮蔽、G 粗さ、B 高さ（データの絵）
layers[1].m_baseColor = Engine::Vector3(0.44f, 0.34f, 0.24f); // 絵の無い層（基本色と粗さだけ）
layers[2].m_baseColorTexture = assets.LoadTexture("Textures/Terrain/Rock_BaseColor.png");
layers[2].m_normalTexture = assets.LoadTexture("Textures/Terrain/Rock_Normal.png", Engine::TextureColorSpace::Data); // 法線マップ（データの絵。緑が上）
layers[2].m_isTriplanar = true; // 崖の岩は三平面で貼る（急な斜面で絵が伸びない）
layers[2].m_tileSize = 4.0f;    // 絵 1 枚ぶんの大きさ（m）
component.SetLayers(layers);

// 3. 重みを書く（絵 0 の R・G・B・A が層 0〜3、絵 1 が層 4〜7。1 枡 1 画素で、行 0 は z = 0 の側）
component.FillLayerWeights(0, { 100, 200, 16, 16 }, { 0, 0, 255, 0 }); // x 100〜115、z 200〜215 の枡を、層 2（岩）にする
component.WriteLayerWeights(0, rect, texels);                           // 四角の範囲を、画素ごとの値（Engine::TerrainTexel）で書く

// 4. 重ね表示（値を読むための色。光を受けない）: RGB が見た目の色、A が濃さ
component.FillOverlay({ 40, 40, 8, 8 }, { 70, 150, 255, 80 });
component.SetOverlayStrength(1.0f); // 全体の濃さ（0〜1。既定 1。0 なら出さない）

// 5. 濡れと雪（0〜1。既定 0。値を決めるのはゲーム）
component.SetWetness(0.8f); // 雨の後: 色が暗くなり、照り返しが強くなる
component.SetSnow(0.5f);    // 上を向いた面が、半分ほど白くなる
```

- 層: 層ごとに、絵 3 枚（基本色、法線マップ、詰めた絵 = R 遮蔽・G 粗さ・B 高さ）と、絵 1 枚ぶんの大きさ（`m_tileSize`。m）、基本色、粗さ、金属、法線マップの強さ、高さの混ぜの強さ、三平面で貼るかを持つ（`Engine::TerrainLayerDesc`。`Graphics/Terrain/TerrainLayers.h`）。絵は無くてもよい（基本色と粗さだけの層になる）。基本色の絵は色の絵、法線マップと詰めた絵はデータの絵（`TextureColorSpace::Data`）で読む。絵は、ワールドの xz に、絵 1 枚ぶんの大きさごとに繰り返して貼る
- 重み: 1 枡 1 画素の RGBA8 が 2 枚（1 枚目が層 0〜3、2 枚目が層 4〜7）。初めは全部が層 0。画素ごとに、重みの大きい 4 層を混ぜる（和は 255 でなくてよい。全部 0 の所は層 0）。層が 4 つ以下なら、2 枚目は読まれない
- 高さの混ぜ: 層の混ぜる割合は、重み × 2^(4 × 高さの混ぜの強さ ×（2 × 高さ − 1）) を、選んだ層の和で割った物（高さは、詰めた絵の B。絵が無ければ 0.5）。強さ 0 の層どうしは重みのとおりに混ざり、強さを上げると、境で高さの高い方の層が上に出る（草の間から石がのぞく形）
- 三平面: `m_isTriplanar` の層は、面の向きで zy・xz・xy の 3 つの貼り方を混ぜる（急な斜面で絵が伸びない。読む絵が増えるので、崖の岩のような層だけ）
- 遠くの画素: 視点から `SetLayerDetailDistance`（既定 64 m。0 なら切らない）より遠い画素は、高さの混ぜを止め、三平面の層も xz だけで貼る（手前の 1/4 の幅でだんだん切る）
- 光: 層を混ぜた表面の値（基本色、法線、金属、粗さ、遮蔽）で、標準の Pbr と同じ光の式を 1 回呼ぶ（`PbrPixel.hlsli` の `ShadePbrSurfacePS`。シェーダーは `EngineAssets/Shaders/TerrainPixel.hlsli`）。影、点光源、空から作る環境の光、材質の値を色で見る表示は、Pbr と同じ
- 書き換え: `WriteLayerWeights`・`FillLayerWeights`・`WriteOverlay`・`FillOverlay` は、CPU の写しを直す。前と値が変わった所だけが、次に描くフレームに GPU の絵へ写る（待たない。1 フレームに写す量は 512 KiB まで。大きな範囲は、何フレームかに分かれ、写るまでは前の中身で描かれる）。毎フレーム全部を書き直しても、写るのは変わった所だけ
- 重ね表示: 重ね表示の絵（RGB が見た目の色、A が濃さ）を、光を当てた後の色の上に、濃さ × 全体の濃さで混ぜる（光と影を受けない）。材質の値を色で見る表示の間は混ぜない
- 濡れと雪: `SetWetness`（0〜1）は、層を混ぜた表面の基本色を暗くし（濡れ 1 で 0.65 倍）、粗さを下げる（濡れ 1 で 0.3 まで）。`SetSnow`（0〜1）は、上を向いた面ほど白くし（法線の y が 0.5 より小さい急な面には積もらず、0.85 より上を向いた面は全部）、積もった所の凹凸をならす。どちらも層を使う地形だけに効き、0（既定）なら絵は変わらない。値を決めるのはゲーム（天気の値とつなぐのは、後の段）
- 遠景の色むらと近景の粒（9e2n の続きの岩 R3）: `SetColorVariation`（強さ 0〜1。既定 0）と `SetColorVariationSize`（大きさ m。既定 18）は、ワールドの xz の値のノイズで、層を混ぜた基本色の明るさと色相を少し揺らす（同じ絵の繰り返しを隠す。全部の距離で効く）。`SetGrain`（強さ 0〜1。既定 0）と `SetGrainSize`（大きさ m。既定 0.15）は、細かい値のノイズの傾きで法線と粗さを少し揺らす（「層を細かく貼る距離」より近くだけ）。どちらも層を使う地形だけに効き、強さ 0 なら絵は変わらない。地形の Material の自由欄の `[2].zw` と `[3].xy` で渡す。DemoScene の地形の見本は、色むら 0.08・18 m、粒 0.35・0.15 m。
- 層を使わない地形（層が 0 個か、絵を置いていない）は、Material の PBR の欄で描く（標準の Pbr と同じ絵）。絵を置いた地形の Material の自由欄は、TerrainComponent が描く間だけの値（`MaterialRuntimeWriter`）で書く（地形の値の置き場。編集して保存する値は変えない。Game のシェーダーの Material には、絵を置かない）。絵か Material を外すときと、破棄のときは、手放して 0 で描く。Material は地形ごとに分ける（同じ Material を 2 つの地形で使うと、後に書いた方の絵と層で、両方が描かれる。文は出ない）
- 層の値は GPU のバッファ（層ごとに 48 バイト × 8）に置く（Game の計算の口 `GpuCompute` で作って写す）。層を変えると（`SetLayers`・`SetLayer`）、次の LateUpdate で写る
- 写す所: 絵の写しは、フレームの頭（影と場面を描く前。Game の計算の頼みと同じ所）で行う。Debug の Scene の窓があるフレームも、1 フレームに 1 回
- インスペクター（Debug 構成）: TerrainComponent の見出しに、欄の表の重ね表示の濃さ・層を細かく貼る距離・濡れ・雪（直すと、停止の間もすぐ絵に出る）と、読むだけの層の数、層が GPU に届いているかが出る
- 動作確認の DemoScene: J の地形の見本は、4 つの層（草、土（絵なし）、岩（三平面と法線マップ）、砂利）を、傾きと水際からの距離で塗り分け（`DemoScene.cpp` の `PaintTerrainSampleSurface`）、草地に重ね表示の丸い印を出す。層の絵は、自作の 128 × 128 の PNG（`Assets/Textures/Terrain/`）
- 簡易にしているところ: 重みと重ね表示の絵にミップは無い（遠くの境がちらつくことがある）。層の絵の圧縮（BC）は使っていない。濡れと雪は、地形の全体に 1 つの値（場所ごとの濡れ方や積もり方の絵は無い）。高さを書き換える口は無い（作り直すなら `SetTerrain` で全部）

### 川の線で地形を彫る

川の線（`Engine::RiverPath`。中心線の折れ線と、点ごとの水位・水面の幅・深さ・岸の幅）に沿って、`TerrainHeightField::TryCreate` に渡す前の高さの配列を彫る（9 の段の 9e2n。CPU の値だけで、水面はまだ描かない）。同じ線を、後で足す水面と、ゲームの問い合わせ（浅瀬か深みか、流れの向き）も使う。

```cpp
// 1. 川の線: 制御点（上流から下流の順。地形のローカルの空間）を通るなめらかな曲線を、約 1 m ごとの折れ線にする
std::vector<Engine::RiverPathPoint> controls(4);
controls[0].m_position = Engine::Vector3(40.0f, 12.0f, 500.0f); // x と z は位置、y は水位（水面の高さ）
controls[0].m_width = 4.0f;                                      // 水面の幅
controls[0].m_depth = 0.5f;                                      // 中心の深さ（水位から川床まで）
controls[0].m_bankWidth = 4.0f;                                  // 岸の幅（水際から、元の地形に戻るまでの距離）
controls[1].m_isWaterfall = true;                                // この点のすぐ下流が滝（次の点までは、次の点の水位・幅・深さ = 滝つぼ）
// ...（残りの点の値を置く）...
std::optional<Engine::RiverPath> river = Engine::RiverPath::TryCreate(Engine::SubdivideRiverPathPoints(controls, 1.0f));
if (!river) {
    return std::nullopt; // Error は TryCreate が出す
}

// 2. 高さを彫ってから、地形を作る（本流と支流のように何本かあるときは、1 回でまとめて渡す）
const std::span<const Engine::RiverPath> rivers(&*river, 1);
const std::optional<Engine::TerrainRiverCarveStats> stats = Engine::TryCarveTerrainRivers(heights, 513, 513, 1.0f, rivers);
// stats->m_raisedSampleCount が 0 でなければ、川の線の水位が元の地形より高い所がある（盛った所）
std::optional<Engine::TerrainHeightField> field = Engine::TerrainHeightField::TryCreate(std::move(heights), 513, 513, 1.0f);

// 3. 点ごとの川の値（水際までの距離と水位。ここでは水際から 20 m まで測る）。水の深さ = 水位 − 彫った後の高さ
const std::optional<Engine::TerrainRiverField> riverField = Engine::TryComputeTerrainRiverField(513, 513, 1.0f, rivers, 20.0f);

// 4. 川の水面がかかる塊は、粗い段で溝が埋まらないように、LOD の段の上限を置く（SetTerrain の後。ここでは段 1 まで）
component.SetChunkMaxLods(Engine::ComputeTerrainRiverChunkMaxLods(*riverField, 0.0f, 1));

// 5. 実行時の問い合わせ（地形のローカルの空間）: 一番近い線の上の点の水位・幅・深さと、流れの向き
const std::optional<Engine::RiverPathNearest> nearest = river->TryFindNearest(localX, localZ);
```

- 断面: 水面の幅の中は、川床 = 水位 − 深さ × (1 − (中心線からの距離 ÷ 幅の半分)²)。中心が一番深く、水際でちょうど水位。岸の幅の中は、高さ = 元の高さ + (1 − u)² × (水位 − 元の高さ)（u = 水際からの距離 ÷ 岸の幅）で、岸の外の縁で元の地形に、傾きも元のまま戻る。岸の幅の外は触らない
- 区間の継ぎ目と重なり: 区間の端は丸く閉じる。いくつかの区間の水面の幅の中にある点は、一番低い川床（合流、淵）。いくつかの区間の岸にかかる点は、水位を、水際に近い区間ほど重く混ぜる（継ぎ目に段が出ない）
- 淵と滝: 淵は、点の幅と深さを大きくする。滝は、落ち口の点に `m_isWaterfall` を付ける。落ち口より上流は上の川のままで、落ち口から次の点までは次の点の水位・幅・深さになり、川床が 1 枡で落ちる（高さの格子は、垂直の面と、えぐれた形を作れない。岩の Mesh を置いて隠す）
- 盛る所: 川の線の水位が元の地形より高い所は盛る（`m_raisedSampleCount` に数える）。盛った岸は外の縁へ向かって元の高さへ下がるので、水際の外が水位より低くなる。川の線は、元の地形が水位より高い所に引く。水位が下流へ上がる線は、`RiverPath::TryCreate` が Warn を出す
- 川の値: `TerrainRiverField` は、点ごとの「一番近い水際までの水平の距離」（水の中は 0 以下）と、その川の水位。層の塗り分け（川床、濡れた岸）、草木を置く決まり（川からの距離）、歩ける範囲（深い所）に使う
- LOD: 段 2・3 は 4・8 枡ごとに点を取るので、幅の狭い溝は遠くで埋まる。`ComputeTerrainRiverChunkMaxLods` で川の塊を調べ、`TerrainComponent::SetChunkMaxLods` で、その塊を粗い段にしない（塊の数と合わない上限は、Error を出して外す。地形を置き直すと外れる）
- 動作確認の DemoScene: J の地形の見本の右の斜面に、小川（幅 2.5〜3 m。途中に落ち込みと、幅 6 m の淵）が通る。小川のかかる塊は、段 1 より粗くしない
- 簡易にしているところ: 水面は描かない（後で足す）。`TryFindNearest` は全部の区間を順に見る（時間は区間の数に比例）。線を直したら、高さと Mesh の組を全部作り直す

### 決まりで草木を散らす

地形の高さと、川の値（あれば）から、決まりに合う所へ、草木（木、低木、石など）のインスタンスを散らす（`Engine::TryScatterVegetation`。9 の段の 9e2n。CPU の値を作るだけ。描くのは、次の「草木を描く」）。

```cpp
Engine::VegetationScatterRule rule; // 型ごとに 1 つ
rule.m_density = 0.05f;             // 条件に合う所の密度（1 m² あたりの本数）
rule.m_maxSlopeDegrees = 30.0f;     // 傾き 30 度までの地面に置く
rule.m_minShoreDistance = 1.0f;     // 水際から 1〜25 m の所に置く（川の値を渡したときだけ見る。水の中は負）
rule.m_maxShoreDistance = 25.0f;
rule.m_clusterScale = 12.0f;        // 12 m くらいの群れにする
rule.m_clusterStrength = 0.7f;      // 群れの強さ（0 = 一様、1 = 群れの外には置かない）
rule.m_seed = 7;                    // 型ごとに変える
const std::optional<std::vector<Engine::VegetationInstance>> instances = Engine::TryScatterVegetation(*field, &*riverField, rule);
// 位置は地形のローカルの空間。草木の GameObject を地形と同じ位置に置いて、VegetationComponent::SetInstances(型の番号, *instances) に渡す
```

- 置き方: 1 辺が「1 ÷ √密度」m の升ごとに候補を 1 つ取り、条件の重み（傾き、高さ、水際からの距離、群れ）を確率にして置く。升の番号と種から乱数を作る（自作の `ProceduralRandom`）ので、同じ入力なら同じ結果になり、置く範囲（`m_minX`〜`m_maxZ`）を分けて呼んでも同じ点になる
- 範囲の端: 両端が有限の範囲（例: 水際から 1〜25 m）は、端の近くで密度を落とす（`m_edgeFalloff`。境が線に見えないように）。傾きの 0 度と 90 度の端と、片方が無限の範囲の端は、落とさない
- 値: 向き（Y 軸の周り）、大きさ（`m_minScale`〜`m_maxScale`）、年齢、変種、色のゆらぎ、風の位相も、同じ乱数から決める。`m_sinkDepth` で、地面に少し埋める（石）。`m_footprintRadius`（足元の半径。大きさの倍率を掛ける。既定 0 = 見ない）を置くと、足元の周りの 6 点の地面が、置く面（`m_groundAlignment` で水平と地面の接する面を混ぜた面）より低い所の差のいちばん大きい分だけ下げる（坂や尾根で石の片側が浮かない）。`m_groundAlignment`（0〜1）で、地面の傾きに沿わせる（0 = まっすぐ立てる木、1 = 上向きの軸を地面の法線に合わせる石や落ち葉）
- インスタンスの形: `Engine::VegetationInstance` は 1 本 32 バイト（位置、向き、大きさ、年齢と、詰めた値 2 つ）。焼けた度合い（16 ビット）と傾き（上向きの軸の x と z。8 ビットずつ、約 0.5 度の刻み）は `PackVegetationInstanceBurnAndTilt` で、変種・色のゆらぎ・風の位相は `PackVegetationInstanceExtras` で詰める。物の向きは、先に Y 軸の周りに回し、それから上向きの軸へ倒す
- 川の値: 測った範囲（`TryComputeTerrainRiverField` の最後の引数）を、決まりの距離の範囲より広く取る（足りなければ、Error を出して置かない）
- 簡易にしているところ: 型どうしの重なりは見ない（型ごとに種を変えて呼ぶ。木の根元に別の型が重なることがある）。1 m² あたり 16 本より細かい草は、後で足す GPU の草の葉の仕事

### 手続きの岩の形

`Engine::TryGenerateRockGeometry`（`Graphics/Procedural/RockGenerator.h`。9e2n の続きの岩 R1）は、決め `Engine::RockShapeDesc` と LOD の段から、岩の形（`MeshGeometry`）を作る。D3D12 に触れないので、どのスレッドから呼んでもよい。

```cpp
Engine::RockShapeDesc desc;
desc.m_seed = 101;                                // 変種ごとに変える（同じ決めと種なら同じ形）
desc.m_size = Engine::Vector3(0.6f, 0.3f, 0.5f);  // 軸ごとの半径（m）
desc.m_cutCount = 3;                              // 平らな切り口（割れ面）の数
for (std::uint32_t lod = 0; lod < Engine::kRockLodCount; ++lod) {
    const std::optional<Engine::MeshGeometry> geometry = Engine::TryGenerateRockGeometry(desc, lod);
    // geometry->m_vertices と m_indices で Mesh を作る（Mesh::Create）。草木の型の変種 × 段にするか、MeshRenderer に置く
}
```

- 作り方: 正二十面体の辺を段ごとに分けた球（`kRockLodSubdivisions` = 11・6・3。三角形 2,420・720・180）の各点を、3D のノイズ（`Engine::ProceduralNoise`。自作の値のノイズ）で外か内へ動かして楕円体の大きさに伸ばし、平らな切り口（向きと深さは種から。真下は向かない）と底と上の平らな面へ押し込む。法線は面の向きの和。ノイズと切り口は段によらず同じなので、どの段も同じ輪郭の近く。
- つまみ: 凹凸の強さ（`m_noiseAmount` 0〜0.6）と細かさ（`m_noiseFrequency`、`m_noiseOctaves`）、切り口の数（`m_cutCount` 0〜8）と深さ（`m_cutDepth` 0〜0.6）、底を平らにする割合（`m_bottomFlatten` 0〜0.9）、上を平らにする割合（`m_topFlatten` 0〜0.9。既定 0。平たい大きさと合わせて岩棚にする。例: 半径 4 × 0.6 × 2.5 m、上 0.5、底 0.3）。範囲の外は Error を出して `std::nullopt`。
- 形の約束: 閉じた形で、中心は原点（底の面は y が負の所）。三角形は外から見て時計回りが表。UV は上から見た xz（岩肌を三平面で貼るまでの仮。岩 R2）。
- DemoScene の地形の見本（J）の石は、この形の変種 8 × 段 3（15 m と 40 m で替わる）で、足元の半径を置いて散らしている。

### 岩肌（三平面・苔・濡れ）

標準の Pbr の Material に、岩肌の印を足せる（9e2n の続きの岩 R2。印の無い Material は今までと同じ式と絵）。`MeshRenderer` の大岩と、草木の型の石（`VegetationComponent`）の両方で効く。

```cpp
material->SetBaseColorTexture(rockBaseColor);           // 色の絵
material->SetNormalTexture(rockNormal);                 // データの絵
material->SetTriplanar(1.2f);                           // 絵 1 枚 1.2 m で、UV でなくワールドの位置で三平面に貼る（0 で UV）
Engine::MaterialMossSettings moss;
moss.m_amount = 0.85f;                                  // 上向きの面に苔（0 で苔なし）
material->SetMoss(moss);
material->SetMossTexture(mossBaseColor);                // 苔の絵（無くてよい。無ければ苔の色だけ）
material->SetWetBelow(waterSurfaceY, 0.3f);             // ワールドの高さ waterSurfaceY より下を濡らす（上へ 0.3 m で 0）
```

- 三平面（`SetTriplanar`）: 基本色・法線マップ・金属と粗さ・遮蔽・苔の絵を、幾何の法線の向きで 3 つの貼り方に分けて混ぜる（地形の三平面と同じ向きと重み）。発光の絵は UV のまま。
- 苔（`SetMoss`。`MaterialMossSettings`）: 量、色（見た目の色）、粗さ、上向きの始まりと全部（面の法線の y）、むらの大きさ（m）と強さ。苔の所は基本色・粗さ・金属を苔の値へ寄せ、法線を少しならす。むらはワールドの空間の値のノイズ（2 回重ね）。苔の絵はテクスチャの番号 14。
- 濡れ（`SetWetBelow`）: 地形の濡れと同じ暗さと粗さ（`SurfaceWetness.hlsli`）。全部濡れる高さと、上への帯の幅。外すのは `ClearWetBelow`。
- インスペクターの Material の欄の「岩肌（三平面・苔・濡れ）」で直せて、保存される。
- DemoScene の地形の見本（J）の石は、地形の岩の層と同じ絵を 1.2 m で三平面に貼り、苔 0.85、小川の水面のいちばん低い所より下を濡らしている。

### 草木を描く

草木（石、低木など、同じ形をたくさん置く物）は、1 本ずつ GameObject にせず、`Engine::VegetationComponent` に型とインスタンスの表を持たせて描く（9 の段の 9e2n。今は Mesh の型だけ。手続きの木の型は後で足す）。

```cpp
Engine::GameObject& plants = CreateObject("Plants");
plants.GetTransform().SetParent(&terrain.GetTransform(), false); // 地形と同じ位置に置く（インスタンスの位置は、この GameObject のローカル）
Engine::VegetationComponent& vegetation = plants.AddComponent<Engine::VegetationComponent>();

Engine::VegetationMeshTypeDesc rocks;     // 型 1 つ（変種 × LOD の段。材質は 1 つ）
rocks.m_lodCount = 2;                     // LOD の段の数（1〜4）
rocks.m_lodDistances[0] = 18.0f;          // カメラから 18 m 以上の 1 本は、段 1 の形で描く
rocks.m_maxDistance = 120.0f;             // カメラから 1 本を包む球までが 120 m を超えたら描かない（0 以下なら限りなし）
Engine::VegetationMeshVariant& variant = rocks.m_variants.emplace_back(); // 変種（インスタンスの変種の番号で選ぶ。変種の数 × LOD の数は 32 まで）
variant.m_lodMeshes[0] = fineMesh;        // 段 0（細かい形）
variant.m_lodMeshes[1] = coarseMesh;      // 段 1（粗い形）
rocks.m_material = rockMaterial;
if (const std::optional<std::uint32_t> type = vegetation.AddMeshType(rocks)) {
    vegetation.SetInstances(*type, *instances); // TryScatterVegetation の結果など（1 つの型で約 105 万本まで）
}
// 後から変える: vegetation.WriteInstances(型, 最初の番号, 値の列) と vegetation.SetInstanceCount(型, 数)
// 変種 1 つ・LOD 1 段でよければ: vegetation.AddMeshType(mesh, material)
```

- 描き方: 型ごとに、GPU のバッファを 4 本持つ（インスタンス 32 バイト × 容量、見える列 4 バイト × 容量 × 群の数、`ExecuteIndirect` の引数 20 バイト × 群の数、引数のひな形（描く数 0 の引数。カリングの前に、これを引数へ写す）20 バイト × 群の数。群は 変種 × LOD の段）。`VegetationPass`（不透明の物の後、空の前）が、視点ごとに、計算シェーダー（`EngineAssets/Shaders/VegetationCullCS.hlsl`）で 1 本ずつカリングし、見える 1 本の番号を群ごとの列に書いて、群ごとに `ExecuteIndirect` で描く。見える数は GPU が引数に書くので、CPU は見える数を知らない（読み戻さない）
- カリングの決まり（1 本ごと）: 大きさ 0 の 1 本は描かない → 囲む球が視錐台の外なら描かない → カメラから囲む球までの距離（中心までの距離 − 半径）が描く距離を超えたら描かない → カメラから球の中心までの距離で LOD の段を選ぶ（段を下げる距離には LOD の品質の偏り `graphics.lodBias` を掛ける。描く距離には掛けない）。囲む球は、中心が根元、半径が「形の境界の箱の、原点からいちばん遠い隅までの長さ × 1 本の大きさ」（向きと傾きによらず包む。締まりは粗い）。Debug の Scene の窓は、その視点でカリングし直す。同じ決まりの CPU の写し（`Engine::CullVegetationInstance`）が、式の確かめ用にある
- 1 本の置き方: 大きさ → Y 軸の周りの回転（`m_yaw`）→ 上向きの軸へ倒す（傾き）→ 位置。その後に、草木を持つ GameObject のワールド行列を掛ける。CPU で同じ行列が要るときは `Engine::MakeVegetationInstanceMatrix`
- GPU への写し: インスタンスの表を変えると、次の LateUpdate（付けた直後は OnStart）で写す。変わった範囲が 1 フレームの予算（Game の計算の口の予算の残りの半分。約 65,000 本）に入れば、その範囲だけを写す（待たない）。空いたフレームなら入る量なのに、ほかの計算の頼みで予算が埋まっているフレームは、次のフレームに回す（8 フレームまで。その間は、前の中身で描く）。入らないか、数が容量（256 以上の 2 のべき乗）を超えたら、バッファを作り直して全部を写す（GPU を 1 回待つ。読み込みのときや、たまの大きな置き換え用）。Debug の停止の間に変えた分は、再生に入ってから写る
- 材質: 値とテクスチャだけを使い、草木の標準のシェーダー（頂点は `EngineAssets/Shaders/VegetationVS.hlsl`、光は標準の PBR）で描く（材質のシェーダーは使わない。`Material::SetCustomParameter` の 0〜3 番は Engine が上書きする）。両面と切り抜き（MSAA のときはアルファ・トゥ・カバレッジ）は効く。混ぜて描く材質は、不透明として描く。形は、全部のインデックスを 1 回で描く（サブメッシュごとの材質には分けない）
- インスペクター: 型の数、インスタンスの数、GPU に写した数、GPU のバッファの大きさ（KiB）
- 数の上限: 型は 1 つの Component に 64 まで（`AddMeshType`）。型を 1 つだけ外す口は無い（`ClearTypes` で全部）
- 影（9e2n の b③）: 型の印 `VegetationMeshTypeDesc::m_shouldCastShadows`（既定 false）を立てた型だけが影を落とす（木の幹と葉の型に立てる。`bark.m_shouldCastShadows = true;`）。影の束で、段ごとに光の箱でカリングし直し（光の箱の手前の木も影を落とすよう、近い面では切らない）、深度だけを `ExecuteIndirect` で描く。LOD はメインの視点で選んだ段（影と本体の形がそろう）。切り抜きの Material（葉）は影も切り抜く（葉の隙間から光が漏れ、林床に木漏れ日が出る）。影の細かさは、影の段の絵のまま。DemoScene の地形の見本（J）の低木は、影を落とす。影も本体と同じ風で揺れる。影の口は `IShadowCasterDrawer`（`RenderSystem::AddShadowCasterDrawer`。ShadowPass が物の要求の後に呼ぶ）
- 風（9e2n の b③ の風）: `vegetation.SetWind(Engine::Vector2(0.8f, 0.6f), 0.4f);`（吹いていく向き（この GameObject のローカルの xz。長さは問わない）と強さ（0 で止まる。試作の 0〜1 の値）。既定はそよ風 0.4）、`SetWindSpeed(3.0f)`（風の波が渡る速さ m/秒）。全部の型に効き、影も一緒に揺れる。インスペクターの「風の向き」（度。0 が +Z、90 が +X へ吹く。空の雲の風と同じ向きの決め方）・「風の強さ」・「風の波の速さ」の欄でも直せる（Debug の確かめ用。Scene のファイルには保存しない。風はゲームがコードで置く）。揺れ方は型の形で決まる:
  - 木: 手続きの木の形から `Engine::CreateVegetationTreeMesh(device, lod, first, count, height)`（`Graphics/Vegetation/VegetationTreeMesh.h`。`TreeMeshLod` の添字の範囲（樹皮は `0, m_barkAliveIndexCount`、葉の板は `m_barkIndexCount, m_cardAliveIndexCount`）と木の高さ `tree.m_stats.m_height`）で作った Mesh は、風の重み（スロット 5）を持ち、試作の 3 段（幹のしなり・枝の揺れ・葉のはためき）で揺れる（標準のシェーダー VegetationTree）。1 本ごとの位相（`PackVegetationInstanceExtras` の `m_windPhase`）で揺れがずれる。型の全部の形を、この口で作る（混ぜると `AddMeshType` が Error）
  - 木でない型（低木・草の株・シダ）: `desc.m_windBend = 1.0f;`（既定 0 = 揺れない。岩は 0 のまま）で、根元を動かさず、高さの 2 乗の重みで風下へ曲がる（倍率 1・既定の強さ 0.4 で、高さ 0.45 m の株の上の端が平均 6 cm ほど動く。倍率は大きさに比べた動きの割合なので、どの高さの型も同じ見え方になる）
  - どちらも、流れるノイズ（48 m で 1 周する絵。起動時に作る）を風下へ流しながら根元の位置で読み、強さを揺らす（風の波が森と草原を渡る）。揺れた先が切れないよう、カリングの球を風の強さの分だけ広げる
  - 簡易にしているところ: 向きと揺れは GameObject のローカルの空間で計算する（草木の GameObject を回すと、風の向きも回る）。草の葉（b④）の風はまだ無い
- 簡易にしているところ: 草木はレイの影と遮蔽（AO）に映らない（レイの影のフレームでは、草木の影も無い）。Debug の Scene の窓のクリックでは選べない（後ろの物が選ばれる）。LOD の段の境では、形がぱっと替わる（ディザの切り替えは後）。Game と Scene の窓の「表示」の「色分け: LOD の段」では、1 本ごとの今の段の色で塗る（「色分け: 物ごと」では塗り分けない。番号の無い物の、暗めの灰色）。1 本ごとの色のゆらぎ、焼けた度合い、年齢は、まだ絵に出ない（値は GPU まで届いている。風の位相は使う）。輪郭線は付かない。どれも後の段で足す
- 動作確認: DemoScene で J を押すと、地形の見本の上に、石（小川の水際。つぶした球の変種 3 つ × LOD 2 段）と低木（斜面の群れ。45 m より遠い物は描かない）が出る

## 2D / UI（画面の画像）

UI は合成の後の 8 ビットの出力に、見た目の色で描く（9e1a の線形の色の後も、色とテクスチャは前と同じ値。テクスチャは見た目の値の SRV で読む。「色の扱い（線形の色と HDR）」の節）。

GameObject に `Engine::UiImage` を付けると、画面に重ねる 2D の四角（HUD、メニュー、フェード、ダイアログの枠）を描く（Engine の `SpritePass`）。四角は、テクスチャ（無ければ白）に色を掛けた物で、アンカーと基準の解像度で置く。ポストエフェクトの後に描くので、ブルーム、出口の色、ディザ、FXAA は掛からない。UiImage の無い場面の絵は前と同じ。

```cpp
Engine::GameObject& icon = CreateObject("Icon");
Engine::UiImage& image = icon.AddComponent<Engine::UiImage>();
image.SetTexture(GetServices().GetAssetManager().LoadTexture("Textures/Checker.png")); // 描く絵（無ければ白で、色だけの四角）
image.SetColor(Engine::Vector4(1.0f, 1.0f, 1.0f, 1.0f));                   // テクスチャに掛ける色（各成分 0〜1。A で透ける。既定は白）
image.SetUvRect(Engine::Vector4(0.0f, 0.0f, 0.5f, 0.5f));                  // テクスチャのどこを描くか（左上の角の UV と幅・高さ。既定 (0, 0, 1, 1)）
image.SetAnchors(Engine::Vector2(1.0f, 1.0f), Engine::Vector2(1.0f, 1.0f)); // アンカーの最小と最大（画面に対する 0〜1。左下が (0, 0)。ここは右上の隅）
image.SetPivot(Engine::Vector2(1.0f, 1.0f));                               // ピボット（四角の中の点。左下が (0, 0)。位置と回転の基準。既定 (0.5, 0.5)）
image.SetAnchoredPosition(Engine::Vector2(-24.0f, -24.0f));                // アンカーからの位置（基準の解像度の画素。y は上向き。既定 (0, 0)）
image.SetSizeDelta(Engine::Vector2(128.0f, 128.0f));                       // 大きさ（点のアンカーなら大きさそのもの。伸びるアンカーなら足す量。既定 (100, 100)）
image.SetRotation(Engine::Math::ToRadians(15.0f));                         // ピボットの周りの回転（左回りが正。既定 0）
image.SetOrderInLayer(1);                                                  // 重なる四角の順（層 → 層の中の順 → UI の親の数 → 付けた順で、後の物が上。既定 0）
```

- 置き方: 単位は「基準の解像度の画素」で、y は上向き（画面の左下が (0, 0)）。四角の大きさは「(アンカーの最大 − 最小) × 画面の大きさ + 大きさの差」、ピボットの位置は「アンカーの最小と最大をピボットで混ぜた点 + アンカーからの位置」。アンカーを点にすると、画面の端や真ん中に付いたまま動き、伸ばすと画面に合わせて伸びる（全画面のフェードは、アンカー (0, 0)〜(1, 1)、大きさの差 (0, 0)）。`SetNativeSize()` は、アンカーを点にしてから、大きさをテクスチャの画素の大きさ × UV の大きさにする
- 基準の解像度: Scene ごとに `SetUiCanvasSettings` で置く（既定は基準 1280 × 720、合わせ 0.5。窓の既定と同じ大きさなので、既定では 1 単位 = 1 画素）。画面（`GetServices().GetViewport()` の大きさ。Debug は Game の窓の中身。8c-1）が基準と違う大きさなら、置き方の全部に同じ倍率を掛ける。倍率は、幅の比と高さの比を、合わせの値（0 は幅、1 は高さ）で重み付きの幾何平均で混ぜた物（0.5 なら 2 つの比の積の平方根）

```cpp
// Scene の OnLoad で（基準を 1920 × 1080 にし、縦にだけ合わせる）
SetUiCanvasSettings({ .m_referenceResolution = Engine::Vector2(1920.0f, 1080.0f), .m_matchWidthOrHeight = 1.0f });
```

- UV の四角: FW の UV の決まり（テクスチャの左上が (0, 0)、v は下向き）で、置き方の y（上向き）とは逆。Unity の UV（左下が原点）の数は v を直して写す（Unity の (x, y, 幅, 高さ) は (x, 1 − y − 高さ, 幅, 高さ)）。幅か高さが負なら、その向きに裏返して描く
- 描く順: SpritePass はポストエフェクトの後、デバッグの線の前（全体の並びは「資産（Assets）」の節の「Material の描き方（両面、切り抜き、半透明）」の「描く順」）。深度を書かず、乗算済みでないアルファで混ぜる（裏返した四角も描く）。重なる四角は、層（`SetLayer`）→ 層の中の順（`SetOrderInLayer`）→ UI の親の数（同じ層と順なら、親の後に子。9e4b）→ 付けた順（Scene に登録した順）で、後の物が上に出る。テクスチャが同じ四角が続くと、まとめて 1 回で描く。デバッグの線と ImGui の窓は UI の上に出る
- クリック: `image.IsScreenPointInside(GetInput().GetMousePosition())` で、マウスが描く四角の中かを見る（回転と拡大も、描くのと同じ計算。マウスの位置は画素の番号なので、画素の真ん中で見る。倍率 1 の整数の四角では、当たる画素と描く画素が同じで、隙間なく並べた四角の境目の画素は 1 つだけに当たる）。止めた UiImage は当たらない。色の A が 0 の四角は描かないが当たる（見えないクリックの所に使える）。ImGui の窓の上のクリックは、ImGui がマウスを取るので届かない（Debug の Game の窓の絵の上は届く。マウスの位置は絵の左上からの画素。8c-1）。重なる四角のどれが上かと、UI の上で 3D の物へのクリック（カメラの Alt + 左ドラッグなど）を止めるかは、Game が決める
- 入れ子（9e4b）: UiImage と UiText は、Transform の親をたどって、最初に見つかった「動いている UiImage（無ければ UiText）を持つ GameObject」の四角を親にする（`Engine/Scene/UiHierarchy.h` の `FindUiParent` と `TryResolveUiFrame`。見つからなければ画面が親で、前と同じ値）。子のアンカーは親の四角に対する割合、位置と大きさの差は基準の解像度の画素（画面が親のときと同じ単位）で、親の回転と大きさ（倍率も）が子に効く。間の UI を持たない GameObject は、まとめるための箱として素通りする（その Transform の位置・回転・大きさは UI に効かない。UI は置き方の値だけで動く）。止めた親（GameObject の `SetActive(false)`）の子は描かれない。親の UI の部品だけを止める（`SetEnabled(false)`）と、その GameObject は UI の親でなくなり（同じ GameObject に動いている UiText があれば、そちらが親）、子はその上の UI の親（無ければ画面）に付く。親の四角が作れない（大きさ 0 など）と、子孫も描かない。グループの透明度 `SetGroupAlpha(0〜1)`（既定 1。UiImage と UiText）は、自分と子孫の色の A に掛かる（パネルを薄くして消す演出を、子を 1 つずつ触らずに作れる）。当たり（`IsScreenPointInside`）も、描くのと同じ入れ子の四角で見る。描く順は木の順（親、その子、次の兄弟）ではないので、同じ層と順で重なる 2 つのパネルでは、前のパネルの子が後のパネルの上に出る（重なるパネルは、層の中の順を分ける）。子ごとに親をたどって四角を作る（深さの 2 乗。UI の数百までなら困らない）。階層で UI の物を選ぶと、軸の線、F、ダブルクリック、ギズモは Transform の位置に効くが、UI は動かない

```cpp
// パネル（画面が親）と、その中のボタン（パネルが親）。Transform の親子が、そのまま UI の入れ子になる
Engine::GameObject& panel = CreateObject("Panel");
Engine::UiImage& panelImage = panel.AddComponent<Engine::UiImage>();
panelImage.SetSizeDelta(Engine::Vector2(360.0f, 240.0f));                         // 画面の真ん中の 360 × 240
Engine::GameObject& button = CreateObject("Button");
button.GetTransform().SetParent(&panel.GetTransform(), false);
Engine::UiImage& buttonImage = button.AddComponent<Engine::UiImage>();
buttonImage.SetAnchors(Engine::Vector2(0.5f, 0.0f), Engine::Vector2(0.5f, 0.0f)); // パネルの下の真ん中
buttonImage.SetPivot(Engine::Vector2(0.5f, 0.0f));
buttonImage.SetAnchoredPosition(Engine::Vector2(0.0f, 16.0f));
buttonImage.SetSizeDelta(Engine::Vector2(200.0f, 48.0f));
panelImage.SetRotation(Engine::Math::ToRadians(10.0f));                           // ボタンもパネルと一緒に回る
panelImage.SetGroupAlpha(0.5f);                                                   // パネルとボタンが一緒に半分透ける
```

- 9 スライス（9e4b）: `SetNineSlice(Engine::UiNineSlice{ 左, 上, 右, 下, 枠の倍率, 真ん中を描くか })` で、UV の四角を枠の幅（テクスチャの画素。絵の左・上・右・下）で 3 × 3 に分け、角は伸ばさず、辺と真ん中を伸ばして描く（`Engine/Scene/UiNineSlice.h`。Unity の Image の Sliced と同じ考え方）。枠の倍率 1 なら、テクスチャの 1 画素が基準の解像度の 1 画素。四角が枠より小さい軸は、両側の枠を同じ割合で縮める。UV の裏返し（負の幅か高さ）は絵ごと裏返す（画面の左に絵の右の枠が来る）。四角は最大 9 枚になるが、同じテクスチャの続きなので 1 回で描く。回転と入れ子も、そのまま効く。テクスチャが無いか、枠の幅が全部 0（既定）なら、ふつうの四角。当たりは四角の全体。辺を並べる形（タイル）は無い

```cpp
// 48 × 48 の枠の絵の、左・上・右・下 16 画素を枠にする（真ん中を描く。枠の倍率 1）
image.SetTexture(GetServices().GetAssetManager().LoadTexture("Textures/Ui/PanelFrame.png"));
image.SetNineSlice(Engine::UiNineSlice{ 16.0f, 16.0f, 16.0f, 16.0f, 1.0f, true });
```

- 動作確認の DemoScene: 下の端に横いっぱいに伸びる半透明の黒い帯、その上の真ん中の青いボタン、左上の暗い板、右上の少し回した市松模様のアイコン（Checker.png の左上の 4 分の 1 を、絵の大きさのまま）を置く（`DemoScene.cpp` の `CreateUiDemo` と `kUi*`）。ボタンを左クリックすると、左上の板と、その中の字が出たり消えたりする（Game の見本の Component `UiToggleButton` が、板の GameObject を `SetActive` で切り替える。Alt か右・中のボタンを押している間の左は押し始めにせず、押している間に Alt が来たら取り消す。押して同じフレームに離したタップも 1 回のクリックになる）。Debug 構成では、UI も Game の窓の中に、Game の窓の中身の大きさに合わせた倍率で出る（8c-1。前は、左右にドッキングした階層とインスペクターの窓が、左上の板の大半と右上のアイコンを隠した）。見本の流れの LoadingScene は、進み具合のバー（地と済んだ分の 2 つの UiImage。済んだ分はピボットを左の端にして、幅を変える）と、右下の回る四角（`SetRotation`）を置く。画面を黒で覆う `Engine::ScreenFade` は、全画面の UiImage を層 255 に置く（「裏の読み込みとシーンの切り替え」の節。8e）。U（ToggleUiSamples）で、9 スライスと入れ子の見本を出す・消す（起動したときは消してある。`DemoScene.cpp` の `CreateUiSamples`。9e4b）: 右の真ん中に、自作の枠の絵（`Assets/Textures/Ui/PanelFrame.png`。48 × 48 の角の丸い枠）を枠の幅 16 で伸ばしたパネルを置き、その UI の子に、パネルの幅に合わせて伸びる題名の字、ゆっくり回って字ごと薄くなったり戻ったりする四角（Game の見本の Component `UiSpinSample` が、回転とグループの透明度を変える）、押すと回る四角を出し入れするボタン（`UiToggleButton`。字はボタンの子）を置く。窓の大きさを変えても、枠の角の丸みと線の太さは伸びない
- インスペクター（Debug 構成）: UiImage の見出しに「テクスチャ」（画素の大きさを出すだけ）と「親の四角」（UI の親の名前か「画面」。出すだけ。9e4b）、「色」（アルファも同じ欄）「UV の位置」「UV の大きさ」「9 スライスの左」「9 スライスの上」「9 スライスの右」「9 スライスの下」「枠の倍率」「真ん中を描く」「グループの透明度」「アンカーの最小」「アンカーの最大」「ピボット」「位置」「大きさ」「回転」「層」「層の中の順」の欄が出る。アンカーは、最小 ≤ 最大になる値だけを置く。「コードとしてコピー」には 11 行が、既定の値でも全部出る（テクスチャは大きさのコメント。9 スライスの 6 つの欄は `SetNineSlice(Engine::UiNineSlice(…))` の 1 行）
- 簡易にしているところ: 四角とテクスチャと色（と 9 スライス）だけ（角丸の式、辺を並べる 9 スライス、四角の切り抜き（マスク）は無い。字は「文字」の節の UiText）。入れ子の子の自動の並べ（縦や横に詰める）、画素にそろえる印、点のサンプラー（ドット絵）、画面の縦横の比で基準の解像度を広げる・縮める合わせ方、ワールドの空間に置く 2D の絵は無い（ワールドの点に出す字は「文字」の節の WorldText）。倍率が 1 でない画面では、四角の縁が画素の間に来て少しにじむ。テクスチャは端を伸ばす線形のサンプラー（ミップあり）で読む
- 1 フレームの数（FW12）: 四角（字も 1 字 1 つ）の頂点は、毎フレーム、アップロードのリングの 1 フレームの区画から切り出す（四角 1 つ 96 バイト）。区画（16 MiB。3 の段の P-2 で 1 MB から 4 MiB に、DOD-1 の ③ で 16 MiB に上げた）の残りに入らない分は描かず、Warn を 1 回出す（DemoScene の UI は字を入れて約 100〜200 個。1 MB の区画のときに 2 万個を積むと、並べた順の前の約 1 万個だけが出た。4 MiB では約 4 万個まで入る見込みだった）。SpritePass はデバッグの線より先に区画を使うので、四角で区画を使い切ると、デバッグの線も描けなくなる（線の Warn も出る）。粒（ParticlePass）はさらに前に区画を使う。1 フレームに 16,384 粒（512 KiB）までなので、ふつうは四角と線の分が残るが、前のパスが区画を多く使うフレームでは、粒の後に残りがほとんど無く、四角と線が描けないことがある（「パーティクル」の節）。Debug で Scene の窓も描くフレームは、Game の視点の粒・四角・線が、編集用の視点の分を区画の終わりに残して数える（「Debug の画面」の節の「Scene の窓」。8c-2）。FW11 は頂点のバッファを回して使うので、数の上限が無かった

## 文字

画面に重ねる字のための、字体と字のアトラス（`Engine::Font`。`Engine/Graphics/Font.h`）。字体は Windows の DirectWrite でシステムのフォントから開き、字は求められたときに 1 字ずつ SDF（符号付きの距離の場。縁からの距離を、中が大きく外が小さい値にした画素）にして、1 チャンネルのテクスチャ（アトラス）に入れる。外部のライブラリは使わない。

```cpp
// Scene の OnLoad の中（m_font は Scene のメンバの std::shared_ptr<Engine::Font>。Font は持っている間だけ残り、手放すとアトラスも消える）
m_font = GetServices().GetAssetManager().LoadFont(L"Yu Gothic UI"); // 無い PC では Error と nullptr
if (m_font) {
    m_font->EnsureGlyphs(Engine::DecodeUtf16(L"スコア 0123456789")); // 先に入れておくと、初めて出すフレームが重くならない
}
```

- 読み方: `GetServices().GetAssetManager().LoadFont(L"Yu Gothic UI")`（太字は `LoadFont(L"Yu Gothic UI", Engine::FontWeight::Bold)`）。ファミリーの名前は DirectWrite の名前（英字の大文字小文字は区別しない）。その PC に無い字体と、DirectWrite を使えないときは、Error を出して nullptr を返す（止まらない）。ファイルの字体（フォントを同梱する形）は読めない
- 字の入れ方: `font->EnsureGlyphs(字の番号の列)` で、まだ無い字だけを入れる（UTF-16 の文字列は `Engine::DecodeUtf16`（`Engine/Utility/StringConvert.h`）で字の番号にする。サロゲートの対は 1 字、対になっていないサロゲートは U+FFFD）。1 字につき、字形を 1 em = 192 画素で 1 ビットにして距離を測るので、Release で 1〜4 ms、Debug で 5〜20 ms ほどかかる（2026-10 に開発の PC で、かなと漢字で測った値）。初めて出す字の多い文は、場面の読み込み（`OnLoad`）で入れておく
- アトラス: 1 em = 48 画素、縁から内と外へ 6 画素までの距離を 0〜255 にした R8 のテクスチャ（`Texture::CreateWritableR8`。2048 × 2048 で 4 MB）に、棚詰めで入れる（かなと漢字で約 1,100 字）。満ちたら同じ大きさのページを足す。字を外す口は無い（Font を手放すと全部消える）。決まりは `FontAtlasSettings`（Font を作るときに渡す。`LoadFont` は既定の値）。字ごとの UV の四角、基準線からの字の四角、送りの幅は `font->FindGlyph(字の番号)` で読める
- 字体に無い字: 字体の .notdef（四角に × など）の字形で入れ、字ごとに 1 回だけ Warn を出す（絵文字など。Yu Gothic UI は常用の漢字と記号を持つ）。制御文字（改行、タブなど U+0000〜U+001F と U+007F）は入れない
- 作れない字: 画素化かページの作成に失敗した字と、ページより大きい字形は、送りの幅だけの字にして、字ごとに 1 回 Error を出す（その字を求めるたびに `EnsureGlyphs` は false を返す）
- Scene をまたぐ字体: AssetManager は Font を `weak_ptr` で覚えるので、Scene ごとに `LoadFont` すると、Scene を切り替えるたびに前の Font とアトラスが消え、次の Scene の `OnLoad` で字を 1 字ずつ入れ直す。いくつもの Scene で使う字体は、Scene の外（GameMain など）で 1 回読んで持つ（見本の流れは `SceneFlow` が持ち、3 つの Scene に渡す。8e。「裏の読み込みとシーンの切り替え」の節）
- 終わり: AssetManager の Finalize で、まだ使われている Font の Warn を出し、Font からデバイスを外す（その後に入れようとした字は、Error を 1 回出して送りの幅だけの字になる。作ったページは、そのまま描ける）
- R8 のテクスチャ: Game が `Texture::CreateWritableR8` で作った R8 のテクスチャは、シェーダーで読むと (r, 0, 0, 1) になるので、UiImage や Material に付けると赤く出る（字のアトラスのページは Font が持つ物で、UiImage には付けない）
- 簡易にしているところ: カーニングと合字（字形の置き換え）は無い（字の番号ごとに 1 つの字形）。代わりの字体（フォールバック）は無い。フォントのファイルを読む口は無い（システムのフォントだけ）。1 チャンネルの SDF なので、大きく描くと細い角が少し丸くなる。アトラスにミップは無い。読むのはメインのスレッドだけ

画面に重ねる字は、GameObject に `Engine::UiText`（`Engine/Scene/Components/UiText.h`）を付けて描く。四角は UiImage と同じ置き方（アンカー、ピボット、位置、大きさ、回転。基準の解像度の画素）で、その中に字を並べる。字は、アトラスの SDF から SpritePass が UiImage と同じ並びで描く（ポストエフェクトの後。ブルーム、出口の色、ディザ、FXAA は掛からない）。

```cpp
// Scene の OnLoad の中（m_font は上の LoadFont で読んだ物）
Engine::GameObject& title = CreateObject("Title");
Engine::UiText& text = title.AddComponent<Engine::UiText>();
text.SetFont(m_font);                                                       // nullptr なら描かない
text.SetText(L"DirectX12 Framework のデモ");                                // 文は UTF-16（L"..."）。改行は \n
text.SetFontSize(40.0f);                                                    // 1 em の大きさ（基準の解像度の画素）
text.SetOutlineColor(Engine::Vector4(0.0f, 0.0f, 0.0f, 1.0f));
text.SetOutlineWidth(3.0f);                                                 // 縁取りの太さ（基準の解像度の画素。0 で無し）
text.SetHorizontalAlignment(Engine::UiTextHorizontalAlignment::Center);
text.SetAnchors(Engine::Vector2(0.5f, 1.0f), Engine::Vector2(0.5f, 1.0f)); // 画面の上の真ん中に付ける
text.SetPivot(Engine::Vector2(0.5f, 1.0f));
text.SetAnchoredPosition(Engine::Vector2(0.0f, -20.0f));
text.SetSizeDelta(Engine::Vector2(800.0f, 56.0f));
text.SetWrapEnabled(false);                                                 // 改行の所だけで行を変える
```

- 並べ方: 四角の左上から、行送り（字体の行の高さ × 字の大きさ × `SetLineSpacing`）、横の揃え（`SetHorizontalAlignment`。左・真ん中・右）、縦の揃え（`SetVerticalAlignment`。字の塊を上・真ん中・下）で並べる。改行は `\n`（`\r\n` と `\r` も）。タブとほかの制御文字は飛ばす。四角の幅で折り返し（`SetWrapEnabled(false)` なら改行だけ）、折る所は字の間（日本語）と英字の語の前の空白で、1 行より長い語は語の中で折る。折った所の空白は次の行に出さない。四角からはみ出した字は切らない。カーニングは無い（Yu Gothic UI の送りの幅のまま）
- 禁則: 行の頭に「。」「、」「」」「）」「？」「！」「・」「ー」「っ」「々」など（W3C の JLREQ の行頭禁則の字）が来るときと、行の終わりに「「」「（」など（行末禁則の字）が来るときは、前の字と一緒に次の行へ送る（続いても、まとめて送る。ぶら下げはしない）。送ると前の行が空になるときは、禁則を見ずに折る
- 縁取り: `SetOutlineWidth` と `SetOutlineColor`（既定は黒で、太さ 0 なので出ない）。字の外の輪として描く（半透明の字の中に縁取りの色は出ない）。太さの上限は字の大きさ × 5/48（アトラスの広がり 6 画素から、滑らかにする分を引いた所）で、越えたら上限で描く。縁取りのある字は、全部の字の縁取りを先に、字の中を後に描くので、隣の字の縁取りが前の字の中に重ならない
- 字の縁: SDF を画面の上での値の変わり方で滑らかにするので、拡大しても縮めても、縁の滑らかな所は 1 画素ほど。字の大きさがアトラスの 1/4（12 画素）より小さいと、縁がちらつくことがある
- 描く順と重なり: UiImage と同じ（層 → 層の中の順 → UI の親の数 → 積んだ順で、後の物が上）。ボタンの上に字を出すには、字をボタンの UI の子にする（字の Transform の親をボタンにする。親の後に描かれる。9e4b）か、字の層の中の順をボタンより大きくする
- 字を入れる時: `SetText` と `SetFont` で、文の字（制御文字を除く）をアトラスに入れる（初めての字が多いと、そのフレームが重い。場面の読み込み（`OnLoad`）で済ませる）
- 色の A: 字の色の A が 0 で縁取りも無ければ描かない。字の A が 0 でも縁取りがあれば、縁取りだけを描く
- インスペクター（Debug 構成）: UiText の見出しに、フォント（ファミリーと太さ、字の数、アトラスの枚数）、「文」（打ち終えて欄を離れると入る）、「字の大きさ」「色」「縁取りの色」（どちらもアルファも同じ欄）「縁取りの太さ」「横の揃え」「縦の揃え」「行の間隔」「折り返し」「グループの透明度」、「親の四角」（UI の入れ子の親の名前か「画面」。出すだけ。9e4b）と、置き方の 6 つの欄、「層」「層の中の順」が出る。「コードとしてコピー」は、`SetText(L"...")`（`\`、`"`、改行、タブは逃がす）と値の 17 行と、フォントのコメント 1 行
- 動作確認の DemoScene: 上の真ん中に黒い縁取りの白い題名、下のボタンの上に「板を出し入れ」、左上の板の中に折り返しと禁則の見本の文（禁則が無ければ 2 行目の頭が「、」になる所を「で、」から始める）を置く（`DemoScene.cpp` の `CreateUiDemo` と `kUi*`。字体はシステムの Yu Gothic UI で、GameMain が 1 回読んで `SceneFlow` が持つ物。8e）。題名は上の真ん中、板は左上の隅に付くので、幅 ÷ 高さが約 1.45 より小さい窓（4:3 など）では題名の左の端が板に重なり、約 1.27 より小さいと板の字にも重なる（基準 1280 × 720、合わせ 0.5 の決まりどおり）
- UiText の簡易にしているところ: 当たりの確かめ（`IsScreenPointInside`）は無い（ボタンは UiImage で作る）。字ごとの色（リッチテキスト）、字の影、ルビ、縦書き、字の大きさの自動の合わせは無い。字の並べ方は、毎フレーム作り直す（四角の幅が窓の大きさで変わるため）

ワールドの 1 点に出す字（案内の字、看板）は、GameObject に `Engine::WorldText`（`Engine/Scene/Components/WorldText.h`）を付けて描く。点は GameObject のワールドの位置で、字の塊はいつもカメラに正面を向ける（画面に平行。回転と大きさの倍率は使わない）。字の並べ方と縁取りは UiText と同じ（同じ Font の SDF、同じ並べ方と禁則）。描くのは `WorldTextPass`（ポストエフェクトの後、画面の 2D の前。ブルーム、出口の色、ディザ、FXAA は掛からない）。

```cpp
// Scene の OnLoad の中（m_font は上の LoadFont で読んだ物）
Engine::GameObject& guide = CreateObject("GuideText");
guide.GetTransform().SetLocalPosition(Engine::Vector3(0.0f, 1.8f, 3.0f)); // 字を出す点（ワールドの位置）
Engine::WorldText& text = guide.AddComponent<Engine::WorldText>();
text.SetFont(m_font);                                                      // nullptr なら描かない
text.SetText(L"E: 座る");
text.SetFontSize(18.0f);                                                   // 画面で一定なら基準の解像度の画素、世界の大きさなら m
text.SetOutlineColor(Engine::Vector4(0.0f, 0.0f, 0.0f, 1.0f));
text.SetOutlineWidth(2.0f);
text.SetBackgroundColor(Engine::Vector4(0.0f, 0.0f, 0.0f, 0.5f));          // 地の板（A が 0 なら無し）
text.SetFadeStartDistance(12.0f);                                          // 12 m から 18 m で薄くなって消える
text.SetFadeEndDistance(18.0f);
```

- 大きさの形（`SetSizeMode`）: `ScreenConstant`（既定。画面で一定。字の大きさ・縁取りの太さ・余白の単位は基準の解像度の画素で、UI と同じ倍率を掛けるので、近くても遠くても画面で同じ大きさ）と `World`（世界の大きさ。単位は m で、遠いと小さく、透視でない投影でも同じ式で出る）。字の大きさは 0 より大きく 1024 以下
- 並べ方: 点を字の塊のピボット（`SetPivot`。既定は真ん中 (0.5, 0.5)、x は右、y は下。(0.5, 1) なら下の真ん中が点に来る）に合わせる。行は改行と、`SetMaxWidth`（0 より大きいとき、その幅で折り返す。既定 0 は改行だけ）で変える。横の揃え（既定は真ん中）は、塊の幅の中で行ごとにそろえる。行の間隔は `SetLineSpacing`
- 物の陰（`SetOccluded`。既定は true）: 字の画素ごとに、点の深さ（点からカメラの方へ `SetDepthBias`（m。既定 0.05）だけ寄せた所）と、場面の深度（SceneTargetPass の的。MSAA なら解決した物）を比べ、物の方が手前なら描かない。字の塊は全部が点の深さで比べるので、斜めの壁に字の半分が埋まることは無い。false なら、いつも上に描く（壁の奥の目印など）。その視点の深度を読めないとき（場面の的が無いなど）は、隠さずに描く
- 遠さで消す: カメラから点までの距離が `SetFadeStartDistance` から `SetFadeEndDistance` の間で、字・縁取り・地の板の A を 1 から 0 に直線で下げる。終わりが 0 以下（既定）なら消さない。終わりが始まり以下なら、終わりの距離で急に消える
- 地の板: `SetBackgroundColor` の A が 0 より大きいと、字の塊の四角を `SetBackgroundPadding`（字の単位。既定 6）だけ広げた板を、字の後ろに 1 枚描く
- 重なり: 字の塊どうしは、遠い物から先に描く（近い字が上）。1 つの塊の中は、板 → 全部の字の縁取り → 字の中の順
- 視点: メインの視点だけに描く（Debug 構成の Scene の窓の視点と、影や映り込みの視点には出ない）。カメラの後ろの点は描かない
- 字を入れる時と色の A: UiText と同じ（`SetText` と `SetFont` でアトラスに入れる。字の A が 0 で縁取りも板も無ければ描かない）
- インスペクター（Debug 構成）: WorldText の見出しに、フォント、「文」「大きさの形」「字の大きさ」「色」「縁取りの色」「縁取りの太さ」「横の揃え」「行の間隔」「折り返しの幅」「ピボット」「物の陰に隠れる」「深度のずらし」「地の板の色」「地の板の余白」「消え始める距離」「消え終わる距離」の欄が出る。「コードとしてコピー」と保存も同じ欄
- 動作確認の Scene: テストの Scene の `WorldText`（`Source/Game/Scenes/Tests/WorldTextTestScene.cpp`）に、壁の奥の隠れる字と隠さない字、2 m・6 m・14 m の画面で一定の字、世界の大きさの 2 行の看板、地の板つきで 12〜18 m で消える字を置く
- 1 フレームの数（FW12）: 字の四角は SpritePass と同じ 96 バイトで、アップロードのリングの 1 フレームの区画から切り出す（入らない分は描かず、Warn を 1 回出す）。隠れる字が 1 つでもあると、場面の深度を読むために、MSAA の的では深度の解決が 1 回入る（ほかのパスと共有）
- WorldText の簡易にしているところ: 字の塊を傾けて置く形（看板を壁に貼る、など）は無い（いつもカメラの正面）。字の塊の画素ごとの深さは無い（全部が点の深さ）。地の板の角丸と絵、当たりの確かめ、字の自動の重なりよけは無い。並べ方は、毎フレーム作り直す

## 複数スレッドの記録と計算のキュー

7 の段の 7d で入れた、D3D12 で描画を速くする形（規範は FW12-GPU-009〜011。解説は GameDevHub の `Knowledge/DirectX12/dx12-guide-multithreading.md`）。D3D11 では即時のコンテキスト 1 つに順に積むしかなかった物が、D3D12 ではコマンドリストをどのスレッドでも記録でき、キューが 3 種類あり、同期は自分で見る。

- 記録の束（`RenderSystem`。パスは `IRenderPass::GetRecordingBatch` で自分の束を答える）: パスを 4 本のコマンドリスト（`GraphicsDevice::kCommandListSlotCount`。束 × 組のアロケーター 12 個）に分けて記録し、`GraphicsDevice::EndFrame` が束の順に 1 回の `ExecuteCommandLists` で出す

| 束 | 番号 | 中身 | 記録するスレッド |
|---|---|---|---|
| 前 | 0 | `BeginFrame` の裏のバッファの消去、空から作る環境の光の作り直し（環境の光に効く空の値が変わったフレームだけ。9e1c）、FrameCB（b0）の書き込み、点光源とスポットの絞り込みと箱への振り分けと LightCB（b8）の書き込み（視点ごと。区切りは `PunctualLights`。9e5a）、Game の計算（`GpuCompute` にためた頼み。区切りは `GameCompute`。9e4）、計算のキューを使わないフレームの `RaytracingScene::Build`、Debug の最後の的の遷移と消去（終わりに。8c-1）。Debug で編集用の視点も描くフレームは、編集用の FrameCB の書き込みと、編集用の的の遷移と消去も（8c-2） | 主 |
| 影 | 1 | `ShadowPass`（`RecordingBatch::Shadow`）。Debug で Game の窓が見えないフレームは開かない（撮る頼みのあるフレームを除く。8c-2） | ワーカー（`WorkerThreads`。1 本） |
| 場面 | 2 | `SceneTargetPass`、`OpaquePass`、`SkyPass`、`OutlinePass`、`TransparentPass`（`RecordingBatch::Scene`）。Debug で Game の窓が見えないフレームは開かない（同じ） | 主（影の束と同時） |
| 後 | 3 | `ParticlePass`、`AmbientOcclusionPass`、`EditorLinePass`（Debug。編集用の視点だけに描く。8c-2c）、`PostEffectPass`、`SpritePass`、`DebugLinePass`、Game のパス（`RecordingBatch::Main`。既定。Debug で Game の窓が見えないフレームは、ここまでを描かない）、Debug で Scene の窓が見えるフレームは編集用の視点（`RecordEditorView`。`IsDrawnInEditorView` のパスを足した順に。影の絵も、ここで編集用の視点の段で描き直す。区切りは `EditorView`。8c-2）、`ImGuiPass`（いつも最後。8c-1）、スクリーンショットの読み戻し、PRESENT への遷移 | 主（全部の束がそろってから） |

- 束ごとに `RenderContext`（自分のコマンドリストと 4・6 の口、自分の `ResourceStateTracker`、今の描く先、影の絵と TLAS の枡の番号）を持ち、束の頭で `RenderSystem::BindFrameBindings` が Engine のルートシグネチャ・b0・b8・テクスチャの番号（白、影の絵、レイの影か AO のフレームは TLAS と幾何の表）・描く先と Viewport と Scissor を置く（`RestoreFrameBindings` と同じ物。ルートの引数と描く先はコマンドリストをまたいで残らない）。パスは同じ束の前のパスにだけ頼り、ためた遷移は自分の束の中で出し切る。並べて記録する間に同じ資源の状態を書く束は 1 つだけ（影の絵は影の束、場面の的は場面の束。裏のバッファは前と後の束。Debug の編集用の視点は、全部の束がそろった後の後の束で、影の絵を描き直す）
- ワーカーが触ってよいのは、自分の束の物と、スレッド安全な物（`UploadRing` の切り出しは atomic の bump、`PipelineStateCache` は mutex）だけ。枡の借り・返し（`GpuDescriptorHeap`、`DescriptorAllocator`）、遅延解放（`ReleaseLater`）、資源の作成、読み込みの写し（`ResourceUploader::Begin`）は主のスレッドだけ（Initialize したスレッドを覚えてアサート）。「入る分だけ切り出す」パス（粒、画面の四角、デバッグの線、AO）は後の束に置く（数えている間にほかのスレッドが切り出さない）。Debug で編集用の視点も描くフレームは、Game の視点のこのパスが、編集用の視点が区画の残りを数えずに切り出す分（影の束と場面の束で使った量と 8 枠と、格子の線の頂点。8c-2c）を、区画の終わりに残す（`RenderContext::m_reservedRingBytes`。8c-2）。8e で足した資産の裏読みの働き手（`AssetLoadWorker`。`WorkerThreads` とは別のスレッド 1 本）は、描画の束を記録せず、CPU の仕事（ファイルの読みと解析とミップ）だけを行って結果を値で返す（FW12-THR-001。「裏の読み込みとシーンの切り替え」の節）
- 読み込みの束（`ResourceUploader` の `Begin` / `End`）は、何も積まなかったとき（裏読みの `Update` で、音とモーションだけを受け取ったフレームなど）は出さずに閉じ、待たない
- キュー（`GraphicsDevice`）: 3 本。キューをまたぐ仕事は、キューごとのフェンスと GPU 側の `ID3D12CommandQueue::Wait`（`GpuFence::WaitOnQueue`）で同期する（CPU は待たない）。CPU が待つのは `BeginFrame` の直接のフェンスだけで、遅延解放・枡の返し・リングの区画・計算のアロケーターの再利用も直接のフェンスの値で見る（直接 N が計算 N を待つので、その値で足りる）

| キュー | 出す物 | フェンス | 待ち方 |
|---|---|---|---|
| 直接（DIRECT） | このフレームに記録した束（ふつうは 4 本。Debug で Game の窓が見えないフレームは前と後の 2 本。8c-2） | `m_fence`（フレームの進み） | `BeginFrame` が、同じ番号の組を最後に使ったフレームの値を CPU で待つ |
| 計算（COMPUTE） | レイの影と AO のフレームの `RaytracingScene::Build`（スキンの計算シェーダー、BLAS、TLAS。`OpenComputeCommandList` / `SubmitCompute`） | `m_computeFence` | 直接のキューが `EndFrame` で、そのフレームの値を GPU 側で待ってから束を出す |
| 写し（COPY） | 読み込みの写し（`ResourceUploader`。`CreateBufferWithData` のバッファと、`Texture` の `CopyTextureRegion`。8e の裏読みの GPU の段も、`AssetManager::Update` が 1 フレームに 1 つの束にまとめて同じ道で写す） | `ResourceUploader` の写しのフェンス | 直接のキューが GPU 側で待ってから後処理のリスト（テクスチャを COMMON から PIXEL_SHADER_RESOURCE へ）を出し、CPU は直接のフェンスを 1 回待つ（待つ回数は 1 本だったときと同じ。直接のキューに積まれた前のフレームの仕事も待つので、裏読みで Texture か Mesh を作ったフレームは、その分だけ長い） |

```text
フレーム N の CPU: BeginFrame（直接のフェンスの N-3 の値を待つ）→ 前の束 → 計算のリストを出す（計算のフェンスに N）→ 影の束（ワーカー）と場面の束（主）を同時に記録 → ワーカーを待つ → 後の束
                → EndFrame（直接のキューに Wait(計算 N) → 記録した束（ふつうは 4 本）を出す → Present → 直接のフェンスに N）
フレーム N の GPU: 計算のキュー  [スキン・BLAS・TLAS (N)] → Signal 計算 N
                  直接のキュー  [後 (N-1)] → Wait 計算 N → [前 (N)] [影 (N)] [場面 (N)] [後 (N)] → Present → Signal 直接 N
読み込み（起動時と、裏読みの Update）: Begin → 写しのリスト（COPY）と後処理のリスト（DIRECT）に記録 → End（写しのキューに出す → Signal 写し → 直接のキューに Wait 写し → 後処理を出す → 直接のフェンスを CPU で待つ）
```

- 資源の状態（FW12-GPU-009）: キューをまたぐテクスチャは、渡す側のキューで COMMON にして終え（写しのリストの `COPY_DEST → COMMON`。写しのキューで触った資源は減衰でも COMMON に戻るが、内蔵の Intel の GPU ベースの検証は減衰を追わないので明示する）、受ける側のキューで COMMON から遷移させる（後処理のリストの `COMMON → PIXEL_SHADER_RESOURCE`）。バッファも、渡す側の写しのリストの終わりで `COPY_DEST → COMMON` を明示し（7c-1 の ④）、受ける側は COMMON のまま読む（暗黙の昇格）。加速構造は状態を変えない。計算のキューで毎フレーム書く物（スキンの位置と BLAS）は組ごとに 3 本持つ（`SkinnedRaytracingResources`。直接のキューが前のフレームの物を読んでいる間に書かない）
- 切り替え: Debug 構成の「窓 > 分析 > プロファイラー」に、「計算のキューを使う」と「並べて記録する」のチェックがある（`RenderSystem::SetAsyncComputeEnabled` / `SetParallelRecordingEnabled`。既定はどちらも on。off にすると、加速構造は前の束のリストに記録し、主が影と場面の束を順に記録する。束の分け方とリストは同じ）。絵は on / off で同じ。CPU が 1 つの PC では、ワーカーを作らず主が順に記録する
- 数（Release、RTX 4060 Laptop、撮る差分（1/30 秒の刻み、960 × 540）入りで 12 秒。手元の道具の `tests/logs/app_Release_d3*_timings.log`）: DemoScene の記録は全部で 0.2 ms ほどしか無く、並べて記録する効きは Release では見えない（影の束 0.10 ms をワーカーが記録する間に主が場面の束 0.08 ms を記録し、ワーカーを 0.10 ms 待つ。off なら主が順に 0.14 ms）。GPU ベースの検証で記録が 10 倍重い Debug では、主の記録が 2.5 ms（影 1.6 + 場面 0.9）から 1.8 ms（場面 1.2 + 待ち 0.6）になり、影の束 1.7 ms がワーカーで重なる。計算のキューは、レイの影の場面で GPU の直接のフレームが 1.33 ms から 0.88 ms（計算の 0.40 ms が重なる）、AO の場面で 1.77 ms から 1.48 ms（計算 0.36 ms）。学ぶのは同期の形で、数は場面が大きくなってから効く（FW12-GPU-011）

## 計算の土台（GpuBuffer、計算のルートシグネチャ、読み戻し）

GPU が書けるバッファと、計算シェーダーを流す口（9 の段の 9e4a）。Engine のパス（9e2 の草木など）と、Game の計算シェーダーの口（「Game の計算シェーダー（Assets/Shaders の *CS.hlsl、GpuCompute）」の節）が使う。規範は FW12-GPU-001・003・005・006。

- `Engine::GpuBuffer`（`Graphics/GpuBuffer.h`。形は `GpuBufferDesc.h`）: 構造化（`StructuredBuffer<T>` / `RWStructuredBuffer<T>`）か生（`ByteAddressBuffer` / `RWByteAddressBuffer`。数や `ExecuteIndirect` の引数にも）。`GpuBuffer::Create(device, desc, 初めの中身)` は主のスレッドで、フレームの外で呼ぶ（初めの中身は `ResourceUploader` で写し、GPU を 1 回待つ）。SRV の枡はいつも、UAV の枡は `m_isUnorderedAccess` のときだけ取る（`GetSrvIndex` / `GetUavIndex`。シェーダーは `ResourceDescriptorHeap[番号]`）。フレームの中で中身を書き換えるのは `RecordWrite(device, commandList, tracker, bytes, offset)`（UploadRing から切り出して `CopyBufferRegion`。今の状態から `COPY_DEST` へ移して写し、元の状態へ戻す。毎フレームの数の消しにも使う。Engine のパスが、前の束（影の束と場面の束の前）で毎フレーム写す口は、使う段（9e2 の草木）が足す）。手放すのは主のスレッドで、フレームの中でもよい（資源と枡は遅延解放の列へ渡る。FW12-GPU-003）。形の確かめ（`ValidateGpuBufferDesc`）は Tests12 の組 `gpu-buffer`、GPU の上で動くことは DemoScene の自己確かめで見る
- 資源の状態の決まり: 区切り（パス、計算の段）の外では `COMMON` に置く。書く（`UNORDERED_ACCESS`、`COPY_DEST`）・写しの元（`COPY_SOURCE`）・`ExecuteIndirect` の引数（`INDIRECT_ARGUMENT`）にするときは、`GetTrackedResource()` を `ResourceStateTracker::Transition` で明示に移し、その区切りの終わりに `COMMON` へ戻す。シェーダーで読むだけなら `COMMON` のまま読んでよい（暗黙に昇格する）が、`COMMON` のまま読んだフレームの中で同じバッファを後から書かない（昇格した状態は遷移の列が知らないので、書く前の遷移の before が食い違う。読んだ後に書くなら、読む前に明示に移す）。明示に移した状態は、必ず区切りの終わりに `COMMON` へ戻す（バッファは、どのキューでも `ExecuteCommandLists` の終わりに `COMMON` へ減衰する。戻さずに次のフレームへ持ち越すと、`TrackedResource` の覚えている状態が実物と食い違う）。`COMMON` のまま読んだ物が `COMMON` に戻るのは、この減衰に任せる（描画が読んだバッファを、次のフレームの計算が before = `COMMON` で移す。内蔵の Intel の GPU ベースの検証でも Error が出ないことを、H の板を出して確かめた）
- UAV のバリア: `ResourceStateTracker::UnorderedAccessBarrier(trackedResource)` で、遷移と同じ列にためて、`Flush`（と、描く先を置く `RenderContext::BindTarget` / `BindBackBuffer`、`RenderContext::DispatchCompute`）で一緒に出す。同じバッファを続けて計算で書くときと、計算で書いた後に同じ状態のまま読むときに置く（状態を移すなら、遷移のバリアが書き終わりの待ちも兼ねる）
- 標準の計算のルートシグネチャ（`Render/RootSignature` の `ComputeRootSignature`。Engine で 1 本。番号は `Render/ShaderConstants.h` の `kCompute*`、HLSL は `EngineAssets/Shaders/ComputeCommon.hlsli`）。旗は `CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED`（Bindless）。費用は 2 + 2 + 16 = 20 DWORD（上限 64）。今の AO（`AmbientOcclusionPass`）とスキンの位置（`RaytracingScene`）の計算シェーダーは、自分のルートシグネチャのまま

| ルートパラメーター | register | 中身 |
|---|---|---|
| 0（`kComputeRootParameterFrameCB`） | b0 | FrameCB（ルート CBV。その束の視点の物。`Common.hlsli` の `FrameBuffer`） |
| 1（`kComputeRootParameterConstants`） | b11（`ENGINE_COMPUTE_CONSTANTS_REGISTER`） | CS ごとの定数（ルート CBV。UploadRing から `kMaxComputeConstantsBytes`（8192）バイトまで。並びは CS が自分の cbuffer で決める。渡した分の後ろは 256 の境界まで 0 で埋め、空でも 0 を 256 バイト置く） |
| 2（`kComputeRootParameterIndices`） | b12（`ComputeIndexBuffer`） | 資源の番号（32 ビットのルート定数 `kComputeIndexCount`（16）個。HLSL は `GetComputeIndex(番号)`） |
| 静的なサンプラー | s0・s1 | 描画と同じ `g_LinearWrapSampler`、`g_LinearClampSampler` |

- 計算シェーダーと PSO: `Engine::ComputeShader`（.cso のバイトコードと版。読み直しで版が進む）。Engine のパスは `RenderSystem::LoadEngineComputeShader("<名前>CS")`（実行ファイルの隣の `EngineAssets/Shaders/<名前>CS.cso`。同じ名前は同じ物。F5 の読み直しにも入る）で読み、PSO は `PipelineStateCache::FindOrCreateCompute(shader)`（鍵は ComputeShader の番地と版。初めて使うときに作る。パスは `RenderSystem::GetPipelineStateCache()` を Initialize で覚える）で引く。Debug では、読み込みのリフレクションの形から、b11 の cbuffer の大きさを覚え（`ComputeShader::GetConstantsByteSize`。Game の頼みの定数が短くないかを見る）、b0・b12 に別の名前の cbuffer を置いた CS（register を書かない cbuffer も、DXC が b0 を振る。PSO は作れて、FrameCB か資源の番号を文も無く読む）を Error で知らせる（`ComputeShader::ApplyReflectedInterface`）
- パスから流す口（`RenderContext`）: `BindComputePipeline(pso)`（標準の計算のルートシグネチャと、その束の視点の FrameCB と PSO を置く）→ `SetComputeConstants(bytes)`（b11）→ `SetComputeIndices(indices, first)`（b12）→ `DispatchCompute(x, y, z)`（ためた遷移と UAV のバリアを出し切ってから流す。群の数は 1 つの次元で 65535 まで。超えたらアサート）。b11 と b12 は流すたびに置く（置かない引数は、同じルートシグネチャの前の計算の値か、リストの頭なら置いていない番地のまま。b11 を読む CS には、必ず `SetComputeConstants` を呼び、cbuffer と同じ大きさを渡す）。計算のルートシグネチャは描画の物と別の欄なので、パスの中で計算を流しても、後の描画の結び付け（描画のルートシグネチャと引数、描く先）は崩れない（PSO は次に描くパスが置く。FW12-GPU-002）
- 読み戻し（`Engine::GpuReadback`）: `RecordCopy(commandList, tracker, buffer)` が READBACK のバッファへ写す命令を記録して札を返し（buffer は今の状態から `COPY_SOURCE` へ移して写し、元へ戻す）、`Poll(札, 出力)` が、そのフレームのフェンスを GPU が越えていれば Map して写す（待たない。`Pending`・`Ready`・`Lost`。読む前に、デバイスが落ちていないかをフェンスの印で確かめる（`GraphicsDevice::PollDeviceLost`））。READBACK のバッファは頼みごとに作り、読んだら手放す。札は 64 個まで（超えた `RecordCopy` は札なし。Warn は溢れの間に 1 回）。読まない札は `Discard`。主のスレッドだけ（FW12-GPU-006）
- `ExecuteIndirect` の引数: 計算で生のバッファに書いた後、`INDIRECT_ARGUMENT` へ移して使い、区切りの終わりに `COMMON` へ戻す（遷移のバリアが書き終わりの待ちも兼ねる）。コマンドシグネチャと、引数を読んで描く口は、使う段（9e2 の草木）が足す

```cpp
// Engine のパスの例（Initialize で読み、Draw で流す。カリングの形。名前は例）
bool CullPass::Initialize(GraphicsDevice& device, RenderSystem& renderSystem) {
    m_pipelineStates = &renderSystem.GetPipelineStateCache();
    m_shader = renderSystem.LoadEngineComputeShader("CullCS"); // EngineAssets/Shaders/CullCS.hlsl（ComputeCommon.hlsli を include する）
    GpuBufferDesc desc;
    desc.m_kind = GpuBufferKind::Structured;
    desc.m_elementSize = sizeof(VisibleInstance);
    desc.m_elementCount = kMaxInstanceCount;
    desc.m_isUnorderedAccess = true;
    desc.m_name = L"CullVisible";
    m_visible = GpuBuffer::Create(device, desc);
    return m_shader != nullptr && m_visible != nullptr;
}

void CullPass::Draw(RenderContext& context) {
    ID3D12PipelineState* const pipelineState = m_pipelineStates->FindOrCreateCompute(*m_shader);
    if (pipelineState == nullptr || !context.BindComputePipeline(pipelineState) || !context.SetComputeConstants(std::as_bytes(std::span(&m_constants, 1)))) {
        return; // Error は PipelineStateCache か UploadRing が出す（まだ状態を移していないので、戻す物は無い）
    }
    const std::array<std::uint32_t, 2> indices{ m_instances->GetSrvIndex(), m_visible->GetUavIndex() };
    context.SetComputeIndices(indices);
    context.m_stateTracker.Transition(m_visible->GetTrackedResource(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    context.DispatchCompute((kMaxInstanceCount + 63) / 64); // CS の [numthreads(64, 1, 1)]。ためた遷移を出し切ってから流す
    // 区切りの終わりに COMMON へ戻し、ためた遷移をこのパスの中で出し切る（後の描画のパスは COMMON のまま読める）
    context.m_stateTracker.Transition(m_visible->GetTrackedResource(), D3D12_RESOURCE_STATE_COMMON);
    context.m_stateTracker.Flush(context.m_commandList);
}
```

## 物の多い場面（データ指向の作り直し）

物の多い場面（数千〜数万の GameObject）で重い所を測り、Component と GameObject の口を変えずに、Engine の中の並びと回し方を作り直した（9 の段と並べた DOD-1。計画と測りは LT12 の `plan09/final_dod.md`）。数の多い物（草木、群れ、粒）は、1 つずつ GameObject にせず、Component の中の表で持つ（草木の表は 9e2 で足す）。

- 物の表（DOD-1 の ③）: 描く要求ごとのワールド行列と影を受ける印は、`RenderSystem::Draw` が並べ替えの後に 1 回、アップロードのリングに詰めて書く（`ObjectData`。1 つ 80 バイト。`RenderQueue::AssignObjectIndices` が `RenderItem::m_objectIndex` に番号を置く。番号は要求が持つので、Debug の編集用の視点が透明の列を並べ直しても同じ表を読む）。描く部品（`RenderItemDrawer`、`ShadowPass`、`OutlinePass`）は、要求ごとに（`RenderItemDrawer` と `ShadowPass` は、下の自動のインスタンス化のまとめごとに）b1 のルート定数（表の枡の番号、表の頭、物の番号。`RenderContext::BindObject`）だけを置き、シェーダーは `Common.hlsli` の `LoadObjectWorld` と `LoadObjectReceiveShadows` で、リング全体の生の SRV（`GraphicsDevice::GetUploadRingSrvIndex`）から読む。前は、要求ごとに、パスごとに `ObjectCB`（80 バイト。ルート CBV なので 256 バイトの並び）をリングに書いていたので、影を落とす物が約 8,000 を超えると 1 フレームの区画（4 MiB）が溢れ、溢れた後の物とポストエフェクトと UI が描かれなかった（Debug の 2 つの視点では約 4,000）。区画も 16 MiB にした。表を書けないフレーム（リングが溢れた）は、描く要求を描かない（Error は UploadRing が出す）
- レイの場面の集め（DOD-1 の ②）: レイの影と AO の場面の加速構造は、同じ Mesh・同じスキンの覚え・同じ影を落とす印・要素ごとに同じワールド行列の要求を、1 つのインスタンスにまとめる。前は要求ごとに今までのインスタンスを全部比べていた（要求の数の 2 乗。4,000 個で 43 ms、7,000 個で 134 ms）ので、鍵のハッシュ（`HashRaytracingInstance`。-0 と +0 は同じ値にそろえる）で引く開いた番地の表にした（まとめ方は前と同じ。NaN のある行列はどれともまとまらない）。インスタンスごとのサブメッシュの材質も、1 本の配列に並べる（毎フレームの確保をしない）
- 呼ぶ列（DOD-1 の ④）: Scene は、FixedUpdate・Update・LateUpdate を上書きした型の Component と、OnStart の待ちと、コルーチンを持つ物だけを、それぞれの列で回す（前は全部の GameObject の全部の Component を毎フレーム 5 回回した）。上書きしたかは、`AddComponent<T>` がコンパイルのときに決める（`GetComponentCallbackFlags<T>`。`&T::Update` の型が `void (Component::*)(float)` のままなら上書きしていない。private で上書きした物は、名前が見えずに上書きした、とする）。上書きしていない関数は Component の空の関数なので、呼ばなくても振る舞いは同じ。呼ぶ順は前と同じ（GameObject の作られた順 → 付けた順。`GameObject::m_sequence` と `Component::m_registrationOrder` の鍵。前に作った GameObject に後から付けた物は、回す前に並べ直す）。取り除く予約をした Component も、フレームの区切りまでは前と同じく呼ばれる
- フレームの区切り（DOD-1 の ⑤）: 生成と破棄の反映は、Component の追加か削除の予約がある GameObject だけを、作られた順に回す（前は、何か変わると一覧の全部の GameObject を回した）。反映の中（OnDestroy）で予約された物は、まだ回していない後ろの物なら同じ周、そうでなければ次の周で反映する（前と同じ周と順）。登録簿（`GetComponents` の型ごとの列と、描く物の列）から外すときは、Component が覚えた位置を跡（nullptr）にして、区切りの終わりに詰める（前は `std::erase` で列を探し、壊す物の数 × 物の数かかった）。区切りの途中（OnDestroy の中）で `GetComponents` を呼ぶと、その型の跡を読む前に詰める（口は前と同じ範囲で、範囲 for、`size()`、`[]` で使える）
- Debug の階層の窓（DOD-1 の ⑥）: 親の無い GameObject（根の並び `Scene::GetRootObjects` の順。Scene のファイルの根も同じ順で書く）から、開いている子孫を平らな行の並びにし（開いているかは ImGui の覚えから読む。覚えが無ければ開いている）、`ImGuiListClipper` で窓に見えている行だけを作る（字下げは深さで付ける）。前は物の数だけ毎フレーム木の項目を作り、7,000 個で Debug の 1 フレームに約 12 ms かかった。木の項目を入れ子にしなくなったので、開閉の覚えの ID が変わり、閉じていた行は 1 回だけ開いた形に戻る（覚えは起動の間だけ）。矢印を押したフレームだけ、開閉が 1 フレーム遅れて行に出る
- 視錐台のカリング（DOD-2a の ①）: 描く視点と影の段ごとに、Mesh の境界の箱を包む球が、視錐台か段の箱の外にある物を描かない（`Render/FrustumCulling`。スキンの物と Game のシェーダーの物は切らない。影の段は近い面を見ない）。Debug の「描画の時間」の窓に、切り替え（比べ用）と数の行がある。
- 遮蔽のカリング（DOD-2 の ⑦）: `HiZPass`（不透明の後・草木の前）が、メインの視点の場面の深度から深度の山（Hi-Z。`R32_FLOAT` のミップの絵。段 0 は画面の半分を 2 の冪に広げた大きさで、2 × 2 の画素の全部のサンプルの最大）を計算シェーダーで作り、草木のカリング（`VegetationCullCS`）が、同じフレームの山で隠れた 1 本を外す（遮る物は地形と不透明の物。木が木を隠す分は取らない）。編集用の視点、影、草木の無いフレーム、透視でない射影では、山を作らず試さない。式は `Graphics/HiZOcclusion.h`（CPU の写し）と `HiZ.hlsli`（GPU）で同じ。`RenderSystem::SetOcclusionCullingEnabled` と「プロファイラー」の窓の「遮蔽のカリング」で切り替えられる。既定は、専用のビデオメモリの GPU で on、内蔵の GPU（`GraphicsDevice::IsUnifiedMemoryArchitecture`）で off（地形の見本の 1280 × 720・MSAA 4 で、山を作る時間は RTX 4060 Laptop で 0.07 ms、Iris Xe で 2.9 ms。Iris Xe では草木の得 0.5 ms より重かった）。山の段 0・3・6 は途中の的の窓（`HiZ mip <段>`）で深度として見られる。メッシュシェーダーの道（`graphics.meshShaderPath`）の不透明の物は、塊ごとに 2 段で試す（DOD-2 の ⑪）: 1 段目は増幅シェーダーが前のフレームの山で隠れた塊を外して描き、山の後の 2 段目で同じ組をもう 1 回起こして、1 段目で外した塊だけを今の山で試して描く（山は視点ごとに 2 枚を入れ替える。初め・窓の大きさや MSAA の変化・カメラの大きな動きでは、1 段目は試さず全部描く。影は試さない）。
- メッシュシェーダーの道の塊の数と、カリングの視点を止める（DOD-2 の ⑫b。Debug だけ）: 「窓 > 分析 > プロファイラー」の「GPU の塊」の行に、メインの視点の 1 段目・2 段目・影の塊の数（試した・描いた・視錐台・錐・遮蔽。1 フレームの平均で、数十フレーム遅れる）が出る（「CPU の視錐台」の行は物の数）。「カリングの視点を止める」を入れてカメラを動かすと、止めた視点の外の物と塊が消えているのが見える（止めている間、MS の道の遮蔽は試さない）。「LOD の視点を止める」は LOD の段の選びだけを止める。「塊の視錐台」「塊の錐」を外すと、その試しを切る。「選んだ物の塊の球」は、階層で選んだ物の塊の囲む球を線で描く（多くて 512 個。`RenderSystem::GetMeshletCullDebug`）。
- 自動のインスタンス化（DOD-2a の ②）: 不透明の列を 層 → Material → Mesh → サブメッシュ → 層の中の順に並べ（`Mesh::GetId`）、同じ Mesh のサブメッシュと Material の、スキンでない要求が、物の表の番号が続いて並ぶ間を、1 回の `DrawIndexedInstanced` にまとめる（`Render/AutoInstancing.h` の `CountInstanceRun`）。不透明と透明のパスでは、Material の標準のシェーダー（Lit・Toon・Unlit・Pbr・MToon）の要求だけをまとめ（1 回の描画の中はインスタンスの番号の順に描かれるので、混ぜる物の順は変わらない）、影の段は、どの Material の要求もまとめ、段ごとに段の箱に入る物が続く範囲で分ける。シェーダーは、b1 の物の番号にインスタンスの番号（`Common.hlsli` の `g_objectInstance`。頂点のシェーダーが `SV_InstanceID` を入れ、`VS_OUT` の `ObjectInstance` でピクセルのシェーダーへ渡す）を足して物の表を読む。スキンの物、輪郭線、Game のシェーダーの物は 1 つずつ描く。
- 数（Release、RTX 4060 Laptop、Core i7-13700H、1280 × 720、VSync off。同じ立方体と同じ材質。前は ① の後、後は ⑥ の後。ほかのレーンのビルドと重なった回があり、1〜2 割は揺れる。表は LT12 の `plan09/dod_evidence/dod1/`）:
  - 影を落とす物 20,000 個: 前は毎フレーム UploadRing の Error（溢れ）、後は Error 0（CPU の主は 25.2 ms。物ごとの Draw の記録は、DOD-2a の ①② で減らした（下の項））
  - AO の場面の加速構造を作る CPU: 7,000 個で 177.9 → 0.9 ms、2,000 個で 15.6 → 0.4 ms
  - 更新の回し（`SceneStart` から `SceneFlush` までの合計）: 空の GameObject 5 万個で 2.49 → 0.07 ms、MeshRenderer の物 7,000 個で 1.17 → 0.66 ms（残りは DemoScene の人形の揺れものの LateUpdate で、物の数ではなくフレームの時間で変わる）
  - 毎フレーム 100 個を壊して作る 7,000 個の場面の反映（`SceneFlush`）: 0.78 → 0.18 ms
  - Debug（GPU ベースの検証なし）: 空の物 5 万個で、階層の窓（`SceneDebugPanel`）115.6 → 8.0 ms、1 フレームの CPU の主 151.4 → 14.6 ms。MeshRenderer の物 7,000 個で、階層の窓 17.4 → 1.5 ms
- DOD-2a の ① と ② の数（Release、同じ機械と場面。表は LT12 の `tests/logs/dod_d2b_*/table.md`（①）と `dod_d2c_*/table.md`（②））:
  - ①（視錐台のカリング。前は `16b8450`、後は `1e92d00`）: 影を落とす物 7,000 個で、影の記録 7.07 → 0.95 ms（影の段の箱で外す分が大きい）。20,000 個で、影の記録 21.19 → 1.12 ms
  - ②（自動のインスタンス化。前は `9947f37`（① の後）、後は `9eaf66c`。前と後を続けて測った）: 影を落とす物 7,000 個で、不透明の記録 0.92 → 0.05 ms、影の記録 0.50 → 0.11 ms、CPU の主 2.80 → 1.89 ms、GPU 0.48 → 0.30 ms（15 秒のフレームの数 4,686 → 6,971）。20,000 個で、不透明の記録 2.20 → 0.11 ms、CPU の主 8.76 → 6.76 ms、GPU 1.45 → 1.00 ms。Debug（GPU ベースの検証なし）の 7,000 個で、不透明の記録 17.85 → 0.79 ms、影の記録 5.02 → 1.62 ms、CPU の主 43.46 → 26.31 ms
- 測り方: 「描画の確かめの道具」の節の「描画の時間」の World の段の区切りと、LT12 の物の多い場面の差分（`tests/dod/stress_dod.patch`。DemoScene に、環境変数で立方体の物を足す）と台本（`tests/scripts/measure_dod.sh`）

## LOD（LodGroup）

細かさの違う形（段）を、画面の大きさで切り替える（Unity の LOD Group と同じ考えで、段の中身は子の物でなく Mesh。DOD-2a の ③。`Engine/Scene/Components/LodGroup.h`）。

```cpp
// MeshRenderer と同じ GameObject に付ける。段 0 は nullptr（MeshRenderer の Mesh）、段 1 から粗い順の Mesh（段は 8 まで）
Engine::LodGroup& lod = object.AddComponent<Engine::LodGroup>();
const std::array<std::shared_ptr<Engine::Mesh>, 3> levels = { nullptr, middleMesh, lowMesh };
lod.SetLevels(levels); // 境は既定（0.5・0.25・0.02）になる
const std::array<float, 3> screenHeights = { 0.4f, 0.15f, 0.02f };
lod.SetLevelScreenHeights(screenHeights); // 段ごとの境（物の囲む球の直径 ÷ 画面の高さ）。最後の境より小さい物は描かない（最後を 0 にすると消さない）
```

- 段の選び: `MeshRenderer` が描く要求を積むとき（`Scene::CollectRender` の中）に、描くカメラ（`Scene::FindRenderCamera`。動いているカメラのうち優先度が最大の物）の視点（`Scene::GetLodSelectionView`）で 1 フレームに 1 回選ぶ（LodGroup だけを別に回すと、物ごとに散らばった物をもう一度読むので、積むときに選ぶ）。画面の大きさは、段 0 の Mesh の境界の箱を物の行列で写した箱を包む球の直径が、画面の高さに占める割合（射影の行列から出す）。描くカメラの無いフレームは段 0。Debug の編集用の視点、影、レイの場面も、同じ段で描く
- 積み方: `MeshRenderer` は、選ばれた段の Mesh を、同じ番号の Material で描く（積まない段は、物の表にも、視錐台のカリングにも、加速構造にも入らない）。替わり目の帯（`SetFadeWidth`。境の上の幅。既定は境の 10 %）の中は、細かい側と粗い側の 2 つの段を、画素ごとの閾（`LodDither.hlsli`。画素の位置だけで決まり、同じ視点なら同じ絵）で分けて描く（片方の段は閾が替わり目の値より小さい画素、もう片方は残りの画素を描くので、穴も重なりも出ない。値は物の表の `ObjectData::m_lodFade`。DOD-2a の ④）。ディザで分けるのは、標準の Lit・Toon・Pbr・MToon のピクセルシェーダー（入口で `ApplyLodDitherPS` を呼ぶ。もとから切り抜きの `clip` を持つので、早い深度の試しの形は変わらない）だけで、Unlit と Game のシェーダーの材質と、混ぜて描く材質は、割合の大きい方の段だけを描き、替わり目でポップする。影・輪郭線・レイの場面も、割合の大きい方の段だけ
- 決まり: 段の Mesh は同じ物の形（同じ大きさ・向き・原点）にする。スキンの物（`Animator` の骨で描く MeshRenderer）には、まだ使えない（付けると Warn を出し、MeshRenderer は段を使わずに自分の Mesh を描く）。LodGroup が無効か OnStart の前は、MeshRenderer は自分の Mesh を描く
- Debug: インスペクターに、段の数と三角形の数、境（直せる）、今の段と画面の大きさ、段の固定（`SetForcedLevel`）、帯の幅。Game と Scene の窓の「表示」の「色分け: LOD の段」で、物が今の段の色で塗られる（段 0 赤、1 緑、2 青、3 黄。段を使わない物は灰色）。Game の窓の Stats に、段ごとの描く要求の数
- 品質の偏り: settings.json の `graphics.lodBias`（0.1〜4。既定 1。全部の LodGroup の画面の大きさに掛け、小さいほど早く粗い段になる。Intel の内蔵の GPU などで下げる）。「編集 > プロジェクトの設定」の「品質」のつまみで変え、終了時と「ファイル > 設定を保存」で残る。Scene 層は `EngineServices::GetQualitySettings()` で読む（ほかの LOD（地形の段の距離など）を作るときも、この値を掛ける）
- glTF の段（⑤）: 同じ親の下のノードの名前を `<名前>_LOD0`、`_LOD1`…（`LOD` の大文字小文字は見ない）にすると、段ごとの Mesh に分けて読む（Blender で名前を付けて書き出す）。`model = LoadModel(...)` の後に `lod.SetLevelsFromMesh(model.m_mesh)` の 1 行で段になる（境は既定。段の無い Model は何も変わらない）。番号の抜けは詰める。約束に当たらないノードは全部の段に入る。段の数の違う組は、短い組の一番粗い形が後の段にも使われる。スキンやアニメのあるファイルは段に分けない（Warn）
- 段を作る（⑥）: 段の無い物の LodGroup のインスペクターで、作る段の数（1〜7）と段ごとの割合（既定 50・25・10 %）を選び、「段を作る」で、元のファイルから裏のスレッドで段を作って使う。結果は利用者のフォルダの `Cache/MeshLod` に残り、同じファイルと割合なら次は読むだけ（消しても作り直す）。コードからは `GetAssetManager().RequestMeshLods(*mesh)` で頼み、できると `Mesh::GetLodMeshes` に入る。スキンの物には使えない。インスペクターで作った段は、まだシーンに保存されない（エンジン化の E2 の資産の欄の後）

## 読み込みのときのメッシュの並べ替え

モデルのファイル（OBJ・glTF・FBX の静的な物。PMX と VRM はふつう骨とモーフを持つので並べない）を読んだ後と、LOD の段を作った後に、Mesh の材料を GPU に合う順に並べ替える（Backlog 19。`Engine/Graphics/MeshOptimizer.h` の `OptimizeMeshForGpu`。裏読みの働き手の中で、`TryPrepareMeshData` の前に呼ぶ）。

- 並べ方: サブメッシュごとに、三角形を頂点キャッシュに合う順にする（頂点ごとに「キャッシュの中の新しさ」と「残りの三角形の数」で点を付け、点の高い三角形から出す。並べて外れが増える範囲は元の順のまま）。その後、頂点を初めて使う順に番号を振り直し、使われない頂点を落とす（位置・法線・UV と輪郭線の倍率を一緒に動かす）。
- 変わらない物: 形・UV・法線・サブメッシュの範囲・三角形の巻き方。描いた絵は変わらない（同じ深さの面の勝ち方だけは、三角形の順で変わりうる）。頂点の形（32 バイト）も変えない。
- 並べない物: スキンの重み・骨・モーフを持つ Mesh（頂点の番号で引く表を並べ直す要があるので、後の段）、地形の塊と手続きの形（読み込みを通らない）、並べられない材料（範囲の外の番号など。元のまま）。
- 切り替え: `Engine::kShouldOptimizeLoadedMeshes`（既定 true）。比べるときは false にしたビルドと比べる。LOD の置き場（`Cache/MeshLod`）には並べる前の形が入る（置き場の版は変えない）。
- 道具 `Tools/MeshReduce` も、書き出す前に同じ並べ方で三角形を並べる（「Tools/MeshReduce/README.md」）。

## 描画の確かめの道具

描画を確かめるための道具。どれも Release にもある（デバッグ機能として `ENGINE_DEBUG_TOOLS` で囲まない。Hub の project-rules.md の FW12-DBG-001 の「囲まない物」の項目）。Release の絵（LT の絵の比べ）でも使うため。

マーカーは PIX の旧来の形の印（8 の段の 8i から、WinPixEventRuntime を使わずに `Engine/Graphics/GpuMarkerBlob` が組む）。スクリーンショット（`Application::RequestScreenshot`、`ImageWriter`）は、出力（Release は裏のバッファ、Debug は最後の的。8c-1）の読み戻し（読み戻しのヒープのバッファへ写し、フェンスを待って Map）で D3D12 の形にしてある（3 の段のレーン T の T-1）。描画の時間（`RenderSystem::GetFrameTimings`）は、GPU のタイムスタンプのクエリを同じ形の読み戻しで読む（7 の段の 7d の ①）。

### パス名のマーカー

- `RenderSystem::Draw` は、パスを 1 つずつ GPU のマーカーで囲む（`GpuMarkerScope` → `GraphicsDevice::BeginMarker` / `EndMarker` → PIX の旧来の形の印（`GpuMarkerBlob::EncodeBeginEvent` が組み、`ID3D12GraphicsCommandList::BeginEvent` に Metadata 2 で渡す）と `EndEvent` を、その束のコマンドリストに付ける。7 の段の 7d の ③ からは、束ごと（`ShadowBatch` / `SceneBatch` / `MainBatch`）の区切りの中にパスの区切りが入る）。`GraphicsDevice::BeginFrame` の中（裏のバッファの遷移と消去）は `BeginFrame` の区切りになる。フレームの外（`BeginFrame` と `EndFrame` の間でない所）では何もしない。
- 見方: PIX for Windows で GPU キャプチャを撮るか、RenderDoc で exe を起動して 1 フレームをキャプチャすると、Event Browser に `BeginFrame`、`FrameConstants`（FrameCB の書き込み）、各パスの名前（3 の段の R-3 の時点では `ShadowPass`、`SceneTargetPass`、`OpaquePass`、`SkyPass`、`OutlinePass`、`TransparentPass`、`ParticlePass`、`PostEffectPass`（中に `BloomPrefilter`、`BloomDownsample`、`BloomUpsample`、`Composite`、FXAA が on なら `Fxaa`）、`SpritePass` と、Debug 構成の `DebugLinePass`、`ImGuiPass`）が描く順に並ぶ。MSAA が 2 以上なら、`PostEffectPass` の頭に `MsaaResolve`（色の解決）が、遮蔽（AO）が on なら `AmbientOcclusionPass` の中に `MsaaDepthResolve`（深度の解決）が入る（9aa）。空から作る環境の光（9e1c）を作り直すフレームは、`FrameConstants` の前に `EnvironmentLight`（計算シェーダーの `Dispatch` 8 回）が入る。Debug では、デバイスが落ちたときの DRED の記録にも、区切りの名前が文脈として出る（「D3D12 のデバッグレイヤー（Debug）」の節）。
- Game のパスの名前: `IRenderPass::GetMarkerName` を上書きし、クラスの名前のリテラルを返す（上書きしないパスは `RenderPass` になる）

```cpp
class MyPass final : public Engine::IRenderPass {
public:
    // ...（Initialize、Finalize、Draw、OnResize）
    [[nodiscard]] const wchar_t* GetMarkerName() const override { return L"MyPass"; } // パスより長く生きる文字列（リテラル）を返す
};
```

- パスの中を細かく分けるとき: `Engine/Graphics/GpuMarkerScope.h` の `Engine::GpuMarkerScope` を、名前を付けた変数で持つ（生きている間が 1 つの区切りになる。一時オブジェクトで書くとすぐ閉じるので、コンパイラーが知らせる）。D3D12 の型（`GraphicsDevice.h` 経由の `<d3d12.h>`）を含むので、Graphics/ と Render/ の外では .cpp から include する（FW12-ARC-002 の趣旨）
- 印の形（8 の段の 8i）: WinPixEventRuntime の pix3.h の `PIXBeginEvent`（コマンドリスト版）が GPU 側に積んでいた旧来の blob（8 バイトの並びで [種類、色 0、書式の文字列 `%s`、名前の文字列]。文字列は UTF-16 の字を 4 つずつ 8 バイトに詰める）と同じ形を、`Engine/Graphics/GpuMarkerBlob` が組む（WinPixEventRuntime 1.0.240308001 のヘッダーの組み方と、20 通りの名前でバイトまで同じことを確かめた）。DLL も lib も要らない（8i の前は `WinPixEventRuntime.dll` を exe の隣に置いていたが、その DLL が VC++ のランタイムの DLL を読み、再頒布パッケージの無い PC で起動しないと分かったのでやめた）。PIX や RenderDoc が付いていないときも、区切りの印（`BeginEvent` / `EndEvent`）はコマンドリストに積まれる（読むツールが無いだけで、描画は変わらない）。PIX の timing capture の CPU 側の印（DLL が出していた物）は無い

### スクリーンショット

- `Application::RequestScreenshot()` で、そのフレームの絵を PNG に撮る。名前は自動（`Screenshot_YYYYMMDD_HHMMSS_mmm.png`。ローカル時刻）で、`ApplicationSettings::m_screenshotDirectory` のフォルダ（Main.cpp で、実行ファイルの隣の `Screenshots/`）に書く。同じ名前があれば `_2`、`_3` … を付け、上書きしない。`RequestScreenshot(path)` は、そのパスに書く（同じ名前は上書きする）。どちらも、フォルダが無ければ作る
- 撮る時: そのフレームの全部のパスを描いた後、Present の前に、出力（Release は裏のバッファ、Debug は Game の窓の中身の最後の的。8c-1）を読み戻しのヒープのバッファへ写す命令をコマンドリストに記録し（`GraphicsDevice::RequestReadback`。裏のバッファは短縮の `RequestBackBufferReadback`。行の間隔は `GetCopyableFootprints` が返す 256 の倍数。写す元は今の状態 → COPY_SOURCE → 元の状態（裏のバッファは RENDER_TARGET、最後の的は ImGuiPass が読む状態にした PIXEL_SHADER_RESOURCE））、Present の後に、そのフレームのフェンスを待ってから Map して読む（`TryReadBackBuffer`。D3D11 の「staging に CopyResource して Map」の 1 段が、「写す命令を記録 → 出す → フェンスを待つ → Map」の 3 段になり、同じフレームの中では読めない。GameDevHub の `Knowledge/DirectX12/dx12-guide-readback.md`）。Draw の後に WIC で PNG（24 ビットの RGB。アルファは捨てる）に書く。書けたら、保存したパスを Info のログに出す
- RenderDoc と PIX では、撮ったフレームの最後に `Screenshot` の区切り（バリアと CopyTextureRegion）が入る
- 見本: GameMain の F9（Debug と Release。「動作確認の DemoScene」の節の表）。どのキーで撮るかは Game が決める
- Debug 構成では Game の窓の中身（最後の的）を撮る（ImGui の窓は入らない。大きさは Game の窓の中身の大きさか、Game の窓の上の帯の「撮る大きさ」で決めた 1280 × 720 か 1920 × 1080（「Debug の画面」の節）。8c-1。前は ImGui の窓も写った）。Game の窓の「表示」で途中の的を出しているフレームは、窓に見えている途中の的の絵を撮る（その大きさの中に、的の縦横の比を保って収めた大きさ。この節の「表示」）
- 撮るフレームは、GPU を待ち、PNG を書く分も止まる。1 フレームに 1 枚まで（同じフレームの 2 回目は Warn を出して捨てる）
- ImGui が文字の欄を使っている間は、キーがゲームに届かないので、F9 も効かない
- 色はガンマのまま（画面と同じ値）で書き、gAMA と sRGB のチャンクは WIC の既定のままにする。書く手順は DirectXTK の ScreenGrab.cpp の形にした

### 描画の時間

- `RenderSystem::Draw` は、マーカーと同じ区切り（`EnvironmentLight`（空から作る環境の光を作り直すフレームだけ。9e1c）、`FrameConstants`、`PunctualLights`（点光源とスポットを、視点ごとに絞って、光の箱に振り分ける CPU の時間。9e5a）、`GameCompute`（Game の計算の頼みを記録するフレームだけ。9e4）、`RaytracingScene`、束（`ShadowBatch` / `SceneBatch` / `MainBatch`）、各パス、`WaitForWorkers`（主がワーカーの影の束を待つ時間。CPU だけ）、`EditorView`（Debug の Scene の窓の視点の全部。中のパスには GPU のマーカーだけを付け、パスごとの行に足さない。8c-2）、`Screenshot`。計算のキューのリストは `Compute`）ごとに、CPU の記録の時間（`std::chrono::steady_clock`）と GPU の時間（`ID3D12QueryHeap` のタイムスタンプ。`GraphicsDevice::BeginGpuTiming` / `EndGpuTiming` → `GpuTimestampQueries`）を測り、`FrameTimings`（`RenderSystem::GetFrameTimings`）にためる（7 の段の 7d の ①）。フレーム全体は `Frame`（CPU は Draw の始めから EndFrame の終わりまでで、垂直同期とフェンスの待ちを含む。GPU は前の束の頭から後の束の終わりまで。計算のキューの分は `Compute` の行）、`BeginFrame`（CPU はフェンスの待ちと Reset、GPU は裏のバッファと深度バッファの消去）、`EndFrame`（CPU だけ。Close、ExecuteCommandLists、Present、Signal）
- World の段（DOD-1 の ①。CPU だけの区切り）: `World` が段ごとに測った CPU の時間（`World::GetTimings` の `WorldTimings`。`NewFrame` で 0 に戻す）を、`Application` が Draw の前に `RenderSystem::AddCpuTimings` で足す。`SceneStart`（OnStart の呼び出し）、`SceneFixedUpdate` と `ScenePhysics`（そのフレームの固定ステップの合計。0 回のフレームは 0）、`SceneUpdate`（Scene の OnUpdate を含む）、`SceneCoroutines`、`SceneLateUpdate`、`SceneFlush`（生成と破棄の反映）、`SceneCollect`（描画の入力の収集。`World::CollectRender`）。Debug 構成は `SceneDebugPanel`（階層とインスペクターの窓を作る時間。階層の窓は、開いている行を並べてから、見えている行だけを作る。DOD-1 の ⑥）も足す。Debug の停止と一時停止の間は、呼ばない段は 0。Scene 層は Render 層の `FrameTimings` を知らないので（FW12-ARC-001）、`WorldTimings` は値だけを持つ
- GPU の時間は、D3D11 の `GetData` で待つクエリと違い、「`EndQuery` で記録 → リストを閉じる前に `ResolveQueryData` で読み戻しのバッファへ写す → そのフレームのフェンス → Map」の 3 段（スクリーンショットの読み戻しと同じ形）なので、同じフレームでは読めない。同じ番号の組（3 組）を次に使う `BeginFrame` がフェンスを待った後に読むので、GPU の値は 3 フレーム前の同じ区切りの値（CPU の値はそのフレーム）。1 フレームの区切りは 64 まで（超えた分は Warn を 1 回出して測らない）。クエリを作れない GPU では GPU の列が空のまま（起動は続く）
- 見方: Debug 構成の「窓 > 分析 > プロファイラー」（区切りごとの CPU と GPU の、直近 60 フレームの平均と最大。ms）。MSAA の解決（`MsaaResolve`、`MsaaDepthResolve`。9aa）は、パスの中の GPU だけの区切りなので、GPU の列にだけ値が出る。両構成で、終了するときに走らせた間の平均（最初の 60 フレームを除く）を `[Info]` の 1 行で出力の窓（`OutputDebugString`）に出す（`Frame timings (average in ms over N frames after the first 60): cpu: Frame ..., ...; gpu: Frame ..., ...`。60 フレーム以下なら数だけ）。速さのための変更（7d の計算のキュー、複数スレッドの記録）は、この数を Release で前後に比べる（7d の数は「複数スレッドの記録と計算のキュー」の節）。見出しの中のチェック「計算のキューを使う」と「並べて記録する」で、7d の 2 つの形を切り替えられる（既定 on。比べと壊して確かめる用）
- DemoScene の数（Release、RTX 4060 Laptop、垂直同期 on、12 秒。7d の ① の時点）: CPU の `Frame` 14.2 ms（うち `BeginFrame` の待ち 12.8 ms。GPU と垂直同期を待つ分で、記録そのものは 0.3 ms ほど）、GPU の `Frame` 1.4 ms（`PostEffectPass` 0.40、`OpaquePass` 0.29、`ShadowPass` 0.26）。7d の ④ の時点（同じ条件）: CPU の `Frame` 14.4 ms（`BeginFrame` の待ち 12.8 ms。主の記録は場面の束 0.11 + ワーカーの待ち 0.13 + 後の束 0.09）、GPU の `Frame` 1.2 ms（`SceneBatch` 0.41、`MainBatch` 0.37、`ShadowBatch` 0.22）

### 性能と描画の回帰テスト

- 環境変数 `FW12_REGRESSION_CASE`（組のファイル .json のパス）と `FW12_REGRESSION_OUT`（出力のフォルダ）の両方を渡して起動すると、決まった場面を決まった条件で走らせ、フレームごとの時間と決まったフレームの絵を書いて、自分で終わる（`Engine::RegressionRun`。全構成。Backlog の 11）。渡さなければ何も変わらない。片方だけなら Error を出して起動しない
- 組のファイル（JSON のオブジェクト。`scene` だけ必須。知らない名前は誤り）: `scene`（最初の Scene の名前。`DemoScene` か、撮影用の Scene の `Demo<名前>Scene`。表示名とクラスの名前は同じ）、`width`・`height`（窓のクライアント領域。既定 1280 × 720）、`msaa`（既定 4）、`vsync`（既定 false）、`fixed_step`（1 フレームの固定の秒。既定 1/30）、`seed`（記録だけ）、`warmup_frames`（既定 120）、`measure_frames`（既定 600）、`shots`（撮る場面のフレームの番号。計測の後だけ）、`load_timeout_frames`（既定 1800）、`note`（説明。読まない）
- 段: 読み込み（最初の Scene が今の Scene になるまで）→ ウォームアップ → 計測 → 撮影 → 終わり。場面のフレームの番号は、最初の Scene が入ったフレームが 0。時刻は全段 `Time::TickFixed` で固定の刻みにする（フレームの速さに関わらず、毎フレーム同じ量の仕事になり、撮る絵も毎回同じ）。キーボードとマウスは Game に渡さない。窓は前に出さず、大きさを変えない。Debug と Development は再生の状態で始める
- 出力: `frames.csv`（計測のフレームごとの 1 フレームの時間（壁時計）、GPU の 1 フレームの時間（「描画の時間」の `Frame` の区切り）、区切りごとの CPU と GPU の ms）、`run.json`（アダプターとドライバーの版、構成、出力の大きさ、MSAA、VSync、起動の値（プロセスの始まりから最初のフレームを描き終えるまで、Initialize の時間、読み込みのフレームの数、起動の間の最大のフレームの時間）、組、結果）、`shots/frame_<3 桁>.png`（撮る口は `RequestScreenshot(path)`）
- 終了コード: 終わったら 0。組のファイルが読めない・知らない Scene の名前は 1（起動しない）。読み込みが上限を越えた・窓を閉じたなど、終わらずに止まったら 3（`run.json` の `result` が `failed` で、`failure` に理由）
- 何回も回して中央値・95 パーセンタイル・ばらつきで比べるのは、手元の道具（LT12 の `regress.sh` と `regress_stats.py`）が行う

### 途中の的の窓（Debug）

途中で描いた的を、1 枚ずつ選んで見る窓（9 の段の 9e1a。Debug 構成だけ。`ENGINE_DEBUG_TOOLS` の中）。メニューの帯の「窓 > 途中の的の窓」で出す（既定の場所は真ん中の下で、ログと資産とタブで並ぶ）。

- 一覧に出る的（登録した順）: 空から作る環境の光のキューブマップ（`EnvironmentCube`。線形の色。6 面 × ミップ 7 のうち、「面」と「ミップ」の欄で選んだ 1 枚）と、球面調和の係数（`EnvironmentHarmonics`。線形の色。9 × 1 を 28 倍の 252 × 28 に広げ、左から係数 0〜8。表示の露出に、l = 0 の基底の値 0.282 を掛ける）（9e1c。RenderSystem が登録し、一覧の頭に並ぶ。場面に 1 つで、メインの視点の空から作る。環境の光を一度も作っていない間は写さず、その旨を出す。off にした後は、最後に作った中身が出る）、影の絵（`ShadowMap`。1 つの値）、場面の色（`SceneColor`。線形の色。MSAA なら解決した物）と深度（`SceneDepth`。MSAA なら、AO が解決したフレームの物）、AO の生とぼかした物（`AmbientOcclusionRaw` / `Blurred`。AO を使える GPU だけ）、ブルームの段 5 つ（`BloomLevel0`〜`4`。線形の色）、FXAA の中間の的（`FxaaTarget`。見た目の色）。描かないフレームの的は、前に描いた中身のまま出る
- 表示の方式: 線形の色は「表示の露出」（行の倍率を掛けた物）を掛けて 0〜1 に切り、sRGB に直して出す。深度は近い面と遠い面から距離に直し、「表示の距離」で 0〜1 にした灰色（近いほど明るい）。1 つの値は R を灰色に。キューブの面の絵は、キューブの中心から面の向きを見た絵（左手系。D3D の決まりのまま裏返さない）。絵の右と上は、+X が −Z と +Y、−X が +Z と +Y、+Y が +X と −Z、−Y が +X と +Z、+Z が +X と +Y、−Z が −X と +Y（窓の「面」の欄の下にも出る）。横の 4 面は、上半分が空、下半分が地面。ミップ m は、粗さ m / 6 で畳んだ物（0 は向きそのもの、6 は 1 × 1）。球面調和の係数 0 は、一様な空の明るさ L なら約 3.54 L で、倍率 0.282 を掛けると L（空と同じ色）に出る
- しくみ: 的を持つパスが `RenderSystem::RegisterDebugTarget` で一覧に登録する（読み先は、写すフレームごとに引く。環境の光の 2 行は、RenderSystem が Initialize で登録する）。`DebugTargetViewPass`（DebugLinePass と ImGuiPass の間）が、選んだ的を 8 ビットの表示用の的へ全画面の三角形で写し、窓が `ImGui::Image` で出す。表示用の的は、読む的のミップ 0 の縦横の比で、長い辺 1024 まで縮める。長い辺が 128 以下の的は、256 を超えない整数倍に広げる（1 画素が四角の塊になる。面とミップを替えても大きさは変わらず、作り直さない）。キューブは、6 面を並べた配列の SRV（TEXTURE2DARRAY）を置く。行の形（`DebugTargetEntry::m_shape`）とミップの数（`m_mipCount`）で、PS の読み方と窓の欄が決まる（番号 5 の SRV の次元と PS の型が違うと未定義の動作で、GPU ベースの検証だけが文を出す）。窓を閉じている間は何もしない。Game の窓が見えないフレーム（メインの視点を描かない）は写さず、その旨を出す。Game のパスも、同じ口で的を登録できる（キューブの 6 面の配列なら、m_shape を CubeFaces にする）
- 簡易にしているところ: 一度に見るのは 1 枚（縮小で全部を並べる形と、キューブの 6 面を十字に並べる形は無い）。Scene の窓の視点の的は出さない。縮めて出すので、細い線が抜けることがある。広げた的は、ImGui の拡大で塊の縁が少しにじむ。キューブは画素どおりに読むので、面をまたいでなめらかに読む GPU のキューブの読み方は、この窓では見ない（PBR の鏡面で見る）。球面調和の負の係数（1〜8）は黒に出る（符号は見えない）。値を数では出さない（読み戻さない）。ブルームの小さい段（Game の窓が 1920 × 1080 なら段 3 と 4）も、四角の塊で出る

### モーションベクトル（TAA の t1）

画面の画素ごとの速度（前のフレームからの動き）を、速度の的（`R16G16_FLOAT`。値は画面の UV の差（今 − 前）。左上 (0, 0)、右下 (1, 1)）に描く（Backlog 17 の t1。`Engine::MotionVectorPass`。t2 の TAA と t3 のアップスケーリングが履歴を引くのに使う）。

- 描くフレーム: 速度の的が要るフレームだけ。t1 では Debug の途中の的の窓か、Game の窓の「表示 > 途中の的」で `MotionVectors` の行を選んだ時だけ（メインの視点だけ。Scene の窓の視点には描かない）。選んでいなければ、的も深度の解決も作らないので、絵と時間は今のまま。Release では描かない（t2 から TAA の欄が立てる）。
- 描き方: 場面の束の、草木（`VegetationPass`）の後・空（`SkyPass`）の前。1 段目は全画面の三角形で、場面の 1 サンプルの深度（多重サンプルなら `SceneTargetPass::ResolveDepth`）から位置を戻し、今から前のクリップ空間への行列（FrameCB の `g_motionVectorReprojection`。逆の view-projection × 前の view-projection）で写して、カメラの動きだけの速度を書く（空の画素も遠い面として書く）。2 段目は、前の world が今の world と違う剛体だけを、前と今の world で写し直して上に書く（前の world は、`RenderSystem` が物の表と同じ番号で書く「前の world の列」（`PreviousWorldEntry`。頼まれたフレームだけ。場所は FrameCB の `g_previousWorldTableIndex` / `g_previousWorldTableOffset`）から読む。場面の深度と比べ、隠れた画素は捨てる）。
- 前のフレームの値: view-projection は `RenderSystem` が視点ごとに覚える（`MotionVectorViewHistory`。前のフレームが無い・フレームが飛んだ・出力の大きさが変わった時は今の行列にして速度 0）。world は `MeshRenderer` が覚える（`RenderItem::m_previousWorld`。続いたフレームでなければ今の world）。式は `Engine/Render/MotionVectors.h`（CPU）と `MotionVector.hlsli`（シェーダー）で同じ。
- 見方: 途中の的の窓の方式「動きの向き（RG）」。止まった所は灰色 (0.5, 0.5, 0.5)、右へ動く所は赤、下へ動く所は緑が強くなる（UV の差に、表示の露出 × 20 を掛ける）。
- 簡易にしているところ: スキン・頂点モーフ・草木の風の動きは速度に入らない（カメラの動きだけになる。t2 で足す）。透明の物は描かない。ジッターは無い（t2）。

### VRAM の窓（Debug）

GPU のメモリーの予算と使い方を見る窓（Backlog 13。Debug 構成だけ。`ENGINE_DEBUG_TOOLS` の中。`Engine::GpuMemoryDebugPanel`）。メニューの帯の「窓 > 分析 > VRAM」で出す（既定の場所は真ん中の下のタブ）。値は 0.5 秒ごとに読み直す。

- OS の値: DXGI（`IDXGIAdapter3::QueryVideoMemoryInfo`。`GraphicsDevice::QueryVideoMemory`）のローカル（GPU のメモリー）と非ローカル（共有のメモリー）の、このプロセスの使用と予算。棒は予算の 90% を超えたら黄、100% を超えたら赤。取れない PC では「取れない」と出し、見積もりだけで動く（失敗はログのファイルに Info を 1 回だけ書く）
- エンジンの見積もり: 資源を作る所が作った直後に `TrackGpuMemory`（`Engine/Graphics/GpuMemoryTracker.h`）を 1 行呼び、`GetResourceAllocationInfo` の大きさを種類（裏のバッファと深度・描画先・テクスチャ・環境マップ・バッファ・加速構造・計算のテクスチャ・アップロード・読み戻しとクエリ・ほか）と分け（DEFAULT のヒープはローカル、UPLOAD と READBACK は非ローカル。UMA の GPU は全部ローカル）ごとに数える。手放したときは、資源に付けた見張り（`SetPrivateDataInterface`）が、資源が本当に消えた時（遅延解放の後も）に引く。表は種類ごとの大きさ・数・最大。「最大を消す」で最大を今の値に戻す。数えは Release にもあり（`GetGpuMemoryCounters()->TakeSnapshot()`）、表示だけが Debug
- GPU Upload Heap（Backlog 15）: settings.json の `graphics.gpuUploadHeap` が true で、GPU と OS が対応していれば（`D3D12_FEATURE_D3D12_OPTIONS16` の `GPUUploadHeapSupported`。Resizable BAR が要る）、物の表（描く要求ごとの行列などの表。毎フレーム全部を書き直す、一番大きい動的なデータ）を、VRAM の中で CPU から書ける `D3D12_HEAP_TYPE_GPU_UPLOAD` の 2 本目のリング（8 MiB × 3 組。区画とフェンスは今のアップロードのリングと同じ）から切り出す。シェーダーは物の表を SRV の枡の番号と位置で読むので変わらない。CPU からは書くだけにし、読み返さない。入らないフレームと、非対応・作れなかったときは、今のアップロードのリングから切り出す（作れなかったときは Warn を 1 回）。窓の頭に状態（使用中・対応しているが切ってある・非対応・作れなかった）と、2 本目のリングの今のフレームの使用量を出す。ログのファイルに `GPU upload heap: supported (object table: on).` の 1 行。描画の時間の CPU の区切り `ObjectTable` が、物の表を書く時間
- 遅延解放の待ち: `GraphicsDevice::ReleaseLater` に預けて、フェンスを待っている物の数と大きさ（と最大）
- 差: 「ローカルの使用 − 見積もり」（ドライバー・数えていない物の分）。見積もりが OS の値より大きいときは、数え方の誤りの疑いとして黄で出す
- 記録: 環境変数 `FW12_VRAM_LOG=1` で、Scene の切り替えの頼みが入った時・替わった時・替わってから `kFrameCount + 1` フレーム後に、`VRAM [<時>] estimate local=… nonlocal=… count=… deferred=<数>/<バイト> os=<使用>/<予算>,…` の 1 行をログのファイルに書く（`Engine::GpuMemorySceneLog`。LT12 の `plan_v/check_v13.sh` が読む）
- 簡易にしているところ: 自動の退避（`Evict`・`MakeResident`）はしない（観測だけ）。資源を作る所を足したら、`TrackGpuMemory` の 1 行も足す（呼ばない資源は見積もりに入らず、差に入る）。大きさはコミットした資源の割り当ての見積もりで、ドライバーの実際の置き方とは少し違う（予約した資源・ヒープに置く資源を作るときは数え方を決め直す。今は作っていない）。遅延解放の待ちの大きさは、預けた資源の大きさの和で、ほかに参照が残る資源はその時には消えない

### フレームの速さをそろえる（Present の同期の間隔）

VSync のとき、1 フレームが画面の 1 回の書き換え（144 Hz なら 6.94 ms）に間に合わないフレームが混ざると、画面に出る長さが 1 回分と 2 回分で混ざり、動きが一定の間で引っかかって見える。settings.json の `graphics.presentInterval` で、書き換えの何回に 1 回出すか（Present の同期の間隔）を選ぶ（`Engine::PresentIntervalController`。Release にもある）。VSync を切っているときは使わない。

- 0（自動。既定）: 間に合わない間だけ 2 にする（144 Hz なら 72 fps でそろう）。重さは、そのフレームの GPU の時間（区切り `Frame`）と、CPU の仕事の時間（入力を読み終えてから、フェンスの待ちと Present の呼び出しを除いた時間）の大きいほう。
  - 1 → 2: 直近 60 フレームのうち、重さが 1 回の書き換えの 0.95 倍を超えたフレームが 6 より多い。
  - 2 → 1: 2 にしてから 2 秒より後で、直近 120 フレームの重さの 95 パーセンタイルが 0.90 倍以下（2 の間は時計が下がって重さが大きく見えるため。0.80 では軽い場面でも戻れなかった）。1 に戻して 5 秒以内にまた 2 になったら、次の 30 秒は戻さない。
  - 4 倍より長いフレーム（読み込みの止まりなど）は数えない。書き換えが 90 Hz より遅い画面（60 Hz など）では 2 にしない（30 fps になるため）。画面の Hz は窓のある画面の今の値（`Window::GetRefreshRate`。窓が動いたときと画面の設定が変わったときに読み直す。取れなければ 60 Hz とみなす）。
  - 変えたときは Info で 1 行 `Present interval: 2 (auto, frame 8.80 ms against 6.94 ms at 144 Hz).`。
- 1: いつも毎回の書き換え（今までと同じ）。2: いつも 2 回に 1 回。
- 口: `Application::SetPresentIntervalMode(0〜2)`・`GetPresentIntervalMode()`・`GetPresentInterval()`（今の 1 か 2）・`GetDisplayRefreshRate()`。Debug と Development では「編集 > プロジェクトの設定」の「画面」の「フレームの速さをそろえる」で選び、今の間隔と画面の Hz を灰色で出す。終了時と `SaveSettings` で選びが settings.json に残る。
- 回帰テスト（`FW12_REGRESSION`）は、測りを変えないように 1 に固定する。

### フレームの流れの窓（Debug）

入力の遅れを抑える DXGI のフレーム待機（待てるスワップチェーン）の様子を見る窓（Backlog 14。Debug 構成だけ。`Engine::FrameLatencyDebugPanel`）。メニューの帯の「窓 > 分析 > フレームの流れ」で出す（既定の場所は真ん中の下のタブ）。

- 待機: settings.json の `graphics.frameLatencyWaitable` が true なら、スワップチェーンを `DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT` で作り（ResizeBuffers も同じ旗）、`SetMaximumFrameLatency`（`graphics.maxFrameLatency`）を当てる。Application は周回の頭で、入力を読む前に合図を待つ（`Window::WaitForObjectOrMessages`。`MsgWaitForMultipleObjectsEx` で、待っている間に来た窓のメッセージはすぐ処理して待ち続けるので、リサイズ・終了で固まらない）。最小化の間・デバイスが落ちた後は待たない。念のための上限は 100 ms（上限で抜けた数を窓に出す）。取った合図の数を Present の数にそろえる（毎周の頭で、前の周から増えた Present の数と、前の周に取った数の差を貸し借りに入れる。余っていれば待たずに取って返し（最小化の間・上限で抜けた周の分）、取りすぎなら（待った後に Present しなかった周。Resize の失敗など）その周は待たない。そろえないと、余れば待ちが効かず先行フレームが増え、取りすぎなら毎周上限まで待つ）。BeginFrame のフェンスの待ちは今までどおり残る。有無は次の起動から効き、最大の先行フレーム数（1〜3）は窓のつまみですぐ変わる（`GraphicsDevice::SetMaxFrameLatency`。終了時に settings.json に残る）。既定は待たない（今までと同じ流れ）
- 測り（`Engine::FrameLatencyMeter`。直近 60 フレームの平均と最大）: 待機で待った時間、フェンスで待った時間、入力から表示までの遅れ。遅れは「入力を読み終えた時刻 → 画面に出た時刻（`GetFrameStatistics` の `SyncQPCTime`。Present の番号で合わせる）」で、DXGI が値を返さない時（窓のときに多い）は代わりに「→ そのフレームのフェンスが済んだのを CPU が見た時刻」（画面に出るまでの分は入らない）。どちらを出しているかを窓に出す（DXGI の値が 60 フレーム合わなければ代わりに戻る）。DXGI の値は画面に出た Present だけを引くので、VSync を切って画面の更新より速いと、出なかった Present の分は数えない
- 記録: 環境変数 `FW12_LATENCY_LOG=1` で、1 秒ごとに `LATENCY interval=… wait=… fence=… latency=<平均>/<最大> source=<dxgi|fence> timeouts=…` の 1 行をログのファイルに書く（LT12 の `plan_v/measure_v14.sh` が読む）


### Render Graph の窓（Debug）

後処理（ブルームと合成と FXAA）を小さな Render Graph（`Engine::RenderGraph`。`Engine/Render/RenderGraph.h`。Backlog 16）で描く道と、その様子を見る窓（Debug 構成だけ。`Engine::RenderGraphDebugPanel`）。メニューの帯の「窓 > 分析 > Render Graph」で出す（既定の場所は真ん中の下のタブ。起動時は出さない）。

- 道: settings.json の `graphics.renderGraph` が true なら（既定 false）、`PostEffectPass` がブルームの抽出・縮小 4・拡大 4・合成・FXAA を、読む資源と書く資源（読む・描く・加算で描く）を宣言したパスとして Draw のたびに組み立て直す。グラフは宣言の順のまま（並べ替えない）、資源ごとの寿命（最初と最後に使うパス）とパスの間の依存を出し、パスの前に宣言から決めた遷移のバリアを出してから描く。シェーダー・定数・的・GPU の区切りの名前（`BloomPrefilter`、`BloomDownsample`、`BloomUpsample`、`Composite`、`Fxaa`）は今の道と同じで、絵も同じ。資源の持ち主と状態（`TrackedResource`）は今のまま（作る・手放す・メモリーの共有はしない）。窓のチェックで、その回だけ道を切り替えられる
- 誤り: 組み立てで、書く前の一時の的の読み（未初期化の読み）か、1 つのパスが同じ資源を読みながら描く（自分への循環）を見つけたら、Error を 1 回だけ出し、そのフレームは今の道で描く（何も記録しないうちに見つける）
- 窓: 道の様子、パス・資源・依存・バリア（前のフレームにグラフが出した遷移の数）の数、資源ごとの寿命の帯（列はパスの番号。R は読む、W は描く、A は加算で描く）とパスの名前の列。途中の的の窓か Game の窓の「表示」で見ている的は、表示のパスがグラフの後で読むので、寿命を最後のパスまで延ばし、延ばした分を別の色で出す。メインの視点の前のフレームの様子を出す（編集用の視点のグラフは出さない）
### 表示（Game と Scene の窓の帯。Debug）

Game の窓と Scene の窓の上の帯の左の端の「表示」の一覧（今の選びの名前と、右に「表示」の字）で、その窓の絵の描き方を替える（Unity の Scene の窓の Draw Mode に当たる。9 の段の 9e1b の「材質の値を色で見る」を、窓ごとの一覧にした）。Game と Scene で別々に選べる（例: Scene は法線、Game は通常）。どちらも保存しない（起動はいつも通常）。通常でない間は、一覧の字が黄色になる。選び直した値は、次のフレームの絵から効く。

- 材質（値を出す表示）: 基本色（テクスチャ × 基本色）、法線（法線マップを当てた後のワールドの向き × 0.5 + 0.5）、頂点の法線（法線マップの前）、粗さ、金属、遮蔽（材質。1 + 強さ ×（テクスチャ − 1））、発光（発光の色 × テクスチャ × 強さ）
- 光: 光だけ（基本色を灰色 0.5、発光を 0 にして、いつもの光・影・環境の光とポストエフェクトを当てる。Toon はスフィアも外す。段の付いた反射とリム、Toon のランプの色、Game のシェーダーが光の後に足す色（溶ける縁、熱の板）は残る）、影だけ（平行光源の影の値。白が日向。値を出す表示）、影の段の色分け（段ごとに 0 赤・1 緑・2 青・3 黄を、いつもの絵に掛ける。光の「段を色で見る」の印と同じ。レイの影のフレームは段が無いので付かない）、光の数（点光源とスポット。その画素が回した光の数を色で出す。黒 0、青 1、緑 4、黄 8、橙 16、赤 32 以上。光の箱の列の長さなので、箱ごとに同じ色になる。箱を使わない視点（見えている光が 2 個以下の視点と、透視投影でない視点）は、見えている光の数なので、画面の全体が 1 色になる。値を出す表示（光を当てない印の Material でも出す）。9e5a。「たくさんの光（クラスター）」の節）
- 形: 位置（ワールドの位置の 1 m ごとの端数を R・G・B に。x が R、y が G、z が B。値を出す表示）、塊（メッシュレット）（DOD-2 の ⑫a。光を残す表示。メッシュシェーダーの道の物は塊ごとに、色の表の 8 色をいつもの絵に掛ける。標準の Lit・Toon・Pbr・MToon・Terrain の物だけ。頂点シェーダーの道の物とほかの物は暗めの灰色なので、どちらの道で描いているかも分かる。道は「プロファイラー」の窓の「メッシュシェーダーの道」で切り替えられる）
- 色分け: 描く要求ごとの番号（`RenderItem::m_debugColorKeys`）を、色の表（`EngineAssets/Shaders/DebugPalette.hlsli` の 8 色。0〜3 は段の色分けと同じ赤・緑・青・黄）で、光を当てた色に掛ける（形と陰は残る。番号の無い物は暗めの灰色）。今あるのは「物ごと」（枠は `Engine::kObjectDebugColorKeySlot`。`MeshRenderer` と地形が、Component の番地から 0〜250 の番号を作って入れる。色は 8 色を回すので、離れた物が同じ色になることはある）と、「LOD の段」（枠は `Engine::kLodDebugColorKeySlot`。LOD を選ぶ所が、選んだ段の番号を入れる。LodGroup の付いた `MeshRenderer` と、地形の塊と、草木（1 本ごと）。段 0 赤、1 緑、2 青、3 黄）。どちらも `RenderSystem` が起動のときに登録する。ほかの仕組みは、`RenderSystem::RegisterDebugColorKey`（日本語と英語の名前。同じ英語の名前は同じ枠を返す。枠は 4 つまで）で枠をもらい、描く要求を作る所で `RenderItem::SetDebugColorKey(枠, 番号)` を呼ぶと、一覧の「色分け」に名前が出る
- 途中の的（Game の窓だけ）: 途中の的の窓と同じ一覧の的（この節の「途中の的の窓」）を、Game の窓の中身の大きさに、縦横の比を保って収めて出す（拡大もする。足りない所は窓の地の色）。一覧の横の「調整」で、表示の露出・深度の表示の距離・キューブの面・ミップを替える（途中の的の窓とは別の値）。F9 は、窓に見えている途中の的の絵（Game の窓の中身の大きさ、または「撮る大きさ」の中に収めた大きさ）を撮る。途中の的の窓と一緒に使える（1 フレームに 2 枚まで写す）
- 値がそのまま画面に出る: 値を出す表示（材質、影だけ、位置、光の数）の間は、その窓の視点に、ポストエフェクトと遮蔽（AO）を掛けない合成（露出 1、出口の曲線なしで sRGB に直すだけ）を通し、色でない値（法線、粗さ、金属、遮蔽、影、位置）は、場面の的に書く前に sRGB の式の逆を掛ける。画素の値が材質の値（粗さ 0.5 なら 127〜128）になる。基本色と発光は、見た目の色で出る。光を残す表示（光だけ、段の色分け、色分け）は、いつものポストエフェクトを掛ける
- 読むシェーダー: Lit と Pbr と Toon と MToon（と、`ShadeLitPixelPS` か `ShadePbrPixelPS` を呼ぶ Game のシェーダー）。PBR の欄を読まない Lit と Toon は、法線・基本色・影・位置を出し、粗さ・金属・遮蔽・発光は黒。空、粒、輪郭線、UI、字、デバッグの線は、表示によらず今のまま。光を当てない印（Unlit の印）の Material は、値を出す表示では値を出し、光だけでは平らな灰色、色分けでは色の表の色を掛けた基本色、影の段の色分けでは色を付けない（段の色は光の式の中で掛けるため）
- しくみ: 値は視点ごとの FrameCB の `g_materialDebugView`（`Engine::MaterialDebugView`。`EngineAssets/Shaders/MaterialDebugView.hlsli` の値と同じ）。メインの視点（Game の窓と Release）は `RenderSystem::SetMaterialDebugView`（Release にもある）、編集用の視点（Scene の窓）は `RenderView::m_materialDebugView`。値を出す表示は、光の式を通した後に結果を差し替え、光を残す表示は、光の式の中で基本色か出口の色を変える（通常のときの絵は、RTX では表示の形を入れる前とビットまで同じ。Intel の Iris Xe では、PBR の見本の 1 画素が 1 段だけ違う。命令の並びが変わった丸めの差）。色分けの番号は物の表の `ObjectData::m_debugColorKeys`（8 ビットずつ 4 つ。シェーダーは色分けの表示のときだけ `LoadObjectDebugColorKeys` で読む）。途中の的は、`DebugTargetViewPass` が、途中の的の窓の分と Game の窓の分を、それぞれの表示用の的へ写す（`DebugTargetViewChannel`）
- 撮影の Scene（`Source/Game/Photo/`）が見せ方の数字のキーで表示を替える Scene（PBR）では、数字のキーで替えたときだけ撮影の Scene の値を入れ、その後に一覧で選んだ表示は残る。撮影の Scene を出るときは、入る前の表示に戻す
- 簡易にしているところ: ワイヤーフレームは無い（描き方の設定を作り分ける要があり、後の段）。途中の的は Game の窓だけ（メインの視点の的しか写せない）。色分けの枠は 4 つまでで、番号は描く要求ごと（1 つの要求の中でインスタンスごとに番号を変える口は無い。草木の LOD の段だけは、群ごとの定数と頂点の出力で渡す）。「物ごと」の色は Component の番地から作るので、起動ごとに変わる

## PSO のディスクのキャッシュと事前生成

- PSO（描画と計算の状態）は、作るときにドライバーがシェーダーを GPU の命令に直すので、ドライバーの自前のキャッシュが冷えている時（新しく作った exe の最初の起動、配った直後、ドライバーの更新の後）に重い（DemoScene で合計約 1 秒、粒の 1 個で約 1 秒止まった。12 の測り）。そこで、使った PSO を `ID3D12PipelineLibrary` で利用者のフォルダの `PipelineCache.bin` に残し、次の起動で読む（Backlog の 12）
- 名前: PSO ごとに、記述（VS・PS・MS のバイトコード、入力レイアウト、ラスタライザー・深度・ブレンドの種類、的の形式、サンプルの数）のハッシュから名前（`G-<16 桁>`、計算は `C-<16 桁>`）を作り、その名前で前の回のライブラリから読む。無ければ作る。シェーダーを読み直す（F5）とバイトコードが変わって名前も変わるので、読み直した物は前の PSO を使わない
- 書く物: 終了時（`RenderSystem::Finalize`）に、この回に使った PSO だけを入れた新しいライブラリを書く（使わなくなった PSO は消える）。ファイルの頭に、印・形式の版・GPU・ドライバーの版・ルートシグネチャのハッシュ・中身の長さ・CRC の見出しを付け、読むときに先に確かめる。合わない・壊れている・ドライバーか GPU が替わったときは、捨てて作り直す（壊れていれば Warn を 1 行、ほかは Info）。ライブラリを使えない GPU では、Info を出して今までどおり作る
- 頻出の PSO の事前生成: 起動の終わり、MSAA を替えたとき、シェーダーを読み直した後に、場面の的（今の多重サンプルの数）に描く頻出の PSO（起動時の表の場面の的の行と、両面の切り抜き・透明・スキンの両面・粒の加算と半透明）を裏のスレッドで作る。PSO を作る間は表の鍵を持たないので、裏で重い PSO を作っていても、描画は別の PSO を作れる
- 切る: 環境変数 `FW12_PIPELINE_CACHE=0`（測りと確かめ用）。数: 終了時の Info の 1 行（読んだ数・作った数・かかった ms・書いた数と大きさ）と、回帰テストの `run.json` の `pipelines`
- 手で消す: `%LOCALAPPDATA%\DirectX12_Framework\PipelineCache.bin` を消すと、次の起動は空から作る

## 画像の変換の置き場

- 画像（PNG・JPG など）は、読むたびに WIC で解いて RGBA8 にし、1×1 までのミップと透ける画素の印を作る。この変換が読み込みの CPU の時間の 9 割を超え（手元の資産で、画像 59 本に 12 秒。4096×4096 の 1 本で 600〜900 ms で、その 8 割がミップ作り）、形の変換（合わせて約 0.8 秒）より重い。そこで、変換した結果を利用者のフォルダの `Cache/Texture` に置き、次からそこを読む（Backlog の 18。`Engine::TextureCache`）
- 名前: `<元の中身の要約 16 桁>_<作り方と版の要約 16 桁>.texcache`。元の中身の要約は、画像のファイルのバイト（glTF・VRM の埋め込みの画像は、その画像のバイト）の 64 ビットの要約。作り方は、色の空間（Color / Data）とミップの有無と、形の版（`kTextureCacheVersion`。ミップの作り方か形を変えたら進める）。画像を書き換えると要約が変わるので、別の名前になって作り直す（同じ画像を別の名前で置いても、同じ物を使う）
- 形: 見出し（印・版・幅・高さ・段の数・色の空間・透ける画素の印・ミップの有無・元の要約・段ごとの開始位置と長さ）と、段 0 から 1×1 までの RGBA8 をそのまま並べ、終わりに全体の要約を付ける（4096×4096 で約 85 MB）。段ごとの開始位置を持つので、低い段だけを読める
- 読む: 裏読みの働き手とその場で読む道（`LoadTexture`、glTF の埋め込みの画像）の両方で、元のファイルを読んで要約を取り、置き場にあれば読む。見出し・長さ・要約のどれかが合わなければ、Warn を 1 行出してファイルを消し、元から変換し直して書く。書くのは一時ファイルに書いてから名前を替える形（`TryWriteFileAtomically`）。置き場に書けない（フォルダが無い・読み取り専用など）ときは、走らせの中で最初の 1 回だけ Warn を出し、変換した物をそのまま使う
- 上限: 起動の時（`AssetManager::Initialize`）に、置き場の合計が 4 GiB を越えていれば、最後に使った時刻（読んだ時に今にする）の古い物から消す（Info を 1 行）
- 切る: 環境変数 `FW12_ASSET_CACHE=0`（測りと確かめ用。起動のログに `Texture cache: off` の Info）。数: 終了時の Info の 1 行（`Texture cache: <読んだ数> loaded (<ms>), <変換した数> converted (<ms>), <書いた数> written (<ms>), …`）と、回帰テストの `run.json` の `textures`（`disk_cache`・`loaded`・`converted`・`load_ms`・`convert_ms`）
- 手で消す: `%LOCALAPPDATA%\DirectX12_Framework\Cache\Texture` を消すと、次の読み込みは元から変換する。資産の窓の「読み直し」（Debug）は置き場を通らず、元のファイルから読み直す
- 範囲の外: 形（glTF・VRM・FBX・PMX）の変換の置き場、画像の圧縮（BC7 など）、ミップ作りそのものを速くすること（GPU で作る・SIMD）、ビルドの時の変換

## Debug の画面

Debug 構成の画面は、ドッキングできる ImGui の窓に分かれる（8 の段の 8c-1）。場面（3D の物、UI、デバッグの線）は真ん中の Game の窓に、その中身の大きさで描き、周りに階層・インスペクター・「デバッグ」・ログ・資産・プロジェクトの窓が並ぶ。Game の窓と同じ場所のタブの Scene の窓には、編集用のカメラから見た場面（UI なし）を出す（8 の段の 8c-2。この節の「Scene の窓」）。画面の一番上の帯には、再生と停止の印が並ぶ（8 の段の 8c-2b。この節の「再生と停止」）。デバッグ機能なので、`ENGINE_DEBUG_TOOLS` の中だけにある（Release には無く、場面は今までどおり窓の全体（裏のバッファ）に描くので、絵も変わらない。Hub の project-rules.md の FW12-DBG-001）。

| 窓 | 中身 | 既定の場所 | 持ち主 |
|---|---|---|---|
| 一番上の帯 | 再生・停止・一時停止・1 フレーム進めるの印（この節の「再生と停止」）と、右の端の窓の配置の一覧（印と今の配置の名前と ▼。この節の「配置の一覧」。9l）。題名もタブも無く、動かせない | 画面の一番上（ドッキングの場所の上） | `Engine::PlayModeToolbar`（`Engine/DebugTools/PlayModeToolbar.h`。8c-2b） |
| ゲーム（Game） | 場面の絵と、上の帯の「表示」の一覧（「描画の確かめの道具」の節の「表示」）と、Stats・Gizmos・音を消すの印（この節の「道具の帯」。8c-2c。時間の道具は、8c-2b から一番上の帯へ移した）と、最大表示・帯も隠すの印、「再生のとき」と「撮る大きさ」の選び（この節の「最大表示」と「撮る大きさ」） | 真ん中 | `Engine::GameViewPanel`（`Engine/DebugTools/GameViewPanel.h`） |
| シーン（Scene） | 編集用のカメラから見た場面（UI は出ない）と、上・左・下の帯（表示の一覧・ギズモを置く所・軸の向き・刻み、手・移動・回転・拡大、カメラの設定・ポストエフェクト・デバッグの線・格子。この節の「道具の帯」。8c-2c）。窓の × で閉じ、メニューの帯の「窓 > Scene の窓」で出し直す | 真ん中（Game の窓とタブで並ぶ。起動のときは Game が前） | `Engine::SceneViewPanel`（`Engine/DebugTools/SceneViewPanel.h`。8c-2） |
| 階層（Hierarchy） | Scene の GameObject の木（行の頭に物の種類の印。8c-2c。メニューの帯の「窓 > 階層とインスペクター」で出す・消す） | 左 | `Engine::SceneDebugPanel` |
| インスペクター（Inspector） | 選んだ物の Transform と Component（階層と一緒に出す・消す） | 右の上 | `Engine::SceneDebugPanel` |
| デバッグ（Debug） | FPS、窓を出す・消すチェック、入力・パッド・音・時間・保存・シェーダー・描画（MSAA の数。9aa）・描画の時間の見出し、言語 | 右の下 | `GameMain`（`IGame::OnDebugGui`） |
| ログ（Log） | Logger の行と、上の帯の重大度の印と行の数（この節の「ログの窓」） | 下 | `Engine::LogPanel`（`Engine/DebugTools/LogPanel.h`） |
| 資産（Assets） | 読んだ資産の表（「資産の窓（Debug）」の節。メニューの帯の「窓 > 資産の窓」で出す） | 下（ログの窓とタブで並ぶ） | `Engine::AssetDebugPanel` |
| 途中の的（Render targets） | 途中で描いた的を 1 枚ずつ選んで見る（「描画の確かめの道具」の節の「途中の的の窓」。メニューの帯の「窓 > 途中の的の窓」で出す。9e1a） | 下（ログと資産とタブで並ぶ） | `Engine::RenderTargetDebugPanel` |
| VRAM | OS の予算と使用、エンジンの見積もり、遅延解放の待ち（「描画の確かめの道具」の節の「VRAM の窓（Debug）」。メニューの帯の「窓 > 分析 > VRAM」で出す。Backlog 13） | 下 | `Engine::GpuMemoryDebugPanel` |
| フレームの流れ（Frame latency） | DXGI のフレーム待機の様子と遅れの測り（「描画の確かめの道具」の節の「フレームの流れの窓（Debug）」。メニューの帯の「窓 > 分析 > フレームの流れ」で出す。Backlog 14） | 下 | `Engine::FrameLatencyDebugPanel` |
| Render Graph（Render graph） | 後処理の Render Graph のパスの列と資源の寿命の帯とバリアの数（「描画の確かめの道具」の節の「Render Graph の窓（Debug）」。メニューの帯の「窓 > 分析 > Render Graph」で出す。Backlog 16） | 下 | `Engine::RenderGraphDebugPanel` |
| プロジェクト（Project） | リポジトリの Assets と EngineAssets と利用者のフォルダの木と、Game が並べた場面。選んだ物の詳細と操作（「プロジェクトの窓（Debug）」の節。8c-3。起動のときから出す。メニューの帯の「窓 > プロジェクトの窓」で出す・消す） | 下（ログの窓とタブで並ぶ。前はログ） | `Engine::ProjectPanel`（`Engine/DebugTools/ProjectPanel.h`） |

- 窓の動かし方: 窓は題名の帯（タブ）をドラッグして、ほかの窓の端か真ん中へ落とすとドッキングし（真ん中に落とすとタブで並ぶ）、どこにも落とさなければ浮く（Dear ImGui の docking）。窓の中の空いた所をドラッグしても動かない（`io.ConfigWindowsMoveFromTitleBarOnly`。Game の窓の絵の上の左ドラッグを、窓の移動にしないため）。ImGui の窓をメインの窓の外へ出す形（multi-viewport）は使わない。配置は実行ファイルの隣の `imgui.ini` に残り、次の起動でも同じ
- 既定の配置: 4 列（この節の「配置の一覧」）。登録した窓の設定が `imgui.ini` に 1 つも無い起動（初めての起動）で、一度だけ作る。後の版で窓が足されたとき（設定の無い窓が一部だけの起動）は、今の配置を残して、足した窓だけを入れる（同じ場所に登録してある窓が `imgui.ini` で覚えているドックの場所へ、その窓の右のタブとして入る。前に出るタブは変わらない。同じ場所の窓が浮いていれば、足した窓も浮いて出る。同じ場所の窓の設定が 1 つも無い `imgui.ini`（8c-1 の前の物）では、場所を決められないので、既定の配置を全部作り直す（自分で動かした配置は、そのとき 1 回だけ戻る）。どの場合も、ログに Info を 1 行出す。8c-2）。画面の一番上の帯の右の端の配置の一覧で、いつでも選び直せる（この節の「配置の一覧」）。窓の場所は `DebugImGuiSystem::RegisterDefaultDock`（窓の ID（題名の `###` の後ろの英語）と、場所の種類の `DebugDockArea`。配置ごとに、種類を入れる節が決まる）で登録する（「ゲームのデバッグ」の窓は `GameMain::OnInitialize` が右の下（`RightBottom`）に登録している。Game が足す窓も、登録すれば、どの配置でも場所の種類に応じた節に入る。登録していない窓は、配置を作り直すときに外れて浮く）。一番上の帯（再生と停止）は配置に入らず、`imgui.ini` にも残らない（帯の高さの分だけ、ドッキングの場所が下がる。8c-2b）
- 配置の一覧（9 の段の 9l。Unity の右上の Layout に当たる）: 画面の一番上の帯の右の端に、印と今の配置の名前と ▼ が出る。押すと配置の一覧が出て、選ぶと次のフレームで、その配置に作り直す（今の分け方は消える。同じ配置を選んでも、手で動かした窓が戻る）。一覧の下の「「<今の配置>」に戻す」も同じ（8c-2c からの「既定の配置に戻す」の印の役目）
  - 4 列（既定。`FourColumns`）: 左の列に Scene と途中の的（上。同じ所のタブで、前は Scene）と Game（下）、その右の上に階層とプロジェクト（左右 12 : 28）、その下に、階層とプロジェクトの下の端から端まで、資産・「ゲームのデバッグ」・ほかの見る物（プロファイラー、入力の様子）・ログのタブ（前は「ゲームのデバッグ」）、右の端にインスペクター（上から下まで）。真ん中の上と下の境は、左の列の Scene と Game の境と同じ高さ（配置の頼み 2026-11-25）。左の列の幅と上下の分け目は、Scene と Game の絵の場所（Game の「撮る大きさ」が「自由」のとき）が両方 16:9 になるように、作るときに求める（窓の飾り = タブの行、上と下の帯、Scene の左の道具の列の大きさを引く。`Engine::SolveDebugViewColumn`）。残りの幅は、階層 12 : プロジェクト 28 : インスペクター 16 で分ける。作った後にアプリの窓の大きさが変わると、プロジェクトの節が伸び縮みし（Scene と Game の窓の大きさは保つ）、窓の高さが変わると 16:9 から外れる（一覧で選び直すと合わせ直す）。左の列は窓の幅の 60 % までで、それを超える縦長の窓では 16:9 にならない（Info の行 `The Game and Scene windows of the "FourColumns" layout cannot keep 16:9 in a … area; the nearest size is used.`）。Game か Scene の窓の絵が、その起動でまだ一度も見えていないときは、窓の飾りを見積もって作り、作ってから 30 フレームのうちに両方の絵が見えたら、1 回だけ作り直す（Scene の窓を閉じているときなど、見えないまま 30 フレームたったら作り直さない）
  - 従来（`Classic`。前の名前は既定 `Default`）: 真ん中に Game と Scene のタブ（前は Game）、左に階層（幅 0.2）、右にインスペクター（上）と「ゲームのデバッグ」（下）（幅 0.25。上と下は半分ずつ）、下にログとプロジェクトと資産と途中の的のタブ（高さ 0.25）
  - 縦長（`Tall`。Unity の Tall）: 左に大きく Scene・Game・途中の的のタブ（幅 0.55。前は Game）、真ん中の上に階層、真ん中の下にプロジェクト・資産・「ゲームのデバッグ」・ほかの見る物・ログのタブ（前はプロジェクト）、右にインスペクター（幅 0.22）
  - 横長（`Wide`。Unity の Wide）: 上の真ん中に Scene・Game・途中の的のタブ（前は Game）、左に階層（幅 0.18）、右にインスペクター（幅 0.22）、下の端から端までにプロジェクト・資産・「ゲームのデバッグ」・ほかの見る物・ログのタブ（高さ 0.3。前はプロジェクト）
  - 4 列・縦長・横長では、同じ節のタブを窓の ID で決めた順に並べる（`GetDockRank`。知らない窓は真ん中、ログは最後）。「編集 > プロジェクトの設定」の窓は、どの配置でも浮いて出る（Unity と同じ）。「窓 > 描画 > 光」は、インスペクターの隣のタブ
  - 残し方: 選んだ配置の名前は `imgui.ini` の自前の節（`[FW12Editor][Layout]` の `Name=FourColumns` / `Classic` / `Tall` / `Wide`。前の版の `Default` は `Classic` として読む）に残る。起動では `imgui.ini` の配置をそのまま使い（手で直した形が残る）、作り直すとき（初めての起動、場所を決められない窓を足した版、倍率が違う起動、一覧）は、選んでいる配置で作る。知らない名前は既定（4 列）。後の版で窓を足したときは、選んでいる配置で同じ節に入る窓の場所へ入れる
  - 自分で並べた配置を名前で保存する口（Unity の Save Layout）は無い（手で直した配置は `imgui.ini` に 1 つ残る）
- マウスとキーの行き先（`DebugImGuiSystem::IsCapturingMouse` / `IsCapturingKeyboard`。Application が毎フレーム `Input` の取られている印にする）
  - Game の窓の絵の上は、ボタンを押していない間はゲームの物（カーソルの位置、ホイール）。絵の上で押したボタンは、全部離したフレームまでゲームの物で、絵の外や ImGui の窓の上へ出ても続く（右ドラッグの見回しと、UI のボタンの押し始めが切れない）。その間は、キーもゲームへ行き（入力欄を使っている間を除く）、ImGui のほかの窓は反応しない（ホバー、右クリックのメニュー、ドックのタブの切り替え、ホイールのスクロール）
  - Scene の窓の絵の上で押したボタンは、全部離したフレームまで編集用のカメラの物で、絵の外や ImGui の窓の上へ出ても続く（8c-2）。その間は、キーをゲームに渡さず（右ボタン + W / A / S / D がゲームの操作に届かない。編集用のカメラは ImGui の io からキーを読む）、ImGui のほかの窓も反応しない（Game の窓と同じ）。Scene の窓は ImGui の窓なので、ボタンを押していない間の絵の上のマウスも、ゲームには届かない（絵の上のホイールは、編集用のカメラの寄り）
  - ImGui の窓の上（Game の窓の上の帯と、Game の窓に重なったほかの窓を含む）は、今までどおり ImGui の物。そこで押したボタンは、離すまで ImGui の物（Game の窓の絵の上へ動いても、ゲームに届かない）
  - キーは、ImGui の入力欄を使っている間と、ImGui の窓の中を押している間は ImGui の物。ほかはゲームへ行く（Game の窓を選んでおかなくてよい）。ログの窓の行の所にフォーカスがあって Ctrl を押している間も ImGui の物（Ctrl + C でコピーするため。この節の「ログの窓」）
  - ImGui の入力欄かメニューを使っている間は、Game の窓の絵の上のマウスもゲームに届かない。絵を左クリックすると入力欄が外れ、メニューが閉じる（そのクリックはゲームに届かない。もう一度押す）
- マウスの位置: Debug では、`Input::GetMousePosition` は Game の窓の絵の左上からの画素（Application が毎フレーム、前のフレームに出した絵の左上を `Input::SetPointerOffset` に渡す。「撮る大きさ」を決めて絵を縮めて見せている間は、出力の画素に直す倍率も `Input::SetPointerScale` に渡す）。マウスの動きとホイールの量は変わらない。UI の当たり（`UiImage::IsScreenPointInside`）と画面の点からのレイ（`Ray::TryFromScreenPoint`）は、そのまま絵の中の画素で合う。Release は窓のクライアント領域のまま
- 画面の大きさ: Scene 層と Game は、画面の大きさを `GetServices().GetViewport()`（`Engine::ViewportInfo` の `m_width` と `m_height`。`Engine/Scene/ViewportInfo.h`）で読み、窓（`Window::GetClientWidth` / `GetClientHeight`）を読まない（規範 FW12-ARC-007）。Debug は Game の窓の中身の大きさ、Release は窓のクライアント領域。カメラのアスペクト、UI の置き方の倍率、カメラの操作の平行移動の量と選んだ物へ寄る距離は、これで決まる
- Game の窓の大きさ: 場面は Game の窓の中身（上の帯の下）の大きさで描く。窓の大きさが変わると、次のフレームの頭（フレームの外）で、最後の的とパスの的（ポストエフェクトの場面の的など）をその大きさに作り直す（`RenderSystem::ResizeOutput`）。中身が 0 × 0 のフレーム（畳んだとき、最初のフレーム）は前の大きさのまま。ほかのタブの裏に隠れて見えない間（Scene のタブを前にしたときなど）は、Game の視点を描かない（8c-2。影の束と場面の束を開かず、Game が足したパスの Draw も呼ばれない。F9 を押したフレームは描くので撮れる。タブを戻したフレームから描く）。Scene の窓も同じく、中身の大きさで編集用の的を作り直し（`RenderSystem::ResizeEditorOutput`）、見えない間は描かない
- 撮る大きさ（Game の窓の上の帯の選び。`Engine::GameViewPanel`）: 「自由」（既定。窓の中身の大きさ）、「1280 x 720」、「1920 x 1080」。大きさを決めると、最後の的とパスの的をその大きさで作り、絵は窓の中身に収まるように縮めて（拡大はしない）真ん中に見せる。F9 の PNG は決めた大きさになる（「表示」で途中の的を出している間は、その大きさに比を保って収めた大きさ。窓がそれより小さくてもよい）。画面の大きさ（`GetServices().GetViewport()`）も決めた大きさになり、マウスの位置は出力の画素に直る（UI の当たりと画面の点からのレイが合う）。ギズモは見せている大きさで合わせる。保存しない（起動のたびに「自由」）
- 最大表示（`Engine::GameViewState` と `Engine::GameViewPanel`）: Game の絵を、ほかの窓（Scene、階層、インスペクター、資産、途中の的、ログ、プロジェクト、「デバッグ」）を出さずに、窓の全体（一番上の帯の下）に出す。絵をよく見るときと、画面ごとのスクリーンショットや録画のための形（F9 の PNG には、最大表示でなくても ImGui は入らない）
  - 入り方と戻り方: Game の窓の上の帯の最大表示の印か、Shift + Space で切り替える（どの窓が前でも効く。再生・停止・一時停止のどれでも。ImGui の入力欄を使っている間は効かない）。切り替えは次のフレームから見える。Shift + Space の Space は、離すまでゲームに渡さない（`Input::SuppressKeyUntilReleased`。見本の DemoScene の効果音（Space）は鳴らない。Shift はゲームにも届く）
  - 再生のとき（上の帯の選び。Unity の Play Focused / Play Maximized / Play Unfocused に当たる）: 停止から再生に入ったとき（▷ か Ctrl + P）の出し方。「前に出す」（既定。Game の窓のタブを前に出す。8c-2b からの動き）、「最大表示」（最大表示にし、停止（□）で元の配置に戻す。一時停止の間は最大表示のまま）、「そのまま」（何もしない。Scene の窓を見たまま再生できる）。選びは `imgui.ini` の自前の節（`[FW12Editor][GameView]` の `PlayView=Focused` / `Maximized` / `Unfocused`）に残る。再生の間に選びを変えても今の形は変わらず、次に再生に入ったときから効く
  - 停止で戻すのは、再生に入ったときに自動で最大表示にした分だけ。手で入った最大表示は、停止しても残る。再生の間に手で戻したら、停止では何も変えない。起動のときの再生（`FW12_PLAY_ON_START`）は「再生に入った」に数えないので、選びが「最大表示」でも最大表示にしない（確かめの台本の走らせは、いつも分けた画面）
  - 帯も隠す（上の帯の印）: on にすると、最大表示の間、一番上の帯と Game の窓の帯も出さず、絵だけにする（戻すのは Shift + Space か、Ctrl + P の停止（自動で入った最大表示のとき）。再生・一時停止・1 フレーム進めるのショートカットは効く）。枠なしの全画面（F11）と合わせると、絵が画面いっぱいになり、「撮る大きさ」が「自由」でも F9 の PNG が画面の大きさになる。保存しない
  - 最大表示の間に動かない物: ギズモ（階層とインスペクターを出さないため）、Scene の窓の編集用のカメラと格子（編集用の視点を描かない）、途中の的の窓の写し、Game の `OnDebugGui`（`IGame`。見本の「ゲームのデバッグ」の窓）。デバッグの線は、今までどおり上の帯の Gizmos に従う。ログは、窓を出さずに溜めから写して数える（戻したときに行が欠けない）。プロジェクトの窓の試しの音は、最大表示に入るときに止める
  - 配置: ドッキングした窓は、出さない間も元の節に残る（`DebugImGuiSystem` が dockspace を出さずに生かしておく。`ImGuiDockNodeFlags_KeepAliveOnly`）。Game の絵は、保存しない別の窓（`##GameMaximized`）に出すので、戻したときに、分け方・タブの順・選んだタブ・浮かせた窓・閉じた窓は元のまま。最大表示の間に配置の一覧で選んだ配置は、戻したフレームに当たる
- Scene の窓（8 の段の 8c-2。`Engine::SceneViewPanel`）: 編集用のカメラから見た場面を出す。ゲームのカメラ（Game の窓）とは別の視点で、場面を動かしたまま、別の向きと近くから見るための物
  - 編集用のカメラ: 窓が持つ位置と向きで、Scene の GameObject ではない（階層に出ず、Scene を切り替えても残る。保存しない）。最初は、カメラのある最初のフレームのゲームのカメラの位置と向き。画角・近い面・遠い面・背景の色・ポストエフェクト・空は、ゲームのカメラと同じ（縦横比だけが Scene の窓の物。カメラの無い場面は、`CameraComponent` の既定の画角と面）
  - 操作: 絵の上で、「カメラの操作」の節の表と同じ（右ドラッグで見回す、右ボタン + W / S / A / D / Q / E で飛ぶ、ホイールで寄る、中ドラッグで平行移動、Alt + 左ドラッグで回り込む、Alt + 右ドラッグで寄る。左の帯で手（Q）を選んでいる間は、左ドラッグでも平行移動する。8c-2c）。飛ぶ速さには、倍率を掛けない経過時間を使う（停止と一時停止の間も飛べる）。ドラッグは、絵の上で押したときだけ始まり、離すまで続く。ImGui の入力欄を使っている間は、キーが効かない
  - 帯（8c-2c）: 上・左・下の 3 つ（この節の「道具の帯」）。8c-2 の上の帯の欄（移動の速さ、見回しの感度（度）、ホイールの寄り、注視点の距離。`SceneViewCameraController` のインスペクターの欄と同じ範囲）と「ゲームのカメラへ合わせる」（今のゲームのカメラの位置と向きにする。注視点の距離は変えない）は、下の帯のカメラの印の小さな窓に、「ポストエフェクト」（外すと、ポストエフェクトと遮蔽（AO）を掛けない絵にする。ゲームのカメラの設定は変えない）は、下の帯の印に移した。絵は、左の帯と下の帯を除いた所に出す（帯は絵に重ねない）
  - 選んだ物へ寄る: F と階層のダブルクリックで、編集用のカメラが寄る（ゲームのカメラは動かない）。8c-2b から、Scene の窓が隠れているとき（Game のタブが前、閉じた）も編集用のカメラが寄り、次に Scene の窓を出すと、寄った所から見える
  - クリックで選ぶ（9 の段のレーン E。`Engine::SceneViewClick`、`Engine::EditorPicking`、`Engine::EditorPickPass`）: Scene の窓の絵を左クリックすると、その画素に写っている GameObject（`MeshRenderer` の形を持つ物と、`TerrainComponent` の地形）を選ぶ。階層とインスペクターも同じ物を選び、階層は親の木を開いて、その行まで巻き取る。何も無い所（空、形の無い所）をクリックすると、選びを外す。Game の窓ではしない（Unity と同じ）
    - クリック: 押して、4 画素より動かさずに離したとき（離したときに選ぶ。ドラッグの見回しと平行移動と取り合わない）。ギズモの取っ手の上（ギズモが先）、Alt を押している間（回り込み）、右・中ボタンを押している間、「手」の道具の間は選ばない
    - 当て方: 物の番号の的（GPU）。クリックしたフレームに、編集用の視点の描く要求のうち持ち主のある物を、番号を書くシェーダー（`EditorPickVS` / `EditorPickSkinnedVS` / `EditorPickPS`）で 1 画素のシザーで描き、その 1 画素を読み戻す（`GpuReadback::RecordCopyTexel`）。描いた形と同じ物で当てるので、動いている人形（スキンとモーフ）は描いた姿勢で、両面の物は裏からも、透明の物も当たり、切り抜きの葉の透けた所は当たらない（後ろの物が当たる）。輪郭線（トゥーンの殻）、草木（`VegetationComponent`。後ろの地形などが当たる）、粒、UI、光やカメラのような形の無い物は当たらない（階層で選ぶ）
    - 選びが変わるのは、クリックから 2〜3 フレーム後（読み戻しを待つ）。待つ間に階層やインスペクターで選び直したら、その結果は捨てる。親子は、当たった物（形を持つ物）をそのまま選ぶ（親を選ぶときは階層で）
    - 複数の選び（Ctrl・Shift のクリック）と、ドラッグで囲んで選ぶのは無い
  - 選んだ物の縁（レーン E。`Engine::EditorSelectionOutlinePass`）: Scene の窓にだけ、選んだ物とその子孫の形の外側に、2 画素のオレンジの縁を重ねる（Game の窓には出ない）。形を深度を見ずに印の的に描くので、ほかの物に隠れた所の縁も同じ色で出る（Unity のように隠れた所を薄くするのは無い）。選んだ物とその子孫のどれにも形が無いとき（光、カメラ、形の無い子だけの空の GameObject など）は出ない
  - ギズモ: Scene の窓の絵が見えている間は、ギズモは Scene の窓に出て、そこで掴む（Game の窓には出ない）。見えていなければ Game の窓（「ギズモ（Debug）」の節）
  - デバッグの線: 両方の窓に出る。Game の窓の上の帯の Gizmos を外すと Game の窓に（プレイヤーが見る絵にする）、Scene の窓の下の帯の「線」を外すと Scene の窓に出さない（8c-2c。どちらも保存しない）。UI（画面の 2D の画像と字）は、Scene の窓には出ない
  - 見えている窓の視点だけを描く: Scene の窓が見えないフレーム（Game のタブが前、畳んだ、閉じた）は、編集用の視点を描かない。Game の窓が見えないフレームは、Game の視点を描かない（F9 のフレームを除く）。既定の配置（同じ場所のタブ）では、描く量は 8c-1 と同じで、2 つの窓を左右に並べたときだけ 2 回描く（Debug の DemoScene、GPU ベースの検証あり、GPU の `Frame` の平均: Game の窓だけ 2.9 ms、2 つの窓を左右に並べて 4.3 ms、どちらも見えない 0.8 ms）
  - 描き方: 同じ描画の要求と光を、編集用の視点でもう一度描く（`RenderFrame::m_editorView`）。視点ごとの物（FrameCB、点光源とスポットの絞り込みと光の箱と LightCB（9e5a）、影の段、透明の物と粒の並べ替え、ポストエフェクトと AO の的、多重サンプル（MSAA。9 の段の 9aa）の場面の的と解決の的）は分け（サンプルの数は、編集用の視点も Game の視点と同じ）、影の絵は編集用の視点の段で描き直す。1 フレームに 1 回の物（平行光源の値、場面の点光源とスポットを集めた列、頂点モーフの写し、レイの影と AO の場面の加速構造、デバッグの線の頂点）は共有する。編集用の視点は、Game の視点のパスの後、ImGui の前に、主のスレッドが順に記録する（「描画の時間」の `EditorView` の行）
  - アップロードのリング: 2 つの視点を描くフレームは、1 フレームの区画（16 MiB。DOD-1 の ③ から）の定数と骨の行を視点の数だけ使う（デバッグの線の頂点と物の表は 1 回分を使い回す）。Game の視点の粒・画面の四角・デバッグの線は、編集用の視点が区画の残りを数えずに切り出す分（影の束と場面の束で使った量と 8 枠と、格子の線の頂点。8c-2c）を、区画の終わりに残して入る分だけ描く（線や粒が多いと、Game の窓の物が先に切られ、Warn を 1 回出す）。それでも区画が足りないフレームは、Scene の窓を描かずに Warn を 1 回出す（規範 FW12-GPU-004。Scene の窓を足す前は、線や粒の後に区画を使うパスが無かった）
  - Game が足すパス: 既定では Game の窓（ゲームのカメラ）にだけ描く。Scene の窓にも描くには、`IRenderPass::IsDrawnInEditorView` を上書きして true を返し、出力の大きさに合わせる的を、視点ごとに持つ（`OnResize` の視点の番号 `Engine::RenderViewId`。記録の中は `RenderContext::m_viewFrame.m_id` で引く）。視点で変わる値（view、projection、カメラの位置、ポストエフェクトと空の設定、影の段）は、`RenderContext::GetView()` と `m_viewFrame` から読み、`RenderFrame::m_mainView` を直に読まない（読むと、Scene の窓にも Game の視点の値で描かれ、文も出ない）。アップロードのリングの区画の残りに入る分だけを切り出すパスは、`UploadRing::GetRemainingBytes` でなく `RenderContext::GetUsableRingBytes` で数える（Game の視点では、編集用の視点の分を残した残りになる。直に数えると、区画を使い切り、Scene の窓の定数が溢れる）
- 道具の帯（8 の段の 8c-2c）: 帯の印は自作のアイコンの絵（`Engine::EditorIcons`。`EngineAssets/Editor/Icons/` の PNG を起動時に読む。読めない印は、Warn を 1 回出して、文字か図形で出す）。印にマウスを乗せると説明が出る。選んでいる印は地が明るい青。Game の窓の「再生のとき」の選びのほかは、どの値も保存しない（起動のたびに既定に戻る）
  - 一番上の帯: 真ん中に ▷ □ ‖ ▷| の印（この節の「再生と停止」）、右の端に配置の一覧（9l）
  - Scene の窓の左の帯: 手（Q）・移動（W）・回転（E）・拡大（R）。手の間はギズモを出さず、絵の上の左ドラッグで平行移動する（Alt + 左ドラッグは回り込みのまま）。起動は移動
  - Scene の窓の上の帯: ギズモを置く所（物の原点か、物の Mesh の中心。「ギズモ（Debug）」の節の「置く所」）、移動と回転の軸の向き（ワールドかローカル。X。拡大のときは押せない）、刻み（押すと小さな窓で、Ctrl の刻みの値を直す）
  - Scene の窓の下の帯: カメラ（押すと小さな窓で、編集用のカメラの操作の値と「ゲームのカメラへ合わせる」）、効果（ゲームのカメラのポストエフェクトと遮蔽（AO）を、この窓にも掛ける）、線（この窓にデバッグの線を出す。Game の窓の Gizmos とは別）、格子
  - 格子: Scene の窓にだけ、y = 0 の面に、1 m おきの暗い灰の線と 10 m おきの明るい灰の線を、注視点の近く（x と z を 10 m の倍数へ丸めた所）を中心に ±20 m 出す。x 軸（z = 0 の線）は赤み、z 軸（x = 0 の線）は青み。手前の不透明の物に隠れ（深度を見て描く。深度を書かない透明の物と粒は隠さず、その奥の線が上に出る）、ポストエフェクトも掛かる（`Engine::EditorLinePass`。遮蔽の後、ポストエフェクトの前に、編集用の視点にだけ描く。Game の窓と Release には出ない）
  - Game の窓の上の帯: Stats（絵の左上に、FPS（直近 60 フレームの平均）、`Frame` の CPU と GPU の時間（ms。「描画の時間」の `Frame` の行の平均）、描く要求の数（`RenderQueue` の不透明・透明・粒・2D の要求の数。本当の描く命令の数ではない）を重ねる。既定は出さない）、Gizmos（デバッグの線を Game の窓に出す。既定は出す）、音を消す（`AudioSystem::SetMuted`。主の声だけを 0 にし、主の音量の値と `settings.json` は変えない）、最大表示（Shift + Space と同じ）、帯も隠す、「再生のとき」の選び、「撮る大きさ」の選び（この節の「最大表示」と「撮る大きさ」）
  - 階層: 行の頭に、物の種類の印を出す（部品で決める。カメラ → 光 → 粒 → 音（`AudioSource`）→ UI（`UiImage` か `UiText`）→ 形（`MeshRenderer`）→ ふつうの物 の順に、先に当たった物）。止まっている物の印は、名前と同じく灰色
  - ログの窓: 上の帯の Info・Warn・Error の印と、その横の行の数（この節の「ログの窓」）
  - キー: Q / W / E / R と X は、ImGui の入力欄を使っておらず、Ctrl・Shift・Alt と右ボタンを押しておらず、ギズモのドラッグの間でないときに、停止と一時停止の間はどの窓が前でも、再生の間は Scene の窓が前のときだけ効く（再生の間の W などはゲームの物。選んだ物が無くても効く）
- F9（スクリーンショット）: Debug では Game の窓の中身（最後の的。「表示」で途中の的を出していれば、その絵）を撮る。ImGui の窓は入らず、大きさは Game の窓の中身の大きさか、「撮る大きさ」で決めた大きさ（「描画の確かめの道具」の節の「スクリーンショット」）
- ログの窓: Logger の行（Info・Warn・Error。Engine と Game のログに、ワーカーのスレッド、裏読みの働き手（8e）、デバッグレイヤーの文も入る）を出す。Logger が Debug だけ最後の 1,000 行を溜めているので（`Logger::CopyHistorySince`）、窓を作る前の起動の初めの行も出る（1,000 行を越えると古い行から消える）。上の帯の印（Info・Warn・Error。8c-2c）で重大度ごとに出すかを切り替え（印の横に、それぞれの行の数を出す。Warn と Error は 1 以上なら行の色）、「消す」で窓の行と数を消す（Logger の溜めとデバッガーの出力の窓は消えない）。Warn は黄、Error は赤。新しい行が来ると一番下へ送る（上へ巻き戻して読んでいる間は送らない）。デバッガーの出力の窓（`OutputDebugString`）にも今までどおり出る
  - 行のコピー（8c-1 の ⑥）: 行は選べる（クリック、Shift + クリックで範囲、Ctrl + クリックで足し外し、行からのドラッグで囲む、Ctrl + A で出している行の全部。行の無い所のクリックか、右クリックのメニューの「選択を外す」で外す）。Ctrl + C か右クリックのメニューの「選んだ行をコピー」で選んだ行を、上の帯か右クリックのメニューの「全部コピー」で出している行の全部を、クリップボードに入れる（重大度のチェックで隠した行は入れない。1 行ずつ、デバッガーの出力の窓と同じ「[Warn] 発生元: 文言」の形で、改行は LF。入れた後の 2 秒の間、上の帯に行の数が出る）。行の所にフォーカスがあって Ctrl を押している間は、キーをゲームに渡さない（Ctrl + C の C が DemoScene の跳ねる見本に、Ctrl + A の A がカメラの操作に届かないように）
- 再生と停止（8 の段の 8c-2b。`Engine::PlayModeToolbar` と `Engine::PlayModeState`）: 画面の一番上の帯の真ん中に、▷（再生）、□（停止）、‖（一時停止）、▷|（1 フレーム進める）が並ぶ。押せない印は暗く、今の状態の印（再生の間の ▷、一時停止の間の ‖）は押した色で出る。印の上にマウスを置くと、説明とショートカットが出る
  - 停止（編集）: 起動したときの状態。Scene と Component の時間で進む物（FixedUpdate、物理、Update、コルーチンの再開、LateUpdate）を呼ばず、OnStart と、生成と破棄の反映だけを行う（OnStart は停止の間にも 1 回呼ばれるので、場面は読み込んだ形で止まって見える）。音は全体を止める（止めている間に始めた音は、再生に入ると鳴り出す）。Game の `OnUpdate`（`IGame`。見本の GameMain の Esc、F9、F5）はいつも動くが、Scene と Component が読む操作（見本の DemoScene の F6、G、Backspace など）は、停止と一時停止の間は効かない
  - ▷（Ctrl + P）: 再生に入る。入ったフレームに、Game の窓を前に出す（Scene のタブが前でも。Game の窓の「再生のとき」の選びが既定の「前に出す」のとき。「最大表示」なら最大表示にし、「そのまま」なら何もしない。この節の「最大表示」）。▷ を押した時の Scene を、□ のために取っておく（まだ OnLoad を呼ばない新しい物）。一時停止の間の ▷ は、続きから再生する（Ctrl + Shift + P と同じ。一時停止の間の Ctrl + P は □ と同じで、作り直す）
  - □（Ctrl + P）: 停止に戻り、▷ を押した時の Scene を、コードから作り直す（`Scene::CreateFreshCopy`。Game の Scene が上書きする。見本の DemoScene・TitleScene・LoadingScene は `SceneFlow` から作り直す）。再生の間に動いた物とインスペクターで変えた値は、全部コードの初めの形に戻る（再生の間に別の Scene へ移っていても、▷ の時の Scene に戻る。裏読みの途中の切り替えの予約は捨てる）。`CreateFreshCopy` を上書きしていない Scene は、Warn を 1 回出して、作り直さずに止めるだけ（再生の間に頼んだ切り替えの予約は残り、停止の間でも裏読みが済めば入る）。前の再生で鳴らした使い切りの声（`PlayOneShot`）も止める（次の ▷ で続きが鳴らないように）
  - ‖（Ctrl + Shift + P）: 再生の間に一時停止し、もう一度押すと再開する。一時停止の間も、停止と同じく Scene と Component を進めず、音を止める（作り直さない）
  - ▷|（Ctrl + Alt + P）: 一時停止の間だけ押せる。次のフレームだけ、経過時間を固定ステップの 1 回分（`ApplicationSettings::m_fixedDeltaTime`。FixedUpdate が 1 回走る）にして、Scene と Component を 1 フレーム進める（`Time::RequestStep`。音は止めたまま）
  - ショートカットは、どの窓が前でも効く（Game の窓の絵の上でゲームがキーを読んでいる間も）。ImGui の入力欄を使っている間は効かない
  - ゲームの終わる頼み（`Application::RequestQuit`）: エディターは閉じない。再生の間（1 フレーム進めるのフレームも）に頼むと、そのフレームの終わりに再生を止めて編集に戻る（□ と同じ形。ログに Info を 1 行出す）。停止と一時停止の間の頼みは何もせず、次の再生にも残さない。エディターが閉じるのは、「ファイル > 終わる」、窓の ×、Alt + F4、回帰テストの終わり、描画を続けられないときだけ。□ と同じく、ゲームが変えた時間の倍率（`Time::SetTimeScale`）は戻さない。Release では、頼んだフレームの終わりに終わる
  - 起動の既定: 停止で始まる。環境変数 `FW12_PLAY_ON_START` を `1` にして起動すると、再生で始まる（手元の確かめの台本（LT12 の `app_log.py`）が入れる）。Release は帯も状態も無く、いつも再生
  - 時間: 「編集 > プロジェクトの設定」の「時間」の倍率の欄は、今までどおり Time の倍率を変える（0 にすると、再生の間でも経過時間が 0 になる）。倍率を掛けない時間（`Time::GetUnscaledDeltaTime`）は、停止と一時停止の間も進む（Scene の窓の編集用のカメラは、この時間で飛ぶ）
  - Component を書くとき: OnStart は停止の間にも呼ばれるので、OnStart では目と耳に出ない初期化だけをし、時間で進む物は Update かコルーチンで進める（停止の間は呼ばれないので、▷ を押してから動き出す）
- 簡易にしているところ: Scene の窓は 1 つだけで、ゲームのカメラの視錐台の線、Scene の窓のワイヤーフレーム（ほかの描き方は「表示」の一覧）、正射影と上・横からの視点、編集用のカメラのなめらかな移動と、位置の保存は無い（8c-2）。編集用の視点は、並べて記録せず、主のスレッドが順に記録する（Debug だけなので重さは許す）。Game の窓の縦横比だけを決める欄（解像度は「撮る大きさ」の 2 つだけ。描く解像度の倍率は 8d）、絵の拡大、どの窓を出しているかの保存（資産の窓は起動のたびに閉じている）は無い。最大表示: 最大表示の間はギズモと「ゲームのデバッグ」の窓が使えない（戻して使う）。「帯も隠す」と「撮る大きさ」は保存しない。Shift + Space は決め打ち（変える欄は無い。日本語入力が on の間に効くかは確かめていない）。Ctrl + P などの再生のショートカットの P は、ゲームにも届く（Space のように止めてはいない）。ログの窓の文字の検索、ファイルへの書き出し、同じ行をまとめる印は無い。ログの窓で Ctrl と同じフレームに押したキーは、ゲームにも届くことがある。再生と停止（8c-2b）: 停止の間にインスペクターで変えた値は、▷ でそのまま再生に持ち込まれ、□ で全部コードの初めの形に戻る（再生の間の変更を残す口と、Scene の保存は無い）。□ は Scene を丸ごと作り直す（OnLoad をもう一度呼ぶ。資産はキャッシュから受け取る）。▷| は 1 回で 1 フレームだけで、押し続けても続けて進まない。ショートカットは決め打ち（変える欄は無い）。道具の帯（8c-2c）: 格子は y = 0 の面だけで、間隔は 1 m の決め打ち（寄っても離れても変わらない）、注視点の近くの ±20 m の外は出ず、透明の物と粒に隠れない。帯の印の並びは変えられず、道具の値は保存しない。Stats の数は描く要求の数で、本当の描く命令の数ではない。音を消す印は主の声だけを 0 にする（バスごとには消せない）
- 倍率（8 の段の 8d）: Debug の ImGui の字と余白と道具の印は、窓のある画面の拡大率で広がる。配置を作ったときと違う倍率で起動すると、選んでいる配置を 1 回作り直す（「全画面と DPI」の節）

## D3D12 のデバッグレイヤー（Debug）

Debug 構成では、`GraphicsDevice::Initialize` が D3D12 のデバッグレイヤーを有効にし（GPU ベースの検証は、環境変数で頼んだときだけ。下の項目）、デバッグレイヤーの文を Logger に流す（`ENGINE_DEBUG_TOOLS`。FW12-DBG-001）。D3D11 の `D3D11_CREATE_DEVICE_DEBUG` より多くの誤り（バリアの漏れ、資源の状態、同期の抜け）を見つけるので、先生役にする。

- デバッグレイヤー: Windows の「グラフィックス ツール」（設定のオプション機能）が要る。無ければ Warn を出して、無しで動く
- Development 構成（エンジン化の E0 ③）: デバッグレイヤーは既定で入れない（速さのため。起動のログに `D3D12 debug layer is off` の Info が出る）。環境変数 `FW12_D3D12_DEBUG_LAYER` が `1` のときだけ入れる（`Source/Main.cpp`。`Directory.Build.props` が Debug だけに `ENGINE_D3D12_DEBUG_LAYER_BY_DEFAULT=1` を定義する）。入れないときは GPU ベースの検証も入らない。DRED はいつも入れる。D3D12 の誤りの確かめは Debug で行う
- GPU ベースの検証: バリアの漏れ、資源の状態の誤り、ディスクリプタの誤りを、GPU 側でシェーダーに検証を差し込んで見つける。重いので既定は切り、環境変数 `FW12_GPU_BASED_VALIDATION` が `1` のときだけ入れる（`Source/Main.cpp` が読む。8 の段の 8i の後の直し。2026-11-08）。入れると、パイプラインを初めて使うときに検証入りのシェーダーを作り、ドライバーがそれをコンパイルするので、RTX 4060 Laptop の Debug では描き始めるまで約 16 秒かかる（切ると約 2 秒。12 秒走らせて描けたフレームは、入れると 1、切ると約 600）。バリアの漏れなどには GPU ベースの検証にしか出ない物があるので、手元の確かめの道具（LT12 の `app_log.py`）は入れて回す（内蔵の Intel の GPU では、入れると 1〜2 fps しか出ないので切る）。手で入れるときは、コマンドプロンプトで `set FW12_GPU_BASED_VALIDATION=1` の後に exe を起動するか、Visual Studio のプロジェクトのプロパティの「デバッグ」の「環境」に `FW12_GPU_BASED_VALIDATION=1` と書く
- 最初のフレームの印: 最初のフレームを出したとき、`Presented the first frame <ms> ms after the process started.` の Info を 1 行出す（どの構成でも）。GPU ベースの検証を入れた Debug は、PSO を初めて使うときにドライバーが検証入りのシェーダーを作り直すので、最初のフレームが 30 秒近くかかることがある。手元の道具（LT12 の `app_log.py`）は、この行から閉じるまでの秒を数える
- 文の流し込み: `ID3D12InfoQueue1::RegisterMessageCallback` で受け、CORRUPTION と ERROR は `[Error]`、WARNING は `[Warn]` の行にする（形は `D3D12 ERROR #<ID> (category <番号>): <文>`。INFO と MESSAGE は出さない）。デバッガーの出力の窓には、デバッグレイヤー自身の文もそのまま出る。デバッガーが付いているときは、ERROR と CORRUPTION の所で止まる（`SetBreakOnSeverity`）
- DXGI の文（`DXGI ERROR: ... [ MISCELLANEOUS ERROR #80: ]` など）は、`ID3D12InfoQueue1` のコールバックには来ない。`DXGI_CREATE_FACTORY_DEBUG` のファクトリーがデバッガーの出力の窓に出すだけで、Logger には流れない（`IDXGIInfoQueue` は使っていない）
- DRED の記録は、本物の TDR（終わらないピクセルシェーダー）で確かめてある（2 の段）。落ちたコマンドリストの命令の列（`BeginEvent 'DemoMeshPass'` … `DrawIndexedInstanced <- not completed`）と、PIX のマーカーの名前が出る。GPU ベースの検証が on だと、名前に `(debug layer indirect)` が付き、検証が自分で出す写しのリスト（`D3D12 Debug Layer GBV Command List`）も並ぶ
- デバイスが落ちたとき（`Present`、`ResizeBuffers`、アロケーターやコマンドリストの `Reset` が `DXGI_ERROR_DEVICE_REMOVED` か `DXGI_ERROR_DEVICE_RESET` を返すか、`Resize` と `Finalize` の前の `GetDeviceRemovedReason` か、GPU を待った後（`WaitForGpu`）のフェンスの `UINT64_MAX` で分かる）: 理由を Error に出し、DRED（Device Removed Extended Data。コマンドリストごとに GPU がどの命令まで終えたか、マーカーの名前の文脈、ページフォールトの番地とその近くの資源）を `DRED:` で始まる Error の行で出す。その後は描かず、`Application::Run` が 1 を返して終わる。落ちたデバイスの資源は Release せずに捨てる（実行されない命令が参照する資源を Release すると、ランタイムの中で落ちることがある。プロセスが終わるので漏れてよい）
- 記録に誤りのあるフレーム（例: `CopyTextureRegion` の行の間隔が足りない）は、`EndFrame` の `Close` が `E_INVALIDARG` で失敗して出せない。閉じられなかったリストは次の `Reset` も失敗し続けるので、`EndFrame` は Error を 1 回出して描くのを止め（`GraphicsDevice::HasFrameRecordingFailed`）、`Application::Run` が「A frame could not be recorded. Quitting.」を出して 1 を返す（3 の段のレーン R の R-2。前は毎フレーム `#547 COMMAND_LIST_CLOSED` が出続けた）。デバッグレイヤーの直前の文を見て直す。読み込みのリスト（`ResourceUploader`）は、Close が失敗したらリストを作り直して、次の読み込みを通す
- 実行の確かめの誤り（例: PSO の形式と描く先の形式が合わない `#613`、表に置いた資源の状態が違う `#538`）は、記録には誤りが無いので `Close` は失敗せず、毎フレーム文が出たまま描き続ける
- 生き残りの報告: `GraphicsDevice::Finalize` の最後に `ID3D12DebugDevice::ReportLiveDeviceObjects` を呼ぶ。手放し忘れた物が `SetName` の名前（`BackBuffer0`、`DepthBuffer` など）でデバッガーの出力の窓に出る。デバイス自身の 1 行（`Live ID3D12Device ... Refcount: 2`）は必ず出る
- 確かめ方: フェンスの待ちを消す、バリアを消す、`ResizeBuffers` の前に参照を手放さない、閉じたリストに命令を出す、などをわざと行うと、どの文が出るかが分かる（本物の文は GameDevHub の `Knowledge/DirectX12/` の guide（`dx12-guide-device-queue-fence.md`、`dx12-guide-debug-layer.md`、`dx12-guide-root-signature.md`、`dx12-guide-pipeline-state.md`、`dx12-guide-upload-ring.md`、`dx12-guide-descriptor-heaps.md`、`dx12-guide-texture-upload.md`、`dx12-guide-readback.md`）にある）

## シェーダーの読み直し（Debug）

Debug と Development の構成（`ENGINE_DEBUG_TOOLS` の構成）で、アプリを止めずに、標準のシェーダー（`EngineAssets/Shaders/` の .hlsl と .hlsli）と Game のシェーダー（`Assets/Shaders/`。`AssetManager::LoadShader` で読んだ物。8h）の直しを見るための道具。デバッグ機能なので、`ENGINE_DEBUG_TOOLS` の中だけにある（Release には無く、Release の exe は `dxcompiler.dll` を読み込まない。Debug では、ImGui の DX12 のバックエンドが自分のシェーダーを `D3DCompile`（`D3DCOMPILER_47.dll`）で作る。Hub の project-rules.md の FW12-DBG-001）。シェーダーは DXC の SM 6.6 の DXIL なので、コンパイルは `IDxcCompiler3`、リフレクションは `IDxcUtils::CreateReflection`（口は `ID3D12ShaderReflection`）で行う（FW12-GPU-007。D3DReflect は DXIL を読めない）。`dxcompiler.dll` と `dxil.dll`（DXIL の署名に要る）は、ビルドが Windows SDK から Debug の出力に写す。

- 使い方: リポジトリの `EngineAssets/Shaders/` の .hlsl か .hlsli を直して保存し、アプリの窓で F5 を押す（メニューの帯の「資産 > シェーダーを読み直す」と、プロジェクトの窓で .hlsl か .hlsli を選んだときの「シェーダーを読み直す（F5）」（8c-3）でも同じ）。Draw の後に、表（RenderSystem.cpp の `kStandardShaders`）が使う .hlsl（今は 33 本。スキンの版の LitSkinnedVS、OutlineSkinnedVS、ShadowSkinnedVS と、レイの影の版の LitRtShadowPS、ToonRtShadowPS と、メッシュシェーダーの版の OutlineMS、OutlineSkinnedMS（`ms_6_6`。7b）と、7c-2 の遮蔽の AmbientOcclusionApplyPS を含む。レイの影のスキンの計算シェーダー SkinPositionsCS と、7c-2 の遮蔽のライブラリ AmbientOcclusionLib と計算シェーダー AmbientOcclusionBlurCS と、9e1c の空から作る環境の光の計算シェーダー EnvironmentPrefilterCS と EnvironmentHarmonicsCS は表に無いので読み直さない（ビルドし直す）。レーンが表に行を足すと増える）を 1 本 1 回ずつコンパイルし直し、次のフレームから新しいシェーダーで描く（`Application::RequestShaderReload` → `RenderSystem::ReloadShaders`）。Game のシェーダーは、`LoadShader` で読んだ物（AssetManager が Finalize まで持つ）を、リポジトリの `Assets/Shaders/` の元の .hlsl から一緒に読み直す（Engine の標準の .hlsl（`LitVS.hlsl` など）を組んでいる物は、Engine の物と同じ 1 本として 1 回だけコンパイルする。DemoScene では、見本の `DissolvePS.hlsl` と `DissolveRtShadowPS.hlsl` の 2 本が足されて 35 本。Game の .hlsl の include は、自分のフォルダ → `EngineAssets/Shaders` の順に探す（ビルドの規則と同じ並び））
- 全部か無しか: 全部をコンパイルでき、C++ と食い違わないときだけ、全部を一度に入れ替える（Engine の物と Game の物を合わせて 1 つ。Game の .hlsl の誤りでも、Engine の直しも入らない）。1 本でも失敗したら、全部前のシェーダーのまま動く。誤りの行（`<パス>(行,列): error: …`）はログの Error と、見出しの中に出る（include の中の誤りにもフォルダが付く。同じ行は 1 回だけ）。警告だけなら入れ替え、Warn に出す
- D3D12 の形（PSO の作り直し）: シェーダーのバイトコードは PSO に焼かれているので、`Shader` の中身を替えただけでは絵は変わらない。読み直しは、行ごとに `Shader::LoadFromBytecode`（スキンの版のある行は `LoadSkinnedVariantFromBytecode`、レイの影の版のある行は `LoadRayTracedShadowVariantFromBytecode` も）で中身を差し替えて版を進め（FW11 の `Shader::Swap` は使わない。版まで入れ替わると古い PSO の鍵と重なる）、その Shader の PSO を表から外して遅延解放の列へ渡し（`PipelineStateCache::Invalidate`。GPU がまだ古い PSO で描いているかもしれないため、即座には Release しない）、起動時の表の PSO を作り直す（ほかの鍵は次の Draw で作る）。GameDevHub の `Knowledge/DirectX12/dx12-guide-upload-ring.md` の「PSO の作り直しと遅延解放」
- 旗: その構成のビルドの DXC と同じで、ビルドの .cso と同じ命令になる（Debug は `-HV 2021 -Od -Zi -Qembed_debug`、Development は `-HV 2021 -O3`。`Directory.Build.props` が Debug だけに定義する `ENGINE_SHADER_DEBUG_BUILD` で選ぶ）
- 止まる時間: 全部をコンパイルするので止まる（DXC の 26 本で約 0.5〜0.8 秒（7a の時点。1 回目 0.80 秒、2 回目 0.48 秒。7c-1 からは 28 本、7b からは 30 本で約 0.6〜1.0 秒（1 回目 0.98 秒、2 回目 0.63 秒）、7c-2 からは 31 本、9aa からは 33 本（測っていない））。FXC の頃は 26 本で約 1.3〜1.6 秒（3 の段の R-3 の時点）。ほかのビルドと並んだ PC の Debug（GPU 検証 on）で測った値。FW11 の 25 本では 1〜2 秒。次のフレームの経過時間は、Time の上限の 0.1 秒で切れる）
- 直せない変更（C++ の側も変える直し。断って、「ビルドし直して、アプリを起動し直す」と出す）: 起動したときの .cso が使っていなかった cbuffer やテクスチャ、サンプラーを使い始める、cbuffer の大きさや変数の位置と型を変える（変数を足す、名前を変える、uint を float にする、`#pragma pack_matrix` で行列の向きを変える、cbuffer の配列の大きさに使う `SHADOW_MAX_CASCADES`、`SKIN_MAX_BONES`、`SKIN_ROWS_PER_BONE` を変える）、資源の番号と種類を変える（比べるサンプラーとふつうのサンプラー、テクスチャの要素の型）、VS の入力を変える、PS の出す先を変える（`SV_TARGET` の番号と成分の数、`SV_DEPTH` を足す）。入口の名前を `main` から変えると、コンパイルの誤りで断る。比べる相手は、起動したときに読んだ .cso の形（Game のシェーダーは `LoadShader` で読んだときの .cso の形。使わなくなった cbuffer と資源は許すので、色を定数にする、影を切るといった直しは通る）
- VS と PS のつなぎ: VS の出力と PS の入力は、表の行ごとに（スキンの版の VS も）、PS の入力が VS の出力に収まるかを確かめる（シェーダーの中だけで決まるので、`VS_OUT` と `PS_IN` に同じ要素を足す直しは通る。合わない直しは「つなぎが合わない」で断る）。メッシュシェーダーの版（OutlineMS、OutlineSkinnedMS。7b）も、PS とのつなぎを同じ形で確かめる（メッシュシェーダーに入力アセンブラーの入力は無いので、形の確かめは cbuffer と資源だけ）
- 見つけられない変更（入れ替えるが、絵がおかしくなる）: C++ と値をそろえた `static const` のうち、cbuffer の形に出ない物（`SHADOW_ATLAS_SIZE`、`SHADOW_ATLAS_TILES_PER_ROW`、`SPHERE_MODE_MULTIPLY`、`EMISSION_MASK_BASE_COLOR_ALPHA` など）、描く頂点の数と並び方、Game のシェーダーが `g_custom` をどう読むか（意味は Game が決める）。新しい .hlsl は、表に無く `LoadShader` でもまだ読んでいないので読み直さない（ビルドし直す）
- ビルドし直したら、アプリを起動し直す（読み直しが比べる相手は、起動したときに読んだ .cso の形なので）
- 読み直した物は、アプリを閉じると消える（`Build/` の .cso は変わらない。次の起動では、ビルドの .cso を読む）
- 元のフォルダ: 実行ファイルのフォルダ（`Build/<Platform>/<Configuration>/`）から 3 段上の `EngineAssets/Shaders`（Main.cpp の `ApplicationSettings::m_engineShaderSourceDirectory`）。Game のシェーダーは、同じく 3 段上の `Assets` の `Shaders`（`ApplicationSettings::m_projectAssetSourceDirectory`。資産の窓のテクスチャの読み直しと同じフォルダ。`AssetManager::GetAssetReloadRoot`）。exe を `Build/` の外に写すと見つからない（F5 を押したときに Error）
- ImGui が文字の欄を使っている間は、キーがゲームに届かないので、F5 も効かない（窓のボタンは使える。F9 と同じ）
- Game のシェーダー（8h）: 読み直した Game のシェーダーは、アプリを閉じるまで残る（AssetManager が Finalize まで持つので、Scene を切り替えて `LoadShader` で読み直しても、読み直した中身のまま）。まだ `LoadShader` していない .hlsl は読み直さない。`ApplicationSettings::m_projectAssetSourceDirectory` が空なら、Game のシェーダーを持っている間は読み直しを断る（元の .hlsl は実行ファイルの隣に写さないので、理由の文を出して、Engine の物も前のまま）。置き方と読み方は「Game のシェーダー（Assets/Shaders）」の節
- 計算シェーダー（9e4）: Game の計算シェーダー（`AssetManager::LoadComputeShader` で読んだ物）と Engine のパスの計算シェーダー（`RenderSystem::LoadEngineComputeShader` で読んだ物）も、元の .hlsl を `cs_6_6` でコンパイルし直し、起動したときの .cso の形（cbuffer の大きさと変数、資源、`[numthreads]`）と比べてから、ほかのシェーダーと一緒に全部か無しかで入れ替える（`ComputeShader` の中身を差し替えて版を進め、古い計算の PSO を遅延解放の列へ渡す。次の `PipelineStateCache::FindOrCreateCompute` が新しい版で作る）。`[numthreads]` を変える直しは、C++ が渡す群の数と合わなくなるので断る（ビルドし直す）。まだ読んでいない計算シェーダーは読み直さない

## 資産の窓（Debug）

Debug 構成で、`AssetManager` が読んだ資産（テクスチャ、Mesh、モーション、音、Game のシェーダー（8h））のキャッシュを並べて見る窓（`Engine::AssetDebugPanel`。`Engine/DebugTools/AssetDebugPanel.h`）。Scene を切り替えても解放されない資産、何度も読み直している資産、MMD のモデルのテクスチャを確かめるのに使う。デバッグ機能なので、`ENGINE_DEBUG_TOOLS` の中だけにある（Release には無く、絵も変わらない。Hub の project-rules.md の FW12-DBG-001）。

- 出し方: メニューの帯の「窓 > 資産の窓」を押す（起動したときは出さない。窓の × でも閉じる。保存しない）。既定の配置では、下にログの窓とタブで並ぶ（8c-1。「Debug の画面」の節。動かした位置と大きさは imgui.ini に残る）
- 一番上: 種類ごとの「使われている数 / キャッシュの数」と、テクスチャの推定のメモリ（幅 × 高さ × 4。ミップがあれば 4/3 倍）と音のメモリ。パスの絞り込みの欄（英字の大文字と小文字は区別しない）と、「解放済みも出す」
- 表（種類ごとの見出しを開く）
  - パス: `Assets` からの相対パス（Game が `LoadTexture` などに書く形。glTF の埋め込みの画像は「モデルのパス#images/番号」で、`LoadTexture` に書く名前ではない。8f）。右クリックの「パスをコピー」で、クリップボードに入る
  - 持ち主: その資産を持っている物の数（`shared_ptr` の数。テクスチャは Material、ParticleEmitter、UiImage、Mesh は MeshRenderer、モーションは Animator、音は AudioSource と鳴っている声など）。0 は解放済み（灰色。「解放済みも出す」のときだけ出す）。Scene を切り替えた後も 0 にならない物は、どこかが持ち続けている
  - 読んだ回数: ファイルから読んだ回数。解放されてから同じパスを読み直すと増える（使われている間に読んでも、同じ物を返すので増えない）。Scene を切り替えるたびに増える物は、毎回読み直している
  - 中身: テクスチャは幅 × 高さとミップの段の数と推定のメモリ、Mesh はファイルの形式、頂点・三角形・サブメッシュの数、骨と人型の骨の数、モーフと VRM の表情の数、物理の有無、揺れものの数、VRM の題名・作者・ライセンス、モーションはファイルの形式、長さ（秒とフレーム）、キーの数、骨とモーフと人型のトラックの数、元のキーの刻み、音は長さ・チャンネル・周波数・バイト数、Game のシェーダーは版（F5 の読み直しで進む）と、スキンの版とレイの影の版を持つか。シェーダーのパスの欄は `Shaders/<VS の名前>+<PS の名前>`（読んだ .hlsl の組の名前）、持ち主の数には Finalize まで持つ AssetManager の 1 つを含む（0 にならない）
- テクスチャ: 行の左に 32 px の縮小（縦横の比は保つ）を出し、載せると 256 px で出す。「読み直す」を押すと、そのフレームの描画の後に、リポジトリの `Assets/` の同じパスのファイルから、同じテクスチャの中身を作り直す（`ApplicationSettings::m_projectAssetSourceDirectory`。Main.cpp で、実行ファイルの 3 段上の `Assets` にしている。ボタンに載せると、読むフォルダが出る）。その Material と MeshRenderer は、次のフレームから新しい絵で描く。大きさが変わってもよい。読めなければ（ファイルが無い、壊れている）ログに Error を出して前の絵のまま
  - 読み直した絵は、そのテクスチャが使われている間だけ残る。解放された後に（Scene の切り替えなど）`LoadTexture` で読むと、実行ファイルの隣の `Assets/`（ビルドのときに写した物）の絵に戻る。アプリを閉じても消える。ビルドすると写る
  - `LoadModel` が、読んだときのテクスチャの透ける画素で決めた Material のアルファの使い方（`AlphaMode::Blend`）は、読み直しても変わらない（透ける画素の有る無しを変えたら、ビルドしてから起動し直す。試すだけなら、インスペクターの MeshRenderer の「アルファの使い方」で直せる）
  - glTF の埋め込みの画像（8f）の行の「読み直す」は押せない（読み直すファイルが無い。ボタンに載せると、わけが出る。`AssetCacheEntry::m_isEmbedded`。8c-3）
- 音: 「鳴らす」で、その音を効果音のバスで鳴らす（試しの声は 1 つで、ほかの音を鳴らすと前の試しは止まる）。鳴っている間は「止める」になる。鳴っている間は、その音の持ち主が 1 つ増えて見える。音の機器が無いときと、Debug の停止と一時停止の間（8c-2b。音の全体を止めている）は押せない（止まり始めたときに鳴っていた試しも止める）
- 裏読み（8e）: パスの絞り込みの下の「読み込みを遅くする（1 件ごと、ms）」（0〜1000。既定 0。保存しない）で、裏読みの働き手が 1 件ごとに、仕事の前に取り消しの印を見ながら待つ（手元の資産は小さいので、見本の流れの LoadingScene のバーが進む様子と、読み込み中の Backspace と Esc の取り消しを見るため）。隣の「裏読み（待つ / 届いた）」は、結果を待っている仕事の数と、届いて GPU の段を待っている結果の数（「裏の読み込みとシーンの切り替え」の節）
- 窓が持つ物: 縮小を描いたテクスチャは、ImGui がそのフレームの描画の命令に記録し、GPU がその後に読むので、そのフレームの描画の後まで持つ（手放した後は、GPU が使い終わるまで遅延解放が持つ。次のフレームの Scene の切り替えより前に手放すので、窓を開いても資産の寿命と読んだ回数は変わらない。持ち主の数は、窓が持つ分を数えない）
- 縮小の絵の渡し方（FW12）: テクスチャの SRV の枡の GPU のハンドル（`Texture::GetSrvGpuPointer`）を、そのまま ImGui の `ImTextureID` にする。枡は描くときと同じシェーダーから見えるヒープの物なので、縮小のために枡を増やさない。描画の後に手放したテクスチャが壊れても、資源と枡は遅延解放で、GPU が読み終わるまで残る。「読み直す」は、新しい枡を借りて中身を作り直し、前の枡は GPU が使い終わってから返す（まだ GPU が読んでいるかもしれない枡を書き換えない）
- 簡易にしているところ: Mesh の絵と、モーションの試しの再生は無い（Scene に置いて見る）。標準のシェーダーと Engine の資産、キャッシュに無い Material（`LoadModel` が呼ぶたびに作る）、計算シェーダー（`LoadComputeShader`。9e4）は出さない。フォント（`LoadFont`）と字のアトラスのページも出さない（テクスチャの推定のメモリにも入らない）。ファイルの変化を見て自動で読み直すことはしない（「読み直す」を押す）。数百の項目までを想定し、行を間引いて出す仕組みは使わない。ディスクのファイルの一覧と、まだ読んでいない資産を試しに読む操作は、プロジェクトの窓にある（8c-3。「プロジェクトの窓（Debug）」の節）

## プロジェクトの窓（Debug）

Debug 構成で、プロジェクトのファイル（リポジトリの `Source/` と `Assets/` と `EngineAssets/`、利用者のフォルダ）をフォルダの木で見て、選んだファイルの詳細を見て、ダブルクリックで開く窓（`Engine::ProjectPanel`。`Engine/DebugTools/ProjectPanel.h`。8 の段の 8c-3 と、9 の段のレーン J）。資産を足したときに、ビルドで写ったか、ゲームが読んでいるか、`Load*` に書くパスは何かを確かめるのに使う。デバッグ機能なので、`ENGINE_DEBUG_TOOLS` の中だけにある（Release には無い。FW12-DBG-001）。

- 出し方: 起動のときから出す。既定の配置では、下にログの窓とタブで並ぶ（前はログ。「Debug の画面」の節）。窓の × で閉じ、メニューの帯の「窓 > プロジェクトの窓」で出し直す（出しているかは保存しない）
- 上の段: 名前の絞り込み（英字の大文字と小文字は区別しない。当たったファイルの先祖のフォルダを開いて見せる）と「更新」。フォルダを調べるのは、窓が初めて見えたときと「更新」を押したときだけ（ファイルの見張りはしない。足したり消したり直したりしたら「更新」を押す）。項目が 20,000 個か深さ 16 段を越えたら、そこで止めて注意を出す
- 木: 根は `Source`（リポジトリの `Source/`。C++ のコード。`Source/ThirdParty/` も出る。写しは無い。レーン J）、`Assets`（リポジトリの `Assets/`）、`EngineAssets`（リポジトリの `EngineAssets/`）、`UserData`（利用者のフォルダ。「セーブとロード」の節）と、「場面（C++ のクラス）」。フォルダが先で、その中は名前の順（英字の大文字と小文字は区別しない）。読み込んである資産（シェーダーの元を除く）の行に ●、リンクのフォルダ（シンボリックリンクとジャンクション）に → を付ける（輪を避けて、中には入らない）。場面の定義のファイル（`Source` の、場面の項目の定義のパスと拡張子だけが違う物。`DemoScene.h` と `DemoScene.cpp`）に「（場面）」を付ける。木と詳細の境目は、ドラッグして動かせる
- 元と写し: 木は元（リポジトリ。人が直す所）を出す。ゲームが読むのは、ビルドが実行ファイルの隣に写した物（写し）なので、詳細の「写し」に、ある・無い（ビルドすると写る）・写さない種類（`.md` と `.hlsli`。`.hlsl` は `.cso` にして置く）・元の方が新しい（ビルドすると写る）を出す。リポジトリは、実行ファイルのフォルダ（`Build/x64/<構成>/`）の 3 段上と見る（exe を外へ写して走らせると、根に「見つからない」が出る）
- 詳細: パス（根の名前から）、種類（拡張子で決める。テクスチャ、形（Mesh）、モーション、音、シェーダーの元、文字、コード（`.cpp` `.h` `.hpp` `.inl` `.ixx`）、その他）、大きさ（フォルダは中のファイルの数と合計）、更新日時、写し、キャッシュ（`Assets` のファイルだけ。読んでいない・解放済み・読んである。持ち主の数と読んだ回数、テクスチャは縮小の絵、ほかは中身の数。「資産の窓（Debug）」の節と同じ。シェーダーの元（`.hlsl` と `.hlsli`）は、VS と PS の組で読み、キャッシュの名前が組の名前なので照らし合わせず、資産の窓の「シェーダー」の表を見るように出す）。根を選ぶと、見ているフォルダの絶対パスを出す。`Assets/Private/` の下の物には、そのパスをコミットするコードと文書に書かない注意を出す（FW12-AST-001。「資産（Assets）」の節）
- 開く（9 の段のレーン J。Unity のプロジェクトの窓の形）: 選ぶだけで詳細が変わり、ダブルクリックで開く。詳細の題名の下に、ダブルクリックで何が起きるかを出す
  - ダブルクリック: コード・シェーダーの元・文字（`.cpp` `.h` `.hpp` `.inl` `.ixx` `.hlsl` `.hlsli` `.md` `.json` `.txt` `.mtl`。セーブの予備の `.bak` `.broken` も）は既定のエディター。テクスチャ・音・形・モーション（`.png` などと `.wav` `.mp3` など、`.obj` `.pmx` `.gltf` `.glb` `.fbx` `.vrm` `.vmd` `.vrma`）は Windows の既定のアプリ（関連付けが無い `.pmx` などは「アプリを選ぶ」の窓）。フォルダは開閉。ほかの種類（`.cso`、`.bin`、実行できるファイルなど）は何もしない（Windows のアプリで実行できる物を起こさない）
  - エディター: 一番新しい Visual Studio（vswhere。`devenv.exe /Edit` なので、同じ版の Visual Studio が開いていれば、その窓で開く）、Visual Studio Code（`%LOCALAPPDATA%\Programs\Microsoft VS Code\Code.exe` か `%ProgramFiles%\Microsoft VS Code\Code.exe`）、メモ帳。探すのは初めて要ったときの 1 回だけ（vswhere を走らせるので、少し止まることがある）。新しく入れたエディターは、アプリを起動し直すと出る。起こすのは `CreateProcessW` で、引数はこちらで引用し、cmd.exe と PowerShell は通さない（`Engine/DebugTools/ExternalEditor.h`）。起こせなければ Warn
  - 右クリック（木の行と、詳細の題名）: 開く（既定のエディター）、エディターで開く（見つけた物を全部）、既定のエディターにする（自動と、見つけた物）、Windows のアプリで開く、シェーダーを読み直す、この場面に切り替える（場面の定義のファイル）、エクスプローラーで場所を開く、パスをコピー、絶対パスをコピー。選ぶと、その行が選ばれる
    - 右クリックの「エクスプローラーで場所を開く」: エクスプローラーで、入っているフォルダ（フォルダを選んでいれば、そのフォルダ）を開く
    - 右クリックの「パスをコピー」: 根からの相対パス（/ 区切り。`Assets` の物は `LoadTexture` などに書く形。`.hlsl` だけは `ShaderDesc` に書く形で、Game の物は `Assets/Shaders` からの相対パス（頭の `Shaders/` を外す）、Engine の物は `EngineAssets/Shaders/<名前>`）。「絶対パスをコピー」は、そのままの絶対パス
  - 既定のエディター: `settings.json` の `debug.codeEditor`（`auto`（既定）、`visualstudio:<大きい版>`（例 `visualstudio:18`）、`vscode`、`notepad`）。右クリックの「既定のエディターにする」で替えると、終わるときに書く（「セーブとロード」の節）。見つからない名前は Warn を 1 回出して自動の物を使う
- 操作（詳細の下に、選んだ物に合う物だけが並ぶ）
  - この場面に切り替える: 場面の定義のファイル（レーン J。下の「場面（C++ のクラス）」と同じく切り替える）
  - 読み直す: 読み込んであるテクスチャ（資産の窓の「読み直す」と同じ。リポジトリの `Assets/` から、描画の後に読み直す）
  - シェーダーを読み直す（F5）: `.hlsl` と `.hlsli`（F5 と同じく、使っているシェーダーを全部、元から読み直す。1 本だけは読み直せない。「シェーダーの読み直し（Debug）」の節）
  - 試しに読む: `Assets` のまだ読んでいない（か解放済みの）テクスチャ、形のファイル（`.obj`・`.pmx`・`.gltf`・`.glb`・`.fbx`・`.vrm`。材質が使うテクスチャも読む。アニメだけの `.fbx` は形として読めないので「読めなかった」になる）、モーション（`.vmd`・`.vrma`）、音を、ゲームと同じ裏読みの口（`AssetManager::RequestPreload`。「裏の読み込みとシーンの切り替え」の節）で写しから読む。読めた物の中身はキャッシュの行に出る（ログに Info「`Preloaded 1 assets ...`」）。読めなければ「読めなかった」を出す（Error の行はログの窓）。窓が持つのは選んでいる 1 件だけで、別の物を選ぶ・「手放す」・窓を閉じると手放す（ほかに使われていなければ、次のフレームで解放される）。場面には置かず、Material も作らない。写しが無い物は押せない
  - 場面に置く（9 の段の 9m7）: `Assets` の形のファイル（`.obj`・`.pmx`・`.gltf`・`.glb`・`.fbx`・`.vrm`）を、形と材質ごと読んで（`LoadModel`。シェーダーはボタンの右の選び（自動、MToon（`.vrm` のときだけ）、Toon、PBR、Lit）で決める。「自動」は `.pmx` が Toon、`.vrm` が MToon、ほかは PBR。VRM の MToon の値は、MToon のほか Toon と PBR にも写る（「モデル（VRM 0.x）」の節の材質））、今の場面の原点に 1 つの物として置き、階層で選ぶ（`Engine::PlaceModelInScene`。`Engine/DebugTools/ScenePlacement.h`）。物の名前はファイルの名前で、MeshRenderer が付く。骨の表のある形（PMX、スキンのある FBX、9m2 からはスキン・モーフ・アニメのある glTF）には Animator も付き、骨の表・モーフの表・物理の表・揺れものの表が渡る。置いた後は、ギズモ（W / E / R）で動かせる。資産を足したときに、コードを書かずに見た目を確かめるための口で、場面の配置としては保存しない（停止（□）で場面を作り直すと消える）。写しが無い物と、場面が無い間と、場面の切り替えの予約を待っている間は押せない（置いた物が切り替えで消えるため）。アニメだけの `.fbx`（形の無い物）は置けない（Error。「選んだ物に付ける」で使う）。`Assets/Private/` の物を置いて「コードとしてコピー」すると、行にそのパスが出るので、貼る前に消す（FW12-AST-001）
  - 選んだ物に付ける（9m7）: `Assets` の、モーションとして読めるファイル（`.vmd`、`.fbx`、`.gltf`、`.glb`、`.vrma`。`.fbx`・`.gltf`・`.glb` は「場面に置く」と両方が並ぶ）を読んで（`LoadMotion`）、階層で選んでいる物の Animator に付け、ループで再生する（`Engine::AttachMotionToObject`）。骨の表を渡してある Animator を持つ物を選んでいる間だけ押せる（名前の無い物も付けられる。ボタンの説明に、付ける物の名前が出る。場面の切り替えの予約を待っている間は押せない）。形だけの `.fbx`（アニメの無い物）は付けられない（Error）。停止の間は動かないので、▷ で再生して見る。骨に当たらなかったトラックなどの Warn は、ログの窓に出る
  - 鳴らす・止める: 読み込んである音（資産の窓と同じく、効果音のバスで 1 つだけ。別の物を選ぶと止まる。停止と一時停止の間は鳴らない）
- 文字の下見: `.hlsl` `.hlsli` `.md` `.mtl` `.json` `.txt` `.gltf` `.obj` `.bak` `.broken` とコード（`.cpp` `.h` `.hpp` `.inl` `.ixx`。レーン J）を選ぶと、中身を読むだけの欄に出す（選んでコピーできる）。先頭の 256 KB まで。BOM と CR は除き、UTF-8 でなければ cp932 として読む（そう出す）。0 のバイトがあれば、文字のファイルでないと出す。読むのは、選んだときと「更新」のときだけ
- 場面（C++ のクラス）: 場面はファイルではなく C++ のクラス（`Source/Game/Scenes/`）で、場面の配置をファイルに書き出す形はまだ無い。Game が `ProjectPanel::AddSceneItem` で並べた物が出る（今は見本の流れの TitleScene・LoadingScene・DemoScene。`GameMain::OnInitialize`）。ダブルクリックするか、選んで「この場面に切り替える」を押すと、次のフレームの頭で切り替わる（`SceneManager::Request`。前の切り替えの予約が残っている間は押せない）。右クリックで、定義のファイルをエディターで開ける（レーン J）。停止の間に、今の場面をインスペクターの欄・ギズモ・「場面に置く」「選んだ物に付ける」で変えていたら、変えた物が消える（場面はファイルに保存できない）ことを知らせる確かめの窓を出し、「切り替える」（Enter）か「やめる」（Esc）を選ぶ（再生と一時停止の間は聞かない。□ でどのみち ▷ の時の場面に戻るため。Game のコードからの切り替えでは聞かない）。停止の間に押すと、読んで OnStart まで進めて止まる（▷ で動き出す）。再生の間に押しても、□ を押すと ▷ の時の場面に戻る（「Debug の画面」の節の「再生と停止」）。今の場面の印は出さない
- 利用者のフォルダ: `settings.json`、`demo_save.json`（と、その `.bak` と `.broken`）、ログのファイル `log.txt` と `log.old.txt`（9e4b）が出て、文字の下見で中身が読める（`SaveStore` は人が読める形で書く）。窓は書き換えない。ダブルクリックでエディターで開いて直せるが、`settings.json` は終わるときに今の値で書き直されるので、直すのはアプリを閉じてから
- 簡易にしているところ: ファイルを作る・名前を変える・消す・動かす・書き換えることはしない（実行中に `Assets/` と実行ファイルの隣に書かない。FW12-SAV-002）。ファイルの見張り（変わったら自動で調べ直す）は無い。木の行に種類の絵（アイコン）は付けない。ドラッグして場面に置く操作と、場面の配置のファイルは無い（ボタンの「場面に置く」で置いた物は、位置も付けたモーションも保存されない）。「場面に置く」のシェーダーと置く位置は選べない。1 本だけのシェーダーの読み直しは無い。シェーダーの元のファイルと、読んであるシェーダー（VS と PS の組）は照らし合わせない。場面を変えた印は「変えたか」だけで、何を変えたかは持たない（元の値に戻しても、ギズモを掴んで動かさずに離しても、選べる欄で今と同じ値を選んでも立つ）。場面の保存（「保存して切り替える」）は無い（エンジン化の計画で決める）。エディターで行に飛んで開く口（`TryOpenInCodeEditor` の行の引数）はあるが、ログの窓の行から開く形はまだ無い

## コルーチン

順に起きる処理（待ってから動く、数フレームかけて動かす、演出の流れ）を、状態の変数を持たずに書くための仕組み（`Engine/Scene/Coroutine.h`。C++20 の `co_await`）。コルーチンは、始めた Component が持つ。

```cpp
#include "Engine/Scene/Component.h" // Engine/Scene/Coroutine.h も入る

class Lamp final : public Engine::Component {
private:
    void OnStart() override { m_blink = StartCoroutine(Blink()); }

    Engine::Coroutine Blink() {
        for (;;) {
            co_await Engine::WaitForSeconds(2.0f); // 時間の倍率を掛けた 2 秒（倍率 0 の間は進まない）
            SetLit(false);
            co_await Engine::WaitForFrames(3); // 動いている 3 フレーム
            SetLit(true);
        }
    }

    Engine::CoroutineHandle m_blink; // StopCoroutine(m_blink) で止める
};
```

- 書き方: Component のメンバ関数を、`Engine::Coroutine` を返す関数にし、中で待ちの物を `co_await` する。`StartCoroutine` で始め、返る `Engine::CoroutineHandle` で止める（`StopCoroutine`）。`StopAllCoroutines`、`HasCoroutine`（終わっておらず止めてもいないか）もある。どれも Component の protected の関数で、自分のコルーチンだけを始めて止める
- 待ちの物（`co_await` できる物）
  - `WaitForSeconds(秒)`: 時間の倍率を掛けた時間で待つ。`WaitForSecondsRealtime(秒)`: 倍率を掛けない時間で待つ（ポーズの中の UI など。倍率を掛けない経過時間の合計で待つので、実時間の時計ではない。1 フレームの経過時間は 0.1 秒までなので、処理落ちやブレークポイントの後は遅れる）
  - `WaitForFrames(数)`: Component が動いているフレームを数える（1 で次のフレーム）
  - `WaitUntil(条件)`: 条件が true になるまで。`WaitWhile(条件)`: 条件が true の間。条件は、co_await の時と毎フレーム 1 回ずつ見る（状態を変えないラムダにする）
  - `WaitForNextFrame()`: 次のフレームまで待ち、そのフレームの経過時間（倍率を掛けた秒）を返す（`elapsed += co_await Engine::WaitForNextFrame();`）。`WaitForNextFrameRealtime()` は倍率を掛けない秒
  - 子のコルーチン: `co_await Recover();`（その場で始め、終わるまで待つ。子が終わったフレームに、親がそのまま続く）。子の枠の持ち主は `co_await` の式に移るので、変数に入れておいた `Engine::Coroutine` を `co_await std::move(x)` すると、x は空になる
  - 待つ条件が初めから満たされていれば止まらない（0 秒、0 フレーム、true の条件）。待ちの物を自分で作るときは `Engine::CoroutineWait` を継ぐ
- 動く時: `StartCoroutine` の中で、最初の `co_await` まで動く（Component が無効の間も、OnStart の前も。OnAwake で始めると、最初の区間は OnAwake の中で動くので、ほかの Component を探すのは OnStart からにする）。続きは、OnStart が済んだ後の毎フレーム、全部の Update の後、LateUpdate の前に動く。待ち始めたフレームには動かない（次のフレームから。`IGame::OnUpdate` で始めた物も同じ。OnLoad で始めた物は、最初のフレームから）。1 つのコルーチンは、1 フレームに 1 回だけ再開する
- 止まる時: Component か GameObject が動いていない間（`SetEnabled(false)`、`SetActive(false)`、親が無効）は進まず、待つ時間も数も進まない（コルーチンの中で自分を無効にすると、同じ Component の残りのコルーチンも、そのフレームから進まない）。動き始めると続きから動く（消したいときは、OnDisable で `StopAllCoroutines` を呼ぶ）。コルーチンの中から止めると、次の `co_await` で必ず止まる（すぐ満たされる待ちと子の `co_await` でも止まり、その後へは進まない。子の中で止めたときは、子が終わっても親へ戻らない）
- 破棄: Component を取り除くとき、GameObject を破棄するとき、Scene を下ろすときに、その Component の OnDestroy の前に、その Component のコルーチンを全部壊す（ほかの Component の OnDestroy より後になることがある。OnDestroy の中で始めても動かない。Warn を 1 行出す）。Scene を下ろす途中（OnDestroy の中）で作った GameObject は OnDestroy を呼ばずに破棄されるが、そのコルーチンも、メモリを放す前に壊す
- 時間: 経過時間は、毎フレームの再開の段が渡す（待ちの物は Time を読まない）。時間の倍率は、IGame の側（GameMain など）から `Engine::Time::SetTimeScale` で変える（Component からは Time を呼ばない。FW12-ARC-005）。Debug 構成では、「編集 > プロジェクトの設定」の「時間」で倍率を変えられる（保存しない）。Debug 構成の停止と一時停止の間（8c-2b）は、再開の段を呼ばないので進まない
- 動作確認の DemoScene: C キーで、奥の左のマーカーが、上がる → 止まる（倍率あり）→ 1 回転する → 止まる（倍率なし）→ 下りて弾む、の順に動く（`Source/Game/Components/HopSequence.cpp`。動きの 3 つは、子のコルーチンとして待つ Tween。「Tween」の節）。動いている途中で C を押すと、初めから動き直す
- 気を付けること
  - 引数は値で受ける（参照で受けると、待つ間に呼び手の値が消える）
  - 待つ前に取ったほかの物の参照とポインタを、待った後に使わない（待つ間に破棄されることがある）。ほかの物は `Engine::GameObjectHandle` で覚え、使うたびに `Resolve` する
  - キャプチャのあるラムダをコルーチンにしない（ラムダの物が先に消える）。メンバ関数か、値の引数を受ける関数にする
  - 始める物と `co_await` する子は、自分のメンバ関数か、値の引数だけを受ける関数にする。ほかの Component のメンバ関数のコルーチンは、その Component が先に消えると壊れたメモリを読む（ほかの Component の処理を待つときは、その Component の public の関数を呼んで中で始めてもらい、`Engine::GameObjectHandle` と `WaitUntil` で待つ）
  - 待ちの物は、`co_await` の式の中で毎回作る（終わった待ちの物を取っておいて `co_await` し直しても待たないので、それだけのループは止まらずに固まる）
  - 作っただけで `StartCoroutine` に渡さない `Engine::Coroutine` は、動かずに壊れる（捨てるとコンパイラーが警告する）
  - `WaitForFrames(0)` だけを回すループは、止まらずに固まる（0 は待たない）
  - 始めるたびに、コルーチンの枠を 1 つ new する。毎フレーム始めるような使い方はしない
  - 中で投げた例外は、Update の中で投げたのと同じく呼び手（`StartCoroutine` か毎フレームの再開）へ抜ける。子の中で投げた例外は、親の `try` / `catch` では受けられない。Visual Studio のステップ実行では、`co_await` の所で再開の段に戻って見える
- 簡易にしているところ: 固定ステップに合わせて待つ物と、フレームの最後まで待つ物は無い。コルーチンを持てるのは Component だけ（Scene と Game のサービスは持てない。Scene が Component の仕事の終わりを待つときは、毎フレームの `OnUpdate` で見る。見本は、ScreenFade の `IsFading` を見る `Engine::SceneTransition`。8e）。インスペクターにコルーチンは出ない

## Tween

値を時間で動かす仕組み（`Engine/Scene/Tween.h`）。Tween はコルーチンの関数（`Engine::Coroutine` を返す）なので、`co_await` で終わるまで待つか、`StartCoroutine` で並べて動かす。曲線は `Engine/Utility/Math/Ease.h` の `Engine::Ease`。

```cpp
#include "Engine/Scene/Tween.h"

// 終わるまで待つ（子のコルーチン）。apply は、曲線を通した 0〜1 の値を受ける
co_await Engine::Tween(0.25f, Engine::Ease::OutQuad, [this](float t) { SetHeight(kHopHeight * t); });

// 2 つの値の間を補間して渡す（float、Vector2〜4、Quaternion は Slerp）
co_await Engine::TweenValue(GetTransform().GetLocalPosition(), target, 0.5f, Engine::Ease::InOutCubic,
    [this](const Engine::Vector3& position) { GetTransform().SetLocalPosition(position); });

// 並べて動かす（待たない）。値 1 つに鍵を 1 つ持ち、前の Tween を止めてから始める
RestartCoroutine(m_fadeTween, Engine::TweenValue(1.0f, 0.0f, 0.3f, Engine::Ease::OutSine, [this](float alpha) { SetAlpha(alpha); }));

// ポーズの中の UI は、倍率を掛けない時間で動かす
co_await Engine::TweenRealtime(0.2f, Engine::Ease::OutBack, [this](float t) { SetScale(t); });
```

- 関数: `Tween(秒, 曲線, apply)` は曲線を通した 0〜1 の値を、`TweenValue(from, to, 秒, 曲線, apply)` は from と to の間を補間した値を、apply に渡す。`TweenRealtime`、`TweenValueRealtime` は時間の倍率を掛けない時間で進む（倍率 0 の間も進む）
- 渡す時: 始めたその場（最初の区間）で 0（`TweenValue` は from そのもの）を 1 回渡し、その後は毎フレームの再開の段（Update の後）で渡す。倍率 0 の間も、同じ値を毎フレーム渡す。経過が長さに届いたフレームに 1（`TweenValue` は to そのもの）を渡して終わる。長さが 0 以下なら、その場で 1 を 1 回渡して終わる（NaN と ±inf はアサートで止め、Release では 0 として扱う）
- 曲線（`Engine::Ease`）: `Linear` と、`Quad`、`Cubic`、`Quart`、`Quint`、`Sine`、`Expo`、`Circ`、`Elastic`、`Back`、`Bounce` の 10 の族の `In`（始めがゆっくり）、`Out`（終わりがゆっくり）、`InOut`（両方がゆっくり）。名前は `InQuad`、`OutQuad`、`InOutQuad` の形。`Engine::EvaluateEase(曲線, t)` で、Tween の外でも使える。式は Robert Penner の Easing Equations。Back のはみ出しの量と Elastic の周期と振幅は、Penner の既定に固定している
- 補間: float は `Engine::Math::Lerp`、Vector2〜4 は `Engine::Lerp`、Quaternion は `Engine::Slerp`。色（Vector4）は、ガンマのまま（画面と同じ値で）成分ごとに混ぜる
- 書き合わないようにする: 同じ値を 2 つの Tween が動かすと、毎フレーム交互に書く。値 1 つに `Engine::CoroutineHandle` を 1 つ持ち、`RestartCoroutine(鍵, Tween)` で始める（鍵の物を止めてから始め、鍵を新しい物にする。Tween でないコルーチンにも使える）
- 止める・動いていない間: コルーチンと同じ（止めると、その時の値で止まる。Component か GameObject が動いていない間は進まない）
- 動作確認の DemoScene: C キーの `HopSequence`（上がるのが OutQuad、回るのが InOutCubic、下りるのが OutBounce。C を押すたびに `RestartCoroutine` で前の流れを止めて始め直す）
- 気を付けること
  - apply が `this` を捕まえるのは、自分の Component のメンバを書くときだけにする。ほかの物を書くときは `Engine::GameObjectHandle` を捕まえ、apply の中で毎回 `Resolve` する（解決できなければ何もしない）
  - apply は局所の変数を参照で捕まえない（`[&]` にしない。並べて動かすと、呼んだ関数を抜けた後も動く）
  - Back と Elastic の値は、途中で 0〜1 の外にはみ出す（`TweenValue` では from と to の外に出る。大きさや透明度に使うときは、負になってよいかを考える）
  - `TweenValue` は、曲線の値がちょうど 1 になったフレームでは、最後のフレームでなくても to そのものを渡す（終わりがゆっくりの曲線（InOut の族と Out の族の多く）は、float の丸めで最後より少し前から 1 になる。OutElastic と OutBack は、途中で 1 をちょうど通るフレームがある）。Quaternion の内積が負の組では、そのフレームで符号が反対の四元数から to に変わる（回転としては同じ）
  - 長さ 0 以下の Tween は待たない。それだけを回すループ（長さを 0 にした往復など）は、止まらずに固まる（`WaitForFrames(0)` だけを回すループと同じ）。apply の中から同じ形の Tween を始め直す形は、始めるたびに呼び出しが入れ子になり、スタックがあふれて落ちる
  - Tween 1 つごとに、コルーチンの枠を 1 つ new する。毎フレーム始めるような使い方はしない
- 簡易にしているところ: Back と Elastic の量を変える口、Transform などの決まった先に書く Tween、曲線をインスペクターで試す窓は無い

## Component の欄の表（リフレクション。エンジン化の E1）

Component の値を、型ごとの「欄の表」に並べておき、インスペクター、コードとしてコピー、ファイルへの保存と読み込み（エンジン化の E2 から）を、その 1 つの表から作る仕組み。コードは `Source/Engine/Scene/Reflection/`（Release にもある）と、インスペクターの `FieldInspector` とコードとしてコピーの `FieldCode`（`Source/Engine/DebugTools/`。Debug と Development だけ）。

- 型の登録: Component の .cpp に `ENGINE_REGISTER_COMPONENT(型, "分類");` を 1 行書くと、型の名前（`ComponentTypeId::GetName()`。例: `"Engine::MeshRenderer"`、`"Spinner"`）で引ける（`TypeRegistry::FindComponent`）。名前から足す口は `TypeRegistry::AddComponentByName(GameObject&, 名前)`（`AddComponent<T>()` と同じく、追加待ちに入れて OnAwake を呼ぶ。名前が登録されていなければ Error を出して nullptr）。分類はエディターの「Component を足す」の一覧の束ね（Rendering、Physics、Audio、Camera、Effects、UI、Animation、Game）。登録する型には既定のコンストラクタが要る。匿名の名前空間の型は登録できない。起動のログに、登録した型の数が出る（DemoScene の FW12 で 25）
- 欄の表: 型に public の `static void Describe(Engine::TypeBuilder<型>& t);` を書き、欄を並べる（private か protected の Describe は登録から見えず、知らせずに空の表になる）。並べた順が、読み込んで入れる順（セッターの順の縛り（例: Animator の骨の表 → モーフ）は並びで守る）

  ```cpp
  void Spinner::Describe(Engine::TypeBuilder<Spinner>& t) {
      ENGINE_PROPERTY(t, "axis", GetAxis, SetAxis).Label("軸", "Axis").Speed(0.01f);
      ENGINE_PROPERTY(t, "speed", GetSpeed, SetSpeed).Label("速さ（度/秒）", "Speed (deg/s)").Angle(1.0f);
  }
  ENGINE_REGISTER_COMPONENT(Spinner, "Game");
  ```

  - セッターのある値は `ENGINE_PROPERTY(t, 名前, ゲッター, セッター)`（セッターの名前をコードとしてコピーに使う）。2 つ組のセッター（`SetClipPlanes(near, far)` など）とメンバに無い値は、ラムダの `t.Property(名前, 読み, 書き)` と `.Code("SetClipPlanes({nearZ}, {farZ})")`。セッターの無い値だけ `t.Field(名前, &型::m_x)`（後の手当ては `.OnChanged(...)`）
  - 値の型: bool、32 ビットまでの整数、float、Vector2〜4、Quaternion、enum class（ファイルには項目の名前で書く。`EnumItem` の名前は C++ の列挙子の名前にそろえる。コードとしてコピーが `<型>::<名前>` と書くため）、`std::string`、`std::wstring`、public の `Describe(StructBuilder<S>&)` を持つ構造体、`std::optional`、`std::vector`（Optional と配列の入れ子は static_assert で止まる。入れ子にするときは構造体で包む）。資産（Mesh、Material、テクスチャ、音、モーション）と物（`GameObjectHandle`）の参照は、E2 で足す（今は `OnDebugGui` に残す）
  - 印: `Label`（日本語と英語）、`Tooltip`、`Speed`、`Range`（受け付ける範囲。セッターが受け付ける範囲と同じにし、読み込みと `TrySetValue` が範囲の外をセッターの前に断る。Optional と配列は中身に当てる）、`Min` / `MinExclusive` / `Max` / `MaxExclusive`（片側だけの受け付ける範囲と、端を含まない範囲。例: 質量は `MinExclusive(0.0)`）、`DragRange` / `DragRangeDegrees`（インスペクターのドラッグだけの柔らかい範囲。読み込みは見ないので、コードでこの外に置いた値も保存して読み直せる。エンジン化の E2 ⓪）、`Angle`（ラジアンで持ち、度で出す）、`Color`（Vector4 はアルファも同じ欄）、`ColorRgb`（Vector4 でアルファを出さず、今の値のまま保つ）、`Enum`（`EnumItem`）、`ReadOnly`（出すが直さず、保存しない）、`InspectorReadOnly`（インスペクターでは直さないが、保存し、読み込みでは入れる）、`NotSaved`（その瞬間の値と押したときの動き）、`FormerName`（前の名前を読む）、`Code`、`NoCode`（コピーに書かない）、`VisibleIf`（出す条件。出ない欄はコードとしてコピーに書かない。保存はする）、`OnChanged`、`BeginGroup` / `EndGroup`（見出し）
- インスペクター: OnStart の後の Component に、表の欄を先に、型の `OnDebugGui`（表に無い物: 読むだけの文、資産の欄、数の変わる一覧、時刻と再生、エディターだけの値）を後に出す。登録していない型には「欄の表なし。保存できない」と出る
- ファイルの形: `WriteComponentFields` / `ReadComponentFields`（`Reflection/FieldJson.h`）で、表の欄を JSON のオブジェクトに書く・読む。値は C++ の値のまま（角度はラジアン、色は見た目の色、Vector3 は 3 つの数の配列）、列挙は名前。読むときは表の並びの順に入れ、知らない欄・型の違い・範囲の外は Warn にして飛ばす。Transform（位置・回転・大きさ）と GameObject（名前・有効）の表もある（`Reflection/EngineFields.h`）。Scene のファイルに保存するのは E2
- コードとしてコピーの束: `TryBuildComponentDebugCode(Component&, DebugCode&)`（`Engine/DebugTools/FieldCode.h`。Debug と Development だけ）が、表の行を先に、型の `BuildDebugCode` の残りを後に並べた束を作る（インスペクターのコピーと同じ束）
- 登録していない Component の型も、今までどおり `AddComponent<T>` で使える（名前から足せず、E2 で保存できないだけ）

## Scene のファイル（エンジン化の E2）
- 物の ID（E2 ①）: GameObject は、保存と参照に使う 64 ビットの ID（`ObjectId`。`GameObject::GetId()`）を持つ。`Scene::CreateObject` が乱数で付け（コードで作った物にも付く）、Scene の中で重ならない。`Scene::FindById` で引く（生成待ちの物と、区切りの前の破棄の予約の物も引ける）。ファイルには 16 桁の 16 進の文字で書く（`FormatObjectId` / `ParseObjectId`。JSON の数は double なので 64 ビットが入らない）。`GameObjectHandle` は読み込むたびに変わるので保存しない
- 書く・読む（E2 ①）: `WriteSceneJson(const Scene&)` / `ReadSceneJson(Scene&, const JsonValue&, SceneReadReport&)`（`Engine/Scene/Serialization/SceneFile.h`。どの構成にもある）。包みは `{ "format": "fw12_scene", "version": 1, "data": { "settings": ..., "objects": [...] } }`（設定とセーブの包みと同じ形）。物は親が先の順（根は作った順、子は付けた順）で、ID、名前、有効、親の ID、Transform（位置、回転（四元数）、大きさ）、Component の列（付けた順。型の名前（`ComponentTypeId::GetName()`）、有効、欄の表の値）を持つ。設定は UI の基準の解像度と合わせ方
- 読む順: ① 全部の物を作り、ID と名前と有効と親と Transform を入れる → ② 物ごとに Component を名前から足し（その場で OnAwake）、有効を入れる → ③ 全部の Component の欄を入れる。欄の値は OnAwake の後に入る（コードで `AddComponent<T>()` の後にセッターを呼ぶのと同じ順）ので、OnAwake でファイルの値に頼らない（OnStart で使う）
- 読めない物: 形式の名前の違い、新しすぎる版、包みの形の違いは Error で、物を作らない。重なった ID（新しい ID にする）、ファイルに無い親（根に置く）、知らない欄などは Warn にして、ほかを読む
- 登録の無い型: ファイルの Component の型が登録されていなければ、ファイルの JSON をそのまま持つ `MissingComponent`（何もしない。インスペクターに「型 <名前> が見つからない」と出す）にして Warn を出す。保存し直すと、元の JSON を書き戻す（Game の型の名前を変えても、データが消えない）。コードで付けた登録の無い型の Component は書かず、まとめて Warn を 1 つ出す
- 書かない物: 生成待ちの物（フレームの区切りの後に書く）、破棄の予約が済んだ物とその子孫、タグ
- 資産と物の参照（E2 ②）: 欄の値の型が資産の `std::shared_ptr`（Texture・Mesh・MotionClip・SoundClip・Shader・Font・Material。const も可）なら欄の種類 Asset、`GameObjectHandle` なら Object になり、Scene のファイルには参照の文字で書く。Texture・Mesh・Motion・Sound は Assets からの相対パス（/ 区切り。データの絵で読んだテクスチャは後ろに `?data`）、基本形は `builtin:cube` など、フォントは `{ "family": "Meiryo", "weight": "Bold" }`、シェーダーは `{ "standard": "Lit" }`（Lit・Toon・Unlit・Pbr）か ShaderDesc の形（`vs`、`ps`、`skinnedVs`、`rayTracedPs`、`displayColor`、`pbr`）、物は指す物の ID。読むときは AssetManager から読む（Load* と同じキャッシュ）。物は同じファイルの中の物を指す（ファイルに無い ID は Warn にして無し）
- 書けない資産: AssetManager が読んだ物でない資産（コードで作った Mesh やテクスチャ）は null と書き、どの物・型・欄かを並べた Warn を 1 つ出す（`SceneWriteReport::m_unwrittenAssets`）。glTF の埋め込みの画像は `<モデル>#images/<番号>` で書き、モデルの材質の表から読み直す。Animator のモデルは、骨の表の持ち主の Mesh を AssetManager から逆に引いて書く
- Material（E2 ③）: Material の値は欄の表（`GetMaterialFields()`。`Engine/Scene/Reflection/MaterialFields.h`）で書く。シェーダー、基本色、テクスチャ 7 つ、描き方、トゥーンとスフィア、輪郭線、発光、反射とリム、PBR、光を当てない印、`custom0`〜`custom3`。範囲の外の値は読むときに Warn で既定のままにする。置き場所は 2 つ:
  - Scene の中の Material: `LoadModel` とコードで作った Material は、Scene のファイルの `"materials"` に `{ "id": "#m1", "fields": {...} }` の形で並び、欄は `"#m1"` で指す。同じ Material は同じ番号なので、共有は読み直しても共有のまま。無い番号は Warn で無しにする
  - Material の資産: `Assets/Materials/<名前>.material.json`（`{ "format": "fw12_material", "version": 1, "data": {...} }`）を `AssetManager::LoadMaterial(path)` で読む（使われている間は同じパスで同じ物。欄には相対パスで書く）。JSON の書き読みは `WriteMaterialAssetJson` / `ReadMaterialAssetJson`（`Engine/Scene/Serialization/MaterialFile.h`）。ファイルに保存する操作は E2 ⑤
  - Material を指す欄: MeshRenderer の `materials`（サブメッシュの番号の順）、TriggerIndicator と HeatGridSample の `material`。インスペクターでは、欄の下の「Material の値」に Material の欄の表が出て、直すと同じ Material を持つ物すべてに出る。シェーダーを替えても同じ Material のまま（`Material::SetShader`）
- データの Scene（E2 ④）: `DataScene`（`Engine/Scene/DataScene.h`）は、読んだ Scene のファイルの JSON を持ち、`OnLoad` で物を作る Scene。`RequestSceneFile(sceneManager, assetManager, "Scenes/<名前>.scene.json")` は、Game の資産のフォルダ（実行ファイルの隣の Assets）からファイルを読み、ファイルの資産を裏で読んでから切り替わる予約をする（読めなければ Error で予約しない）。C++ の Scene の `OnLoad` からは `LoadSceneFile(*this, path)` でファイルの物を作り、コードで足せる（同期で読む）。読めない・形の違うファイルは Error で、空の Scene になる。Debug の ▷ □ では、▷ のフレームの今の物を書いた JSON の写しを □ で作り直す（停止の間に直した値は残り、再生の間に直した値は消える）。プロジェクトの窓の「場面」の一覧に `Assets/Scenes/` の .scene.json が並び、「この場面に切り替える」で開く。見本は `Assets/Scenes/DataSample.scene.json`
- 保存（E2 ⑤。Debug と Development）: メニューのファイルに、新しい Scene（Ctrl+N。カメラと平行光源だけの名前の無い場面）・開く（Ctrl+O。プロジェクトの窓を前に出して `Assets/Scenes` を見せる）・保存（Ctrl+S）・名前を付けて保存（Ctrl+Shift+S）・最近の Scene（5 つ。settings.json の `debug.recentScenes`）。保存できるのは停止の間だけ。データの Scene はそのパスに書き、名前の無い場面と C++ の場面は名前を付けて保存になる（C++ の場面は Scene のファイルに書き出し、書いた物を開き直す。書けなかった物は Warn の一覧）。名前は小さい窓で名前だけを打つ（英数字と `_` `-`。`Assets/Scenes/<名前>.scene.json`。同じ名前は上書きを確かめる）。書く先はソースの Assets（正本）と実行ファイルの隣の写しの両方（`AssetFileStore`。原子的に書き、`.bak` は作らない。ソースの Assets が無い走らせ方では保存の項目は押せない）
  - Material の資産: 保存のときに、生きている Material の資産のうち、ファイルの中身と違う物も書く（普通の保存は、場面を書いてから Material を書く）。同じ名前の Material を今ほかの物が使っているときは、「Material を資産として保存」はその名前に書かない（名前の窓の「保存する」が押せない）。Scene の中の Material の欄（`"#m<番号>"`）の右クリック「Material を資産として保存」で、`Assets/Materials/<名前>.material.json` に書き、以後そのパスで指す
  - 保存していない変更: インスペクターの欄、ギズモ、場面に置く、選んだ物に付けるで印が立ち、保存で下りる（停止の間だけ数える）。印があると、Scene と Game の窓の題名とメニューの帯の右の場面の名前に `*` が付き、場面の切り替え（プロジェクトの窓、新しい Scene、最近の Scene）と終わるとき（×、Alt+F4、ファイル > 終わる）に、保存して行う／保存しないで行う／やめるを確かめる（保存して行うは、名前のあるデータの Scene のときだけ。終わるときに Material だけが変わっていれば、C++ の場面でも押せ、Material だけを書く）
  - Material の保存していない変更（E2 の R7）: 終わるときは、場面の印が無くても、生きている Material の資産のうち、書く JSON がファイルと違う物を確かめ、窓に名前を出す（C++ の場面でも）。再生の間は、▷ のときにファイルと違った物だけを数える（再生中に変わった値は □ で戻る）。部品が読み込みで値を書く Material では、編集していなくても確かめが出ることがある（起きるかは試していない）。場面を切り替えるときも、場面が使う Material の保存していない編集を確かめ、「保存しない」を、編集を一覧に残す・一緒に捨てるの 2 つから選ぶ。一覧に残した編集と戻せない Material は、終わると失われると窓に出る
  - 保存して終わる（E2 の R6）: 戻せない Material があれば何も書かずに選ぶ窓へ案内し、無ければ Material、最後に場面の順に書いて、全部書けたときだけ終わる。書けない物があれば残りを書かずに止め、書けた物・書けない物・まだの物を小窓に出す（先に書けた物は元に戻さない）。再生の間の確かめの「保存して終わる」は、再生を止めて場面と Material を戻した後に同じ順で書く（編集が残る写しの無い場面では押せない）。普通の保存の順番は変えていない
  - インスペクターで Material の資産を直す（Material の資産をインスペクターで直す M1〜M4）: プロジェクトの窓で Game の資産の `.material.json` を左クリックすると、インスペクターがその Material を出す（後に選んだ方を出す。階層の選びはやめ、階層の行か Scene の窓で物を選ぶと物に戻る。場面を切り替えても出したまま）。頭に名前（保存していない変更があれば後ろに *）、パス、「保存」のボタン、今の場面の中で使っている物の数を出し、下に場面の物の「Material の値」と同じ欄を出す。直すと同じ資産を使う全部の物に出る（場面を変えた印は立てない）。テクスチャの欄には、プロジェクトの窓から引っ張って置ける。出している間は Material を持つので、閉じる時と場面の切り替えの確かめ、▷ □ の戻しがそのまま効く。「保存」（停止の間で、変えた時だけ押せる）は、その Material だけを書く（`SceneFileCommands::SaveMaterialAsset`。ファイルと同じなら書かない。戻せない Material は書かず、小窓を出す）。Ctrl+S とファイルのメニューの「保存」は、出している Material を先に書き、続けて場面を保存する。C++ の場面と名前の無い場面では、Material だけを書いて終わる（「名前を付けて保存」の窓を出さない）。* は、書く JSON とファイルを比べて出す（0.5 秒ごとと、直し終えた時と保存の後。CR の違いは同じと見る）。再生の間も直せ、頭に「再生中に直した値は □ で戻る」を出す（□ で ▷ の時の値に戻る）。□ で戻せなかった Material は、頭に「□ で戻せなかった。値を選ぶまで保存できない」と「Material の確かめを開く」のボタンを出す。資産の Material の値を直し終えると（インスペクターに出した資産の欄、場面の物の Material の欄の下の「Material の値」、引っ張って置いた時）、「Material の値を変える（<名前>）」の 1 つの命令になり、Ctrl+Z・Ctrl+Y で戻る・やり直せる（`MaterialEditRecorder`。Material はパスで指し、元に戻しても選んでいる物は替えない。物の欄の木で直した時は、物の命令とまとめる。Scene の中の Material は元に戻せない）。プロジェクトの窓の木では、保存していない Material の資産の行の名前の後ろに * を出す（閉じる時の確かめと同じ物。1 秒ごとと、ファイルを書いた後と、直し終えた後に見直す）。「ファイルから読み直す」（停止の間で、戻せない Material でない時に押せる）は、外（メモ帳など）で書き替えたファイルの値をその Material に入れ直す（ファイルの見張りはしない。保存していない値があれば先に確かめる。読んだ全部を Material にできた時だけ入れ、ファイルが無い・形が違う時は何も変えない。「Material を読み直す（<名前>）」の命令になり、元に戻せる。`SceneFileCommands::ReloadMaterialAsset`）
  - ▷ □ の Material（E2 の R1〜R5）: ▷ のときの Material の資産の編集の値を覚え、□ で戻す（部品が描く間だけ書く値は、覚えも戻しもしない）。□ の後に残した保存していない編集は、物が消えても「ファイル > Material の確かめ」の窓に残り、使う・捨てるを選べる。戻せなかった物（再生中に同じ Material を保存した、再生の間に外でファイルが変わった・消えた・壊れた、など）は同じ窓の上に並び、値（再生の前・再生中に保存した値・今・ファイル）を選ぶまで、それを使う場面を保存できない（保存すると小窓が出る）。再生の間に外でファイルが変わったとき、▷ の前に編集が無ければ外のファイルの値を使う。消えたファイルは、値を選んで保存したときだけ作り直す。□ の後・保存の前に外で変わった物は見ない
  - プロジェクトの窓: `Assets/Scenes` の .scene.json のダブルクリックで場面を切り替える（右クリックの「エディターで開く」は残る）。Assets の行の右クリックか、木の何も無い所の右クリックの「作る → Scene」で、名前を打って新しい Scene のファイルを作って開く（作ったファイルは木で選ばれる。木の何も無い所の右クリックは Assets の根の操作で、「更新」と「エクスプローラーで開く（Assets）」も並ぶ。作った物の名前の C2）。同じ「作る → Material」は、名前を打って `Assets/Materials/<名前>.material.json` に既定の Material（標準の Pbr、白、金属 0、粗さ 0.5）を作り、木で選んでインスペクターに出す（停止の間だけ。同じ名前の Material があれば作らない。作った物の名前の C3）。同じ「作る → C++ の Component」は、名前（英大文字で始まる型の名前）を打って、`Source/Game/Components/<名前>.cpp` に Component の雛形（`OnStart`・`Update` の空の中身、空の `Describe`、`ENGINE_REGISTER_COMPONENT(<名前>, "Game")`。宣言・中身・登録を .cpp 1 つに書く。小窓の「.h と .cpp に分ける」で .h も作る）を書き、`Game.vcxproj` と `.filters` の Components の並びに名前の順で足し、既定のエディターで .cpp を開く。ビルドは自動でしない（ビルドし直すと「Component を足す」の一覧に出る）。同じ名前のファイル・プロジェクトの項目・登録した型があれば作らない。書く場所と分類は `Main.cpp` が `ApplicationSettings` に置く（作った物の名前の C4。`ComponentFileCommands`）
- プレハブ（E2 ⑥）: `Assets/Prefabs/<名前>.prefab.json`（`fw12_prefab`。物の木 1 つ。形は Scene のファイルと同じで、根の親は null。プレハブの中の Material は `"materials"`）。読んだプレハブは `PrefabLibrary`（`EngineServices::GetPrefabs()`）が覚える
  - 置く: Game のコードから `GetScene().Instantiate("Prefabs/Rock.prefab.json", parent)`（置いた根を返す。読めなければ Error で nullptr）。根に `PrefabInstance`（プレハブのパスと、中の物の元の ID の表）が付く。同じプレハブを置いた物どうしで、プレハブの中の Material を共有する。子の ID は、置いた物の ID とプレハブの中の ID から決まる（読み直しても同じ）
  - Scene のファイルの中: 置いた物は `{ "id", "prefab": <パス>, "name", "active", "parent", "transform", "overrides": [...] }` の形で書く。差分は欄 1 つが単位（`{ "object": <プレハブの中の ID>, "component": "Engine::LightComponent#0", "field": "intensity", "value": 7 }`。子の名前と有効は `"GameObject"`、Transform は `"Transform"`）。保存のときにプレハブの値と比べて作る。差分の中でプレハブの Material を指すときは `"#p<番号>"`。置いた物に足した Component と子は、最初の版では書かない。プレハブの中の置いた物（入れ子）は展開して書き、Warn を 1 つ出す
  - エディター: 階層の行の右クリック「プレハブとして保存」で、物の木をプレハブに書いて置いた物に替える。プロジェクトの窓の .prefab.json を Scene の窓（見ている先の地面）か階層（根）へ引っ張って置く。ダブルクリックでプレハブの編集の場面（見るためのカメラと光を足す。保存はプレハブの木だけ）を開き、Ctrl+S でプレハブに書き、メニューの帯の「Scene に戻る」で開く前の場面に戻る（置いた物は新しいプレハブから作り直し、差分は残る）。インスペクターでは、プレハブの値と違う欄の色が変わり、右クリック「プレハブの値に戻す」で戻せる
- 見本（E2 ④⑦）: `Assets/Scenes/DataSample.scene.json`（資産を使わない小さい場面。手で書いた）と `Assets/Scenes/DataDemo.scene.json`（C++ の DemoScene を書き出して小さくした場面。積む箱 3 つが Material を共有し、回る箱、カメラと空、UI のボタンが板を出し入れする（物の参照）、石のプレハブ `Assets/Prefabs/Rock.prefab.json` を 3 つ置き、1 つは影を落とさない差分を持つ）。Rock は基本形の球を平たくし、地形の岩の絵の PBR の Material を付けたプレハブ。DemoScene は残す（絵の基準）
- 裏読み: `CollectSceneAssetRequests(json)` が、Scene のファイルの資産の欄から `RequestPreload` に渡す頼みの列を作る
- 基本形: `AssetManager::LoadMesh("builtin:cube")`（`sphere`、`capsule`、`cylinder`、`plane`、`torus` も。`LoadBuiltinMesh("cube")` と同じ。決まった大きさ（1 辺 1 の箱、直径 1 の球、半径 0.5・高さ 2 のカプセルと円柱、1 辺 1 の板、0.5 と 0.2 の輪）で 1 つ作り、Finalize まで持つ。大きさは Transform で変える）
- 欄の読み書きの口: 資産と物の欄は、読み書きのときに参照の口（`IFieldReferenceResolver`。Scene の口は `SceneFieldReferences`）を引数で渡す（`WriteComponentFields(component, &references)` など）。口を渡さないと、書くと null、読むと null だけを入れられる。インスペクターの資産と物の欄は、参照の文字（物は名前）を出し、プロジェクトの窓の資産の行と階層の行を引っ張って置ける（値は次のフレームの頭で入る。元に戻すは「エディターの操作（エンジン化の E3）」の節）。コードとしてコピーは、参照のある資産を `Load*` の式にする

## エディターの操作（エンジン化の E3）

Debug と Development の構成で、階層・インスペクター・Scene の窓から、場面の物を作る・消す・直す操作と、その元に戻す。コードは `Source/Engine/DebugTools/`（`EditorCommands`、`SceneEditOperations`、`EditorObjectState`）。

- 元に戻す・やり直す: Ctrl+Z / Ctrl+Y（Ctrl+Shift+Z も）と、メニューの「編集 > 元に戻す（<操作の名前>）・やり直す」。文字の欄を打っている間と、欄やギズモを引っ張っている間の外なら、どの窓が前でも効く。覚えるのは 100 個まで（古い物から捨てる）。場面を切り替えたときと、▷・□ のときに空になる（保存では空にならない）。元に戻しても、保存していない変更の印（`*`）は立つ
- 元に戻せる操作:
  - 物: 作る、消す、複製、名前を変える、写して貼る、親と並びを替える、プレハブを外す、プロジェクトの窓からプレハブと形を置く
  - 値: インスペクターの欄（1 つの欄を打ち終えた・引っ張り終えたときに 1 つ）、有効の印、ギズモで動かす・回す・大きさを変える、資産と物の欄に引っ張って置く
  - Component: 足す、外す、上へ・下へ
- 作る: 階層の空いた所の右クリック、行の右クリック「作る（子）」、メニューの「GameObject」から。空の物、基本形（立方体・球・円柱・平面・カプセル）、光（平行光・点光源・スポット）、カメラ。根に作る物は Scene の窓の視点の注目点に置く。作った物を選ぶ
- 階層の行の右クリック: 作る（子）、複製（Ctrl+D）、名前を変える（F2。行の中で打ち、Enter か欄の外を押すと決まり、Esc でやめる）、消す（Delete）、プレハブとして保存、プレハブを外す（プレハブを置いた根だけ）。名前はインスペクターの上の欄でも変えられる
- キー: Delete・Ctrl+D・F2・Ctrl+C・Ctrl+V は、階層・インスペクター・Scene の窓が前のときだけ効く（Game の窓で遊んでいる間に、うっかり消さない）
- 消す: 物と子孫を消す。ほかの物の欄（物の欄、Optional と配列の物の欄）が消した物を指していたら、元に戻すときにその欄も戻す。物は同じ ID で作り直すので、Scene のファイルと物の参照はずれない。元に戻すと、消す前の並び（子は親の中、根は根の並びの中）の同じ位置に戻る（プレハブを外す・親を替えるの元に戻すも同じ）
- 複製・写して貼る: 複製は、物の木を新しい ID で写し、元の物のすぐ後（同じ親）に「<名前> (1)」の形の名前で置く。Ctrl+C は物の木をエディターの中に覚え（OS のクリップボードには入れない）、Ctrl+V は選んだ物のすぐ後（同じ親）に新しい ID で貼る（選んでいなければ根に）
- 親と並びを替える: 階層の行を別の行へ引っ張る。行の上の 4 分の 1 はその行の前、下の 4 分の 1 は後、真ん中はその子になる。行の無い所に置くと根になる。世界での位置・向き・大きさは変わらない。自分と子孫の下には置けない。メニューの「GameObject > 親を外す」で根に出す（根の並びの最後に入る）。根どうしの並びは、引っ張っては替えられない
- 複数選び: 階層で Ctrl のクリックは足す・外す、Shift のクリックは範囲で選ぶ。消す・複製・写す・親を替えるは選んだ全部に効き、1 回の元に戻すで全部が戻る。親と子を一緒に選んだときは、親だけに効かせる。インスペクターは「<数> 個を選んでいる」とだけ出す（同じ欄をまとめて変えることはできない）
- Component: インスペクターの下の「Component を足す」は、分類ごとの一覧と名前で絞る欄から足す（`Engine::PrefabInstance` は出ない）。メニューの「Component」からも足せる。Component の見出しの右クリックに、コードとしてコピー・上へ・下へ・外す。外して元に戻すと、同じ場所に同じ値で戻る
- プレハブを置いた物: プレハブの中の物は、消す・複製・子を作ることができず、根と中の物の Component は足す・外す・並べ替えることができない（欄の値は直せて、差分になる）。そうしたいときは、根の右クリック「プレハブを外す」で、ふつうの物にする
- 割り切り: 登録の無い型の Component（`MissingComponent` でない物）は、消して元に戻すと戻らない。元に戻すの列は場面の中の物の操作だけで、資産のファイルの保存とプレハブの編集の場面の保存は戻らない

## コードとしてコピー

Debug 構成のインスペクターで直した値を、ソースに書き戻すための機能。値は保存しないので、残したい値はコピーして、Scene の `OnLoad` に貼る。

- インスペクターの上の「コードとしてコピー」のボタンで、選んだ GameObject 全体（Transform と全部の Component）をコピーする。Transform か Component の 1 つだけなら、その見出しを右クリックし、メニューの「コードとしてコピー」を押す（閉じた見出しでもよい）。コピーすると、ボタンか、右クリックした見出しの横に「コピーした」が 2 秒出る
- 貼る場所は、Scene の `OnLoad` で、その GameObject を組み立てたコードの後ろ。どの行も、組み立てた後で値を上書きする呼び出しになっている（例: `thrownCube.GetTransform().SetLocalPosition(...);`、`thrownCube.GetComponent<Engine::Rigidbody>().SetMass(1.0f);`）
- 変数名は、GameObject の名前の先頭を小文字にしたもの（`ThrownCube` → `thrownCube`）。組み立てたコードの変数名と違うとき（`MainCamera` の変数が `camera` など）は、貼った後に置き換える。名前が識別子にならないときは `gameObject` になる
- カメラの位置と向きを写す: ゲームのカメラの視点を、インスペクターの Transform の欄か、Scene の窓のギズモで決めたとき（カメラの操作の Component を付けたカメラなら、その操作で決めたときも。見本の DemoScene の MainCamera は、8c-2b からマウスでは動かない）に残すときは、階層で MainCamera を選び、Transform の見出しを右クリックして「コードとしてコピー」を押す（`mainCamera.GetTransform().SetLocalPosition(...);`、`SetLocalRotation(...)`、`SetLocalScale(...)` の行になる）。`mainCamera` を、組み立てたコードの変数名（DemoScene では `camera`）に置き換え、カメラを組み立てたコードの後ろに貼る
- ギズモで動かした物を写す: ギズモ（「ギズモ（Debug）」の節）で動かした・回した・大きさを変えた値は、Transform の行の `SetLocalPosition(...)`、`SetLocalRotation(...)`、`SetLocalScale(...)` に出る（離したときに、位置を 0.001 m、回転を度で 0.01、大きさを 0.001 刻みに丸めてある。親の下の物もローカルの値。回転の度はインスペクターの欄に出ている度）
- 行は 3 種類ある
  - 貼れば効く呼び出し: 設定の値（Rigidbody の質量、Collider の形と大きさ、カメラの画角、ライトの色など）。既定値と同じ値も全部出す
  - `//` を付けた呼び出し: その瞬間の状態（Rigidbody の速度）と、無効にした Component と GameObject（GameObject は上のボタンの全体のコピーだけ）。`//` と、行の終わりの説明（`その瞬間の値`、`無効`）を消せば効く
  - 値のコメント: セッターで書けない値。欄が指す Scene の中の Material の値は、Material の欄の表から `Material #m1: SetBaseColor(Engine::Vector4(...))` の形の文になる（Material を作るか直すコードに写す。出ない欄は書かない。同じ Material は同じ番号）。Material の資産は `GetServices().GetAssetManager().LoadMaterial("...")` の式になる
- 同じ型の 2 つ目から先の Component は、`GetComponent` が 1 つ目しか指せないので、呼び出しの行をコメントにする（`<変数名>.GetComponent<型の名前>()` の部分を、付けたときの参照の名前に置き換えて `//` を外せば使える）。`OnStart` の前のものと、取り除く予約をしたものは、理由の 1 行だけになる。実行中に足した Component の行は、貼ると `GetComponent` のアサートで止まる
- 貼れば効く行は、Component の欄の表（「Component の欄の表（リフレクション。エンジン化の E1）」の節）から作る。`ENGINE_PROPERTY` で並べた欄はセッターの呼び出しになり（Optional の欄は `std::nullopt` か中身の式。例: `SetForcedLevel(2u)`）、コードの形の無い欄は値のコメントになる。`BuildDebugCode` は、表で書けない物（資産の読み込みの文、Material の値など）だけを書く。欄の表の無い型は、前と同じく `BuildDebugCode` の行か、`OnDebugGui` の欄の値のコメントになる
- NaN と無限大の値の式を貼るには、`<limits>` の include が要る

## 設計と規約

- 設計（レイヤー、各クラスの責任、1 フレームの流れ）: GameDevHub の `Projects/DirectX12_Framework/architecture.md`
- このフレームワーク固有の規約（名前空間、マクロの接頭辞、D3D12 の型の置き場、描画の決まりなど）: GameDevHub の `Projects/DirectX12_Framework/project-rules.md`（FW12-*。FW11 の FW-* を写して D3D12 の形にした物と、D3D12 の描画の決まりの FW12-GPU-001〜011）
- 7 の段の 7d で決めた形（規範は FW12-GPU-009、010、011）: 記録は束ごとのコマンドリストと `RenderContext` で行い、束の頭の結び付け（ルートシグネチャ、b0・b8、テクスチャの番号、描く先）は `RenderSystem` が置く。パスは同じ束の前のパスにだけ頼る。ワーカーのスレッドが触ってよいのは自分の束の物とスレッド安全な物だけ。キューをまたぐ仕事はキューごとのフェンスと GPU 側の `Wait` で同期し、資源は COMMON を経由する（CPU が待つのは `BeginFrame` の直接のフェンスだけ）。速さのための変更は、描画の時間の道具で前後を測って記録する（「複数スレッドの記録と計算のキュー」の節）
- 8 の段の 8h で決めた形（規範は FW12-GPU-001 の Game のシェーダーの段落）: 描画の Game のシェーダー（`Assets/Shaders/`。`LoadShader`）も Engine の 1 本のルートシグネチャの表に従い、register と cbuffer を書き足さない（cbuffer は `Common.hlsli` の物、テクスチャは `Get*Texture()`、サンプラーは static sampler の 3 つ。表に無い番号は PSO が作れず、表にある番号に重ねると Engine の値を文も無く読む）。Game の計算シェーダー（9e4）は別で、標準の計算のルートシグネチャに従い、自分の定数の cbuffer を b11 に 1 つ書く（「Game の計算シェーダー（Assets/Shaders の *CS.hlsl、GpuCompute）」の節）。Game の値は MaterialCB の `g_custom`（`Material::SetCustomParameter`）で渡す。Game の .hlsl は Engine と同じ規則でビルドし（出し先は実行ファイルの隣の `Assets/Shaders/` の下、`-I EngineAssets\Shaders`）、`AssetManager::LoadShader`（`ShaderDesc`。頂点の形は列挙 `StandardVertexLayout`。D3D12 の型を Game に出さない。読んだ Shader は PSO の表の鍵の都合で Finalize まで持つ）で読み、F5 の読み直しは Engine の物と合わせて全部か無しか（「Game のシェーダー（Assets/Shaders）」と「シェーダーの読み直し（Debug）」の節）
- 8 の段の 8b で決めた形（規範は FW12-SAV-001、002）: 利用者が持ち越す物（設定、セーブ、入力の割り当て）は、`Utility/Json` で作った JSON を `Platform/SaveStore` で、`{ format, version, data }` の包みとして原子的に書く（一時ファイルに書いて書き切ってから 1 回の名前替えで置き換える。前の物は `.bak`、読めなかった本体は `.broken` に残す。`std::ofstream` などで直に書かない）。書く先は `ApplicationSettings::m_userDataDirectory`（`%LOCALAPPDATA%\DirectX12_Framework\`）だけで、実行ファイルの隣と `Assets/` に書かない。Engine の設定ファイル `settings.json` は、窓を作る前に読んで当て、`Application::SaveSettings()` で書く（いつ書くかは Game が決める）。`EngineServices` に `SaveStore` を足した（FW12-ARC-005 の「GetServices() から取る物」）。JSON の口の名前は CPP-VOC-015 のとおり（値を返すのは `Get`、無ければ nullptr を返すのは `Find`）（「セーブとロード」の節）
- 8 の段の 8a で決めた形（規範は FW12-INP-001）: Game の操作は、キーとボタンを直に見ず、`InputActions` の操作の名前で読む。キーとパッドの割り当ては登録の所（`GameMain::RegisterInputActions`）にだけ書く。マウスの位置と画面の座標で決まる物、Engine の標準の Component、デバッグの道具は `Input` を読んでよい（「入力」の節）
- 8 の段の 8c-1 で決めた形（規範は FW12-ARC-007 と、FW12-GPU-002 の例外）: Scene 層と Game は画面の大きさを `EngineServices::GetViewport()` から読み、窓のクライアント領域（`Window::GetClientWidth` / `GetClientHeight`）を読まない（Debug は Game の窓の中身、Release は窓。8d の描く解像度の倍率も同じ口で読めるように）。パスは画面の大きさを `GraphicsDevice::GetWidth` / `GetHeight`（裏のバッファの大きさ）から読まず、出力の大きさ（`Initialize` の中は `RenderSystem::GetOutputWidth` / `GetOutputHeight`、記録の中は `RenderContext::m_outputWidth` / `m_outputHeight`、`OnResize` は引数）を読む。パスは描く先が裏のバッファか最後の的かを知らずに出力に描き（`RenderContext::BindBackBuffer`）、本物の裏のバッファを置くのは ImGuiPass だけ（`RenderContext::BindSwapChainBuffer`）。ImGuiPass はいつも最後に描き（`IRenderPass::IsDrawnLast`。`RenderSystem::AddPass` はその前に足す）、後に描くパスが無いので `RestoreFrameBindings` で置き直さない（FW12-GPU-002 の例外）。最後の的は前の束の終わり（影の束と場面の束を記録する前）で描く状態にして消し、並べて記録する束では遷移を積まない（FW12-GPU-010）。的の作り直し（大きさ、消す色）はフレームの外で行う（ImGui に積んだ表示用の SRV の番号が、描く前に古くならないように）。ImGui に的の絵を出すときは、A を 1 に固定した表示用の SRV を使う（ImGui は SRC_ALPHA で混ぜ、Lit と Toon は A に基本色の A を書くので、そのままでは透ける）（「Debug の画面」の節）
- 8 の段の 8c-2 で決めた形（Hub の規範にする案。H8c2 で入れる）: パスは、視点で変わる値（view、projection、カメラの位置、ポストエフェクトと空の設定、影の段、出力の大きさと的）を `RenderContext`（`GetView()` と `m_viewFrame`、`m_outputWidth` / `m_outputHeight` / `m_outputTarget`）から読み、`RenderFrame::m_mainView` を直に読まない。出力の大きさに合わせる的は、視点の番号ごとに持つ（`IRenderPass::OnResize` の `RenderViewId`）。2 つ目の視点（Debug の Scene の窓）が、1 つ目の視点の値や的で、文も出ずに描かれるのを防ぐため。確認は、`git grep -n "m_mainView" -- Source/Engine/Render` が `RenderFrame.h` と `RenderSystem.cpp` だけを出すこと
- 8 の段の 8e で決めた形（規範は FW12-THR-001）: 資産の読み込みの働き手は CPU の仕事（ファイルの読み、解析、CPU のミップ）だけを行い、結果を値（`TextureData`、`PreparedMeshData`、`SoundClip` など）で主のスレッドに返す。D3D12 の物（資源の作成、写し、`ResourceUploader`、枡、遅延解放）、資産のキャッシュ、`Material`、Scene と Component に触れず、GPU の物（`Texture`、`Mesh`）の参照を持たない（最後の参照を働き手で落とすと、破棄が働き手で起きる）。働き手は自分の COM（MTA）と WIC の工場と Media Foundation の解き手（8g）を持つ。取り消しは仕事ごとの印で行い、終わりは取り消し → join → GraphicsDevice の Finalize の順。資源にする GPU の段は、主のスレッドがフレームの外（1 フレームの頭、Scene の切り替えの前）で、1 フレームに 1 つの束にまとめて行う。Scene の切り替えは、持ち手が済むまで待ち、持ち手は次の Scene の `OnLoad` の後に手放す（「裏の読み込みとシーンの切り替え」の節）
- 8 の段の 8i で決めた形（規範は FW12-AST-002）: 人に渡す物は `Tools/Package/Package-Release.ps1` で作った zip にし、ビルドの出力のフォルダをそのまま渡さない。資産は git が追跡しているファイルから集め、`Assets/Private` と Debug の物は入れない。外部のライブラリを足したら、同じコミットで `Tools/Package/Notices.txt` に項目と `対象:` の行を足す。」の節）
- 8 の段の 8i の後で決めた形（規範は FW12-DBG-001 の GPU ベースの検証の箇条）: GPU ベースの検証は Debug でも既定で切り、Debug のアプリを走らせてデバッグレイヤーの文を確かめるときは、環境変数 `FW12_GPU_BASED_VALIDATION=1` で入れて回す（「D3D12 のデバッグレイヤー（Debug）」の節）。デバッグレイヤーは Debug でいつも入れる
- C++ / DirectX12 の共通の規約: GameDevHub の `Knowledge/Cpp/`、`Knowledge/DirectX12/`、`Knowledge/Platform/`、`Knowledge/Engine/`（HLSL、cbuffer の形、DirectXMath の共通の規範は、当面 `Knowledge/DirectX11/` の 3 本。Hub の ADR-0004）
- Scene 層（`Source/Engine/Scene/`）と Game の口（Component、GameObject、MeshRenderer、CameraComponent、EngineServices など）は FW11 のまま。描画の状態（深度、ブレンド、ラスタライザー）は PSO に焼いてあるので、パスに D3D11 の「既定へ戻す」は無い（`DebugLinePass` は、深度を見ない PSO（`DepthStencilStateType::Disabled`）を置いて線を描くだけ。線の頂点は、毎フレーム UploadRing の今の区画から切り出す）
- D3D12 の型（`ID3D12*`、`<d3d12.h>`、`<dxgi1_6.h>`）を書いてよいヘッダーは `Source/Engine/Graphics/` と `Source/Engine/Render/` だけで、`d3dx12.h` はその 2 つの層の .cpp でだけ include する（FW12-ARC-002。ルートパラメーターと register の番号は FW12-GPU-001、テクスチャの写しと遷移は FW12-GPU-005）。Scene 層より上のヘッダーは前方宣言か `GraphicsDevice&` で受ける。.cpp は層の include の向きに従う（3 の段の 0 準備で、Game の .cpp に D3D12 の型を書く所は無くなった。`DemoScene.cpp` と `GameMain.cpp` には、Render のヘッダーの経由で `<d3d12.h>` が入るが、型は書かない）。`Mesh.h` と `Texture.h` は Scene の .cpp が include するので `<d3d12.h>` を含まない（前方宣言だけ。Texture の SRV の枡は値で持つ）。`MorphOffsetStream.h` も Scene の `Animator.cpp` が include するので、リングに写した GPU の番地を `std::uint64_t` で持ち、`UploadRing` は前方宣言にする。ルートシグネチャは Engine で 1 本で、ルートパラメーターの番号は b の番号と同じ（`Source/Engine/Render/ShaderConstants.h`）。PSO の鍵に入る的の形式とサンプルの数は、今の描く先から取る（`RenderContext::GetTargetColorFormat` / `GetTargetDepthFormat` / `GetTargetSampleCount`。出力（裏のバッファか、Debug の最後の的。同じ形式）なら `GraphicsDevice` の定数）。テクスチャの SRV は、シェーダーから見えるヒープ（`GpuDescriptorHeap`。Engine で 1 本）の固定の枡 1 つで、描く側が枡の番号を b9 のルート定数（`kRootParameterTextureIndices`。値の位置は `ShaderConstants.h` の `k*TextureSlot`）に置き、シェーダーが `ResourceDescriptorHeap[番号]` で引く（Bindless。ルートシグネチャに `D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED`。`RenderSystem` は、ルートシグネチャを置いた直後に 14 の番号（12 のテクスチャと、レイの影の場面の TLAS と幾何の表。9e1b で 3 つ、9e1c で環境の光の 2 つを足した）を 1×1 の白の番号で置く。テクスチャ 1 枚 = 枡 1 つ。枡は `GraphicsDevice::FreeDescriptorLater` で、GPU が使い終わってから返す）。テクスチャは既定のヒープに `COPY_DEST` で作り、`GetCopyableFootprints` の行の間隔でステージングに書いて写した後に、`PIXEL_SHADER_RESOURCE` へ 1 回だけバリアを張る（`Texture.cpp`。全部の段の写しは `GetCopyableFootprints` の値で詰め、手で計算しない。字のアトラスの範囲の写し（`WriteR8Region`）だけは、行の間隔を 256 に、元の置き場所を 512 に切り上げて footprint を自分で作り、フレームの中ならリングの区画から写す）
- 3 の段のレーン T の T-1 で決めた形（規範は FW12-GPU-002、003、006）: ImGui の DX12 のバックエンドのように、自分のルートシグネチャと PSO と Viewport を置いて戻さない物を描いた後は、`RenderSystem::RestoreFrameBindings` で Engine のルートシグネチャ・FrameCB（b0）と LightCB（b8）・テクスチャの番号（白と、影の絵と、レイの影か AO のフレームは TLAS と幾何の表）・描く先と Viewport と Scissor を置き直す（`ImGuiPass`。7 の段の 7d の ③ からは、束の頭の結び付け `BindFrameBindings` と同じ物。8 の段の 8c-1 からの `ImGuiPass` は後の束の最後に描き、本物の裏のバッファを置くので置き直さない。置き直すとアサートで止まる。FW12-GPU-002 の例外）。読み戻し（READBACK のヒープ）は「写す命令を記録 → 出す → フェンスを待つ → Map」の 3 段で、同じフレームの中では読めない（`GraphicsDevice::RequestReadback`（8c-1 で写す元を広げた。裏のバッファは短縮の `RequestBackBufferReadback`）と `TryReadBackBuffer`）。外部のライブラリが資源を即座に Release する口（`ImGui_ImplDX12_Shutdown`）は、`WaitForGpu` の後に呼ぶ（デバイスが落ちた後は、落ちたデバイスの物を Release しないように、呼ばずにコンテキストごと捨てる）。シェーダーの読み直しは `Shader` の中身を差し替えて版を進め、古い PSO は遅延解放する（`PipelineStateCache::Invalidate`）
- 3 の段のレーン T の T-2 で決めた形（規範は FW12-GPU-002、004）: ImGui に絵を渡すときは、Texture の SRV の枡の GPU のハンドル（`Texture::GetSrvGpuPointer`）をそのまま `ImTextureID` にする（`AssetDebugPanel`。ImGui の DX12 のバックエンドは Engine のシェーダーから見えるヒープを置き換えないので、縮小のために枡を増やさない。CPU のハンドルの値を渡すと、デバッグレイヤーが `SetGraphicsRootDescriptorTable` で `INVALID_DESCRIPTOR_HANDLE` を出す）。毎フレームの動的な頂点（画面の 2D の四角）は `UploadRing` の今の区画から切り出し、区画に入らない分は描かずに Warn を 1 回出す（`SpritePass`。`DebugLinePass` と同じ）。描く物ごとにテクスチャの番号を必ず置く（ルートの引数は、ルートシグネチャを置き直すまで前のパスの値が残るので、置き忘れても誤りにならず、前の物のテクスチャで黙って描かれる。GPU ベースの検証も何も言わない）
- 3 の段のレーン R の R-2 で決めた形（規範は FW12-GPU-003、005）: 資源の状態は資源の持ち主（`RenderTarget` の色と深度、`GraphicsDevice` の裏のバッファ）が `TrackedResource` として持ち、遷移は `ResourceStateTracker` を通す（ためて、描く先を置くときか `Flush` で 1 回の `ResourceBarrier` に出す。手で `ResourceBarrier` を張るのは、自分の中で閉じる持ち主（Texture の写し）だけ）。パスがためた遷移はパスの中で出し切る（`RenderSystem` がパスの後にアサートで見る）。的の休む状態は決めない（読む側は状態を仮定せず、表に置く前に Tracker で PIXEL_SHADER_RESOURCE へ遷移させる。裏のバッファだけは、フレームの終わりにいつも PRESENT）。描く先は `RenderContext::BindTarget` / `BindBackBuffer` で替え（描く状態への遷移も、ここでためて出す）、PSO の鍵の形式とサンプルの数は今の描く先から取る（パスが決め打ちしない。いつも出力（裏のバッファと同じ形式）に描く `DebugLinePass` は決め打ちのまま）。SRV の枡（実行の時に読まれる）は `FreeDescriptorLater` で返して借り直し、RTV と DSV の枡（記録の時に読まれる）は Resize で同じ枡に書き直す。色の的にも最適な消す値を付ける（付けずに消すと #820 の WARNING）。Viewport を替えるときはシザーも一緒に置く。閉じられなかったフレームの後は描かない（`GraphicsDevice::IsRenderingStopped`）。GPU を待った後に資源を手放す所は、`IsDeviceLost` を見てから手放し方を選ぶ（`WaitForGpu` が待った後に落ちを確かめる）
- 3 の段のレーン R の R-3 で決めた形（規範は FW12-GPU-002、004）: パスの終わりに描画の状態を戻さず、頂点のスロットも外さない（状態は PSO の中にあり、後のパスは自分の PSO を置く。後の PSO の入力レイアウトが読まないスロットは見られない）。ただし、後のパスが自分では置かずに頼る物（描く先、Viewport とシザー、ルートシグネチャと b0・b8、影の絵の番号）を自分のために変えるパスは、終わりに戻す（R-2 の `ShadowPass` の `BindBackBuffer`、T-1 の ImGui の後の `RenderSystem::RestoreFrameBindings`。8c-1 からの ImGuiPass は最後に描くので戻さない）。全部の頂点に同じ値を読ませるときは、アップロードのリングに 1 つ書き、ストライド 0 のビューで置く（`OutlinePass` の 1.0、`SkinnedDrawBindings` の 0 の差分。番地はそのフレームの中だけで使う）。Mesh が置くスロット（0、スキンなら 2、輪郭線なら 1 と 4）は、(Mesh, スキンか) が変わるたびに 1 か所でまとめて置き、物ごとのスロット 3（頂点モーフの差分）と b4 の骨の行は、スキンの要求ごとに `SkinnedDrawBindings::BindItem` を通す（同じ Mesh の物が続いても、差分のポインタと骨の行の場所で見て置き直す）。どちらも、置き忘れてもデバッグレイヤーは何も言わない。場面の物と同じ的に描く鍵を起動の時に作っておくときは、パスの Initialize でなく起動時の表（裏のバッファと場面の的の 2 組。深度と混ぜ方の列もある）に行を足す（両面と透明の組と粒の組は作っておかず、最初に要るときに作る）
- 7 の段の 7c-1 で決めた形（規範は FW12-GPU-001、002、003、005）: D3D12 の機能の段に頼る描き方（レイの影）は、起動時に `CheckFeatureSupport` で調べ、無い GPU では今の道（シャドウマップ）で描く（起動の要件にしない。SM 6.6 と資源の結び付けの段 3 だけが起動の要件。この決まりは 7b で規範 FW12-GPU-008 にした）。加速構造とその作業用の領域は既定のヒープの UAV を許すバッファで、加速構造は `RAYTRACING_ACCELERATION_STRUCTURE`、作業用の領域は `COMMON` で作る（バッファの初期の状態はこの 2 つ以外を書くと無視され、デバッグレイヤーが警告する）。BLAS の作成・更新と TLAS の作成、TLAS の作成と読む Draw の間には UAV のバリアを張る。作業用の領域は、動かない Mesh の BLAS では記録した後に遅延解放し、スキンの物の BLAS では持ち続ける。TLAS は毎フレーム作り直し（動く物は行列だけが変わる）、フレームの組ごと（3 組）に持って、足りなければ 1.5 倍に作り直す（古い物は遅延解放）。TLAS と幾何の表の SRV の枡は組ごとに固定で、毎フレーム書き直す（その組の前の使用は BeginFrame がフェンスで待った後）。計算シェーダーが書いた位置のバッファは、`UNORDERED_ACCESS` から `NON_PIXEL_SHADER_RESOURCE` へ遷移させてから BLAS の入力にする（COMMON で作ったバッファは、計算シェーダーの書き込みで UAV へ暗黙に昇格する）。レイの影の PS の版は Shader の版（`LoadRayTracedShadowVariant`）と PSO の鍵の 1 欄（`m_isRayTracedShadow`）にし、RayQuery を使えない GPU では鍵を立てない（RayQuery の命令を含む PS の PSO は作れない）
- 7 の段の 7b で決めた形（規範は FW12-GPU-001、002、007 と、7b で足した FW12-GPU-008）: メッシュシェーダーの輪郭線も、機能の段（`D3D12_FEATURE_D3D12_OPTIONS7` の `MeshShaderTier`）を起動時に調べ、無い GPU では今の道（頂点シェーダー）で描く。メッシュレット（`Graphics/Meshlets.h`。頂点 64・三角形 126。DOD-2 の ⑨ から、隣の三角形をたどって塊を育て、塊ごとの囲む球と法線の錐（`MeshletBounds`）も作る。インデックスの三角形を塊の順に並べ替えるので、描く順が頂点シェーダーと同じ）は Mesh を作るときに CPU で分け、メッシュシェーダーのある GPU でだけ、1 本の既定のヒープのバッファ（[表 | 頂点の番号 | 三角形]）と、頂点・倍率・平均した法線・重みのバッファの生の SRV（`MeshletResources`。`ByteAddressBuffer`）に持つ。メッシュシェーダーが引く物（枡の番号とサブメッシュの範囲）は、ルート CBV b10（`MeshletCB`。`OutlinePass` が要求ごとにリングに書く）で渡す（b9 のテクスチャの番号はピクセルシェーダーだけが読める。b10 の visibility は ALL: MESH にすると、メッシュシェーダーの無い GPU でルートシグネチャを作れない）。メッシュシェーダーの PSO は `CreateGraphicsPipelineState` では作れないので、`PipelineStateCache` が鍵の `m_isMeshShader` のときだけ、パイプラインの状態のストリーム（`CD3DX12_PIPELINE_STATE_STREAM2`。VS と入力レイアウトは置かない）を `ID3D12Device2::CreatePipelineState` に渡す。シェーダーは `ms_6_6`（Bindless の `ResourceDescriptorHeap` は 6.6 から）で、`Shader` のメッシュシェーダーの版（`LoadMeshShaderVariant`。スキンは `LoadSkinnedMeshShaderVariant`）。スキンのメッシュシェーダーは、重み（Mesh のバッファ）と頂点モーフの差分（アップロードのリング全体の生の SRV と、リングの頭からの位置）を Bindless で読み、骨の行（b4）で頂点シェーダーと同じ式でスキンする。機能の段に頼る描き方（レイの影、メッシュシェーダーの輪郭線）の決まりは、7b で規範 FW12-GPU-008 にした: 起動時に調べた印（`IsRayQuerySupported`、`IsMeshShaderSupported`）が true のときだけ PSO の鍵の欄（`m_isRayTracedShadow`、`m_isMeshShader`）を立て、無い GPU では今の道で描いて、頼まれたときに Warn を 1 回出す（起動の要件にはしない）。版の .cso は無い GPU でも読み、その道でだけ要る資源（メッシュレット）は無い GPU では作らない。描画のルートシグネチャはどの GPU でも同じ 1 本にする（段ごとの visibility に頼らない）
- 7 の段の 7c-2 で決めた形（規範は FW12-GPU-001、002、003、005 と、7b で足した FW12-GPU-008）: DXR の専用のパイプラインは `ID3D12StateObject`（PSO とは別の物。`D3DX12_NO_STATE_OBJECT_HELPERS` を外して、DirectX-Headers の `CD3DX12_STATE_OBJECT_DESC` で組む）で、大域のルートシグネチャは計算のルートシグネチャ（`SetComputeRootSignature` で置く。描画の 1 本とは別に、パスが自分で 1 本持ち、番号は `AmbientOcclusionPass.cpp` の定数にだけ書く。7c-1 のスキンの計算と同じ決まり。cbuffer の C++ の構造体 `AmbientOcclusionCB` はパスのヘッダーに置く）。シェーダーテーブルはアップロードのヒープに 1 回書き（識別子だけ。64 と 32 のアラインメント）、毎フレーム書かない。パスが持つ UAV のテクスチャ（AO の的）は `TrackedResource` で状態を追い、`UNORDERED_ACCESS` → 読む状態 → `UNORDERED_ACCESS` の遷移を Tracker にためて、パスの中で出し切る。場面の的の深度（多重サンプルなら、解決した深度の的。9aa）は、DSV に置いたまま `NON_PIXEL_SHADER_RESOURCE` へ遷移させて `DispatchRays` と計算シェーダーから読み（Dispatch は描く先を見ない）、掛ける前に `BindTarget` で `DEPTH_WRITE` に戻す。TLAS のインスタンスのマスクで、影線（影を落とす物）と遮蔽の光線（全部）を分ける（`kRaytracingShadowInstanceMask`、`kRaytracingOcclusionInstanceMask`）。掛け算のブレンド（`BlendStateType::Multiply`）は、描く先 × 出した色で、A は描く先のまま。対応していない GPU では、パスは何も作らず、RenderSystem が設定を off にして描く（FW12-GPU-008 と同じ決まり。起動の要件にはしない）。DXR のライブラリ（`lib_6_6`）には入口が無いので、シェーダーのビルドの `-E` を全部の種類で付けない（DXC の既定の `main`）

## 必要な環境

- Visual Studio 2026（MSVC、C++20）。書式の整形には付属の clang-format 22 を使う（`.clang-format`）
- Windows SDK 10.0.26100 以降（Direct3D 12 の `d3d12.h`。`D3D12_SDK_VERSION` が 616 で、取り込んだ `d3dx12.h` の版と合う。シェーダーは SDK の DXC（`dxc.exe`、`dxcompiler.dll`、`dxil.dll`。1.8.2502）でコンパイルする）と、Direct3D 12 の機能レベル 11_0 以上で、シェーダーモデル 6.6 と資源の結び付けの段 3（Resource Binding Tier 3）を持つ GPU（起動時に確かめ、持たないアダプターは Warn を出して飛ばす。どれも持たなければ Error で止まる）
- 動かす PC は Windows 11（64 ビット）で確かめている。Windows 10 は確かめていない（Agility SDK を使わず、OS の Direct3D 12 を使うので、OS の Direct3D 12 がシェーダーモデル 6.6 を持つ必要がある。配る物の README.txt にも同じことを書いた。8i）
- レイの影（`LightComponent::SetShadowTechnique(Engine::ShadowTechnique::RayTraced)`。「影」の節）は、DXR の段 1.1 以上（`RayQuery`）の GPU が要る（この PC では RTX 4060。内蔵の Intel Iris Xe は無し）。無い GPU では、Warn を 1 回出してシャドウマップで描く（起動の要件にはしない。FW12-GPU-008）
- メッシュシェーダーの輪郭線（`Material::SetOutlineTechnique(Engine::OutlineTechnique::MeshShader)`。「Material の描き方」の節の「輪郭線」）は、メッシュシェーダーの段 1 以上の GPU が要る（この PC では RTX 4060。内蔵の Intel Iris Xe は無し）。無い GPU では、Warn を 1 回出して頂点シェーダーで描く（起動の要件にはしない。FW12-GPU-008）
- 遮蔽（AO。`CameraComponent::SetAmbientOcclusionEnabled`。「遮蔽（AO）」の節）も同じ GPU が要る（専用のパイプラインは DXR 1.0 で足りるが、判定はレイの影と同じ 1.1）。無い GPU では、Warn を 1 回出して off として描く（起動の要件にはしない。FW12-GPU-008）
- 複数スレッドの記録（「複数スレッドの記録と計算のキュー」の節）は、CPU が 2 つ以上のときだけワーカーのスレッドを 1 本作る（1 つの PC では主が順に記録する）。計算のキューと写しのキューは、どの D3D12 のデバイスにもある（機能の段は要らない）
- MP3・FLAC・M4A・WMA の音（「サウンド」の節）は、Windows の Media Foundation が要る（ふつうの Windows 11 には入っている。N エディションは Media Feature Pack を入れる）。無い PC でも起動し、WAV は鳴る（MP3 などを読んだときに Error を出す。起動の要件にはしない）
- Debug 構成のデバッグレイヤーと GPU ベースの検証は、Windows の「グラフィックス ツール」（設定のオプション機能）が要る。無ければ Warn を出して、デバッグレイヤー無しで動く
- Debug 構成のデバッグ表示は、Windows のメイリオ（フォントのフォルダの `meiryo.ttc`）を使う。フォントはリポジトリに入れていない。読めないときは、ImGui の既定のフォントにして英語で出す
- 画面の字の字体（`AssetManager::LoadFont`）は、Windows のシステムのフォントを DirectWrite で開く（フォントはリポジトリに入れていない）。その字体が無い PC（日本語の追加の字体を入れていない Windows など）では、LoadFont が Error を出して nullptr を返し、その字体の字は出ない

## Hub のモジュール

GameDevHub のモジュールを、フォルダごと `External/Hub/<Layer>/<Module>/` にコピーして使う（HUB-USE-001）。どの Hub のコミットから取り込んだかは `HUB_LOCK.json` にある。コピーは直接直さない。直すときは GameDevHub で直して取り込み直すか、HUB-USE-002 の手順で GameDevHub に戻す。

| モジュール | 版 | 置き場所 | 使い方 |
|---|---|---|---|
| engine-math | 0.1.0 | `External/Hub/Engine/Math/` | Vector2/3/4、Quaternion、Matrix（名前空間 `hub`）。フレームワークと Game のコードは、`Source/Engine/Utility/Math/` の別名（`Engine::Vector3`、`Engine::Math::ToRadians` など）から使う |

モジュールは、.vcxproj の `<ImportGroup Label="Shared">` で `.vcxitems` を取り込み、ソリューションにも共有プロジェクトとして載せる。include の起点（`External/`）は `.vcxitems` が足す。

## 外部のライブラリ

Hub の外で作られたライブラリは、ビルドに要るファイルとライセンスの文書だけを `Source/ThirdParty/<ライブラリ>/` に、手を加えずに置く（FW12-LIB-001）。直さない。版を上げるときは、新しい版の同じファイルで入れ替え、入れ替えだけのコミットにする。

| ライブラリ | 版 | 置き場所 | ライセンス | 入手元 | 使い方 |
|---|---|---|---|---|---|
| Dear ImGui | 1.92.9b（docking） | `Source/ThirdParty/imgui/` | MIT（同じフォルダの `LICENSE.txt`） | ocornut/imgui のタグ `v1.92.9b-docking` | Debug 構成のデバッグ表示（DebugImGuiSystem、ImGuiPass）。Release ではビルドしない。DX12 のバックエンドは、テクスチャの SRV の枡を `GpuDescriptorHeap` から借り（`ImGui_ImplDX12_InitInfo` の貸し借りの関数。返す枡は `FreeDescriptorLater`）、自分のシェーダーを `D3DCompile` で作る（`d3dcompiler.lib`。Debug だけ）。字のアトラスを作るときと、新しい字形をアトラスに足したフレーム（字形は使ったときに作る）には、テクスチャを写して CPU で待つ（そのフレームが少し止まる） |
| Jolt Physics | 5.6.0 | `Source/ThirdParty/JoltPhysics/` | MIT（同じフォルダの `LICENSE`） | jrouwe/JoltPhysics のタグ `v5.6.0` | キャラクターの揺れもの（PMX の剛体とジョイント。「モデル（PMX）」の「揺れもの」）に使う。ゲームの物理（PhysicsSystem、Rigidbody、Collider）は自作のままで、Jolt を使わない |
| DirectX-Headers（d3dx12） | v1.616.0 | `Source/ThirdParty/DirectX-Headers/` | MIT（同じフォルダの `LICENSE`） | microsoft/DirectX-Headers のタグ `v1.616.0` | D3D12 の記述子・バリア・資源の初期化のヘルパー（`d3dx12.h`）。Windows SDK 10.0.26100 の `d3d12.h`（`D3D12_SDK_VERSION` 616）に合う版を選ぶ。描画の層（`Engine/Graphics/`、`Engine/Render/`）だけが使う |

Dear ImGui から取り込んだファイル:

- 配布元のルートから: `imgui.cpp`、`imgui.h`、`imgui_demo.cpp`、`imgui_draw.cpp`、`imgui_internal.h`、`imgui_tables.cpp`、`imgui_widgets.cpp`、`imconfig.h`、`imstb_rectpack.h`、`imstb_textedit.h`、`imstb_truetype.h`、`LICENSE.txt`
- 配布元の `backends/` から: `imgui_impl_win32.cpp`、`imgui_impl_win32.h`、`imgui_impl_dx12.cpp`、`imgui_impl_dx12.h`（FW11 の `imgui_impl_dx11.*` は外し、D3D12 の backend を 3 の段のレーン T の T-1 で同じタグから取り込んだ）。バックエンドの `#include "imgui.h"` が通るように、`imgui.h` と同じフォルダに置いた（include の起点は `Source/` のままにする）
- 設定は `imconfig.h` を直さずに、`Directory.Build.props` のマクロで変える（今は `IMGUI_DISABLE_OBSOLETE_FUNCTIONS` だけ）

Jolt Physics から取り込んだファイル:

- 配布元のルートの `LICENSE` と、`Jolt/` のうちビルドに要る .cpp、.h、.inl だけ（`LICENSE` を入れて 448 ファイル。.cpp 130、.h 303、.inl 14、`LICENSE` 1）。フォルダの形は配布元のまま（`Source/ThirdParty/JoltPhysics/Jolt/...`）。タグ `v5.6.0` のコミットは `e77f175595e64cb44218cc9d9d56fc365ad0e36a`
- 選び方: `Jolt/Jolt.cmake` の、いつもビルドする一覧（`JOLT_PHYSICS_SRC_FILES` の最初の `set`）の .cpp、.h、.inl。それに、一覧のファイルが `#include` するのに一覧に無い `Jolt/Shaders/HairStructs.h` と `Jolt/Shaders/ShaderCore.h` を足した
- 置かなかった物: 付けない設定のときだけ要るファイル（`Jolt.cmake` の `if` の中の一覧。ObjectStream の読み書きの .cpp とヘッダー、`Jolt/Compute/` の計算の後ろ盾（DX12、Vulkan、Metal、CPU）、`Jolt/Shaders/` のシェーダー（.hlsl）とその残りのファイル）、`Jolt.cmake`、`Jolt.natvis`、図の `TaperedCapsuleShape.gliffy`。配布元の `Jolt/` の外（`Build/`、`Docs/`、`Samples/`、`UnitTests/` など）も置かない
- `.vcxproj` には .cpp だけを 1 つずつ書く（フィルターは `Source\ThirdParty\JoltPhysics`）。ヘッダーは書かない（include の起点から見つかり、ビルドには要らない）
- 設定は Jolt のファイルを直さずに、`Directory.Build.props` のマクロで変える（「ビルドの設定」）

DirectX-Headers から取り込んだファイル:

- 配布元のルートの `LICENSE` と、`include/directx/` のうち `d3dx12.h` と、それが include する `d3dx12_*.h` の 10 本（`d3dx12_barriers.h`、`d3dx12_check_feature_support.h`、`d3dx12_core.h`、`d3dx12_default.h`、`d3dx12_pipeline_state_stream.h`、`d3dx12_property_format_table.h`、`d3dx12_render_pass.h`、`d3dx12_resource_helpers.h`、`d3dx12_root_signature.h`、`d3dx12_state_object.h`）。合わせて 11 本。フォルダの形は配布元のまま（`Source/ThirdParty/DirectX-Headers/include/directx/`）。タグ `v1.616.0` の zip の sha256 は `09e9c218…dd03c39e`
- 置かなかった物: 配布元の `include/directx/d3d12.h` などの Agility SDK 用のヘッダー（Windows SDK の `d3d12.h` を使う。`d3dx12.h` の `#include "d3d12.h"` は、同じフォルダに無いので include のパスから SDK の物を見つける）、`src/d3dx12_property_format_table.cpp`（使う関数が無い。要るときに入れ替えだけのコミットで足す）、`include/dxguids/` と `include/wsl/`、CMake・meson・test
- 決まり: `d3dx12_state_object.h`（DXR の状態オブジェクトの補助。7c-2 の `AmbientOcclusionPass` が `CD3DX12_STATE_OBJECT_DESC` を使う）も `d3dx12.h` から読む（7c-1 までは ATL の `<atlbase.h>` を含むと見て `D3DX12_NO_STATE_OBJECT_HELPERS` で読まなかったが、v1.616.0 は WRL の `ComPtr` を使い、ATL は `D3DX12_USE_ATL` を定めたときだけなので、7c-2 で外した。「ビルドの設定」の節）
- include の書き方は `#include "ThirdParty/DirectX-Headers/include/directx/d3dx12.h"`（起点は `Source/`。CPP-HDR-003）。`<d3d12.h>` を含む物なので、使ってよいのは `Engine/Graphics/` と `Engine/Render/` のヘッダーと .cpp だけ

## ビルドの設定

共通の設定は `Directory.Build.props` にある（C++20、/W4、/utf-8、Unicode、NOMINMAX）。`.vcxproj` には同じ設定を書かない。ビルドの出力は `Build/` に集める。

- プロジェクトは 3 つ（エンジン化の E4 ①。GameDevHub の ADR-0009）。どれも `DirectX12_Framework.sln` に入っている。
  - `Engine.vcxproj`: `Source/Engine/`、`Source/ThirdParty/`（ImGui と Jolt）、Hub の Math、`EngineAssets/Shaders/` のシェーダー。Debug と Development は `Engine.dll`、Release は静的ライブラリ。
  - `Game.vcxproj`: `Source/Game/` と `Assets/Shaders/` のシェーダー。Debug と Development は `Game.dll`（入口は `Source/Game/GameEntry.cpp` の `FW12_CreateGame` と `FW12_DestroyGame`。口の形は `Engine/Core/GameEntry.h`）、Release は静的ライブラリ。
  - `DirectX12_Framework.vcxproj`: `Source/Main.cpp` だけ。実行ファイル（`Build/x64/<構成>/DirectX12_Framework.exe`。名前と置き場所は E4 の前と同じ）。Debug と Development は `Engine.dll` を読み、`Game.dll` を `LoadLibrary` で読む。Release は Engine と Game を静的にリンクした 1 つの exe（`/MT`。8i。`/WHOLEARCHIVE` で、Component の登録だけを持つ .obj も入れる）。
  - プロジェクトの役は、各 .vcxproj の `FrameworkProjectRole`（`Engine`・`Game`・`App`）で、`Directory.Build.props` と `Directory.Build.targets` が役ごとの設定を決める（分けるかの `ENGINE_SPLIT_MODULES`、ImGui の `IMGUI_API`、資産の写しは Game だけ、DXC の DLL とアイコンとビルドの情報は Engine だけ）。役の無い 1 つのプロジェクト（E4 の前の形を写したゲーム）は、今までどおり 1 つの exe になる。
  - `Engine.dll` が出す関数は、Engine のヘッダーに `dllexport` を書かず、リンクの前に `Tools/MakeExports/make_exports.py` が Engine の .obj の記号から作る `.def` で決める（Python 3 が要る。`Tools/MakeExports/README.md`）。新しい .cpp は、`Source/Engine/` の物は `Engine.vcxproj`、`Source/Game/` の物は `Game.vcxproj` に足す。
- 各 .vcxproj には、今ビルドに入れる .cpp（とそのヘッダー）だけを書いてある。FW11 から写した .cpp は、3 の段のレーン P の P-3 で全部ビルドに入った。D3D11 に触るので写さなかった物は、3 の段のレーンが D3D12 の形で作り直して足した（最後はレーン R の R-3 の `SkyPass` と `OutlinePass`）。FW11 の `StateCache` と `SkinPaletteBuffer` は、D3D12 では役目が `PipelineStateCache` とアップロードのリングに移ったので作らない
- 2 の段でビルドに入れた物: `Source/Engine/Render/RootSignature.cpp`、`Source/Engine/Graphics/` の `Shader.cpp`、`PipelineStateCache.cpp`、`UploadRing.cpp`、`ResourceUploader.cpp`、`DeferredReleaseQueue.cpp`、`Mesh.cpp` と、写してあった `MeshPrimitives.cpp`、`OutlineNormals.cpp`、`Source/Engine/Utility/FileRead.cpp`、デモの `Source/Game/DemoMeshPass.cpp`（3 の段の 0 準備で消した）。シェーダーは `EngineAssets/Shaders/UnlitPS.hlsl` を足した（35 本）
- 3 の段の 0 準備でビルドに入れた物: `Source/Engine/Graphics/` の `GpuDescriptorHeap.cpp`、`Texture.cpp`（口だけ）、`MorphOffsetStream.cpp`（CPU の部分だけ）と、写してあった `Material.cpp`、`Model.cpp`。`Source/Engine/Render/` の `RenderItemDrawer.cpp`、`OpaquePass.cpp` と、写してあった `RenderQueue.cpp`。`Source/Engine/Core/StandardRenderPasses.cpp`（枠。OpaquePass だけ足し、ほかのパスの行は 3 の段のレーンが置き換える）。`DemoMeshPass.cpp` は消した
- 3 の段の P-1 でビルドに入れた物: `Source/Engine/Scene/` の 11 本、`Scene/Components/` の 9 本（AudioListener、AudioSource、CameraComponent、Collider、LightComponent、MeshRenderer、Rigidbody、SceneViewCameraController、SkyComponent）、`Scene/Physics/` の 7 本、`Platform/Audio/` の 4 本、`Utility/` の `CodeLiteral.cpp` と `Math/` の `Ease.cpp`、`EulerAngles.cpp`、`Ray.cpp`、`ScreenProjection.cpp`、`Graphics/Resources/` の `AssetManager.cpp`、`ImageLoader.cpp`（FW11 から写し、画像の 1 辺の上限の定数を `<d3d12.h>` の物に）、`ObjParser.cpp`、`PmxParser.cpp`、`VmdParser.cpp`、`FontFace.cpp`、`FontLoader.cpp`、`SignedDistanceField.cpp`、`Graphics/Font.cpp`、`Graphics/Animation/` の `ModelMorphs.cpp`、`ModelPhysics.cpp`、`ModelSkeleton.cpp`、`MotionClip.cpp`（読み手が作る表。Jolt は使わない）、`Render/DebugDraw.cpp` と `Render/DebugLinePass.cpp`（新）、`Game/Components/` の `HopSequence.cpp`、`MouseRayProbe.cpp`、`Spinner.cpp`、`TriggerIndicator.cpp`、`Game/Scenes/DemoScene.cpp`。D3D11 の口に触っていた所は、`AssetManager.cpp` の `Mesh::Create` と `Texture::Create` の引数（`GraphicsDevice&`）と、`Font.cpp` の `WriteR8Region` / `CreateWritableR8` の引数だけ
- 3 の段のレーン R-1 でビルドに入れた物: 新しい `Source/Engine/Render/TransparentPass.cpp`（`Texture.cpp` は、口だけの物から、テクスチャを写して SRV を書く物になった）
- 3 の段のレーン T の T-1 でビルドに入れた物: `Source/ThirdParty/imgui/` の .cpp 7 本（`imgui_impl_dx12.cpp` を含む。Debug だけ）、`Source/Engine/DebugTools/` の `DebugImGuiSystem.cpp`、`ImGuiPass.cpp`、`Source/Engine/Graphics/ShaderCompiler.cpp`（新。`d3d12shader.h`）、`Source/Engine/Core/ScreenshotFiles.cpp`、`Source/Engine/Graphics/Resources/ImageWriter.cpp`
- 3 の段のレーン P の P-2 でビルドに入れた物: Jolt Physics の .cpp 130 本（設定は下の「Jolt Physics の設定」）、`Source/Engine/Graphics/Animation/` の `ModelMorphState.cpp`、`ModelPhysicsRuntime.cpp`、`ModelPhysicsWorld.cpp`、`ModelPose.cpp`、`MotionBinding.cpp`、`MotionMorphBinding.cpp`、`Source/Engine/Scene/Components/Animator.cpp`、`Source/Game/Components/` の `BoneSwing.cpp`、`MotionSwitcher.cpp`（Animator の注釈の直しのほかは、どれも FW11 の写しのまま）と、新しい `Source/Engine/Render/SkinnedDrawBindings.cpp`
- 3 の段のレーン R の R-2 でビルドに入れた物: 新しい `Source/Engine/Graphics/` の `ResourceStateTracker.cpp`、`RenderTarget.cpp`、`Source/Engine/Render/` の `RenderContext.cpp`、`ShadowPass.cpp`、`SceneTargetPass.cpp`、`PostEffectPass.cpp` と、写してあった `ShadowCascadeFitting.cpp`
- 3 の段のレーン P の P-3 でビルドに入れた物: 新しい `Source/Engine/Render/ParticlePass.cpp` と、写してあった `Source/Engine/Scene/Components/ParticleEmitter.cpp`（FW11 の写しのまま）
- シェーダーのビルド（7a から）: `EngineAssets/Shaders/` の .hlsl は、`.vcxproj` では `CustomBuild` の項目として並べるだけで、コマンドは `Directory.Build.targets` に 1 回だけ書く（Windows SDK の `dxc.exe`。`-T vs_6_6|ps_6_6|cs_6_6|ms_6_6|lib_6_6 -HV 2021 -fdiagnostics-format=msvc`、Debug は `-Zi -Qembed_debug -Od`、Release は `-O3`。入口は `-E` を付けずに DXC の既定の `main`（DXR のライブラリには入口が無く、`[shader("...")]` の関数を export する。7c-2）。Game のシェーダー（`Assets/Shaders/` の .hlsl。8h）も同じ規則でコンパイルし、出し先だけ実行ファイルの隣の `Assets/Shaders/`（`.vcxproj` に書いたフォルダの形のまま）にする。Game の .hlsl には `-I EngineAssets\Shaders` を足す（Engine の .hlsli を名前だけで include できる）。名前が `VS.hlsl` で終われば頂点、`PS.hlsl` で終わればピクセル、`CS.hlsl` で終われば計算（7c-1 の `SkinPositionsCS`）、`MS.hlsl` で終わればメッシュシェーダー（7b の `OutlineMS`、`OutlineSkinnedMS`。Bindless を使うので `ms_6_5` でなく `ms_6_6`）、`Lib.hlsl` で終われば DXR のライブラリ（7c-2 の `AmbientOcclusionLib`））。.hlsli と `dxc.exe` は `AdditionalInputs` なので、Engine の .hlsli を直すと Engine の全部（41 本。9e1c の時点）と Game の .hlsl の全部を、Game の .hlsli（`Assets/Shaders/` の下）を直すと Game の .hlsl の全部をコンパイルし直す（8h）。.hlsl を include する .hlsl（`WaterMsPS.hlsl` が `WaterPS.hlsl` を include する、など）は、ビルドの前に最初の `#include "<名前>.hlsl"` を読み、同じフォルダのその .hlsl も `AdditionalInputs` に足す（include 先を直すと、include する側もコンパイルし直す。ほかの .hlsl は作り直さない。2 つ目からの .hlsl の include と 2 段目は追わない）。ビルドのログの頭に `dxc --version` を出す。.hlsl を足すときは、`.vcxproj` と `.filters` に `CustomBuild` の行を足すだけでよい
- DirectX-Headers（`d3dx12.h`）の設定（`Directory.Build.props`）: 7c-1 までは `D3DX12_NO_STATE_OBJECT_HELPERS` を定義して `d3dx12_state_object.h` を読まなかったが、7c-2 で状態オブジェクトの補助（`CD3DX12_STATE_OBJECT_DESC`）を使うので外した（v1.616.0 の補助は WRL の `ComPtr` を使い、ATL は `D3DX12_USE_ATL` を定めたときだけなので、ATL は要らない）。include の起点は足さない
- C++ のランタイム（8 の段の 8i）: Release は静的にリンクする（`/MT`。`Directory.Build.props` の Release の `RuntimeLibrary`）。配った先の PC に VC++ の再頒布パッケージが無くても、zip を展開するだけで起動するように（`/MD` の exe は `MSVCP140.dll` などを読む）。Debug は `/MDd` のまま（配らない）。ランタイムの直し（セキュリティの修正）は、作り直して配り直すまで入らない。Jolt の .cpp も同じプロジェクトでビルドするのでそろう。exe は約 260 KB 大きくなった。配る物の確かめ（「配る（Tools/Package）」の節）が、exe が VC++ のランタイムの DLL を読まないことを見る
- デバッグ機能を組み込むかは、`Directory.Build.props` の `EngineDebugTools`（Debug 構成と Development 構成で true）の 1 か所で決める。true のときだけ `ENGINE_DEBUG_TOOLS=1` を定義し、ImGui の .cpp をビルドする（`Directory.Build.targets`）
- 構成は 3 つ（エンジン化の E0 ③）。Development は、最適化したままエディター（`ENGINE_DEBUG_TOOLS`）とアサートを使う構成で、物の多い場面をエディターで組むときや、Debug では重くて見づらい動きを見るときに使う。重さを測るのと配るのは Release、不具合を追うのと段の確かめは Debug

  | 項目 | Debug | Development | Release |
  |---|---|---|---|
  | 最適化 | なし（Jolt の .cpp だけ /O2） | /O2、関数ごとのリンク | /O2、全体の最適化（LTCG） |
  | ランタイム | /MDd | /MD（配らない） | /MT |
  | 定義 | `_DEBUG`、`ENGINE_DEBUG_TOOLS=1` | `NDEBUG`、`ENGINE_DEBUG_TOOLS=1` | `NDEBUG` |
  | エディター（ImGui の窓）とアサート | あり | あり | なし |
  | D3D12 のデバッグレイヤー | いつも | 環境変数 `FW12_D3D12_DEBUG_LAYER=1` のときだけ | なし |
  | シェーダー（DXC） | `-Zi -Qembed_debug -Od` | `-O3` | `-O3` |
  | デバッグ情報 | `/ZI`（VS のホットリロードが使える） | `/Zi` | `/Zi` |

  この README で「Debug」と書いたデバッグ機能（エディターの窓、`ENGINE_DEBUG_TOOLS` の中の物）は、断りが無ければ Development にもある。Debug 構成だけの物（最適化なし、`_DEBUG`、デバッグレイヤーをいつも入れる、`/ZI`）は、その所に書く。

- VS の C++ のホットリロード（エンジン化の E0 ④。Game を DLL にして保存で読み直す形（E4）までのつなぎ）: Debug 構成は、私たちの .cpp が `/ZI`（エディット コンティニュ）と増分のリンク（`Build/Intermediate/DirectX12_Framework/x64/Debug/` に `.ilk` と `vc145.idb` が出る）なので、Visual Studio で使える。
  - 使い方: VS で `DirectX12_Framework.sln` を開き、Debug で F5（デバッガーを付けて起動）。動かしたまま .cpp の関数の中身を直して保存し、Alt+F10（「ホット リロード」のボタン）で当てる。止めずに、次にその関数が呼ばれたときから直した形で動く
  - 当たらない直し（VS が「当てられない」と出す。その時はアプリを止めてビルドし直す）: メンバーを足す・消す（型の大きさが変わる）、仮想関数を足す、新しい .cpp、多くの .cpp が include するヘッダーの直し、Jolt の .cpp（`/Zi` なので当たらない）、シェーダー（シェーダーは F5 の読み直し。「シェーダーの読み直し（Debug）」の節）
  - Development と Release は `/Zi` で増分のリンクも無いので使えない

- 事前コンパイルするヘッダー（PCH。エンジン化の E0 ⑤）: 私たちの .cpp（`Source/ThirdParty` の外。`External/Hub` を含む）に、`Source/Pch/FrameworkPch.h` を強制の include（`/FI`）と `/Yu` で入れる（`Directory.Build.props` の `FrameworkUsePch`）。作る側の `Source/Pch/FrameworkPch.cpp`（`/Yc`）は `.vcxproj` に書かず、`Directory.Build.targets` が足す。.cpp は書き換えない（各 .cpp は今までどおり、使うヘッダーを自分で include する）
  - 中身は C++ の標準ライブラリだけ（私たちのコードで 8 回以上 include されている 25 個）。`<Windows.h>`、D3D12 と DXGI、DirectXMath は入れない（全部の .cpp に見えると、層の決まり（FW12-ARC-001・002、ADR-0003）を破ってもコンパイルが通ってしまうため）。中身を直すと、私たちの .cpp が全部コンパイルし直しになる
  - `Source/ThirdParty`（Jolt、ImGui）の .cpp には当てない
  - 当てるのは、プロジェクトのフォルダに `Source/Pch/FrameworkPch.h` があるプロジェクト（この本体と、本体を写した名前の違うゲーム）だけ（`Directory.Build.props` の `FrameworkIsEngineProject`。この版について（E0b）のビルドの情報も同じ）。同じ props を読む `Tools/MeshReduce` には当てない
  - `/p:FrameworkUsePch=false`（か、同じ名前の環境変数）で切れる。PCH が include の漏れを隠していないかを見るため、段の終わりの確かめで、切った形でも 1 回ビルドする
  - 測った値（ほかのビルドを止めて。作り直し 1 回、増分は `RenderSystem.cpp` の時刻を新しくして 2 回の平均）: Debug の作り直し 182.5 → 120.5 秒、増分 9.8 → 6.7 秒。Release の作り直し 132.2 → 105.6 秒、増分 27.3 → 19.0 秒

- `Source/ThirdParty/` の .cpp は警告を出さない（TurnOffAllWarnings。CPP-BLD-002）。私たちのコードは /W4 のまま（CI では /WX）
- Windows SDK の lib は、その関数を呼ぶ .cpp の `#pragma comment(lib, ...)` でリンクし、`.vcxproj` と `Directory.Build.props` には書かない（FW の .cpp だけを入れて別の exe を作っても、リンクが付いてくる）。VS の既定の lib（`%(AdditionalDependencies)` で入る `ole32.lib`、`shell32.lib`、`uuid.lib` など。例: `ImageLoader.cpp` の `CoCreateInstance`、`DebugImGuiSystem.cpp` の `SHGetKnownFolderPath`）は書かない。`Source/ThirdParty/` の中の pragma はそのままにする（`imgui_impl_dx12.cpp` の `d3dcompiler`）。`ShaderCompiler.cpp` の `dxcompiler.lib` は `ENGINE_DEBUG_TOOLS` の中なので Debug と Development だけ。私たちの .cpp がどの lib をリンクしているかは `git grep -n "pragma comment(lib" -- Source ':!Source/ThirdParty'` で探す
- Jolt Physics の設定（`Directory.Build.props` と `Directory.Build.targets`）
  - include の起点に `Source/ThirdParty/JoltPhysics` を足す（Jolt は自分のヘッダーを `<Jolt/...>` で include する）。私たちのコードは、ほかと同じく `Source/` から `"ThirdParty/JoltPhysics/Jolt/Jolt.h"` と書く（CPP-HDR-003）
  - JPH_ の定義は `Directory.Build.props` の 1 か所に置き、全部の .cpp に付ける。定義は型の形を変えるので、Jolt の .cpp と、Jolt を include する私たちの .cpp で食い違うと、リンクの誤りか起動時の止まりになるため（Jolt の `VerifyJoltVersionID()` で食い違いを確かめられる）。全部の構成で `JPH_OBJECT_LAYER_BITS=32`（PMX の剛体の 16 のグループと 16 のマスクを、1 つの層の値に詰める）。Debug 構成だけ `JPH_ENABLE_ASSERTS`（`EngineDebugTools` が true の構成。ENGINE_ASSERT が効く構成と同じ）。`JPH_DEBUG_RENDERER`、`JPH_PROFILE_ENABLED`、`JPH_FLOATING_POINT_EXCEPTIONS_ENABLED`、`JPH_OBJECT_STREAM`、`JPH_DOUBLE_PRECISION`、`JPH_CROSS_PLATFORM_DETERMINISTIC` は付けない。CPU の命令の設定（/arch）も足さない（x64 の既定の SSE2 のまま）
  - Jolt の .obj は、1 つのフォルダ（`Build/Intermediate/DirectX12_Framework/x64/<構成>/ThirdParty/JoltPhysics/`）にまとめる（`Directory.Build.targets` の `ObjectFileName`）。中間のフォルダは平らなので、そのままだと Jolt の `Physics/PhysicsSystem.cpp` と私たちの `Scene/Physics/PhysicsSystem.cpp` の .obj がぶつかるため（Jolt 以外の .cpp どうしには同じ名前が無い。.cpp を足すときは名前を重ねない）
  - Debug 構成でも、Jolt の .cpp だけは最適化する（`Directory.Build.targets` で、その項目だけ /O2。/O2 と一緒に使えない /RTC1 と /ZI は、その項目だけ外して /Zi にし、Just My Code も外す）。最適化しない Jolt では、剛体 306、ジョイント 333 のモデルの揺れものが、60 Hz の 1 フレームに約 72 ms（解きの反復が Jolt の既定（速度 10 回、位置 2 回）のときに測った値。反復を増やした形では、さらにかかる）かかり、Debug 構成で動かすと絵がかくつくため（最適化すると、反復を増やした形で約 11 ms。どちらもポーズの計算を含む）。ランタイムの選び（/MDd）と定義（`_DEBUG`、`JPH_ENABLE_ASSERTS` など）は変えない（`_ITERATOR_DEBUG_LEVEL` と型の形を、私たちの .cpp とそろえたままにする）。Jolt の中を Debug でたどると、最適化で消えた変数が見えないことがある
  - Jolt の .cpp の警告は、ほかの `Source/ThirdParty/` と同じく出さない。そのほかの設定（C++20、準拠モード、/sdl、/utf-8、例外と RTTI）は、私たちの .cpp と同じにする（1 つの exe の中で混ぜない）
  - Jolt を include する私たちの .cpp は /W4 のまま（CI では /WX）。Jolt のヘッダーが警告を閉じるのは Jolt の名前空間の中だけなので、私たちのコードで出る警告は、私たちの側で手当てする。C4324（16 バイトにそろえる型による詰め物）は、Jolt の型（`Vec3`、`Quat`、`Mat44`、`PhysicsSystem` など）を値でメンバーに置かず、`std::unique_ptr` か `std::vector` で持つ。C4100（Jolt の仮想関数を上書きしたときの使わない引数）は `[[maybe_unused]]` を付ける（CPP-BLD-002）。上の 2 つで消えない警告が出たら、その .cpp で手当てし、理由をコメントに書く。手当ての形は、出た警告で決める（Jolt の include を `JPH_SUPPRESS_WARNING_PUSH`、`JPH_SUPPRESS_WARNINGS`、`JPH_SUPPRESS_WARNING_POP` で囲む形は、include の中で出る警告には効くが、私たちの関数の中で出る警告（コード生成の警告など）には効かない見込み。推測）
- .cpp を並べてコンパイルする（`Directory.Build.props` の `UseMultiToolTask` と `FrameworkCompileProcesses`）: MSBuild の MultiToolTask で、設定の違う .cpp（Jolt、ImGui、私たちのコード）も 1 つの列に入れ、cl.exe を同時に 8 本まで回す（/MP は使わない。/MP は設定が同じ .cpp の組の中でしか並ばない）。8 にするのは、ビルドを 2 つ同時に回したとき（cl.exe 16 本）にもメモリ不足（C1060）にならない数だから。作り直しは、Debug が約 155 秒、Release が約 105 秒（並べない形では約 600 秒と約 450 秒。論理 CPU 20、メモリ 32 GB の PC で、1 本だけで回した値）。本数は `/p:FrameworkCompileProcesses=<数>` で替えられる（Visual Studio の「C++ の同時コンパイルの最大数」より、こちらが先）
- Release のリンクは、Visual Studio の既定（x64 で `WholeProgramOptimization` が true）のまま `/LTCG:incremental`（中間の `.iobj` を使い、変わった関数だけコード生成し直す）。1 ファイルを直したときの Release の増分ビルドは約 15〜20 秒で、ほとんどがリンク
- `Source/ThirdParty/` は整形しない（`Source/ThirdParty/.clang-format` の `DisableFormat`）。保存したときに行末の空白などを変えないように、`Source/ThirdParty/.editorconfig` も置いている
- Game の資産（`Assets/` の下のファイル）は、ビルドのときに実行ファイルの隣の `Assets/`（`Build/x64/<構成>/Assets/`）に、フォルダの形のまま写す（`Directory.Build.targets` の `CopyFileToFolders`。AssetManager はそこを読む）。資産を足しても `.vcxproj` は直さない（足しただけでも、Visual Studio の F5 のビルドで写る）。説明の `*.md`（`Assets/README.md` など）と、Game のシェーダーの元（`Assets/Shaders/` の .hlsl と .hlsli。規則が .cso を出す。8h）は写さない。写すのは変わったファイルだけで、`Assets/` から消したファイルは出力に残る（リビルドでも消えない。要らなければ手で消す）。コミットしない `Assets/Private/` の中も、ほかの資産と同じく写る（Release も）。出力のフォルダはそのまま人に渡さず、「配る（Tools/Package）」の節の台本で作った zip を渡す（台本は `Assets/Private` を入れない。FW12-AST-001、FW12-AST-002）

## 配る（Tools/Package）

ゲームを人に渡すときは、`Tools/Package/Package-Release.ps1` で作った zip を渡す（ビルドの出力のフォルダをそのまま渡さない。出力には `Assets/Private` の素材と Debug の物も写っているため。規範は FW12-AST-002）。台本は Release をビルドし、配る物だけを `Build/Package/<kGameName>_<kGameVersion>/` に集めて確かめ、同じ名前の zip にする（8 の段の 8i）。

- 回し方: エクスプローラーで `Tools/Package/Package-Release.cmd` をダブルクリックする（終わると中身の一覧と zip の場所が出て、キーを待つ）。PowerShell からは `powershell -NoProfile -ExecutionPolicy Bypass -File Tools\Package\Package-Release.ps1`（`-ExecutionPolicy Bypass` はその回だけで、PC の設定は変えない）。要る物は Visual Studio（C++ の道具。台本は `vswhere.exe` で探す）と Git for Windows（PATH）。引数は次のとおり
  - `-AllowDirty`: 追跡しているファイルに直しがあっても作る（試しに配るときだけ。版の印に `+dirty` が付く）
  - `-SkipBuild`: ビルドせず、今の `Build/x64/Release` を使う（出力が今のコミットのビルドかは確かめない。`README.txt` の版の印は HEAD のままなので、ソースを直した後は付けない。付けると注意の行が出る）
  - `-CheckFolder <フォルダ>`: 集めたフォルダの確かめ（下の「入れない物」、要る物、exe が読む DLL）だけを回す
  - `-OutputRoot <フォルダ>`: 集める先と zip の置き場所（既定は `Build/Package`）。その下の `<kGameName>_<kGameVersion>/` と `<kGameName>_<kGameVersion>.zip` は、消して作り直す
- 名前と版: `Source/Game/GameVersion.h` の `kGameName`（ファイルとフォルダの名前。英数字と `_` `-` `.` だけで、`.` で始めず `.` で終えない。Windows は名前の終わりの `.` を落とすため）、`kGameTitle`（窓の題名。日本語も使える）、`kGameVersion`（版）。台本はこの 3 行を読む。配る exe は `<kGameName>.exe`、設定とセーブの置き場所は `%LOCALAPPDATA%\<kGameName>\`（「セーブとロード」の節）。配り直すときは `kGameVersion` を上げる
- 手順: 作業ツリーの確かめ → NOTICES の抜けの確かめ → Release のビルド（`/p:CI=true`。警告もエラー）→ 集める → 確かめ → zip → 中身の一覧（パスと大きさ、入れなかった物の数）

| 配る物 | 元 |
|---|---|
| `<kGameName>.exe` | `Build/x64/Release` の exe（名前を替える） |
| exe の隣の DLL（8i の後は無い） | exe が読む DLL（`dumpbin /dependents`）のうち、出力の隣にある物（ゲームが DLL のライブラリを足したとき用。出力に残った古い DLL は、exe が読まないので写さない） |
| `EngineAssets/Shaders/*.cso` | git が追跡している `EngineAssets/Shaders/*{VS,PS,CS,MS,Lib}.hlsl` ごとの、出力の .cso |
| `Assets/` | git が追跡している `Assets/` のファイル（作業ツリーの物）から、`Private/`、説明の `*.md`、Game のシェーダーの元（.hlsl と .hlsli）を除いた物。Game のシェーダーは .hlsl ごとに出力の .cso |
| `NOTICES.txt` | ゲームの `Source/Game/Package/Notices.txt`、無ければ `Tools/Package/Notices.txt`（`#` の行を除き、BOM 付き UTF-8 と CRLF にする） |
| `README.txt` | ゲームの `Source/Game/Package/ReadMe.txt`、無ければ `Tools/Package/ReadMe.txt`（起動のしかた、動作環境、操作、設定の場所、版） |

- ゲームの雛形（2026-11-28。Game00 の 9g5 の問 3）: `Tools/Package/` は Engine の写し（ゲームの `FRAMEWORK_LOCK.json` の `paths`）なので、ゲームはそこを直さずに、`Source/Game/Package/ReadMe.txt` と `Source/Game/Package/Notices.txt` に自分の文（そのゲームの操作、素材の節など）を置く。台本は 1 本ずつ、ゲームの物があればそれを、無ければ `Tools/Package/` の物を使い、どちらを使ったかを `雛形: NOTICES.txt ← …、README.txt ← …` の 1 行で出す。中の差し込み（`{GameTitle}` など）と `#` の行を除く扱いと保存の形（UTF-8）は `Tools/Package/` の物と同じ。NOTICES の抜けの確かめも使う方の `Notices.txt` に当てるので、ゲームの `Notices.txt` にも外部のライブラリの項目を残す

- 入れない物（集めた後に見つかったら、全部を並べて止まる）: `Assets/Private/` の下、`*.pdb` などのビルドの途中の物（`.ilk`、`.exp`、`.lib`、`.iobj`、`.ipdb`）、シェーダーの元（`.hlsl`、`.hlsli`）、説明の `*.md`、`*.log`、`dxcompiler.dll` と `dxil.dll`（Debug と Development のシェーダーの読み直しの物）、`imgui.ini`、`settings.json`、`Screenshots/`、`UserData/`、`EngineAssets/Editor/` の下（Debug の道具の絵。8c-2c）。資産は git が追跡しているファイルから集めるので、`Assets/Private` の素材（追跡しない）と、ビルドの出力に残った消した資産の古い写しは、もともと入らない（この確かめは最後の守り）
- 止まるとき: `GameVersion.h` の 3 行が読めないか名前の決まりに合わない、`Notices.txt` と `ReadMe.txt` と `GameVersion.h` が UTF-8 で読めない（UTF-8 で保存し直す）、`Assets` に追跡していないファイルがある（`git add` するか消す。`-AllowDirty` でも止まる）、追跡しているファイルに直しがある（コミットするか `-AllowDirty`）、NOTICES の抜け、ビルドの失敗、.cso が無い（`.vcxproj` に足していない .hlsl）、入れない物がある、exe か配る DLL が、VC++ のランタイムの DLL か、Media Foundation の DLL（8g。import すると、Media Foundation の無い PC で起動しなくなる。解き手が手で読む）か、配る物にも Windows にも無い DLL を読む
- C++ のランタイム: Release は C++ のランタイムを静的にリンクする（`/MT`。「ビルドの設定」）ので、配った先の PC に VC++ の再頒布パッケージは要らない（`/MD` の exe は `MSVCP140.dll` などを読み、ツールセット v145 の版の再頒布パッケージが無い PC では起動しない）。exe が読む DLL が VC++ のランタイムを読んでも同じなので（8i のレビューで、そうだった `WinPixEventRuntime.dll` をやめた）、台本は、exe と配る物の頭の DLL が読む DLL が、VC++ のランタイムでなく、配る物か Windows（`System32`）にあることを確かめる。8i の後の Release の exe が読むのは Windows の DLL だけ
- NOTICES の保ち方: 外部のライブラリ（FW12-LIB-001）を足したら、同じコミットで `Tools/Package/Notices.txt` に項目（名前、URL、使い方、`対象: <パス>` の行、許諾文の原文）を足す。Release でビルドしないライブラリは `# Release に入らない: <パス>` の行に書く。台本は `Source/ThirdParty` のフォルダの全部が、`対象:` か `# Release に入らない:` のどちらか 1 つにあることを確かめ、足りない物と余る物を並べて止まる（許諾文の中身は見ない）。表示を求める素材（`Assets/README.md` の表の、自作でない物。CC BY など）を足したら、同じコミットで `Notices.txt` に項目を足す（台本は確かめない）
- zip: 中の頭のフォルダは `<kGameName>_<kGameVersion>/` で、名前の区切りは `/`（`System.IO.Compression.ZipArchive` でファイルごとに入れる。PowerShell 5.1 の `Compress-Archive` と `ZipFile.CreateFromDirectory` は、区切りを `\` にする。8i で確かめた）
- 壊して確かめた物（8i。どれも確かめた後に戻した）:
  - `Assets/Private/` に素材（無視されるファイル）を置いて回す: 配る物に入らず、一覧の `入れなかった物: Assets/Private の下の素材 1 個（git が無視している物）` に数が出る
  - 集めたフォルダの写しに `Assets/Private/x.png`、`<名前>.pdb`、`dxil.dll`、`imgui.ini`、`Screenshots/a.png` を置いて `-CheckFolder`: `配る物の確かめで止まった（7 件。FW12-AST-002）` と、フォルダとファイルごとの `入れない物: …` の 7 行で止まる
  - `Assets/Textures/` に追跡していない png を置く: `-AllowDirty` を付けても `Assets に、追跡していない（無視もされていない）ファイルがある。…` とその名前で止まる
  - Game の .cpp に使わない変数を足して回す: `/p:CI=true` のビルドが `warning C4189` と `error C2220` で失敗し、`ビルドが失敗した（終わりのコード 1）` で止まる
  - 集めたフォルダの写しの exe を、`/MD` でビルドした前の exe に替えて `-CheckFolder`: `exe が VC++ のランタイムの DLL を読む: MSVCP140.dll` と、同じ形の `MSVCP140_ATOMIC_WAIT.dll`、`VCRUNTIME140_1.dll`、`VCRUNTIME140.dll` の 4 行で止まる
  - （8g）exe を、Media Foundation を普通に import する試しの exe に替えて `-CheckFolder`: `Media Foundation の DLL を import している: MFPlat.DLL` と `MFReadWrite.dll` の 2 行で止まる。DLL を手で読む試しの exe では通る
  - `GameVersion.h` の `kGameVersion` を `0.2.`（`.` で終わる値）にする: `GameVersion.h の kGameVersion（0.2.）は、ファイルの名前に使えない（英数字と _ - . だけ。. で始めず、. で終えない）` で止まる（Windows は名前の終わりの `.` を落とすので、通すと zip の中の名前が 1 字ずれて崩れる）
  - `Tools/Package/ReadMe.txt` を CP932 で保存する: `UTF-8 として読めない（UTF-8 で保存し直す）: …\Tools\Package\ReadMe.txt` で止まる（通すと、化けた README.txt を配る）
- 簡易にしているところ: コードの署名、インストーラー、差分の更新、配る所（ストアなど）への登録は無い。exe が読む DLL の確かめは、この PC の `System32` にあるかを見るだけ。展開先が書き込めないときは、F9 の絵（exe の隣の `Screenshots/`）が撮れない

## 素材の道具（Tools/MeshReduce）

写真から作った重いモデル（GLB か glTF）を、ゲームで使える重さの GLB に軽くするコンソールの道具（2 本目のゲームの素材のために作った。FT）。節の変換の焼き込み、向きと実寸の直し（写真のモデルに入っている色と大きさの見本の立方体で合わせる）、溶接、テクスチャの枚のまとめと島の色のにじませ、Engine の簡略化（`Engine::SimplifyMeshIndices`。継ぎ目の上の頂点も動かし、足す頂点の UV は島の範囲へ寄せる）での三角形の削減、画像の縮小、材質の PBR 化をして、1 つの GLB（節とメッシュの名前は `<名前>_LOD0`。LOD の名前の約束の段 0。約束と、それを段に分けて読む glTF の読み手は DOD-2a の ⑤ で、LodGroup は名前を読まない）を書く。使い方、設定、1 回の実行の段、読める入力と断る物は `Tools/MeshReduce/README.md`。

- ビルド: 道具だけのソリューション `Tools/MeshReduce/MeshReduce.sln`（本体の sln には入れない）。出力は `Build/Tools/MeshReduce/x64/<構成>/MeshReduce.exe`（配る台本 `Tools/Package` は集めない）。外部のライブラリは使わず、Engine の部品（JSON、画像の読み、簡略化など）を入れる。GPU は使わない
- 回し方: `MeshReduce.exe <入力.glb> <出力.glb> --triangles <数>`（1 つ）、`MeshReduce.exe --jobs <表.json>`（表のモデルをまとめて）、`MeshReduce.exe --info <入力.glb>`（中身を調べるだけ）。`--preview <絵.png>` で、元と軽くした形を同じ向きから描いた見比べの絵も書く

## ライセンス

All rights reserved。`Source/ThirdParty/` の外部のライブラリは、それぞれのライセンスに従う（「外部のライブラリ」の表）。配る物は `Tools/Package/Package-Release.ps1` で作り、`NOTICES.txt` は `Tools/Package/Notices.txt` から作る（「配る（Tools/Package）」の節）。
