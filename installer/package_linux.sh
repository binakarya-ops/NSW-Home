#!/usr/bin/env bash
# Packages a built Linux NSW-Home binary into a single-file AppImage
# (NSW-Home-x86_64.AppImage) that runs on the distribution it was built on and
# on newer ones: build it on the oldest system it must run on (the release
# workflow uses Ubuntu 22.04, glibc 2.35).
#
#   installer/package_linux.sh [version] [build_dir] [out_dir]
#
# Defaults:
#   version   = the one in src/ui.cpp (kNSWHomeVersion)
#   build_dir = build/unix
#   out_dir   = build
#
# The packaging tools are downloaded at exact versions and checked against
# their SHA-256 before they are run (kept in $TOOLS_DIR, default
# <out_dir>/appimage-tools). They are AppImages themselves and run extracted,
# so the machine building needs no FUSE.
#
# What goes in: the program, its .desktop entry and icon (the project's own,
# from assets/app.ico), the licence texts, and the libraries it links that a
# desktop system does not always carry (SDL2, Cairo, pixman, libpng, libjpeg...).
# What stays out: the C library and the other libraries every system has and
# must use its own of: linuxdeploy's exclude list (glibc, libGL/EGL, libvulkan,
# libX11/xcb, fontconfig, freetype...) and, below, the sound server's client
# (libpulse and what it pulls in: it must match the running server), Wayland's
# libraries, D-Bus and systemd (Ubuntu's SDL2 links them all). The program
# keeps no files of its own beside itself: its settings go to
# $XDG_CONFIG_HOME/NSW-Home (~/.config/NSW-Home) as they do without the AppImage.
set -euo pipefail

VERSION="${1:-}"
BUILD_DIR="${2:-build/unix}"
OUT_DIR="${3:-build}"

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
if [ -z "$VERSION" ]; then
    VERSION="$(sed -n 's/.*kNSWHomeVersion = L"\([0-9][0-9.]*\)".*/\1/p' "$REPO_ROOT/src/ui.cpp" | head -n 1)"
    [ -n "$VERSION" ] || { echo "No version given and none found in src/ui.cpp (kNSWHomeVersion)" >&2; exit 1; }
fi
case "$BUILD_DIR" in /*) ;; *) BUILD_DIR="$REPO_ROOT/$BUILD_DIR" ;; esac
case "$OUT_DIR" in /*) ;; *) OUT_DIR="$REPO_ROOT/$OUT_DIR" ;; esac
BINARY="$BUILD_DIR/nsw-home"
TOOLS_DIR="${TOOLS_DIR:-$OUT_DIR/appimage-tools}"
APPDIR="$OUT_DIR/NSW-Home.AppDir"
OUT_FILE="$OUT_DIR/NSW-Home-x86_64.AppImage"

[ "$(uname -m)" = x86_64 ] || { echo "error: only x86_64 is packaged" >&2; exit 1; }
[ -x "$BINARY" ] || { echo "error: built binary not found at $BINARY" >&2; exit 1; }

# ---- the tools, pinned
LINUXDEPLOY_URL="https://github.com/linuxdeploy/linuxdeploy/releases/download/1-alpha-20251107-1/linuxdeploy-x86_64.AppImage"
LINUXDEPLOY_SHA256="c20cd71e3a4e3b80c3483cef793cda3f4e990aca14014d23c544ca3ce1270b4d"
APPIMAGETOOL_URL="https://github.com/AppImage/appimagetool/releases/download/1.9.1/appimagetool-x86_64.AppImage"
APPIMAGETOOL_SHA256="ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0"
RUNTIME_URL="https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64"
RUNTIME_SHA256="2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d"

mkdir -p "$TOOLS_DIR"
fetch() { # fetch <url> <sha256> <file>: downloads once, always checks
    local file="$TOOLS_DIR/$3"
    if [ ! -f "$file" ] || ! echo "$2  $file" | sha256sum -c --status; then
        curl -fsSL --retry 3 -o "$file.part" "$1"
        mv "$file.part" "$file"
    fi
    echo "$2  $file" | sha256sum -c --quiet || { echo "error: $3 does not match its pinned checksum" >&2; rm -f "$file"; exit 1; }
    chmod +x "$file"
}
fetch "$LINUXDEPLOY_URL" "$LINUXDEPLOY_SHA256" linuxdeploy-x86_64.AppImage
fetch "$APPIMAGETOOL_URL" "$APPIMAGETOOL_SHA256" appimagetool-x86_64.AppImage
fetch "$RUNTIME_URL" "$RUNTIME_SHA256" runtime-x86_64
export APPIMAGE_EXTRACT_AND_RUN=1 # no FUSE needed to run the tools
export NO_STRIP=1                 # linuxdeploy's own strip is older than the toolchain's objects

# ---- the AppDir
TMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TMP_DIR"' EXIT
rm -rf "$APPDIR" "$OUT_FILE"
mkdir -p "$APPDIR/usr/bin" "$APPDIR/usr/share/doc/nsw-home"
install -m 755 "$BINARY" "$APPDIR/usr/bin/nsw-home"
strip --strip-unneeded "$APPDIR/usr/bin/nsw-home" 2>/dev/null || true
cp "$REPO_ROOT/LICENSE" "$APPDIR/usr/share/doc/nsw-home/LICENSE"
cp "$REPO_ROOT/THIRD_PARTY.md" "$APPDIR/usr/share/doc/nsw-home/THIRD_PARTY.md"

# The icon: the 256-pixel picture inside assets/app.ico (stored there as a PNG).
python3 - "$REPO_ROOT/assets/app.ico" "$TMP_DIR/nsw-home.png" <<'PY'
import struct, sys
data = open(sys.argv[1], 'rb').read()
best = None
for i in range(struct.unpack_from('<H', data, 4)[0]):
    w, h, _, _, _, _, size, off = struct.unpack_from('<BBBBHHII', data, 6 + 16 * i)
    w = w or 256
    if data[off:off + 8] == b'\x89PNG\r\n\x1a\n' and (best is None or w > best[0]):
        best = (w, data[off:off + size])
if not best or best[0] != 256:
    sys.exit('assets/app.ico has no 256-pixel PNG picture')
open(sys.argv[2], 'wb').write(best[1])
PY

cat > "$TMP_DIR/nsw-home.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=NSW-Home
GenericName=Game launcher
Comment=A console-style home menu for your emulators and PC games
Exec=nsw-home
Icon=nsw-home
Terminal=false
Categories=Game;
StartupWMClass=nsw-home
X-AppImage-Version=${VERSION}
EOF

EXCLUDE=()
for l in 'libpulse*' 'libsndfile*' 'libFLAC*' 'libogg*' 'libvorbis*' 'libopus*' 'libasyncns*' 'libmp3lame*' 'libmpg123*' \
         'libwayland-*' 'libdecor-*' 'libxkbcommon*' 'libffi*' 'libdbus-*' 'libsystemd*' 'libgcrypt*' 'libgpg-error*' \
         'libcap.*' 'libapparmor*' 'liblz4*' 'libzstd*' 'liblzma*'; do
    EXCLUDE+=("--exclude-library=$l")
done
"$TOOLS_DIR/linuxdeploy-x86_64.AppImage" --appdir "$APPDIR" \
    --executable "$APPDIR/usr/bin/nsw-home" \
    --desktop-file "$TMP_DIR/nsw-home.desktop" \
    --icon-file "$TMP_DIR/nsw-home.png" \
    "${EXCLUDE[@]}"

# Nothing a system must provide itself may have come in.
bad="$(find "$APPDIR/usr/lib" -maxdepth 1 \( -name 'libc.so*' -o -name 'libm.so*' -o -name 'libpthread.so*' -o -name 'libdl.so*' \
    -o -name 'ld-linux*' -o -name 'libGL*.so*' -o -name 'libEGL*.so*' -o -name 'libvulkan*.so*' -o -name 'libdrm*.so*' \
    -o -name 'libgbm*.so*' -o -name 'libX11.so*' -o -name 'libwayland-*.so*' -o -name 'libasound.so*' \
    -o -name 'libpulse*.so*' -o -name 'libfontconfig.so*' -o -name 'libfreetype.so*' \) 2>/dev/null || true)"
if [ -n "$bad" ]; then
    echo "error: system libraries were bundled:" >&2
    echo "$bad" >&2
    exit 1
fi

ARCH=x86_64 VERSION="$VERSION" "$TOOLS_DIR/appimagetool-x86_64.AppImage" --no-appstream \
    --runtime-file "$TOOLS_DIR/runtime-x86_64" "$APPDIR" "$OUT_FILE"
chmod 755 "$OUT_FILE"
echo "Bundled libraries:"
ls "$APPDIR/usr/lib" 2>/dev/null | sed 's/^/  /'
echo "Created $OUT_FILE ($(du -h "$OUT_FILE" | cut -f1))"
