#!/bin/bash
# The text entry's on-screen keyboard (issue #9), end to end and offscreen: the first user's
# nickname is asked for as "Cambiar apodo" asks for it (test state "entry-rename"), typed with the
# pad alone, the mouse alone or the computer's keyboard, and accepted or backed out of; what was
# saved is read back from the configuration file. Both menu styles.
#   bash tools/osk_test.sh
#   EXE=<program>   the build to test (default build/dev.exe)
#   T=<folder>      where to work (default: nswhome_osk_test in the temporary directory; emptied first)
cd "$(dirname "$0")/.."
EXE=${EXE:-./build/dev.exe}
T=${T:-${TMPDIR:-/tmp}/nswhome_osk_test}
rm -rf "$T"
mkdir -p "$T/appdata" "$T/empty"
W() { cygpath -w "$1"; }
export NSWHOME_DATA="$(W "$T/data")" NSWHOME_EMUDATA="$(W "$T/appdata")"
unset NSWHOME_LIVE DOCKSIDE_LIVE NSWHOME_LANGMISS
nsw() { USERPROFILE="$(W "$T/empty")" LOCALAPPDATA="$(W "$T/empty")" ProgramFiles="$(W "$T/empty")" "$@"; }
fails=0
# run <style 1|2> <frames> <script>: a fresh data folder whose only user is "Jugador", the
# nickname entry open, the script played; prints the nickname saved afterwards.
run() {
  rm -rf "$T/data"; mkdir -p "$T/data"
  python -c "import json,sys; json.dump({'setupDone': True, 'menuStyle': int(sys.argv[1]), 'users': [{'id': '0123456789abcdef0123456789abcdef', 'name': 'Jugador'}]}, open(sys.argv[2], 'w'))" "$1" "$T/data/config.json"
  nsw "$EXE" --shotseq entry-rename "" "$2" "$3" >/dev/null 2>&1 || echo "(the run ended with $?)" >&2
  python tools/osk_test.py name "$T/data/config.json"
}
expect() { if [ "$2" = "$3" ]; then echo "  ok   $1: \"$2\""; else echo "  FAIL $1: \"$2\", wanted \"$3\""; fails=$((fails+1)); fi; }
plan() { python tools/osk_test.py plan "$@"; }
erase7="Y@2,Y@6,Y@10,Y@14,Y@18,Y@22,Y@26" # "Jugador" erased with Y

for style in 1 2; do
  echo "style $style"
  s=$(plan "Ñandú 2" 30 A)
  expect "the pad alone: erased with Y, typed (capital Ñ with L, ú on the accents' set with R, a space with X), A on Aceptar" "$(run $style 400 "$erase7,$s")" "Ñandú 2"
  s=$(plan "Eva" 30 PLUS)
  expect "accepted with +" "$(run $style 200 "$erase7,$s")" "Eva"
  s=$(plan "Zoe" 30 B+)
  expect "typed, then B once and +: B erased the last letter typed, the box stayed open" "$(run $style 200 "$erase7,$s")" "Zo"
  s=$(plan "Zoe" 30 B4)
  expect "typed, then B four times: three letters erased, the fourth backs out, nothing saved" "$(run $style 200 "$erase7,$s")" "Jugador"
  expect "nothing typed (two letters erased with Y), B: backs out at once" "$(run $style 60 "Y@2,Y@6,B@10,PLUS@16")" "Jugador"
  expect "two letters typed on the computer's keyboard, then B and Enter: B erased the last" "$(run $style 60 "CHAR:q@2,CHAR:r@4,B@8,ENTER@12")" "Jugadorq"
  expect "A as the entry opens (on Aceptar), after two letters erased with Y: taken as it is" "$(run $style 60 "Y@2,Y@6,A@12")" "Jugad"
  s=$(plan "abcdefghijkl" 30 A)
  expect "twelve letters into a nickname of ten: the first ten" "$(run $style 400 "$erase7,$s")" "abcdefghij"
  # The erase key on the keyboard itself: from Aceptar up to the row above, right to its last key,
  # up to the top row's last key (the erase key), A twice, + to accept.
  expect "the keyboard's own erase key, pressed with A" "$(run $style 80 "UP@2,RIGHT@6,UP@10,UP@14,UP@18,A@22,A@26,PLUS@34")" "Jugad"
  expect "the computer's keyboard: erased, typed, Enter" "$(run $style 80 "BKSP@2,BKSP@4,BKSP@6,BKSP@8,BKSP@10,BKSP@12,BKSP@14,CHAR:K@16,CHAR:i@18,CHAR:m@20,ENTER@24")" "Kim"
  expect "the computer's keyboard: Esc backs out" "$(run $style 60 "BKSP@2,CHAR:x@4,ESC@8")" "Jugador"
done

# The mouse alone (first style, whose box is 770 wide and centred): the keyboard's keys are
# 670 wide from x 305, rows 56 apart from y 254 (box at y 92: 536 tall), 11 to a row.
echo "style 1, the mouse"
kx() { python -c "import sys; u=(670-60)/11+6; print(round(305 + float(sys.argv[1]) * u - 3, 1))" "$1"; }
A_X=$(kx 0.5); ERASE_X=$(kx 10.5); OK_X=$(kx 9.75)
clicks="MCLICK:$ERASE_X:279@2"; for f in 6 10 14 18 22 26; do clicks="$clicks,MCLICK:$ERASE_X:279@$f"; done
expect "clicks: the erase key seven times, \"a\" twice, Aceptar" "$(run 1 80 "$clicks,MCLICK:$A_X:391@30,MCLICK:$A_X:391@34,MCLICK:$OK_X:503@40")" "aa"

echo "$fails failure(s)"
exit $((fails > 0))
