#!/bin/bash
# Builds the reader of NUP and NX containers (src/nupnx.cpp) and its checks (tools/nupnx_test.cpp)
# with GCC, with nsw.cpp and the port's compatibility layer as the Linux build links them, and
# runs the checks that need no files; with the folder of tools/make_fake_nupnx.py as argument
# it also reads every made-up file and compares with that tool's expect.txt, and reads the
# randomly damaged ones. Then compiles the other sources the work touched, as the Linux, macOS
# and Android builds compile them:
#   wsl -d Ubuntu -- bash /mnt/c/.../tools/nupnx_linux.sh [<folder of make_fake_nupnx.py>]
cd "$(dirname "$0")/.." || exit 1
out=$(mktemp -d)
status=0
inc="-Isrc/port/win -Isrc/port -Isrc"
g++ -std=c++17 -Wall -Wextra -O1 $inc -c src/nupnx.cpp -o "$out/nupnx.o" 2> "$out/err.txt" || status=1
echo "nupnx.cpp: $(grep -c 'warning:' "$out/err.txt") warnings"; grep -E 'warning:|error:' "$out/err.txt" | head -20
g++ -std=c++17 -Wall -Wextra -O1 $inc -c tools/nupnx_test.cpp -o "$out/test.o" 2> "$out/err.txt" || status=1
echo "nupnx_test.cpp: $(grep -c 'warning:' "$out/err.txt") warnings"; grep -E 'warning:|error:' "$out/err.txt" | head -20
g++ -std=c++17 $inc -c src/nsw.cpp -o "$out/nsw.o" || status=1
g++ -std=c++17 $inc -c src/port/compat.cpp -o "$out/compat.o" || status=1
if g++ "$out"/*.o -lpthread -o "$out/nupnx_test"; then
    mkdir "$out/self"
    echo "names: $("$out/nupnx_test" names)"
    echo "self:  $("$out/nupnx_test" self "$out/self")"
    "$out/nupnx_test" names > /dev/null && "$out/nupnx_test" self "$out/self" > /dev/null || status=1
    if [ -n "$1" ]; then
        "$out/nupnx_test" read "$1" > "$out/read.txt"
        if diff "$out/read.txt" "$1/expect.txt" > "$out/read.diff"; then
            echo "read:  $(wc -l < "$out/read.txt") readings as expect.txt has them"
        else
            echo "read:  DIFFERS"; head -20 "$out/read.diff"; status=1
        fi
        if [ -d "$1/fuzz" ]; then
            echo "fuzz:  $("$out/nupnx_test" fuzz "$1/fuzz")" || status=1
            "$out/nupnx_test" fuzz "$1/fuzz" > /dev/null || status=1
        fi
    fi
else
    status=1
fi
for f in src/content.cpp src/data.cpp src/yuzucfg.cpp src/ui.cpp; do
    extra=""
    [ "$f" = src/ui.cpp ] && extra="-Wno-unused-function -Wno-missing-field-initializers"
    if g++ -std=c++17 -Wall -Wextra $extra -c $inc -I/usr/include/freetype2 -I/usr/include/cairo "$f" -o "$out/$(basename "$f").o" 2> "$out/err.txt"; then
        echo "ok   $f ($(grep -c 'warning:' "$out/err.txt") warnings)"
    else
        echo "FAIL $f"
        status=1
    fi
    grep -E 'warning:|error:' "$out/err.txt" | head -20
done
rm -rf "$out"
exit $status
