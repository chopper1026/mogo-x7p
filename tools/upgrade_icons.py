"""Generate 4-bit GRAY4 anti-aliased icon masks for src/mogo/app/upgrade_view.c.

Each icon is authored on a 24x24 Lucide-style vector grid and rasterized using
exact 8x8 (64x) supersampled signed-distance fields into 4-bit packed nibbles
(0 = black ink, 15 = transparent background; high nibble = even x, low = odd x).
"""
from __future__ import annotations

import math
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "assets/mogo/upgrade.inc"


def dist_segment(px: float, py: float, x0: float, y0: float, x1: float, y1: float) -> float:
    dx, dy = x1 - x0, y1 - y0
    l2 = dx * dx + dy * dy
    if l2 == 0.0:
        return math.hypot(px - x0, py - y0)
    t = max(0.0, min(1.0, ((px - x0) * dx + (py - y0) * dy) / l2))
    return math.hypot(px - (x0 + t * dx), py - (y0 + t * dy))


def dist_arc(px: float, py: float, cx: float, cy: float, r: float, a0_deg: float, a1_deg: float) -> float:
    """Distance to circular arc sweeping CCW in standard screen coords from a0 to a1 (deg, 0=+x, 90=+y)."""
    vx, vy = px - cx, py - cy
    ang = math.degrees(math.atan2(vy, vx)) % 360.0
    a0 = a0_deg % 360.0
    span = (a1_deg - a0_deg) % 360.0
    rel = (ang - a0) % 360.0
    if rel <= span:
        return abs(math.hypot(vx, vy) - r)
    e0x, e0y = cx + r * math.cos(math.radians(a0_deg)), cy + r * math.sin(math.radians(a0_deg))
    e1x, e1y = cx + r * math.cos(math.radians(a1_deg)), cy + r * math.sin(math.radians(a1_deg))
    return min(math.hypot(px - e0x, py - e0y), math.hypot(px - e1x, py - e1y))


def dist_round_polyline_u(px: float, py: float) -> float:
    """Bottom tray of download icon: U-shape with rounded bottom corners on 24x24 grid."""
    d = min(
        dist_segment(px, py, 4.5, 14.5, 4.5, 17.2),
        dist_segment(px, py, 19.5, 14.5, 19.5, 17.2),
        dist_segment(px, py, 6.8, 19.5, 17.2, 19.5),
        dist_arc(px, py, 6.8, 17.2, 2.3, 90.0, 180.0),
        dist_arc(px, py, 17.2, 17.2, 2.3, 0.0, 90.0),
    )
    return d


def sdf_check(x: float, y: float) -> float:
    return min(
        dist_segment(x, y, 5.2, 12.6, 9.8, 17.2),
        dist_segment(x, y, 9.8, 17.2, 19.0, 7.2),
    ) - 1.15


def sdf_up(x: float, y: float) -> float:
    return min(
        dist_segment(x, y, 12.0, 18.8, 12.0, 5.4),
        dist_segment(x, y, 6.0, 11.4, 12.0, 5.4),
        dist_segment(x, y, 18.0, 11.4, 12.0, 5.4),
    ) - 1.12


def sdf_download(x: float, y: float) -> float:
    return min(
        dist_segment(x, y, 12.0, 4.4, 12.0, 14.6),
        dist_segment(x, y, 7.6, 10.2, 12.0, 14.6),
        dist_segment(x, y, 16.4, 10.2, 12.0, 14.6),
        dist_round_polyline_u(x, y),
    ) - 1.05


def sdf_sync(x: float, y: float) -> float:
    # Lucide refresh-cw: two clean circular arcs with crisp arrowheads
    r = 7.6
    cx, cy = 12.0, 12.0
    # Top-left -> top-right arc: 205 deg to 335 deg (clockwise on screen = increasing angle!)
    # Tip at 335 deg: (cx + r*cos(335), cy + r*sin(335))
    a1_end = math.radians(335.0)
    t1x, t1y = cx + r * math.cos(a1_end), cy + r * math.sin(a1_end)
    # Bottom-right -> bottom-left arc: 25 deg to 155 deg
    a2_end = math.radians(155.0)
    t2x, t2y = cx + r * math.cos(a2_end), cy + r * math.sin(a2_end)
    return min(
        dist_arc(x, y, cx, cy, r, 205.0, 335.0),
        dist_segment(x, y, t1x, t1y, t1x - 4.0, t1y + 0.1),
        dist_segment(x, y, t1x, t1y, t1x - 0.3, t1y - 3.9),
        dist_arc(x, y, cx, cy, r, 25.0, 155.0),
        dist_segment(x, y, t2x, t2y, t2x + 4.0, t2y - 0.1),
        dist_segment(x, y, t2x, t2y, t2x + 0.3, t2y + 3.9),
    ) - 1.08


def sdf_alert(x: float, y: float) -> float:
    shaft = dist_segment(x, y, 12.0, 6.2, 12.0, 13.4) - 1.25
    dot = math.hypot(x - 12.0, y - 17.6) - 1.45
    return min(shaft, dot)


def rasterize(sdf, size: int) -> bytes:
    """8x8 supersampled GRAY4 mask (0=ink, 15=transparent)."""
    assert size % 2 == 0
    sub = 8
    scale = 24.0 / size
    out = bytearray()
    for py in range(size):
        row_nibbles = []
        for px in range(size):
            hits = 0
            for sy in range(sub):
                y = (py + (sy + 0.5) / sub) * scale
                for sx in range(sub):
                    x = (px + (sx + 0.5) / sub) * scale
                    if sdf(x, y) <= 0.0:
                        hits += 1
            # 0 = full ink, 15 = empty background
            gray = 15 - int(round(hits * 15.0 / (sub * sub)))
            row_nibbles.append(gray)
        for i in range(0, size, 2):
            out.append((row_nibbles[i] << 4) | row_nibbles[i + 1])
    return bytes(out)


def format_array(name: str, data: bytes) -> list[str]:
    lines = [f"static const unsigned char {name}[] = {{"]
    for i in range(0, len(data), 24):
        chunk = ",".join(str(b) for b in data[i : i + 24])
        lines.append(f"  {chunk},")
    lines.append("};")
    return lines


def main() -> None:
    icons = [
        ("upgrade_icon_check_48", sdf_check, 48),
        ("upgrade_icon_up_48", sdf_up, 48),
        ("upgrade_icon_download_48", sdf_download, 48),
        ("upgrade_icon_sync_48", sdf_sync, 48),
        ("upgrade_icon_alert_48", sdf_alert, 48),
        ("upgrade_icon_up_34", sdf_up, 34),
        ("upgrade_icon_sync_28", sdf_sync, 28),
    ]
    lines = [
        "/* SPDX-License-Identifier: GPL-3.0-only",
        " * 4-bit GRAY4 anti-aliased icons for upgrade_view.c.",
        " * Generated by tools/upgrade_icons.py (64x supersampled SDF). */",
    ]
    total = 0
    for name, fn, sz in icons:
        blob = rasterize(fn, sz)
        total += len(blob)
        lines.extend(format_array(name, blob))
    OUT.write_text("\n".join(lines) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
