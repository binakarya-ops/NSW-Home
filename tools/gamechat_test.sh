#!/bin/bash
# GameChat's button, end to end and offscreen: with nothing chosen it opens OBS Studio (as every
# older configuration does), or the program the user chose with its launch options, or a link;
# a chosen program that is gone says so; the link's entry tidies what is typed and refuses what is
# not a link; the launch options' entry saves what is typed. An offscreen run starts nothing and
# opens nothing: it logs "would open OBS Studio", "would run: ..." or "would open url: ...", and
# the message shown is read from what the screen reader would say (NSWHOME_A11Y_LOG).
#   bash tools/gamechat_test.sh
#   EXE=<program>   the build to test (default build/dev.exe; on Linux build/unix/nsw-home)
#   T=<folder>      where to work (default: nswhome_gamechat_test in the temporary directory; emptied first)
cd "$(dirname "$0")/.."
if [ -n "$WINDIR" ]; then EXE=${EXE:-./build/dev.exe}; W() { cygpath -w "$1"; }
else EXE=${EXE:-./build/unix/nsw-home}; W() { echo "$1"; }; fi
T=${T:-${TMPDIR:-/tmp}/nswhome_gamechat_test}
PY=python; command -v python >/dev/null || PY=python3
rm -rf "$T"
mkdir -p "$T/data" "$T/appdata" "$T/empty" "$T/prog dir"
export NSWHOME_DATA="$(W "$T/data")" NSWHOME_EMUDATA="$(W "$T/appdata")" XDG_DATA_HOME="$T/empty" HOME="${HOME:-$T/empty}"
unset NSWHOME_LIVE DOCKSIDE_LIVE NSWHOME_LANGMISS
CFG="$T/data/config.json"
nsw() { USERPROFILE="$(W "$T/empty")" LOCALAPPDATA="$(W "$T/empty")" ProgramFiles="$(W "$T/empty")" "$@"; }
fails=0
ok() { echo "  ok   $1"; }
bad() { echo "  FAIL $1"; fails=$((fails+1)); }
expect() { if [ "$2" = "$3" ]; then ok "$1: $3"; else bad "$1: wanted [$3], got [$2]"; fi; }
has() { if grep -aqF -- "$3" "$2"; then ok "$1"; else bad "$1: [$3] not in $(tr -d '\r' < "$2" | tail -3)"; fi; }
hasnt() { if grep -aqF -- "$3" "$2"; then bad "$1: [$3] found"; else ok "$1"; fi; }

# A "program": any executable file will do, it is never started.
if [ -n "$WINDIR" ]; then PROGF="$T/prog dir/chat.exe"; cp "$EXE" "$PROGF"
else PROGF="$T/prog dir/chat"; printf '#!/bin/sh\nexit 0\n' > "$PROGF"; chmod +x "$PROGF"; fi
PROG="$(W "$PROGF")"

# seed <python dict of console keys>: one user, the second console's style (its bar has GameChat).
seed() {
"$PY" - "$(W "$CFG")" "$1" "$PROG" <<'PY'
import json, sys
cfgf, extra, prog = sys.argv[1:4]
c = {"setupDone": True, "friendsAsked": True, "menuStyle": 2, "identical": False, "sounds": False,
     "currentUser": 0, "users": [{"id": "0123456789abcdef0123456789abcdef", "name": "Ana"}],
     "console": eval(extra, {"prog": prog})}
json.dump(c, open(cfgf, "w", encoding="utf-8"), ensure_ascii=False, indent=1)
PY
}
q() {
"$PY" - "$(W "$CFG")" "$1" <<'PY'
import io, json, sys
sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding='utf-8', newline='\n')
c = json.load(open(sys.argv[1], encoding='utf-8'))
print(eval(sys.argv[2]))
PY
}
# press: GameChat's button pressed; debug.log and say.log (the message shown) kept.
press() {
    rm -f "$T/data/debug.log" "$T/say.log"
    NSWHOME_A11Y_LOG="$(W "$T/say.log")" nsw "$EXE" --no-setup --log --shotseq "a11y:tts=on:gamechat-go" "" 150 "A@4,STATE@140" >/dev/null 2>&1 || bad "press: exit $?"
    touch "$T/data/debug.log" "$T/say.log"
}
# said <what> <text>: the message shown, read from the screen reader's log where there is one
# (Windows); elsewhere only that a message is open (the --log "state:" line, from a STATE step).
said() {
    if [ -n "$WINDIR" ]; then has "$1" "$T/say.log" "$2"; else has "$1 (a message is open)" "$T/data/debug.log" "dialog=1"; fi
}
typed() { "$PY" -c "import sys; s=sys.argv[1]; print(','.join('CHAR:%s@%d' % (ch, 4 + 2 * i) for i, ch in enumerate(s)) + ',ENTER@%d' % (8 + 2 * len(s)))" "$1"; }

echo "1. nothing chosen (an older configuration): OBS Studio"
seed "{}"
press
has "opens OBS Studio" "$T/data/debug.log" "would open OBS Studio"
hasnt "nothing else" "$T/data/debug.log" "would run:"
hasnt "no message" "$T/data/debug.log" "dialog=1"
hasnt "no GameChat key written" "$CFG" "dockside.gamechat"

echo "2. a program of the user's, with its launch options"
seed "{'dockside.gamechat': 'program', 'dockside.gamechat_exe': prog, 'dockside.gamechat_args': '--room 7 \"Mi sala\"'}"
press
if [ -n "$WINDIR" ]; then WANT="would run: \"$PROG\" --room 7 \"Mi sala\""; else WANT="would run: $PROG --room 7 Mi sala"; fi
has "runs it with its words" "$T/data/debug.log" "$WANT"
hasnt "not OBS" "$T/data/debug.log" "would open OBS Studio"

echo "3. a link"
seed "{'dockside.gamechat': 'url', 'dockside.gamechat_url': 'https://discord.gg/abc123'}"
press
has "opens the link" "$T/data/debug.log" "would open url: https://discord.gg/abc123"

echo "3b. a link that is not a web or app link (file://, from config.json): refused, nothing opened"
seed "{'dockside.gamechat': 'url', 'dockside.gamechat_url': 'file:///C:/x/evil.exe'}"
press
hasnt "nothing opened" "$T/data/debug.log" "would open url:"
said "the message" "Eso no es un enlace."

echo "4. a chosen program that is gone: a message, nothing run"
seed "{'dockside.gamechat': 'program', 'dockside.gamechat_exe': prog + '.gone', 'dockside.gamechat_args': ''}"
press
hasnt "nothing run" "$T/data/debug.log" "would run:"
said "the message" "No se encuentra el programa elegido para GameChat."

echo "5. the link's entry"
seed "{}"
nsw "$EXE" --no-setup --shotseq gamechat-url "" 200 "$(typed 'discord.gg/xyz')" >/dev/null 2>&1 || bad "entry: exit $?"
expect "a bare address gets https://" "$(q "(c['console'].get('dockside.gamechat'), c['console'].get('dockside.gamechat_url'))")" "('url', 'https://discord.gg/xyz')"
seed "{}"
nsw "$EXE" --no-setup --shotseq gamechat-url "" 200 "$(typed 'discord://invite/xyz')" >/dev/null 2>&1 || bad "entry: exit $?"
expect "an app's own link is kept" "$(q "c['console'].get('dockside.gamechat_url')")" "discord://invite/xyz"
seed "{}"
rm -f "$T/say.log" "$T/data/debug.log"
NSWHOME_A11Y_LOG="$(W "$T/say.log")" nsw "$EXE" --no-setup --log --shotseq "a11y:tts=on:gamechat-url" "" 200 "$(typed 'hola'),STATE@190" >/dev/null 2>&1 || bad "entry: exit $?"
touch "$T/say.log" "$T/data/debug.log"
expect "not a link: nothing chosen" "$(q "c.get('console', {}).get('dockside.gamechat')")" "None"
said "and it says so" "Eso no es un enlace."

rm -f "$T/say.log"
NSWHOME_A11Y_LOG="$(W "$T/say.log")" nsw "$EXE" --no-setup --log --shotseq "a11y:tts=on:gamechat-url" "" 200 "$(typed 'file://c/x.exe'),STATE@190" >/dev/null 2>&1 || bad "entry: exit $?"
touch "$T/say.log"
expect "file:// typed: not saved" "$(q "c.get('console', {}).get('dockside.gamechat_url')")" "None"

if [ -z "$WINDIR" ]; then
echo "4b. a chosen file without +x (Linux): nothing run, not called missing"
cp "$PROGF" "$PROGF.nox"; chmod -x "$PROGF.nox"
seed "{'dockside.gamechat': 'program', 'dockside.gamechat_exe': prog + '.nox'}"
press
hasnt "nothing run" "$T/data/debug.log" "would run:"
said "a message" "No se ha podido abrir"
fi

echo "6. the program's launch options entry"
seed "{'dockside.gamechat': 'program', 'dockside.gamechat_exe': prog}"
nsw "$EXE" --no-setup --shotseq gamechat-args "" 200 "$(typed '  -x --y  ')" >/dev/null 2>&1 || bad "entry: exit $?"
expect "saved, trimmed" "$(q "c['console'].get('dockside.gamechat_args')")" "-x --y"
press
if [ -n "$WINDIR" ]; then WANT="would run: \"$PROG\" -x --y"; else WANT="would run: $PROG -x --y"; fi
has "and used" "$T/data/debug.log" "$WANT"

echo "7. the row in Settings > NSW-Home"
seed "{'dockside.gamechat': 'url', 'dockside.gamechat_url': 'https://discord.gg/abc123'}"
nsw "$EXE" --no-setup --shot "langdump:$(W "$T/rows.txt")" "$(W "$T/x.png")" >/dev/null 2>&1
touch "$T/rows.txt"
has "GameChat abre shows the link" "$T/rows.txt" "https://discord.gg/abc123"

echo
if [ $fails -eq 0 ]; then echo "gamechat: all passed"; else echo "gamechat: $fails FAILED"; fi
exit $((fails > 0))
