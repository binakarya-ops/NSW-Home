r"""Make a smooth, four times larger copy of every picture of the local icon pack,
for screens with more pixels than the capture the pack was cut from.

The pack's pictures are cut from a 1920x1080 capture. On a 1080p screen
NSW-Home draws them pixel for pixel; on a 2560x1440 or 3840x2160 screen they
would have to be stretched, and the capture's noisy, soft edges turn into
steps. This tool writes, next to each <name>.png, a <name>@4x.png with the same
shapes at the same places and in the same colours, but drawn again from their
outlines, with clean edges one of its own pixels wide.
NSW-Home uses those copies only above 1080p; the originals are never changed,
and at 1080p everything stays exactly as it is.

The pack stays on this PC: it is not part of NSW-Home and must not be
committed or redistributed.

Usage:  python tools/pack_smooth.py [pack folder] [--force] [--only PREFIX] [--check]

The folder defaults to %NSWHOME_DATA%\pack (or %APPDATA%\NSW-Home\pack when
that variable is unset). A copy that is already there and newer than its
picture is left alone unless --force is given, so the tool can be run again
after any of the other pack tools. --only limits the run to the pictures whose
name starts with PREFIX (sys_, bar_3_, dig_ ...).
Every copy that is written is shrunk back to the size of its picture and laid
over it: where a part of it is brighter or darker than the picture, or
heavier or lighter, the tool says so and ends with an error. --check does
only that, for the copies that are already there.
Needs Pillow and numpy. The whole pack takes about ten minutes.

How a picture is redrawn:
  Every separate shape in it is found, with the colour it has and how strong
  it is (a dim shape next to a bright one keeps its own strength). The line
  where the shape's soft captured edge is half way is followed all the way
  round and evened out along its length: the capture's grain and its pixel
  steps go, straight sides become straight, round corners become arcs, and
  the sharp corners the capture blunted are made sharp again. The line is
  moved in or out until the shape covers as much as it does in the picture,
  and the shape is filled again inside it in its one colour.
  A shape that such an outline does not give back (several strengths running
  into each other, strokes squeezed together while a mark folds away) is not
  outlined: its edges are only made narrower where they are.
  sys_0_*, bar_0_*: the red disc with the white mark. The disc is drawn as an
  exact circle fitted to the picture: one for the light theme's still picture
  and one, from the dark theme's still picture, for all the others (which
  were cut from the dark theme's capture), so that the disc does not move
  while the button's animation plays. The mark is redrawn on it like any
  other shape.
"""
import argparse
import math
import os
import sys

import numpy as np
from PIL import Image, ImageDraw

FACTOR = 4
SUFFIX = "@%dx" % FACTOR
PAD = 4              # empty original pixels added around a picture while it is worked on, so that every outline closes
LOW = 0.10           # a shape is what rises above this fraction of the picture's strongest ink
FAINT = 0.03         # ... and a faint one, looked for in what is left once those are drawn, what rises above this
SPECK = 12.0         # a faint patch smaller than this (original pixels, area) is the capture's dirt and is dropped
MISFIT = 0.16        # a redrawn shape may differ this much (of its strength, seen a little blurred) from the picture; else it is kept soft
UNEVEN = 0.12        # a shape whose inside varies by more than this fraction of its strength is not one flat colour
TOLERANCE = 0.16     # original pixels: an outline may be moved this far (on average) from where it was captured to even it out
SPANS = (3, 5, 8, 12, 18, 28, 44)  # how far along an outline (quarters of an original pixel, each way) evening out looks
STRAIGHT = 0.05      # original pixels: a stretch of outline that stays this close to a line is a straight side
CORNER = 0.36        # original pixels: two straight sides that pass this close to their crossing point meet in a sharp corner
LUMA = np.array([0.299, 0.587, 0.114])
# The old way, still used for shapes that are not flat (see sharpen()).
EDGE = 1.25          # width of a finished edge, in pixels of the large picture
SOFTEN = 0.35        # blur before sharpening, in pixels of the original: takes the capture's grain off the edges
REACH = 2.5          # how far across an edge its two levels are looked for, in pixels of the original
CRISP = (7.0, 12.0)  # captured edges up to the first width (large pixels) are made EDGE wide, from the second on left alone
FLAT = (0.05, 0.14)  # an edge lower than the first is left as it is (grain), higher than the second fully sharpened
# Roughly what the capture showed under a picture: the bar's colour in each theme.
DARK_BAR, LIGHT_BAR = (45, 45, 45), (230, 226, 230)
DISC_SEARCH = 50.5   # original pixels: the disc of the first button lies within this of the middle
# What the check allows between a picture and its copy shrunk back, in levels of 0..255.
CHECK_LEVEL = 12.0   # in the flat parts
CHECK_WEIGHT = 10.0  # anywhere, with both blurred by three original pixels


def blur(a, sigma):
    """Gaussian blur of a 2-D array, the border repeated."""
    if sigma <= 0:
        return a
    r = max(1, int(math.ceil(sigma * 3)))
    if a.size > 150000:
        # A large one: the same blur done on its frequencies, which is much quicker.
        p = np.pad(a, r, mode="edge")
        fy = np.fft.fftfreq(p.shape[0])[:, None]
        fx = np.fft.rfftfreq(p.shape[1])[None, :]
        keep = np.exp(-2.0 * (math.pi * sigma) ** 2 * (fx * fx + fy * fy))
        return np.fft.irfft2(np.fft.rfft2(p) * keep, s=p.shape)[r:-r, r:-r]
    k = np.exp(-0.5 * (np.arange(-r, r + 1) / sigma) ** 2)
    k /= k.sum()
    for axis in (0, 1):
        pad = [(0, 0), (0, 0)]
        pad[axis] = (r, r)
        p = np.pad(a, pad, mode="edge")
        a = sum(k[i] * np.take(p, np.arange(i, i + a.shape[axis]), axis=axis) for i in range(2 * r + 1))
    return a


def enlarge(a):
    """A 2-D array four times as large, bicubic."""
    img = Image.fromarray(a.astype(np.float32), "F")
    return np.asarray(img.resize((a.shape[1] * FACTOR, a.shape[0] * FACTOR), Image.BICUBIC), dtype=np.float64)


def sample(a, x, y):
    """Bilinear lookup at fractional positions, the border repeated."""
    h, w = a.shape
    x = np.clip(x, 0, w - 1)
    y = np.clip(y, 0, h - 1)
    x0 = np.minimum(x.astype(np.int64), w - 2) if w > 1 else np.zeros_like(x, dtype=np.int64)
    y0 = np.minimum(y.astype(np.int64), h - 2) if h > 1 else np.zeros_like(y, dtype=np.int64)
    fx, fy = x - x0, y - y0
    x1, y1 = np.minimum(x0 + 1, w - 1), np.minimum(y0 + 1, h - 1)
    return (a[y0, x0] * (1 - fx) + a[y0, x1] * fx) * (1 - fy) + (a[y1, x0] * (1 - fx) + a[y1, x1] * fx) * fy


def sharpen(level):
    """`level`: a 2-D array of 0..1 at the original size (opacity, or how much
    of one colour a pixel holds). Returns it four times as large with every
    edge about EDGE pixels wide, standing where the soft edge was half way
    between the levels on its two sides. Nothing is outlined, so this is what
    shapes that are not one flat colour get: a mark fading over another one
    keeps its levels, and an edge smeared by motion stays as soft as it was."""
    up = np.clip(blur(enlarge(level), SOFTEN * FACTOR), 0.0, 1.0)
    # Only where something changes nearby is there an edge to look at (most of
    # a picture is empty or solid).
    reach = int(math.ceil(REACH)) + 1
    padded = np.pad(level, reach, mode="edge")
    rows, cols = level.shape
    near = [padded[dy:dy + rows, dx:dx + cols] for dy in range(2 * reach + 1) for dx in range(2 * reach + 1)]
    busy = (np.max(near, axis=0) - np.min(near, axis=0)) > FLAT[0] / 2
    ys, xs = np.nonzero(np.repeat(np.repeat(busy, FACTOR, axis=0), FACTOR, axis=1))
    if ys.size == 0:
        return up
    gy, gx = np.gradient(blur(up, 1.0))
    steep = np.hypot(gx, gy)
    gx, gy = gx[ys, xs], gy[ys, xs]
    slope = np.hypot(gx, gy) + 1e-9
    nx, ny = gx / slope, gy / slope
    # Walk up the slope to the level the edge rises to and down it to the level
    # it leaves, stopping where the slope turns (the far side of a thin stroke,
    # the gap before the next shape).
    # On the way, the steepest the edge gets: how soft it is.
    top, low, most = up[ys, xs].copy(), up[ys, xs].copy(), steep[ys, xs].copy()
    rising, falling = np.ones(ys.shape, bool), np.ones(ys.shape, bool)
    for step in range(1, int(round(REACH * FACTOR)) + 1):
        v = sample(up, xs + nx * step, ys + ny * step)
        rising &= v >= top - 0.004
        top = np.where(rising & (v > top), v, top)
        most = np.where(rising, np.maximum(most, sample(steep, xs + nx * step, ys + ny * step)), most)
        v = sample(up, xs - nx * step, ys - ny * step)
        falling &= v <= low + 0.004
        low = np.where(falling & (v < low), v, low)
        most = np.where(falling, np.maximum(most, sample(steep, xs - nx * step, ys - ny * step)), most)
    hi, lo = up.copy(), up.copy()
    hi[ys, xs], lo[ys, xs] = top, low
    # The width of the soft edge as it was captured, in pixels of the large
    # picture. An edge about one original pixel wide becomes EDGE wide; one
    # that is much wider was a shape in motion, which is left as soft as it
    # was rather than given an outline its grain would make ragged.
    width = np.full(up.shape, 0.0)
    width[ys, xs] = (top - low) / np.maximum(most, 1e-6)
    width = blur(width, 1.0)
    t = np.clip((width - CRISP[0]) / (CRISP[1] - CRISP[0]), 0.0, 1.0)
    edge = EDGE + (np.maximum(width, EDGE) - EDGE) * t * t * (3 - 2 * t)
    hi, lo = blur(hi, 1.0), blur(lo, 1.0)
    hi = np.maximum(hi, lo)
    height = hi - lo
    # Distance to the half-way line, in pixels: positive on the high side.
    gy, gx = np.gradient(up)
    dist = (up - (hi + lo) / 2) / np.maximum(np.hypot(gx, gy), 1e-6)
    sharp = lo + height * np.clip(0.5 + dist / edge, 0.0, 1.0)
    t = np.clip((height - FLAT[0]) / (FLAT[1] - FLAT[0]), 0.0, 1.0)
    t = t * t * (3 - 2 * t)
    return np.clip(up * (1 - t) + sharp * t, 0.0, 1.0)


# ---- outlines ---------------------------------------------------------------

def _cell_table():
    """For each way the four corners of a cell of samples can be inside or
    outside, the pieces of outline that cross it: (side entered, side left),
    with the inside always on the same hand. Corners: top left 1, top right 2,
    bottom right 4, bottom left 8. The two ways with opposite corners inside
    come twice: joined through the middle (True) or not."""
    corner = {1: (0.0, 0.0), 2: (1.0, 0.0), 4: (1.0, 1.0), 8: (0.0, 1.0)}
    mid = {"T": (0.5, 0.0), "R": (1.0, 0.5), "B": (0.5, 1.0), "L": (0.0, 0.5)}
    ends = {"T": (1, 2), "R": (2, 4), "B": (8, 4), "L": (1, 8)}
    beside = {1: ("T", "L"), 2: ("T", "R"), 4: ("R", "B"), 8: ("B", "L")}

    def turned(a, b, p, inside):
        (ax, ay), (bx, by), (px, py) = mid[a], mid[b], corner[p]
        left = (bx - ax) * (py - ay) - (by - ay) * (px - ax) > 0
        return (a, b) if left == inside else (b, a)

    table = {}
    for case in range(1, 15):
        if case in (5, 10):
            inside = [c for c in corner if case & c]
            outside = [c for c in corner if not case & c]
            table[(case, True)] = [turned(*beside[c], c, False) for c in outside]
            table[(case, False)] = [turned(*beside[c], c, True) for c in inside]
            continue
        a, b = [s for s in "TRBL" if bool(case & ends[s][0]) != bool(case & ends[s][1])]
        p = [c for c in corner if case & c][0]
        table[(case, None)] = [turned(a, b, p, True)]
    return table


CELLS = _cell_table()


def outlines(f, level):
    """The closed lines along which `f` (2-D) crosses `level`, each an n x 2
    array of x, y in sample positions (a sample is at whole numbers). The
    border of `f` must be below the level. The inside is on the same hand all
    the way round every line, so a line round a shape and a line round a hole
    in it run in opposite directions."""
    h, w = f.shape
    inside = f > level
    case = (inside[:-1, :-1] * 1 + inside[:-1, 1:] * 2 + inside[1:, 1:] * 4 + inside[1:, :-1] * 8).astype(np.int8)
    middle = (f[:-1, :-1] + f[:-1, 1:] + f[1:, 1:] + f[1:, :-1]) / 4 > level
    n = h * w
    enter, leave = [], []
    busy_y, busy_x = np.nonzero((case > 0) & (case < 15))
    busy_case, busy_mid = case[busy_y, busy_x], middle[busy_y, busy_x]

    def side(s, y, x):
        return {"T": y * w + x, "B": (y + 1) * w + x, "L": n + y * w + x, "R": n + y * w + x + 1}[s]

    for (c, joined), pieces in CELLS.items():
        sel = busy_case == c
        if joined is not None:
            sel &= busy_mid == joined
        if not sel.any():
            continue
        for a, b in pieces:
            enter.append(side(a, busy_y[sel], busy_x[sel]))
            leave.append(side(b, busy_y[sel], busy_x[sel]))
    if not enter:
        return []
    following = dict(zip(np.concatenate(enter).tolist(), np.concatenate(leave).tolist()))
    lines = []
    while following:
        e, nxt = following.popitem()
        ids = [e]
        while nxt in following:
            ids.append(nxt)
            nxt = following.pop(nxt)
        ids = np.asarray(ids, dtype=np.int64)
        if ids.size < 3:
            continue
        upright = ids >= n
        r = ids % n
        y, x = r // w, r % w
        v0 = f[y, x]
        v1 = np.where(upright, f[np.minimum(y + 1, h - 1), x], f[y, np.minimum(x + 1, w - 1)])
        t = np.clip((level - v0) / np.where(v1 == v0, 1.0, v1 - v0), 0.0, 1.0)
        lines.append(np.column_stack([x + np.where(upright, 0.0, t), y + np.where(upright, t, 0.0)]))
    return lines


def area(p):
    """Signed area inside a closed line."""
    x, y = p[:, 0], p[:, 1]
    return 0.5 * float(np.sum(x * np.roll(y, -1) - np.roll(x, -1) * y))


def spaced(p, step=1.0):
    """The closed line `p` again, as points `step` apart along it."""
    q = np.vstack([p, p[:1]])
    d = np.hypot(np.diff(q[:, 0]), np.diff(q[:, 1]))
    s = np.concatenate([[0.0], np.cumsum(d)])
    n = max(8, int(round(s[-1] / step)))
    t = np.arange(n) * (s[-1] / n)
    return np.column_stack([np.interp(t, s, q[:, 0]), np.interp(t, s, q[:, 1])])


def _fits(q, m, degree):
    """Each point of the closed line `q` with the 2m+1 points around it
    fitted by a curve of the given degree along the line: where the fit puts
    the point, and how far (root mean square) the points lie from it."""
    j = np.arange(-m, m + 1, dtype=np.float64)
    basis = [np.ones_like(j), j, j * j - np.mean(j * j)][:degree + 1]
    basis = [b / math.sqrt(float(np.sum(b * b))) for b in basis]
    ext = np.vstack([q[-m:], q, q[:m]])
    fit = np.zeros_like(q)
    left = np.zeros(len(q))
    for d in (0, 1):
        v = ext[:, d]
        left += np.convolve(v * v, np.ones(2 * m + 1), "valid")
        for b in basis:
            a = np.convolve(v, b[::-1], "valid")
            left -= a * a
            fit[:, d] += a * b[m]
    return fit, np.sqrt(np.maximum(left, 0.0) / (2 * m + 1))


def even(p, tolerance):
    """Evens a closed line out along its length. `p`: points one pixel apart.
    Every point is moved to where a gentle curve through its neighbours puts
    it, with as many neighbours as go on lying close to such a curve: a long
    straight or gently bent side is evened over its whole length, a tight
    bend over a little, and a corner (where no curve fits) is left alone."""
    n = len(p)
    middle = p.mean(axis=0)
    q = p - middle
    out = q.copy()
    keep = np.ones(n)
    for m in SPANS:
        if 2 * m + 1 > 0.7 * n:
            break
        fit, off = _fits(q, m, 2)
        t = np.clip((1.3 * tolerance - off) / (0.6 * tolerance), 0.0, 1.0)
        keep = np.minimum(keep, t * t * (3 - 2 * t))
        out = out * (1 - keep[:, None]) + fit * keep[:, None]
    return out + middle


def straight_sides(p, m, off_most, shortest, widest, taken):
    """The stretches of the closed line `p` that are straight: every point
    with the m points on each side of it within `off_most` (root mean square)
    of a line, at least `shortest` points long, and as a whole never further
    than `widest` from one line. Points already `taken` are left out. Returns
    a list of (the points' numbers in order, a point of the line, its
    direction) and marks the points taken."""
    n = len(p)
    if n < 6 * m:
        return []
    _, off = _fits(p - p.mean(axis=0), m, 1)
    flat = (off < off_most) & ~taken
    if flat.all() or not flat.any():
        return []
    # Runs of straight points, starting from a point that is not.
    order = (np.arange(n) + int(np.argmin(flat))) % n
    edges = np.flatnonzero(np.diff(np.concatenate([[0], flat[order].astype(np.int8), [0]])))
    sides = []
    for a, b in zip(edges[::2], edges[1::2]):
        # The fit looked m points each way: the side itself reaches about half that further.
        idx = order[np.arange(a - m // 2, b + m // 2) % n] if b - a + m < n else order[a:b]
        idx = idx[~taken[idx]]
        if len(idx) < shortest or np.any(np.diff(idx) % n != 1):
            continue
        pts = p[idx]
        c = pts.mean(axis=0)
        d = np.linalg.svd(pts - c, full_matrices=False)[2][0]
        if np.dot(pts[-1] - pts[0], d) < 0:
            d = -d
        if np.max(np.abs((pts - c) @ np.array([-d[1], d[0]]))) > widest:
            continue
        # Upright or level when within half a degree of it.
        for axis in (0, 1):
            if abs(d[1 - axis]) < 0.009:
                d = np.where(np.arange(2) == axis, 1.0 if d[axis] > 0 else -1.0, 0.0)
        taken[idx] = True
        sides.append((idx, c, d))
    return sides


def long_sides(p, widest, taken):
    """The long straight sides of the closed line `p`, grain and all. The
    line is cut at its corners (where it turns by more than 40 degrees within
    a few pixels); a stretch between two corners that is long, lies within
    `widest` of one line (half as much again for a slanted side, which the
    capture shows in steps of a whole pixel) and does not bow is a straight
    side. Over such a
    side the capture leaves slow waves and pixel steps, more so right before
    a corner, which evening cannot tell from a bend: the whole side goes onto
    its line, from the first to the last point where the outline runs along
    it. Returns a list of (the points' numbers in order, a point of the
    line, its direction) and marks the points taken."""
    n = len(p)
    if n < 20 * FACTOR:
        return []
    far, near = 3 * FACTOR, FACTOR

    def heading(a, b):
        d = np.roll(p, -b, axis=0) - np.roll(p, -a, axis=0)
        return np.arctan2(d[:, 1], d[:, 0])

    turn = np.abs((heading(near, far) - heading(-far, -near) + math.pi) % (2 * math.pi) - math.pi)
    peak = (turn > math.radians(40)) & (turn >= np.roll(turn, 1)) & (turn > np.roll(turn, -1))
    corners = np.flatnonzero(peak)
    if len(corners) < 2:
        return []
    along = heading(-2, 2)
    sides = []
    for a, b in zip(corners, np.roll(corners, -1)):
        length = (b - a) % n
        if length < 10 * FACTOR + 2 * far:
            continue
        idx = (a + np.arange(length + 1)) % n
        inner = idx[far:-far]
        middle = inner[len(inner) // 5:len(inner) - len(inner) // 5]
        c, d, most, first, last = None, None, widest, 0, 0
        for use in (middle, None):
            pts = p[middle if use is not None else idx[first:last + 1]]
            c = pts.mean(axis=0)
            d = np.linalg.svd(pts - c, full_matrices=False)[2][0]
            if np.dot(p[inner[-1]] - p[inner[0]], d) < 0:
                d = -d
            most = widest * (1.5 if min(abs(d[0]), abs(d[1])) > 0.035 else 1.0)
            off = (p[idx] - c) @ np.array([-d[1], d[0]])
            lean = np.abs((along[idx] - math.atan2(d[1], d[0]) + math.pi) % (2 * math.pi) - math.pi)
            runs = np.flatnonzero((np.abs(off) <= most) & (lean < math.radians(8)))
            if len(runs) < 2:
                break
            first, last = int(runs[0]), int(runs[-1])
        else:
            own = idx[first:last + 1]
            off = (p[own] - c) @ np.array([-d[1], d[0]])
            t = (p[own] - c) @ d
            if len(own) < 10 * FACTOR or np.abs(off).max() > most or taken[own].any():
                continue
            # Not a side that bows (a wide arc between two corners).
            half = max(float(np.abs(t).max()), 1.0)
            if abs(np.polyfit(t / half, off, 2)[0]) > 0.4 * widest or math.sqrt(float(np.mean(off * off))) > 0.45 * widest:
                continue
            for axis in (0, 1):
                if abs(d[1 - axis]) < 0.009:
                    d = np.where(np.arange(2) == axis, 1.0 if d[axis] > 0 else -1.0, 0.0)
            taken[own] = True
            sides.append((own, c, d))
    return sides


def squared(p, raw, straight, corner):
    """Makes straight sides straight and their corners sharp. Long sides
    between corners first (long_sides), then any stretch of the closed line
    `p` that stays within `straight` of a line: they are put on that line
    (upright or level when they nearly are). Where two sides cross within
    `corner` of the outline as it was captured (`raw`, the same points
    before any evening), the bend between them (the capture rounds every
    corner by a fraction of a pixel, and evening rounds it more) is replaced
    by the corner itself. A corner that was drawn round passes further from
    that crossing point and stays round."""
    n = len(p)
    taken = np.zeros(n, dtype=bool)
    sides = long_sides(p, 0.75 * FACTOR, taken)
    sides += straight_sides(p, 5, straight, 8, 2.5 * straight, taken)
    if not sides:
        return p
    sides.sort(key=lambda side: side[0][0])
    out = p.copy()
    for idx, c, d in sides:
        out[idx] = c + np.outer((p[idx] - c) @ d, d)
    for k in range(len(sides) if len(sides) > 1 else 0):
        (ia, ca, da), (ib, cb, db) = sides[k], sides[(k + 1) % len(sides)]
        gap = (ib[0] - ia[-1]) % n
        cross = da[0] * db[1] - da[1] * db[0]
        if gap > 7 * FACTOR or abs(cross) < 0.5:
            continue  # far apart, or not much of an angle
        t = ((cb[0] - ca[0]) * db[1] - (cb[1] - ca[1]) * db[0]) / cross
        x = ca + t * da
        between = (ia[-1] + np.arange(1, gap)) % n
        reach = np.concatenate([ia[-3:], between, ib[:3]])
        if np.min(np.hypot(*(raw[reach] - x).T)) <= corner:
            # A sharp corner: the points between the sides go onto the sides, up to the corner.
            for i in between:
                on_a = ca + np.dot(p[i] - ca, da) * da
                on_b = cb + np.dot(p[i] - cb, db) * db
                past_a = np.dot(on_a - x, da) > 0
                past_b = np.dot(on_b - x, db) < 0
                out[i] = x if past_a and past_b else on_b if past_a else on_a if past_b else (
                    on_a if np.hypot(*(p[i] - on_a)) < np.hypot(*(p[i] - on_b)) else on_b)
            out[between[len(between) // 2] if len(between) else ia[-1]] = x
            continue
        # A round corner: the arc of a circle that touches both sides and
        # passes where the outline does (the capture's pixels show a small
        # round corner as a slant).
        if len(between) < 3:
            continue
        ua, ub = -da, db
        half = 0.5 * math.acos(float(np.clip(np.dot(ua, ub), -1.0, 1.0)))
        if half < 0.3 or half > 1.3:
            continue
        mid = (ua + ub) / max(float(np.hypot(*(ua + ub))), 1e-9)
        pts = p[between]

        def miss(r):
            return float(np.mean((np.hypot(*(pts - (x + mid * r / math.sin(half))).T) - r) ** 2))

        radii = np.arange(0.5 * FACTOR, 6.0 * FACTOR, 0.25)
        r = float(radii[int(np.argmin([miss(v) for v in radii]))])
        reach_a, reach_b = np.dot(p[ia[0]] - x, ua), np.dot(p[ib[-1]] - x, ub)
        touch = r / math.tan(half)
        if math.sqrt(miss(r)) > 0.5 * FACTOR or touch > 0.5 * min(reach_a, reach_b):
            continue
        centre = x + mid * r / math.sin(half)
        # Every point between the two places where the arc touches the sides goes onto the arc.
        on = [i for i in np.concatenate([ia, between, ib])
              if (np.dot(p[i] - x, ua) < touch and i in ia) or (np.dot(p[i] - x, ub) < touch and i in ib) or i in between]
        a0 = math.atan2(*(x + ua * touch - centre)[::-1])
        a1 = math.atan2(*(x + ub * touch - centre)[::-1])
        sweep = (a1 - a0 + math.pi) % (2 * math.pi) - math.pi
        for j, i in enumerate(on):
            ang = a0 + sweep * (j + 0.5) / len(on)
            out[i] = centre + r * np.array([math.cos(ang), math.sin(ang)])
    return out


def cornered(lines, raws, want, width, height, x0, y0, turn):
    """Makes the sharp corners sharp again: the ends of strokes, the corners
    of lettering. The line where a soft edge is half way cuts every corner
    off (the corner's own pixel is less than half covered), and evening
    rounds it a little more. Where the outline as it was captured (`raws`)
    turns by more than 50 degrees within a pixel and a half, the lines the
    outline follows a little before and a little after the bend are
    continued until they cross. Whether the corner really reached that far is
    read from the picture: `want` is how much of every original pixel the
    shape covers (see weighed), and when the pixels round the bend hold
    about as much more as the outline would gain by going through the
    crossing point, it does. A round end holds no such ink and stays round.
    Only corners that point outwards: one that points inwards stays as
    blunt as it is, which shows much less."""
    rows, cols = want.shape
    cover = np.zeros((rows * FACTOR, cols * FACTOR))
    cover[y0:y0 + height, x0:x0 + width] = filled(lines, width, height, turn)
    more = want - cover.reshape(rows, FACTOR, cols, FACTOR).mean(axis=(1, 3))
    yy, xx = np.mgrid[0:rows, 0:cols] + 0.5
    out = []
    for p, raw in zip(lines, raws):
        n = len(p)
        out.append(p)
        if n < 24:
            continue

        def heading(a, b):
            d = np.roll(raw, -b, axis=0) - np.roll(raw, -a, axis=0)
            return np.arctan2(d[:, 1], d[:, 0])

        bend = np.abs((heading(2, 6) - heading(-6, -2) + math.pi) % (2 * math.pi) - math.pi)
        peak = bend > math.radians(50)
        for d in (1, 2, 3):
            peak &= (bend >= np.roll(bend, d)) & (bend > np.roll(bend, -d))
        corners = np.flatnonzero(peak)
        if len(corners) == 0:
            continue
        new = p.copy()

        def line(c, step, room):
            """The line the outline follows on one side of corner c (step -1:
            before it, +1: after): a point of it and its direction."""
            if room < 6:
                return None
            use = [4, 5, 6, 7, 8, 9] if room >= 14 else list(range(3, room - 2))
            pts = p[[(c + step * k) % n for k in use]]
            if len(pts) >= 3:
                at = pts.mean(axis=0)
                d = np.linalg.svd(pts - at, full_matrices=False)[2][0]
                return at, d
            m = (c + step * (room // 2)) % n
            d = p[(m + 2) % n] - p[(m - 2) % n]
            return p[m], d / max(float(np.hypot(*d)), 1e-9)

        for i, c in enumerate(corners):
            before = (c - corners[i - 1]) % n or n
            after = (corners[(i + 1) % len(corners)] - c) % n or n
            a, b = line(c, -1, before), line(c, 1, after)
            if a is None or b is None:
                continue
            (pa, da), (pb, db) = a, b
            cross = da[0] * db[1] - da[1] * db[0]
            if abs(cross) < 0.85:
                continue  # the two lines must meet at 60 to 120 degrees
            x = pa + ((pb[0] - pa[0]) * db[1] - (pb[1] - pa[1]) * db[0]) / cross * da
            if np.hypot(*(raw[c] - x)) > 0.6 * FACTOR:
                continue
            ka, kb = min(5, before // 2), min(5, after // 2)
            path = p[[(c + k) % n for k in range(-ka, kb + 1)]]
            gain = abs(area(np.vstack([path, x]))) / FACTOR ** 2  # original pixels, area
            if gain < 0.02:
                continue
            at = (x + (x0, y0)) / FACTOR
            round_it = (xx - at[0]) ** 2 + (yy - at[1]) ** 2 < 1.6 ** 2
            inwards = cover[int(np.clip(x[1] + y0, 0, rows * FACTOR - 1)), int(np.clip(x[0] + x0, 0, cols * FACTOR - 1))] > 0.5
            if inwards or float(more[round_it].sum()) < 0.5 * gain:
                continue
            # The points round the bend go onto the two lines, the middle one onto the corner.
            for k in range(1, ka + 1):
                q = p[(c - k) % n]
                new[(c - k) % n] = pa + np.dot(q - pa, da) * da if np.dot(q - x, pa - x) > 0 else x
            for k in range(1, kb + 1):
                q = p[(c + k) % n]
                new[(c + k) % n] = pb + np.dot(q - pb, db) * db if np.dot(q - x, pb - x) > 0 else x
            new[c] = x
        out[-1] = new
    return out


def weighed(lines, want, width, height, x0, y0, turn):
    """Moves the closed lines (x, y in pixels of a width x height box) in or
    out until the shape they enclose covers as much of every original pixel as
    the picture says. `want`: that cover (0..1) per original pixel, for the
    box grown to whole original pixels, which starts x0, y0 large pixels
    before it. The line where a soft edge is half way is not quite where the
    edge was: between two pixels it is up to a tenth of a pixel off, the same
    way all along a level or upright side, which would make strokes a little
    fatter or thinner than they are. Only the slow part of the difference is
    taken: the capture's grain stays out."""
    rows, cols = want.shape
    for _ in range(3):
        cover = np.zeros((rows * FACTOR, cols * FACTOR))
        cover[y0:y0 + height, x0:x0 + width] = filled(lines, width, height, turn)
        missing = want - cover.reshape(rows, FACTOR, cols, FACTOR).mean(axis=(1, 3))
        moved = []
        for p in lines:
            n = len(p)
            t = np.roll(p, -1, axis=0) - np.roll(p, 1, axis=0)
            t /= np.maximum(np.hypot(t[:, 0], t[:, 1]), 1e-9)[:, None]
            out = -turn * np.column_stack([-t[:, 1], t[:, 0]])
            at = (p + (x0, y0)) / FACTOR  # in original pixels
            push = np.zeros(n)
            steps = np.linspace(-1.0, 1.0, 9)
            for d in steps:
                xi = np.clip(np.floor(at[:, 0] + d * out[:, 0]).astype(np.int64), 0, cols - 1)
                yi = np.clip(np.floor(at[:, 1] + d * out[:, 1]).astype(np.int64), 0, rows - 1)
                push += missing[yi, xi] * (steps[1] - steps[0])
            sigma = min(4.0 * FACTOR, n / 6.0)
            r = int(min(math.ceil(3 * sigma), (n - 1) // 2))
            k = np.exp(-0.5 * (np.arange(-r, r + 1) / sigma) ** 2)
            push = np.convolve(np.concatenate([push[-r:], push, push[:r]]), k / k.sum(), "valid") if r > 0 else push
            moved.append(p + (FACTOR * 0.8 * np.clip(push, -0.3, 0.3))[:, None] * out)
        lines = moved
    return lines


def filled(lines, width, height, turn):
    """How much of each pixel of a width x height picture lies inside the
    closed lines (x, y in pixels; a line inside another one is a hole). `turn`
    is +1 or -1: which hand the inside is on."""
    fine = 4
    mask = np.zeros((height * fine, width * fine), dtype=bool)
    for p in lines:
        # Pillow fills up to and including the line: half a fine pixel too far out.
        t = np.roll(p, -1, axis=0) - np.roll(p, 1, axis=0)
        t /= np.maximum(np.hypot(t[:, 0], t[:, 1]), 1e-9)[:, None]
        q = p * fine + turn * 0.5 * np.column_stack([-t[:, 1], t[:, 0]])
        x0 = max(0, int(math.floor(q[:, 0].min())) - 1)
        y0 = max(0, int(math.floor(q[:, 1].min())) - 1)
        x1 = min(width * fine, int(math.ceil(q[:, 0].max())) + 2)
        y1 = min(height * fine, int(math.ceil(q[:, 1].max())) + 2)
        if x1 <= x0 or y1 <= y0:
            continue
        img = Image.new("1", (x1 - x0, y1 - y0), 0)
        ImageDraw.Draw(img).polygon([(float(x - x0), float(y - y0)) for x, y in q], fill=1)
        mask[y0:y1, x0:x1] ^= np.asarray(img, dtype=bool)
    return mask.reshape(height, fine, width, fine).mean(axis=(1, 3))


def shrunk(mask, r):
    """A 2-D mask with r pixels taken off all round."""
    out = mask.copy()
    for axis in (0, 1):
        acc = out.copy()
        for d in range(1, r + 1):
            for s in (-d, d):
                moved = np.roll(out, s, axis=axis)
                edge = [slice(None), slice(None)]
                edge[axis] = slice(0, s) if s > 0 else slice(s, None)
                moved[tuple(edge)] = False
                acc &= moved
        out = acc
    return out


def labelled(big, low):
    """The separate shapes of `big` (2-D, above `low`): a picture of numbers
    (0: none, k: shape k) and, per shape, the box x0, y0, x1, y1 around it."""
    lines = [(abs(area(p)), area(p), p) for p in outlines(big, low)]
    lines.sort(key=lambda item: -item[0])
    label = Image.new("I", (big.shape[1], big.shape[0]), 0)
    draw = ImageDraw.Draw(label)
    boxes = []
    turn = 0
    for size, signed, p in lines:
        if size < 1.0:
            break
        if turn == 0:
            turn = 1 if signed > 0 else -1  # the largest line is round a shape, not a hole
        outer = (signed > 0) == (turn > 0)
        if outer:
            boxes.append((max(0, int(p[:, 0].min()) - 1), max(0, int(p[:, 1].min()) - 1),
                          min(big.shape[1], int(p[:, 0].max()) + 3), min(big.shape[0], int(p[:, 1].max()) + 3)))
        draw.polygon([(float(x), float(y)) for x, y in p], fill=len(boxes) if outer else 0)
    return np.asarray(label, dtype=np.int32), boxes, turn or 1


class Part:
    """One shape redrawn: `cover` (0..1) at box x0, y0 of the large picture,
    and `ink`: what the shape at full cover adds to the ground, per channel."""

    def __init__(self, x0, y0, cover, ink, soft=False):
        self.x0, self.y0, self.cover, self.ink, self.soft = x0, y0, cover, ink, soft


def measured(left, size, label, boxes, direction, plain=None):
    """What each labelled shape is: its colour, how much of that colour every
    pixel of its box holds, how strong it is, and whether it is one flat
    strength. `left`: what each pixel adds to the ground; `size`: how much
    that is. `plain`: the same as `left` with every original pixel simply
    repeated, when there is such a thing: strengths are read there, because
    the smooth enlargement swings a few percent past the true value in the
    middle of a narrow stroke."""
    channels = left.shape[2]
    shapes = []
    for k, (x0, y0, x1, y1) in enumerate(boxes, start=1):
        own = label[y0:y1, x0:x1] == k
        if own.sum() < FACTOR ** 2:
            continue  # less than a pixel: grain
        s = left[y0:y1, x0:x1]
        if direction is None:
            ink = np.median(s[own & (size[y0:y1, x0:x1] >= 0.6 * size[y0:y1, x0:x1][own].max())], axis=0)
            u = ink / max(float(np.sqrt((ink * ink).sum())), 1e-9)
        else:
            u = np.asarray(direction, dtype=np.float64)
        # How much of the shape's colour each pixel holds. Read from the
        # brightness when that tells the colour from the ground: video keeps
        # colour at half the resolution and a little to one side of it.
        read = LUMA / float(u @ LUMA) if channels == 3 and abs(float(u @ LUMA)) >= 0.25 else u
        held = np.where(own, s @ read, 0.0)
        peak = float(np.percentile(held[own], 98))
        if peak <= 0:
            continue
        true = held if plain is None else plain[y0:y1, x0:x1] @ read
        shape = dict(k=k, box=(x0, y0, x1, y1), u=u, held=held, own=own, true=true, base=0.0, uneven=False, thin=False,
                     size=float(own.sum()) / FACTOR ** 2)
        # Its strength: that of its inside, away from the soft edges, with
        # the fine pattern a fading shape is captured with blurred away.
        core = own & (held >= 0.5 * peak)
        inside = blur(held, FACTOR)
        gy, gx = np.gradient(inside)
        level_ground = np.hypot(gx, gy) < 0.02 * peak
        body = shrunk(core, 2 * FACTOR) & level_ground
        slim = shrunk(core, FACTOR)
        if body.sum() < 16 and slim.sum() < 16:
            # Too thin to have an inside: as strong as its strongest parts.
            shape.update(level=float(np.percentile(true[core], 85)), thin=True)
        elif body.sum() < 16:
            # Strokes a few pixels wide: their middle is their strength.
            shape["level"] = float(np.percentile(true[slim], 75))
        else:
            v = inside[body]
            lo, hi = np.percentile(v, [10, 90])
            shape["level"] = float(true[body & (inside >= lo) & (inside <= hi)].mean())
            fainter = shrunk(own, 2 * FACTOR) & level_ground & (inside < 0.75 * shape["level"]) & (inside > 0.5 * LOW * peak)
            if hi - lo > UNEVEN * peak:
                # Two strengths in one shape, both strong (a mark over a
                # copy of itself that is fading).
                strong, weak = v >= lo + 0.6 * (hi - lo), v <= lo + 0.4 * (hi - lo)
                if min(strong.sum(), weak.sum()) >= 16 and strong.sum() + weak.sum() >= 0.65 * v.size:
                    shape.update(level=float(true[body][strong].mean()), base=float(true[body][weak].mean()))
                else:
                    shape["uneven"] = True
            elif fainter.sum() >= max(4 * FACTOR ** 2, 0.1 * body.sum()):
                # A fainter flat part joined to it (a frame that is being filled in).
                w = inside[fainter]
                wlo, whi = np.percentile(w, [10, 90])
                if whi - wlo <= UNEVEN * shape["level"]:
                    shape["base"] = float(true[fainter][(w >= wlo) & (w <= whi)].mean())
        shapes.append(shape)
    # A stroke too thin to reach its full strength anywhere has the strength
    # of the weakest of the picture's solid shapes that is stronger than it,
    # when it comes close to that.
    solid = [s["level"] for s in shapes if not s["thin"] and not s["uneven"]]
    for s in shapes:
        above = [v for v in solid if 0.6 * v <= s["level"] <= 1.03 * v]
        if s["thin"] and above:
            s["level"] = min(above)
    return shapes


def outlined(shape, turn, level, base=0.0):
    """The outlines of one flat shape, evened, where it is half way between
    `base` and `level`: closed lines in pixels of its box, and how wide (in
    original pixels) its captured edges are."""
    x0, y0, x1, y1 = shape["box"]
    held = shape["held"]
    ring = np.pad(held, 1, mode="constant")
    gy, gx = np.gradient(ring)
    steep = np.hypot(gx, gy)
    lines, raws, slope = [], [], []
    for p in outlines(ring, 0.5 * (level + base)):
        if abs(area(p)) < 2.0:
            continue  # grain
        p = spaced(p)
        slope.append(sample(steep, p[:, 0], p[:, 1]))
        raws.append(p + 0.5 - 1)  # a sample is the middle of a pixel; less the ring
        lines.append(even(p, TOLERANCE * FACTOR) + 0.5 - 1)
    if not lines:
        return [], 0.0
    # What the picture itself has of this shape in every original pixel
    # (the box grown to whole original pixels).
    ax0, ay0 = x0 - x0 % FACTOR, y0 - y0 % FACTOR
    ax1, ay1 = x1 + (-x1) % FACTOR, y1 + (-y1) % FACTOR
    want = np.zeros((ay1 - ay0, ax1 - ax0))
    want[y0 - ay0:y1 - ay0, x0 - ax0:x1 - ax0] = held  # this shape's share only, where another one is close
    want = want.reshape((ay1 - ay0) // FACTOR, FACTOR, (ax1 - ax0) // FACTOR, FACTOR).mean(axis=(1, 3))
    want = np.clip((want - base) / (level - base), 0.0, 1.0)
    lines = weighed(lines, want, x1 - x0, y1 - y0, x0 - ax0, y0 - ay0, turn)
    lines = cornered(lines, raws, want, x1 - x0, y1 - y0, x0 - ax0, y0 - ay0, turn)
    lines = weighed(lines, want, x1 - x0, y1 - y0, x0 - ax0, y0 - ay0, turn)
    lines = [squared(p, raw, STRAIGHT * FACTOR, CORNER * FACTOR) for p, raw in zip(lines, raws)]
    # A shape that the picture's border cuts ends on that border, at full
    # strength, and not in an edge of its own: where the outline runs along
    # the border it is put a little way outside the picture.
    bx0, by0, bx1, by1 = shape["border"]
    for p in lines:
        for axis, lo, hi in ((0, bx0, bx1), (1, by0, by1)):
            p[:, axis] = np.where(np.abs(p[:, axis] - lo) < 0.12 * FACTOR, lo - PAD * FACTOR, p[:, axis])
            p[:, axis] = np.where(np.abs(p[:, axis] - hi) < 0.12 * FACTOR, hi + PAD * FACTOR, p[:, axis])
    return lines, (level - base) / max(float(np.percentile(np.concatenate(slope), 75)), 1e-9) / FACTOR


def nearest(points, others):
    """For each of `points` (n x 2) the nearest of `others` (m x 2) and how far it is."""
    which = np.zeros(len(points), dtype=np.int64)
    far = np.zeros(len(points))
    for i in range(0, len(points), 256):
        d = np.hypot(points[i:i + 256, None, 0] - others[None, :, 0], points[i:i + 256, None, 1] - others[None, :, 1])
        which[i:i + 256] = d.argmin(axis=1)
        far[i:i + 256] = d.min(axis=1)
    return others[which], far


def drawn_shape(shape, turn):
    """One flat shape drawn again from its outlines: a list of (cover of
    every pixel of its box, strength). Empty when that does not give the
    shape back: strokes squeezed so close that the half-way line runs round
    all of them as one, a sliver that the line only catches in places (both
    happen while a mark folds or wipes away), more strengths than two."""
    layers = outlined_layers(shape, turn)
    if not layers:
        return []
    x0, y0, x1, y1 = shape["box"]
    ax0, ay0 = x0 - x0 % FACTOR, y0 - y0 % FACTOR
    ax1, ay1 = x1 + (-x1) % FACTOR, y1 + (-y1) % FACTOR
    off = np.zeros((ay1 - ay0, ax1 - ax0))
    off[y0 - ay0:y1 - ay0, x0 - ax0:x1 - ax0] = shape["held"] - sum(cover * strength for cover, strength in layers)
    off = off.reshape((ay1 - ay0) // FACTOR, FACTOR, (ax1 - ax0) // FACTOR, FACTOR).mean(axis=(1, 3))
    if np.abs(blur(np.pad(off, 3, mode="constant"), 1.0)).max() > MISFIT * shape["level"]:
        return []
    return layers


def outlined_layers(shape, turn):
    """drawn_shape, before it is compared with the picture."""
    x0, y0, x1, y1 = shape["box"]
    level, base = shape["level"], shape["base"]

    def soft(cover, wide):
        # A shape caught in motion has edges several pixels wide. Its outline
        # is evened like any other, but it keeps part of that softness: a
        # hard line there would show the wobble from one frame to the next.
        if wide > 1.8:
            cover = blur(cover, min(0.75 * FACTOR, 0.4 * FACTOR * math.sqrt(wide * wide - 1.8 * 1.8)))
        return cover

    whole, wide = outlined(shape, turn, level)
    if not whole:
        return []
    if base <= 0:
        return [(soft(filled(whole, x1 - x0, y1 - y0, turn), wide), level)]
    # Two strengths: the weaker one, with the stronger part lying in it, and
    # on top of it what the stronger part has more. Where the stronger part
    # borders on nothing, the two outlines run side by side across the same
    # soft edge: both take the line that edge has on its own.
    under, _ = outlined(shape, turn, base)
    over, _ = outlined(shape, turn, level, base)
    if not under or not over:
        return [(soft(filled(whole, x1 - x0, y1 - y0, turn), wide), level)]
    all_whole, all_under, all_over = np.vstack(whole), np.vstack(under), np.vstack(over)

    def joined(lines, beside):
        out = []
        for p in lines:
            _, apart = nearest(p, beside)
            onto, far = nearest(p, all_whole)
            close = (0.8 + 0.5 * wide) * FACTOR  # (a soft edge keeps them further apart)
            out.append(np.where(((apart < close) & (far < close + 0.4 * FACTOR))[:, None], onto, p))
        return out

    under, over = joined(under, all_over), joined(over, all_under)
    return [(soft(filled(under, x1 - x0, y1 - y0, turn), wide), base),
            (soft(filled(over, x1 - x0, y1 - y0, turn), wide), level - base)]


def redraw(seen, direction=None):
    """`seen`: h x w x c, what each pixel of a picture adds to its ground.
    `direction`: the one direction all its ink has (c numbers), or None when
    its shapes have colours of their own. Returns the picture's shapes
    redrawn four times as large, as a list of Part.

    Twice over: first the shapes that stand out, then, in what the picture
    has beyond what was drawn, the fainter ones (a dim part beside a bright
    one, a mark that is fading in or out, a faint copy behind a mark)."""
    h, w, channels = seen.shape
    size = np.sqrt((seen * seen).sum(axis=2))
    top = float(np.percentile(size[size > 0], 99.5)) if (size > 0).any() else 0.0
    if top <= 0:
        return []
    # The picture with empty room round it, so that every outline closes. (A
    # shape cut by the picture's border gets a straight edge along it.)
    left = np.dstack([enlarge(np.pad(seen[..., c], PAD, mode="constant")) for c in range(channels)])
    plain = np.repeat(np.repeat(np.pad(seen, ((PAD, PAD), (PAD, PAD), (0, 0)), mode="constant"), FACTOR, axis=0), FACTOR, axis=1)
    parts = []
    for low, last in ((LOW, False), (FAINT, True)):
        if last:
            # Along every outline just drawn the soft captured edge is left:
            # too much on one side of the line, too little on the other. A
            # blur lets the two cancel, and what remains is a shape.
            crisp = left
            touched = np.zeros(left.shape[:2], dtype=bool)
            for part in parts:
                ph, pw = part.cover.shape
                touched[part.y0:part.y0 + ph, part.x0:part.x0 + pw] |= part.cover > 0.02
            touched = ~shrunk(~touched, 2 * FACTOR)
            left = np.dstack([blur(left[..., c], 0.75 * FACTOR) for c in range(channels)])
        if direction is not None and channels == 3 and abs(float(np.asarray(direction) @ LUMA)) >= 0.25:
            # (By brightness, as the shapes are read: the capture's colour fringes are no shapes.)
            size = np.abs(left @ LUMA) / abs(float(np.asarray(direction) @ LUMA)) / top
        else:
            size = np.sqrt((left * left).sum(axis=2)) / top
        label, boxes, turn = labelled(size, low)
        drawn = []
        shapes = measured(left, size, label, boxes, direction, None if last else plain)
        for shape in shapes:
            # Where the picture itself lies in the shape's box.
            x0, y0 = shape["box"][:2]
            shape["border"] = (PAD * FACTOR - x0, PAD * FACTOR - y0, (PAD + w) * FACTOR - x0, (PAD + h) * FACTOR - y0)
        if last:
            # (A faint shape that stands clear of everything drawn so far has
            # no such edges in it, and is read without the blur.)
            clear = {s["k"]: s for s in measured(crisp, size, label, boxes, direction)}
            for i, shape in enumerate(shapes):
                x0, y0, x1, y1 = shape["box"]
                if shape["k"] in clear and not (shape["own"] & touched[y0:y1, x0:x1]).any():
                    clear[shape["k"]]["border"] = shape["border"]
                    shapes[i] = clear[shape["k"]]
        for shape in shapes:
            x0, y0, x1, y1 = shape["box"]
            level = shape["level"]
            if last and (shape["thin"] or shape["size"] < SPECK or (level < 0.06 * top and shape["size"] < 4 * SPECK)):
                continue  # dirt, or a trace of an edge
            if not last and shape["size"] < SPECK / 3 and level < 0.25 * top:
                continue  # dirt
            if 0.5 * level < 1.3 * low * top:
                if not last:
                    continue  # too faint to outline at this height: next time round
                # Too faint to outline at all: kept as it is, blurred.
                held = np.clip(shape["held"], 0.0, None)
                if held.max() > 0:
                    drawn.append(Part(x0, y0, held / held.max(), shape["u"] * float(held.max()), soft=True))
                continue
            layers = [] if shape["uneven"] else drawn_shape(shape, turn)
            if not layers:
                drawn.append(soft_part(shape))
            for cover, strength in layers:
                drawn.append(Part(x0, y0, cover, shape["u"] * strength))
        for part in drawn:
            ph, pw = part.cover.shape
            left[part.y0:part.y0 + ph, part.x0:part.x0 + pw] -= part.cover[..., None] * part.ink
        parts += drawn
    # Back to the picture's own box.
    cut = PAD * FACTOR
    for part in parts:
        part.x0 -= cut
        part.y0 -= cut
    return parts


def soft_part(s):
    """A shape that is not one flat colour: its edges narrowed where they are."""
    x0, y0, x1, y1 = s["box"]
    held = np.clip(s["held"], 0.0, None)
    peak = float(np.percentile(held[s["own"]], 99.5))
    # sharpen() enlarges what it is given: hand it the shape at the original
    # size (the box grown to whole original pixels; the picture's own pixels
    # where the shape has any part in them).
    ax0, ay0 = x0 - x0 % FACTOR, y0 - y0 % FACTOR
    ax1, ay1 = x1 + (-x1) % FACTOR, y1 + (-y1) % FACTOR
    grown = np.zeros((ay1 - ay0, ax1 - ax0))
    grown[y0 - ay0:y1 - ay0, x0 - ax0:x1 - ax0] = np.clip(s["true"], 0.0, None)
    mine = np.zeros((ay1 - ay0, ax1 - ax0), dtype=bool)
    mine[y0 - ay0:y1 - ay0, x0 - ax0:x1 - ax0] = s["own"]
    blocks = ((ay1 - ay0) // FACTOR, FACTOR, (ax1 - ax0) // FACTOR, FACTOR)
    small = grown.reshape(blocks).mean(axis=(1, 3)) * mine.reshape(blocks).any(axis=(1, 3))
    # Outside the picture there is nothing to tell: a shape that its border
    # cuts goes on as it is there, so that it is not softened along the cut.
    bx0, by0, bx1, by1 = s["border"]
    jx0, jy0 = (bx0 + x0 - ax0) // FACTOR, (by0 + y0 - ay0) // FACTOR
    jx1, jy1 = (bx1 + x0 - ax0) // FACTOR, (by1 + y0 - ay0) // FACTOR
    rows, cols = small.shape
    if 0 < jx0 < cols:
        small[:, :jx0] = small[:, jx0:jx0 + 1]
    if 0 < jx1 < cols:
        small[:, jx1:] = small[:, jx1 - 1:jx1]
    if 0 < jy0 < rows:
        small[:jy0] = small[jy0:jy0 + 1]
    if 0 < jy1 < rows:
        small[jy1:] = small[jy1 - 1:jy1]
    out = sharpen(np.clip(small / max(peak, 1e-9), 0.0, 1.0))
    return Part(ax0, ay0, out, s["u"] * peak, soft=True)


def placed(parts, width, height, channels):
    """The parts laid into one large picture: per pixel what they add to the
    ground together (height x width x channels) and how much of the pixel
    they cover (height x width)."""
    add = np.zeros((height, width, channels))
    cover = np.zeros((height, width))
    for part in parts:
        ph, pw = part.cover.shape
        x0, y0 = max(0, part.x0), max(0, part.y0)
        x1, y1 = min(width, part.x0 + pw), min(height, part.y0 + ph)
        if x1 <= x0 or y1 <= y0:
            continue
        c = part.cover[y0 - part.y0:y1 - part.y0, x0 - part.x0:x1 - part.x0]
        add[y0:y1, x0:x1] += c[..., None] * part.ink
        cover[y0:y1, x0:x1] += c
    return add, np.clip(cover, 0.0, 1.0)


def save(rgb, alpha, path):
    """rgb: h x w x 3 of 0..255, alpha: h x w of 0..1."""
    a8 = np.rint(np.clip(alpha, 0, 1) * 255).astype(np.uint8)
    out = np.dstack([np.rint(np.clip(rgb, 0, 255)).astype(np.uint8), a8])
    out[a8 == 0, :3] = 0
    tmp = path + ".tmp"
    Image.fromarray(out, "RGBA").save(tmp, format="PNG", optimize=True)
    os.replace(tmp, path)


def one_direction(seen):
    """The one direction all the ink of a picture has (a unit vector), or None
    when it has several colours. `seen`: what each pixel adds to the ground,
    which is what the eye sees of it: the cutting tools may give the same
    visible colour as a strong colour at low opacity in one pixel and a
    weaker colour at full opacity in the next."""
    size = np.sqrt((seen * seen).sum(axis=2))
    if not (size > 0).any():
        return None
    most = np.percentile(size[size > 0], 99.5)
    if most < 6:
        return None  # no telling the picture from the ground
    full = np.median(seen[size >= 0.6 * most], axis=0)  # what solid ink adds
    ff = float((full * full).sum())
    held = (seen * full).sum(axis=2) / ff
    off = np.sqrt(((seen - held[..., None] * full) ** 2).sum(axis=2) / ff)
    # Another colour is a patch of pixels that are not on the way from the
    # ground to that ink. (A line of them along a stroke is not: video keeps
    # colour at half the resolution, which leaves fringes one or two pixels wide.)
    other = np.pad((off > 0.2) & (size >= 0.3 * most), 1, mode="constant")
    rows, cols = size.shape
    patch = np.all([other[dy:dy + rows, dx:dx + cols] for dy in range(3) for dx in range(3)], axis=0)
    if patch.sum() >= 4:
        return None
    return full / math.sqrt(ff)


def smooth_picture(px, ground, path):
    """Any picture but the first button's. px: h x w x 4 floats of 0..255."""
    h, w = px.shape[:2]
    ground = np.asarray(ground, dtype=np.float64)
    a = px[..., 3:] / 255.0
    seen = (px[..., :3] - ground) * a
    direction = one_direction(seen)
    parts = redraw(seen, direction)
    add, cover = placed(parts, w * FACTOR, h * FACTOR, 3)
    # The copy shows, over the ground, the ground plus `add`. As a colour and
    # an opacity: every shape at the opacity the picture has it at (so that
    # it also looks right over another ground), which gives it its own colour
    # at full strength all over, edges included.
    solid_a = enlarge(a[..., 0])
    alpha = np.zeros(cover.shape)
    for part in parts:
        ph, pw = part.cover.shape
        x0, y0 = max(0, part.x0), max(0, part.y0)
        x1, y1 = min(w * FACTOR, part.x0 + pw), min(h * FACTOR, part.y0 + ph)
        if x1 <= x0 or y1 <= y0:
            continue
        c = part.cover[y0 - part.y0:y1 - part.y0, x0 - part.x0:x1 - part.x0]
        inside = c > 0.9
        usual = float(np.clip(np.median(solid_a[y0:y1, x0:x1][inside]), 0.02, 1.0)) if inside.any() else 1.0
        alpha[y0:y1, x0:x1] = np.maximum(alpha[y0:y1, x0:x1], c * usual)
    # The opacity cannot be less than what the colour needs to stay within 0..255.
    need = np.max(np.where(add > 0, add / (255.0 - ground + 1e-9), -add / (ground + 1e-9)), axis=2)
    alpha = np.clip(np.maximum(alpha, need), 0.0, 1.0)
    rgb = ground + add / np.maximum(alpha, 1e-6)[..., None]
    save(rgb, alpha, path)
    kinds = "%d shape%s" % (len(parts), "" if len(parts) == 1 else "s")
    soft = sum(1 for p in parts if p.soft)
    return ("one colour, " if direction is not None else "several colours, ") + kinds + (
        " (%d not flat)" % soft if soft else "")


# ---- the first button -------------------------------------------------------

def find_disc(px, ground):
    """Centre and radius of the first button's disc, as it shows on its
    ground. px: h x w x 4 floats of 0..255. How much of the disc each pixel
    holds is how far its colour has gone from the ground's towards the
    disc's. (The capture's colour is shifted against its brightness by most of
    a pixel: on the light bar the disc shows by its brightness and on the
    dark one by its colour, so the two themes' pictures have it half a pixel
    apart, and each copy follows its own picture.) The edge is measured
    outwards from the middle in every direction, as the place where the disc
    would end if all it holds along that line were put together, and the
    circle is the one that passes closest to those places."""
    h, w = px.shape[:2]
    a = px[..., 3:] / 255.0
    ground = np.asarray(ground, dtype=np.float64)
    seen = (px[..., :3] - ground) * a
    yy, xx = np.mgrid[0:h, 0:w] + 0.5
    far = np.hypot(xx - w / 2, yy - h / 2)
    opaque = np.where(far < DISC_SEARCH, np.minimum(1.0, a[..., 0] / 0.9), 0.0)
    total = max(float(opaque.sum()), 1.0)
    cx, cy = float((opaque * xx).sum() / total), float((opaque * yy).sum() / total)
    radius = math.sqrt(total / math.pi)
    for _ in range(3):
        off = np.hypot(xx - cx, yy - cy)
        ink = np.median(seen[(off > radius - 8) & (off < radius - 3)], axis=0)
        held = np.clip((seen @ ink) / max(float(ink @ ink), 1e-9), 0.0, 1.0)
        held = np.where(far < DISC_SEARCH + 2, held, 0.0)
        angles = np.arange(0, 360, 3) * math.pi / 180
        start, step = radius - 6.0, 0.125
        reach = start + np.arange(0, 12.0, step) + step / 2
        ends = np.array([start + step * float(sample(held, cx + reach * math.cos(t) - 0.5,
                                                     cy + reach * math.sin(t) - 0.5).sum()) for t in angles])
        ex, ey = cx + ends * np.cos(angles), cy + ends * np.sin(angles)
        # The circle through those points, by least squares.
        sol = np.linalg.lstsq(np.column_stack([2 * ex, 2 * ey, np.ones_like(ex)]), ex * ex + ey * ey, rcond=None)[0]
        cx, cy = float(sol[0]), float(sol[1])
        radius = math.sqrt(max(float(sol[2]) + cx * cx + cy * cy, 1.0))
    return [cx, cy, radius]


def smooth_disc(px, ground, circle, path):
    """The first button: a flat disc with a lighter mark on it."""
    h, w = px.shape[:2]
    a = px[..., 3:4] / 255.0
    shown = px[..., :3] * a + np.asarray(ground, dtype=np.float64) * (1 - a)  # as the capture had it
    yy, xx = np.mgrid[0:h, 0:w] + 0.5
    cx, cy, radius = circle
    inside = np.hypot(xx - cx, yy - cy) < radius - 2.0
    # The disc's colour is the commonest one inside; the mark's is the one furthest from it.
    disc = np.median(shown[inside], axis=0)
    away = np.abs(shown - disc).sum(axis=2)
    mark = np.median(shown[inside & (away >= 0.85 * away[inside].max())], axis=0)
    d = mark - disc
    # How much of the mark each pixel holds, read from the brightness.
    held = np.clip(((shown - disc) @ LUMA) / float(d @ LUMA or 1.0), 0.0, 1.0)
    held = np.where(inside, held, 0.0)  # the soft rim is the disc's edge, not a trace of the mark
    held[held < 0.05] = 0.0
    add, _ = placed(redraw(held[..., None], np.array([1.0])), w * FACTOR, h * FACTOR, 1)
    m = np.clip(add, 0.0, 1.0)
    rgb = disc + m * d
    Y, X = np.mgrid[0:h * FACTOR, 0:w * FACTOR] + 0.5
    edge = np.clip(0.5 + radius * FACTOR - np.hypot(X - cx * FACTOR, Y - cy * FACTOR), 0.0, 1.0)
    save(rgb, edge, path)


def disc_of(pack, name):
    """The circle a picture of the first button is drawn with, and the size
    of the picture it was measured on. The light theme's still picture has
    its own; the dark one's serves all the others, which were cut from the
    dark theme's capture, so that the disc stays put through the animation."""
    still = "sys_0_l.png" if name == "sys_0_l.png" else "sys_0_d.png"
    path = os.path.join(pack, still)
    if os.path.exists(path):
        px = np.asarray(Image.open(path).convert("RGBA"), dtype=np.float64)
        if px[..., 3].max() > 0:
            return find_disc(px, ground_of(still)), px.shape
    return None, None


def ground_of(name):
    """Roughly what lies under a picture where it was cut and where it is drawn."""
    if name.startswith(("launch_", "load_", "loading")):
        return (0, 0, 0)
    if name.startswith("bar_0_"):
        return DARK_BAR  # the pressed frames of the first button were all cut from the dark theme's capture
    return LIGHT_BAR if os.path.splitext(name)[0].endswith("_l") else DARK_BAR


def is_disc(name):
    return name.startswith("sys_0_") or name.startswith("bar_0_")


def smooth(src, dst, discs=None):
    name = os.path.basename(src)
    px = np.asarray(Image.open(src).convert("RGBA"), dtype=np.float64)
    if px[..., 3].max() <= 0:
        save(np.zeros((px.shape[0] * FACTOR, px.shape[1] * FACTOR, 3)),
             np.zeros((px.shape[0] * FACTOR, px.shape[1] * FACTOR)), dst)
        return "empty"
    ground = ground_of(name)
    if is_disc(name):
        pack = os.path.dirname(src)
        if discs is None:
            discs = {}
        key = (pack, name == "sys_0_l.png")
        if key not in discs:
            discs[key] = disc_of(pack, name)
        circle, shape = discs[key]
        if circle is None or shape != px.shape:
            circle = find_disc(px, ground)
        smooth_disc(px, ground, circle, dst)
        return "disc at %.2f, %.2f radius %.2f" % tuple(circle)
    return smooth_picture(px, ground, dst)


# ---- the check --------------------------------------------------------------

def check(src, dst):
    """Compares a picture with its copy shrunk back to the same size, both
    over the picture's ground. Returns a list of what differs (empty: fine)."""
    name = os.path.basename(src)
    ground = np.asarray(ground_of(name), dtype=np.float64)
    a = Image.open(src).convert("RGBA")
    b = Image.open(dst).convert("RGBA")
    if b.size != (a.width * FACTOR, a.height * FACTOR):
        return ["is %dx%d, not %d times %dx%d" % (b.width, b.height, FACTOR, a.width, a.height)]

    def over(img):
        px = np.asarray(img, dtype=np.float64)
        al = px[..., 3:] / 255.0
        return px[..., :3] * al + ground * (1 - al)

    one = over(a)
    two = over(b).reshape(a.height, FACTOR, a.width, FACTOR, 3).mean(axis=(1, 3))
    rows, cols = one.shape[:2]
    faults = []
    la, lb = one @ LUMA, two @ LUMA

    def around(v, r, how):
        padded = np.pad(v, r, mode="edge")
        return how([padded[dy:dy + rows, dx:dx + cols] for dy in range(2 * r + 1) for dx in range(2 * r + 1)], axis=0)

    # The level of every flat part, solid or empty: where the picture has the
    # same brightness all round a pixel, the copy must have it too.
    flat = (around(la, 1, np.max) - around(la, 1, np.min)) <= 6
    if flat.any():
        off = np.where(flat, np.abs(la - lb), 0.0)
        if off.max() > CHECK_LEVEL:
            y, x = np.unravel_index(int(np.argmax(off)), off.shape)
            faults.append("has level %.0f where the picture has %.0f, at %d, %d" % (lb[y, x], la[y, x], x, y))
    # The weight of every part too thin to have a flat middle (lettering,
    # thin strokes): both seen from far enough that only weight is left.
    off = np.abs(blur(la, 3.0) - blur(lb, 3.0))
    if off.max() > CHECK_WEIGHT:
        y, x = np.unravel_index(int(np.argmax(off)), off.shape)
        faults.append("is %s than the picture around %d, %d (by %.0f levels, blurred)" % (
            "lighter" if blur(lb, 3.0)[y, x] > blur(la, 3.0)[y, x] else "darker", x, y, off.max()))
    return faults


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("pack", nargs="?", help="the pack folder (default: the data folder's pack)")
    ap.add_argument("--force", action="store_true", help="make every copy again, even those already up to date")
    ap.add_argument("--only", default="", help="only the pictures whose name starts with this")
    ap.add_argument("--check", action="store_true", help="write nothing: compare the copies that are there with their pictures")
    ap.add_argument("--verbose", action="store_true", help="say how each picture was treated")
    args = ap.parse_args()
    pack = args.pack
    if not pack:
        base = os.environ.get("NSWHOME_DATA") or os.environ.get("DOCKSIDE_DATA") or os.path.join(os.environ["APPDATA"], "NSW-Home")  # DOCKSIDE_DATA: historical name
        # Until the program has moved it at its first start, the data folder still has the former name.
        if not os.path.isdir(base) and os.path.isdir(os.path.join(os.environ.get("APPDATA", ""), "Dockside")):  # historical name
            base = os.path.join(os.environ.get("APPDATA", ""), "Dockside")  # historical name
        pack = os.path.join(base, "pack")
    if not os.path.isdir(pack):
        sys.exit("no pack folder at " + pack)
    made = kept = checked = 0
    faulty = []
    discs = {}
    for name in sorted(os.listdir(pack)):
        stem, ext = os.path.splitext(name)
        if ext.lower() != ".png" or "@" in stem or not stem.startswith(args.only):
            continue
        src, dst = os.path.join(pack, name), os.path.join(pack, stem + SUFFIX + ".png")
        if args.check:
            if not os.path.exists(dst):
                continue
        elif not args.force and os.path.exists(dst) and os.path.getmtime(dst) >= os.path.getmtime(src):
            kept += 1
            continue
        else:
            how = smooth(src, dst, discs)
            made += 1
            if args.verbose:
                print("%s: %s" % (name, how))
        checked += 1
        for fault in check(src, dst):
            faulty.append(name)
            print("%s: the copy %s" % (name, fault))
    if args.check:
        print("%d copies in %s compared with their pictures" % (checked, pack))
    else:
        print("%d smooth copies written to %s (%d already up to date)" % (made, pack, kept))
    if faulty:
        sys.exit("%d of them differ from their pictures: see above" % len(set(faulty)))


if __name__ == "__main__":
    main()
