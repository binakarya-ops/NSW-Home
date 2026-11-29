#!/bin/bash
# Up from the last row of a settings page (issue #21), offscreen: on the last row of a page, Down
# pressed again (slowly, or quickly while the page is still scrolling to that row) must not leave
# the first Up press "used up": one Up always takes the cursor to the row above. Both menu styles,
# light and dark, several pages and a game's options.
#   bash tools/scrollup_test.sh
#   EXE=<program>   the build to test (default build/dev.exe)
#   T=<folder>      where to work (default: nswhome_scrollup_test in the temporary directory; emptied first)
cd "$(dirname "$0")/.."
EXE=${EXE:-./build/dev.exe}
T=${T:-${TMPDIR:-/tmp}/nswhome_scrollup_test}
rm -rf "$T"
mkdir -p "$T/data" "$T/appdata" "$T/games" "$T/keys" "$T/seq" "$T/empty"
W() { cygpath -w "$1"; }
export NSWHOME_DATA="$(W "$T/data")" NSWHOME_EMUDATA="$(W "$T/appdata")"
unset NSWHOME_LIVE DOCKSIDE_LIVE NSWHOME_LANGMISS
nsw() { USERPROFILE="$(W "$T/empty")" LOCALAPPDATA="$(W "$T/empty")" ProgramFiles="$(W "$T/empty")" "$@"; }
fails=0
GA=0100aaaa00000000
python tools/make_fake_nsp.py "$T/games/A.nsp" "$T/keys" $GA "0=Game A|Pub" "6=Juego A|Pub" >/dev/null

seed() { # <style> <dark> <language>
python - "$(W "$T")" "$1" "$2" "$3" $GA <<'PY'
import json, os, sys
t, style, dark, lang, ga = sys.argv[1:6]
c = {"setupDone": True, "friendsAsked": True, "emuIdent": 1, "menuStyle": int(style), "dark": dark == "1",
     "identical": True, "sounds": False, "currentUser": 0, "users": [{"id": "0123456789abcdef0123456789abcdef", "name": "Ana"}],
     "ownKeys": os.path.join(t, "keys"), "gameDirs": [os.path.join(t, "games")],
     "console": {"system.language": lang}}
json.dump(c, open(os.path.join(t, "data", "config.json"), "w", encoding="utf-8"), indent=1)
PY
}
# check <state> <field set|opt> <script>: STATE before the Up (s1) and after it (s2); the row must change
check() {
    rm -f "$T/data/debug.log"; rm -rf "$T/seq"; mkdir -p "$T/seq"
    nsw "$EXE" --no-setup --log --shotseq "$1" "$(W "$T/seq")" 140 "$3" >/dev/null 2>&1
    local a b
    a=$(tr -d '\r' < "$T/data/debug.log" | grep -a "state:" | sed -n 1p | grep -o " $2=[^ ]*" | cut -d= -f2)
    b=$(tr -d '\r' < "$T/data/debug.log" | grep -a "state:" | sed -n 2p | grep -o " $2=[^ ]*" | cut -d= -f2)
    local ra=${a#*,}; ra=${ra%%,*}; local rb=${b#*,}; rb=${rb%%,*}
    if [ -n "$a" ] && [ -n "$rb" ] && [ "$rb" -lt "$ra" ] && [ "${b##*,}" = 0 ]; then echo "  ok   $tag $1 $4: $a -> $b"
    else echo "  FAIL $tag $1 $4: one Up left [$a] at [$b]"; fails=$((fails+1)); fi
}
SLOW="DOWN@30,DOWN@45,DOWN@60,DOWN@75,STATE@100,UP@101,STATE@102"
FAST="DOWN@2,DOWN@3,DOWN@4,STATE@5,UP@6,STATE@7"
HELD="DOWN+@2,DOWN+@6,DOWN+@10,DOWN+@14,STATE@60,UP@61,STATE@62"
for lang in ESes EUde; do for style in 1 2; do for dark in 0 1; do
    [ $lang = EUde ] && [ $dark = 1 ] && continue # (the theme changes no layout: one dark pass)
    seed $style $dark $lang; tag="$lang style$style dark$dark"
    for pg in notifications mii sleep system nswhome amiibo; do
        check settings-end-$pg set "$SLOW" slow
        check settings-end-$pg set "$FAST" fast
        check settings-end-$pg set "$HELD" held
    done
    # a game's options: down to the end of a section, then Up
    for n in 0 1 2; do
        check options-in-$n opt "$(for i in $(seq 1 25); do printf 'DOWN@%d,' $((i*3)); done)STATE@110,UP@111,STATE@112" "down-end"
    done
done; done; done
# Wheel to the end, then Up: where the wheel left no row wholly in view (reading on, o=1) the
# first Up only brings the focused row back (row unchanged, o=0); otherwise the wheel moved the
# focus onto a row and one Up leaves it.
wheelfound=0
for style in 1 2; do
    seed $style 0 ESes; tag="ESes style$style wheel"
    for pg in notifications mii sleep system nswhome amiibo; do
        rm -f "$T/data/debug.log"; rm -rf "$T/seq"; mkdir -p "$T/seq"
        nsw "$EXE" --no-setup --log --shotseq settings-end-$pg "$(W "$T/seq")" 140 \
            "MMOVE:900:400@20,WHEEL:-3@22,WHEEL:-3@24,WHEEL:-3@26,WHEEL:-3@28,WHEEL:-3@30,WHEEL:-3@32,STATE@80,UP@81,STATE@82" >/dev/null 2>&1
        a=$(tr -d '\r' < "$T/data/debug.log" | grep -a "state:" | sed -n 1p | grep -o " set=[^ ]*" | cut -d= -f2)
        b=$(tr -d '\r' < "$T/data/debug.log" | grep -a "state:" | sed -n 2p | grep -o " set=[^ ]*" | cut -d= -f2)
        ra=${a#*,}; ra=${ra%%,*}; rb=${b#*,}; rb=${rb%%,*}
        if [ -z "$a" ] || [ -z "$b" ]; then echo "  FAIL $tag $pg: no state [$a] [$b]"; fails=$((fails+1))
        elif [ "${a##*,}" = 1 ]; then
            wheelfound=$((wheelfound+1))
            if [ "$rb" = "$ra" ] && [ "${b##*,}" = 0 ]; then echo "  ok   $tag $pg: $a -> $b (back to the row)"
            else echo "  FAIL $tag $pg: wheel read-on, one Up left [$a] at [$b]"; fails=$((fails+1)); fi
        elif [ "$rb" -lt "$ra" ]; then echo "  ok   $tag $pg: $a -> $b"
        else echo "  FAIL $tag $pg: one Up left [$a] at [$b]"; fails=$((fails+1)); fi
    done
done
echo "  wheel read-on cases reached: $wheelfound"
echo "$fails failure(s)"
[ $fails = 0 ]
