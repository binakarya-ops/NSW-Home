"""All Software's orders and the software groups (issue #23): the helper of tools/groups_test.sh.

    python tools/groups_check.py setup <work folder>
        a library of six stand-in dumps with known titles, publishers and play times (one
        plain-coloured icon each, in the library cache: no keys needed) and a configuration
        with one user who played them
    python tools/groups_check.py set <work folder> "<python dict>"
        merges keys into that configuration (menuStyle, dark, allSort, groups...)
    python tools/groups_check.py order <frame.png> <1|2> <ids, comma-separated>
        the grid's tiles in that picture are those games, in that order (by icon colour)
    python tools/groups_check.py q <work folder> "<python expression on c>"
        prints the expression on the saved configuration `c`
"""
import io, json, os, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from allgrid_check import icon_color, layout, SCALE  # noqa: E402

USER = "0123456789abcdef0123456789abcdef"
# id: (title, publisher, seconds, last played)
GAMES = {
    "0100000000010000": ("Delta", "Nintendo", 100, "2026-11-20T10:00:00Z"),
    "0100000000020000": ("alpha", "Capcom", 5000, "2026-11-25T10:00:00Z"),
    "0100000000030000": ("Charlie", "", 50, "2026-11-01T10:00:00Z"),
    "0100000000040000": ("Bravo", "Nintendo", 0, ""),
    "0100000000050000": ("Echo", "Atlus", 300, "2026-11-28T10:00:00Z"),
    "0100000000060000": ("Foxtrot", "Capcom", 0, ""),
}
IDS = list(GAMES)


def color_of(gid):
    return icon_color(IDS.index(gid), len(IDS))


def setup(work):
    from PIL import Image
    games = os.path.join(work, "games")
    data = os.path.join(work, "data")
    os.makedirs(games, exist_ok=True)
    os.makedirs(os.path.join(data, "icons"), exist_ok=True)
    cache, played = {}, {}
    for gid, (name, pub, secs, last) in GAMES.items():
        path = os.path.join(games, name + ".nsp")
        with open(path, "wb") as f:
            f.write(b"\0" * 4096)
        st = os.stat(path)
        Image.new("RGB", (256, 256), color_of(gid)).save(os.path.join(data, "icons", gid + ".jpg"), quality=95)
        cache[os.path.abspath(path).lower()] = {
            "size": st.st_size, "mtime": str(st.st_mtime_ns // 100 + 116444736000000000), "titleId": gid,
            "name": name, "publisher": pub, "version": "", "error": ""}
        if secs or last:
            played[USER + "/" + gid] = {"last": last, "seconds": secs}
    json.dump(cache, open(os.path.join(data, "library.json"), "w", encoding="utf-8"), indent=1)
    cfg = {"setupDone": True, "friendsAsked": True, "emuIdent": 1, "sounds": False, "currentUser": 0,
           "users": [{"id": USER, "name": "Ana"}], "gameDirs": [os.path.abspath(games)], "played": played}
    json.dump(cfg, open(os.path.join(data, "config.json"), "w", encoding="utf-8"), indent=1)


def merge(work, extra):
    p = os.path.join(work, "data", "config.json")
    c = json.load(open(p, encoding="utf-8"))
    c.update(eval(extra))
    json.dump(c, open(p, "w", encoding="utf-8"), ensure_ascii=False, indent=1)


def order(png, s, ids):
    import numpy as np
    from PIL import Image
    want = [i for i in ids.split(",") if i]
    L = layout(int(s))
    step = L["tile"] + L["gap"]
    im = np.asarray(Image.open(png).convert("RGB")).astype(np.int32)
    got = []
    for k in range(6):
        # a point a quarter into the tile from its bottom left: clear of a tick and of the balloon's pointer
        x = int((L["x0"] + k * step + L["tile"] * 0.3) * SCALE)
        y = int((L["y0"] + L["tile"] * 0.7) * SCALE)
        px = im[y, x]
        best, dist = None, 1e9
        for gid in IDS:
            d = int(np.abs(px - np.array(color_of(gid))).sum())
            if d < dist:
                best, dist = gid, d
        got.append(best if dist < 30 else "-")
    while len(want) < 6:
        want.append("-")
    if got != want:
        print("    wanted " + " ".join(GAMES.get(i, ("-",))[0] for i in want))
        print("    got    " + " ".join(GAMES.get(i, ("-",))[0] for i in got))
        return 1
    return 0


def q(work, expr):
    sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding="utf-8", newline="\n")
    c = json.load(open(os.path.join(work, "data", "config.json"), encoding="utf-8"))
    print(eval(expr, {"c": c, "name": lambda gid: GAMES[gid][0]}))


if __name__ == "__main__":
    cmd = sys.argv[1]
    if cmd == "setup":
        setup(sys.argv[2])
    elif cmd == "set":
        merge(sys.argv[2], sys.argv[3])
    elif cmd == "order":
        sys.exit(order(sys.argv[2], sys.argv[3], sys.argv[4]))
    elif cmd == "q":
        q(sys.argv[2], sys.argv[3])
