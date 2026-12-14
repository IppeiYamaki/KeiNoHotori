#!/usr/bin/env bash
# 谷の試作のページを Edge の画面なしで開き、描画の誤り（シェーダーが作れない等）が無いことと、流れを焼き終えたことを確かめる。
# 使い方（Prototypes/Valley のフォルダで）: bash tests/page_check.sh
# ページは、描画の誤りがあると <body data-gl-error="1">、流れを焼き終えると <body data-baked="1"> にする。
set -u
HERE="$(cd "$(dirname "$0")/.." && pwd -W)"
EDGE="/c/Program Files (x86)/Microsoft/Edge/Application/msedge.exe"
OUT="$HERE/tests/out"
mkdir -p "$OUT"
PROF="$OUT/_edge_profile_check"   # 使い捨て（確かめた後に消す）
DOM="$(timeout 150 "$EDGE" --headless=new --use-angle=swiftshader --enable-unsafe-swiftshader --user-data-dir="$PROF" \
  --window-size=1400,900 --virtual-time-budget=60000 --dump-dom "file:///$HERE/valley_proto.html" 2>/dev/null)"
rm -rf "$PROF"
ok=1
if [ -z "$DOM" ]; then echo "失敗 ページを開けなかった"; exit 1; fi
if echo "$DOM" | grep -q 'data-gl-error="1"'; then
  echo "失敗 描画の誤りがある: $(echo "$DOM" | grep -o '描画の誤り[^<]*' | head -3)"; ok=0
else
  echo "OK   描画の誤りが無い"
fi
if echo "$DOM" | grep -q 'data-baked="1"'; then echo "OK   流れを焼き終えた"; else echo "失敗 流れを焼き終えていない"; ok=0; fi
if [ $ok = 1 ]; then echo; echo "全部 OK"; else exit 1; fi
