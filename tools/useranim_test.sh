#!/bin/bash
# Checks the second console's HOME picture press and the user page's way in and
# out (ui.cpp: DrawHome's "Pressed, the picture reacts", the user page's timeline
# above Transition, UserArrive), offscreen, frame by frame against the values
# read off rec_1129b_fixed.mkv (8:30-8:37 dark, 32:42 light, 11:10 back):
#   bash tools/useranim_test.sh
# A made-up install with two users (pictures drawn here) is rendered with
# --shotseq: up to the pictures, A on frame 30 (frame 0 of the timeline), B on
# frame 200.
# Everything is made in a folder of the temporary directory; the real data folder is never read.
#   EXE=<program>   the build to test (default build/dev.exe)
#   T=<folder>      where to work (default: nswhome_useranim_test in the temporary directory)
cd "$(dirname "$0")/.."
EXE=${EXE:-./build/dev.exe}
T=${T:-${TMPDIR:-/tmp}/nswhome_useranim_test}
rm -rf "$T"
mkdir -p "$T/data/avatars" "$T/appdata" "$T/empty"
W() { cygpath -w "$1"; }
export NSWHOME_DATA="$(W "$T/data")" NSWHOME_EMUDATA="$(W "$T/appdata")"
unset NSWHOME_LIVE DOCKSIDE_LIVE NSWHOME_LANGMISS
nsw() { USERPROFILE="$(W "$T/empty")" LOCALAPPDATA="$(W "$T/empty")" ProgramFiles="$(W "$T/empty")" "$@"; }

# conf <menu style> <dark 0/1>
conf() {
python - "$(W "$T")" "$1" "$2" <<'PY'
import json, os, sys
from PIL import Image, ImageDraw
t, style, dark = sys.argv[1], int(sys.argv[2]), sys.argv[3] == "1"
ids = ["00000000000000010000000000000000", "00000000000000020000000000000000"]
for i, uid in enumerate(ids):
    im = Image.new("RGB", (256, 256), (239, 195, 142) if i == 0 else (90, 120, 170))
    ImageDraw.Draw(im).rectangle([12, 101, 244, 139], fill=(0, 0, 0))
    im.save(os.path.join(t, "data", "avatars", uid + ".jpg"), quality=95)
c = {"dark": dark, "setupDone": True, "emuIdent": 1, "menuStyle": style, "currentUser": 0,
     "users": [{"id": ids[i], "name": "Tester %d" % i} for i in range(2)],
     "gameDirs": [], "emulators": {}, "perGame": {}, "console": {}, "played": {}}
json.dump(c, open(os.path.join(t, "data", "config.json"), "w", encoding="utf-8"), ensure_ascii=False, indent=1)
PY
}
fails=0
# shots <menu style> <dark 0/1> <folder>
shots() {
    conf "$1" "$2"
    rm -rf "$T/$3"; mkdir -p "$T/$3"
    nsw "$EXE" --no-setup --shotseq home "$(W "$T/$3")" 240 "UP@0,A@30,B@200" || { echo "  FAIL $3: exit $?"; fails=$((fails+1)); }
}
shots 2 1 dark
shots 2 0 light

python - "$(W "$T")" <<'PY'
import os, sys
import numpy as np
from PIL import Image
t = sys.argv[1]
fails = 0
def frame(d, i):
    return np.asarray(Image.open(os.path.join(t, d, "f_%03d.png" % i)).convert("RGB"), dtype=np.float32)
def check(ok, what):
    global fails
    print(("  ok   " if ok else "  FAIL ") + what)
    if not ok: fails += 1
# The picture's outline (brighter than 120 on the dark ground) around its centre, 119.5 x 113.5 px.
def size(d, i):
    g = frame(d, i)[40:174, 55:190].mean(2)
    ys, xs = np.nonzero(g > 120)
    return xs.max() - xs.min() + 1, ys.max() - ys.min() + 1
# How much of a region of the reference frame stands out from the ground.
def shown(d, i, ref, box, ground):
    x0, y0, x1, y1 = box
    a = np.abs(frame(d, i)[y0:y1, x0:x1] - ground).mean()
    return a / np.abs(frame(d, ref)[y0:y1, x0:x1] - ground).mean()
P = 30          # frame 0 of the timeline: A
B = 200         # frame 0 of the way back: B
dark, light = np.array([31, 31, 31.]), np.array([220, 217, 221.])
# (The bar for the menu: solid pictures, which the shrinking does not blur.)
menu, head, card = (340, 770, 1580, 910), (0, 0, 640, 160), (640, 200, 1840, 420)

w0, h0 = size("dark", P - 1)
w, h = size("dark", P)
check((w, h) == (w0, h0), "frame 0: the picture keeps its size (%dx%d)" % (w, h))
check(np.abs(frame("dark", P)[100:125, 100:140] - frame("dark", P - 1)[100:125, 100:140]).mean() > 5, "frame 0: the picture is tinted")
w, h = size("dark", P + 1)
check(abs(h / h0 - 0.75) < 0.03 and abs(w / w0 - 0.98) < 0.03, "frame 1: squashed to 0.98 x 0.75 (%.3f x %.3f)" % (w / w0, h / h0))
w, h = size("dark", P + 4)
check(abs(h / h0 - 0.856) < 0.03 and abs(w / w0 - 0.856) < 0.03, "frame 4: 0.856 both ways (%.3f x %.3f)" % (w / w0, h / h0))
w, h = size("dark", P + 10)
check(abs(w - w0) <= 1 and abs(h - h0) <= 1, "frame 10: round again (%dx%d)" % (w, h))
g = frame("dark", P + 11)[113 + 57, 119]
check(g.mean() > 60, "frame 11: the larger copy shows below the outline (%d)" % g.mean())
check(frame("dark", P + 21)[113 + 57, 119].mean() < 33, "frame 21: the copy has gone")

v = shown("dark", P + 22, P - 1, menu, dark)
check(v > 0.97, "frame 22: the menu is still all there (%.3f)" % v)
v = shown("dark", P + 27, P - 1, menu, dark)
check(abs(v - 0.674) < 0.06, "frame 27: the menu fading as on the console, 0.674 (%.3f)" % v)
v = shown("dark", P + 31, P - 1, menu, dark)
check(v < 0.01, "frame 31: the menu has gone (%.3f)" % v)
full = P + 70
v = shown("dark", P + 48, full, head, dark)
check(v < 0.01, "frame 48: nothing yet (%.3f)" % v)
v = shown("dark", P + 49, full, head, dark)
check(abs(v - 0.24) < 0.05, "frame 49: the page comes, 0.24 (%.3f)" % v)
v = shown("dark", P + 51, full, head, dark)
check(abs(v - 0.73) < 0.05, "frame 51: 0.73 (%.3f)" % v)
v = shown("dark", P + 55, full, card, dark)
check(v < 0.01, "frame 55: the profile not yet (%.3f)" % v)
v = shown("dark", P + 57, full, card, dark)
check(abs(v - 0.45) < 0.06, "frame 57: the profile fading in, 0.45 (%.3f)" % v)

v = shown("dark", B + 1, B - 1, (120, 150, 620, 290), dark)
check(0.5 < v < 0.75, "back, frame 1: the page's cursor fading (%.3f)" % v)
v = shown("dark", B + 14, B + 13, (0, 0, 1920, 960), dark)
check(v > 0.99, "back, frame 14: the page still all there (%.3f)" % v)
v = shown("dark", B + 23, P - 1, menu, dark)
check(v < 0.06, "back, frame 23: empty (%.3f)" % v)
v = shown("dark", B + 24, P - 1, menu, dark)
check(abs(v - 0.367) < 0.05, "back, frame 24: the menu comes back, 0.367 (%.3f)" % v)

v = shown("light", P + 26, P - 1, menu, light)
check(abs(v - 0.51) < 0.06, "light, frame 26: the menu fading as on the console, 0.51 (%.3f)" % v)
v = shown("light", P + 50, full, head, light)
check(v < 0.08, "light, frame 50: nothing yet (%.3f)" % v)
v = shown("light", P + 54, full, head, light)
check(abs(v - 0.57) < 0.08, "light, frame 54: the page coming, 0.57 (%.3f)" % v)

open(os.path.join(t, "fails"), "w").write(str(fails))
PY
fails=$((fails + $(cat "$T/fails" 2>/dev/null || echo 1)))
echo "$fails failed"
[ $fails -eq 0 ]
