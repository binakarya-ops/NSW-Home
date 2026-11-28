#!/bin/bash
# Checks who is asked about sharing with friends at a start (ui_friends.inc, "the question at a
# start"), offscreen:
#   bash tools/friends_start_test.sh
# A made-up install with one user that was never asked is started as a real start would be
# (--shotseq friends-start), and "Aceptar" is pressed once the box would take it. In the menu
# style that has the friends pages the answer is remembered; in the other style nothing is asked
# and nothing is remembered, so the question is still to come when that style is chosen.
# Everything is made in a folder of the temporary directory; the real data folder is never read.
#   EXE=<program>   the build to test (default build/dev.exe)
#   T=<folder>      where to work (default: nswhome_friends_start_test in the temporary directory)
cd "$(dirname "$0")/.."
EXE=${EXE:-./build/dev.exe}
T=${T:-${TMPDIR:-/tmp}/nswhome_friends_start_test}
rm -rf "$T"
mkdir -p "$T/data" "$T/appdata" "$T/empty"
W() { cygpath -w "$1"; }
export NSWHOME_DATA="$(W "$T/data")" NSWHOME_EMUDATA="$(W "$T/appdata")"
unset NSWHOME_LIVE DOCKSIDE_LIVE NSWHOME_LANGMISS
nsw() { USERPROFILE="$(W "$T/empty")" LOCALAPPDATA="$(W "$T/empty")" ProgramFiles="$(W "$T/empty")" "$@"; }
fails=0
ok() { echo "  ok   $1"; }
bad() { echo "  FAIL $1"; fails=$((fails+1)); }

# conf <menu style> <users>
conf() {
rm -rf "$T/data"; mkdir -p "$T/data"
python - "$(W "$T")" "$1" "$2" <<'PY'
import json, os, sys
t, style, users = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
ids = ["00000000000000010000000000000000", "00000000000000020000000000000000"]
c = {"dark": False, "setupDone": True, "emuIdent": 1, "menuStyle": style, "currentUser": 0,
     "users": [{"id": ids[i], "name": "Tester %d" % i} for i in range(users)],
     "gameDirs": [], "emulators": {}, "perGame": {}, "console": {}, "played": {}}
json.dump(c, open(os.path.join(t, "data", "config.json"), "w", encoding="utf-8"), ensure_ascii=False, indent=1)
PY
}
# The box comes up half a second in and takes no press for 0.7 s more: "Aceptar" at 2.5 s.
start() { nsw "$EXE" --no-setup --shotseq friends-start "" 200 "RIGHT@150,A@160" || bad "$1: exit $?"; }
asked() { grep -q '"friendsAsked": true' "$T/data/config.json"; }

conf 2 1
start "style 2"
if asked; then ok "the style with the friends pages: asked, and the answer remembered"; else bad "the style with the friends pages: no answer was remembered"; fi

conf 1 1
start "style 1"
if asked; then bad "the style without friends pages: an answer was remembered (the question came up)"; else ok "the style without friends pages: not asked, nothing remembered"; fi

conf 2 2
start "two users"
if asked; then bad "two users: an answer was remembered (the question came up)"; else ok "two users: not asked, nothing remembered"; fi

echo "$((3 - fails)) passed, $fails failed"
[ $fails -eq 0 ]
