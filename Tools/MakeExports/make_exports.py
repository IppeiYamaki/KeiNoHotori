# Engine.dll が出す関数の一覧（.def）を、Engine の .obj の記号から作る（エンジン化の E4 ①。ADR-0009）。
# 使い方（Engine.vcxproj のリンクの前に MSBuild が呼ぶ。手で回してもよい）:
#   python -I make_exports.py --objdir <Engine の中間のフォルダ> --dumpbin <dumpbin.exe> --out <Engine.def> [--library Engine]
# - 出すのは、.obj が定義する外から見える関数のうち、削除するデストラクターを除き、名前（C++ の飾り名）に `@Engine@@` か `@hub@@`（Hub の Math）を含む物だけ。
#   Jolt（JPH）と標準ライブラリだけの物は出さない。ラムダの中の関数（`<lambda`）も出さない。データ（変数）は出さない（Engine の定数は
#   ヘッダーの constexpr なので、Game の .obj が自分で持つ）。ImGui は IMGUI_API（__declspec(dllexport)）で出すので、ここでは扱わない。
# - .obj ごとの記号は、大きさと更新の時刻を鍵に、同じフォルダの make_exports.cache.json に覚える（変わった .obj だけ dumpbin で読み直す）。
# - .def の中身が前と同じなら書かない（リンクの増分を崩さない）。
# - DLL が出せる関数は 65,535 まで。超えたら誤りで止める（出す物を絞る決まりを足す）。
# - 終了コード: 0 = 書いた（か、同じなので書かなかった）、1 = 誤り。
import argparse
import concurrent.futures
import json
import os
import re
import subprocess
import sys

MAX_EXPORTS = 65535
SYMBOL_LINE = re.compile(r'^[0-9A-F]{3,}\s+[0-9A-F]{8}\s+(SECT[0-9A-F]+|UNDEF|ABS)\s+(.*?)\s+External\s+\|\s+(\S+)')
WANTED_SCOPES = ('@Engine@@', '@hub@@')


def read_symbols(dumpbin, path):
    """1 つの .obj が定義する、外から見える関数の名前の列を返す。"""
    result = subprocess.run([dumpbin, '/nologo', '/symbols', path], capture_output=True, text=True, errors='replace')
    if result.returncode != 0:
        raise RuntimeError(f'dumpbin が失敗した（{path}）: {result.stderr.strip() or result.stdout.strip()}')
    names = []
    for line in result.stdout.splitlines():
        match = SYMBOL_LINE.match(line)
        if match is None:
            continue
        section, kind, name = match.groups()
        if section != 'SECT' and not section.startswith('SECT'):
            continue  # UNDEF（使うだけ）と ABS は出さない
        if '()' not in kind:
            continue  # データ
        names.append(name)
    return names


def is_wanted(name):
    # 削除するデストラクター（??_G、??_E）は出さない（リンカーの警告 LNK4102。使う側は仮想関数の表から呼ぶので、出さなくてよい）
    if name.startswith('??_G') or name.startswith('??_E'):
        return False
    return any(scope in name for scope in WANTED_SCOPES) and '<lambda' not in name


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--objdir', required=True)
    parser.add_argument('--dumpbin', required=True)
    parser.add_argument('--out', required=True)
    parser.add_argument('--library', default='Engine')
    parser.add_argument('--jobs', type=int, default=8)
    args = parser.parse_args()

    objs = []
    for root, _dirs, files in os.walk(args.objdir):
        for file in files:
            if file.lower().endswith('.obj'):
                objs.append(os.path.join(root, file))
    objs.sort()
    if not objs:
        print(f'make_exports: .obj が無い（{args.objdir}）', file=sys.stderr)
        return 1

    cache_path = os.path.join(args.objdir, 'make_exports.cache.json')
    try:
        with open(cache_path, encoding='utf-8') as file:
            cache = json.load(file)
    except (OSError, ValueError):
        cache = {}

    keys = {}
    stale = []
    for path in objs:
        stat = os.stat(path)
        key = f'{stat.st_size}:{stat.st_mtime_ns}'
        keys[path] = key
        entry = cache.get(path)
        if entry is None or entry.get('key') != key:
            stale.append(path)

    try:
        with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
            for path, names in zip(stale, pool.map(lambda p: read_symbols(args.dumpbin, p), stale)):
                cache[path] = {'key': keys[path], 'names': [name for name in names if is_wanted(name)]}
    except RuntimeError as error:
        print(f'make_exports: {error}', file=sys.stderr)
        return 1

    cache = {path: cache[path] for path in objs}
    exports = sorted({name for path in objs for name in cache[path]['names'] if is_wanted(name)})  # 覚えた物にも、今の決まりを当て直す
    if len(exports) > MAX_EXPORTS:
        print(f'make_exports: 出す関数が {len(exports)} 個で、DLL の上限 {MAX_EXPORTS} を超えた。出す物を絞る決まりを make_exports.py に足す', file=sys.stderr)
        return 1

    text = f'LIBRARY {args.library}\nEXPORTS\n' + ''.join(f'    {name}\n' for name in exports)
    try:
        with open(args.out, encoding='utf-8') as file:
            unchanged = file.read() == text
    except OSError:
        unchanged = False
    if not unchanged:
        with open(args.out, 'w', encoding='utf-8', newline='\n') as file:
            file.write(text)
    with open(cache_path, 'w', encoding='utf-8') as file:
        json.dump(cache, file)
    print(f'make_exports: {len(exports)} 個の関数（.obj {len(objs)} 本のうち {len(stale)} 本を読み直した。.def は{"同じ" if unchanged else "書き直した"}）')
    return 0


if __name__ == '__main__':
    sys.exit(main())
