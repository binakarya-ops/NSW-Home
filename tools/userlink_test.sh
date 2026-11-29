#!/bin/bash
# Checks pointing a user at a profile an emulator already has (data.cpp, LinkUserProfile and the
# rule "which of an emulator's profiles a user is"; ui.cpp, the "Perfil en ..." rows), end to end
# and offscreen:
#   bash tools/userlink_test.sh
# Everything is made here, in a folder of the temporary directory: the "emulators" are empty
# program files (Ryujinx.exe twice, the second set as Ryubing: the two share one profile list;
# eden.exe), their data folders hold made-up profile lists and save folders, the game is a
# stand-in dump of tools/make_fake_nsp.py, and NSW-Home runs on a data folder of its own with a
# stand-in for the user's profile folder. Nothing of this PC's emulators or of the real data
# folder is read or written, and no emulator is ever started (an offscreen run only logs the
# command it would run).
#   EXE=<program>   the build to test (default build/dev.exe)
#   OLD=<program>   a build of the released 0.2.0: the configuration file it writes must load
#                   unchanged and be written the same, and it must read a file with the entries
#                   made here as this build does (without it, those checks are left out)
#   T=<folder>      where to work (default: nswhome_userlink_test in the temporary directory; it
#                   is emptied first). The pictures to look at are left in <folder>/shots.
cd "$(dirname "$0")/.."
EXE=${EXE:-./build/dev.exe}
T=${T:-${TMPDIR:-/tmp}/nswhome_userlink_test}
rm -rf "$T"
mkdir -p "$T/data" "$T/appdata/Ryujinx/system" "$T/games" "$T/keys" "$T/shots" "$T/seq" "$T/keep" "$T/empty"
W() { cygpath -w "$1"; }
export NSWHOME_DATA="$(W "$T/data")" NSWHOME_EMUDATA="$(W "$T/appdata")"
unset NSWHOME_LIVE DOCKSIDE_LIVE NSWHOME_LANGMISS NSWHOME_A11Y_LOG DOCKSIDE_A11Y_LOG
CFG="$T/data/config.json"
RYU="$T/appdata/Ryujinx/system/Profiles.json"
EDEN="$T/appdata/eden/nand/system/save/8000000000000010/su/avators/profiles.dat"
# (A start without a configuration file would search this PC for emulators: every run here has
# one, and the search is pointed at an empty folder all the same.)
nsw() { USERPROFILE="$(W "$T/empty")" LOCALAPPDATA="$(W "$T/empty")" ProgramFiles="$(W "$T/empty")" "$@"; }
fails=0
ok() { echo "  ok   $1"; }
bad() { echo "  FAIL $1"; fails=$((fails+1)); }
expect() { if [ "$2" = "$3" ]; then ok "$1: $3"; else bad "$1: wanted [$3], got [$2]"; fi; }
has() { if echo "$2" | grep -qF -- "$3"; then ok "$1: $3"; else bad "$1: wanted [$3] in [$2]"; fi; }
hasnot() { if echo "$2" | grep -qF -- "$3"; then bad "$1: [$3] in [$2]"; else ok "$1"; fi; }
same() { if cmp -s "$1" "$2"; then ok "$3: byte-identical"; else bad "$3: changed"; fi; }

GA=0100abcd12340000
python tools/make_fake_nsp.py "$T/games/a.nsp" "$T/keys" $GA "0=Game A|Pub" "6=Juego A|Pub" >/dev/null
for f in "$T/emu/Ryujinx/Ryujinx.exe" "$T/emu/Ryubing/Ryujinx.exe" "$T/emu/Eden/eden.exe"; do mkdir -p "$(dirname "$f")"; : > "$f"; done
# The users' own ids (the first has the one every Ryujinx starts with) and the emulators' profiles.
U1=00000000000000010000000000000000; U2=5555555555555555aaaaaaaaaaaaaaaa
RM=1111111111111111aaaaaaaaaaaaaaaa; RI=2222222222222222aaaaaaaaaaaaaaaa
EE=3333333333333333aaaaaaaaaaaaaaaa; EO=4444444444444444aaaaaaaaaaaaaaaa
# Ryujinx's list: its stock profile (the first user's id, but not who the first user is), the
# one the player made and plays as, and a guest's. ryuprofiles <id>=<name>...  (the first is the one last used)
ryuprofiles() {
python - "$(W "$RYU")" "$@" <<'PY'
import base64, json, sys
jpeg = base64.b64encode(bytes.fromhex('ffd8ffe000104a46494600010100000100010000ffdb004300' + '08' * 64 +
    'ffc0000b080001000101011100ffc40014000100000000000000000000000000000009ffc40014100100000000000000000000000000000000'
    'ffda0008010100003f0054bfffd9')).decode()
ps = [a.split('=', 1) for a in sys.argv[2:]]
json.dump({'profiles': [{'user_id': i, 'name': n, 'account_state': 'Closed', 'online_play_state': 'Closed',
                         'last_modified_timestamp': 1700000000, 'image': jpeg} for i, n in sorted(ps)],
           'last_opened': ps[0][0]}, open(sys.argv[1], 'w', encoding='utf-8'), indent=2)
PY
}
ryuprofiles $RM=Mio $U1=RyuPlayer $RI=Invitado
echo '{"game_dirs": [], "show_console": false, "check_updates_on_start": false}' > "$T/appdata/Ryujinx/Config.json"
# Eden's account file: two users of its own.
python - "$(W "$T/appdata/eden")" $EE edenuser $EO Otro <<'PY'
import os, sys
d = sys.argv[1]
p = os.path.join(d, 'nand', 'system', 'save', '8000000000000010', 'su', 'avators')
os.makedirs(p, exist_ok=True)
os.makedirs(os.path.join(d, 'config'), exist_ok=True)
rec = lambda uid, name: bytes.fromhex(uid) * 2 + bytes(8) + name.encode().ljust(32, b'\0') + bytes(0x80)
open(os.path.join(p, 'profiles.dat'), 'wb').write(bytes(0x10) + rec(*sys.argv[2:4]) + rec(*sys.argv[4:6]) + bytes(6 * 0xC8))
PY

# The configuration as 0.2.0 leaves it after a first start with these emulators and one more
# user made in the menu: the first user stands for the profile each emulator was used with.
python - "$(W "$T")" $U1 $U2 $RM $EE $GA <<'PY'
import json, os, sys
t, u1, u2, rm, ee, ga = sys.argv[1:7]
c = {"dark": False, "clock24": True, "sounds": False, "swapAB": False, "fullscreen": True, "identical": True,
     "setupDone": True, "friendsAsked": True, "monitor": -1, "captureKey": "PrintScreen", "emuIdent": 1, "menuStyle": 2,
     "defaultEmu": "ryujinx", "currentUser": 0,
     "users": [{"id": u1, "name": "Dani", "friendCode": "123456789012", "emu": {"eden": ee, "ryubing": rm, "ryujinx": rm}},
               {"id": u2, "name": "Ana", "friendCode": "210987654321"}],
     "title": "", "ownFirmware": "", "ownKeys": os.path.join(t, "keys"), "pcGames": [],
     "gameDirs": [os.path.join(t, "games")],
     "emulators": {"eden": os.path.join(t, "emu", "Eden", "eden.exe"), "ryubing": os.path.join(t, "emu", "Ryubing", "Ryujinx.exe"),
                   "ryujinx": os.path.join(t, "emu", "Ryujinx", "Ryujinx.exe")},
     "perGame": {}, "console": {"system.language": "EUes"},
     "played": {u2 + "/" + ga: {"last": "2026-11-20T10:00:00Z", "seconds": 7200}}}
json.dump(c, open(os.path.join(t, "data", "config.json"), "w", encoding="utf-8"), ensure_ascii=False, indent=1)
PY

# Who is who: "<id> <name> <emulator>=<profile>,..." for every user, eight digits of each id.
users() {
python - "$(W "$CFG")" <<'PY'
import io, json, sys
sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding='utf-8', newline='\n')
c = json.load(open(sys.argv[1], encoding='utf-8'))
print(' | '.join('%s %s %s' % (u['id'][:8], u['name'], ','.join(k + '=' + v[:8] for k, v in sorted(u.get('emu', {}).items()))) for u in c['users']))
PY
}
user() { users | tr '|' '\n' | sed 's/^ *//; s/ *$//' | sed -n "$(($1 + 1))p"; }
edit() {
python - "$(W "$CFG")" "$1" <<'PY'
import json, sys
c = json.load(open(sys.argv[1], encoding='utf-8'))
exec(sys.argv[2])
json.dump(c, open(sys.argv[1], 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
PY
}
# The names in Ryujinx's list and in Eden's, in the files' order.
ryunames() { python -c "import json,sys;print(','.join(p['name'] for p in json.load(open(sys.argv[1],encoding='utf-8-sig'))['profiles']))" "$(W "$RYU")" | tr -d '\r'; }
edennames() { python -c "
import sys
d=open(sys.argv[1],'rb').read()
print(','.join(d[0x10+i*0xC8+0x28:0x10+i*0xC8+0x48].rstrip(b'\0').decode() for i in range(8) if any(d[0x10+i*0xC8:0x20+i*0xC8])))" "$(W "$EDEN")" | tr -d '\r'; }
# run <state> [frames] [script]: an offscreen run with nothing kept but what it does to the files.
# (Without a script, A is pressed at the first frame.)
run() { nsw "${OLDRUN:-$EXE}" --no-setup --log --shotseq "$1" "" "${2:-20}" "${3:-}" || bad "$1: exit $?"; }
# pic <name> <state> [frames] [script]: the same, and its last frame kept as shots/<name>.png.
pic() {
    rm -rf "$T/seq"; mkdir -p "$T/seq"
    nsw "$EXE" --no-setup --log --shotseq "$2" "$(W "$T/seq")" "${3:-20}" "${4:-}" || bad "$2: exit $?"
    cp "$(ls "$T/seq"/*.png | tail -1)" "$T/shots/$1.png"
}
# said <state> [frames] [script]: what the screen reader would say during the run (it only logs).
said() {
    rm -f "$T/say.log"
    NSWHOME_A11Y_LOG="$(W "$T/say.log")" nsw "$EXE" --no-setup --shotseq "a11y:tts=on:$1" "" "${2:-30}" "${3:-}" || bad "$1: exit $?"
    [ -f "$T/say.log" ] && cut -f2- "$T/say.log" | tr -d '\r' | tr '\n' ' '
}
# The command a start of the game would run with emulator $1, as the user at position $2 of the
# sheet that asks who plays ($3: the build).
launch() {
    edit "c['defaultEmu'] = '$1'"
    rm -f "$T/data/debug.log"
    local s="A@12,LEFT@50,LEFT@54,LEFT@58" i
    for i in $(seq 1 $2); do s="$s,RIGHT@$((62 + i * 4))"; done
    nsw "${3:-$EXE}" --no-setup --log --shotseq home-2 "" 400 "$s,A@100" || bad "launch: exit $?"
    grep -a "would launch" "$T/data/debug.log" | sed 's/^.*would launch: //; s/^"[^"]*" //; s/ *"[^"]*nsp"$//' | tr -d '\r' | tail -1
}
TRANSFER="DOWN@10,DOWN@20,DOWN@30,DOWN@40,A@60,DOWN@75,A@90" # Gestión de datos: down to "Transferir datos de guardado", then "Datos de guardado de este usuario"
SAVES="settings-rows"; SAVESCRIPT="A@2,A@12" # "Modo idéntico" switched and switched back: two saves, the same values

echo "1. a configuration written by 0.2.0 loads unchanged and is written as before"
if [ -n "$OLD" ]; then
  OLDRUN="$OLD" run $SAVES 30 "$SAVESCRIPT"
  cp "$CFG" "$T/keep/c020.json"
  run home 5
  same "$CFG" "$T/keep/c020.json" "the file 0.2.0 wrote, after a start of this build"
  run $SAVES 30 "$SAVESCRIPT"
  same "$CFG" "$T/keep/c020.json" "the file 0.2.0 wrote, saved by this build"
else
  echo "  --   no 0.2.0 build given (OLD=): not compared with what it writes"
  run $SAVES 30 "$SAVESCRIPT"
fi
expect "the first user stands for the profile the player made, in both programs on Ryujinx's list" "$(user 0)" "00000000 Dani eden=33333333,ryubing=11111111,ryujinx=11111111"
expect "the second is a user of the menu's own" "$(user 1)" "55555555 Ana"
has "Ryujinx starts as the profile the first user stands for" "$(launch ryujinx 0)" '--profile "Mio"'
# (An offscreen start mirrors nothing into the emulators, as a real one does first: choosing
# what she already is, her own profile, does.)
run "u1+user-link:0=" 30 "B@20"
has "Ryujinx starts as the profile NSW-Home keeps for the second" "$(launch ryujinx 1)" '--profile "Ana"'
has "Eden starts as the record NSW-Home keeps for the second (the third)" "$(launch eden 1)" "-u 2 "
expect "Ryujinx's list got Ana" "$(ryunames | tr ',' '\n' | sort | tr '\n' ',')" "Ana,Invitado,Mio,RyuPlayer,"
expect "Eden's got Ana" "$(edennames)" "edenuser,Otro,Ana"

echo "2. the user's page says who the user is in each list, and offers the profiles nobody is"
S="$(said "u1+user-link:0")"
has "Ana, Ryujinx's list (one row for Ryujinx and Ryubing)" "$S" "Perfil en Ryujinx, Ryubing"
has "... her own, the stock profile and the guest's can be chosen" "$S" "El creado por NSW-Home"
S="$(said "u1+user-link:0" 60 "DOWN@10,DOWN@20,DOWN@30,DOWN@40")"
has "... the stock profile, whose id is the first user's own" "$S" "RyuPlayer"
has "... the guest's" "$S" "Invitado"
hasnot "... not the one the first user is" "$S" "Mio"

echo "3. Ana is pointed at Ryujinx's guest profile: only the configuration changes"
cp "$RYU" "$T/keep/ryu.json"; cp "$EDEN" "$T/keep/eden.dat"
run "u1+user-link:0" 60 "DOWN@10,DOWN@20,A@30"
expect "she stands for it in both programs on that list" "$(user 1)" "55555555 Ana ryubing=22222222,ryujinx=22222222"
same "$RYU" "$T/keep/ryu.json" "Ryujinx's Profiles.json"
same "$EDEN" "$T/keep/eden.dat" "Eden's profiles.dat"
has "Ryujinx starts as the guest profile" "$(launch ryujinx 1)" '--profile "Invitado"'
has "... and as the first user's for the first user" "$(launch ryujinx 0)" '--profile "Mio"'
same "$RYU" "$T/keep/ryu.json" "Ryujinx's Profiles.json after the starts (the profile NSW-Home made for her stays)"
has "the row names the profile" "$(said "u1+user-link:0" 40 "B@10")" "Perfil en Ryujinx, Ryubing, Invitado"

echo "4. ... and at Eden's second user"
run "u1+user-link:1" 60 "DOWN@10,A@30"
expect "she stands for it" "$(user 1)" "55555555 Ana eden=44444444,ryubing=22222222,ryujinx=22222222"
same "$EDEN" "$T/keep/eden.dat" "Eden's profiles.dat"
has "Eden starts as its second user" "$(launch eden 1)" "-u 1 "
has "... and as its first for the first user" "$(launch eden 0)" "-u 0 "
same "$EDEN" "$T/keep/eden.dat" "Eden's profiles.dat after the starts (the record NSW-Home made for her stays)"

echo "5. a profile another user is cannot be taken; neither can one the list does not have"
cp "$CFG" "$T/keep/before.json"
S="$(said "u0+user-link:0=$RI" 30 "B@20")"
same "$CFG" "$T/keep/before.json" "the first user asking for the guest profile, which is Ana's: the configuration"
has "... and it is said" "$S" "No se ha podido guardar el cambio."
run "u0+user-link:1=$EO" 30 "B@20"
same "$CFG" "$T/keep/before.json" "the first user asking for Eden's second user, which is Ana's: the configuration"
run "u1+user-link:0=$RM" 30 "B@20"
same "$CFG" "$T/keep/before.json" "Ana asking for the profile the first user is: the configuration"
run "u1+user-link:0=9999999999999999aaaaaaaaaaaaaaaa" 30 "B@20"
same "$CFG" "$T/keep/before.json" "Ana asking for a profile that is not there: the configuration"
S="$(said "u0+user-link:0" 60 "DOWN@10,DOWN@20,DOWN@30,UP@40,UP@45,UP@50")"
hasnot "the first user's list does not offer it" "$S" "Invitado"

echo "6. Transfer Save Data finds the saves of the profile the user stands for"
# Eden keeps a folder for each user, named by the id back to front; one game's saves for its second
# user. (A test run reads saves from a stand-in folder in its own data, never from an emulator's.)
SAVE="$T/data/standin/eden/nand/user/save/0000000000000000/$(python -c "print(bytes.fromhex('$EO')[::-1].hex().upper())")/${GA^^}"
mkdir -p "$SAVE"; echo partida > "$SAVE/save.bin"
edit "c['defaultEmu'] = 'eden'; c['currentUser'] = 1"
S="$(said "settings-in-data" 120 "$TRANSFER")"
has "Ana, who is Eden's second user" "$S" "1 programa"
hasnot "... is not told she has none" "$S" "todavía no tiene partidas"
edit "c['currentUser'] = 0"
has "the first user, who is Eden's first, has none" "$(said "settings-in-data" 120 "$TRANSFER")" "todavía no tiene partidas"

echo "7. back to the profile NSW-Home keeps"
run "u1+user-link:0" 60 "UP@10,UP@20,A@30"
expect "Ana is her own profile on Ryujinx's list again" "$(user 1)" "55555555 Ana eden=44444444"
has "Ryujinx starts as hers" "$(launch ryujinx 1)" '--profile "Ana"'
run "u1+user-link:1=" 30 "B@20"
expect "... and in Eden" "$(user 1)" "55555555 Ana"
has "Eden starts as the record NSW-Home keeps for her" "$(launch eden 1)" "-u 2 "
expect "Eden's list is as it was" "$(edennames)" "edenuser,Otro,Ana"

echo "8. a profile with the id of a user who stands for another one is nobody's: it can be made a user"
pic new_from "user-new" 20
run "user-new" 200 "DOWN@10,A@20,A@80"
N="$(user 2)"
has "Ryujinx's stock profile is a user" "$N" " RyuPlayer "
has "... who stands for it on Ryujinx's list" "$N" "ryubing=00000000,ryujinx=00000000"
hasnot "... with an id of its own, not the first user's" "$N" "00000000 RyuPlayer"
expect "the first user is as before" "$(user 0)" "00000000 Dani eden=33333333,ryubing=11111111,ryujinx=11111111"
has "Ryujinx starts as the stock profile for the new user" "$(launch ryujinx 2)" '--profile "RyuPlayer"'
has "... and as the player's own for the first" "$(launch ryujinx 0)" '--profile "Mio"'
expect "Ryujinx's list has the same profiles" "$(ryunames | tr ',' '\n' | sort | tr '\n' ',')" "Ana,Invitado,Mio,RyuPlayer,"
expect "Eden's got a record for the new user" "$(edennames)" "edenuser,Otro,Ana,RyuPlayer"
cp "$CFG" "$T/keep/before.json"
run "u0+user-link:0=" 30 "B@20"
same "$CFG" "$T/keep/before.json" "the first user asking for the profile with the user's own id, now somebody's: the configuration"
hasnot "... and the list does not offer it" "$(said "u0+user-link:0" 60 "UP@10,UP@20,DOWN@30,DOWN@40")" "El creado por NSW-Home"

echo "9. more profiles than the Add User page has rows for: all of them can be reached"
ryuprofiles $RM=Mio $U1=RyuPlayer $RI=Invitado $U2=Ana 61${RI:2}=Uno 62${RI:2}=Dos 63${RI:2}=Tres 64${RI:2}=Cuatro 65${RI:2}=Cinco 66${RI:2}=Seis 67${RI:2}=Siete
pic new_from_many "user-new" 20
pic new_from_many_end "user-new" 80 "DOWN@5,DOWN@10,DOWN@15,DOWN@20,DOWN@25,DOWN@30,DOWN@35,DOWN@40"
run "user-new" 200 "DOWN@5,DOWN@10,DOWN@15,DOWN@20,DOWN@25,DOWN@30,DOWN@35,DOWN@40,A@60,A@120"
has "the eighth of the list (Ryujinx's last) is a user" "$(user 3)" "67222222 Siete ryubing=67222222,ryujinx=67222222"
pic pick_many "u1+user-link:0" 90 "DOWN@5,DOWN@10,DOWN@15,DOWN@20,DOWN@25,DOWN@30,DOWN@35,DOWN@40"
S="$(said "u1+user-link:0" 90 "DOWN@5,DOWN@10,DOWN@15,DOWN@20,DOWN@25,DOWN@30,DOWN@35,DOWN@40")"
has "the user's list goes on past the seven rows it shows, to its last (Siete is a user now)" "$S" "Seis"

echo "10. the profile a user stands for is gone from the emulator's list"
run "u1+user-link:0=$RI" 30 "B@20"
expect "Ana stands for the guest profile" "$(user 1)" "55555555 Ana ryubing=22222222,ryujinx=22222222"
ryuprofiles $RM=Mio $U1=RyuPlayer $U2=Ana 67${RI:2}=Siete
has "the row says so" "$(said "u1+user-link:0" 40 "B@10")" "Perfil en Ryujinx, Ryubing, No encontrado"
pic row_missing "u1+user-link:0" 40 "B@10"
run "u1+user-link:0" 60 "A@30"
expect "... and her own can be gone back to" "$(user 1)" "55555555 Ana"

if [ -n "$OLD" ]; then
  echo "11. 0.2.0 reads a file with the entries made here as this build does"
  run "u1+user-link:1=$EO" 30 "B@20"
  expect "Ana stands for Eden's second user" "$(user 1)" "55555555 Ana eden=44444444"
  A="$(launch eden 1)"; B="$(launch eden 1 "$OLD")"
  has "this build starts Eden as its second user" "$A" "-u 1 "
  expect "0.2.0 starts it the same" "$B" "$A"
  A="$(launch ryujinx 2)"; B="$(launch ryujinx 2 "$OLD")"
  has "this build starts Ryujinx as the stock profile for the user made from it" "$A" '--profile "RyuPlayer"'
  expect "0.2.0 starts it the same" "$B" "$A"
  cp "$CFG" "$T/keep/linked.json"
  OLDRUN="$OLD" run $SAVES 30 "$SAVESCRIPT"
  same "$CFG" "$T/keep/linked.json" "the file with the entries, saved by 0.2.0"
  run $SAVES 30 "$SAVESCRIPT"
  same "$CFG" "$T/keep/linked.json" "... and by this build again"
fi

echo "12. a user who stands for the profile with the user's own id (the first user of a new Ryujinx) has no other one to go to"
# Two users again; the first stands for Ryujinx's stock profile, which has the first user's id.
ryuprofiles $U1=RyuPlayer $RM=Mio $RI=Invitado
edit "c['users'] = c['users'][:2]; c['users'][0]['emu'] = {'eden': '$EE', 'ryubing': '$U1', 'ryujinx': '$U1'}; c['users'][1].pop('emu', None); c['currentUser'] = 0"
S="$(said "u0+user-link:0" 60 "UP@10,UP@20,DOWN@30,DOWN@40")"
has "the list marks the stock profile" "$S" "RyuPlayer, seleccionado"
hasnot "... and does not offer it a second time as NSW-Home's" "$S" "El creado por NSW-Home"
cp "$CFG" "$T/keep/before.json"; cp "$RYU" "$T/keep/ryu.json"
run "u0+user-link:0=" 30 "B@20"
same "$CFG" "$T/keep/before.json" "asked for all the same: the configuration"
same "$RYU" "$T/keep/ryu.json" "... and Ryujinx's Profiles.json (the stock profile keeps its name and picture)"
has "Ryujinx starts as the stock profile, by the name it has" "$(launch ryujinx 0)" '--profile "RyuPlayer"'
run "u1+user-link:0=$U2" 30 "B@20"
expect "the profile with the user's own id, asked for by its id, is the user's own: no entry" "$(user 1)" "55555555 Ana"
expect "Ryujinx's list got Ana, and the stock profile is as it was" "$(ryunames | tr ',' '\n' | sort | tr '\n' ',')" "Ana,Invitado,Mio,RyuPlayer,"

echo "13. the profile NSW-Home made for a user who now stands for another one stays that user's"
run "u1+user-link:0=$RI" 30 "B@20"
expect "Ana stands for the guest profile" "$(user 1)" "55555555 Ana ryubing=22222222,ryujinx=22222222"
S="$(said "u0+user-link:0" 80 "DOWN@10,DOWN@20,DOWN@30,DOWN@40,UP@50,UP@55,UP@60,UP@65")"
has "the first user's list offers the profile nobody is" "$S" "Mio"
hasnot "... not the one made for Ana" "$S" "Ana"
S="$(said "user-new" 80 "DOWN@10,DOWN@20,DOWN@30,DOWN@40")"
has "Add User offers the profile nobody is" "$S" "Mio"
hasnot "... not the one made for Ana" "$S" "Ana"
cp "$CFG" "$T/keep/before.json"
run "u0+user-link:0=$U2" 30 "B@20"
same "$CFG" "$T/keep/before.json" "the first user asking for it: the configuration"
run "u1+user-link:0=" 30 "B@20"
expect "Ana can go back to it" "$(user 1)" "55555555 Ana"
has "... and Ryujinx starts as it" "$(launch ryujinx 1)" '--profile "Ana"'

echo "14. a profile's name with quotes in it reaches Ryujinx whole"
ryuprofiles $U1=RyuPlayer $RM=Mio $RI=Invitado $U2=Ana '68'${RI:2}='El "Jefe" \'
run "u1+user-link:0=68${RI:2}" 30 "B@20"
expect "Ana stands for it" "$(user 1)" "55555555 Ana ryubing=68222222,ryujinx=68222222"
edit "c['defaultEmu'] = 'ryujinx'"; rm -f "$T/data/debug.log"
nsw "$EXE" --no-setup --log --shotseq home-2 "" 400 "A@12,LEFT@50,LEFT@54,LEFT@58,RIGHT@66,A@100" || bad "launch: exit $?"
has "the command a start would run" "$(grep -a "would launch" "$T/data/debug.log" | tr -d '\r' | tail -1)" '--profile "El \"Jefe\" \\" --fullscreen'
run "u1+user-link:0=" 30 "B@20"

echo "15. another program for an emulator that keeps its data folder: who the users are there stays"
run "u0+user-link:1=" 30 "B@20"
expect "the first user is the record NSW-Home keeps in Eden, not Eden's first user" "$(user 0)" "00000000 Dani ryubing=00000000,ryujinx=00000000"
A="$(launch eden 0)"
mkdir -p "$T/emu/Eden2"; : > "$T/emu/Eden2/eden.exe"
run "feed+pick=$(W "$T/emu/Eden2/eden.exe")::emus-manage-eden:program" 10 "NOP@0"
has "Eden's program is the new one" "$(grep -a -o '"eden": "[^"]*"' "$CFG" | tail -1)" "Eden2"
expect "the first user is who the user was" "$(user 0)" "00000000 Dani ryubing=00000000,ryujinx=00000000"
expect "... and Eden starts as before" "$(launch eden 0)" "$A"
hasnot "... which is not as Eden's first user" "$A" "-u 0 "
mkdir -p "$T/emu/Eden3"; : > "$T/emu/Eden3/eden.exe"
run "setup-emu+pick=$(W "$T/emu/Eden3/eden.exe")" 60 "DOWN@2,DOWN@4,DOWN@6,DOWN@8,DOWN@10,DOWN@12,DOWN@14,DOWN@16,UP@20,A@30"
has "the assistant, given one more program of Eden's: it takes the install's place" "$(grep -a -o '"eden": "[^"]*"' "$CFG" | tail -1)" "Eden3"
expect "the first user is still who the user was" "$(user 0)" "00000000 Dani ryubing=00000000,ryujinx=00000000"
expect "... and Eden starts as before" "$(launch eden 0)" "$A"

echo
[ $fails = 0 ] && echo "ALL OK" || echo "FAILURES: $fails"
exit $fails
