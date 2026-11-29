#!/bin/bash
# Microsoft Store games (Settings > NSW-Home > "Añadir juego de Microsoft Store…"), offscreen:
#   1. this PC's packaged apps, read only (--liststore): listed with games first, pictures made
#   2. the list of the entry (a made-up one, NSWHOME_FAKESTORE): games only, then all with the toggle
#   3. a pick adds it once (AUMID, name, picture fitted into a square, kept across a restart),
#      and the next list no longer has it
#   4. its start goes by its AUMID with its launch options ("would launch: shell:AppsFolder\...")
#   5. its options say what it is; "Quitar" forgets it and its picture
# Nothing is ever started: an offscreen run only logs what it would launch.
#   bash tools/storegames_test.sh
#   EXE=<program>   the build to test (default build/dev.exe)
#   T=<folder>      where to work (default: nswhome_storegames_test in the temporary directory; emptied first)
cd "$(dirname "$0")/.."
EXE=${EXE:-./build/dev.exe}
T=${T:-${TMPDIR:-/tmp}/nswhome_storegames_test}
rm -rf "$T"
mkdir -p "$T/data" "$T/appdata" "$T/empty" "$T/seq" "$T/shots" "$T/real" "$T/realicons"
W() { cygpath -w "$1"; }
export NSWHOME_DATA="$(W "$T/data")" NSWHOME_EMUDATA="$(W "$T/appdata")"
unset NSWHOME_LIVE DOCKSIDE_LIVE NSWHOME_LANGMISS NSWHOME_FAKESTORE
CFG="$T/data/config.json"
nsw() { USERPROFILE="$(W "$T/empty")" LOCALAPPDATA="$(W "$T/empty")" ProgramFiles="$(W "$T/empty")" "$@"; }
fails=0
ok() { echo "  ok   $1"; }
bad() { echo "  FAIL $1"; fails=$((fails+1)); }
expect() { if [ "$2" = "$3" ]; then ok "$1: $3"; else bad "$1: wanted [$3], got [$2]"; fi; }
q() {
python - "$(W "$CFG")" "$1" <<'PY'
import io, json, sys
sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding='utf-8', newline='\n')
c = json.load(open(sys.argv[1], encoding='utf-8'))
print(eval(sys.argv[2]))
PY
}
seq() { # seq <name> <state> <frames> <script>: last frame in shots/<name>.png, log in $T/<name>.log
    rm -rf "$T/seq"; mkdir -p "$T/seq"; rm -f "$T/data/debug.log"
    nsw "$EXE" --no-setup --log --shotseq "$2" "$(W "$T/seq")" "$3" "$4" >/dev/null 2>&1 || bad "$1: exit $?"
    cp "$(ls "$T/seq"/*.png | sort -V | tail -1)" "$T/shots/$1.png" 2>/dev/null
    if [ -f "$T/data/debug.log" ]; then tr -d '\r' < "$T/data/debug.log" > "$T/$1.log"; fi
}

echo "1. this PC's Store apps, read only"
nsw "$EXE" --liststore "$(W "$T/real/list.txt")" "$(W "$T/realicons")" || bad "liststore: exit $?"
python - "$(W "$T/real/list.txt")" "$(W "$T/realicons")" <<'PY'
import io, os, sys
from PIL import Image
sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding='utf-8', newline='\n')
rows = [l.rstrip('\n').split('\t') for l in open(sys.argv[1], encoding='utf-8-sig') if l.strip()]
print("  found %d apps, %d of them games" % (len(rows), sum(r[0] == '1' for r in rows)))
for r in rows: print("     %s %s" % ("game" if r[0] == '1' else "app ", r[1]))
flags = [r[0] for r in rows]
print("  ok   games first" if flags == sorted(flags, reverse=True) else "  FAIL games not first")
bad = [r[1] for r in rows if '!' not in r[2]]
print("  ok   every one has an AUMID" if not bad else "  FAIL no AUMID: %s" % bad)
pics = 0
for i, r in enumerate(rows):
    p = os.path.join(sys.argv[2], "%d.png" % i)
    if r[4] == '1' and os.path.exists(p):
        im = Image.open(p)
        if im.size[0] != im.size[1] or im.size[0] > 256: print("  FAIL picture of %s is %s" % (r[1], im.size))
        pics += 1
print("  pictures made for %d of %d" % (pics, len(rows)))
PY

echo "2. the entry's list (made-up apps)"
python - "$T" <<'PY'
import os, sys
from PIL import Image
t = sys.argv[1]
Image.new('RGBA', (300, 200), (200, 40, 40, 255)).save(os.path.join(t, 'logo_wide.png'))
Image.new('RGBA', (620, 620), (40, 160, 40, 128)).save(os.path.join(t, 'logo_big.png'))
w = lambda p: os.path.join(t, p).replace('/', '\\')
open(os.path.join(t, 'fake.txt'), 'w', encoding='utf-8').write(
    "Contoso.Racer_abc123!Game\tRacer Ñ\t%s\t1\n" % w('logo_wide.png') +
    "Contoso.Puzzle_abc123!App\tPuzzle\t%s\t1\n" % w('logo_big.png') +
    "Contoso.Notes_abc123!App\tNotes\t\t0\n")
c = {"setupDone": True, "friendsAsked": True, "emuIdent": 1, "menuStyle": 1, "identical": True, "sounds": False,
     "currentUser": 0, "users": [{"id": "0123456789abcdef0123456789abcdef", "name": "Ana"}], "gameDirs": [], "pcGames": []}
import json; json.dump(c, open(os.path.join(t, 'data', 'config.json'), 'w'), indent=1)
PY
export NSWHOME_FAKESTORE="$(W "$T/fake.txt")"
seq list_games emus-store 30 "NOP@0"
seq list_all emus-store-all 30 "NOP@0"
seq list_toggle emus-store 40 "A@10"
expect "nothing added by looking" "$(q "len(c['pcGames'])")" "0"

echo "3. picking adds it once"
seq add1 emus-store 40 "DOWN@6,A@12"
expect "added" "$(q "[(g['name'], g.get('aumid'), g['exe']) for g in c['pcGames']]")" "[('Puzzle', 'Contoso.Puzzle_abc123!App', 'shell:AppsFolder\\\\Contoso.Puzzle_abc123!App')]"
ID=$(q "c['pcGames'][0]['id']")
ICON="$T/data/icons/pc_${ID#pc:}.png"
expect "half-transparent logo on the dark ground" "$(python -c "
import sys; from PIL import Image; im=Image.open(sys.argv[1]).convert('RGB'); print(im.size, im.getpixel((128,128)))" "$(W "$ICON")")" "(256, 256) (45, 106, 49)"
seq add2 emus-store 40 "DOWN@6,A@12"
expect "the next list no longer has it: the other game was picked" "$(q "[g['name'] for g in c['pcGames']]")" "['Puzzle', 'Racer Ñ']"
ID2=$(q "c['pcGames'][1]['id']")
expect "a wide logo fitted into the square, on the dark ground" "$(python -c "
import sys; from PIL import Image; im=Image.open(sys.argv[1]).convert('RGB'); print(im.size, im.getpixel((128,128)), im.getpixel((128,10)))" "$(W "$T/data/icons/pc_${ID2#pc:}.png")")" "(256, 256) (200, 40, 40) (51, 54, 59)"
seq add_dup emus-store 40 "DOWN@6,A@12"
expect "with no game left, the list is all apps: the app is picked" "$(q "[g['name'] for g in c['pcGames']]")" "['Puzzle', 'Racer Ñ', 'Notes']"
seq after_restart home 10 "NOP@0"
expect "kept across a restart" "$(q "[g.get('aumid') for g in c['pcGames']]")" "['Contoso.Puzzle_abc123!App', 'Contoso.Racer_abc123!Game', 'Contoso.Notes_abc123!App']"

echo "4. starting it: by its AUMID, with its launch options"
python - "$(W "$CFG")" <<'PY'
import json, sys
c = json.load(open(sys.argv[1], encoding='utf-8'))
c['pcGames'] = c['pcGames'][:1]
c['pcGames'][0]['args'] = '-windowed --level 3'
json.dump(c, open(sys.argv[1], 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
PY
seq launch home-2 400 "A@12,LEFT@50,LEFT@54,LEFT@58,A@90"
expect "would launch" "$(grep -a 'would launch' "$T/launch.log" | sed 's/^.*would launch: //' | tail -1)" 'shell:AppsFolder\Contoso.Puzzle_abc123!App -windowed --level 3'
seq options options 40 "NOP@0"

echo "4b. starts that do not go as planned (the same checks as a real start; ActivateApplication's answer made up)"
START="A@12,LEFT@50,LEFT@54,LEFT@58,A@90"
NSWHOME_FAKEACTIVATE=80270254 seq act_fail home-2 400 "$START"
expect "the app's own error, no second try through Explorer" "$(grep -a 'would activate' "$T/act_fail.log" | sed 's/^.*-> //' | tail -1)" "ACTIVATE 0x80270254"
expect "nothing started" "$(grep -ac 'would launch' "$T/act_fail.log")" "0"
seq act_ok home-2 400 "$START"
expect "activated and followed" "$(grep -a 'would activate' "$T/act_ok.log" | tail -1 | sed 's/^.*would activate: //')" "Contoso.Puzzle_abc123!App [-windowed --level 3] -> followed"
python - "$T" <<'PY'
import os, sys
t = sys.argv[1]
# UTF-16 with no BOM: read all the same
open(os.path.join(t, 'fake16.txt'), 'wb').write("Contoso.Puzzle_abc123!App\tPuzzle\t\t1\n".encode('utf-16-le'))
open(os.path.join(t, 'fake_gone.txt'), 'w', encoding='utf-8').write("Contoso.Notes_abc123!App\tNotes\t\t0\n")
PY
NSWHOME_FAKESTORE="$(W "$T/fake16.txt")" NSWHOME_FAKEACTIVATE=nocom seq act_nocom home-2 400 "$START"
expect "no activation manager: through Explorer (list read as UTF-16)" "$(grep -a 'would activate' "$T/act_nocom.log" | sed 's/^.*-> //' | tail -1)" "FALLBACK"
expect "and it is started" "$(grep -ac 'would launch' "$T/act_nocom.log")" "1"
NSWHOME_FAKESTORE="$(W "$T/fake_gone.txt")" seq act_gone home-2 400 "$START"
expect "uninstalled since: said so, nothing started" "$(grep -a 'would not launch' "$T/act_gone.log" | sed 's/^.*would not launch: //' | tail -1)" "Contoso.Puzzle_abc123!App is not installed"
expect "nothing started" "$(grep -ac 'would launch' "$T/act_gone.log")" "0"

echo "4c. what a package folder says: game or not, and its logo (made-up packages, read only)"
python - "$T" <<'PY'
import os, sys
from PIL import Image
t = sys.argv[1]
def pkg(name, files):
    root = os.path.join(t, 'pkg', name)
    for rel, what in files.items():
        p = os.path.join(root, rel); os.makedirs(os.path.dirname(p), exist_ok=True)
        if isinstance(what, str): open(p, 'w', encoding='utf-8').write(what)
        else: Image.new('RGB', (what[0], what[0]), (10, 20, 30)).save(p)
man = lambda extra, logo='Assets\\Square150x150Logo.png': ('<?xml version="1.0"?><Package>%s<Applications><Application Id="App">'
    '<uap:VisualElements Square150x150Logo="%s"/></Application></Applications></Package>' % (extra, logo))
# a commented-out Xbox dependency, the big logo in a qualifier folder
pkg('commented', {'AppxManifest.xml': man('<!-- <PackageDependency Name="Microsoft.Xbox.Services"/> -->'),
                  'Assets/Square150x150Logo.scale-100.png': (150,), 'Assets/scale-200/Square150x150Logo.png': (300,)})
# a GDK game: MicrosoftGame.config naming a JPEG
pkg('gdk', {'AppxManifest.xml': man(''), 'Assets/Square150x150Logo.png': (150,),
            'MicrosoftGame.config': '<?xml version="1.0"?><Game configVersion="1"><ShellVisuals Square480x480Logo="Big.jpg"/></Game>',
            'Big.jpg': (480,)})
# Game Bar: Xbox services, no game
pkg('gamebar', {'AppxManifest.xml': man('<Dependencies><PackageDependency Name="Microsoft.Xbox.Services"/></Dependencies>')})
# two the same size: the plated one
pkg('tie', {'AppxManifest.xml': man('', 'Assets\\Icon.png'), 'Assets/Icon.targetsize-256_altform-unplated.png': (256,),
            'Assets/Icon.targetsize-256.png': (256,)})
PY
pk() { nsw "$EXE" --storepackage "$(W "$T/pkg/$1")" "$2" "$(W "$T/pkg/$1.txt")" || bad "storepackage $1: exit $?"; tr -d '\r' < "$T/pkg/$1.txt" | sed 's/^\xEF\xBB\xBF//; s/\t.*\\pkg\\[^\\]*\\/\t/'; }
expect "commented dependency is no game; logo from scale-200" "$(pk commented Contoso.A_1)" "0	Assets\\scale-200\\Square150x150Logo.png"
expect "GDK game, its JPEG logo" "$(pk gdk Contoso.B_1)" "1	Big.jpg"
expect "Game Bar is no game" "$(pk gamebar Microsoft.XboxGamingOverlay_8wekyb3d8bbwe | cut -f1)" "0"
expect "of two the same size, the plated one" "$(pk tie Contoso.C_1)" "0	Assets\\Icon.targetsize-256.png"

echo "5. removing it"
seq remove storeremove 40 "A@10"
expect "forgotten" "$(q "len(c['pcGames'])")" "0"
# (A picture on screen cannot always be deleted on the spot: what is left goes at the next start.)
seq restart2 home 10 "NOP@0"
if [ -f "$ICON" ]; then bad "its picture is still there"; else ok "its picture is gone"; fi

echo "$fails failure(s)"
echo "pictures: $(W "$T/shots")"
exit $((fails > 0))
