#!/usr/bin/env bash
# What NSW-Home writes into the external content folders of Eden, Lichii and
# Eglantine before a game starts (content::yuzu::LaunchExtDir, issue #30), on
# stand-in qt-config.ini files only: no emulator, no real data folder.
#
#   bash tools/extdirs_test.sh
#   T=<folder>      where to work (default: nswhome_extdirs_test in the temporary directory)
#
# Needs build/content_test.exe (tools\build_content.bat builds it).
cd "$(dirname "$0")/.."
T=${T:-${TMPDIR:-/tmp}/nswhome_extdirs_test}
W() { cygpath -w "$1"; }
if [ ! -x build/content_test.exe ]; then
  echo "FAIL build/content_test.exe is missing (tools\build_content.bat builds it)"
  exit 2
fi
mkdir -p "$T"
./build/content_test.exe extdirs "$(W "$T/work")" | tr -d '\r'
exit "${PIPESTATUS[0]}"
