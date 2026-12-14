#!/usr/bin/env bash
# 谷の試作のページを Edge の画面なしで撮る（見比べ用。git の外）。
# 使い方: bash tests/snap.sh <出力のフォルダ> <名前> "<URL の ? の後>"
# 例: bash tests/snap.sh out camp "mode=fps&x=135&z=151&yaw=235&look=-6"
# 窓の大きさと待ちは SNAP_SIZE（既定 1400,700）と SNAP_BUDGET（ms。既定 60000。流れを焼き終えるまで待つ）で変えられる
set -eu
OUT="$1"; NAME="$2"; QUERY="${3:-}"
HERE="$(cd "$(dirname "$0")/.." && pwd -W)"
EDGE="/c/Program Files (x86)/Microsoft/Edge/Application/msedge.exe"
mkdir -p "$OUT"
PROF="$OUT/_edge_profile"   # 使い捨て（撮った後に消す）
timeout 90 "$EDGE" --headless=new --use-angle=swiftshader --enable-unsafe-swiftshader --user-data-dir="$PROF" \
  --window-size="${SNAP_SIZE:-1400,700}" --virtual-time-budget="${SNAP_BUDGET:-60000}" --screenshot="$OUT/$NAME.png" \
  "file:///$HERE/valley_proto.html?$QUERY" >/dev/null 2>&1 || true
rm -rf "$PROF"
ls -la "$OUT/$NAME.png"
