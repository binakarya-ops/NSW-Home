#!/bin/bash
# Checks that the pad a game is started with is the game's player 1 (pads.h, "the pad in hand";
# padcfg.h; data.cpp, PadOrderApply), end to end and offscreen:
#   bash tools/padgame_test.sh
# Everything is made here, in a folder of the temporary directory: the "emulators" are empty
# program files, their settings files are written by this script, the pads are made-up ones
# (the test state "padgame:<who>:<title id>:<pads>::<state>" of ui.cpp), and NSW-Home runs on a
# data folder of its own with a stand-in for the user's profile folder. Nothing of this PC's
# emulators or of the real data folder is read or written, no emulator is started and no real
# pad is read.
#   EXE=<program>   the build to test (default build/dev.exe)
#   T=<folder>      where to work (default: nswhome_padgame_test in the temporary directory; it
#                   is emptied first)
cd "$(dirname "$0")/.."
EXE=${EXE:-./build/dev.exe}
T=${T:-${TMPDIR:-/tmp}/nswhome_padgame_test}
rm -rf "$T"
mkdir -p "$T/data" "$T/appdata" "$T/empty" "$T/shots"
W() { cygpath -w "$1"; }
export NSWHOME_DATA="$(W "$T/data")" NSWHOME_EMUDATA="$(W "$T/appdata")"
unset NSWHOME_LIVE DOCKSIDE_LIVE NSWHOME_LANGMISS
# (A start without a configuration file would search this PC for emulators: every run here has
# one, and the search is pointed at an empty folder all the same.)
nsw() { USERPROFILE="$(W "$T/empty")" LOCALAPPDATA="$(W "$T/empty")" ProgramFiles="$(W "$T/empty")" "$@"; }
fails=0
ok() { echo "  ok   $1"; }
bad() { echo "  FAIL $1"; fails=$((fails+1)); }

R1="$T/emu/Ryujinx/Ryujinx.exe"; E1="$T/emu/Eden/eden.exe"; E2="$T/emu/Eden-nightly/eden.exe"; RF="$T/emu/RyuFork/ryufork.exe"
for f in "$R1" "$E1" "$E2" "$RF"; do mkdir -p "$(dirname "$f")"; : > "$f"; done
GAME=0100ABCD12340000

# The owner's DualSense as his emulators name it: on a cable (version 0100) and on Bluetooth
# (version 0000; the yuzu family's with SDL 2's bus 3 and with SDL 3's bus 5).
RUSB=0-56570003-054c-0000-e60c-000000016800; RBT=0-56570003-054c-0000-e60c-000000006800
YUSB=030000004c050000e60c000000016800; YBT2=030000004c050000e60c000000006800; YBT3=050000004c050000e60c000000006800

# The settings files, the configuration, and what is asked of them afterwards.
py() { python tools/padgame_files.py "$(W "$T")" "$@"; }
# check "<what>" <python expression> : true or false, printed by padgame_files.py
check() { if [ "$(py eval "$2")" = "True" ]; then ok "$1"; else bad "$1 [$2]"; fi; }
# run <default emulator> <who> <title id> "<pads>" [console key=value ...]
run() {
  local emu="$1" who="$2" title="$3" pads="$4"; shift 4
  py config "$emu" "$@"
  nsw "$EXE" --shot "padgame:$who:$title:$pads::home" "$(W "$T/shots/last.png")" >/dev/null 2>&1
}

echo "Ryujinx: set up for the pad on a cable, the game started with the same pad on Bluetooth"
RY="$T/appdata/Ryujinx/Config.json"
py ryu "$(W "$RY")" "$RUSB=Player1"
run ryujinx 0 "" "ds5bt"
check "the pad on Bluetooth is Player1" "ryu(r'$(W "$RY")')['$RBT'] == 'Player1'"
check "the entry of the pad on a cable is still there, as Player2" "ryu(r'$(W "$RY")')['$RUSB'] == 'Player2'"
check "the new entry is the old one but for id and player (mapping, motion, vibration, dead zones)" "same(r'$(W "$RY")', '$RBT', '$RUSB')"
check "everything else in the file is as it was" "rest(r'$(W "$RY")')"
check "the file as it was is kept beside it" "kept(r'$(W "$RY")')"

echo "Ryujinx: both pads connected and set up, the game started with the second"
py ryu "$(W "$RY")" "$RUSB=Player1" "$RBT=Player2"
run ryujinx - "" "ds5 ds5bt"
check "nobody pressed anything: the menu's order, nothing written" "untouched(r'$(W "$RY")')"
run ryujinx 1 "" "ds5 ds5bt"
check "started with the second pad: it is Player1, the other Player2" "ryu(r'$(W "$RY")') == {'$RBT': 'Player1', '$RUSB': 'Player2'}"
check "only the two player numbers changed" "diffbytes(r'$(W "$RY")') == 2"
run ryujinx 0 "" "ds5 ds5bt"
check "started with the first pad again: the original file, byte for byte" "asseed(r'$(W "$RY")')"
run ryujinx k "" "ds5 ds5bt" pads.order="fake:1|fake:0"
check "started from the keyboard: the remembered order (second pad first) decides" "ryu(r'$(W "$RY")') == {'$RBT': 'Player1', '$RUSB': 'Player2'}"
py ryu "$(W "$RY")" "$RUSB=Player1" "$RBT=Player2"
run ryujinx 1 "" "ds5 ds5bt" pads.follow=off
check "\"pads.follow\" = \"off\": the menu's order although the second pad started the game" "untouched(r'$(W "$RY")')"

echo "Ryujinx: no pad connected"
py ryu "$(W "$RY")" "$RUSB=Player1" "keyboard=Player2"
run ryujinx - "" ""
check "the file is left alone" "untouched(r'$(W "$RY")')"
run ryujinx k "" ""
check "... also when a key was pressed" "untouched(r'$(W "$RY")')"

echo "Ryujinx: a pad no entry can be made for"
py ryu "$(W "$RY")" "$RUSB=Player1"
run ryujinx 0 "" "xbox ds5"
check "an XInput pad started the game, the configured pad is second: that one stays Player1, nothing written" "untouched(r'$(W "$RY")')"
run ryujinx 0 "" "pro ds5"
check "a Pro Controller (only a Sony pad is set up): the same" "untouched(r'$(W "$RY")')"

echo "Ryujinx: Joy-Con set up as Player1 (the menu cannot tell a Joy-Con from its entry), a DualSense as Player2"
JCL=0-00000003-057e-0000-0620-000000006801
py ryu "$(W "$RY")" "$JCL=Player1" "$RUSB=Player2"
run ryujinx - "" "jc ds5"
check "nobody pressed anything: the Joy-Con keep Player1, nothing written" "untouched(r'$(W "$RY")')"
run ryujinx 0 "" "jc ds5"
check "the game started with the Joy-Con: the same" "untouched(r'$(W "$RY")')"
run ryujinx 0 "" "jcl ds5"
check "... with a single left Joy-Con: the same" "untouched(r'$(W "$RY")')"
run ryujinx 2 "" "jc ds5" # (the pair is two of the made-up pads)
check "the game started with the DualSense: it is Player1, the Joy-Con entry Player2" "ryu(r'$(W "$RY")') == {'$RUSB': 'Player1', '$JCL': 'Player2'}"

echo "Ryujinx: a settings file that cannot be replaced (read-only)"
py ryu "$(W "$RY")" "$RUSB=Player1"
attrib +R "$(W "$RY")"
run ryujinx 0 "" "ds5bt"
attrib -R "$(W "$RY")"
check "the file is as it was" "asseed(r'$(W "$RY")')"
if [ -e "$RY.dockside-tmp" ]; then bad "a temporary file was left beside it"; else ok "nothing is left beside it but the copy of the original"; fi
if [ "$(attrib "$(W "$RY.dockside-backup")" | cut -c1-12 | tr -d ' A')" = "" ]; then ok "... which is not read-only itself"; else bad "the copy of the original was left read-only"; fi
rm -f "$RY.dockside-backup"

echo "Ryubing: a game with settings of its own"
OWN="$T/appdata/Ryujinx/games/0100abcd12340000/Config.json"
py ryu "$(W "$RY")" "$RUSB=Player1" "$RBT=Player2"
py ryu "$(W "$OWN")" "$RUSB=Player1"
run ryujinx 1 $GAME "ds5 ds5bt"
check "the main file: second pad Player1" "ryu(r'$(W "$RY")') == {'$RBT': 'Player1', '$RUSB': 'Player2'}"
check "the game's own file too (an entry made there)" "ryu(r'$(W "$OWN")') == {'$RBT': 'Player1', '$RUSB': 'Player2'}"
py ryu "$(W "$OWN")" "$RUSB=Player1"
run ryujinx 1 0100ABCD56780000 "ds5 ds5bt"
check "another game: that file is not touched" "untouched(r'$(W "$OWN")')"

echo "yuzu family (Eden): both pads set up, the game started with the second"
ED="$T/appdata/eden/config/qt-config.ini"
py yuzu "$(W "$ED")" $YBT2 $YUSB
run eden - "" "ds5bt ds5"
check "nobody pressed anything: the menu's order, nothing written" "untouched(r'$(W "$ED")')"
run eden 1 "" "ds5bt ds5"
check "started with the pad on a cable: it is player 1, the other player 2" "yuzu(r'$(W "$ED")')[:2] == ['$YUSB', '$YBT2']"
check "each entry moved whole (mapping, sticks, motion, vibration strength)" "moved(r'$(W "$ED")', {0: 1, 1: 0})"
check "both are connected, nobody else" "connected(r'$(W "$ED")') == [0, 1]"
run eden 0 "" "ds5bt ds5"
check "started with the other pad again: [Controls] is the original, byte for byte" "controls(r'$(W "$ED")') == controls(r'$(W "$ED").seed')"

echo "yuzu family (Eden with SDL 3): set up over Bluetooth, the game started with the pad on a cable"
py yuzu "$(W "$ED")" $YBT3
run eden 0 "" "ds5"
check "player 1 is the pad on a cable" "yuzu(r'$(W "$ED")')[0] == '$YUSB'"
check "its lines are the user's with only the identifier changed" "copied(r'$(W "$ED")', 0, 0, '$YBT3', '$YUSB')"
check "the user's own entry is whole, as player 8, not connected" "moved(r'$(W "$ED")', {7: 0}) and connected(r'$(W "$ED")') == [0]"

echo "yuzu family: no pad connected"
py yuzu "$(W "$ED")" $YUSB
run eden - "" ""
check "[Controls] is left alone" "controls(r'$(W "$ED")') == controls(r'$(W "$ED").seed')"

echo "A second install of Eden, with its data beside the program"
E2D="$T/emu/Eden-nightly/user/config/qt-config.ini"
py yuzu "$(W "$ED")" $YBT2 $YUSB
py yuzu "$(W "$E2D")" $YBT2 $YUSB
run eden.2 1 "" "ds5bt ds5"
check "its own file has the pad in hand as player 1" "yuzu(r'$(W "$E2D")')[:2] == ['$YUSB', '$YBT2']"
check "the first install's file is not touched" "untouched(r'$(W "$ED")')"

echo "A program added by hand, based on Ryujinx, with a data folder pointed at"
FD="$T/forkdata/Config.json"
py ryu "$(W "$FD")" "$RUSB=Player1"
py ryu "$(W "$RY")" "$RUSB=Player1"
run custom.1 0 "" "ds5bt"
check "its own file has the pad in hand as Player1" "ryu(r'$(W "$FD")') == {'$RBT': 'Player1', '$RUSB': 'Player2'}"
check "Ryujinx's file is not touched" "untouched(r'$(W "$RY")')"

echo
if [ $fails = 0 ]; then echo "all passed"; else echo "$fails failed"; fi
exit $fails
