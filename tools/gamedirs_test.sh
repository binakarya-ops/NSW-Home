#!/bin/bash
# GitHub issue #24: the all-software screen's "Carpeta de juegos" (Y) lists every game folder,
# and with several "Abrir carpeta" asks which one and opens that one (not only the first or the
# last). One folder opens directly; none asks to choose one. Both menu styles, pad and mouse.
# Offscreen: a run only logs "would open folder" to debug.log.
#   cmd //c build.bat dev && bash tools/gamedirs_test.sh
#   EXE=<program> (default build/dev.exe)   T=<folder> (default nswhome_gamedirs_test in the temp dir)
cd "$(dirname "$0")/.."
EXE=${EXE:-./build/dev.exe}
T=${T:-${TMPDIR:-/tmp}/nswhome_gamedirs_test}
rm -rf "$T"
mkdir -p "$T/data" "$T/appdata" "$T/empty" "$T/g/uno" "$T/g/dos" "$T/g/tres"
W() { cygpath -w "$1"; }
export NSWHOME_DATA="$(W "$T/data")" NSWHOME_EMUDATA="$(W "$T/appdata")"
unset NSWHOME_LIVE DOCKSIDE_LIVE NSWHOME_LANGMISS
nsw() { USERPROFILE="$(W "$T/empty")" LOCALAPPDATA="$(W "$T/empty")" ProgramFiles="$(W "$T/empty")" "$@"; }
fails=0
ok() { echo "  ok   $1"; }
bad() { echo "  FAIL $1"; fails=$((fails+1)); }
expect() { if [ "$2" = "$3" ]; then ok "$1: $3"; else bad "$1: wanted [$3], got [$2]"; fi; }
opened() { grep -a "would " "$T/data/debug.log" 2>/dev/null | sed 's/^.*would //' | tr -d '\r' | tail -1; }
# seed <style> <folder names...>
seed() {
python - "$(W "$T")" "$@" <<'PY'
import json, os, sys
t, style, names = sys.argv[1], int(sys.argv[2]), sys.argv[3:]
c = {"setupDone": True, "friendsAsked": True, "menuStyle": style, "pcGames": [],
     "gameDirs": [os.path.join(t, "g", n) for n in names]}
json.dump(c, open(os.path.join(t, "data", "config.json"), "w", encoding="utf-8"), indent=1)
PY
}
run() { # run <steps> [frames]
    rm -rf "$T/data/debug.log" "$T/seq"; mkdir -p "$T/seq"
    nsw "$EXE" --no-setup --log --shotseq all "$(W "$T/seq")" "${2:-70}" "$1" >/dev/null 2>&1
    opened
}
G="$(W "$T/g")"
for st in 1 2; do
    echo "style $st"
    # The dialog starts on "Abrir carpeta" in style 1, on "Cambiar carpeta" in style 2 (its third
    # button is on a row of its own above the other two).
    if [ $st = 1 ]; then TOOPEN=""; else TOOPEN="UP@14,"; fi
    seed $st uno dos tres
    expect "pad: second of three" "$(run "Y@6,${TOOPEN}A@20,DOWN@32,A@40")" "open folder: $G\dos"
    expect "pad: third of three" "$(run "Y@6,${TOOPEN}A@20,DOWN@32,DOWN@36,A@44")" "open folder: $G\tres"
    expect "pad: first of three" "$(run "Y@6,${TOOPEN}A@20,A@36")" "open folder: $G\uno"
    expect "pad: B closes the list" "$(run "Y@6,${TOOPEN}A@20,B@32,A@44")" ""
    # The mouse on the list (rows 90 units apart, in the 1280x720 layout: 333, 393, 453).
    expect "mouse: third of three" "$(run "Y@6,${TOOPEN}A@20,MCLICK:640:453@34")" "open folder: $G\\tres"
    expect "mouse: second of three" "$(run "Y@6,${TOOPEN}A@20,MCLICK:640:393@34")" "open folder: $G\\dos"
    if [ $st = 1 ]; then # and on the dialog's "Abrir carpeta"
        expect "mouse: dialog, then the list" "$(run "Y@6,MCLICK:897:481@18,MCLICK:640:333@34")" "open folder: $G\\uno"
    fi
    seed $st solo
    mkdir -p "$T/g/solo"
    expect "pad: one folder opens directly" "$(run "Y@6,${TOOPEN}A@20")" "open folder: $G\solo"
done
echo
if [ $fails -eq 0 ]; then echo "all passed"; else echo "$fails failed"; fi
exit $fails
