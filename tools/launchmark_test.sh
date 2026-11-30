#!/bin/bash
# Switch 2 style launch screen and the menu over a running game (rec_1129b_fixed.mkv):
#   - the mark: Switch 2 software (title id 04...) starts with the Switch 2 mark,
#     Switch 1 software (01...) with the "NINTENDO SWITCH" wordmark; a game with no
#     title id keeps the old rule (an emulator's game: the wordmark); without the
#     wordmark in the pack every game has the Switch 2 mark. The pack here is made
#     up (plain red and green squares), never the owner's.
#   - back to HOME: the menu's first frame is as strong over black as the console's
#     over its dark game (0.276 of its full picture).
#   - resumed: the menu grows as it goes (Switch 2 style only; Switch 1 style unchanged).
#   bash tools/launchmark_test.sh
#   EXE=<program>   the build to test (default build/dev.exe)
#   T=<folder>      where to work (default: nswhome_launchmark_test in the temporary directory; emptied first)
cd "$(dirname "$0")/.."
EXE=${EXE:-./build/dev.exe}
T=${T:-${TMPDIR:-/tmp}/nswhome_launchmark_test}
rm -rf "$T"
mkdir -p "$T"
W() { cygpath -w "$1"; }
unset NSWHOME_LIVE DOCKSIDE_LIVE NSWHOME_SHOTSIZE
fails=0
ok() { echo "ok   $1"; }
bad() { echo "FAIL $1"; fails=$((fails+1)); }

# seed <name> <style> <title id prefix or "none"> <wordmark: 1 or 0>
seed() {
  python tools/seed_es.py "$(W "$T/$1")" --style $2 >/dev/null || exit 1
  python - "$T/$1" "$3" "$4" <<'EOF' || exit 1
import json, os, sys
from PIL import Image
d, prefix, wordmark = sys.argv[1], sys.argv[2], sys.argv[3] == '1'
pack = os.path.join(d, 'pack')
os.makedirs(pack, exist_ok=True)
for i in range(73):
    Image.new('RGB', (64, 64), (255, 0, 0)).save(os.path.join(pack, 'launch_%02d.png' % i))
if wordmark:
    for i in range(42):
        Image.new('RGB', (64, 64), (0, 255, 0)).save(os.path.join(pack, 'launch1_%02d.png' % i))
if prefix != '01':
    p = os.path.join(d, 'library.json')
    lib = json.load(open(p, encoding='utf-8'))
    for g in lib.values():
        g['titleId'] = '' if prefix == 'none' else prefix + g['titleId'][2:]
    json.dump(lib, open(p, 'w', encoding='utf-8'), ensure_ascii=False)
    p = os.path.join(d, 'config.json')
    cfg = json.load(open(p, encoding='utf-8'))
    if prefix != 'none':
        cfg['played'] = {k.replace('/01', '/' + prefix): v for k, v in cfg.get('played', {}).items()}
    json.dump(cfg, open(p, 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
EOF
}
# seq <name> <state> <frames> [script]: --shotseq at 1920x1080 into $T/<name>_<state>
seq() {
  local out="$T/$1_$2"
  mkdir -p "$out"
  NSWHOME_SHOTSIZE=1920x1080 NSWHOME_DATA="$(W "$T/$1")" NSWHOME_EMUDATA="$(W "$T/$1/emudata")" \
    "$EXE" --shotseq $2 "$(W "$out")" $3 $4 >/dev/null 2>&1
}
# mark <name>: which mark frame 100 of the launch screen shows (s2, s1 or none)
mark() {
  seq $1 launchnow 101
  python - "$T/$1_launchnow/f_100.png" <<'EOF'
import sys
from PIL import Image
im = Image.open(sys.argv[1]).convert('RGB')
s2 = im.getpixel((1725, 800))[0] > 100  # inside the Switch 2 mark only
s1 = im.getpixel((1500, 990))[1] > 100  # inside the wordmark only
print('s2' if s2 and not s1 else 's1' if s1 and not s2 else 'none')
EOF
}

seed sw1 2 01 1
seed sw2 2 04 1
seed noid 2 none 1
seed nomark 2 01 0
seed style1 1 01 1
[ "$(mark sw1)" = s1 ] && ok "title id 01...: the Switch 1 wordmark" || bad "title id 01...: not the Switch 1 wordmark"
[ "$(mark sw2)" = s2 ] && ok "title id 04...: the Switch 2 mark" || bad "title id 04...: not the Switch 2 mark"
[ "$(mark noid)" = s1 ] && ok "no title id (an emulator's game): the wordmark" || bad "no title id: not the wordmark"
[ "$(mark nomark)" = s2 ] && ok "no wordmark in the pack: the Switch 2 mark" || bad "no wordmark in the pack: not the Switch 2 mark"

seq sw1 ingame 31 "HOME@10"
r=$(python - "$T/sw1_ingame" <<'EOF'
import sys
from PIL import Image, ImageStat
m = lambda k: sum(ImageStat.Stat(Image.open('%s/f_%03d.png' % (sys.argv[1], k)).convert('RGB')).mean)
print('%.3f' % (m(10) / m(30)))
EOF
)
python -c "import sys; sys.exit(0 if abs($r - 0.276) < 0.04 else 1)" && ok "back to HOME: first frame at $r of the menu (0.276)" ||
  bad "back to HOME: first frame at $r of the menu, not 0.276"

# Resumed: frame 14 (the fifth after RESUME) against the same frame with no RESUME:
# 4 % larger in Switch 2 style, the same in Switch 1 style.
changed() { # <name>: 1 when RESUME changed frame 14
  seq $1 run 20 "RESUME@10"
  mkdir -p "$T/$1_still" && NSWHOME_SHOTSIZE=1920x1080 NSWHOME_DATA="$(W "$T/$1")" NSWHOME_EMUDATA="$(W "$T/$1/emudata")"     "$EXE" --shotseq run "$(W "$T/$1_still")" 20 >/dev/null 2>&1
  python - "$T/$1_run/f_014.png" "$T/$1_still/f_014.png" <<'EOF2'
import sys
from PIL import Image, ImageChops
a, b = (Image.open(p).convert('RGB') for p in sys.argv[1:])
print(1 if ImageChops.difference(a, b).getbbox() else 0)
EOF2
}
d2=$(changed sw1)
d1=$(changed style1)
[ "$d2" = 1 ] && ok "resumed, Switch 2 style: the menu grows as it goes" || bad "resumed, Switch 2 style: the menu did not change"
[ "$d1" = 0 ] && ok "resumed, Switch 1 style: the menu unchanged" || bad "resumed, Switch 1 style: the menu changed"

echo "$fails failed"
[ $fails -eq 0 ]
