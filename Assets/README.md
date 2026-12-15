# Assets

Game の資産（テクスチャ、モデル、シェーダーなど）を置くフォルダ。ビルドすると、このフォルダの下のファイル（`*.md` と、`Shaders/` の .hlsl と .hlsli を除く）が、実行ファイルの隣の `Assets/` に、フォルダの形のまま写る（`Directory.Build.targets`。`Shaders/` の .hlsl は DXC でコンパイルして、出力の `Assets/Shaders/` の下に、.hlsl と同じフォルダの形で `<名前>.cso` を出す）。Engine の口の詳しい使い方は、`Docs/Framework/README.md`（写した FW12 の README）にある。

この文書は FW12 の `Assets/README.md` を写して、見本の資産の行を外した物（F1）。

## 置き方と読み方

- 種類ごとにフォルダを分ける（例: `Textures/`、`Models/<名前>/`）
- Scene の `OnLoad` で、このフォルダからの相対パスで読む（例: `GetServices().GetAssetManager().LoadTexture("Textures/<名前>.png")`、`LoadModel("Models/<名前>/<名前>.glb", m_pbrShader)`）。先頭に `Assets/` は付けない
- 区切りは `/` でも `\` でもよい。英字の大文字と小文字は区別しない
- コミットする素材のファイル名とフォルダ名は ASCII にする。日本語にするなら、パスを `u8"..."` で書く（`Private/` の中のファイル名は、元の名前のままでよい。`Private/README.md`）。`.mtl` に書いたテクスチャの名前は、`.mtl` を UTF-8 で書けば ASCII でなくてもよい
- テクスチャとして読めるのは、Windows の WIC が読める形式（PNG、JPEG、BMP など）
- 音は WAV（PCM か 32 ビットの浮動小数、モノラルかステレオ）と、Windows の Media Foundation で解ける MP3、FLAC、M4A（AAC）、WMA（モノラルかステレオ。拡張子で、WAV の読み手か Media Foundation かを分ける）。`Sounds/` に置き、`LoadSound` で読む（OGG は読めないので、WAV か MP3 にしてから置く）。ループする音は、WAV か FLAC にするか、LAME のタグの付いた MP3 にする（タグの数が中身と合えば、頭と終わりの余りを切るので、つなぎ目に無音が入らない。合わなければ、切らずに Warn が出る。タグの無い MP3 は切らない。`Docs/Framework/README.md` の「サウンド」の節）
- モデルは OBJ、PMX、glTF（`.gltf` と `.bin`、`.glb`）（拡張子で決める）。OBJ は `.obj` と `.mtl` を同じフォルダに置く。`LoadModel` は `.mtl` の色（`Kd`）とテクスチャ（`map_Kd`）も読み、材質ごとに Material を作る。`LoadMesh` は形だけを読み（`.obj` も `.pmx` も glTF も）、`.mtl` と PMX と glTF の材質は使わない（Material は Scene のコードで作って付ける）
- モデルは `Models/<名前>/` に、モデルの本体と、そのモデルだけが使うテクスチャをまとめる。Blender の書き出しでは Path Mode を Relative にし、テクスチャをこのフォルダの中に置く（ルートの付いたパスは読めない）
- glTF は、`.glb`、または `.gltf` と `.bin` を `Models/<名前>/` に置く。外の画像は `.gltf` のフォルダからの相対パスで指し（`Assets` の中に留まる物だけ）、`.glb` と data: の URI に埋め込んだ画像（PNG と JPEG）も読む。`LoadModel` は glTF の材質の値（基本色、金属と粗さ、法線マップ、遮蔽、発光、alphaMode と alphaCutoff、両面）を Material に写す（`Docs/Framework/README.md` の「モデル（glTF）」。Blender の書き出しの設定もそこに書いてある）
- `LoadModel` は、OBJ と PMX では、テクスチャにアルファが 255 でない画素が 1 つでもある材質を、混ぜて描く（`AlphaMode::Blend`。glTF は材質の `alphaMode` が決める）。透かさないテクスチャは、島の外（UV の無い所）もアルファを 255 にして保存する（アルファの要らない画像は RGB で保存する）
- このフォルダから消したファイルは、出力の `Assets/` に残る（リビルドでも消えない）。要らなければ手で消す
- Game のシェーダーは `Shaders/` に .hlsl（と .hlsli）で置き、`.vcxproj` に `CustomBuild` の項目として並べる（Engine の `EngineAssets/Shaders/` と同じ決まり。名前の終わりが `VS.hlsl` なら頂点、`PS.hlsl` ならピクセル）。ビルドが DXC でコンパイルして、出力の `Assets/Shaders/` の下に .hlsl と同じフォルダの形で `<名前>.cso` を出す（元の .hlsl と .hlsli は写さない）。Engine の .hlsli（`Common.hlsli`、`PbrPixel.hlsli` など）を名前だけで `#include` できる。Scene のコードでは、`Engine::ShaderDesc`（VS と PS の .hlsl の `Shaders/` からの相対パス。Engine の標準の .hlsl は `EngineAssets/Shaders/LitVS.hlsl` のように指す）を `LoadShader` に渡して `Shader` にし、Material に渡して描く（読めなければ nullptr。Material に渡さない）。register と cbuffer は書き足さず（Engine の 1 本のルートシグネチャの表に従う）、Game の値は `Material::SetCustomParameter`（`g_custom`）で渡す。詳しくは `Docs/Framework/README.md` の「Game のシェーダー（Assets/Shaders）」

## 素材の出どころ

コミットする素材を足したら、同じコミットで、この表に 1 行足す（FW12-AST-001）。コミットしてよいのは、自作の素材と、規約が再配布を許す素材だけ。

- 規約が再配布を許さない素材と、許すかが分からない素材は、この表に書かずに `Private/<名前>/` に、元の規約の文書と一緒に置く（git の対象から外れる。置き方と注意は `Private/README.md`）
- 音（`Sounds/`）は例外（GameDevHub の `Projects/DirectX12_Game01/project-rules.md` の「当てない FW12-*」で、FW12-AST-001 の前半を音に当てない）: このリポジトリは非公開なので（2026-11-27 のユーザーの答え。計画 plan_sounds.md の S8）、規約が素材単体の再配布を許さない音（効果音ラボ、OpenTracks）と、継承の条件のある音（Wikimedia Commons の CC BY-SA 4.0）もコミットして、この表に書く。配るときは、音のファイルを取り出せない形にまとめる。CC BY-SA 4.0 の音は、クレジットを付け、加工した音にも同じライセンスを付ける。
- 音の出どころと規約は、ユーザーが渡した候補の一覧（2026-11-27）に書いてあった事だけを書く。どの音も、元のファイル（ユーザーの資産のフォルダ `Desktop/Assets/Sounds/Game01/`）の写しを LT の `make_sounds_game01.py`（Blender の音の読み手）で切り出し、48 kHz・16 bit・モノラルの WAV にした（タイトルの曲だけ、モノラル 48 kbps の MP3）。ループは終わりを頭に重ねてつないだ。
- 大きなファイルに気をつける。GitHub は、50 MiB を超えるファイルを push すると警告し、100 MiB を超えると断る。一度 push したファイルは、消すコミットを足しても履歴に残る
- 素材の表（出どころ、規約、配れるか）の全体は、GameDevHub の `Projects/DirectX12_Game01/Design/assets.md` に置く。ここには、このリポジトリにコミットした物だけを書く

| ファイル | 作り方か入手元 | ライセンス |
|---|---|---|
| `Valley/valley_*.r32`・`.r8`・`.rg32`・`valley_meta.json`・`valley_rocks.json`（大岩の場所） | 自作。`Prototypes/Valley/export_valley.js` が、谷の試作の形と焼いた流れを書き出した物。`valley_height.r32` だけは、書き出した後に、滝の幕が滝つぼまで届くように、落ち口の先の 18 点を下げた（LT の `planf/carve/carve_write.py`）。試作から書き出し直すと、この 18 点は元に戻るので、同じ式の道具（入力の SHA を書き出し直した物に替えた写し。川を深くした時は LT の `planf/river_requests_20261210/tools/carve_write_r12.py`、水際の坂を入れた時は `planf/river_walk_20261211/tools/carve_write_w.py`）で削り直してから水を焼き直す | 自作 |
| `Valley/valley_water_settled.bin`（落ち着いた川の水。約 0.27 MB） | 自作。LT の TestsG01 の `--bake-water` が、浅い水の計算（`RiverShallowWater`）を谷から落ち着くまで（川を深くした後は 1,800 秒。`--f0-seconds=2400` で上限を上げて回す）進めて、水のある枡だけを書いた物。谷・入口・入れる水の量・計算の式を変えたら焼き直す（TestsG01 の確かめが落ちる） | 自作 |
| `Models/Iwana/Iwana.glb`（ニッコウイワナ） | ffish.asia / floraZia.com の写真のモデル（Sketchfab。CC0）を、FW12 の `Tools/MeshReduce` で軽くした物（約 69 万 → 2.5 万の三角形、約 18 cm） | CC0 |
| `Models/Fish/Yamame.glb`・`Kawamutsu.glb`・`Takahaya.glb`（ヤマメ・カワムツ・タカハヤ） | ffish.asia / floraZia.com の写真のモデル（Sketchfab。CC0。手元に取ってあった物。ヤマメ 9a2afe1e、カワムツ 5be6847e、タカハヤ 94ba1065）を、FW12 の `Tools/MeshReduce` で軽くした物（2〜2.5 万の三角形。2026-11-27） | CC0 |
| `Models/Camp/*.glb`（キャンプの道具 13 個） | 自作（ユーザーが作った物）。`03_Armrest_chair.glb`（10 万 → 3 万の三角形）と `09_Woven_rattan_basket.glb`（6.4 万 → 3.2 万）は、FW12 の `Tools/MeshReduce` で軽くした | 自作 |
| `Textures/Terrain/ForestFloor_*.jpg`（森の床） | ambientCG の「Ground 023」（Ground023。https://ambientcg.com/a/Ground023）の 2K-JPG を、LT の `pack_terrain_textures.ps1` で 1024 の色・法線（GL）・詰めた絵（R 遮蔽、G 粗さ、B 高さ）にした物（2026-11-24 取得） | CC0 |
| `Textures/Terrain/Soil_*.jpg`（土） | Poly Haven の「Brown Mud 02」（brown_mud_02。https://polyhaven.com/a/brown_mud_02）の 2K の jpg を、同じ道具で縮めて詰めた物（2026-11-24 取得） | CC0 |
| `Textures/Terrain/Pebbles_*.jpg`（川原の小石） | Poly Haven の「Clean Pebbles」（clean_pebbles。https://polyhaven.com/a/clean_pebbles）を、同じ形にした物（2026-11-24 取得） | CC0 |
| `Textures/Terrain/MossBright_*.jpg`（明るい苔） | ambientCG の「Moss 002」（Moss002。https://ambientcg.com/a/Moss002）を、同じ形にした物（2026-11-24 取得） | CC0 |
| `Textures/Terrain/MossDeep_*.jpg`（濃い苔） | ambientCG の「Ground 037」（Ground037。https://ambientcg.com/a/Ground037）を、同じ形にした物（2026-11-24 取得） | CC0 |
| `Textures/Terrain/RockFace_*.jpg`（岩肌） | ambientCG の「Rock 020」（Rock020。https://ambientcg.com/a/Rock020）を、同じ形にした物（2026-11-24 取得。初めの Rock Face 03 は色がオレンジがかっていたので替えた） | CC0 |
| `Textures/Terrain/MossyRock_*.jpg`（苔むした岩） | Poly Haven の「Mossy Rock」（mossy_rock。https://polyhaven.com/a/mossy_rock）を、同じ形にした物（2026-11-24 取得） | CC0 |
| `Sounds/RiverLoop.wav`（川のざわめき。10 秒のループ） | 入手（Pixabay）。「Small Gentle Stream – LOOP」BlenderTimer。https://pixabay.com/sound-effects/film-special-effects-small-gentle-stream-loop-514373/ | Pixabay Content License |
| `Sounds/StepSoil1〜4.wav`（足音・土） | 入手（freesound 869612）。「Forest footsteps, dirt, grass, leaves」camdenavenue。https://freesound.org/people/camdenavenue/sounds/869612/ 。大きい 4 歩を切り出す | CC0 |
| `Sounds/StepStone1〜4.wav`（足音・川原の石） | 入手（freesound 779885）。「Footsteps wearing walking shoes on gravel」felix.blume。https://freesound.org/people/felix.blume/sounds/779885/ 。4 歩を切り出す | CC0 |
| `Sounds/StepWater1〜4.wav`（足音・浅瀬） | 入手（freesound 810481）。「Shallow River Footsteps」Webb-n-Flow。https://freesound.org/people/Webb-n-Flow/sounds/810481/ 。4 歩を切り出す | CC0 |
| `Sounds/StepLeaves1〜4.wav`（足音・落ち葉） | 入手（freesound 833013）。「Footsteps through Leaves」JoelMcDaniel。https://freesound.org/people/JoelMcDaniel/sounds/833013/ 。4 歩を切り出す | CC0 |
| `Sounds/CastWhoosh.wav`（竿を振る） | 入手（freesound 853287）。「Casting Fishing Rod for Game Fishing SFX」el_boss。https://freesound.org/people/el_boss/sounds/853287/ 。風切りを切り出す | CC0 |
| `Sounds/FloatPlop.wav`・`NibbleTick.wav`・`BitePlop.wav`（浮きの着水・つつき・本当たり） | 入手（効果音ラボ）。「水滴3」「水滴1」「水面に石投げ1」。https://soundeffect-lab.info/sound/various/ | 効果音ラボの規約（商用無料、クレジット任意、加工した素材を含め素材単体の再配布は禁止） |
| `Sounds/ReleaseSplash.wav`（魚を放す） | 入手（freesound 507094）。「Fish Splashing Release 1」paulprit。https://freesound.org/people/paulprit/sounds/507094/ 。水しぶきを切り出す | CC0 |
| `Sounds/FishSplash1・2.wav`（巻いている間に魚が跳ねる） | 入手（freesound 507092）。「Fish Jumping Splash 1」paulprit。https://freesound.org/people/paulprit/sounds/507092/ 。跳ねた所を 2 つ切り出す | CC0 |
| `Sounds/ReelLoop.wav`（リールを巻く。2 秒のループ） | 入手（freesound 466205）。「FishingReel.wav」Harrisando。https://freesound.org/people/Harrisando/sounds/466205/ | CC0 |
| `Sounds/FireCrackle.wav`（たき火。10 秒のループ） | 入手（freesound 558967）。「Campfire Loop」Nox_Sound。https://freesound.org/people/Nox_Sound/sounds/558967/ | CC0 |
| `Sounds/FireSizzle.wav`（雨がたき火に当たる。6 秒のループ） | 入手（freesound 870180）。「Water Poured onto a Burning Fireplace」bassimat。https://freesound.org/people/bassimat/sounds/870180/ | CC0 |
| `Sounds/BirdsMorning.wav`（朝の小鳥。10 秒のループ） | 入手（freesound 723913）。「Forest birds – ambient seamless loop」Magnesus。https://freesound.org/people/Magnesus/sounds/723913/ | CC0 |
| `Sounds/DayBird1・2.wav`（昼に時々鳴く鳥。4 秒ずつ） | 入手（効果音ラボ）。「軽井沢の野鳥たち1」「軽井沢の野鳥たち2」。https://soundeffect-lab.info/sound/environment/ | 効果音ラボの規約 |
| `Sounds/Woodpecker1・2.wav`（遠くのキツツキ。2.5 秒ずつ） | 入手（freesound 847353）。「Woodpecker drumming」kvgarlic。https://freesound.org/people/kvgarlic/sounds/847353/ | CC0 |
| `Sounds/InsectsNight.wav`（秋の夜の虫。9.4 秒のループ） | 入手（freesound 521843）。「Outdoors Night CricketsLoop」MrFossy。https://freesound.org/people/MrFossy/sounds/521843/ | CC0 |
| `Sounds/KajikaFrog.wav`（カジカガエル。10 秒のループ） | 入手（Wikimedia Commons）。「Buergeria buergeri.ogg」リトルスター。https://commons.wikimedia.org/wiki/File:Buergeria_buergeri.ogg 。OGG を WAV に直し、10 秒を切り出してつないだ（加工した音） | CC BY-SA 4.0（クレジット: リトルスター／Wikimedia Commons。この加工した音も CC BY-SA 4.0） |
| `Sounds/OwlHoot.wav`（夜のフクロウ） | 入手（freesound 465697）。「Owl Hoot」Breviceps。https://freesound.org/people/Breviceps/sounds/465697/ | CC0 |
| `Sounds/RainLoop.wav`（外の雨。10 秒のループ） | 入手（freesound 167034）。「Light Rain」soundrecorder7。https://freesound.org/people/soundrecorder7/sounds/167034/ | CC0 |
| `Sounds/RainOnTarp.wav`（タープを打つ雨。10 秒のループ） | 入手（freesound 141440）。「rain on a tarp」freezound5。https://freesound.org/people/freezound5/sounds/141440/ | CC0 |
| `Sounds/WindTrees.wav`（森を抜ける風。10 秒のループ） | 入手（freesound 546759）。「Wind Trees Leaves Moderate Loop」Nox_Sound。https://freesound.org/people/Nox_Sound/sounds/546759/ | CC0 |
| `Sounds/WaterfallBig.wav`（大きい滝。10 秒のループ） | 入手（freesound 274259）。「Waterfall Loop」kwahmah_02。https://freesound.org/people/kwahmah_02/sounds/274259/ | CC0 |
| `Sounds/WaterfallSmall.wav`（小さな滝。10 秒のループ） | 入手（効果音ラボ）。「滝2」。https://soundeffect-lab.info/sound/environment/ | 効果音ラボの規約 |
| `Sounds/TentZipper.wav`（テントのファスナー） | 入手（freesound 569540）。「Zipper Zipping Slow」bmacphail。https://freesound.org/people/bmacphail/sounds/569540/ | CC0 |
| `Sounds/ChairCreak.wav`（椅子のきしみ） | 入手（freesound 732163）。「Creaky Chair Sit」LewisEmmott5。https://freesound.org/people/LewisEmmott5/sounds/732163/ | CC0 |
| `Sounds/PageTurn.wav`（手帳をめくる） | 入手（freesound 151220）。「Page Turn (1)」OwlStorm。https://freesound.org/people/OwlStorm/sounds/151220/ | CC0 |
| `Sounds/FlashlightOn.wav`・`FlashlightOff.wav`（懐中電灯） | 入手（freesound 840297）。「Flashlight Switch (On/Off)」EskildNP。https://freesound.org/people/EskildNP/sounds/840297/ 。2 つのクリックを切り出す | CC0 |
| `Sounds/TitleTheme.mp3`（タイトルの曲。2 分 24 秒） | 入手（OpenTracks）。「Riverside House」。https://opentracks.com/bgm/detail/12483 。モノラル 48 kbps の MP3 に詰めた | OpenTracks の規約（ゲームへの組み込みとループの加工が可能。音を取り出せない形での配布が基本。作曲者ごとの条件は配布ページで確かめる） |
| `Textures/Vegetation/PhotoLeaf.png`（葉の板） | 自作。FW12 の `Assets/Textures/PhotoLeaf.png`（DirectX12_Framework_LocalTests の `make_photo_textures.py` で書いた 256×256 の切り抜きの葉）を写した物（森の段 h2-2） | 自作 |
| `Textures/Vegetation/LeafLitterAtlas.png`（1 枚ずつの落ち葉の帳） | 自作。DirectX12_Game01_LocalTests の `make_leaf_litter.py` で書いた 512×512 の切り抜きの葉（4 形 × 4 色。手の確かめの指摘 5〜7 の L1） | 自作 |
| `Textures/Ui/ItemRing_Base.png`・`ItemRing_Highlight.png`（持ち物のリング） | 自作。LT の `make_item_ring.py` が描いた 512×512 の絵（手・釣り竿・懐中電灯の白い線の絵。ユーザーの絵の並び。2026-11-27） | 自作 |
| `Textures/Weather/RainStreak.png`（雨の筋。カメラを向く板に貼る） | 自作。LT の `make_weather_assets.py` が描いた 64×64 の絵（真ん中の縦の細い線。2026-11-27） | 自作 |
| `Models/Forest/Fern/FernClump_01〜03.glb`（シダの株）と `*_LOD1.glb` | ユーザーがほかの AI に頼んで作った物（2026-11-25。メッシュと絵は手続きで作った自作。CC0 1.0）。LT の `plan_fishing/model_requests.md` の依頼で作り、`model_review_01.md`・`model_review_02.md` の見直しで直した | CC0 |
| `Models/Forest/Moss/MossClump_01〜03・05・06.glb`（苔の塊）と `*_LOD1.glb` | 同じ（④ は 4 回目の版で石の絵が付いたので、6 つとも入れる） | CC0 |
| `Models/Forest/FallenLog/MossyFallenLog_01〜05.glb`（倒木） | 同じ。モデルの見直し 4 回目の版。形と絵をそのまま使う | CC0 |
| `Models/Forest/Stump/ForestStump_01〜06.glb`（切り株・立ち枯れ・折れた幹）、`Models/Forest/FallenBranch/FallenBranch_01〜06.glb`（落ちた枝）と `*_LOD1.glb` | 同じ（モデルの見直し 3・4 回目の版） | CC0 |
| `Models/Forest/ConiferSapling/ConiferSapling_01〜05.glb`（針葉樹の幼木）、`Models/Forest/ExposedRoot/ExposedRoot_01〜04.glb`（張り根）と `*_LOD1.glb` | 同じ（モデルの見直し 6 回目の版） | CC0 |
| `Models/Forest/Shrub/Shrub_01〜04.glb`（低木）、`Models/Forest/Fern/FernClump_04・05.glb`（シダ）、`Models/Forest/RiparianPlant/RiparianPlant_01・02・05.glb`（水辺の草）、`Models/Forest/TrunkClimber/TrunkClimber_01・04.glb`（幹のつると垂れる苔）、`Models/Forest/Mushroom/MushroomBrown_01.glb`（キノコ。元の名前は Mushroom_02）と `*_LOD1.glb` | ユーザーがほかの AI に頼んで作った物（森林モデル第四弾。2026-11-27）。LT の `plan_fishing/model_review_07.md` の見直しで採用した 12 種。絵の写真の出どころは、届いた各モデルの仕様の文書（`*_Spec.md`）による: 低木・水辺の草・つる・キノコは Poly Haven などの CC0 1.0 の写真、垂れる苔は USGS のパブリックドメインの写真、シダは外部の素材なし。メッシュは手続きで作った物 | CC0 1.0 とパブリックドメインの素材から作った物（仕様の文書のとおり） |
| `Models/Forest/Mushroom/Mushroom_01〜02.glb`（キノコ）、`Models/Forest/Mushroom/TurkeyTail_01.glb`（カワラタケ）、`Models/Forest/Nut/Chestnut_01.glb`（栗の実） | ffish.asia / floraZia.com の写真のモデル（Sketchfab。CC0。キノコ f6fba4cc・4162cc67、カワラタケ 5bb7b77a、クリ 48cabdea）を、LT の `sf_reduce.py`（Blender 4.5）で、ボクセルで作り直して 1,500〜2,000 の三角形に減らし、1024 の色と法線の 1 枚に焼き直した物（2026-11-26） | CC0 |
