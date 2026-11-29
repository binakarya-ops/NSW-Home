#!/bin/bash
# Checks several installs of one emulator, emulators added by hand and the Lichii row (data.cpp,
# "installs"; ui.cpp, "adding an emulator"), end to end and offscreen:
#   bash tools/installs_test.sh
# Everything is made here, in a folder of the temporary directory: the "emulators" are empty
# program files in folders of their own (eden.exe twice, Ryujinx.exe, lichii.exe, and programs
# with names NSW-Home does not know), their data folders hold made-up profile lists, the games are
# the stand-in dumps of tools/make_fake_nsp.py, and NSW-Home runs on a data folder of its own with
# a stand-in for the user's profile folder. Nothing of this PC's emulators or of the real data
# folder is read or written, and no emulator is ever started (an offscreen run only logs the
# command it would run).
#   EXE=<program>   the build to test (default build/dev.exe)
#   OLD=<program>   a build of the released 0.1.0: its own configuration file must load unchanged,
#                   and it must start on a file this build wrote with installs in it
#   BASE=<program>  a build from before this change: what it writes for a configuration without
#                   further installs must be what this build writes, byte for byte
#   T=<folder>      where to work (default: nswhome_installs_test in the temporary directory; it
#                   is emptied first). The pictures to look at are left in <folder>/shots.
cd "$(dirname "$0")/.."
EXE=${EXE:-./build/dev.exe}
T=${T:-${TMPDIR:-/tmp}/nswhome_installs_test}
rm -rf "$T"
mkdir -p "$T/data" "$T/appdata" "$T/games" "$T/keys" "$T/shots" "$T/seq" "$T/keep"
W() { cygpath -w "$1"; }
export NSWHOME_DATA="$(W "$T/data")" NSWHOME_EMUDATA="$(W "$T/appdata")"
unset NSWHOME_LIVE DOCKSIDE_LIVE NSWHOME_LANGMISS
CFG="$T/data/config.json"
# A start without a configuration file searches the usual folders of this PC for emulators and
# takes what it finds. Every run here has a configuration; should a change to this script make
# one that has none, the search is pointed at an empty folder.
mkdir -p "$T/empty"
nsw() { USERPROFILE="$(W "$T/empty")" LOCALAPPDATA="$(W "$T/empty")" ProgramFiles="$(W "$T/empty")" "$@"; }
fails=0
ok() { echo "  ok   $1"; }
bad() { echo "  FAIL $1"; fails=$((fails+1)); }
expect() { if [ "$2" = "$3" ]; then ok "$1: $3"; else bad "$1: wanted [$3], got [$2]"; fi; }
has() { if echo "$2" | grep -qF -- "$3"; then ok "$1: $3"; else bad "$1: wanted [$3] in [$2]"; fi; }
hasnot() { if echo "$2" | grep -qF -- "$3"; then bad "$1: [$3] in [$2]"; else ok "$1"; fi; }

GA=0100abcd12340000; GB=0100abcd56780000
python tools/make_fake_nsp.py "$T/games/a.nsp" "$T/keys" $GA "0=Game A|Pub" "6=Juego A|Pub" >/dev/null
python tools/make_fake_nsp.py "$T/games/b.nsp" "$T/keys" $GB "0=Game B|Pub" "6=Juego B|Pub" >/dev/null

# The stand-in emulators. `user` / `portable` folders are made by the steps that want them.
E1="$T/emu/Eden/eden.exe"; E2="$T/emu/Eden-nightly/eden.exe"; R1="$T/emu/Ryujinx/Ryujinx.exe"
FK="$T/emu/Fork/zumo.exe"; RF="$T/emu/RyuFork/ryufork.exe"; ND="$T/emu/NoData/mystery.exe"
LI="$T/emu/lichii-windows-x86_64/lichii.exe"
for f in "$E1" "$E2" "$R1" "$FK" "$RF" "$ND" "$LI"; do mkdir -p "$(dirname "$f")"; : > "$f"; done
U1=00000000000000010000000000000000; U2=b59d728aef8ec4b8623ffea599178912
PE=11111111111111111111111111111111; PF=22222222222222222222222222222222; PM=33333333333333333333333333333333
PL=44444444444444444444444444444444; PN=55555555555555555555555555555555
# A yuzu-family account file with one user: yuzuprof <data folder> <id> <name>
yuzuprof() {
python - "$(W "$1")" "$2" "$3" <<'PY'
import os, sys
d, uid, name = sys.argv[1:4]
p = os.path.join(d, 'nand', 'system', 'save', '8000000000000010', 'su', 'avators')
os.makedirs(p, exist_ok=True)
os.makedirs(os.path.join(d, 'config'), exist_ok=True)
rec = bytes.fromhex(uid) * 2 + bytes(8) + name.encode().ljust(32, b'\0') + bytes(0x80)
open(os.path.join(p, 'profiles.dat'), 'wb').write(bytes(0x10) + rec + bytes(7 * 0xC8))
PY
}
YPROF=nand/system/save/8000000000000010/su/avators/profiles.dat
yuzuprof "$T/appdata/eden" $PE edenuser
mkdir -p "$T/appdata/Ryujinx/system"
python - "$(W "$T/appdata/Ryujinx")" $U1 <<'PY'
import json, os, sys
d, uid = sys.argv[1:3]
json.dump({'profiles': [{'user_id': uid, 'name': 'RyuPlayer', 'account_state': 'Open', 'online_play_state': 'Closed',
                         'last_modified_timestamp': 1700000000, 'image': ''}], 'last_opened': uid},
          open(os.path.join(d, 'system', 'Profiles.json'), 'w', encoding='utf-8'))
json.dump({'game_dirs': [], 'show_console': False, 'check_updates_on_start': False}, open(os.path.join(d, 'Config.json'), 'w'))
PY

# The configuration of an install made with 0.1.0: two emulators, two users who each stand for
# a profile of theirs, one game with an emulator of its own, play time. `$1`: the menu's language.
seed() {
python - "$(W "$T")" "$1" $U1 $U2 $PE $GA $GB <<'PY'
import json, os, sys
t, lang, u1, u2, pe, ga, gb = sys.argv[1:8]
c = {"dark": False, "clock24": True, "sounds": True, "swapAB": False, "fullscreen": True, "identical": True,
     "setupDone": True, "friendsAsked": True, "monitor": -1, "captureKey": "PrintScreen", "emuIdent": 1, "menuStyle": 1,
     "defaultEmu": "ryujinx", "currentUser": 0,
     "users": [{"id": u1, "name": "Ana", "emu": {"eden": pe, "ryujinx": u1}}, {"id": u2, "name": "Luis"}],
     "title": "", "ownFirmware": "", "ownKeys": os.path.join(t, "keys"), "pcGames": [],
     "gameDirs": [os.path.join(t, "games")],
     "emulators": {"eden": os.path.join(t, "emu", "Eden", "eden.exe"), "ryujinx": os.path.join(t, "emu", "Ryujinx", "Ryujinx.exe")},
     "perGame": {ga: "eden"}, "console": {"system.language": lang, "sound.mute_on_unplug": "on"},
     "played": {u1 + "/" + ga: {"last": "2026-11-20T10:00:00Z", "seconds": 7200},
                u1 + "/" + gb: {"last": "2026-11-10T10:00:00Z", "seconds": 600}}}
json.dump(c, open(os.path.join(t, "data", "config.json"), "w", encoding="utf-8"), ensure_ascii=False, indent=1)
PY
}
# A value of the configuration file: q "<python expression over c>"
q() {
python - "$(W "$CFG")" "$1" <<'PY'
import io, json, sys
sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding='utf-8', newline='\n')
c = json.load(open(sys.argv[1], encoding='utf-8'))
inst = {i['id']: i for i in c.get('emuInstalls', [])}
print(eval(sys.argv[2]))
PY
}
# Changes it by hand: edit "<python statements over c>"
edit() {
python - "$(W "$CFG")" "$1" <<'PY'
import json, sys
c = json.load(open(sys.argv[1], encoding='utf-8'))
exec(sys.argv[2])
json.dump(c, open(sys.argv[1], 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
PY
}
# run <state> [frames] [script]: an offscreen run with nothing kept but what it does to the files.
run() { nsw "$EXE" --no-setup --log --shotseq "$1" "" "${2:-20}" "${3:-}" || bad "$1: exit $?"; }
# pic <name> <state> [frames] [script]: the same, and its last frame kept as shots/<name>.png.
pic() {
    rm -rf "$T/seq"; mkdir -p "$T/seq"
    nsw "$EXE" --no-setup --log --shotseq "$2" "$(W "$T/seq")" "${3:-20}" "${4:-}" || bad "$2: exit $?"
    cp "$(ls "$T/seq"/*.png | tail -1)" "$T/shots/$1.png"
}
# The command a start of the game at position $1 of the home row would run, as the first user.
launch() {
    rm -f "$T/data/debug.log"
    local s="A@12,LEFT@50,LEFT@54,LEFT@58,A@90"
    [ "$1" = 1 ] && s="RIGHT@4,$s"
    # (A start now saves itself as the latest played and moves the game first (#17): the order is put
    # back, so the positions mean the same games from one start to the next.)
    cp "$CFG" "$T/played.json"
    nsw "${2:-$EXE}" --no-setup --log --shotseq home-2 "" 400 "$s" || bad "launch: exit $?"
    python -c "import json,sys; c=json.load(open(sys.argv[1],encoding='utf-8')); c['played']=json.load(open(sys.argv[2],encoding='utf-8')).get('played',{}); json.dump(c,open(sys.argv[1],'w',encoding='utf-8'),ensure_ascii=False,indent=1)" "$(W "$CFG")" "$(W "$T/played.json")"
    grep -a "would launch" "$T/data/debug.log" | sed 's/^.*would launch: //' | tr -d '\r' | tail -1
}
# The rows of Settings > NSW-Home as "label<TAB>value" lines (Spanish, whatever the language).
rows() {
    rm -f "$T/rows.txt"
    nsw "$EXE" --no-setup --shot "dumpsettings:$(W "$T/rows.txt")" "$(W "$T/seq.png")" >/dev/null 2>&1
    python - "$(W "$T/rows.txt")" <<'PY'
import io, sys
sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding='utf-8', newline='\n')
for line in open(sys.argv[1], encoding='utf-8-sig'):
    f = line.rstrip('\r\n').split('\t')
    if len(f) > 3: print(f[2] + '\t' + f[3])
PY
}
row() { rows | grep -F -- "$1	" | head -1 | cut -f2; }

P1="$(W "$E1")"; P2="$(W "$E2")"; PR="$(W "$R1")"; PFK="$(W "$FK")"; PRF="$(W "$RF")"; PND="$(W "$ND")"; PLI="$(W "$LI")"
SAVES="settings-rows"; SAVESCRIPT="A@2,A@12" # "Modo idéntico" switched and switched back: two saves, the same values

echo "1. a configuration written by 0.1.0 loads with nothing lost and is written as before"
seed EUes
cp "$CFG" "$T/keep/seed.json"
if [ -n "$OLD" ]; then
  nsw "$OLD" --no-setup --shot home "$(W "$T/seq.png")" || bad "0.1.0: exit $?" # (it gives the users their friend codes: a save in its own shape)
else
  run home 5
fi
cp "$CFG" "$T/keep/c010.json"
run home 5
if cmp -s "$CFG" "$T/keep/c010.json"; then ok "a start leaves the file byte-identical"; else bad "a start changed the file"; fi
run $SAVES 30 "$SAVESCRIPT"
cp "$CFG" "$T/keep/saved.json"
hasnot "no \"emuInstalls\" key without further installs" "$(cat "$CFG")" emuInstalls
python - "$(W "$T/keep/c010.json")" "$(W "$CFG")" <<'PY'
import json, sys
a, b = (json.load(open(f, encoding='utf-8')) for f in sys.argv[1:3])
lost = [k for k in a if k not in b or a[k] != b[k]]
print('  ok   saved by this build: every key of the file is there with the value it had (emulator paths, per-game choices, users, play time)' if not lost else '  FAIL the file differs in %s' % lost)
sys.exit(1 if lost else 0)
PY
fails=$((fails+$?))
if [ -n "$BASE" ]; then
  cp "$T/keep/c010.json" "$CFG"
  nsw "$BASE" --no-setup --shotseq $SAVES "" 30 "$SAVESCRIPT" || bad "the earlier build: exit $?"
  if cmp -s "$CFG" "$T/keep/saved.json"; then ok "the build from before this change writes the same bytes"; else bad "the earlier build writes the file differently"; diff "$CFG" "$T/keep/saved.json" | head -5; fi
fi
has "game A keeps its own emulator" "$(launch 0)" "\"$P1\" -u 0 -f -g"
has "game B starts with the default" "$(launch 1)" "\"$PR\" --profile \"RyuPlayer\" --fullscreen"

echo "2. a second install of Eden, from another folder"
pic es_name "feed+pick=$P2::emus-add" 20 "NOP@0" # (the name entry stays open: the install is there under its suggested name)
expect "the first install is untouched" "$(q "c['emulators']['eden']")" "$P1"
expect "the second is an install of its own" "$(q "inst['eden.2']['base'] + ' | ' + inst['eden.2']['name'] + ' | ' + inst['eden.2']['exe']")" "eden | Eden (nightly) | $P2"
expect "\"emulators\" holds only what 0.1.0 knows" "$(q "sorted(c['emulators'])")" "['eden', 'ryujinx']"
expect "its row" "$(row "Eden (nightly)")" "Mismos datos que Eden"
expect "the first one's row" "$(row "Eden")" "Mismos datos que Eden (nightly)"
expect "the first user is who they are in the folder the two share" "$(q "c['users'][0]['emu'].get('eden.2')")" "$PE"
run "feed+name=Eden de pruebas::emus-manage-eden.2:rename" 10 "NOP@0"
expect "renamed" "$(q "inst['eden.2']['name']")" "Eden de pruebas"
cp "$CFG" "$T/keep/before_again.json"
pic es_already "feed+pick=$P2::emus-add" 20 "NOP@0"
if cmp -s "$CFG" "$T/keep/before_again.json"; then ok "the same program again: nothing changes"; else bad "adding the same program again changed the file"; fi
run "emus-manage-eden.2:remove" 10 "NOP@0"
hasnot "removed: no \"emuInstalls\" key again" "$(cat "$CFG")" emuInstalls
expect "... and nobody is anybody there any more" "$(q "c['users'][0]['emu'].get('eden.2')")" "None"
pic es_share_eden "feed+pick=$P2+name=Eden nightly::emus-add" 20 "NOP@0"
expect "added again with a name typed at once" "$(q "inst['eden.2']['name']")" "Eden nightly"

echo "3. one install is the default, the other a game's own: each starts its own program"
run "emus-manage-eden.2:default" 10 "NOP@0"
expect "the default" "$(q "c['defaultEmu']")" "eden.2"
has "game B (no emulator of its own) starts the second install" "$(launch 1)" "\"$P2\" -u 0 -f -g"
has "game A (its own: the first install) starts the first" "$(launch 0)" "\"$P1\" -u 0 -f -g"
edit "c['perGame']['$GB'] = 'eden'; c['perGame']['$GA'] = 'eden.2'"
has "the other way round: game A" "$(launch 0)" "\"$P2\" -u 0 -f -g"
has "the other way round: game B" "$(launch 1)" "\"$P1\" -u 0 -f -g"
edit "del c['perGame']['$GB']; c['perGame']['$GA'] = 'eden'"

echo "4. the second install with a data folder of its own"
run "emus-manage-eden.2:remove" 10 "NOP@0"
cp "$T/appdata/eden/$YPROF" "$T/keep/eden_profiles.dat"
yuzuprof "$T/emu/Eden-nightly/user" $PN nightuser
cp "$T/emu/Eden-nightly/user/$YPROF" "$T/keep/night_profiles.dat"
run "feed+pick=$P2+name=Eden nightly::emus-add" 20 "NOP@0"
expect "its row" "$(row "Eden nightly")" "Datos propios, junto al programa"
expect "the first one's row" "$(row "Eden")" "Datos en la carpeta del usuario"
expect "the first user is the profile its own folder was used with" "$(q "c['users'][0]['emu'].get('eden.2')")" "$PN"
if cmp -s "$T/appdata/eden/$YPROF" "$T/keep/eden_profiles.dat"; then ok "the first install's account file is untouched"; else bad "the first install's account file changed"; fi
python - "$(W "$T/emu/Eden-nightly/user/$YPROF")" "$(W "$T/keep/night_profiles.dat")" <<'PY'
import sys
new, old = (open(f, 'rb').read() for f in sys.argv[1:3])
same = new[0x10:0x10 + 0xC8] == old[0x10:0x10 + 0xC8]
print(('  ok   ' if same and b'Luis' in new else '  FAIL ') + 'its own account file: the emulator\'s record byte-identical (%s), the second user added (%s)' % (same, b'Luis' in new))
sys.exit(0 if same and b'Luis' in new else 1)
PY
fails=$((fails+$?))
edit "c['defaultEmu'] = 'eden.2'"
has "a start as the first user: that profile, in that program" "$(launch 1)" "\"$P2\" -u 0 -f -g"

echo "5. a program NSW-Home does not know, added as based on yuzu (its data beside it)"
yuzuprof "$T/emu/Fork/user" $PF forkuser
pic es_based "feed+pick=$PFK::emus-add" 20 "NOP@0"
hasnot "asking is not adding" "$(cat "$CFG")" custom
pic es_customname "feed+pick=$PFK::emus-add" 40 "A@5"
hasnot "nor is the name entry" "$(cat "$CFG")" custom
run "feed+pick=$PFK+name=Zumo::emus-add" 40 "A@5"
expect "the entry" "$(q "[inst['custom.1'][k] for k in ('base', 'custom', 'name', 'exe', 'dir', 'data')]")" "['yuzu', True, 'Zumo', '$(echo "$PFK" | sed 's/\\/\\\\/g')', 'zumo', '']"
expect "its row" "$(row "Zumo")" "Datos propios, junto al programa"
expect "its data folder is read: the first user is the profile found there" "$(q "c['users'][0]['emu'].get('custom.1')")" "$PF"
edit "c['defaultEmu'] = 'custom.1'"
has "its command line is the yuzu family's" "$(launch 1)" "\"$PFK\" -u 0 -f -g"

echo "6. another, added as based on Ryujinx (no folder of its own: the shared one)"
pic es_share_ryu "feed+pick=$PRF+name=Ryu Fork::emus-add" 40 "DOWN@5,A@10"
expect "the entry" "$(q "[inst['custom.2'][k] for k in ('base', 'custom', 'name', 'dir', 'data')]")" "['ryujinx', True, 'Ryu Fork', '', '']"
expect "its row" "$(row "Ryu Fork")" "Mismos datos que Ryujinx"
expect "who is who is the same as in Ryujinx" "$(q "c['users'][0]['emu'].get('custom.2')")" "$U1"
edit "c['defaultEmu'] = 'custom.2'"
has "its command line is the Ryujinx family's, as the profile read from the shared folder" "$(launch 1)" "\"$PRF\" --profile \"RyuPlayer\" --fullscreen"

echo "7. a yuzu-based program whose data folder is in none of the usual places"
yuzuprof "$T/emu/NoData/datos" $PM mysteryuser
pic es_datafolder "feed+pick=$PND+name=Misterio::emus-add" 40 "A@5"
pic es_notdata "feed+pick=$PND+name=Misterio+pick=$(W "$T/games")::emus-add" 60 "A@5,A@25"
hasnot "a folder that is not a data folder: nothing is added" "$(cat "$CFG")" custom.3
run "feed+pick=$PND+name=Misterio+pick=$(W "$T/emu/NoData/datos")::emus-add" 60 "A@5,A@25"
expect "the folder pointed at is kept" "$(q "inst['custom.3']['data']")" "$(W "$T/emu/NoData/datos")"
expect "... and read" "$(q "c['users'][0]['emu'].get('custom.3')")" "$PM"
has "its row says where" "$(row "Misterio")" "datos"
run "emus-manage-custom.3:remove" 10 "NOP@0"
run "feed+pick=$PND+name=Misterio::emus-add" 60 "A@5,DOWN@25,A@30"
expect "\"not opened yet\": the usual place, named after the program" "$(q "[inst['custom.3'][k] for k in ('dir', 'data')]")" "['mystery', '']"
expect "its row" "$(row "Misterio")" "Datos en la carpeta del usuario"
run "feed+pick=$(W "$T/games")::emus-manage-custom.3:folder" 10 "NOP@0"
expect "a wrong folder is refused later too" "$(q "inst['custom.3']['data']")" ""
run "feed+pick=$(W "$T/emu/NoData/datos")::emus-manage-custom.3:folder" 10 "NOP@0"
expect "the data folder changed afterwards" "$(q "inst['custom.3']['data'] + ' | ' + str(c['users'][0]['emu'].get('custom.3'))")" "$(W "$T/emu/NoData/datos") | $PM"
edit "c['defaultEmu'] = 'custom.3'"
has "its command line" "$(launch 1)" "\"$PND\" -u 0 -f -g"

echo "8. Lichii"
yuzuprof "$T/appdata/lichii" $PL lichiiuser
run "feed+pick=$PLI::emus-add" 20 "NOP@0"
expect "known by its program's name, kept where 0.1.0 does not look" "$(q "str(inst['lichii']) + ' | ' + str('lichii' in c['emulators'])")" "{'id': 'lichii', 'exe': '$(echo "$PLI" | sed 's/\\/\\\\/g')'} | False"
expect "its row" "$(row "Lichii")" "Datos en la carpeta del usuario"
expect "its folder in the user's profile is read" "$(q "c['users'][0]['emu'].get('lichii')")" "$PL"
edit "c['defaultEmu'] = 'lichii'"
has "its command line" "$(launch 1)" "\"$PLI\" -u 0 -f -g"
mkdir -p "$(dirname "$LI")/user"
expect "with a \"user\" folder beside it" "$(row "Lichii")" "Datos propios, junto al programa"
rmdir "$(dirname "$LI")/user"

echo "9. the first install renamed"
run "feed+name=Eden estable::emus-manage-eden:rename" 10 "NOP@0"
expect "only its name is kept apart" "$(q "str(inst['eden']) + ' | ' + c['emulators']['eden']")" "{'id': 'eden', 'name': 'Eden estable'} | $P1"
has "its row" "$(rows)" "Eden estable	"
cp "$CFG" "$T/keep/full.json"
run "feed+name=Eden::emus-manage-eden:rename" 10 "NOP@0"
expect "back to its own name: nothing kept" "$(q "'eden' in inst")" "False"
cp "$T/keep/full.json" "$CFG"

pics() { # every screen that lists or picks an emulator, in the language of the configuration: pics <prefix>
  pic $1_list emus 10 "NOP@0"
  pic $1_default emus-default 20 "A@2"
  pic $1_manage emus-manage-custom.3 10 "NOP@0"
  pic $1_based "feed+pick=$(W "$T/emu/Other/other.exe")::emus-add" 20 "NOP@0"
  pic $1_name "feed+pick=$(W "$T/emu/Other/other.exe")::emus-add" 40 "A@5"
  pic $1_datafolder "feed+pick=$(W "$T/emu/Other/other.exe")+name=Otro::emus-add" 40 "A@5"
  pic $1_notdata "feed+pick=$(W "$T/emu/Other/other.exe")+name=Otro+pick=$(W "$T/games")::emus-add" 60 "A@5,A@25"
  pic $1_already "feed+pick=$P2::emus-add" 20 "NOP@0"
  pic $1_options emus-options-1l 10 "NOP@0"
  pic $1_options2 emus-options-2 30 "NOP@0"
  pic $1_setup "setup-emu-1l" 10 "NOP@0"
  pic $1_setup2 "setup-emu-2" 30 "NOP@0"
  pic $1_setup_based "setup-emu+pick=$(W "$T/emu/Other/other.exe")" 60 "DOWN@2,DOWN@4,DOWN@6,DOWN@8,DOWN@10,DOWN@12,DOWN@14,DOWN@16,UP@20,A@30"
  pic $1_running "emus-manage-eden" 60 "RUN@0,DOWN@5,DOWN@8,DOWN@11,DOWN@14,DOWN@17,A@30"
  cp "$T/keep/full.json" "$CFG"
  edit "c['console']['system.language'] = '$2'"
  run "emus-manage-custom.2:remove" 10 "NOP@0"
  pic $1_share "feed+pick=$PRF+name=Ryu Fork::emus-add" 40 "DOWN@5,A@10"
  cp "$T/keep/full.json" "$CFG"
}
echo "10. pictures of every screen that lists or picks an emulator (Spanish, English)"
mkdir -p "$T/emu/Other"; : > "$T/emu/Other/other.exe"
cp "$T/keep/full.json" "$T/keep/full_es.json"
pics es EUes
edit "c['console']['system.language'] = 'USen'"
cp "$CFG" "$T/keep/full.json"
pics en USen
cp "$T/keep/full_es.json" "$T/keep/full.json"; cp "$T/keep/full.json" "$CFG"
if cmp -s "$T/shots/es_list.png" "$T/shots/en_list.png"; then bad "the Spanish and English lists are the same picture"; else ok "the two languages differ"; fi

echo "11. an install a game points to is removed: the game goes back to the default"
edit "c['perGame']['$GA'] = 'eden.2'; c['defaultEmu'] = 'eden.2'"
has "before: game A starts it" "$(launch 0)" "\"$P2\" "
run "emus-manage-eden.2:remove" 10 "NOP@0"
expect "the game's own choice is gone, the default moved on" "$(q "str(c['perGame'].get('$GA')) + ' | ' + c['defaultEmu'] + ' | ' + str('eden.2' in inst)")" "None | ryujinx | False"
has "game A starts with the default" "$(launch 0)" "\"$PR\" --profile \"RyuPlayer\" --fullscreen"
echo "    ids that nothing answers to any more (a file edited by hand, or back from 0.1.0)"
edit "c['perGame']['$GA'] = 'eden.9'; c['defaultEmu'] = 'eden.9'"
L="$(launch 0)"
has "game A starts with a configured install, no crash: the first of the list" "$L" "\"$PR\" --profile \"RyuPlayer\" --fullscreen \"$(W "$T/games/a.nsp")\""
expect "... which is the one Settings names as the default" "$(row "Emulador predeterminado")" "Ryujinx"
nsw "$EXE" --no-setup --shot "dumpoptions+$GA:$(W "$T/opt.txt")" "$(W "$T/seq.png")" || bad "options: exit $?"
has "its options: the default is the one ticked" "$(grep -a "Predeterminado (" "$T/opt.txt" | cut -f3,4)" "	✓"
has "... and named there too" "$(grep -a "Predeterminado (" "$T/opt.txt" | cut -f3)" "Ryujinx"
pic es_stale emus-options 10 "NOP@0"
run $SAVES 30 "$SAVESCRIPT"
expect "a save writes the default that is in use" "$(q "c['defaultEmu']")" "ryujinx"
cp "$T/keep/full.json" "$CFG"
echo "    the configuration read a second time in the same run (data brought from a folder)"
run $SAVES 30 "$SAVESCRIPT"; cp "$CFG" "$T/keep/saved_once.json"
cp "$T/keep/full.json" "$CFG"
run "reload::$SAVES" 30 "$SAVESCRIPT"
if cmp -s "$CFG" "$T/keep/saved_once.json"; then ok "read twice, then saved: the same file as read once"; else bad "the second read of the configuration lost or kept something it should not"; fi
expect "... with every install in it" "$(q "sorted(inst)")" "['custom.1', 'custom.2', 'custom.3', 'eden', 'eden.2', 'lichii']"
cp "$T/keep/full.json" "$CFG"

echo "12. an install pointed at another program (a newer release unpacked in another folder)"
mkdir -p "$T/emu/Eden-new" "$T/emu/Other"; : > "$T/emu/Eden-new/eden.exe"; : > "$T/emu/Other/other.exe"
PNEW="$(W "$T/emu/Eden-new/eden.exe")"; POTHER="$(W "$T/emu/Other/other.exe")"
edit "c['perGame']['$GA'] = 'eden.2'; c['defaultEmu'] = 'eden.2'"
cp "$CFG" "$T/keep/before_program.json"
pic es_notsame "feed+pick=$POTHER::emus-manage-eden.2:program" 10 "NOP@0"
if cmp -s "$CFG" "$T/keep/before_program.json"; then ok "a program that is not that emulator: refused, nothing changes"; else bad "a program of another kind was taken"; fi
pic es_program_taken "feed+pick=$PR::emus-manage-eden.2:program" 10 "NOP@0"
if cmp -s "$CFG" "$T/keep/before_program.json"; then ok "another install's program: refused, nothing changes"; else bad "another install's program was taken"; fi
run "feed+pick=$PNEW::emus-manage-eden.2:program" 10 "NOP@0"
expect "the same install with the new program: its name, the default and the game's choice stay" "$(q "inst['eden.2']['exe'] + ' | ' + inst['eden.2']['name'] + ' | ' + c['defaultEmu'] + ' | ' + c['perGame']['$GA'] + ' | ' + str(len(inst))")" "$PNEW | Eden nightly | eden.2 | eden.2 | 6"
has "game A starts the new program" "$(launch 0)" "\"$PNEW\" -u 0 -f -g"
run "feed+pick=$POTHER::emus-manage-custom.1:program" 10 "NOP@0"
expect "a program added by hand takes any program the table does not know" "$(q "inst['custom.1']['exe'] + ' | ' + inst['custom.1']['name']")" "$POTHER | Zumo"
pic es_manage_eden2 emus-manage-eden.2 10 "NOP@0"
echo "    the assistant, given the program of an emulator that is configured: it takes that install's place"
seed EUes
run "setup-emu+pick=$P2" 60 "DOWN@2,DOWN@4,DOWN@6,DOWN@8,DOWN@10,DOWN@12,DOWN@14,DOWN@16,UP@20,A@30"
expect "one Eden, at the new program, and it is the default" "$(q "c['emulators']['eden'] + ' | ' + c['defaultEmu'] + ' | ' + str(sorted(c['emulators'])) + ' | ' + str('emuInstalls' in c)")" "$P2 | eden | ['eden', 'ryujinx'] | False"
cp "$T/keep/full.json" "$CFG"

echo "13. two installs on one data folder: its pictures are in the Album once"
mkdir -p "$T/appdata/Ryujinx/screenshots"
cp "$T/shots/es_list.png" "$T/appdata/Ryujinx/screenshots/${GA}_2026-11-01_10-00-00-000.png"
expect "(Ryu Fork shares Ryujinx's folder)" "$(row "Ryu Fork")" "Mismos datos que Ryujinx"
nsw "$EXE" --no-setup --shot album "$(W "$T/shots/album_two.png")" || bad "album: exit $?"
edit "c['emuInstalls'] = [i for i in c['emuInstalls'] if i['id'] != 'custom.2']"
nsw "$EXE" --no-setup --shot album "$(W "$T/shots/album_one.png")" || bad "album: exit $?"
if cmp -s "$T/shots/album_two.png" "$T/shots/album_one.png"; then ok "the same Album with and without the second install"; else bad "the Album differs with a second install on the same folder (a picture listed twice?)"; fi
rm -rf "$T/appdata/Ryujinx/screenshots"
cp "$T/keep/full.json" "$CFG"

if [ -n "$OLD" ]; then
  echo "14. the released 0.1.0 on a file this build wrote with installs in it"
  edit "c['perGame']['$GA'] = 'eden.2'; c['defaultEmu'] = 'custom.1'"
  cp "$CFG" "$T/keep/new_full.json"
  nsw "$OLD" --no-setup --shot home "$(W "$T/shots/old_home.png")"; expect "it starts" "$?" "0"
  nsw "$OLD" --no-setup --shot settings "$(W "$T/shots/old_settings.png")"; expect "its settings open" "$?" "0"
  if cmp -s "$CFG" "$T/keep/new_full.json"; then ok "it leaves the file alone while it only shows the menu"; else bad "0.1.0 changed the file by starting"; fi
  L="$(launch 0 "$OLD")"
  if echo "$L" | grep -qF -e "\"$P1\" " -e "\"$PR\" "; then ok "game A (its own emulator is an install 0.1.0 does not know) starts with an emulator of its table"; else bad "0.1.0 would run [$L]"; fi
  cp "$T/keep/new_full.json" "$CFG" # (a start saves, and what 0.1.0 saves has no installs)
  L="$(launch 1 "$OLD")"
  if echo "$L" | grep -qF -e "\"$P1\" " -e "\"$PR\" "; then ok "game B (the default is a program 0.1.0 does not know) too"; else bad "0.1.0 would run [$L]"; fi
  cp "$T/keep/new_full.json" "$CFG"
  nsw "$OLD" --no-setup --shotseq $SAVES "" 30 "$SAVESCRIPT" || bad "0.1.0 saving: exit $?"
  expect "after it saved: its own emulators are as they were" "$(q "sorted(c['emulators'].items()) == [('eden', r'$P1'), ('ryujinx', r'$PR')]")" "True"
  expect "... the further installs are gone from the file (it does not know the key)" "$(q "'emuInstalls' in c")" "False"
  run home 5
  L="$(launch 0)"
  has "this build on that file: starts, game A with a configured emulator (the first of the list)" "$L" "\"$PR\" --profile \"RyuPlayer\" --fullscreen \"$(W "$T/games/a.nsp")\""
  expect "... which Settings names as the default" "$(row "Emulador predeterminado")" "Ryujinx"
  cp "$T/keep/full.json" "$CFG"
fi

echo
echo "pictures: $(W "$T/shots")"
[ $fails = 0 ] && echo "ALL OK" || echo "FAILURES: $fails"
exit $fails
