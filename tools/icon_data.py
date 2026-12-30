"""Rasterize the line icons once on the build host (8-bit coverage masks).

All icons share a 24 unit grid, a stroke of two units and round ends. The
keys match the names of enum class Icon in src/ui/kit.hpp. Each entry lists
the pixel sizes used by the interface.
"""
from math import atan2, ceil, cos, floor, hypot, pi, radians, sin, sqrt
import re

THUMB = 'M7 10v11M7 10l4.2-7.4a2.4 2.4 0 0 1 3.4 2.5L14 9h5a2 2 0 0 1 2 2.4l-1.5 7.8A2.2 2.2 0 0 1 17.3 21H4.5A1.5 1.5 0 0 1 3 19.5v-8A1.5 1.5 0 0 1 4.5 10H7'
ICONS = {
    'Right': ('M4 12h16M13 5l7 7-7 7', (52, 48)),
    'Up': (THUMB, (50,)),
    'Down': (THUMB, (50,)),
    'Check': ('M4 12.5l5.5 5.5L20 6.5', (48, 38)),
    'List': ('M4 7h16M4 12h16M4 17h16', (44,)),
    'Speaker': ('M4 9.5v5h3.5L12 18.5v-13L7.5 9.5z', (48, 40)),
    'WaveNear': ('M15.5 9a4.2 4.2 0 0 1 0 6', (48, 40)),
    'WaveFar': ('M18 6.2a8.2 8.2 0 0 1 0 11.6', (48, 40)),
    'Back': ('M15 5l-7 7 7 7', (36,)),
    'Next': ('M9 6l6 6-6 6', (34,)),
    'Close': ('M6 6l12 12M18 6L6 18', (36,)),
    'Minus': ('M5 12h14', (52,)),
    'Plus': ('M5 12h14M12 5v14', (52,)),
    'Moon': ('M20.5 14.5A8.8 8.8 0 1 1 9.5 3.5a7 7 0 0 0 11 11z', (76, 42)),
    'Power': ('M12 3v8.5M7.2 6.2a8 8 0 1 0 9.6 0', (76, 42)),
    'Mic': ('M12 3a3 3 0 0 0-3 3v5a3 3 0 0 0 6 0V6a3 3 0 0 0-3-3zM5.5 11a6.5 6.5 0 0 0 13 0M12 17.5V21M9 21h6', (48,)),
    'Bubble': ('M12 3.5c5.2 0 9 3.2 9 7.5c0 4.3-3.8 7.5-9 7.5c-1.1 0-2.1-.1-3-.4L4.5 20.5l1-3.9C3.9 15.2 3 13.2 3 11c0-4.3 3.8-7.5 9-7.5z', (42,)),
    'Eyes': ('M9 9.7v2.6M15 9.7v2.6', (42,)),
    'Hang': ('M3 14.5c0-5.5 18-5.5 18 0l-.6 2.2-4.6-1-.4-3a12 12 0 0 0-6.8 0l-.4 3-4.6 1z', (50, 42)),
    'Cards': ('M8 3.5h11a1.5 1.5 0 0 1 1.5 1.5v11M5 7.5h10.5A1.5 1.5 0 0 1 17 9v10a1.5 1.5 0 0 1-1.5 1.5H5A1.5 1.5 0 0 1 3.5 19V9A1.5 1.5 0 0 1 5 7.5z', (76, 42)),
    'Sun': ('M12 8a4 4 0 1 0 0 8 4 4 0 0 0 0-8zM12 2.5v2M12 19.5v2M2.5 12h2M19.5 12h2M5.3 5.3l1.4 1.4M17.3 17.3l1.4 1.4M5.3 18.7l1.4-1.4M17.3 6.7l1.4-1.4', (42,)),
    'Wifi': ('M3 9.5a13 13 0 0 1 18 0M6.5 13a8 8 0 0 1 11 0M10 16.5a3 3 0 0 1 4 0M12 19.8v.1', (42,)),
    'Erase': ('M9 5h11v14H9l-6-7zM12 9.5l5 5M17 9.5l-5 5', (36,)),
    'Shift': ('M12 4l8 8h-4v7H8v-7H4z', (36,)),
    'Top': ('M12 20V5M5.5 11.5L12 5l6.5 6.5', (36,)),
    'WorryLeft': ('M7.42 13.14L16.58 10.86', (122,)),
    'WorryRight': ('M7.42 10.86L16.58 13.14', (122,)),
}


def arc(x0, y0, rx, ry, turn, large, sweep, x1, y1):
    if not rx or not ry or (x0, y0) == (x1, y1):
        return [(x1, y1)]
    p = radians(turn)
    dx, dy = (x0 - x1) / 2, (y0 - y1) / 2
    u, v = cos(p) * dx + sin(p) * dy, cos(p) * dy - sin(p) * dx
    grow = u * u / (rx * rx) + v * v / (ry * ry)
    if grow > 1:
        rx, ry = rx * sqrt(grow), ry * sqrt(grow)
    q = rx * rx * v * v + ry * ry * u * u
    k = sqrt(max(0, (rx * rx * ry * ry - q) / q)) * (-1 if large == sweep else 1)
    cu, cv = k * rx * v / ry, -k * ry * u / rx
    cx = cos(p) * cu - sin(p) * cv + (x0 + x1) / 2
    cy = sin(p) * cu + cos(p) * cv + (y0 + y1) / 2
    a = atan2((v - cv) / ry, (u - cu) / rx)
    d = atan2((-v - cv) / ry, (-u - cu) / rx) - a
    d += 2 * pi if sweep and d < 0 else -2 * pi if not sweep and d > 0 else 0
    n = max(2, ceil(abs(d) * max(rx, ry) * 1.5))
    return [(cx + rx * cos(a + d * i / n) * cos(p) - ry * sin(a + d * i / n) * sin(p),
             cy + rx * cos(a + d * i / n) * sin(p) + ry * sin(a + d * i / n) * cos(p)) for i in range(1, n + 1)]


def segments(path):
    """Flatten the SVG path subset M L H V C A Z into straight pieces."""
    tokens = re.findall(r'[A-Za-z]|-?(?:\d+\.?\d*|\.\d+)', path)
    out, at, start, command, i = [], (0, 0), (0, 0), '', 0
    count = dict(m=2, l=2, h=1, v=1, c=6, a=7, z=0)

    def line(to):
        nonlocal at
        out.append((*at, *to))
        at = to
    while i < len(tokens):
        if tokens[i].isalpha():
            command = tokens[i]
            i += 1
        kind = command.lower()
        n = [float(t) for t in tokens[i:i + count[kind]]]
        assert len(n) == count[kind], path
        i += count[kind]
        ox, oy = at if command.islower() else (0, 0)
        if kind == 'm':
            at = start = (ox + n[0], oy + n[1])
            command = 'l' if command == 'm' else 'L'
        elif kind == 'l':
            line((ox + n[0], oy + n[1]))
        elif kind == 'h':
            line((ox + n[0], at[1]))
        elif kind == 'v':
            line((at[0], oy + n[0]))
        elif kind == 'z':
            line(start)
        elif kind == 'a':
            for p in arc(*at, n[0], n[1], n[2], n[3], n[4], ox + n[5], oy + n[6]):
                line(p)
        else:
            p = [at] + [(ox + n[j], oy + n[j + 1]) for j in (0, 2, 4)]
            for j in range(1, 17):
                t = j / 16
                k = ((1 - t) ** 3, 3 * t * (1 - t) ** 2, 3 * t * t * (1 - t), t ** 3)
                line(tuple(sum(w * q[m] for w, q in zip(k, p)) for m in (0, 1)))
    return out


def mask(name, size):
    s = size / 24
    r = s * (7.28 if name.startswith('Worry') else 1)  # the two worried eyes are very thick strokes
    out = bytearray(size * size)
    for x0, y0, x1, y1 in segments(ICONS[name][0]):
        if name == 'Down':
            x0, y0, x1, y1 = 24 - x0, 24 - y0, 24 - x1, 24 - y1
        x0, y0, x1, y1 = x0 * s, y0 * s, x1 * s, y1 * s
        length = (x1 - x0) ** 2 + (y1 - y0) ** 2
        for j in range(max(0, floor(min(y0, y1) - r - 1)), min(size, ceil(max(y0, y1) + r + 1))):
            for i in range(max(0, floor(min(x0, x1) - r - 1)), min(size, ceil(max(x0, x1) + r + 1))):
                px, py = i + .5, j + .5
                t = max(0, min(1, ((px - x0) * (x1 - x0) + (py - y0) * (y1 - y0)) / length)) if length else 0
                d = hypot(px - x0 - t * (x1 - x0), py - y0 - t * (y1 - y0))
                a = max(0, min(255, round((r - d + .5) * 255)))
                out[j * size + i] = max(out[j * size + i], a)
    return bytes(out)
