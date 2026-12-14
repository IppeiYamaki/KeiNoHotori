# Math（engine-math）

## 概要

engine-math は、ゲームで使う数学の値型（`hub::Vector2`、`Vector3`、`Vector4`、`Quaternion`、`Matrix`）と、定数・角度の変換（`hub::math`）をまとめたモジュールである。
中身は DirectXMath の上の薄いラッパーで、公開 API には DirectXMath の型（XMVECTOR / XMMATRIX）を出さない。
座標系は左手系・Y が上・Z が前で、行ベクトルに右から掛ける（`v * M`）。

## 目的

- DirectX11_Framework の `Source/Engine/Utility/Math/` で作ったものを、ほかのゲームでも同じ約束（座標系と掛ける順）で使うために移した。
- DirectXMath をそのまま使うと、XMVECTOR の 16 バイトのアライメントや呼び出し規約（`XM_CALLCONV`）をゲームのコード全体で気にすることになる。値型に包んで、メンバに持っても `std::vector` に入れても壊れないようにする。
- 使わないほうがよい場面: 大量の頂点やパーティクルを SIMD で一度に計算するとき（XMVECTOR を直接使う）。倍精度が必要な計算。

## 依存関係

- Hub のモジュール: なし。
- 外部のライブラリ: DirectXMath（Windows SDK に含まれる、ヘッダだけのライブラリ）。Engine 層で使ってよいことは ADR-0003 で決めた（HUB-DEP-002）。`<DirectXMath.h>` を include するのは .cpp と `Detail/DirectXMathBridge.h` だけ。
- C++20。
- ソースは BOM なしの UTF-8 で、コメントに日本語を含む。利用側のプロジェクトは `/utf-8` でコンパイルする（CPP-BLD-003）。
- include の起点は `Modules/Cpp/`（ゲームでは `External/`）。`#include "Hub/Engine/Math/Vector3.h"` のように書く。

## 導入方法

1. このフォルダを丸ごと、ゲームの `External/Hub/Engine/Math/` にコピーする（HUB-USE-001）。
2. ゲームのルートの `HUB_LOCK.json` に、`engine-math` の version と、コピーした Hub のコミット（40 桁の SHA）と path を書く。
3. ゲームの .vcxproj の `<ImportGroup Label="Shared">` に `<Import Project="External\Hub\Engine\Math\Math.vcxitems" Label="Shared" />` を足す（Visual Studio では、ソリューションに Math.vcxitems を追加し、プロジェクトの「参照の追加」→「共有プロジェクト」で選ぶ）。
4. インクルードディレクトリに `External/` が入るのは Math.vcxitems の設定による。効かないときは、利用側の `Directory.Build.props` に `External\` を足す。
5. コピーしたファイルは直接直さない。直すときは Hub で直して取り込み直すか、HUB-USE-002 の手順で Hub に戻す。

## 使用方法

```cpp
#include "Hub/Engine/Math/MathConstants.h"
#include "Hub/Engine/Math/Matrix.h"
#include "Hub/Engine/Math/Quaternion.h"
#include "Hub/Engine/Math/Vector3.h"

// Y 軸の周りに 90 度回して、(0, 1, 0) に置く行列（拡大縮小 → 回転 → 平行移動）
const hub::Quaternion rotation = hub::Quaternion::FromAxisAngle(hub::Vector3::Up(), hub::math::ToRadians(90.0f));
const hub::Matrix world = hub::Matrix::FromTranslationRotationScale(hub::Vector3(0.0f, 1.0f, 0.0f), rotation, hub::Vector3::One());

// 左手系なので、前（+Z）は右（+X）を向く
const hub::Vector3 forward = rotation.Rotate(hub::Vector3::Forward()); // (1, 0, 0)

// A * B は「A の後に B」。ビュー行列と射影行列も同じ順に掛ける
const hub::Matrix view = hub::Matrix::LookAt(hub::Vector3(0.0f, 2.0f, -5.0f), hub::Vector3::Zero(), hub::Vector3::Up());
const hub::Matrix projection = hub::Matrix::Perspective(hub::math::ToRadians(60.0f), 16.0f / 9.0f, 0.1f, 100.0f);
const hub::Matrix worldViewProjection = world * view * projection;
```

ほかの使い方は `Examples/MathExample.cpp` にある。

## 注意点

- 座標系は左手系・Y が上・Z が前。`Vector3::Right().Cross(Vector3::Up())` は `Vector3::Forward()` になる。
- 掛ける順: 行ベクトルに右から掛ける（`v * M`）。`Matrix` の `A * B` も、`Quaternion` の `q1 * q2` も「A（q1）の後に B（q2）」を表す。
- 角度はすべてラジアン。度からは `hub::math::ToRadians` で変える。
- `Matrix` は行優先で持ち、メモリの並びは XMFLOAT4X4 と同じ。HLSL の定数バッファへ転置せずに渡すには、シェーダー側を `row_major` にする（DX11-HLSL-009）。
- `Matrix::Inverse` は、逆行列がないとき単位行列を返す。`outIsInvertible` で確かめる。判定は行列の全体の大きさと平行移動に左右されない（アフィン変換では左上の 3x3 の行の長さに対する行列式の比で判定する）。
- `Quaternion::ToEuler` は、ジンバルロックの近く（pitch が ±90 度）では roll を 0 とみなす。
- `Vector3::Normalized` と `Quaternion::FromAxisAngle` は、長さが 0 に近いときにゼロベクトルと回転なしを返す（NaN を出さない）。
- スレッド: static な状態を持たない値型なので、どのスレッドから使ってもよい。
- 公開ヘッダは 6 本ある。HUB-MOD-006 の「分割を検討する」目安（5 本）を超えるが、どれも同じ数学の値型の集まりで、別々に使うことがないので 1 つのモジュールにまとめている。

## AI 向けメモ（変更時に守る条件）

- 公開ヘッダに `<DirectXMath.h>` を include しない。XMVECTOR / XMMATRIX を公開 API とメンバに出さない（DX11-MATH-001）。DirectXMath を使うのは .cpp と `Detail/DirectXMathBridge.h` だけ。
- 座標系（左手系・Y が上・Z が前）と掛ける順（行ベクトル、`A * B` は A の後に B）を変えない。変えると、これを使うすべてのコードの見た目が変わる。
- 値型の公開メンバは `x` / `y` / `z` / `w` のまま、`noexcept` と、できるものは `constexpr` を付ける（CPP-CLS-009）。`Matrix` のメモリの並びは XMFLOAT4X4 と同じに保つ（定数バッファへそのまま写すため）。
- 名前空間: 型と、型を引数に取る関数（`Lerp`、`Slerp`、`operator*`）は `hub`。定数とスカラーの関数は `hub::math`。内部は `hub::math::detail`（HUB-NAM-002）。
- 変えたら `Examples/MathExample.cpp` が通ることを確かめ、CHANGELOG.md の `[Unreleased]` に書く（HUB-MOD-007）。

## 動作確認環境

- Visual Studio 2026（MSVC v145）、Windows SDK 10.0.26100.0、x64 の Debug と Release（2026-09-26）。

## 関連

- ADR-0003（Engine 層で DirectXMath を使ってよい）、DX11-MATH-001、CPP-CLS-009、HUB-DEP-002、HUB-NAM-002
- 変更履歴: CHANGELOG.md
