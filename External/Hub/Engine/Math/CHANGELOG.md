# CHANGELOG

engine-math の変更履歴。[Keep a Changelog](https://keepachangelog.com/ja/1.1.0/) の形式で書き、版は SemVer に従う（HUB-VER-001）。

## [Unreleased]

## [0.1.0] - 2026-09-26

### Added

- 初版。`hub::Vector2` / `Vector3` / `Vector4` / `Quaternion` / `Matrix` と、定数・角度の変換・スカラーの線形補間（`hub::math`）。
- DirectX11_Framework の `Source/Engine/Utility/Math/` で作って使っていたコードを移した。HUB-MOD-006 の例外として、フレームワークを 1 回目の利用とみなす（フレームワークの上で作るゲームは、すべてこの数学の型を使うため）。
