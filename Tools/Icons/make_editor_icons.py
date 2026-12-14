"""Debug の道具のアイコン（EngineAssets/Editor/Icons/*.png）を作る台本（8 の段の 8c-2c）。

使い方（どこから呼んでもよい）:
    python -I Tools/Icons/make_editor_icons.py          # PNG を書く（中身が変わった物だけ書き直す）
    python -I Tools/Icons/make_editor_icons.py --check  # 書かずに、今の PNG がこの台本の出す物と同じかを確かめる（違えば 1 で終わる）

- 絵は全部自作。三角、四角、円、弧、太い線を、16 の升目の座標（左上が原点、下が +y）で組み合わせて描く。どこにでもある記号の形にし、
  ほかのアプリのアイコンを写さず、似せもしない。
- 1 画素を 4 × 4 に分けて、図形の中に入った割合を透明度にする（縁がなめらかになる）。
- 色は白の単色。透明の画素も RGB は白にする（縮小や混ぜで縁が暗くならないように）。Engine が ImGui の色を掛けて出す。
- 大きさは 16 px と 32 px（32 px は後の DPI のため。8c-2c では 16 px だけを読む）。
- 外部のライブラリを使わない（PNG は zlib と struct で書く。同じ台本からは、いつも同じバイトになる）。
"""
import argparse
import math
import pathlib
import struct
import sys
import zlib

UNIT = 16.0  # 図形の座標の升目の数（0〜16）
SUBSAMPLES = 4  # 1 画素を 4 × 4 に分けて塗る
SIZES = (16, 32)
OUT_DIR = pathlib.Path(__file__).resolve().parents[2] / "EngineAssets" / "Editor" / "Icons"


# ---- 図形（点 (x, y) が中にあるかを返す関数） ----

def rect(x0, y0, x1, y1):
    return lambda x, y: x0 <= x <= x1 and y0 <= y <= y1


def circle(cx, cy, r):
    return lambda x, y: (x - cx) ** 2 + (y - cy) ** 2 <= r * r


def ring(cx, cy, outer, inner):
    return lambda x, y: inner * inner <= (x - cx) ** 2 + (y - cy) ** 2 <= outer * outer


def rounded_rect(x0, y0, x1, y1, r):
    def inside(x, y):
        if not (x0 <= x <= x1 and y0 <= y <= y1):
            return False
        # 角の円の外を除く
        cx = min(max(x, x0 + r), x1 - r)
        cy = min(max(y, y0 + r), y1 - r)
        return (x - cx) ** 2 + (y - cy) ** 2 <= r * r
    return inside


def polygon(points):
    """偶奇の規則で中を決める多角形。"""
    def inside(x, y):
        result = False
        count = len(points)
        for i in range(count):
            ax, ay = points[i]
            bx, by = points[(i + 1) % count]
            if (ay > y) != (by > y):
                cross_x = ax + (y - ay) * (bx - ax) / (by - ay)
                if x < cross_x:
                    result = not result
        return result
    return inside


def thick_line(x0, y0, x1, y1, width, round_caps=False):
    """太さ width の線（端を丸めるなら round_caps）。"""
    length = math.hypot(x1 - x0, y1 - y0)
    nx = -(y1 - y0) / length * width * 0.5
    ny = (x1 - x0) / length * width * 0.5
    body = polygon([(x0 + nx, y0 + ny), (x1 + nx, y1 + ny), (x1 - nx, y1 - ny), (x0 - nx, y0 - ny)])
    if not round_caps:
        return body
    caps = (circle(x0, y0, width * 0.5), circle(x1, y1, width * 0.5))
    return lambda x, y: body(x, y) or caps[0](x, y) or caps[1](x, y)


def arc_band(cx, cy, outer, inner, start_degrees, end_degrees):
    """円の帯のうち、角度が start から end まで（数学の向き。右が 0 度、上へ回るのが正。end < start なら 360 を足す）の所。"""
    span = (end_degrees - start_degrees) % 360.0 or 360.0

    def inside(x, y):
        dx = x - cx
        dy = cy - y  # 上を正にする
        distance2 = dx * dx + dy * dy
        if not (inner * inner <= distance2 <= outer * outer):
            return False
        angle = math.degrees(math.atan2(dy, dx))
        return (angle - start_degrees) % 360.0 <= span
    return inside


def arrow(x0, y0, x1, y1, width, head_length, head_width):
    """(x0, y0) から (x1, y1) へ向かう矢印（先は三角）。"""
    length = math.hypot(x1 - x0, y1 - y0)
    ux = (x1 - x0) / length
    uy = (y1 - y0) / length
    bx = x1 - ux * head_length
    by = y1 - uy * head_length
    shaft = thick_line(x0, y0, bx + ux * 0.2, by + uy * 0.2, width)
    half = head_width * 0.5
    head = polygon([(x1, y1), (bx - uy * half, by + ux * half), (bx + uy * half, by - ux * half)])
    return lambda x, y: shaft(x, y) or head(x, y)


def both(a, b):
    return lambda x, y: a(x, y) and b(x, y)


ADD = True
CUT = False


# ---- アイコン（(足すか, 図形) の並び。後の物が前の物を上書きする） ----

def icon_play():
    return [(ADD, polygon([(4.5, 2.5), (13.5, 8.0), (4.5, 13.5)]))]


def icon_stop():
    return [(ADD, rounded_rect(3.0, 3.0, 13.0, 13.0, 1.2))]


def icon_pause():
    return [(ADD, rounded_rect(3.5, 2.5, 6.6, 13.5, 0.8)), (ADD, rounded_rect(9.4, 2.5, 12.5, 13.5, 0.8))]


def icon_step():
    return [(ADD, polygon([(2.5, 2.5), (10.0, 8.0), (2.5, 13.5)])), (ADD, rounded_rect(10.9, 2.5, 13.6, 13.5, 0.6))]


def icon_reset_layout():
    # 窓の枠（上の題の帯が太い）と、中を分けた節
    return [
        (ADD, rounded_rect(1.5, 2.0, 14.5, 14.0, 1.2)),
        (CUT, rect(3.0, 5.0, 13.0, 12.6)),
        (ADD, rect(7.3, 5.0, 8.7, 12.6)),
        (ADD, rect(8.7, 8.1, 13.0, 9.5)),
    ]


def icon_hand():
    return [
        (ADD, rounded_rect(4.0, 7.4, 12.2, 14.6, 2.2)),
        (ADD, rounded_rect(4.0, 3.0, 5.6, 9.0, 0.8)),
        (ADD, rounded_rect(6.2, 1.6, 7.8, 9.0, 0.8)),
        (ADD, rounded_rect(8.4, 2.0, 10.0, 9.0, 0.8)),
        (ADD, rounded_rect(10.6, 3.4, 12.2, 9.4, 0.8)),
        (ADD, polygon([(1.4, 8.8), (2.7, 7.5), (5.2, 9.9), (4.3, 11.8)])),
    ]


def icon_move():
    return [
        (ADD, rect(3.4, 7.3, 12.6, 8.7)),
        (ADD, rect(7.3, 3.4, 8.7, 12.6)),
        (ADD, polygon([(8.0, 0.8), (5.2, 3.9), (10.8, 3.9)])),
        (ADD, polygon([(8.0, 15.2), (5.2, 12.1), (10.8, 12.1)])),
        (ADD, polygon([(0.8, 8.0), (3.9, 5.2), (3.9, 10.8)])),
        (ADD, polygon([(15.2, 8.0), (12.1, 5.2), (12.1, 10.8)])),
    ]


def icon_rotate():
    cx, cy, outer, inner = 8.0, 8.6, 6.2, 4.6
    end = 20.0  # 弧の終わり（数学の向きの度）。ここに矢の先を付ける
    ops = [(ADD, arc_band(cx, cy, outer, inner, 100.0, end))]
    middle = (outer + inner) * 0.5
    theta = math.radians(end)
    px = cx + math.cos(theta) * middle
    py = cy - math.sin(theta) * middle
    rx, ry = math.cos(theta), -math.sin(theta)  # 外向き（下が +y の座標）
    tx, ty = math.sin(theta), math.cos(theta)  # 時計回りの向き（下が +y の座標）
    head = polygon([
        (px + rx * 2.6, py + ry * 2.6),
        (px - rx * 2.6, py - ry * 2.6),
        (px + tx * 3.0, py + ty * 3.0),
    ])
    ops.append((ADD, head))
    return ops


def icon_scale():
    return [
        (ADD, rect(1.8, 6.2, 10.0, 14.2)),
        (CUT, rect(3.2, 7.6, 8.6, 12.8)),
        (ADD, thick_line(6.2, 10.0, 12.0, 4.2, 1.4)),
        (ADD, polygon([(14.4, 1.6), (9.4, 2.3), (13.7, 6.6)])),
    ]


def frame_square():
    return [(ADD, rect(1.8, 1.8, 14.2, 14.2)), (CUT, rect(3.2, 3.2, 12.8, 12.8))]


def icon_pivot_center():
    return frame_square() + [(ADD, circle(8.0, 8.0, 2.5))]


def icon_pivot_pivot():
    return frame_square() + [(CUT, circle(3.4, 12.6, 3.8)), (ADD, circle(3.4, 12.6, 2.6))]


def icon_space_world():
    globe = circle(8.0, 8.0, 6.8)
    meridian_outer = lambda x, y: ((x - 8.0) / 3.4) ** 2 + ((y - 8.0) / 6.8) ** 2 <= 1.0
    meridian_inner = lambda x, y: ((x - 8.0) / 2.1) ** 2 + ((y - 8.0) / 5.5) ** 2 <= 1.0
    return [
        (ADD, ring(8.0, 8.0, 6.8, 5.5)),
        (ADD, lambda x, y: meridian_outer(x, y) and not meridian_inner(x, y)),
        (ADD, both(rect(1.0, 7.35, 15.0, 8.65), globe)),
    ]


def icon_space_local():
    return [
        (ADD, arrow(3.4, 12.6, 14.4, 12.6, 1.4, 3.0, 3.8)),
        (ADD, arrow(3.4, 12.6, 3.4, 1.6, 1.4, 3.0, 3.8)),
        (ADD, arrow(3.4, 12.6, 10.6, 5.4, 1.3, 2.7, 3.4)),
    ]


def icon_snap():
    # 磁石（U の字。上の先を、すき間で分ける）
    return [
        (ADD, rect(2.0, 2.0, 5.6, 8.2)),
        (ADD, rect(10.4, 2.0, 14.0, 8.2)),
        (ADD, arc_band(8.0, 8.2, 6.0, 2.4, 180.0, 360.0)),
        (CUT, rect(1.5, 4.4, 14.5, 5.4)),
    ]


def icon_camera():
    return [
        (ADD, rounded_rect(1.5, 5.0, 14.5, 13.6, 1.6)),
        (ADD, rounded_rect(4.5, 3.0, 9.5, 6.0, 0.6)),
        (CUT, circle(8.0, 9.3, 3.4)),
        (ADD, circle(8.0, 9.3, 2.0)),
    ]


def icon_post_effect():
    return [
        (ADD, polygon([(7.0, 1.6), (8.4, 7.0), (13.8, 8.4), (8.4, 9.8), (7.0, 15.2), (5.6, 9.8), (0.2, 8.4), (5.6, 7.0)])),
        (ADD, polygon([(13.0, 0.8), (13.6, 2.4), (15.2, 3.0), (13.6, 3.6), (13.0, 5.2), (12.4, 3.6), (10.8, 3.0), (12.4, 2.4)])),
    ]


def icon_debug_lines():
    # 線だけで描いた箱（当たりの形の線のつもり）
    width = 1.2
    return [
        (ADD, rect(1.8, 5.0, 11.2, 14.4)),
        (CUT, rect(3.0, 6.2, 10.0, 13.2)),
        (ADD, thick_line(2.4, 5.6, 5.4, 2.0, width, True)),
        (ADD, thick_line(10.6, 5.6, 13.6, 2.0, width, True)),
        (ADD, thick_line(10.6, 13.8, 13.6, 10.2, width, True)),
        (ADD, thick_line(5.4, 2.0, 13.6, 2.0, width, True)),
        (ADD, thick_line(13.6, 2.0, 13.6, 10.2, width, True)),
    ]


def icon_grid():
    ops = [(ADD, rect(1.5, 1.5, 14.5, 14.5)), (CUT, rect(2.7, 2.7, 13.3, 13.3))]
    for center in (6.23, 9.77):
        ops.append((ADD, rect(center - 0.55, 1.5, center + 0.55, 14.5)))
        ops.append((ADD, rect(1.5, center - 0.55, 14.5, center + 0.55)))
    return ops


def icon_stats():
    return [
        (ADD, rounded_rect(2.0, 9.0, 5.0, 14.2, 0.5)),
        (ADD, rounded_rect(6.5, 5.0, 9.5, 14.2, 0.5)),
        (ADD, rounded_rect(11.0, 1.8, 14.0, 14.2, 0.5)),
    ]


def speaker():
    return [(ADD, polygon([(1.5, 5.6), (4.6, 5.6), (8.6, 2.2), (8.6, 13.8), (4.6, 10.4), (1.5, 10.4)]))]


def icon_sound_on():
    return speaker() + [
        (ADD, arc_band(8.6, 8.0, 4.4, 3.1, -50.0, 50.0)),
        (ADD, arc_band(8.6, 8.0, 7.0, 5.7, -50.0, 50.0)),
    ]


def icon_sound_off():
    return speaker() + [
        (ADD, thick_line(10.2, 5.2, 14.8, 10.8, 1.5, True)),
        (ADD, thick_line(14.8, 5.2, 10.2, 10.8, 1.5, True)),
    ]


def icon_light():
    ops = [(ADD, circle(8.0, 8.0, 3.3))]
    for k in range(8):
        theta = math.radians(k * 45.0)
        c, s = math.cos(theta), math.sin(theta)
        ops.append((ADD, thick_line(8.0 + c * 5.0, 8.0 + s * 5.0, 8.0 + c * 7.0, 8.0 + s * 7.0, 1.4, True)))
    return ops


def icon_mesh():
    # 面を塗った箱（真ん中の Y の字は切り欠く）
    outline = polygon([(8.0, 1.4), (14.2, 4.8), (14.2, 11.2), (8.0, 14.6), (1.8, 11.2), (1.8, 4.8)])
    return [
        (ADD, outline),
        (CUT, thick_line(8.0, 8.2, 1.8, 4.8, 0.9)),
        (CUT, thick_line(8.0, 8.2, 14.2, 4.8, 0.9)),
        (CUT, thick_line(8.0, 8.2, 8.0, 14.6, 0.9)),
    ]


def icon_ui():
    return [
        (ADD, rounded_rect(1.5, 2.5, 14.5, 13.5, 1.2)),
        (CUT, rect(2.8, 5.2, 13.2, 12.2)),
        (ADD, rect(4.0, 7.0, 12.0, 8.2)),
        (ADD, rect(4.0, 9.6, 10.0, 10.8)),
    ]


def icon_particles():
    return [
        (ADD, circle(4.2, 11.0, 2.3)),
        (ADD, circle(10.6, 10.4, 1.7)),
        (ADD, circle(7.0, 5.0, 1.9)),
        (ADD, circle(12.6, 4.0, 1.3)),
        (ADD, circle(3.4, 4.2, 1.1)),
        (ADD, circle(13.6, 13.6, 1.0)),
        (ADD, circle(8.2, 14.0, 0.9)),
    ]


def icon_object():
    return [
        (ADD, polygon([(8.0, 1.4), (14.6, 8.0), (8.0, 14.6), (1.4, 8.0)])),
        (CUT, polygon([(8.0, 3.5), (12.5, 8.0), (8.0, 12.5), (3.5, 8.0)])),
        (ADD, circle(8.0, 8.0, 1.7)),
    ]


def icon_log_info():
    return [
        (ADD, ring(8.0, 8.0, 7.0, 5.6)),
        (ADD, circle(8.0, 4.9, 1.15)),
        (ADD, rounded_rect(7.1, 6.9, 8.9, 11.9, 0.4)),
    ]


def icon_log_warn():
    return [
        (ADD, polygon([(8.0, 1.2), (15.3, 14.3), (0.7, 14.3)])),
        (CUT, rect(7.15, 5.4, 8.85, 10.2)),
        (CUT, circle(8.0, 12.1, 1.05)),
    ]


def icon_log_error():
    return [
        (ADD, circle(8.0, 8.0, 7.2)),
        (CUT, thick_line(5.0, 5.0, 11.0, 11.0, 1.9)),
        (CUT, thick_line(11.0, 5.0, 5.0, 11.0, 1.9)),
    ]


def icon_maximize():
    # 四隅の鉤（外へ広げる形）
    return [
        (ADD, rect(2.0, 2.0, 6.6, 3.7)),
        (ADD, rect(2.0, 2.0, 3.7, 6.6)),
        (ADD, rect(9.4, 2.0, 14.0, 3.7)),
        (ADD, rect(12.3, 2.0, 14.0, 6.6)),
        (ADD, rect(2.0, 12.3, 6.6, 14.0)),
        (ADD, rect(2.0, 9.4, 3.7, 14.0)),
        (ADD, rect(9.4, 12.3, 14.0, 14.0)),
        (ADD, rect(12.3, 9.4, 14.0, 14.0)),
    ]


def icon_hide_bars():
    # 窓の枠（上の帯が太い）に、斜めの線を重ねる（帯を出さない）
    return [
        (ADD, rounded_rect(1.5, 2.5, 14.5, 13.5, 1.2)),
        (CUT, rect(3.0, 6.0, 13.0, 12.0)),
        (CUT, thick_line(2.2, 14.6, 13.8, 1.4, 3.6)),
        (ADD, thick_line(2.6, 14.2, 13.4, 1.8, 1.5, True)),
    ]


# ファイルの名前の頭（Engine の EditorIcons.cpp の名前の表と同じ並び）
ICONS = [
    ("play", icon_play),
    ("stop", icon_stop),
    ("pause", icon_pause),
    ("step", icon_step),
    ("reset_layout", icon_reset_layout),
    ("hand", icon_hand),
    ("move", icon_move),
    ("rotate", icon_rotate),
    ("scale", icon_scale),
    ("pivot_center", icon_pivot_center),
    ("pivot_pivot", icon_pivot_pivot),
    ("space_world", icon_space_world),
    ("space_local", icon_space_local),
    ("snap", icon_snap),
    ("camera", icon_camera),
    ("post_effect", icon_post_effect),
    ("debug_lines", icon_debug_lines),
    ("grid", icon_grid),
    ("stats", icon_stats),
    ("sound_on", icon_sound_on),
    ("sound_off", icon_sound_off),
    ("light", icon_light),
    ("mesh", icon_mesh),
    ("ui", icon_ui),
    ("particles", icon_particles),
    ("object", icon_object),
    ("log_info", icon_log_info),
    ("log_warn", icon_log_warn),
    ("log_error", icon_log_error),
    ("maximize", icon_maximize),
    ("hide_bars", icon_hide_bars),
]


# ---- 塗る・PNG にする ----

def render(ops, size):
    """size × size の RGBA の行（PNG の行の頭のフィルタ 0 を含む）を返す。"""
    raw = bytearray()
    scale = UNIT / size
    total = SUBSAMPLES * SUBSAMPLES
    for py in range(size):
        raw.append(0)  # フィルタ: なし
        for px in range(size):
            count = 0
            for sy in range(SUBSAMPLES):
                y = (py + (sy + 0.5) / SUBSAMPLES) * scale
                for sx in range(SUBSAMPLES):
                    x = (px + (sx + 0.5) / SUBSAMPLES) * scale
                    inside = False
                    for add, shape in ops:
                        if shape(x, y):
                            inside = add
                    count += 1 if inside else 0
            alpha = (count * 255 + total // 2) // total
            raw += bytes((255, 255, 255, alpha))
    return bytes(raw)


def encode_png(size, raw):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)
    header = struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)  # 8 ビット、RGBA
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    parser = argparse.ArgumentParser(description="Debug の道具のアイコンを作る（EngineAssets/Editor/Icons）")
    parser.add_argument("--check", action="store_true", help="書かずに、今の PNG と同じかを確かめる")
    args = parser.parse_args()
    names = [name for name, _ in ICONS]
    if len(set(names)) != len(names):
        print("名前が重なっている", file=sys.stderr)
        return 2
    if not args.check:
        OUT_DIR.mkdir(parents=True, exist_ok=True)
    differences = 0
    written = 0
    for name, make in ICONS:
        ops = make()
        for size in SIZES:
            data = encode_png(size, render(ops, size))
            path = OUT_DIR / f"{name}_{size}.png"
            current = path.read_bytes() if path.exists() else None
            if current == data:
                continue
            if args.check:
                print(f"違う: {path.name}")
                differences += 1
            else:
                path.write_bytes(data)
                written += 1
    expected = {f"{name}_{size}.png" for name in names for size in SIZES}
    extra = sorted(p.name for p in OUT_DIR.glob("*.png") if p.name not in expected) if OUT_DIR.exists() else []
    for name in extra:
        print(f"台本に無い PNG: {name}")
    if args.check:
        print(f"確かめ: {len(expected)} 枚のうち、違う物 {differences} 枚、台本に無い物 {len(extra)} 枚")
        return 1 if differences or extra else 0
    print(f"書いた: {written} 枚（全部で {len(expected)} 枚）。台本に無い物 {len(extra)} 枚")
    return 0


if __name__ == "__main__":
    sys.exit(main())
