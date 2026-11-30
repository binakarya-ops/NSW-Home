#!/bin/bash
# A running game's time when NSW-Home is ended without warning (swiped away in a handheld's task
# switcher, the Task Manager, the power gone), offscreen: while the game runs its time so far is
# kept in play-<pid>.json in the data folder, and the next start adds it to the user's played time
# once. A normal end adds its time once and leaves no record; a record of a program still running is
# left alone; two starts at once add a record once; a record already counted (an end between the
# config's write and the record's removal) is not counted again; the "last played" order follows.
#   bash tools/playtime_test.sh
#   EXE=<program>   the build to test (default build/dev.exe)
#   T=<folder>      where to work (default: nswhome_playtime_test in the temporary directory; emptied first)
# The game is the RUN step's (no emulator is started); its clock is the script's, 60 frames a second,
# and NSWHOME_PLAYCHECK=1 writes the record every second of it. KILL ends the program as
# TerminateProcess does.
cd "$(dirname "$0")/.."
EXE=${EXE:-./build/dev.exe}
T=${T:-${TMPDIR:-/tmp}/nswhome_playtime_test}
rm -rf "$T"
mkdir -p "$T/data" "$T/appdata" "$T/games" "$T/keys" "$T/empty" "$T/emu/Eden" "$T/aside"
W() { cygpath -w "$1"; }
export NSWHOME_DATA="$(W "$T/data")" NSWHOME_EMUDATA="$(W "$T/appdata")" NSWHOME_PLAYCHECK=1
unset NSWHOME_LIVE DOCKSIDE_LIVE NSWHOME_LANGMISS
CFG="$T/data/config.json"
nsw() { USERPROFILE="$(W "$T/empty")" LOCALAPPDATA="$(W "$T/empty")" ProgramFiles="$(W "$T/empty")" "$@"; }
fails=0
ok() { echo "  ok   $1"; }
bad() { echo "  FAIL $1"; fails=$((fails+1)); }
expect() { if [ "$2" = "$3" ]; then ok "$1: $3"; else bad "$1: wanted [$3], got [$2]"; fi; }

U=0123456789abcdef0123456789abcdef
GA=0100aaaa00000000; GB=0100bbbb00000000
python tools/make_fake_nsp.py "$T/games/A.nsp" "$T/keys" $GA "0=Game A|Pub" >/dev/null
python tools/make_fake_nsp.py "$T/games/B.nsp" "$T/keys" $GB "0=Game B|Pub" >/dev/null
echo x > "$T/emu/Eden/eden.exe"

# One user; A played last (so RUN starts A), 60 s each.
python - "$(W "$T")" "$(W "$T/emu/Eden/eden.exe")" $U $GA $GB <<'PY'
import json, os, sys
t, eden, u, ga, gb = sys.argv[1:6]
c = {"setupDone": True, "friendsAsked": True, "emuIdent": 1, "identical": True, "sounds": False,
     "defaultEmu": "eden", "currentUser": 0, "users": [{"id": u, "name": "Ana"}],
     "ownKeys": os.path.join(t, "keys"), "gameDirs": [os.path.join(t, "games")], "emulators": {"eden": eden},
     "played": {u + "/" + ga: {"last": "2026-01-04T10:00:00Z", "seconds": 60},
                u + "/" + gb: {"last": "2026-01-03T10:00:00Z", "seconds": 60}}}
json.dump(c, open(os.path.join(t, "data", "config.json"), "w", encoding="utf-8"), indent=1)
PY

# run <name> <frames> <script>: the run's log in $T/<name>.log, its exit code in $rc
run() {
    rm -f "$T/data/debug.log"
    nsw "$EXE" --no-setup --log --shotseq home "" "$2" "$3" >/dev/null 2>&1
    rc=$?
    tr -d '\r' 2>/dev/null < "$T/data/debug.log" > "$T/$1.log"
}
# The config's value for game <id>: seconds or last. "BAD" when config.json does not read.
played() { python -c "
import json,sys
try: c=json.load(open(sys.argv[1],encoding='utf-8'))
except Exception: print('BAD'); sys.exit()
print(c['played'].get(sys.argv[2]+'/'+sys.argv[3],{}).get(sys.argv[4],''))" "$(W "$CFG")" $U $1 $2; }
# The record's field (records named play-*.json; the first).
rec() { python -c "
import json,sys,glob
f=sorted(glob.glob(sys.argv[1]+'/play-*.json'))
print(json.load(open(f[0]))[sys.argv[2]] if f else '')" "$(W "$T/data")" $1; }
records() { ls "$T/data" | grep -c "^play-"; }
kept() { grep -a "play time kept" "$T/$1.log" | sed 's/^.*play time kept/kept/'; }
order() { python -c "
import json,sys; c=json.load(open(sys.argv[1],encoding='utf-8')); p=c['played']
print(','.join(k.split('/')[1] for k in sorted(p, key=lambda k: p[k]['last'], reverse=True)))" "$(W "$CFG")"; }

echo " 1. killed while a game runs: the time up to the last write is kept on the next start, once"
run kill 300 "RUN@0,KILL@250"
expect "the run ended by KILL" "$rc" 9
expect "the record left" "$(records)" 1
expect "its seconds (4 s of script, written each second)" "$(rec seconds)" 4
expect "its game" "$(rec game)" $GA
at=$(rec at)
expect "config.json still reads, time not yet added" "$(played $GA seconds)" 60
run after_kill 30 "STATE@5"
expect "the next start says so" "$(kept after_kill)" "kept from 1 earlier session(s): 4 s"
expect "A's time" "$(played $GA seconds)" 64
expect "B's time untouched" "$(played $GB seconds)" 60
expect "A last played as the record's last write" "$(played $GA last)" "$at"
expect "the order" "$(order)" "$GA,$GB"
expect "no record left" "$(records)" 0
run again 30 "STATE@5"
expect "a start after that adds nothing" "$(kept again)" ""
expect "A's time" "$(played $GA seconds)" 64

echo " 2. a normal end adds its time once and leaves no record"
run normal 230 "RUN@0,EXIT@200"
expect "the run ended" "$rc" 0
expect "A's time (3 s more)" "$(played $GA seconds)" 67
expect "no record left" "$(records)" 0
run after_normal 30 "STATE@5"
expect "the next start adds nothing" "$(kept after_normal)" ""
expect "A's time" "$(played $GA seconds)" 67

echo " 3. a record already counted (ended between the config's write and the record's removal) is not counted again"
run kill2 300 "RUN@0,KILL@130"
expect "its seconds" "$(rec seconds)" 2
cp "$T/data/"play-*.json "$T/aside/"
run after_kill2 30 "STATE@5"
expect "added" "$(played $GA seconds)" 69
cp "$T/aside/"play-*.json "$T/data/"
run again2 30 "STATE@5"
expect "the same record again adds nothing" "$(kept again2)" ""
expect "A's time" "$(played $GA seconds)" 69
expect "and it is gone" "$(records)" 0

echo " 4. records of programs gone: one cut short in its write, one unreadable, one taken by a start that ended"
# (Windows numbers its processes in fours: 999999 and 999997 are never a program's.)
echo -n '{"id": "99' > "$T/data/play-999999.json.tmp"
echo 'not a record' > "$T/data/play-999997.json"
printf '{"id": "999999-1-1-x", "pid": 999999, "born": "1", "user": "%s", "game": "%s", "start": "2026-01-01T00:00:00Z", "at": "2026-01-01T00:00:05Z", "seconds": 5}\n' $U $GB > "$T/data/play-999999.json.999997.fold"
run strays 30 "STATE@5"
expect "the taken one is added" "$(kept strays)" "kept from 1 earlier session(s): 5 s"
expect "B's time" "$(played $GB seconds)" 65
expect "B's last played kept (it is later)" "$(played $GB last)" "2026-01-03T10:00:00Z"
expect "all of them gone" "$(records)" 0

echo " 5. the record of a program still running is left alone; ended from outside, it is kept"
rm -f "$T/data/debug.log"
nsw "$EXE" --no-setup --shotseq home "" 2000000 "RUN@0" >/dev/null 2>&1 &
bg=$!
for i in $(seq 1 600); do
    s=$(rec seconds 2>/dev/null); [ -n "$s" ] && [ "$s" -ge 3 ] && break
    sleep 0.1
done
pid=$(rec pid)
[ -n "$pid" ] && ok "the running one keeps its record (pid $pid, $(rec seconds) s so far)" || bad "no record from the running one"
run beside 30 "STATE@5"
expect "a start beside it adds nothing" "$(kept beside)" ""
expect "A's time" "$(played $GA seconds)" 69
expect "its record still there" "$(records)" 1
taskkill //F //PID "$pid" >/dev/null 2>&1
wait $bg 2>/dev/null
last=$(rec seconds)
[ -n "$last" ] && [ "$last" -ge 3 ] && ok "ended by taskkill //F with $last s kept" || bad "record after taskkill: [$last]"
expect "config.json still reads" "$(played $GA seconds)" 69

echo " 6. two starts at once: the record is added once"
cp "$CFG" "$T/aside/config.json"
for k in 1 2 3 4 5; do
    rm -f "$T/data/debug.log"
    ( nsw "$EXE" --no-setup --log --shotseq home "" 40 "STATE@5" >/dev/null 2>&1 ) &
    ( nsw "$EXE" --no-setup --log --shotseq home "" 40 "STATE@5" >/dev/null 2>&1 ) &
    wait
    tr -d '\r' 2>/dev/null < "$T/data/debug.log" > "$T/twice$k.log"
    n=$(grep -ac "play time kept" "$T/twice$k.log")
    expect "try $k: added by one start" "$n" 1
    expect "try $k: A's time" "$(played $GA seconds)" $((69 + last))
    expect "try $k: no record left" "$(records)" 0
    # The same record again for the next try, the config as before it.
    [ $k -lt 5 ] && { cp "$T/aside/config.json" "$CFG"; python - "$(W "$T/data")" $U $GA $last $k <<'PY'
import json, os, sys
d, u, ga, s, k = sys.argv[1:6]
json.dump({"id": "999999-1-%s-y" % k, "pid": 999999, "born": "1", "user": u, "game": ga, "start": "2026-11-30T00:00:00Z",
           "at": "2026-11-30T00:00:09Z", "seconds": int(s)}, open(os.path.join(d, "play-999999.json"), "w"))
PY
    }
done

echo "$fails failure(s)"
exit $((fails > 0))
