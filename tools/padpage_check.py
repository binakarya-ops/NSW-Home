"""Checks the right-hand list of the Controllers page (Switch 2 style) on a still (issue #18):
every row's text stays inside its row and the column, and every line of text is about the
same height (one font size for all rows; before, a translated label could come out at four
times the size, over two overlapping lines).

    python tools/padpage_check.py <png> <rows>

The page is laid out on 1920x1080 and drawn centred at the largest scale that fits.
Exit 0 when the still passes; prints what is wrong otherwise.
"""
import sys

from PIL import Image


def main():
    png, rows = sys.argv[1], int(sys.argv[2])
    pitch = 120 if rows > 5 else 129  # six rows (identical mode with "Configure Controllers") are closer
    im = Image.open(png).convert("L")
    W, H = im.size
    s = min(W / 1920, H / 1080)
    ox, oy = (W - 1920 * s) / 2, (H - 1080 * s) / 2
    X = lambda v: int(round(ox + v * s))
    Y = lambda v: int(round(oy + v * s))
    px = im.load()
    bad = []
    lines = []
    for i in range(rows):
        top = 225 + i * pitch
        # Inside the cursor's border and above the rule under the row.
        x0, x1, y0, y1 = X(1330), X(1814), Y(top + 8), Y(top + pitch - 6)
        bg = px[X(1330), Y(top + 10)]
        ink_rows = []
        right = 0
        for y in range(y0, y1):
            hit = False
            for x in range(x0, x1):
                if abs(px[x, y] - bg) > 60:
                    hit = True
                    right = max(right, x)
            ink_rows.append(hit)
        segs, start = [], None
        for k, h in enumerate(ink_rows + [False]):
            if h and start is None:
                start = k
            elif not h and start is not None:
                segs.append((start, k))
                start = None
        # Pieces of one line (an accent over a capital, the dot of an i) closer than a few pixels are one line.
        merged = []
        for a, b in segs:
            if merged and a - merged[-1][1] <= max(3, int(7 * s)):
                merged[-1] = (merged[-1][0], b)
            else:
                merged.append((a, b))
        if not merged:
            bad.append("row %d: no text" % i)
            continue
        if len(merged) > 2:
            bad.append("row %d: %d lines of text (at most two)" % (i, len(merged)))
        if ink_rows[0] or ink_rows[-1]:
            bad.append("row %d: the text runs out of its row" % i)
        if right >= x1 - 1:
            bad.append("row %d: the text runs past the column" % i)
        lines += [(i, b - a) for a, b in merged]
    if lines:
        hs = sorted(h for _, h in lines)
        med = hs[len(hs) // 2]
        for i, h in lines:
            # (A line of lower-case letters with no ascender or descender, "мыши", is about
            # 0.5 of the median: the bound is below that; the bug this catches was 4 times the size.)
            if h > med * 1.6 or h < med * 0.45:
                bad.append("row %d: a line %d px high, the others about %d: not one size" % (i, h, med))
    for b in bad:
        print("  " + b)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
