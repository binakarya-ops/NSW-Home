"""The all-software grid's cursor and its game's name agree in every frame (issue #10).

    python tools/allgrid_check.py setup <work folder> <games>
        makes the library: <games> stand-in dumps named "Juego NN", each with an
        icon of its own plain colour (written into the library cache, so no keys
        are needed), and a configuration that points at them
    python tools/allgrid_check.py style <work folder> <1|2> <dark 0|1>
        sets the menu's style and theme in that configuration
    python tools/allgrid_check.py check <frames folder> <1|2> <dark 0|1> <games> "<script>"
        reads the frames of a --shotseq run of "all" with that script (UP/DOWN/
        LEFT/RIGHT@frame, a '+' for a held key's repeat) and checks, frame by
        frame:
          - every tile is found where the grid puts it (by its icon's colour);
          - the cursor's outline is on the selected tile, the one the script has
            moved to by that frame (the tile the name belongs to);
          - any other outline is the one the cursor just left, fading on that
            same tile for at most three frames: never an outline on a third tile,
            and never one left behind on the screen while the grid scrolls;
          - second style: the name's balloon is by the selected tile;
          - first style: the grid still glides (eased) after a single move, rather
            than jumping most of the way in the move's first frame.
        Prints one line per failing frame and a summary; exits 1 on a failure.
"""
import colorsys, json, os, sys

SCALE = 1.5  # the frames are 1920x1080; the layout's units are 1280x720


def icon_color(i, n):
    r, g, b = colorsys.hsv_to_rgb((i * 0.618034) % 1.0, 0.55 + 0.4 * ((i * 7) % 5) / 4, 0.45 + 0.5 * ((i * 3) % 4) / 3)
    return int(r * 255), int(g * 255), int(b * 255)


def setup(work, n):
    from PIL import Image
    games = os.path.join(work, "games")
    data = os.path.join(work, "data")
    os.makedirs(games, exist_ok=True)
    os.makedirs(os.path.join(data, "icons"), exist_ok=True)
    cache = {}
    for i in range(n):
        path = os.path.join(games, "Juego %02d.nsp" % (i + 1))
        with open(path, "wb") as f:
            f.write(b"\0" * 4096)
        st = os.stat(path)
        tid = "01000000%04X0000" % (i + 1)
        Image.new("RGB", (256, 256), icon_color(i, n)).save(os.path.join(data, "icons", tid + ".jpg"), quality=95)
        cache[os.path.abspath(path).lower()] = {
            "size": st.st_size, "mtime": str(st.st_mtime_ns // 100 + 116444736000000000), "titleId": tid,
            "name": "Juego %02d" % (i + 1), "publisher": "", "version": "", "error": ""}
    json.dump(cache, open(os.path.join(data, "library.json"), "w", encoding="utf-8"), indent=1)
    json.dump({"setupDone": True, "gameDirs": [os.path.abspath(games)]},
              open(os.path.join(data, "config.json"), "w", encoding="utf-8"), indent=1)


def style(work, s, dark):
    p = os.path.join(work, "data", "config.json")
    c = json.load(open(p, encoding="utf-8"))
    c["menuStyle"] = s
    c["dark"] = bool(dark)
    json.dump(c, open(p, "w", encoding="utf-8"), indent=1)


def layout(s):
    # AL() in ui.cpp: tile, gap, x0, y0, top of the grid's area, its bottom (clip 646)
    if s == 2:
        return dict(tile=158.67, gap=10.67, x0=169.33, y0=130.67, top=75.0, bottom=646.0, ring=5.5)
    return dict(tile=176.0, gap=20.0, x0=62.0, y0=118.0, top=89.0, bottom=646.0, ring=7.0)


def selections(script, n, frames):
    """The selected game at every frame: a step at frame f is seen in frame f."""
    moves = {}
    for item in script.split(","):
        what, at = item.split("@")
        moves.setdefault(int(at), []).append(what.rstrip("+"))
    d = {"UP": -6, "DOWN": 6, "LEFT": -1, "RIGHT": 1}
    sel, out = 0, []
    for f in range(frames):
        for what in moves.get(f, []):
            v = sel + d.get(what, 0)
            if 0 <= v < n:
                sel = v
        out.append(sel)
    return out


def check(folder, s, dark, n, script):
    import numpy as np
    from PIL import Image
    L = layout(s)
    step = L["tile"] + L["gap"]
    frames = sorted(f for f in os.listdir(folder) if f.startswith("f_") and f.endswith(".png"))
    sel = selections(script, n, len(frames))
    colors = np.array([icon_color(i, n) for i in range(n)], dtype=np.int32)
    fails = 0
    moved_at = 0
    prev_sel = sel[0]
    worst_other = 0.0
    least_sel, most_other = 1e9, 0.0
    seen_ghost = 0
    scroll = []  # the grid's scroll position in each frame (None: not found)
    for f, name in enumerate(frames):
        im = np.asarray(Image.open(os.path.join(folder, name)).convert("RGB")).astype(np.int32)
        if f > 0 and sel[f] != sel[f - 1]:
            moved_at, prev_sel = f, sel[f - 1]
        problems = []
        # Where each fully visible tile is: the centre of its icon's colour.
        top_px, bot_px = L["top"] * SCALE, L["bottom"] * SCALE
        rows = {}
        for c in range(6):
            cx = int((L["x0"] + c * step + L["tile"] / 2) * SCALE)
            # a vertical line through the column's middle, an eighth of a tile in
            col = im[int(top_px):int(bot_px), cx - int(L["tile"] * SCALE / 3)]
            diff = np.abs(col[:, None, :] - colors[None, :, :]).sum(axis=2)
            best = diff.argmin(axis=1)
            ok = diff.min(axis=1) < 24
            for i in set(best[ok].tolist()):
                if i % 6 != c:
                    continue
                ys = np.nonzero(ok & (best == i))[0]
                h = (ys[-1] - ys[0] + 1) / SCALE
                if h > L["tile"] * 0.9 and ys[0] > 2 and ys[-1] < len(col) - 3:
                    rows.setdefault(i // 6, []).append((ys[0] + int(top_px)) / SCALE)
        if not rows:
            problems.append("no tile found")
        row_top = {r: float(np.median(v)) for r, v in rows.items()}
        # Every row's place from the rows found (they are `step` apart).
        if row_top:
            base = float(np.median([t - r * step for r, t in row_top.items()]))
            scroll.append(L["y0"] - base)
        else:
            scroll.append(None)
        # The page's ground: down the gap between the third and fourth columns.
        gx = int((L["x0"] + 3 * step - L["gap"] / 2) * SCALE)
        bg = np.median(im[int(top_px) + 4:int(bot_px) - 4, gx], axis=0)

        def strength(i):
            """How strongly an outline runs down both sides of tile i (0 none, ~1 full)."""
            r, c = i // 6, i % 6
            y = base + r * step
            # (the part of it in view: the grid scrolls under the header and the footer)
            y0, y1 = max(y, L["top"] + 2), min(y + L["tile"], L["bottom"] - 2)
            if y1 - y0 < 40:
                return None
            x = L["x0"] + c * step
            ys = np.arange(int((y0 + 0.2 * (y1 - y0)) * SCALE), int((y0 + 0.8 * (y1 - y0)) * SCALE))
            vals = []
            for sx in (x - L["ring"], x + L["tile"] + L["ring"]):
                px = im[ys, int(round(sx * SCALE))]
                vals.append(np.abs(px - bg).max(axis=1).mean())
            return float(min(vals))  # both sides: a neighbour's outline runs down one of them

        cur = sel[f]
        sc = strength(cur)
        if sc is not None:
            least_sel = min(least_sel, sc)
        for i in range(n):
            si = strength(i) if i != cur and not (i == prev_sel and f - moved_at <= 2 and moved_at > 0) else None
            if si is not None:
                most_other = max(most_other, si)
        if sc is None:
            problems.append("selected tile %d not in view" % (cur + 1))
        elif sc < 10:
            problems.append("no outline on the selected tile %d (%.0f)" % (cur + 1, sc))
        for i in range(n):
            if i == cur:
                continue
            si = strength(i)
            if si is None or si < 10:
                continue
            ghost_ok = i == prev_sel and f - moved_at <= 2 and moved_at > 0
            if ghost_ok:
                seen_ghost += 1
            else:
                worst_other = max(worst_other, si)
                problems.append("an outline on tile %d (%.0f) while the selected one is %d" % (i + 1, si, cur + 1))
        if s == 2 and row_top:
            # The balloon: its ground's colour, right above or below the selected tile.
            ground = np.array([0x37, 0x37, 0x37] if dark else [0xE8, 0xE5, 0xE9])
            tx = L["x0"] + (cur % 6) * step
            ty = base + (cur // 6) * step
            above = ty - 76.67 >= L["top"] + 4
            by = ty - 76.67 if above else ty + L["tile"] + 19.33
            probe_y = int((by + 8) * SCALE)
            probe_x = int((max(40.0, tx - 29.33) + 12) * SCALE)
            if 0 <= probe_y < im.shape[0] and np.abs(im[probe_y, probe_x] - ground).sum() > 24:
                problems.append("the name's balloon is not by the selected tile %d" % (cur + 1))
        if problems:
            fails += 1
            print("  frame %3d (selected %d): %s" % (f, cur + 1, "; ".join(problems)))
    if s == 1:
        # A single move's scroll (one that settles before the next move comes): the first frame
        # covers under 60 % of the way, as an ease would (Smooth: about a quarter a frame).
        move_frames = [f for f in range(1, len(sel)) if sel[f] != sel[f - 1]] + [len(sel)]
        for a, nxt in zip(move_frames, move_frames[1:]):
            seg = scroll[a - 1:nxt]
            if any(v is None for v in seg) or len(seg) < 3 or abs(seg[-1] - seg[-2]) > 0.3:
                continue  # (a held key's repeat: the next move comes while the grid still glides)
            total = seg[-1] - seg[0]
            if abs(total) < 20:
                continue
            first = seg[1] - seg[0]
            frac = first / total
            moving = sum(1 for i in range(1, len(seg)) if abs(seg[i] - seg[i - 1]) > 0.7)
            print("  scroll after the move at frame %d: %.0f units, %.0f %% in its first frame, %d frames moving" %
                  (a, total, 100 * frac, moving))
            if frac > 0.6 or moving < 4:
                fails += 1
                print("  frame %3d: the grid jumps instead of gliding (%.0f %% of %.0f units at once)" % (a, 100 * frac, total))
    print("  outline strength: selected tile at least %.0f, any other tile at most %.0f" % (least_sel, most_other))
    print("  %d frames, %d moves, %d frames with the old outline fading on its own tile, %d bad frames" %
          (len(frames), sum(1 for f in range(1, len(sel)) if sel[f] != sel[f - 1]), seen_ghost, fails))
    return fails


if __name__ == "__main__":
    cmd = sys.argv[1]
    if cmd == "setup":
        setup(sys.argv[2], int(sys.argv[3]))
    elif cmd == "style":
        style(sys.argv[2], int(sys.argv[3]), int(sys.argv[4]))
    elif cmd == "check":
        sys.exit(1 if check(sys.argv[2], int(sys.argv[3]), int(sys.argv[4]), int(sys.argv[5]), sys.argv[6]) else 0)
