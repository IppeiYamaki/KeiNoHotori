# MakeExports（Engine.dll の出す関数の一覧を作る道具）

Debug と Development の構成で、Engine を `Engine.dll` に分けるとき（エンジン化の E4 ①。GameDevHub の ADR-0009）に、`Engine.dll` が出す関数の一覧（`.def`）を、Engine の `.obj` の記号から作る Python の道具。Engine のヘッダーに `__declspec(dllexport)` を書かずに、Game.dll と実行ファイルが Engine の関数を使えるようにする。

- 外部のライブラリは使わない。記号は Visual Studio の `dumpbin.exe /symbols` で読む。
- Python 3 が要る（`PATH` の `python`）。

## 使い方

ふだんは手で回さない。`Engine.vcxproj` の Debug と Development のビルドで、コンパイルの後・リンクの前に、`Directory.Build.targets` の `MakeFrameworkExports` が呼ぶ。手で回すときは次の形。

```text
python -I Tools/MakeExports/make_exports.py --objdir <Engine の中間のフォルダ> --dumpbin <dumpbin.exe> --out <Engine.def> [--library Engine] [--jobs 8]
```

- `--objdir`: Engine の `.obj` のフォルダ（`Build/Intermediate/Engine/x64/<構成>/`。下のフォルダも読む）
- `--dumpbin`: `dumpbin.exe` のパス（`$(VCToolsInstallDir)bin\Hostx64\x64\dumpbin.exe`）
- `--out`: 書く `.def` のパス
- `--library`: `.def` の `LIBRARY` の名前（既定 `Engine`）
- `--jobs`: 同時に回す `dumpbin` の数（既定 8）
- 終了コード: 0 = 書いた（か、中身が同じなので書かなかった）、1 = 誤り（`.obj` が無い、`dumpbin` が失敗した、出す関数が上限を超えた）

## 出す物と出さない物

- 出す: `.obj` が定義する外から見える関数のうち、C++ の飾り名に `@Engine@@`（Engine の名前空間）か `@hub@@`（Hub の Math）を含む物。Engine の型を使う標準ライブラリのテンプレートの関数も、この決まりで入る。
- 出さない:
  - データ（変数）。Engine の定数はヘッダーの `constexpr` なので、使う側の `.obj` が自分で持つ。
  - Jolt（`JPH`）と、標準ライブラリだけの物。
  - ラムダの中の関数（`<lambda`）と、削除するデストラクター（`??_G`、`??_E`。リンカーの警告 LNK4102 になる）。
  - ImGui の関数。ImGui は `IMGUI_API`（`Directory.Build.props` で Engine は `__declspec(dllexport)`、Game と実行ファイルは `__declspec(dllimport)`）で出す。
- DLL が出せる関数は 65,535 まで。超えたら誤りで止まる（出す物を絞る決まりを足す）。E4 ① の時点で約 3.2 万。

## 速さ

- `.obj` ごとの記号を、大きさと更新の時刻を鍵に、`--objdir` の `make_exports.cache.json` に覚える。変わった `.obj` だけを読み直す（Debug の 417 本を全部読むときは数十秒、1 本を直したときは 1 秒ほど。推測）。
- `.def` の中身が前と同じなら書かない（リンクの増分を崩さない）。
