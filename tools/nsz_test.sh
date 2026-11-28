#!/bin/bash
# Checks compressed dumps (.nsz, .xcz) end to end and offscreen: that they are found and read
# like an .nsp (nsw.cpp), that a game is only started with an emulator that opens such files
# (data.cpp, EmuOpensPacked; ui.cpp, PackedHolds) and that damaged files do no harm:
#   cmd //c tools\\build_nsz.bat && cmd //c tools\\build_content.bat && bash tools/nsz_test.sh
# Everything is made here, in a folder of the temporary directory: the dumps are the stand-ins
# of tools/make_fake_nsz.py (a made-up key, filler for a program), the "emulators" are empty
# program files, and NSW-Home runs on a data folder of its own with a stand-in for the
# emulators' data folders. Nothing of this PC's emulators or of the real data folder is read or
# written, and no emulator is ever started (an offscreen run only logs the command it would run).
#   EXE=<program>   the build to test (default build/dev.exe)
#   T=<folder>      where to work (default: nswhome_nsz_test in the temporary directory; it is
#                   emptied first). The pictures to look at are left in <folder>/shots.
#   FUZZ=<n>        how many randomly damaged files to read (default 400)
cd "$(dirname "$0")/.."
EXE=${EXE:-./build/dev.exe}
T=${T:-${TMPDIR:-/tmp}/nswhome_nsz_test}
FUZZ=${FUZZ:-400}
rm -rf "$T"
mkdir -p "$T/data" "$T/appdata" "$T/shots" "$T/seq" "$T/empty" "$T/one"
W() { cygpath -w "$1"; }
export NSWHOME_DATA="$(W "$T/data")" NSWHOME_EMUDATA="$(W "$T/appdata")"
unset NSWHOME_LIVE DOCKSIDE_LIVE NSWHOME_LANGMISS
CFG="$T/data/config.json"
LIB="$T/data/library.json"
# (A start without a configuration file would search this PC for emulators: every run here has
# one, and the search is pointed at an empty folder all the same.)
nsw() { USERPROFILE="$(W "$T/empty")" LOCALAPPDATA="$(W "$T/empty")" ProgramFiles="$(W "$T/empty")" "$@"; }
fails=0
ok() { echo "  ok   $1"; }
bad() { echo "  FAIL $1"; fails=$((fails+1)); }
expect() { if [ "$2" = "$3" ]; then ok "$1: $3"; else bad "$1: wanted [$3], got [$2]"; fi; }
has() { if echo "$2" | grep -qF -- "$3"; then ok "$1: $3"; else bad "$1: wanted [$3] in [$2]"; fi; }
hasnot() { if echo "$2" | grep -qF -- "$3"; then bad "$1: [$3] in [$2]"; else ok "$1"; fi; }

python tools/make_fake_nsz.py "$T/set" "$T/keys" "$FUZZ" || { echo "make_fake_nsz.py failed"; exit 1; }
A=0100f00000010000; SOLID=0100f00000020000; BLOCK=0100f00000030000; CARD=0100f00000040000; TWICE=0100f000000a0000
# One game per folder, so that it is the first tile of the home menu.
for f in plain.nsp solid.nsz card.xcz; do mkdir -p "$T/one/${f%.*}"; cp "$T/set/good/$f" "$T/one/${f%.*}/"; done
mkdir -p "$T/one/upd"; cp "$T/set/good/plain.nsp" "$T/set/good/plain [UPD].nsz" "$T/set/good/plain [DLC].nsz" "$T/one/upd/"

# The stand-in emulators: one empty program per kind, and two the table does not know.
KINDS="ryujinx ryubing kenjinx eden suyu citron sudachi yuzu lichii"
for k in $KINDS zumo ryufork; do mkdir -p "$T/emu/$k"; : > "$T/emu/$k/$k.exe"; done
mkdir -p "$T/appdata/Ryujinx/system" "$T/appdata/lichii/config"
echo '{"game_dirs": []}' > "$T/appdata/Ryujinx/Config.json"

# The configuration of an install that has been set up:
#   conf <game folder below $T> <emulators, the first is the default> [<game id>=<emulator> ...]
# "custom.1" is a program added by hand as based on yuzu, "custom.2" as based on Ryujinx.
# KEYS=no leaves it without a keys folder.
conf() {
python - "$(W "$T")" "${KEYS:-yes}" "$@" <<'PY'
import json, os, sys
t, keys, folder, emus = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4].split(',')
exe = lambda k: os.path.join(t, "emu", k, k + ".exe")
custom = {"custom.1": {"id": "custom.1", "base": "yuzu", "custom": True, "name": "Zumo", "exe": exe("zumo"), "dir": "zumo", "data": ""},
          "custom.2": {"id": "custom.2", "base": "ryujinx", "custom": True, "name": "Ryu Fork", "exe": exe("ryufork"), "dir": "", "data": ""}}
c = {"dark": False, "setupDone": True, "friendsAsked": True, "emuIdent": 1, "menuStyle": 1, "currentUser": 0,
     "defaultEmu": emus[0],
     "users": [{"id": "00000000000000010000000000000000", "name": "Tester", "friendCode": "123456789012"}],
     "ownKeys": os.path.join(t, "keys") if keys == "yes" else os.path.join(t, "empty"),
     "gameDirs": [os.path.join(t, *folder.split('/'))],
     "emulators": {e: exe(e) for e in emus if e not in custom},
     "perGame": dict(a.split('=') for a in sys.argv[5:]), "console": {"system.language": "EUes"}, "played": {}}
if any(e in custom for e in emus):
    c["emuInstalls"] = [custom[e] for e in emus if e in custom]
json.dump(c, open(os.path.join(t, "data", "config.json"), "w", encoding="utf-8"), ensure_ascii=False, indent=1)
PY
}
# A value of the configuration file: q "<python expression over c>"
q() {
python - "$(W "$CFG")" "$1" <<'PY'
import json, sys
c = json.load(open(sys.argv[1], encoding='utf-8'))
print(eval(sys.argv[2]))
PY
}
# What the cache holds for a file: lib <file name> <field> ("-" when the field is not there,
# "none" when the file has no entry)
lib() {
python - "$(W "$LIB")" "$1" "$2" <<'PY'
import io, json, sys
sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding='utf-8', newline='\n')
d = json.load(open(sys.argv[1], encoding='utf-8'))
hit = [v for k, v in d.items() if k.replace('/', '\\').split('\\')[-1] == sys.argv[2].lower()]
print(hit[0].get(sys.argv[3], '-') if hit else 'none')
PY
}
# start [script] [state]: presses A on the first game (then runs `script`); prints the command
# NSW-Home would have run, or nothing when it started nothing. The last frame is kept as $T/seq.png.
# PRE="RIGHT@4," start: on the second game, when there is one.
start() {
    rm -rf "$T/data/debug.log" "$T/seq"; mkdir -p "$T/seq"
    nsw "$EXE" --no-setup --log --shotseq "${2:-home}" "$(W "$T/seq")" 150 "${PRE}A@12${1:+,$1}" || bad "start: exit $?"
    cp "$(ls "$T/seq"/*.png | tail -1)" "$T/seq.png"
    grep -a "would launch" "$T/data/debug.log" 2>/dev/null | sed 's/^.*would launch: //' | tr -d '\r' | tail -1
}
keep() { cp "$T/seq.png" "$T/shots/$1.png"; }
# The rows of a game's options: rows <title id> <emulator> -> $T/rows.txt (see "dumpoptions" in ui.cpp)
rows() {
    rm -f "$T/rows.txt"
    nsw "$EXE" --no-setup --shot "dumpoptions+$1+$2:$(W "$T/rows.txt")" "$(W "$T/seq.png")" >/dev/null 2>&1 || bad "dumpoptions: exit $?"
}
# The note of the first row with that label on that page ("*": any): note <page> <label>
note() {
python - "$(W "$T/rows.txt")" "$1" "$2" <<'PY'
import io, sys
sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding='utf-8', newline='\n')
for line in open(sys.argv[1], encoding='utf-8-sig'):
    f = line.rstrip('\r\n').split('\t')
    if len(f) > 8 and sys.argv[2] in ('*', f[0]) and f[2] == sys.argv[3]:
        print(f[8] or '(no note)')
        break
else:
    print('(no such row)')
PY
}
NO="no abre archivos comprimidos (.nsz, .xcz)."

echo "1. the reader (src/nsw.cpp) on every stand-in: good, damaged, hostile"
if [ -x build/nsz_test.exe ]; then
  expect "the names taken for a dump" "$(./build/nsz_test.exe names | tr -d '\r')" "ok"
  ./build/nsz_test.exe read "$(W "$T/keys")" "$(W "$T/set")" | tr -d '\r' > "$T/read.txt"
  if diff "$T/read.txt" "$T/set/expect.txt" > "$T/read.diff"; then ok "$(wc -l < "$T/read.txt" | tr -d ' ') files give what make_fake_nsz.py says they hold"; else bad "the reader differs:"; cat "$T/read.diff"; fi
  out="$(./build/nsz_test.exe fuzz "$(W "$T/keys")" "$(W "$T/set/fuzz")" | tr -d '\r')"
  if [ $? = 0 ] && echo "$out" | grep -q "^$FUZZ files"; then ok "randomly damaged: $out"; else bad "randomly damaged: $out"; fi
else
  bad "build/nsz_test.exe is missing (tools\\build_nsz.bat builds it)"
fi

echo "2. a folder of dumps is searched: .nsz and .xcz beside .nsp"
conf set/good ryujinx
nsw "$EXE" --no-setup --shot home "$(W "$T/shots/scan_good.png")" || bad "scan: exit $?"
expect "plain.nsp" "$(lib plain.nsp titleId) | $(lib plain.nsp name) | $(lib plain.nsp publisher) | $(lib plain.nsp version) | $(lib plain.nsp packed)" "$A | Plain ES | Pub Plain | 1.0.0 | -"
expect "solid.nsz" "$(lib solid.nsz titleId) | $(lib solid.nsz name) | $(lib solid.nsz publisher) | $(lib solid.nsz version) | $(lib solid.nsz packed)" "$SOLID | Solid ES | Pub Solid | 1.0.0 | 2"
expect "block.NSZ (capitals)" "$(lib block.NSZ titleId) | $(lib block.NSZ name) | $(lib block.NSZ packed)" "$BLOCK | Block ES | 1"
expect "card.xcz (a card image)" "$(lib card.xcz titleId) | $(lib card.xcz name) | $(lib card.xcz packed)" "$CARD | Card ES | 1"
expect "pfs-shaped.xcz" "$(lib pfs-shaped.xcz name) | $(lib pfs-shaped.xcz packed)" "Shaped ES | 2"
expect "no-meta.nsz" "$(lib no-meta.nsz name) | $(lib no-meta.nsz packed)" "NoMeta ES | 2"
expect "not-packed.nsz (nothing compressed in it: still an .nsz to an emulator)" "$(lib not-packed.nsz name) | $(lib not-packed.nsz packed)" "NotPacked ES | 1"
expect "misnamed.nsp (an .ncz inside)" "$(lib misnamed.nsp name) | $(lib misnamed.nsp packed)" "Misnamed ES | 1"
for id in $A $SOLID $BLOCK $CARD; do
  if [ -s "$T/data/icons/$id.jpg" ]; then ok "icon of $id"; else bad "no icon of $id"; fi
done
cp "$LIB" "$T/lib_first.json"
nsw "$EXE" --no-setup --shot home "$(W "$T/shots/scan_good_again.png")" || bad "scan: exit $?"
if cmp -s "$LIB" "$T/lib_first.json"; then ok "a second search (from the cache) writes the same cache"; else bad "the cache changed on a second search"; fi

echo "3. damaged and hostile files: listed by their file's name or left out, never a crash"
conf set/bad ryujinx
nsw "$EXE" --no-setup --shot home "$(W "$T/shots/scan_bad.png")"; expect "exit code" "$?" "0"
expect "cut inside the .ncz" "$(lib cut-in-ncz.nsz error)" "BAD_FORMAT"
expect "an entry larger than the file" "$(lib size-past-end.nsz error)" "BAD_FORMAT"
expect "a huge count of entries" "$(lib huge-entry-count.nsz error)" "BAD_FORMAT"
expect "a huge count of sections in the .ncz: the title is read all the same" "$(lib sections-huge.nsz name) | $(lib sections-huge.nsz error)" "Bad ES | "
expect "the control data compressed too: the id from the metadata, the file's name" "$(lib control-packed.nsz titleId) | $(lib control-packed.nsz name) | $(lib control-packed.nsz error)" "0100f000000b0000 | control-packed | "
expect "an .ncz under a plain NCA's name" "$(lib ncz-named-nca.nsz titleId) | $(lib ncz-named-nca.nsz name)" "0100f000000b0000 | ncz-named-nca"
expect "a card image pointing past its end" "$(lib card-root-past-end.xcz error)" "BAD_FORMAT"
conf set/fuzz ryujinx
nsw "$EXE" --no-setup --shot home "$(W "$T/shots/scan_fuzz.png")"; expect "$FUZZ randomly damaged files searched: exit code" "$?" "0"

echo "4. which emulator starts a compressed dump (one emulator configured)"
# kind, then whether it starts solid.nsz and card.xcz (compressed by blocks)
while read -r emu solid block; do
  for case in "solid:$solid" "card:$block"; do
    game=${case%%:*}; want=${case##*:}
    conf one/$game $emu
    got="$(start)"
    if [ "$want" = yes ]; then has "$emu, $game" "$got" "$game."; else expect "$emu, $game: not started" "$got" ""; fi
    [ "$want" = no ] && expect "... and nothing is changed" "$(q "c['perGame']")" "{}"
  done
done <<'TABLE'
lichii yes yes
eden no yes
ryujinx no no
ryubing no no
kenjinx no no
suyu no no
yuzu no no
citron yes yes
sudachi yes yes
custom.1 yes yes
custom.2 yes yes
TABLE
conf one/plain ryujinx
has "a plain dump starts as ever" "$(start)" "plain.nsp"
conf one/solid ryujinx; start > /dev/null; keep refused_ryujinx
conf one/solid eden; start > /dev/null; keep refused_eden_solid
expect "the cache keeps the kind of compression" "$(lib solid.nsz packed)" "2"

echo "5. another configured emulator opens it: it is offered, and becomes the game's own"
conf one/solid ryujinx,lichii
expect "Ryujinx is the default, Lichii is there: asked first, nothing started" "$(start)" ""
keep offer_lichii
expect "... nothing changed by asking" "$(q "c['perGame']")" "{}"
conf one/solid ryujinx,lichii
expect "Cancel: not started" "$(start "LEFT@70,A@80")" ""
expect "... and no choice kept" "$(q "c['perGame']")" "{}"
conf one/solid ryujinx,lichii
has "Accept: started with Lichii" "$(start "A@80")" "lichii.exe\" -f -g"
expect "... which is now the game's own emulator" "$(q "c['perGame']")" "{'$SOLID': 'lichii'}"
has "the next start goes straight to it" "$(start)" "lichii.exe\" -f -g"
conf one/solid ryujinx,citron,lichii
has "an emulator known to open it is offered before one that only may (Citron sorts first)" "$(start "A@80")" "lichii.exe"
conf one/solid ryujinx,citron
has "one that may open it is offered when there is no other" "$(start "A@80")" "citron.exe"
conf one/solid ryujinx,eden
expect "Ryujinx and Eden, a solid file: neither opens it, nothing to offer" "$(start "A@80")" ""
expect "... no choice kept" "$(q "c['perGame']")" "{}"
conf one/card ryujinx,eden
has "Ryujinx and Eden, a file compressed by blocks: Eden is offered" "$(start "A@80")" "eden.exe"
conf one/solid lichii,ryujinx $SOLID=ryujinx
expect "the game's own emulator is the one that counts (Ryujinx; the default is Lichii)" "$(start)" ""
conf one/solid ryujinx,lichii $SOLID=lichii
has "... and the other way round" "$(start)" "lichii.exe"

echo "6. without the console keys the kind of compression is still known"
rm -f "$LIB"
KEYS=no conf one/solid eden
expect "Eden, solid.nsz, no keys: not started" "$(start)" ""
KEYS=no conf one/card eden
has "Eden, card.xcz, no keys: started" "$(start)" "card.xcz"
KEYS=no conf one/solid lichii
has "Lichii, solid.nsz, no keys: started" "$(start)" "solid.nsz"

echo "7. one game as .nsp and as .nsz is one game, and the plain file is the one started"
rm -f "$LIB"
conf set/both ryujinx
has "Ryujinx: started, with the .nsp (the .nsz comes first in the folder)" "$(start)" "twice (b).nsp"
has "... and there is no second tile for the .nsz (it would not start)" "$(PRE="RIGHT@4," start)" "twice (b).nsp"
expect "both files were read" "$(lib "twice (a).nsz" titleId) | $(lib "twice (b).nsp" titleId)" "$TWICE | $TWICE"

echo "8. a game's options: the emulators that do not open its file say so"
conf one/solid ryujinx,lichii,eden
rows $SOLID lichii
expect "Ryujinx's row" "$(note "*" Ryujinx)" "Ryujinx $NO"
expect "Eden's row (a solid file)" "$(note "*" Eden)" "Este archivo está comprimido en un solo bloque y Eden solo abre los comprimidos por bloques."
expect "Lichii's row" "$(note "*" Lichii)" "(no note)"
conf one/card ryujinx,lichii,eden
rows $CARD lichii
expect "a file compressed by blocks: Eden's row" "$(note "*" Eden)" "(no note)"
conf one/plain ryujinx,lichii
rows $A ryujinx
expect "a plain dump: Ryujinx's row" "$(note "*" Ryujinx)" "(no note)"

echo "9. updates and DLC in compressed dumps"
if [ -x build/content_test.exe ]; then
  ./build/content_test.exe detect "$(W "$T/keys")" "$(W "$T/content.json")" "$(W "$T/one/upd")" | tr -d '\r' > "$T/detect.txt"
  has "the update is found" "$(grep -A1 -F 'plain [UPD].nsz' "$T/detect.txt" | tail -1)" "update id 0100f00000010800  for $A  v65536  \"1.0.0\""
  has "the DLC is found" "$(grep -A1 -F 'plain [DLC].nsz' "$T/detect.txt" | tail -1)" "dlc    id 0100f00000011001  for $A"
else
  bad "build/content_test.exe is missing (tools\\build_content.bat builds it)"
fi
rm -f "$LIB"
conf one/upd lichii,ryujinx
nsw "$EXE" --no-setup --shot home "$(W "$T/shots/scan_upd.png")" || bad "scan: exit $?"
expect "the update and the DLC are no games of their own: the folder's only game" "$(start)" "$(PRE="RIGHT@4," start)"
has "... is the plain one" "$(start)" "plain.nsp"
rows $A lichii
expect "Lichii: the update is on offer" "$(note "Datos de actualización" "Versión 1.0.0")" "plain [UPD].nsz"
hasnot "... and nothing says it cannot be opened" "$(cat "$T/rows.txt")" "$NO"
rows $A ryujinx
expect "Ryujinx: the compressed update is not on offer" "$(note "Datos de actualización" "Versión 1.0.0")" "(no such row)"
has "... and the page says why" "$(grep "^Datos de actualización" "$T/rows.txt")" "Ryujinx $NO"
has "... the DLC page too" "$(grep "^Gestionar contenido descargable" "$T/rows.txt")" "Ryujinx $NO"

echo "10. every new text has a translation (English here; src/lang_strings.inc holds all 16 columns)"
export NSWHOME_LANGMISS="$(W "$T/missing.txt")"
conf one/solid ryujinx,lichii; start "" lang:USen:home > /dev/null; keep en_offer
conf one/solid ryujinx; start "" lang:USen:home > /dev/null; keep en_refused
conf one/solid ryujinx,eden; start "" lang:USen:home > /dev/null; keep en_refused_eden
conf one/solid ryujinx,lichii,eden
for n in 0 9; do nsw "$EXE" --no-setup --shot "lang:USen:options-in-$n" "$(W "$T/shots/en_options_$n.png")" || bad "options: exit $?"; done
unset NSWHOME_LANGMISS
if [ -f "$T/missing.txt" ]; then
  miss="$(grep -a -i -E "comprim|descomprim|a partir de ahora|Emuladores que" "$T/missing.txt")"
  expect "texts drawn with no line in the table" "$miss" ""
else
  ok "nothing drawn was missing from the table"
fi

echo
echo "pictures: $(W "$T/shots")"
[ $fails = 0 ] && echo "ALL OK" || echo "FAILURES: $fails"
exit $fails
