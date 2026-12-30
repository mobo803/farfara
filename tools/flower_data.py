"""Rasterize the botanical artwork once on the build host.

Each size yields RGB565 pixels plus one byte per pixel that says when the
pixel appears while the blossom opens (0 = first, 250 = last). The device only
replays this order, forwards for opening and backwards for closing.
"""
from math import cos, hypot, radians, sin, sqrt
import struct

SIZES = {False: (200, 250), True: (176, 218), 'rest': (320, 400)}
UNIT = 216                      # height of the drawing in design units
TOTAL = 1130                    # milliseconds of the opening
PETALS = 34


def curve(a, b, c, d, steps=40):
    out = []
    for i in range(steps + 1):
        t = i / steps
        k = ((1 - t) ** 3, 3 * t * (1 - t) ** 2, 3 * t * t * (1 - t), t ** 3)
        out.append(tuple(sum(w * p[n] for w, p in zip(k, (a, b, c, d))) for n in (0, 1)))
    return out


EDGE = curve((1.8, 24), (3.8, 50), (3.2, 74), (0, 82))
STEM = curve((0, 22), (2, 58), (-6, 92), (3, 127))
SCALE = curve((1, 8), (9, 5), (14, -3), (14, -11), 12) + curve((14, -11), (6, -9), (1, -3), (1, 8), 12)


def half_width(r):
    for (w0, r0), (w1, r1) in zip(EDGE, EDGE[1:]):
        if r0 <= r <= r1:
            return w0 + (w1 - w0) * (r - r0) / (r1 - r0 or 1)
    return -9


def inside(poly, x, y):
    hit = False
    for (x0, y0), (x1, y1) in zip(poly, poly[1:] + poly[:1]):
        if (y0 > y) != (y1 > y) and x < (x1 - x0) * (y - y0) / (y1 - y0) + x0:
            hit = not hit
    return hit


def draw(size):
    w, h = SIZES[size]
    scale = h / UNIT
    rgb = [(0, 0, 0)] * (w * h)
    born = [255] * (w * h)

    def paint(bounds, cover, color, when):
        x0, y0, x1, y1 = bounds
        c = ((color >> 16) & 255, (color >> 8) & 255, color & 255)
        for j in range(max(0, int((y0 + 86) * scale - 2)), min(h, int((y1 + 86) * scale + 3))):
            for i in range(max(0, int(x0 * scale + w / 2 - 2)), min(w, int(x1 * scale + w / 2 + 3))):
                x, y = (i + .5 - w / 2) / scale, (j + .5) / scale - 86
                a = max(0, min(1, cover(x, y)))
                if a < .01:
                    continue
                k = j * w + i
                rgb[k] = tuple(n * a + o * (1 - a) for n, o in zip(c, rgb[k]))
                if a >= .35 or born[k] == 255:
                    born[k] = max(0, min(250, round(when(x, y) * 250 / TOTAL)))

    def stem(x, y):
        return (3.25 - min(hypot(x - u, y - v) for u, v in STEM)) * scale + .5
    paint((-8, 18, 8, 131), stem, 0x86B893, lambda x, y: (127 - y) * 2.9)
    for i, (ox, oy) in enumerate(((0, 46), (-1.5, 62), (-2, 78), (-1.5, 94), (0, 109))):
        poly = [(ox + (-u if i % 2 else u), oy + v) for u, v in SCALE]

        def leaf(x, y):
            return sum(inside(poly, x + dx / scale, y + dy / scale)
                       for dx in (-.375, -.125, .125, .375) for dy in (-.375, -.125, .125, .375)) / 16
        paint((ox - 15, oy - 12, ox + 15, oy + 9), leaf, 0xA8D9B6, lambda x, y, i=i: 330 + (4 - i) * 45)
    for offset, length, colors, first in ((0, 1, (0xFFC62B, 0xFFD447), 0), (5.3, .78, (0xFFE27A, 0xFFDB5C), 8)):
        for i in range(PETALS):
            a = radians(i * 360 / PETALS + offset)
            stretch = length * (.93 + .07 * sin(i * 5.1 + offset))
            dx, dy = sin(a), -cos(a)
            inner, outer = 24 * stretch, 82 * stretch

            def petal(x, y):
                along, across = x * dx + y * dy, abs(x * dy - y * dx)
                if along < inner - 1 or along > outer + 1:
                    return 0
                return (half_width(min(82, max(24, along / stretch))) - across) * scale + .5

            def opens(x, y):
                part = max(0, min(1, ((x * dx + y * dy) - inner) / (outer - inner)))
                return 290 + (i + first) * 9 + 450 * (1 - sqrt(1 - part))
            ends = (inner * dx, outer * dx, inner * dy, outer * dy)
            paint((min(ends[:2]) - 4, min(ends[2:]) - 4, max(ends[:2]) + 4, max(ends[2:]) + 4), petal, colors[i % 2], opens)

    def disc(cx, cy, r, color):
        paint((cx - r, cy - r, cx + r, cy + r), lambda x, y: (r - hypot(x - cx, y - cy)) * scale + .5, color,
              lambda x, y: 170 + 8 * hypot(x, y))
    disc(0, 0, 25, 0xF0A11C)
    for n, r in ((16, 18.5), (10, 11.5), (5, 5)):
        for i in range(n):
            disc(r * cos(i * 6.28319 / n), r * sin(i * 6.28319 / n), 2.5, 0xFFE27A)
    return w, h, rgb, born


def flower(small):
    w, h, rgb, born = draw(small)
    pixels = [(int(r) >> 3) << 11 | (int(g) >> 2) << 5 | int(b) >> 3 for r, g, b in rgb]
    return w, h, struct.pack('<' + 'H' * len(pixels), *pixels), bytes(born)


def resting():
    """The opened blossom of standby: a palette of 256 colours (B, G, R, A), then one byte per pixel."""
    w, h, rgb, _ = draw('rest')
    pixels = [tuple(map(int, c)) for c in rgb]
    step, groups = 4, {}
    while not groups or len(groups) > 256:  # neighbouring shades share their mean until all fit
        step, groups = step + 2, {}
        for c in pixels:
            groups.setdefault(tuple(v // step for v in c), []).append(c)
    palette, number = bytearray(), {}
    for key, members in groups.items():
        number[key] = len(number)
        black = (0, 0, 0) in members  # the ground stays exactly black
        palette += bytes(0 if black else round(sum(c[k] for c in members) / len(members)) for k in (2, 1, 0)) + b'\xff'
    palette += bytes(1024 - len(palette))
    return w, h, bytes(palette) + bytes(number[tuple(v // step for v in c)] for c in pixels)
