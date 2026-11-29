#!/bin/bash
# Checks "Transferir datos de guardado" (issue #25): one game's save COPIED from one emulator
# profile to another, in the same emulator or across the Ryujinx and yuzu families (emudata.cpp:
# FindGameSave, CopyGameSave, RestoreGameSave; ui.cpp: ScTransfer and the pages after it), end to
# end and offscreen:
#   bash tools/savexfer_test.sh
# Everything is made here, in a folder of the temporary directory: the "emulators" are empty
# program files (Ryujinx.exe, eden.exe), their profile lists are made up (tools/savexfer_fake.py),
# and the saves are in NSW-Home's stand-in folders (<data>\standin\<emulator>, what a test run
# reads instead of an emulator's data). Nothing of this PC's emulators or of the real data folder
# is read or written. The "running emulator" is a copy of Windows' ping.exe given the emulator's
# program name, started from the test folder.
#   EXE=<program>   the build to test (default build/dev.exe)
#   T=<folder>      where to work (default: nswhome_savexfer_test in the temporary directory; emptied first)
cd "$(dirname "$0")/.."
EXE=${EXE:-./build/dev.exe}
T=${T:-${TMPDIR:-/tmp}/nswhome_savexfer_test}
rm -rf "$T"
mkdir -p "$T/data" "$T/appdata/Ryujinx/system" "$T/games" "$T/keys" "$T/empty" "$T/keep"
W() { cygpath -w "$1"; }
export NSWHOME_DATA="$(W "$T/data")" NSWHOME_EMUDATA="$(W "$T/appdata")"
unset NSWHOME_LIVE DOCKSIDE_LIVE NSWHOME_LANGMISS NSWHOME_A11Y_LOG DOCKSIDE_A11Y_LOG
CFG="$T/data/config.json"
nsw() { USERPROFILE="$(W "$T/empty")" LOCALAPPDATA="$(W "$T/empty")" ProgramFiles="$(W "$T/empty")" "$@"; }
fails=0
ok() { echo "  ok   $1"; }
bad() { echo "  FAIL $1"; fails=$((fails+1)); }
expect() { if [ "$2" = "$3" ]; then ok "$1: $(echo "$3" | head -1)"; else bad "$1: wanted [$3], got [$2]"; fi; }
has() { if echo "$2" | grep -qF -- "$3"; then ok "$1: $3"; else bad "$1: wanted [$3] in [$2]"; fi; }
hasnot() { if echo "$2" | grep -qF -- "$3"; then bad "$1: [$3] in [$2]"; else ok "$1"; fi; }
FAKE() { python tools/savexfer_fake.py "$@"; }

GA=0100abcd12340000
python tools/make_fake_nsp.py "$T/games/a.nsp" "$T/keys" $GA "0=Game A|Pub" "6=Juego A|Pub" >/dev/null
for f in "$T/emu/Ryujinx/Ryujinx.exe" "$T/emu/Eden/eden.exe"; do mkdir -p "$(dirname "$f")"; : > "$f"; done
RA=1111111111111111aaaaaaaaaaaaaaaa; RB=2222222222222222bbbbbbbbbbbbbbbb; RC=2323232323232323cccccccccccccccc
EA=3333333333333333aaaaaaaaaaaaaaaa; EB=4444444444444444bbbbbbbbbbbbbbbb
FAKE ryuprofiles "$(W "$T/appdata/Ryujinx/system/Profiles.json")" $RA=RyuAna $RB=RyuBea $RC=RyuCel
echo '{"game_dirs": [], "show_console": false, "check_updates_on_start": false}' > "$T/appdata/Ryujinx/Config.json"
FAKE edenprofiles "$(W "$T/appdata/eden")" $EA=EdenAna $EB=EdenBea
python - "$(W "$T")" $GA <<'PY'
import json, os, sys
t, ga = sys.argv[1:3]
c = {"dark": False, "clock24": True, "sounds": False, "swapAB": False, "fullscreen": True, "identical": True,
     "setupDone": True, "friendsAsked": True, "monitor": -1, "captureKey": "PrintScreen", "emuIdent": 1, "menuStyle": 2,
     "defaultEmu": "eden", "currentUser": 0,
     "users": [{"id": "00000000000000010000000000000000", "name": "Dani", "friendCode": "123456789012"}],
     "title": "", "ownFirmware": "", "ownKeys": os.path.join(t, "keys"), "pcGames": [],
     "gameDirs": [os.path.join(t, "games")],
     "emulators": {"eden": os.path.join(t, "emu", "Eden", "eden.exe"), "ryujinx": os.path.join(t, "emu", "Ryujinx", "Ryujinx.exe")},
     "perGame": {}, "console": {"system.language": "EUes"}, "played": {}}
json.dump(c, open(os.path.join(t, "data", "config.json"), "w", encoding="utf-8"), ensure_ascii=False, indent=1)
PY
RYU="$T/data/standin/ryujinx"; EDEN="$T/data/standin/eden"
rsave() { echo "$RYU/bis/user/save/$1"; }
esave() { echo "$EDEN/nand/user/save/0000000000000000/$(python -c "print(bytes.fromhex('$1')[::-1].hex().upper())")/${GA^^}"; }
tree() { FAKE tree "$(W "$1")" | tr -d '\r'; }
said() {
    rm -f "$T/say.log"
    NSWHOME_A11Y_LOG="$(W "$T/say.log")" nsw "$EXE" --no-setup --shotseq "a11y:tts=on:$1" "" "${2:-30}" "${3:-}" || bad "$1: exit $?"
    [ -f "$T/say.log" ] && cut -f2- "$T/say.log" | tr -d '\r' | tr '\n' ' '
}
# The Transfer page from Data management: "Copiar los datos de un programa a otro perfil", the game.
OPEN="DOWN@10,DOWN@20,DOWN@30,DOWN@40,A@60,A@80,A@100"
FAKE ryusave "$(W "$RYU")" 1 $GA $RA "ryu-ana"
FAKE ryusave "$(W "$RYU")" 2 $GA $RB "ryu-bea"
FAKE edensave "$(W "$EDEN")" $GA $EA "eden-ana-longer"

# xfer <source> <target> <overwrite> [state]: picks the source and the target by their places in
# the two lists and confirms (when the target has data, the box starts on Cancel: one step right
# first). What the screen reader said is left in $SAID.
xfer() {
    local t=110 s="$OPEN" i state=settings-in-data
    if [ -n "$4" ]; then state=$4; s="A@5"; t=40; fi
    for i in $(seq 1 $1); do s="$s,DOWN@$t"; t=$((t + 8)); done
    t=$((t + 10)); s="$s,A@$t"; t=$((t + 20))
    for i in $(seq 1 $2); do s="$s,DOWN@$t"; t=$((t + 8)); done
    t=$((t + 10)); s="$s,A@$t"; t=$((t + 30))
    [ "$3" = 1 ] && { s="$s,RIGHT@$t"; t=$((t + 10)); }
    s="$s,A@$t"
    SAID="$(said $state $((t + 90)) "$s")"
}
# The lists: sources (profiles with a save of the game, Ryujinx's then Eden's) and targets (every
# other profile, in the same order).
#   sources at the start:  0 RyuAna, 1 RyuBea, 2 EdenAna
cp -r "$RYU" "$T/keep/ryu0"; cp -r "$EDEN" "$T/keep/eden0"
EA0="$(tree "$(esave $EA)")"

echo "1. the lists, and Cancel"
xfer 2 0 0 # EdenAna -> RyuAna, who has a save: the box starts on Cancel, A takes it
has "sources: Ryujinx's profiles with a save" "$SAID" "Copiar desde. Ryujinx  ·  RyuAna"
has "... Eden's" "$SAID" "Eden  ·  EdenAna"
hasnot "... not a profile without one" "$(said settings-in-data 200 "$OPEN,DOWN@130,DOWN@140,DOWN@150")" "EdenBea"
has "targets: every other profile, those without a save too" "$(said settings-in-data 220 "$OPEN,DOWN@130,DOWN@140,A@160,DOWN@180,DOWN@190,DOWN@200")" "EdenBea"
has "overwriting is warned of, with the size and time of what is there" "$SAID" "El perfil de destino ya tiene datos ("
has "... a backup is promised" "$SAID" "Antes se guarda una copia de seguridad en NSW-Home."
has "... and games that keep the profile in their data are warned of" "$SAID" "Algunos programas guardan el perfil"
expect "Cancel changes nothing (Ryujinx)" "$(tree "$RYU")" "$(tree "$T/keep/ryu0")"
expect "... (Eden)" "$(tree "$EDEN")" "$(tree "$T/keep/eden0")"
hasnot "... and makes no backup" "$(ls "$T/data")" "save-backups"

echo "2. yuzu -> yuzu: EdenAna -> EdenBea, who has none (the folder is made)"
#   targets for EdenAna: 0 RyuAna, 1 RyuBea, 2 RyuCel, 3 EdenBea
xfer 2 3 0
has "said" "$SAID" "Datos copiados:"
has "... the source untouched" "$SAID" "Los datos de origen no se han tocado."
expect "EdenBea's save is EdenAna's, size file and all" "$(tree "$(esave $EB)")" "$EA0"
expect "EdenAna's is as it was" "$(tree "$(esave $EA)")" "$EA0"
expect "nothing to back up: no backup kept" "$(find "$T/data/save-backups" -name save 2>/dev/null | wc -l | tr -d ' ')" "0"
expect "Ryujinx untouched" "$(tree "$RYU")" "$(tree "$T/keep/ryu0")"

echo "3. Ryujinx -> Ryujinx, a save there already: RyuAna -> RyuBea"
#   targets for RyuAna: 0 RyuBea, 1 RyuCel, 2 EdenAna, 3 EdenBea
cp "$(rsave 0000000000000002)/ExtraData0" "$T/keep/extra2"
xfer 0 0 1
has "said" "$SAID" "Datos copiados:"
has "... with where the backup is" "$SAID" "Copia de seguridad de los datos anteriores:"
expect "RyuBea's committed files are RyuAna's" "$(cat "$(rsave 0000000000000002)/0/save.bin")" "ryu-ana"
expect "... and its working copy" "$(cat "$(rsave 0000000000000002)/1/save.bin")" "ryu-ana"
if cmp -s "$(rsave 0000000000000002)/ExtraData0" "$T/keep/extra2"; then ok "its ExtraData (whose save it is) stays"; else bad "its ExtraData changed"; fi
expect "RyuAna's is as it was" "$(tree "$(rsave 0000000000000001)")" "$(tree "$T/keep/ryu0/bis/user/save/0000000000000001")"
B="$(ls -d "$T/data/save-backups/ryujinx/$RB/$GA"/*/save 2>/dev/null | head -1)"
expect "a backup of RyuBea's whole save was kept" "$(tree "$B")" "$(tree "$T/keep/ryu0/bis/user/save/0000000000000002")"
expect "the index is as it was" "$(tree "$RYU/bis/system")" "$(tree "$T/keep/ryu0/bis/system")"

echo "4. Ryujinx, a profile with no save of the game: none is made, the page says what to do"
cp -r "$RYU" "$T/keep/ryu1"
xfer 0 1 0
has "said" "$SAID" "Inícialo una vez con este perfil en el emulador"
expect "nothing changed in Ryujinx's folder" "$(tree "$RYU")" "$(tree "$T/keep/ryu1")"

echo "5. Ryujinx -> yuzu: RyuAna -> EdenAna (who has a save)"
cp "$(esave $EA)/.yuzu_save_size" "$T/keep/size_ea"
xfer 0 2 1
has "said" "$SAID" "Datos copiados:"
expect "EdenAna's save.bin is RyuAna's committed one" "$(cat "$(esave $EA)/save.bin")" "ryu-ana"
if cmp -s "$(esave $EA)/.yuzu_save_size" "$T/keep/size_ea"; then ok "EdenAna keeps her own size file"; else bad "EdenAna's size file changed"; fi
expect "no Ryujinx folders or ExtraData came along: only the two files" "$(ls -A "$(esave $EA)" | tr '\n' ' ')" ".yuzu_save_size save.bin "
expect "a backup of EdenAna's save" "$(cat "$T/data/save-backups/eden/$EA/$GA"/*/save/save.bin)" "eden-ana-longer"

echo "6. yuzu -> Ryujinx: EdenBea -> RyuBea"
#   sources now: 0 RyuAna, 1 RyuBea, 2 EdenAna, 3 EdenBea; targets for EdenBea: 0 RyuAna, 1 RyuBea, 2 RyuCel, 3 EdenAna
sleep 1 # (backups are named by the second)
xfer 3 1 1
has "said" "$SAID" "Datos copiados:"
expect "RyuBea's committed files are EdenBea's (EdenAna's from step 2)" "$(cat "$(rsave 0000000000000002)/0/save.bin")" "eden-ana-longer"
expect "... and its working copy" "$(cat "$(rsave 0000000000000002)/1/save.bin")" "eden-ana-longer"
expect "the yuzu family's size file is not put in a Ryujinx save" "$(ls -A "$(rsave 0000000000000002)/0" | tr '\n' ' ')" "save.bin "
if cmp -s "$(rsave 0000000000000002)/ExtraData0" "$T/keep/extra2"; then ok "its ExtraData stays"; else bad "its ExtraData changed"; fi
expect "two backups of RyuBea's save now" "$(ls "$T/data/save-backups/ryujinx/$RB/$GA" | wc -l | tr -d ' ')" "2"

echo "7. restoring a backup: the newest (RyuBea before step 6), after backing up what she has now"
sleep 1
REST="DOWN@10,DOWN@20,DOWN@30,DOWN@40,A@60,DOWN@75,DOWN@85,A@100"
has "the list of backups" "$(said settings-in-data 140 "$REST")" "Restaurar una copia de seguridad. "
SAID="$(said settings-in-data 260 "$REST,A@125,RIGHT@150,A@160")"
has "said" "$SAID" "Copia de seguridad restaurada."
expect "RyuBea's committed files are back to what they were before step 6" "$(cat "$(rsave 0000000000000002)/0/save.bin")" "ryu-ana"
expect "... and the working copy" "$(cat "$(rsave 0000000000000002)/1/save.bin")" "ryu-ana"
expect "what she had was backed up first: three backups" "$(ls "$T/data/save-backups/ryujinx/$RB/$GA" | wc -l | tr -d ' ')" "3"

echo "8. an emulator running: refused, nothing changed"
cp -r "$EDEN" "$T/keep/eden2"
cp /c/Windows/System32/PING.EXE "$T/emu/Eden/eden.exe"
"$T/emu/Eden/eden.exe" -n 60 127.0.0.1 >/dev/null 2>&1 &
PING_PID=$!
xfer 2 3 1 # EdenAna -> EdenBea
kill $PING_PID 2>/dev/null; wait $PING_PID 2>/dev/null
has "said" "$SAID" "Cierra Eden antes de copiar datos de guardado."
expect "Eden's folder unchanged" "$(tree "$EDEN")" "$(tree "$T/keep/eden2")"
: > "$T/emu/Eden/eden.exe"
xfer 2 3 1
has "... and once it is closed, the copy goes" "$SAID" "Datos copiados:"

echo "9. device saves (the all-zero user) are no profile's: not offered"
D="$EDEN/nand/user/save/0000000000000000/00000000000000000000000000000000/${GA^^}"
mkdir -p "$D"; echo device > "$D/save.bin"
hasnot "no fifth source" "$(said settings-in-data 220 "$OPEN,DOWN@130,DOWN@140,DOWN@150,DOWN@160,DOWN@170")" "?"

echo "10. from the game's options (Data management): the same copy, the game already chosen"
echo from-options > "$(esave $EB)/save.bin"
xfer 3 0 1 options-in-2 # EdenBea -> RyuAna
has "the row says what it does" "$SAID" "Copia los datos de guardado de este programa de un perfil a otro"
has "said" "$SAID" "Datos copiados:"
expect "RyuAna's committed files are EdenBea's" "$(cat "$(rsave 0000000000000001)/0/save.bin")" "from-options"

echo "11. Ryujinx -> yuzu, no folder there: the size file comes from Ryujinx's ExtraData"
rm -rf "$(esave $EB)"
#   sources: 0 RyuAna, 1 RyuBea, 2 EdenAna; targets for RyuAna: 0 RyuBea, 1 RyuCel, 2 EdenAna, 3 EdenBea
xfer 0 3 0
has "said" "$SAID" "Datos copiados:"
expect "EdenBea's save.bin is RyuAna's" "$(cat "$(esave $EB)/save.bin")" "from-options"
expect "... with a size file: DataSize, JournalSize" "$(python -c "import struct,sys;print(struct.unpack('<QQ',open(sys.argv[1],'rb').read()))" "$(W "$(esave $EB)/.yuzu_save_size")")" "(3145728, 524288)"

echo "12. a backup from another data folder of the emulator is not restored into the current one"
for f in "$T/data/save-backups"/*/*/*/*/from.txt; do cp "$f" "$f.keep"; python -c "import sys;open(sys.argv[1],'wb').write('C:\\\\elsewhere'.encode('utf-16-le'))" "$(W "$f")"; done
cp -r "$RYU" "$T/keep/ryu3"; cp -r "$EDEN" "$T/keep/eden3"
SAID="$(said settings-in-data 260 "$REST,A@125,RIGHT@150,A@160")"
has "said" "$SAID" "Esta copia de seguridad es de otra carpeta de datos del emulador"
expect "Ryujinx unchanged" "$(tree "$RYU")" "$(tree "$T/keep/ryu3")"
expect "Eden unchanged" "$(tree "$EDEN")" "$(tree "$T/keep/eden3")"
for f in "$T/data/save-backups"/*/*/*/*/from.txt; do mv "$f.keep" "$f"; done
expect "every backup records its folder" "$(ls "$T/data/save-backups"/*/*/*/*/from.txt | wc -l | tr -d ' ')" "$(ls -d "$T/data/save-backups"/*/*/*/*/save | wc -l | tr -d ' ')"

echo "13. Ryujinx's index with two saves of the game for one profile: refused, nothing changed"
FAKE ryusave "$(W "$RYU")" 3 $GA $RC "ryu-cel-a"
FAKE ryusave "$(W "$RYU")" 4 $GA $RC "ryu-cel-b" dup
cp -r "$RYU" "$T/keep/ryu4"
#   RyuCel is no source (which save is hers is unknown); targets for RyuAna: 0 RyuBea, 1 RyuCel
xfer 0 1 0
has "said" "$SAID" "El índice de Ryujinx tiene dos partidas"
hasnot "... RyuCel offered as no source" "$(said settings-in-data 220 "$OPEN,DOWN@130,DOWN@140,DOWN@150,DOWN@160")" "RyuCel  ·  "
expect "Ryujinx unchanged" "$(tree "$RYU")" "$(tree "$T/keep/ryu4")"

echo
[ $fails = 0 ] && echo "ALL OK" || echo "FAILURES: $fails"
exit $fails
