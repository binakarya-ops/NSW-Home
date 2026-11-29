#!/bin/bash
# Generic HID pads and their configuration page (issue #18), without any real pad:
#   bash tools/anypad_test.sh
# 1. build\anypad_test.exe (tools\anypad_test.cpp): made-up pads fed through the device layer's
#    own calls (a HORIPAD-like pad, an unknown 12-button pad with two sticks, a pad with a hat,
#    unplug and plug in again, two identical pads, a pad that another program also shows as an
#    XInput slot, phantom joysticks, the mapping's text, the menu's remapping on top).
# 2. The configuration page drawn offscreen in both styles, light and dark (test states padmap-*,
#    pads-set), and the Controllers page with its new row outside identical mode; in identical mode
#    (Switch 2 style) its sixth row with a generic pad, the mapping page opened from it, and B back.
# 3. A mapping changed on the page is saved per model of pad, comes back at the next start, and
#    "Restablecer" removes it.
# NSW-Home runs on a data folder of its own in the temporary directory; no emulator is started or
# written, no real pad is read (made-up pads replace them), nothing is sent to any device.
#   EXE=<program>   the build to test (default build/dev.exe)
#   T=<folder>      where to work (default: nswhome_anypad_test in the temporary directory)
#   KEEP=1          keep the pictures
cd "$(dirname "$0")/.."
EXE=${EXE:-./build/dev.exe}
T=${T:-${TMPDIR:-/tmp}/nswhome_anypad_test}
rm -rf "$T"
mkdir -p "$T/data" "$T/appdata" "$T/empty" "$T/shots"
W() { cygpath -w "$1"; }
export NSWHOME_DATA="$(W "$T/data")" NSWHOME_EMUDATA="$(W "$T/appdata")"
unset NSWHOME_LIVE DOCKSIDE_LIVE NSWHOME_LANGMISS
nsw() { USERPROFILE="$(W "$T/empty")" LOCALAPPDATA="$(W "$T/empty")" ProgramFiles="$(W "$T/empty")" "$@"; }
fails=0
ok() { echo "  ok   $1"; }
bad() { echo "  FAIL $1"; fails=$((fails+1)); }
CFG="$T/data/config.json"
# config <style> <dark> <identical>: a fresh configuration
config() {
  python tools/padgame_files.py "$(W "$T")" config ryujinx >/dev/null
  python - "$(W "$CFG")" "$1" "$2" "$3" <<'EOF'
import json, sys
p = sys.argv[1]
c = json.load(open(p, encoding="utf-8"))
c["menuStyle"], c["dark"], c["identical"] = int(sys.argv[2]), sys.argv[3] == "1", sys.argv[4] == "1"
json.dump(c, open(p, "w", encoding="utf-8"), ensure_ascii=False, indent=1)
EOF
}
# has <python expression on c, the console section>
has() { python - "$(W "$CFG")" "$1" <<'EOF'
import json, sys
c = json.load(open(sys.argv[1], encoding="utf-8"))["console"]
print(bool(eval(sys.argv[2])))
EOF
}
check() { if [ "$(has "$2")" = "True" ]; then ok "$1"; else bad "$1 [$2]"; fi; }

echo "the pads module"
# (Through PowerShell: cmd's AutoRun may change folders on this PC; the .bat finds its own.)
powershell -NoProfile -c "\$p=Start-Process -FilePath '$(W "$PWD/tools/build_anypad_test.bat")' -WorkingDirectory '$(W "$PWD")' -NoNewWindow -Wait -PassThru -RedirectStandardOutput '$(W "$T/build.log")'; exit \$p.ExitCode" ||
  bad "anypad_test does not build (see $T/build.log)"
if grep -q "warning C" "$T/build.log"; then bad "anypad_test builds with warnings"; fi
if ./build/anypad_test.exe >"$T/unit.log" 2>&1; then ok "$(tail -1 "$T/unit.log")"; else cat "$T/unit.log"; bad "anypad_test"; fi

echo "the configuration page, both styles"
STATES="padmap-list padmap-pad padmap-unknown padmap-capture padmap-stick padmap-reset padmap-none pads-set"
for st in "2 1" "2 0" "1 1" "1 0"; do
  set -- $st
  config $1 $2 0
  for s in $STATES; do
    f="$T/shots/s$1d$2-$s.png"
    nsw "$EXE" --shot "$s" "$(W "$f")" >/dev/null 2>&1
    size=$(stat -c %s "$f" 2>/dev/null || echo 0)
    if [ "$size" -gt 20000 ]; then ok "style $1 $([ $2 = 1 ] && echo dark || echo light): $s"; else bad "style $1 dark=$2: $s not drawn"; fi
  done
done
python - "$(W "$T/shots")" <<'EOF' || fails=$((fails+1))
import hashlib, os, sys
d = sys.argv[1]
seen = {}
for n in sorted(os.listdir(d)):
    h = hashlib.sha1(open(os.path.join(d, n), "rb").read()).hexdigest()
    if h in seen:
        print("  FAIL %s is the same picture as %s" % (n, seen[h])); sys.exit(1)
    seen[h] = n
print("  ok   every state draws a picture of its own")
EOF

echo "identical mode, Switch 2 style: the sixth row"
for d in 1 0; do
  config 2 $d 1
  for s in pads-gen pads-gen-sel pads-gen-map; do
    f="$T/shots/id-s2d$d-$s.png"
    nsw "$EXE" --shot "$s" "$(W "$f")" >/dev/null 2>&1
    size=$(stat -c %s "$f" 2>/dev/null || echo 0)
    if [ "$size" -gt 20000 ]; then ok "identical, dark=$d: $s"; else bad "identical dark=$d: $s not drawn"; fi
  done
  if python tools/padpage_check.py "$(W "$T/shots/id-s2d$d-pads-gen-sel.png")" 6 >/dev/null; then ok "six rows laid out (dark=$d)"; else bad "six rows (dark=$d)"; fi
  if python tools/ultrawide_check.py same "$(W "$T/shots/id-s2d$d-pads-gen-sel.png")" "$(W "$T/shots/id-s2d$d-pads-gen-map.png")" >/dev/null; then
    bad "A on the row did not open the mapping page (dark=$d)"; else ok "A on the row opens the mapping page (dark=$d)"; fi
  # B on the mapping page: back on the Controllers page and its six rows (the cursor's glow moves,
  # so the still is checked as a Controllers page, not compared).
  mkdir -p "$T/seqb$d"
  nsw "$EXE" --shotseq pads-gen-map "$(W "$T/seqb$d")" 40 "B@10" >/dev/null 2>&1
  last=$(ls "$T/seqb$d"/*.png 2>/dev/null | tail -1)
  if [ -n "$last" ] && python tools/padpage_check.py "$(W "$last")" 6 >/dev/null; then
    ok "B returns to the Controllers page (dark=$d)"; else bad "B does not return to the Controllers page (dark=$d): $last"; fi
  # The cursor stays on the sixth row: its colored glow is on the sixth row's box, not the first's.
  if [ -n "$last" ] && python - "$(W "$last")" <<'EOF'
import sys
from PIL import Image
im = Image.open(sys.argv[1]).convert("RGB"); W, H = im.size
def sat(y0, y1):
    m = 0
    for y in range(y0 * H // 1080, y1 * H // 1080):
        for x in range(1300 * W // 1920, 1320 * W // 1920):
            r, g, b = im.getpixel((x, y)); m = max(m, max(r, g, b) - min(r, g, b))
    return m
sys.exit(0 if sat(840, 930) > 60 and sat(230, 330) < 30 else 1)
EOF
  then
    ok "B keeps the cursor on the sixth row (dark=$d)"; else bad "B did not keep the cursor on the sixth row (dark=$d): $last"; fi
done
# No generic pad: the console's five rows only (Xbox and DualSense need no configuring).
config 2 1 1
nsw "$EXE" --shot pads-set "$(W "$T/shots/id-none.png")" >/dev/null 2>&1
if python tools/padpage_check.py "$(W "$T/shots/id-none.png")" 5 >/dev/null; then ok "no generic pad: five rows"; else bad "no generic pad: not five rows"; fi

echo "a mapping saved per model, restored, and reset"
config 1 0 0
mkdir -p "$T/seq1" "$T/seq2" "$T/seq3" "$T/seq4"
KEY="pads.map.hid:0f0d:00c1:0100-"
# A on the first row (A) waits for a button; X stands for the pad's button 4; + saves.
nsw "$EXE" --shotseq padmap-pad "$(W "$T/seq1")" 60 "A@10,X@20,PLUS@40" >/dev/null 2>&1
check "saved under the HORIPAD's model key" "any(k.startswith('$KEY') for k in c)"
check "A is now its button 4 and X took A's old button 3" "any(k.startswith('$KEY') and 'e=b3' in v and 'n=b2' in v for k, v in c.items())"
check "the rest of its built-in mapping is kept (B on button 2, the hat, Nintendo letters)" "any(k.startswith('$KEY') and 's=b1' in v and 'hat=1' in v and v.endswith('n=1') for k, v in c.items())"
# Next start: the saved mapping is what the page shows and changes. "Letras como en la consola"
# (second column, ninth row) turned off and saved again keeps A on button 4.
nsw "$EXE" --shotseq padmap-pad "$(W "$T/seq2")" 80 "RIGHT@10,DOWN@14,DOWN@18,DOWN@22,DOWN@26,DOWN@30,DOWN@34,DOWN@38,DOWN@42,A@50,PLUS@60" >/dev/null 2>&1
check "restored at the next start: A still on button 4" "any(k.startswith('$KEY') and 'e=b3' in v for k, v in c.items())"
check "and changed again: Nintendo letters off" "any(k.startswith('$KEY') and v.endswith('n=0') for k, v in c.items())"
# Leaving with unsaved changes asks; "Restablecer" asks, then removes the saved mapping.
nsw "$EXE" --shotseq padmap-pad "$(W "$T/seq3")" 60 "Y@10,RIGHT@20,A@30" >/dev/null 2>&1
check "restored to the default: no saved mapping left" "not any(k.startswith('$KEY') for k in c)"
# Ignoring the model: "Ignorar este dispositivo" (last row of the second column).
nsw "$EXE" --shotseq padmap-pad "$(W "$T/seq4")" 80 "RIGHT@10,DOWN@14,DOWN@18,DOWN@22,DOWN@26,DOWN@30,DOWN@34,DOWN@38,DOWN@42,DOWN@46,DOWN@50,A@60" >/dev/null 2>&1
check "an ignored model is remembered" "c.get('pads.ignore', '').startswith('hid:0f0d:00c1:0100-')"

echo "B goes back: from the list and from a pad's page, never picks the pad"
# PAD:<pad>:<button> holds the made-up HORIPAD's own button (0-based): 1 is its B, 2 its A, 0 its Y.
# Each run's "state:" lines (STATE steps) give the screen (22 this page, 6 the Controllers page)
# and padmap=<0 list, 1 a pad's page>,<row waiting for a press, -1 none>.
# seq <state> <script>: one run, its states in $T/states.txt
seq() {
  rm -f "$T/data/debug.log"; rm -rf "$T/seqb"; mkdir -p "$T/seqb"
  nsw "$EXE" --log --shotseq "$1" "$(W "$T/seqb")" 240 "$2" >/dev/null 2>&1
  grep -a "state:" "$T/data/debug.log" 2>/dev/null | tr -d '\r' | sed 's/^.*state: //' > "$T/states.txt"
}
# expect <what> <n> <screen> <padmap>: the n-th state of the last run
expect() {
  local s; s=$(sed -n "$2p" "$T/states.txt")
  local scr pm; scr=$(echo "$s" | tr ' ' '\n' | grep '^screen=' | cut -d= -f2); pm=$(echo "$s" | tr ' ' '\n' | grep '^padmap=' | cut -d= -f2)
  if [ "$scr" = "$3" ] && { [ -z "$4" ] || [ "$pm" = "$4" ]; }; then ok "$1"; else bad "$1 [screen=$scr padmap=$pm, wanted screen=$3 padmap=$4]"; fi
}
for style in 1 2; do
  config $style 0 0
  seq padmap-back "STATE@5,PAD:0:1@10,PAD:0:-1@14,STATE@80"
  expect "style $style: the list, opened from the Controllers page" 1 22 "0,-1"
  expect "style $style: the HORIPAD's B on the list goes back to the Controllers page" 2 6
  seq padmap-back "PAD:0:0@10,PAD:0:-1@14,STATE@70,PAD:0:1@80,PAD:0:-1@84,STATE@140,PAD:0:1@150,PAD:0:-1@154,STATE@220"
  expect "style $style: another of its buttons picks it" 1 22 "1,-1"
  expect "style $style: its B on its page goes back to the list" 2 22 "0,-1"
  expect "style $style: and its B again to the Controllers page" 3 6
  seq padmap-back "PAD:0:2@10,PAD:0:-1@14,STATE@70,B@80,STATE@140,B@150,STATE@220"
  expect "style $style: its A picks it" 1 22 "1,-1"
  expect "style $style: the keyboard's back on its page goes back to the list" 2 22 "0,-1"
  expect "style $style: and on the list to the Controllers page" 3 6
  seq padmap-capture "STATE@5,PAD:0:1@10,PAD:0:-1@14,STATE@70,PLUS@80,STATE@120"
  expect "style $style: waiting for its new A" 1 22 "1,0"
  expect "style $style: its B is taken as the new A, the page stays" 2 22 "1,-1"
  check "style $style: A saved on its button 2" "any(k.startswith('$KEY') and 'e=b1' in v for k, v in c.items())"
done

[ -n "$KEEP" ] || rm -rf "$T/seq1" "$T/seq2" "$T/seq3" "$T/seq4" "$T/seqb"
echo "$fails failure(s)"
exit $((fails > 0))
