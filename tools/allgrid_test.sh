#!/bin/bash
# The all-software grid: the cursor's outline and the game's name point at the same tile in every
# frame of walks up and down the grid, in both styles, dark and light (issue #10; the checks are
# tools/allgrid_check.py's). Offscreen, on a library of stand-in dumps made here:
#   bash tools/allgrid_test.sh
#   EXE=<program>   the build to test (default build/dev.exe)
#   T=<folder>      where to work (default: nswhome_allgrid_test in the temporary directory; emptied first)
#   KEEP=1          keep every frame (in $T/<state>)
cd "$(dirname "$0")/.."
EXE=${EXE:-./build/dev.exe}
T=${T:-${TMPDIR:-/tmp}/nswhome_allgrid_test}
rm -rf "$T"
mkdir -p "$T/appdata" "$T/empty"
W() { cygpath -w "$1"; }
export NSWHOME_DATA="$(W "$T/data")" NSWHOME_EMUDATA="$(W "$T/appdata")"
unset NSWHOME_LIVE DOCKSIDE_LIVE NSWHOME_LANGMISS
nsw() { USERPROFILE="$(W "$T/empty")" LOCALAPPDATA="$(W "$T/empty")" ProgramFiles="$(W "$T/empty")" "$@"; }
N=48
python tools/allgrid_check.py setup "$(W "$T")" $N || exit 1
fails=0
# Down a row at a time, then held down (a repeat every 4 frames: the next move comes while the grid
# still glides), all the way up the same way, a step to the side and down again, and two more single
# moves down, each left time to settle (the first style's glide is checked on those).
WALK="DOWN@5,DOWN@20,DOWN@40,DOWN+@44,DOWN+@48,DOWN+@52,DOWN+@56,UP@80,UP+@84,UP+@88,UP+@92,UP+@96,UP+@100,UP@115,RIGHT@130,DOWN@140,DOWN@146,UP@150,DOWN@175,DOWN@195"
for st in "2 1" "2 0" "1 1" "1 0"; do
  set -- $st
  name="style $1, $([ $2 = 1 ] && echo dark || echo light)"
  python tools/allgrid_check.py style "$(W "$T")" $1 $2
  out="$T/s$1d$2"; mkdir -p "$out"
  nsw "$EXE" --shotseq all "$(W "$out")" 230 "$WALK" >/dev/null 2>&1 || { echo "  FAIL $name: the run ended badly"; fails=$((fails+1)); continue; }
  echo "$name"
  if python tools/allgrid_check.py check "$(W "$out")" $1 $2 $N "$WALK"; then echo "  ok   $name"; else echo "  FAIL $name"; fails=$((fails+1)); fi
  [ -n "$KEEP" ] || rm -rf "$out"
done
echo "$fails failure(s)"
exit $((fails > 0))
