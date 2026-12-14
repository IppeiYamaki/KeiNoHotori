# EngineAssets

Engine が読む資産（Game の資産は `Assets/`）。ビルドが、実行ファイルの隣の `EngineAssets/` に出す。

- `Shaders/`: Engine の標準のシェーダーの元（.hlsl と .hlsli）。ビルドで DXC が、実行ファイルの隣の `EngineAssets/Shaders/*.cso` に出す（`Directory.Build.targets`）。配る zip に入るのは .cso だけ。
- `Editor/Icons/`: Debug の道具（`ENGINE_DEBUG_TOOLS`）のアイコン（8 の段の 8c-2c）。白の単色と透明度の PNG（透明の画素も RGB は白）で、16 px と 32 px（`<名前>_16.png`、`<名前>_32.png`。今読むのは 16 px で、32 px は後の DPI のため）。Debug のときだけ実行ファイルの隣へ写し、Release の出力と配る zip には入れない（FW12-AST-002。配る台本の確かめも断る）。
  - 作り直すときは、`python -I Tools/Icons/make_editor_icons.py`（中身が変わった物だけ書き直す）。`--check` を付けると、書かずに、今の PNG が台本の出す物と同じかを確かめる。台本と PNG の両方をコミットする。
  - アイコンを足すときは、台本の `ICONS` に足し、Engine で使うときは、読む口（8c-2c で足す `EditorIcons`）の名前の表にも足す。

## 素材の出どころ

コミットする素材を足したら、同じコミットで、この表に 1 行足す（FW12-AST-001。Game の素材は `Assets/README.md` の表）。

| ファイル | 作り方か入手元 | ライセンス |
|---|---|---|
| `Editor/Icons/*_16.png`、`Editor/Icons/*_32.png`（31 個 × 2 つの大きさ。29 個は 8c-2c、Game の窓の最大表示の `maximize` と `hide_bars` の 2 個は後で足した） | 自作。`Tools/Icons/make_editor_icons.py`（Python。外部のライブラリを使わない）が、三角、四角、円、弧、太い線の組み合わせを、1 画素を 4 × 4 に分けて塗って描いた。どこにでもある記号の形にし、ほかのアプリのアイコンを写していない | このリポジトリと同じ（ルートの README.md の「ライセンス」） |
