# DirectX12_Game01

自作のフレームワーク DirectX12_Framework（FW12）の上で作る 2 本目のゲーム。山あいの川辺で過ごす景色のゲーム（釣りもできる）。一人称で、写実の渓流の景色と落ち着きを第一にする。

## 状態

F1（置き場所）まで。

- FW12 の main のコミット `933f11a` の Engine を写した（`FRAMEWORK_LOCK.json`）。FW12 の見本は外し、タイトル → 読み込み → 空の川辺の流れにした。
- ブラウザーで動く谷の試作（`Prototypes/Valley/`）は、谷の形と川の流れを FW12 の実装より先に確かめるための物。
- 次は F2（地形）。地形は 64 枡の塊で作る。

## 中身

| パス | 内容 |
|---|---|
| `Source/Game/` | ゲームのコード（`GameMain`、場面の流れ `SceneFlow`、場面 `Scenes/`（タイトル、読み込み、川辺）、UI の手伝い `GameUi.*`、操作の名前 `GameActions.h`、名前と版 `GameVersion.h`） |
| `Assets/` | ゲームの資産（谷の試作の書き出し `Valley/`。置き方は `Assets/README.md`。再配布できない素材は `Assets/Private/`） |
| `Source/Engine/`、`Source/ThirdParty/`、`Source/Main.cpp`、`Source/Pch/`、`EngineAssets/`、`External/Hub/`、`Tools/Package/`、`Tools/Icons/`、`Directory.Build.props`、`Directory.Build.targets`、`HUB_LOCK.json`、`.clang-format`、`.editorconfig` | FW12 の Engine の写し |
| `Docs/Framework/README.md` | 写した FW12 の README（Engine の口の使い方。写し直しで一緒に替わる） |
| `FRAMEWORK_LOCK.json` | 写した FW12 のコミットと、写した物・ゲームの物の一覧 |
| `DirectX12_Game01.sln`・`.vcxproj`・`.vcxproj.filters` | ソリューションとプロジェクト（1 つの exe。Engine の行は FW12 の .vcxproj に合わせる） |
| `Prototypes/Valley/` | 谷の形と川の流れの試作（ブラウザーで開く） |

## ビルドと起動

- Visual Studio 2026（プラットフォームツールセット v145、C++ のデスクトップ開発）で `DirectX12_Game01.sln` を開き、x64 の Debug か Development か Release でビルドする。出力は `Build/x64/<構成>/DirectX12_Game01.exe`（`Build/` はコミットしない）。
- 設定とセーブは `%LOCALAPPDATA%` の下の `DirectX12_Game01` フォルダ（`GameVersion.h` の `kGameName`。題名が決まったら名前を替える）。
- Debug と Development では、Engine の Debug の道具（ImGui の窓、Scene の窓、プロジェクトの窓など）が入る。使い方は `Docs/Framework/README.md`。
- 起動すると、タイトル（Enter で始める、Esc で終わる）→ 読み込み → 川辺（Backspace でタイトルへ）。
- 配る物を作る台本（`Tools/Package/`）は、FW12 のソリューションの名前を決め打ちしているので、このリポジトリではまだ使えない。

## Engine の写し

- 写した FW12 のコミットと、写した物（`paths`）・ゲームの物（`gameOwned`）は `FRAMEWORK_LOCK.json` にある。
- Engine の写しは、このリポジトリではふだん直さない。Engine に足す物は FW12 で作り、写し直す（手元の LT の `tests/scripts/recopy_fw12.py`）。
- 急いで直した写しは、コミットの scope を `fw12` にし、`FRAMEWORK_LOCK.json` の `commit` から枝分かれさせて FW12 に戻す（GameDevHub の HUB-USE-002 と同じ考え方）。
- 計画と企画書の下書きは、git の外の手元の計画のフォルダ（DirectX12_Framework_LocalTests の `plan_fishing/`）にある。
- ゲームの確かめの道具（ビルド、起動のログ）と記録は、git の外の手元のフォルダ DirectX12_Game01_LocalTests にある。
