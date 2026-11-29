"""Footer hints (issue #18): checks the layout dumps NSWHOME_FOOTDUMP writes.

    python tools/footer_check.py <folder of dumps>

Each dump is named <lang>_<size>_<state>.txt and holds, per footer group,
"limit <g> <left> <right>", "want <g> <needed> <room>", "box <g> <x0> <x1> <what>"
and, on the order screen, "old <g> <x0> <x1> <what>" (where its wording was put
before the fix). A footer fails when two of its pieces come closer than GAP
units or one leaves its room. "Before" lists what overlapped before the fix:
hints wider than their room (they ran into the controller figure or off the
page) and the order screen's old places.
"""
import os
import sys

if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(encoding="utf-8")

GAP = 6.0  # units (9 pixels at 1080p): the console keeps 41 between hints


def parse(path):
    groups = {}
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            p = line.rstrip("\n").split(" ", 4)
            if len(p) < 4:
                continue
            g = groups.setdefault(int(p[1]), {"limit": None, "want": None, "box": [], "old": []})
            a, b = float(p[2]), float(p[3])
            what = p[4] if len(p) > 4 else ""
            if p[0] in ("limit", "want"):
                g[p[0]] = (a, b)
            else:
                g[p[0]].append((a, b, what))
    return groups


def overlaps(boxes):
    out = []
    s = sorted(boxes)
    for i in range(len(s) - 1):
        if s[i][1] + GAP > s[i + 1][0]:
            out.append("'%s' (%.1f-%.1f) and '%s' (%.1f-%.1f)" % (s[i][2], s[i][0], s[i][1], s[i + 1][2], s[i + 1][0], s[i + 1][1]))
    return out


def main():
    folder = sys.argv[1]
    fails, before, seen, empty = [], {}, 0, []
    for name in sorted(os.listdir(folder)):
        if not name.endswith(".txt"):
            continue
        key = name[:-4]
        groups = parse(os.path.join(folder, name))
        if not any(g["box"] for g in groups.values()):
            empty.append(key)
            continue
        seen += 1
        for gid, g in groups.items():
            problems = overlaps(g["box"])
            if g["limit"]:
                left, right = g["limit"]
                for x0, x1, what in g["box"]:
                    if x0 < left - 0.5 or x1 > right + 0.5:
                        problems.append("'%s' (%.1f-%.1f) outside %.1f-%.1f" % (what, x0, x1, left, right))
            for p in problems:
                fails.append("%s group %d: %s" % (key, gid, p))
            was = []
            if g["want"] and g["want"][1] > 0 and g["want"][0] > g["want"][1] + 0.5:
                was.append("hints %.0f units wide in %.0f" % g["want"])
            if g["old"]:
                hint = [b for b in g["box"] if not b[2].startswith("-/+")]
                was += overlaps(g["old"] + hint)
            if was:
                before.setdefault(key, []).extend(was)
    for f in fails:
        print("FAIL " + f)
    for k in sorted(before):
        print("BEFORE " + k + ": " + "; ".join(before[k]))
    for k in empty:
        print("NOFOOTER " + k)
    print("%d stills with a footer, %d failures, %d overlapped before the fix" % (seen, len(fails), len(before)))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
