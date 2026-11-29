#!/bin/bash
# The album's viewer shows a capture as sharp as the file is (issue #26), offscreen:
# a capture of fine text and one-pixel lines is put in the album, opened in the viewer
# and the frame compared with the file. At the capture's own size (2560x1080, 1920x1080)
# it must be the file pixel for pixel; on a smaller or larger screen, the file reduced
# (or enlarged) with a good filter. The checks are tools/albumsharp_check.py's.
#   bash tools/albumsharp_test.sh
#   EXE=<program>   the build to test (default build/dev.exe)
#   T=<folder>      where to work (default: nswhome_albumsharp_test in the temporary directory; emptied first)
cd "$(dirname "$0")/.."
EXE=${EXE:-./build/dev.exe}
T=${T:-${TMPDIR:-/tmp}/nswhome_albumsharp_test}
rm -rf "$T"
mkdir -p "$T/appdata" "$T/empty"
W() { cygpath -w "$1"; }
unset NSWHOME_LIVE DOCKSIDE_LIVE NSWHOME_LANGMISS NSWHOME_SHOTSIZE
CHECK="python tools/albumsharp_check.py"
python tools/allgrid_check.py setup "$(W "$T")" 4 >/dev/null || exit 1
fails=0
fail() { echo "  FAIL $*"; fails=$((fails+1)); }
view() { # <capture size> <screen size> <out dir>
  rm -rf "$T/run" "$3"; cp -r "$T/data" "$T/run"; mkdir -p "$T/run/captures" "$3"
  $CHECK make "$(W "$T/run/captures/20261129-105324-62_pc.png")" ${1%x*} ${1#*x}
  cp "$T/run/captures/20261129-105324-62_pc.png" "$T/src_$1.png"
  NSWHOME_SHOTSIZE=$2 NSWHOME_DATA="$(W "$T/run")" NSWHOME_EMUDATA="$(W "$T/appdata")" \
    USERPROFILE="$(W "$T/empty")" LOCALAPPDATA="$(W "$T/empty")" ProgramFiles="$(W "$T/empty")" \
    "$EXE" --shotseq album "$(W "$3")" 250 "A@10" >/dev/null 2>&1
  last=$(ls "$3"/*.png 2>/dev/null | sort | tail -1)
  [ -n "$last" ] || { fail "$1 on $2: no frames"; return 1; }
}
for cs in 2560x1080:2560x1080 1920x1080:1920x1080 3840x2160:3840x2160; do
  c=${cs%%:*} s=${cs##*:}
  echo "capture $c on a $s screen: pixel for pixel"
  view $c $s "$T/f_${c}_$s" && { $CHECK psnr "$(W "$last")" "$(W "$T/src_$c.png")" 60 || fail "$c on $s"; }
done
# A 16:9 screen is covered by a wider capture's middle, pixel for pixel.
echo "capture 2560x1080 on a 1920x1080 screen: its middle, pixel for pixel"
view 2560x1080 1920x1080 "$T/c1" && { $CHECK psnr "$(W "$last")" "$(W "$T/src_2560x1080.png")" 60 320 || fail "2560x1080 on 1920x1080"; }
# Reduced.
echo "capture 3840x2160 on a 1920x1080 screen: reduced well"
view 3840x2160 1920x1080 "$T/r1" && { $CHECK ratio "$(W "$last")" "$(W "$T/src_3840x2160.png")" 0 0 1920 1080 25 || fail "3840x2160 on 1920x1080"; }
echo "capture 3840x2160 on a 1280x720 screen: reduced well"
view 3840x2160 1280x720 "$T/r2" && { $CHECK ratio "$(W "$last")" "$(W "$T/src_3840x2160.png")" 0 0 1280 720 25 || fail "3840x2160 on 1280x720"; }
echo "$fails failure(s)"
exit $((fails > 0))
