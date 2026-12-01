#!/bin/bash
# Screens wider than 16:9 (issue #11), offscreen, on a library of stand-in dumps made here:
#   1. at 16:9 (and 4:3) this build draws exactly what 0.3.0 drew, screen by screen;
#   2. at 21:9 and 32:9 the page's ground reaches both edges, the users' pictures stay round
#      and in their corner, the middle of the pages is the 16:9 picture exactly (centred,
#      nothing stretched), the launch screen is black to the edges;
#   3. what keeps to a corner (the album's sort and scroll mark, the capture notice) or to a
#      centred panel (the options panel's hints) is drawn there, as on 16:9;
#   4. a click at a pixel lands on the item drawn there, also beyond the 16:9 space.
# The checks are tools/ultrawide_check.py's.
#   bash tools/ultrawide_test.sh
#   EXE=<program>   the build to test (default build/dev.exe)
#   REF=<program>   the build to compare with at 16:9 (default ../../dockside/build/dev.exe: the main
#                   copy's build beside a worker's copy in dockside_w\<name>, 0.3.0;
#                   none there: part 1 is left out)
#   T=<folder>      where to work (default: nswhome_ultrawide_test in the temporary directory; emptied first)
#   KEEP=1          keep the pictures (in $T/shots)
cd "$(dirname "$0")/.."
EXE=${EXE:-./build/dev.exe}
REF=${REF:-../../dockside/build/dev.exe}
T=${T:-${TMPDIR:-/tmp}/nswhome_ultrawide_test}
rm -rf "$T"
mkdir -p "$T/appdata" "$T/empty" "$T/shots"
W() { cygpath -w "$1"; }
unset NSWHOME_LIVE DOCKSIDE_LIVE NSWHOME_LANGMISS NSWHOME_SHOTSIZE
CHECK="python tools/ultrawide_check.py"
python tools/allgrid_check.py setup "$(W "$T")" 20 || exit 1
# Every run starts from the same data folder (made once, so that the friend code and
# whatever a first start writes are the same in every picture).
run() { # <program> <size> <args...>
  local exe=$1 size=$2; shift 2
  rm -rf "$T/run"; cp -r "${DATA:-$T/data}" "$T/run"
  NSWHOME_SHOTSIZE=$size NSWHOME_DATA="$(W "$T/run")" NSWHOME_EMUDATA="$(W "$T/appdata")" \
    USERPROFILE="$(W "$T/empty")" LOCALAPPDATA="$(W "$T/empty")" ProgramFiles="$(W "$T/empty")" "$exe" "$@" >/dev/null 2>&1
}
shot() { run "$1" "$2" --shot "$3" "$(W "$4")"; }
shot "$EXE" 1920x1080 home "$T/prime.png"; rm -rf "$T/data"; mv "$T/run" "$T/data"
# The same with an emulator set (a file that is never started: a click on a game then
# reaches the launch, which --log writes down, instead of the "no emulator" notice).
cp -r "$T/data" "$T/data_emu"
python - "$T/data_emu/config.json" "$(W "$T/empty/eden.exe")" <<'EOF2' || exit 1
import json, sys
c = json.load(open(sys.argv[1], encoding="utf-8"))
c["emulators"] = {"eden": sys.argv[2]}
json.dump(c, open(sys.argv[1], "w", encoding="utf-8"))
EOF2
fails=0
fail() { echo "  FAIL $*"; fails=$((fails+1)); }

SCREENS="home-1 home-1l home-2 home-2l all-1 all-2 all-2l settings-1 settings-2 settings-2l user-1 user-2 dialog-1 dialog-2
         launch-1 launch-2 who-2 album-2 pads-2 options-2 sys-1 sys-2 last-1 last-2 users-2 mouse-pick-2 capture-notice-2 album-demo-2"
if [ -x "$REF" ] || [ -f "$REF" ]; then
  echo "16:9 and 4:3: the same pictures as $REF"
  for size in 1920x1080 2560x1440 1280x720 1440x1080; do
    n=0; bad=0
    for s in $SCREENS; do
      a="$T/shots/same_${size}_$s.png" b="$T/shots/ref_${size}_$s.png"
      shot "$EXE" $size $s "$a"; shot "$REF" $size $s "$b"
      if ! $CHECK same "$(W "$a")" "$(W "$b")" >/dev/null; then
        # The clock may have turned over between the two: once more.
        shot "$EXE" $size $s "$a"; shot "$REF" $size $s "$b"
        $CHECK same "$(W "$a")" "$(W "$b")" || { fail "$size $s differs from the reference"; bad=$((bad+1)); }
      fi
      n=$((n+1))
    done
    echo "  $size: $((n-bad)) of $n screens identical"
  done
else
  echo "(no reference build at $REF: the 16:9 comparison is left out)"
fi

WIDE="home-1 home-2 all-2 settings-1 settings-2 user-2 dialog-2 launch-2"
for pair in 2560x1080:1920x1080 3440x1440:2560x1440 5120x1440:2560x1440 5120x2160:3840x2160; do
  size=${pair%%:*} flat=${pair##*:}
  echo "$size"
  mkdir -p "$T/shots/$size" "$T/shots/flat_$flat"
  for s in $WIDE settings-1 user-2; do
    [ -f "$T/shots/$size/$s.png" ] || shot "$EXE" $size $s "$T/shots/$size/$s.png"
    [ -f "$T/shots/flat_$flat/$s.png" ] || shot "$EXE" $flat $s "$T/shots/flat_$flat/$s.png"
  done
  $CHECK wide "$(W "$T/shots/$size")" $size "$(W "$T/shots/flat_$flat")" || fail "$size"
  # What keeps to a corner or to its panel, against the same part drawn 16:9: the options
  # panel's own footer (its hints inside the centred panel), the album's sort and count
  # (top right) and scroll mark (right edge), the capture notice (top left).
  for s in options-2 album-demo-2 capture-notice-2; do
    [ -f "$T/shots/$size/$s.png" ] || shot "$EXE" $size $s "$T/shots/$size/$s.png"
    [ -f "$T/shots/flat_$flat/$s.png" ] || shot "$EXE" $flat $s "$T/shots/flat_$flat/$s.png"
  done
  reg() { # <screen> <x0> <y0> <x1> <y1> <-1|0|1> <what>
    $CHECK region "$(W "$T/shots/$size/$1.png")" $size "$(W "$T/shots/flat_$flat/$1.png")" $2 $3 $4 $5 $6       || fail "$size $1: $7"
  }
  reg options-2 126 652 1154 718 0 "the options panel's footer is not the 16:9 one"
  reg album-demo-2 880 16 1280 82 1 "the album's sort and count are not in the top right corner"
  reg album-demo-2 1248 88 1280 640 1 "the album's scroll mark is not at the right edge"
  reg capture-notice-2 0 0 330 72 -1 "the capture notice is not in the top left corner"
  # The quick settings panel (HOME held; only the second style has it, issue #31), opened over
  # a running game and over HOME: its clock, wifi and battery sit on the panel, in the top
  # right corner, as on 16:9 (they were left at the 16:9 place, half off the panel).
  qshot() { # <game|home>: the panel at this size and at the flat one
    local q=$1 sz d steps out
    for sz in $size $flat; do
      d=$([ $sz = $size ] && echo "$T/shots/$size" || echo "$T/shots/flat_$flat")
      steps=$([ $q = game ] && echo "RUN@1,GHOME:1@2,GHOME:1@70" || echo "QUICK@2")
      out="$T/shots/seq_quick"; rm -rf "$out"; mkdir -p "$out"
      run "$EXE" $sz --shotseq home-2 "$(W "$out")" 100 "$steps" || true
      cp "$out/$(ls "$out" | sort -V | tail -1)" "$d/quick-$q-2.png"
    done
  }
  qreg() { # <game|home> <region and side...> <what>: as reg, shot again once (the clock may have turned over)
    local q=$1; shift
    $CHECK region "$(W "$T/shots/$size/quick-$q-2.png")" $size "$(W "$T/shots/flat_$flat/quick-$q-2.png")" $1 $2 $3 $4 $5 >/dev/null && return
    qshot $q
    reg quick-$q-2 "$@"
  }
  qshot game; qshot home
  qreg game 860 30 1280 110 1 "over the game: the quick settings' clock and battery are not in the top right corner"
  qreg game 797 0 1280 720 1 "over the game: the quick settings panel is not at the right edge"
  qreg home 860 30 1280 110 1 "over HOME: the quick settings' clock and battery are not in the top right corner"
  # Clicks: an extra column of the software grid (both styles); on HOME, with the third game
  # focused, the part of the first tile that lies beyond the 16:9 space's left edge.
  # (Style 2: a click puts the menu in pointer mode and opens the clicked game, as a
  # tap does on the console; with no emulator here that is the notice, which B closes;
  # the UP after it only brings the focus back, on the clicked tile.)
  for st in 1 2; do
    back=$([ $st = 2 ] && echo ",B@26,UP@32" || true)
    p=$($CHECK point $size $st all 7 0.5)
    out="$T/shots/$size/click_all$st"; mkdir -p "$out"
    if [ $st = 1 ]; then
      run "$EXE" $size --shotseq all-$st "$(W "$out")" 40 "PCLICK:$p@20$back" || true
      last=$(ls "$out" | tail -1)
      $CHECK click "$(W "$out/$last")" $size $st all 7 0 || fail "$size style $st: the click on the eighth tile of the grid"
      # The game that tile opens (A after the same click), for style 2 below.
      DATA="$T/data_emu" run "$EXE" $size --log --shotseq all-1 "$(W "$out")" 120 "PCLICK:$p@20,A@26" || true
      want=$(grep -aE "[0-9]+  launch: " "$T/run/debug.log" 2>/dev/null | tail -1 | sed "s/.*launch: //" | tr -d '\r')
    else
      # Style 2 opens the clicked game at once: the same game as style 1's eighth tile.
      DATA="$T/data_emu" run "$EXE" $size --log --shotseq all-$st "$(W "$out")" 120 "PCLICK:$p@20" || true
      got=$(grep -aE "[0-9]+  launch: " "$T/run/debug.log" 2>/dev/null | tail -1 | sed "s/.*launch: //" | tr -d '\r')
      [ -n "$want" ] && [ "$got" = "$want" ] || fail "$size style $st: the click on the eighth tile of the grid (opened '$got', want '$want')"
    fi
    p=$($CHECK point $size $st home 0 0.1)
    out="$T/shots/$size/click_home$st"; mkdir -p "$out"
    run "$EXE" $size --shotseq home-$st "$(W "$out")" 40 "RIGHT@2,RIGHT@6,PCLICK:$p@20$back" || true
    last=$(ls "$out" | tail -1)
    $CHECK click "$(W "$out/$last")" $size $st home 0 2 || fail "$size style $st: the click on the first tile's outer part"
  done
done
[ -n "$KEEP" ] || rm -rf "$T/shots"
echo "$fails failure(s)"
exit $((fails > 0))
