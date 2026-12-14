#!/usr/bin/env bash
# 見せ場の絵（基準の絵）を全部撮る。場所・向き・時刻は valley_core.js の layout.shots。
# 使い方（Prototypes/Valley のフォルダで）: bash tests/shots.sh [出力のフォルダ]（既定は shots_v4）
# 1 枚ずつ Edge の画面なしで ?shot=<id>&shotmode=1 を開き、3D だけを 1280 × 720 で撮る（流れを焼き終えるまで待つ）。
set -u
HERE="$(cd "$(dirname "$0")/.." && pwd -W)"
OUT="${1:-$HERE/shots_v4}"
EDGE="/c/Program Files (x86)/Microsoft/Edge/Application/msedge.exe"
NODE="${NODE:-/c/Program Files/Microsoft Visual Studio/18/Community/MSBuild/Microsoft/VisualStudio/NodeJs/node.exe}"
mkdir -p "$OUT"
IDS="$("$NODE" -e "const V=require('$HERE/valley_core.js'); console.log(V.DEFAULT_LAYOUT.shots.map(s => s.id).join(' '))")"
for id in $IDS; do
  PROF="$OUT/_edge_profile_$id"   # 使い捨て（撮った後に消す）
  timeout 150 "$EDGE" --headless=new --use-angle=swiftshader --enable-unsafe-swiftshader --user-data-dir="$PROF" \
    --window-size=1280,720 --hide-scrollbars --virtual-time-budget=60000 --screenshot="$OUT/shot_$id.png" \
    "file:///$HERE/valley_proto.html?shot=$id&shotmode=1" >/dev/null 2>&1 || true
  rm -rf "$PROF"
  if [ -f "$OUT/shot_$id.png" ]; then echo "撮った: shot_$id.png"; else echo "撮れなかった: $id"; fi
done
