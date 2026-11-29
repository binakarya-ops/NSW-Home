#!/bin/bash
# Checks GitHub issues #19 and #20 offscreen, with nothing opened on the desktop (an offscreen
# run only logs "would open folder / would select / would open url" to debug.log):
#   #19 a folder is opened itself, not shown selected in its parent (ui.cpp ShowFolder, main.cpp
#       and port/main_sdl.cpp RevealFile / OpenFolder); a folder not made yet opens the nearest
#       one above it that is there, with a note; a file is still shown selected.
#   #20 the bar's News button opens the news page of the language the menu is shown in, for all
#       16 languages (lang.cpp kLanguages; ui.cpp action 9 and WebGo).
#   cmd //c build.bat dev && bash tools/folders_news_test.sh
#   EXE=<program> (default build/dev.exe)   T=<folder> (default nswhome_fn_test in the temp dir)
cd "$(dirname "$0")/.."
EXE=${EXE:-./build/dev.exe}
T=${T:-${TMPDIR:-/tmp}/nswhome_fn_test}
rm -rf "$T"
mkdir -p "$T/data" "$T/appdata" "$T/seq" "$T/empty"
W() { cygpath -w "$1"; }
export NSWHOME_DATA="$(W "$T/data")" NSWHOME_EMUDATA="$(W "$T/appdata")"
unset NSWHOME_LIVE DOCKSIDE_LIVE NSWHOME_LANGMISS
nsw() { USERPROFILE="$(W "$T/empty")" LOCALAPPDATA="$(W "$T/empty")" ProgramFiles="$(W "$T/empty")" "$@"; }
fails=0
ok() { echo "  ok   $1"; }
bad() { echo "  FAIL $1"; fails=$((fails+1)); }
expect() { if [ "$2" = "$3" ]; then ok "$1: $3"; else bad "$1: wanted [$3], got [$2]"; fi; }
opened() { grep -a "would " "$T/data/debug.log" 2>/dev/null | sed 's/^.*would //' | tr -d '\r' | tail -1; }

echo "#19 folders"
mkdir -p "$T/appdata/Ryujinx/bis/user/save/0000000000000001" "$T/files"
: > "$T/files/shot.jpg"
show() { rm -f "$T/data/debug.log"; nsw "$EXE" --no-setup --log --shot "showfolder:$1" "$(W "$T/seq/s.png")" >/dev/null 2>&1; opened; }
R="$(W "$T/appdata/Ryujinx")"
expect "emulator data folder" "$(show "$R")" "open folder: $R"
expect "trailing separator" "$(show "$R\\")" "open folder: $R"
S="$R\bis\user\save\0000000000000001"
expect "save data folder" "$(show "$S")" "open folder: $S"
expect "missing folder: nearest above" "$(show "$R\bis\user\save\0000000000000002\x")" "open folder: $R\bis\user\save"
F="$(W "$T/files/shot.jpg")"
expect "a file is selected" "$(show "$F")" "select: $F"
# A junction to a folder is a folder: opened itself, not its parent (review of #19).
J="$(W "$T/appdata")\RyuLink"
powershell -NoProfile -c "New-Item -ItemType Junction -Path '$J' -Target '$R' | Out-Null" >/dev/null 2>&1
if [ -d "$T/appdata/RyuLink" ]; then
    expect "junction folder" "$(show "$J")" "open folder: $J"
else bad "junction could not be made"; fi
# A relative path is taken from the current folder.
EXEA="$(cd "$(dirname "$EXE")" && pwd)/$(basename "$EXE")"
rel=$(cd "$T/appdata" && rm -f "$T/data/debug.log" && nsw "$EXEA" --no-setup --log --shot "showfolder:Ryujinx" "$(W "$T/seq/s.png")" >/dev/null 2>&1; opened)
expect "relative folder" "$rel" "open folder: $R"
cmd //c rmdir "$J" >/dev/null 2>&1

echo "#20 news"
CODES="JPja USen EUen EUfr USfr EUde EUit EUes USes CNzh TWzh KRko EUnl EUpt USpt EUru"
URLS=$(grep -o 'L"https://[^"]*"},' src/lang.cpp | sed 's/^L"//; s/"},$//')
i=0
for c in $CODES; do
    i=$((i+1)); want=$(echo "$URLS" | sed -n "${i}p" | tr -d '\r')
    rm -rf "$T/data/debug.log" "$T/seq"; mkdir -p "$T/seq"
    nsw "$EXE" --no-setup --log --shotseq "lang:$c:web-bar-news" "$(W "$T/seq")" 60 "A@12" >/dev/null 2>&1
    expect "news $c" "$(opened | sed "s/^show page: /open url: /")" "open url: $want"
done
# A config with the menu in English must not get the Spanish page (the reporter's case).
expect "English is not Spanish" "$(echo "$URLS" | sed -n 2p | grep -c es-es)" "0"

echo
if [ $fails -eq 0 ]; then echo "all passed"; else echo "$fails failed"; fi
exit $fails
