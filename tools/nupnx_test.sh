#!/bin/bash
# Checks the two containers of decrypted dumps, NUP (.nup) and NX (.nx), end to end and
# offscreen: that the reader gives what each file holds and comes to no harm on damaged ones
# (src/nupnx.cpp), that such games are found and listed without the console keys, with their
# title in the menu's language, their icon (JPEG or PNG) and their version (data.cpp,
# ScanLibrary), that a game is only started with an emulator that opens its file (data.cpp,
# EmuOpensPacked; ui.cpp, PackedHolds) and what the menu says otherwise, that nothing is offered
# from or into such a file on the pages of updates and DLC, and that a game there in several
# forms is listed once:
#   cmd //c tools\\build_nupnx.bat && cmd //c tools\\build_content.bat && bash tools/nupnx_test.sh
# Everything is made here, in a folder of the temporary directory: the files are the made-up
# ones of tools/make_fake_nupnx.py (written from the two specifications; filler for a program)
# and, for the game that is also a plain dump, of tools/make_fake_nsz.py; the "emulators" are
# empty program files, and NSW-Home runs on a data folder of its own with a stand-in for the
# emulators' data folders. Nothing of this PC's emulators or of the real data folder is read or
# written, and no emulator is ever started (an offscreen run only logs the command it would run).
# None of this has been tried with a real dump or with the emulators themselves.
#   EXE=<program>   the build to test (default build/dev.exe)
#   T=<folder>      where to work (default: nswhome_nupnx_test in the temporary directory; it is
#                   emptied first). The pictures to look at are left in <folder>/shots.
#   FUZZ=<n>        how many randomly damaged files to read (default 4000)
cd "$(dirname "$0")/.."
EXE=${EXE:-./build/dev.exe}
T=${T:-${TMPDIR:-/tmp}/nswhome_nupnx_test}
FUZZ=${FUZZ:-4000}
rm -rf "$T"
mkdir -p "$T/data" "$T/appdata" "$T/shots" "$T/seq" "$T/empty" "$T/one" "$T/self"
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

python tools/make_fake_nupnx.py "$(W "$T/set")" "$FUZZ" || { echo "make_fake_nupnx.py failed"; exit 1; }
python tools/make_fake_nsz.py "$T/nsz" "$T/keys" 0 || { echo "make_fake_nsz.py failed"; exit 1; }
# The ids of make_fake_nupnx.py: NUP games 0400f000000n0000, NX games 0400f100000n0000.
N1=0400f00000010000; N6=0400f00000060000; N7=0400f00000070000; N8=0400f00000080000; N9=0400f00000090000
X1=0400f10000010000; X2=0400f10000020000; X3=0400f10000030000; XPNG=0100f10000090000
PLAIN=0100f00000010000
# One game per folder, so that it is the first tile of the home menu.
for f in full.nup full.nx bundle.nup bundle.nx; do d="$T/one/${f/./_}"; mkdir -p "$d"; cp "$T/set/good/$f" "$d/"; done
# The same game in several forms, and with a loose update beside it.
mkdir -p "$T/one/all3" "$T/one/boxes" "$T/one/plain_upd_box" "$T/one/box_upd" "$T/show"
cp "$T/nsz/good/plain.nsp" "$T/set/dup/boxed.nup" "$T/set/dup/boxed.nx" "$T/one/all3/"
cp "$T/set/dup/boxed.nup" "$T/set/dup/boxed.nx" "$T/one/boxes/"
cp "$T/nsz/good/plain.nsp" "$T/nsz/good/plain [UPD].nsz" "$T/set/dup/boxed.nup" "$T/set/names/notes.nx" "$T/one/plain_upd_box/"
cp "$T/nsz/good/plain [UPD].nsz" "$T/set/dup/boxed.nup" "$T/one/box_upd/"
# A handful for the pictures of the library.
for f in full.nup png.nup bundle.nup id-only.nup full.nx png.nx bundle.nx; do cp "$T/set/good/$f" "$T/show/"; done

# The stand-in emulators: one empty program per kind, and two the table does not know.
KINDS="ryujinx ryubing kenjinx eden suyu citron sudachi yuzu lichii eglantine"
for k in $KINDS zumo ryufork; do mkdir -p "$T/emu/$k"; : > "$T/emu/$k/$k.exe"; done
mkdir -p "$T/appdata/Ryujinx/system" "$T/appdata/lichii/config" "$T/appdata/eglantine/config"
echo '{"game_dirs": []}' > "$T/appdata/Ryujinx/Config.json"

# The configuration of an install that has been set up:
#   conf <game folder below $T> <emulators, the first is the default> [<game id>=<emulator> ...]
# "custom.1" is a program added by hand as based on yuzu, "custom.2" as based on Ryujinx.
# KEYS=yes gives it the keys folder of make_fake_nsz.py: without (the default here) it has no
# keys at all. LANGUAGE=<code> is the menu's language (default EUes).
conf() {
python - "$(W "$T")" "${KEYS:-no}" "${LANGUAGE:-EUes}" "$@" <<'PY'
import json, os, sys
t, keys, lang, folder, emus = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4], sys.argv[5].split(',')
exe = lambda k: os.path.join(t, "emu", k, k + ".exe")
custom = {"custom.1": {"id": "custom.1", "base": "yuzu", "custom": True, "name": "Zumo", "exe": exe("zumo"), "dir": "zumo", "data": ""},
          "custom.2": {"id": "custom.2", "base": "ryujinx", "custom": True, "name": "Ryu Fork", "exe": exe("ryufork"), "dir": "", "data": ""}}
c = {"dark": False, "setupDone": True, "friendsAsked": True, "emuIdent": 1, "menuStyle": 1, "currentUser": 0,
     "defaultEmu": emus[0],
     "users": [{"id": "00000000000000010000000000000000", "name": "Tester", "friendCode": "123456789012"}],
     "ownKeys": os.path.join(t, "keys") if keys == "yes" else os.path.join(t, "empty"),
     "gameDirs": [os.path.join(t, *folder.split('/'))],
     "emulators": {e: exe(e) for e in emus if e not in custom},
     "perGame": dict(a.split('=') for a in sys.argv[6:]), "console": {"system.language": lang}, "played": {}}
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
scan() { nsw "$EXE" --no-setup --shot "${2:-home}" "$(W "$T/shots/$1.png")" || bad "scan: exit $?"; }
# The mark make_fake_nupnx.py put inside the icon file a game has now, and what kind of file it is.
icon() { grep -a -o 'ICON-[A-Za-z0-9]*' "$T/data/icons/$1.jpg" 2>/dev/null | head -1 | sed 's/ICON-//'; }
iconkind() { head -c 4 "$T/data/icons/$1.jpg" 2>/dev/null | od -An -tx1 | tr -d ' \n'; }
# start [script] [state]: presses A on the first game (then runs `script`); prints the command
# NSW-Home would have run, or nothing when it started nothing. The last frame is kept as
# $T/seq.png and what a screen reader would have said (the text of each box) in $T/say.log.
# PRE="RIGHT@4," start: on the second game, when there is one.
start() {
    rm -rf "$T/data/debug.log" "$T/seq" "$T/say.log"; mkdir -p "$T/seq"
    NSWHOME_A11Y_LOG="$(W "$T/say.log")" nsw "$EXE" --no-setup --log --shotseq "a11y:tts=on:${2:-home}" "$(W "$T/seq")" 150 "${PRE}A@12${1:+,$1}" || bad "start: exit $?"
    cp "$(ls "$T/seq"/*.png | tail -1)" "$T/seq.png"
    grep -a "would launch" "$T/data/debug.log" 2>/dev/null | sed 's/^.*would launch: //' | tr -d '\r' | tail -1
}
said() { cut -f4- "$T/say.log" 2>/dev/null | tr -d '\r'; }
keep() { cp "$T/seq.png" "$T/shots/$1.png"; }
# The rows of a game's options: rows <title id> <emulator> -> $T/rows.txt (see "dumpoptions" in
# ui.cpp); nothing is written when the library has no game with that id.
rows() {
    rm -f "$T/rows.txt"
    nsw "$EXE" --no-setup --shot "dumpoptions+$1+$2:$(W "$T/rows.txt")" "$(W "$T/seq.png")" >/dev/null 2>&1 || bad "dumpoptions: exit $?"
}
# The game the library lists under that id ("(not listed)" when none): listed <title id> <emulator>
listed() {
    rows "$1" "$2"
    if [ -f "$T/rows.txt" ]; then grep -a '^# ' "$T/rows.txt" | head -1 | sed 's/^# //; s/ with .*$//' | tr -d '\r'; else echo "(not listed)"; fi
}
# A field of the first row with that label on that page ("*": any): field <page> <label> <value|note>
field() {
python - "$(W "$T/rows.txt")" "$1" "$2" "$3" <<'PY'
import io, sys
sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding='utf-8', newline='\n')
col = {'value': 3, 'note': 8, 'action': 5}[sys.argv[4]]
for line in open(sys.argv[1], encoding='utf-8-sig'):
    f = line.rstrip('\r\n').split('\t')
    if len(f) > 8 and sys.argv[2] in ('*', f[0]) and f[2] == sys.argv[3]:
        print(f[col] or '(none)')
        break
else:
    print('(no such row)')
PY
}
note() { field "$1" "$2" note; }
# How many rows of that page can be pressed: choices <page>
choices() {
python - "$(W "$T/rows.txt")" "$1" <<'PY'
import sys
n = 0
for line in open(sys.argv[1], encoding='utf-8-sig'):
    f = line.rstrip('\r\n').split('\t')
    n += len(f) > 8 and f[0] == sys.argv[2] and f[5] == '1'
print(n)
PY
}
NUPNO="no abre archivos NUP (.nup)."
NXNO="no abre archivos NX (.nx)."
INSIDE="Este archivo lleva dentro el juego, sus actualizaciones y su contenido descargable."

echo "1. the reader (src/nupnx.cpp) on every made-up file: good, damaged, hostile"
if [ -x build/nupnx_test.exe ]; then
  expect "the names taken for a dump" "$(./build/nupnx_test.exe names | tr -d '\r')" "ok"
  expect "the smallest files, written and read back" "$(./build/nupnx_test.exe self "$(W "$T/self")" | tr -d '\r')" "ok"
  ./build/nupnx_test.exe read "$(W "$T/set")" | tr -d '\r' > "$T/read.txt"
  if diff "$T/read.txt" "$T/set/expect.txt" > "$T/read.diff"; then ok "$(wc -l < "$T/read.txt" | tr -d ' ') readings ($(ls "$T/set/good" "$T/set/bad" "$T/set/names" | grep -c '\.') files, in Spanish, Japanese and Italian) give what make_fake_nupnx.py says the files hold"; else bad "the reader differs:"; cat "$T/read.diff"; fi
  out="$(./build/nupnx_test.exe fuzz "$(W "$T/set/fuzz")" | tr -d '\r')"
  if [ $? = 0 ] && echo "$out" | grep -q "^$FUZZ files"; then ok "randomly damaged: $out"; else bad "randomly damaged: $out"; fi
  # Valid files whose fields ask for a lot: each read soon (under half a second) and with no
  # more held than two metadata blocks of 15 MiB (under 48 MB), each in a process of its own.
  while IFS='|' read -r name want; do
    name="${name% }"; want="${want# }"
    got="$(./build/nupnx_test.exe big "$(W "$T/set/big/$name")" | tr -d '\r')"
    line="${got% | * | *}"; rest="${got#"$line | "}"; secs="${rest% | *}"; mb="${rest#* | }"
    if [ "$line" = "$want" ] && awk "BEGIN{exit !($secs < 0.5 && $mb < 48)}"; then ok "$name: $line, $secs s, $mb MB"
    else bad "$name: wanted [$want] in under 0.5 s and 48 MB, got [$got]"; fi
  done < "$T/set/big/expect.txt"
else
  bad "build/nupnx_test.exe is missing (tools\\build_nupnx.bat builds it)"
fi

echo "2. a folder of such files is searched, with no console keys at all"
conf set/good ryujinx
NSWHOME_LOG=1 scan scan_good all
expect "full.nup" "$(lib full.nup titleId) | $(lib full.nup name) | $(lib full.nup publisher) | $(lib full.nup version) | $(lib full.nup packed) | $(lib full.nup error)" "$N1 | Juego Completo | Pub Full | 1.0.0 | 3 | "
expect "full.nx" "$(lib full.nx titleId) | $(lib full.nx name) | $(lib full.nx publisher) | $(lib full.nx version) | $(lib full.nx packed) | $(lib full.nx error)" "$X1 | NX Completo | Pub NX | 1.0.0 | 4 | "
expect "id-zero.nup: listed by its title, and no icon file written under an empty id" "$(lib id-zero.nup name) | $(lib id-zero.nup titleId) | $(ls -a "$T/data/icons" | grep -c '^\.jpg$')" "Zero Id |  | 0"
expect "shifted.nup (the packer's numbering, one too low)" "$(lib shifted.nup name) | $(lib shifted.nup publisher) | $(lib shifted.nup version)" "Juego Completo | Pub Full | 1.0.0"
expect "nacp-only.nup, nacp-only.nx" "$(lib nacp-only.nup name) | $(lib nacp-only.nup version) | $(lib nacp-only.nx name) | $(lib nacp-only.nx publisher)" "Nacp ES | 4.5.6 | Nacp ES | Pub ES"
expect "id-only.nup, bare.nx: the file's name (.nx is a letter shorter than the others)" "$(lib id-only.nup titleId) | $(lib id-only.nup name) | $(lib bare.nx titleId) | $(lib bare.nx name)" "$N6 | id-only | $X3 | bare"
expect "source-name.nup: the name of the dump it was made from" "$(lib source-name.nup name)" "Dumped Name [v0]"
expect "bundle.nup, bundle.nx: the version of the newest content inside" "$(lib bundle.nup version) | $(lib bundle.nx version)" "1.2.0 | 1.1.0"
expect "the library lists full.nup" "$(listed $N1 ryujinx)" "Juego Completo ($N1)"
expect "... and bundle.nx" "$(listed $X2 ryujinx)" "Bundle NX ($X2)"
# Issue #27: updates that start without a base are games (Lichii boots them); a patch alone is not.
expect "update-only.nup (standalone) is listed" "$(lib update-only.nup name) | $(listed $N9 ryujinx)" "Only Update | Only Update ($N9)"
expect "an update with its own ExeFS and DLC, name off ASCII, is listed" "$(listed 0400f00000110000 ryujinx)" "Pokémon Pokopia (0400f00000110000)"
expect "an NX of an update alone and a standalone-update NX are listed" "$(listed 0400f100000d0000 ryujinx) | $(listed 0400f100000e0000 ryujinx)" "Mario Kart World (0400f100000d0000) | Standalone NX (0400f100000e0000)"
expect "patch-only.nup holds no game: read, and not listed" "$(lib patch-only.nup name) | $(listed 0400f00000120000 ryujinx)" "Patch Only | (not listed)"
expect "exefs-patch.nup (an ExeFS, no standalone mark) is no game" "$(listed 0400f00000130000 ryujinx)" "(not listed)"
expect "a base beats a standalone update of its id that sorts first (NUP, NX)" "$(listed 0400f00000140000 ryujinx) | $(listed 0400f100000f0000 ryujinx)" "Twin Base (0400f00000140000) | Twin NX Base (0400f100000f0000)"
# Issue #30: a game's options say the version it runs as: its newest update file's, not the base's.
rows 0400f00000170000 ryujinx
expect "a base 1.0.0 with update files 1.0.2 and 1.0.15: listed, and its options say 1.0.15" \
  "$(grep -a '^# ' "$T/rows.txt" 2>/dev/null | head -1 | sed 's/^# //; s/ with .*$//' | tr -d '\r') | $(grep -a '^# subtitle' "$T/rows.txt" 2>/dev/null | cut -f2 | tr -d '\r')" \
  "Upgraded (0400f00000170000) | Versión: 1.0.15"
expect "... and so does its information page" "$(grep -av '^Datos de actualización' "$T/rows.txt" 2>/dev/null | grep -a $'^[^\t]*\t[a-z]*\tVersión\t' | head -1 | cut -f4 | tr -d '\r')" "1.0.15"
nsw "$EXE" --no-setup --shot "content+0400f00000170000+ryujinx" "$(W "$T/shots/version_from_update.png")" || bad "content: exit $?"
expect "a base with no update file keeps its own version" "$(rows 0400f00000140000 ryujinx; grep -a '^# subtitle' "$T/rows.txt" 2>/dev/null | cut -f2 | tr -d '\r')" "Versión: 1.0.0"
SL="$T/data/scan.log"
has "scan.log: one line per file" "$(cat "$SL" 2>/dev/null)" "patch-only.nup | nup | skipped: updates/DLC only"
has "scan.log: an added container" "$(cat "$SL" 2>/dev/null)" "| nx | added: title id 0400f100000d0000, version 1.8.0, \"Mario Kart World\""
has "scan.log: the standalone update is the duplicate" "$(cat "$SL" 2>/dev/null)" "Twin + Update 1.0.1.nup | nup | skipped: duplicate of "
has "scan.log: summary" "$(cat "$SL" 2>/dev/null)" "summary | "

expect "icons: the default one (the menu is in Spanish), as the file has it" "$(icon $N1) $(iconkind $N1) | $(icon $X1) $(iconkind $X1)" "FDEF ffd8fffe | XFDEF ffd8fffe"
expect "a PNG icon is kept as PNG" "$(icon $N7) $(iconkind $N7) | $(icon $XPNG) $(iconkind $XPNG)" "PNGDEF 89504e47 | XPNG 89504e47"
cp "$LIB" "$T/lib_first.json"
scan scan_good_again all
if cmp -s "$LIB" "$T/lib_first.json"; then ok "a second search (from the cache) writes the same cache"; else bad "the cache changed on a second search"; fi

echo "3. titles and icons follow the menu's language, still without keys"
LANGUAGE=JPja conf set/good ryujinx
scan scan_good_ja all
expect "Japanese: full.nup" "$(lib full.nup name) | $(icon $N1) | $(lib full.nup iconLang)" "フルゲーム | FJA | 2"
expect "Japanese: full.nx" "$(lib full.nx name) | $(icon $X1)" "フルNX | XFJA"
expect "Japanese: tags.nup (\"JA\" in capitals)" "$(lib tags.nup name)" "大文字"
LANGUAGE=EUit conf set/good ryujinx
scan scan_good_it all
expect "Italian (no title of its own): the file's default, and its default icon" "$(lib full.nup name) | $(icon $N1) | $(lib full.nx name) | $(icon $X1)" "Full Game | FDEF | Full NX | XFDEF"
expect "Italian: nacp-only.nup, the eighth title of its NACP" "$(lib nacp-only.nup name)" "Nacp IT"
LANGUAGE=USen conf set/good ryujinx
scan scan_good_en all
expect "English: tags.nup (\"en\" stands for en-us), loc-only.nup" "$(lib tags.nup name) | $(lib loc-only.nup name)" "English Any | Loc EN"
conf set/good ryujinx
scan scan_good_es all
expect "back in Spanish" "$(lib full.nup name) | $(icon $N1) | $(lib tags.nup name)" "Juego Completo | FDEF | Default T"

echo "4. damaged files, and the wrong content under the right name"
conf set/bad ryujinx
NSWHOME_LOG=1 scan scan_bad all; expect "exit code" "$?" "0"
has "scan.log: a damaged container is listed as unreadable" "$(cat "$T/data/scan.log" 2>/dev/null)" "added, unreadable ("
expect "a table of contents that does not match its hash" "$(lib toc-hash.nup error) | $(lib toc-hash.nup name) | $(lib toc-hash.nup packed)" "BAD_FORMAT | toc-hash | 3"
expect "a file cut short" "$(lib cut.nup error) | $(lib cut.nx error)" "BAD_FORMAT | BAD_FORMAT"
expect "a later version of each format" "$(lib version-2.nup error) | $(lib minor-9.nx error) | $(lib minor-9.nx packed)" "UNSUPPORTED | UNSUPPORTED | 4"
expect "metadata that points past the end: still a game, by its file's name" "$(lib meta-past-end.nup titleId) | $(lib meta-past-end.nup name) | $(lib meta-past-end.nup error)" "$N1 | meta-past-end | "
expect "an icon that says it is 60000 pixels wide is not kept" "$(lib icon-claims-huge.nup name) | $(icon 0400f000000e0000)" "Bomb | "
expect "an empty file called .nup is no dump" "$(lib empty.nup error)" "none"
conf set/names ryujinx
scan scan_names all; expect "exit code" "$?" "0"
expect "a file called .nx that is something else is left alone" "$(lib notes.nx name) | $(lib not-a-nup.nup name)" "none | none"
expect "a NUP under the name of an .nsp, an NX under that of an .xci: read by what they are" "$(lib nup-inside.nsp name) | $(lib nup-inside.nsp packed) | $(lib nx-inside.xci name) | $(lib nx-inside.xci packed)" "Inside Nsp | 3 | Inside Xci | 4"
rm -f "$LIB" "$T/data/content.json"
KEYS=yes conf set/names ryujinx
scan scan_names_keys all
expect "the same with the console keys set up" "$(lib notes.nx name) | $(lib nup-inside.nsp name) | $(lib nx-inside.xci name)" "none | Inside Nsp | Inside Xci"
conf set/fuzz ryujinx
scan scan_fuzz; expect "$FUZZ randomly damaged files searched: exit code" "$?" "0"

echo "5. which emulator starts such a game (one emulator configured, no keys)"
# kind, then whether it starts full.nup and full.nx
while read -r emu nup nx; do
  for case in "nup:$nup" "nx:$nx"; do
    game=${case%%:*}; want=${case##*:}
    conf one/full_$game $emu
    got="$(start)"
    if [ "$want" = yes ]; then has "$emu, .$game" "$got" "full.$game"; else expect "$emu, .$game: not started" "$got" ""; fi
    [ "$want" = no ] && expect "... and nothing is changed" "$(q "c['perGame']")" "{}"
  done
done <<'TABLE'
lichii yes yes
eglantine yes no
eden no no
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
conf one/full_nup lichii
has "Lichii is started as the yuzu family is" "$(start)" "lichii.exe\" -f -g"
conf one/full_nup eglantine
has "Eglantine too" "$(start)" "eglantine.exe\" -f -g"
conf one/full_nup ryujinx; start > /dev/null; keep refused_ryujinx_nup
has "Ryujinx, a .nup: the box says why" "$(said)" "Ryujinx $NUPNO"
has "... and who opens such files" "$(said)" "Emuladores que sí los abren: Lichii, Eglantine."
hasnot "... and does not tell anyone to decompress it" "$(said)" "descomprimir"
conf one/full_nx ryujinx; start > /dev/null; keep refused_ryujinx_nx
has "Ryujinx, an .nx: the box says why" "$(said)" "Ryujinx $NXNO"
has "... and who opens such files" "$(said)" "Emuladores que sí los abren: Lichii."
hasnot "... and does not tell anyone to decompress it" "$(said)" "descomprimir"
expect "the cache keeps what kind of file it is" "$(lib full.nx packed)" "4"

echo "6. another configured emulator opens it: it is offered, and becomes the game's own"
conf one/full_nup ryujinx,lichii
expect "Ryujinx is the default, Lichii is there: asked first, nothing started" "$(start)" ""
keep offer_lichii_nup
has "... the question" "$(said)" "Quieres iniciar este juego con Lichii a partir de ahora"
has "... after the reason" "$(said)" "Ryujinx $NUPNO"
expect "... nothing changed by asking" "$(q "c['perGame']")" "{}"
conf one/full_nup ryujinx,lichii
expect "Cancel: not started" "$(start "LEFT@70,A@80")" ""
expect "... and no choice kept" "$(q "c['perGame']")" "{}"
conf one/full_nup ryujinx,lichii
has "Accept: started with Lichii" "$(start "A@80")" "lichii.exe\" -f -g"
expect "... which is now the game's own emulator" "$(q "c['perGame']")" "{'$N1': 'lichii'}"
has "the next start goes straight to it" "$(start)" "lichii.exe\" -f -g"
conf one/full_nx ryujinx,lichii
has "an .nx, Ryujinx and Lichii: Lichii after accepting" "$(start "A@80")" "lichii.exe"
conf one/full_nup ryujinx,eglantine
has "a .nup, Ryujinx and Eglantine: Eglantine after accepting" "$(start "A@80")" "eglantine.exe"
conf one/full_nx ryujinx,eglantine
expect "an .nx, Ryujinx and Eglantine: neither opens it, nothing to offer" "$(start "A@80")" ""
has "... and the box names the one that does" "$(said)" "Emuladores que sí los abren: Lichii."
expect "... no choice kept" "$(q "c['perGame']")" "{}"
conf one/full_nx eglantine,lichii
expect "an .nx, Eglantine the default and Lichii there: asked first" "$(start)" ""
has "... why" "$(said)" "Eglantine $NXNO"
conf one/full_nx ryujinx,citron,lichii
has "an emulator known to open it is offered before one that only may (Citron sorts first)" "$(start "A@80")" "lichii.exe"
conf one/full_nup lichii,ryujinx $N1=ryujinx
expect "the game's own emulator is the one that counts (Ryujinx; the default is Lichii)" "$(start)" ""
conf one/full_nup ryujinx,lichii $N1=lichii
has "... and the other way round" "$(start)" "lichii.exe"

echo "7. a game's options: the emulators that do not open its file say so; its information"
conf one/full_nup ryujinx,lichii,eglantine,eden
rows $N1 lichii
expect "a .nup: Ryujinx's row" "$(note "*" Ryujinx)" "Ryujinx $NUPNO"
expect "... Eden's" "$(note "*" Eden)" "Eden $NUPNO"
expect "... Lichii's, Eglantine's" "$(note "*" Lichii) | $(note "*" Eglantine)" "(none) | (none)"
expect "its information: version, publisher, id (of the second console)" "$(field "*" Versión value) | $(field "*" Editor value) | $(field "*" "Id. del programa" value)" "1.0.0 | Pub Full | $N1"
expect "... a program of the second console (its id is 04...)" "$(field "*" "Tipo de programa" value)" "Programa de Switch 2"
conf one/full_nx ryujinx,lichii,eglantine
rows $X1 lichii
expect "an .nx: Ryujinx's row, Eglantine's row, Lichii's row" "$(note "*" Ryujinx) | $(note "*" Eglantine) | $(note "*" Lichii)" "Ryujinx $NXNO | Eglantine $NXNO | (none)"

echo "8. updates and DLC: what is inside a container is the emulator's affair"
conf one/bundle_nup lichii
rows $N8 lichii
expect "bundle.nup: the two rows say where they are" "$(field "*" "Datos de actualización" value) | $(field "*" "Gestionar contenido descargable" value)" "En el archivo | En el archivo"
has "... the page of updates says what the file is" "$(grep -a "^Datos de actualización" "$T/rows.txt")" "$INSIDE"
expect "... and its version, with the file's name" "$(field "Datos de actualización" Versión value) | $(note "Datos de actualización" Versión)" "1.2.0 | bundle.nup"
expect "... with nothing to choose" "$(field "Datos de actualización" "Sin actualizar" value) | $(choices "Datos de actualización") | $(choices "Gestionar contenido descargable")" "(no such row) | 0 | 0"
has "... the page of DLC the same" "$(grep -a "^Gestionar contenido descargable" "$T/rows.txt")" "$INSIDE"
conf one/bundle_nx lichii
rows $X2 lichii
expect "bundle.nx: the same" "$(field "*" "Datos de actualización" value) | $(field "*" "Gestionar contenido descargable" value) | $(field "Datos de actualización" Versión value)" "En el archivo | En el archivo | 1.1.0"
conf one/full_nup lichii
rows $N1 lichii
expect "full.nup, nothing but the game inside: the rows say so" "$(field "*" "Datos de actualización" value) | $(field "*" "Gestionar contenido descargable" value)" "Sin actualizar | Ninguno"
if [ -x build/content_test.exe ]; then
  ./build/content_test.exe detect "$(W "$T/empty")" "$(W "$T/content_probe.json")" "$(W "$T/one/bundle_nup")" | tr -d '\r' > "$T/detect.txt"
  expect "content.cpp, no keys: bundle.nup is a game, two updates and two DLC" "$(grep -c "^    game " "$T/detect.txt") $(grep -c "^    update " "$T/detect.txt") $(grep -c "^    dlc " "$T/detect.txt") | $(grep -c "^    a game$" "$T/detect.txt")" "1 2 2 | 1"
else
  bad "build/content_test.exe is missing (tools\\build_content.bat builds it)"
fi
# The game as a plain dump, with a loose update beside it and the same game as a .nup (which
# has an update of its own inside): the loose update is on offer, the container's is not.
rm -f "$LIB" "$T/data/content.json"
KEYS=yes conf one/plain_upd_box lichii
rows $PLAIN lichii
expect "a plain dump beside a container: the loose update is on offer" "$(note "Datos de actualización" "Versión 1.0.0")" "plain [UPD].nsz"
expect "... the container's own update is not" "$(field "Datos de actualización" "Versión 9.0.0" value)" "(no such row)"
hasnot "... and the page is the usual one" "$(cat "$T/rows.txt")" "$INSIDE"
expect "... its information: a program of the first console" "$(field "*" "Tipo de programa" value)" "Programa de Switch"
# The same after a version that knows no containers (0.2.0) has rewritten content.json: it
# drops their kind ("packed") from the entries. They are read again, not taken for dumps.
python - "$(W "$T/data/content.json")" <<'PY'
import json, sys
d = json.load(open(sys.argv[1], encoding="utf-8"))
n = 0
for v in d.values():
    if v.get("packed", 0) > 2:
        del v["packed"]
        n += 1
assert n, "no container in content.json"
json.dump(d, open(sys.argv[1], "w", encoding="utf-8"), indent=1)
PY
rows $PLAIN lichii
expect "content.json rewritten by 0.2.0: the container's own update is still not offered" "$(field "Datos de actualización" "Versión 9.0.0" value) | $(note "Datos de actualización" "Versión 1.0.0")" "(no such row) | plain [UPD].nsz"
kinds() {
python - "$(W "$T/data/content.json")" "$1" <<'PY'
import json, sys
d = json.load(open(sys.argv[1], encoding="utf-8"))
print(sorted(v.get("packed", 0) for k, v in d.items() if k.lower().replace('/', '\\').split('\\')[-1] == sys.argv[2]))
PY
}
expect "... the entry is a container's again; a file called .nx that is none has no entry" "$(kinds boxed.nup) | $(kinds notes.nx)" "[3] | []"
# The game as a container only, with the loose update of the plain dump beside it: not on offer
# (it is a patch of the encrypted game, which a container does not hold).
rm -f "$LIB" "$T/data/content.json"
KEYS=yes conf one/box_upd lichii
rows $PLAIN lichii
expect "a container with a loose update beside it: nothing is offered into it" "$(note "Datos de actualización" "Versión 1.0.0") | $(field "*" "Datos de actualización" value)" "(no such row) | En el archivo"
has "... and the page says what the file is" "$(grep -a "^Datos de actualización" "$T/rows.txt")" "$INSIDE"
mkdir -p "$T/appdata/lichii/config"
: > "$T/qt_before.txt"; [ -f "$T/appdata/lichii/config/qt-config.ini" ] && cp "$T/appdata/lichii/config/qt-config.ini" "$T/qt_before.txt"
has "... it starts" "$(start)" "boxed.nup"
hasnot "... and the emulator is not pointed at the loose update's folder" "$(cat "$T/appdata/lichii/config/qt-config.ini" 2>/dev/null)" "box_upd"

echo "9. one game in several forms is one game: the plain dump first, then .nup, then .nx"
rm -f "$LIB" "$T/data/content.json"
KEYS=yes conf one/all3 ryujinx
has "plain.nsp, boxed.nup, boxed.nx, with Ryujinx: started, with the .nsp" "$(start)" "plain.nsp"
has "... and there is no second tile" "$(PRE="RIGHT@4," start)" "plain.nsp"
expect "all three were read" "$(lib plain.nsp titleId) | $(lib boxed.nup titleId) | $(lib boxed.nx titleId)" "$PLAIN | $PLAIN | $PLAIN"
rm -f "$LIB" "$T/data/content.json"
conf one/boxes lichii
has "boxed.nup and boxed.nx, with Lichii: the .nup" "$(start)" "boxed.nup"
has "... and there is no second tile" "$(PRE="RIGHT@4," start)" "boxed.nup"
expect "... listed under the .nup's title" "$(listed $PLAIN lichii)" "Boxed Nup ($PLAIN)"
rm -f "$LIB" "$T/data/content.json"
conf one/all3 lichii
expect "without keys the plain dump cannot be read (it is a tile by its file's name) and the container is listed beside it" "$(listed $PLAIN lichii) | $(lib plain.nsp name)" "Boxed Nup ($PLAIN) | none"

echo "10. play time is kept under the second console's id"
conf show lichii
first="$(start)"
conf show lichii
python - "$(W "$CFG")" "$N7" <<'PY'
import json, sys
c = json.load(open(sys.argv[1], encoding='utf-8'))
c["played"] = {c["users"][0]["id"] + "/" + sys.argv[2]: {"last": "2026-11-20T10:00:00Z", "seconds": 7260}}
json.dump(c, open(sys.argv[1], "w", encoding="utf-8"), ensure_ascii=False, indent=1)
PY
hasnot "the first tile is another game" "$first" "png.nup"
has "the game last played, under 0400..., moves to the front" "$(start)" "png.nup"
# Starting a game saves its "last played" time at once (issue #17), so only the seconds are kept as they were.
has "... and its time stays in the configuration" "$(q "[(k, v['seconds']) for k, v in c['played'].items()]")" "/$N7', 7260)"

echo "11. the pictures to look at, and every new text has a translation (src/lang_strings.inc holds all 16 columns)"
export NSWHOME_LANGMISS="$(W "$T/missing.txt")"
conf show lichii
export NSWHOME_SHOTSIZE=1920x1080
nsw "$EXE" --no-setup --shot home "$(W "$T/shots/library_es.png")" || bad "library: exit $?"
nsw "$EXE" --no-setup --shot all "$(W "$T/shots/library_all_es.png")" || bad "library: exit $?"
nsw "$EXE" --no-setup --shot lang:USen:home "$(W "$T/shots/library_en.png")" || bad "library: exit $?"
nsw "$EXE" --no-setup --shot lang:USen:all "$(W "$T/shots/library_all_en.png")" || bad "library: exit $?"
nsw "$EXE" --no-setup --shot lang:JPja:all "$(W "$T/shots/library_all_ja.png")" || bad "library: exit $?"
conf one/full_nup ryujinx; start "" lang:USen:home > /dev/null; keep en_refused_nup
conf one/full_nup ryujinx; start > /dev/null; keep es_refused_nup
conf one/full_nx ryujinx,lichii; start > /dev/null; keep es_offer_nx
conf one/full_nx ryujinx; start "" lang:USen:home > /dev/null; keep en_refused_nx
conf one/full_nx ryujinx,lichii; start "" lang:USen:home > /dev/null; keep en_offer_nx
conf one/bundle_nup lichii
nsw "$EXE" --no-setup --shot "content-upd+$N8+lichii" "$(W "$T/shots/es_update_page.png")" || bad "content-upd: exit $?"
nsw "$EXE" --no-setup --shot "lang:USen:content-upd+$N8+lichii" "$(W "$T/shots/en_update_page.png")" || bad "content-upd: exit $?"
nsw "$EXE" --no-setup --shot "lang:USen:content+$N8+lichii" "$(W "$T/shots/en_options_rows.png")" || bad "content: exit $?"
conf one/full_nx ryujinx,lichii,eglantine
for n in 0 9; do nsw "$EXE" --no-setup --shot "lang:USen:options-in-$n" "$(W "$T/shots/en_options_$n.png")" || bad "options: exit $?"; done
unset NSWHOME_LANGMISS NSWHOME_SHOTSIZE
if [ -f "$T/missing.txt" ]; then
  miss="$(grep -a -i -E "NUP|NX \(|lleva dentro|En el archivo|Eglantine" "$T/missing.txt")"
  expect "texts drawn with no line in the table" "$miss" ""
else
  ok "nothing drawn was missing from the table"
fi

echo
echo "pictures: $(W "$T/shots")"
[ $fails = 0 ] && echo "ALL OK" || echo "FAILURES: $fails"
exit $fails
