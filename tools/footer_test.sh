#!/bin/bash
# Footer hints (issue #18, Neyyorn's English order screen: "Controller Not Connecting" and
# "Search for Controllers" were drawn over the next hints). Every screen with footer hints,
# in both menu styles and both themes, in all 16 languages and at 1920x1080, 2560x1440,
# 1280x720 and 2560x1080: each still writes where the build put each footer piece
# (NSWHOME_FOOTDUMP) and tools/footer_check.py fails any two that touch or one that leaves
# the footer's room; it also lists what overlapped before the fix. Then the Spanish stills
# of the screens whose layout changed are compared with REF's, which must be identical.
#   bash tools/footer_test.sh
#   EXE=<program>   the build to test (default build/dev.exe)
#   REF=<program>   a build to compare the Spanish stills with (default ../../dockside/build/dev.exe)
#   T=<folder>      where to work (default: nswhome_footer_test in the temporary directory; emptied first)
#   LANGS=, SIZES=, STATES=   to narrow the sweep; JOBS= stills at once (default 4)
cd "$(dirname "$0")/.."
EXE=${EXE:-./build/dev.exe}
REF=${REF:-../../dockside/build/dev.exe}
T=${T:-${TMPDIR:-/tmp}/nswhome_footer_test}
JOBS=${JOBS:-4}
rm -rf "$T"
mkdir -p "$T/appdata" "$T/empty" "$T/shots" "$T/dumps" "$T/runs"
W() { cygpath -w "$1"; }
unset NSWHOME_LIVE DOCKSIDE_LIVE NSWHOME_LANGMISS NSWHOME_SHOTSIZE NSWHOME_FOOTDUMP
python tools/allgrid_check.py setup "$(W "$T")" 20 >/dev/null || exit 1
LANGS=${LANGS:-"JPja USen EUen EUfr USfr EUde EUit EUes USes CNzh TWzh KRko EUnl EUpt USpt EUru"}
SIZES=${SIZES:-"1920x1080 2560x1440 1280x720 2560x1080"}
BASES="home all settings settings-cat settings-last user user-icon user-new who users album album-demo album-go album-sort
       pads on-pads pads-order on-pads-order padtest padtest-set padcal padcal-set padcal-done remap remap-set
       padmap-list padmap-pad padmap-none swkbd web options dialog launch sys last mouse-pick setup
       content content-cheats netplay"
if [ -z "$STATES" ]; then
  for b in $BASES; do for st in -1 -1l -2 -2l; do STATES="$STATES $b$st"; done; done
fi
# One still: its own copy of the data folder, so that stills can be made side by side.
still() { # <program> <lang> <size> <state> <png> [dump]
  local run="$T/runs/$2_$3_$4_$$_$RANDOM"
  cp -r "$T/data" "$run"
  NSWHOME_FOOTDUMP=${6:+$(W "$6")} NSWHOME_SHOTSIZE=$3 NSWHOME_DATA="$(W "$run")" NSWHOME_EMUDATA="$(W "$T/appdata")" \
    USERPROFILE="$(W "$T/empty")" LOCALAPPDATA="$(W "$T/empty")" ProgramFiles="$(W "$T/empty")" \
    "$1" --shot "lang:$2:$4" "$(W "$5")" >/dev/null 2>&1
  rm -rf "$run"
}
n=0
for lang in $LANGS; do
  for size in $SIZES; do
    for st in $STATES; do
      still "$EXE" $lang $size $st "$T/shots/x_${lang}_${size}_$st.png" "$T/dumps/${lang}_${size}_$st.txt" &
      n=$((n+1))
      [ $((n % JOBS)) -eq 0 ] && wait
    done
  done
  wait
  rm -f "$T"/shots/x_*.png
  echo "  $lang done"
done
wait
fails=0
python tools/footer_check.py "$(W "$T/dumps")" > "$T/report.txt" || fails=$((fails+1))
grep -v "^NOFOOTER" "$T/report.txt" | grep -v "^BEFORE" | head -40
echo "(what overlapped before the fix, and the stills without a footer: $T/report.txt)"
if [ -f "$REF" ]; then
  same=0 m=0
  for size in 1920x1080 2560x1440 1280x720 2560x1080; do
    for st in on-pads-order-2 on-pads-order-2l pads-order-2 padtest-2 padtest-1 album-go-2 all-2 all-1 home-2 home-1l settings-2l pads-2; do
      a="$T/shots/es_${size}_$st.png" b="$T/shots/ref_${size}_$st.png"
      still "$EXE" EUes $size $st "$a"; still "$REF" EUes $size $st "$b"
      m=$((m+1))
      if python tools/ultrawide_check.py same "$(W "$a")" "$(W "$b")" >/dev/null; then same=$((same+1))
      else
        still "$EXE" EUes $size $st "$a"; still "$REF" EUes $size $st "$b" # (the clock may have turned over)
        if python tools/ultrawide_check.py same "$(W "$a")" "$(W "$b")" >/dev/null; then same=$((same+1))
        else echo "  FAIL Spanish $size $st differs from $REF"; fails=$((fails+1)); fi
      fi
    done
  done
  echo "Spanish: $same of $m identical to the reference"
fi
[ $fails -eq 0 ] && echo "footer_test: all passed" || { echo "footer_test: $fails failed"; exit 1; }
