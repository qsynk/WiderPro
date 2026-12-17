#!/usr/bin/env bash
# Turns an existing CMake build into a self-contained AppImage.
#
# Usage: scripts/package-linux.sh <build-dir> <qt-dir> [output-dir]
#   build-dir   CMake build folder (already built)
#   qt-dir      Qt install the app was built with, e.g. ~/Qt/6.8.3/gcc_64
#   output-dir  where the .AppImage is written (default: ./dist)
set -euo pipefail

if [[ $# -lt 2 ]]; then
    echo "Usage: $0 <build-dir> <qt-dir> [output-dir]" >&2
    exit 1
fi

BUILD_DIR=$(realpath "$1")
QT_DIR=$(realpath "$2")
OUT_DIR=$(realpath -m "${3:-dist}")
ARCH=$(uname -m)                        # x86_64 or aarch64
VERSION=$(cat "$BUILD_DIR/version.txt")
WORK_DIR="$BUILD_DIR/appimage"
TOOLS_DIR="$BUILD_DIR/linuxdeploy-tools"

rm -rf "$WORK_DIR"
mkdir -p "$WORK_DIR" "$OUT_DIR" "$TOOLS_DIR"

# 1. Install the app into an AppDir (usr/bin, usr/share/applications, icons).
DESTDIR="$WORK_DIR/AppDir" cmake --install "$BUILD_DIR" --prefix /usr

# 2. Fetch linuxdeploy and its Qt plugin for this CPU.
fetch() {
    local repo=$1 file=$2
    if [[ ! -x "$TOOLS_DIR/$file" ]]; then
        curl -fsSL --retry 3 -o "$TOOLS_DIR/$file" \
            "https://github.com/linuxdeploy/$repo/releases/download/continuous/$file"
        chmod +x "$TOOLS_DIR/$file"
    fi
}
fetch linuxdeploy "linuxdeploy-$ARCH.AppImage"
fetch linuxdeploy-plugin-qt "linuxdeploy-plugin-qt-$ARCH.AppImage"

# 3. Bundle Qt and other libraries, then build the AppImage.
export APPIMAGE_EXTRACT_AND_RUN=1      # build machines often lack FUSE
export QMAKE="$QT_DIR/bin/qmake"
export LD_LIBRARY_PATH="$QT_DIR/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export EXTRA_QT_PLUGINS="sqldrivers${EXTRA_QT_PLUGINS:+;$EXTRA_QT_PLUGINS}"  # .clip import needs QSQLITE
# linuxdeploy-plugin-qt bundles every SQL driver Qt ships, and some (Mimer,
# MySQL, ODBC, PostgreSQL) need client libraries that are not installed, so
# deployment fails. Only SQLite is used. On CI the Qt install is a throwaway
# copy, so drop the other drivers there; elsewhere, say what to do.
other_drivers=$(find "$QT_DIR/plugins/sqldrivers" -name 'libqsql*.so' ! -name 'libqsqlite.so' 2>/dev/null || true)
if [ -n "$other_drivers" ]; then
    if [ "${CI:-}" = "true" ]; then
        echo "Removing unused Qt SQL drivers from the CI Qt install:"; echo "$other_drivers"
        rm -f $other_drivers
    else
        echo "warning: Qt has SQL drivers besides SQLite in $QT_DIR/plugins/sqldrivers;" >&2
        echo "         linuxdeploy may fail on their missing client libraries. Move them away to package." >&2
    fi
fi
export LDAI_OUTPUT="$OUT_DIR/WiderPro-$VERSION-linux-$ARCH.AppImage"

cd "$WORK_DIR"
"$TOOLS_DIR/linuxdeploy-$ARCH.AppImage" --appdir AppDir --plugin qt
if ! ls AppDir/usr/plugins/sqldrivers/libqsqlite.so >/dev/null 2>&1; then
    echo "error: the QSQLITE plugin is missing from the AppDir (.clip import would fail)" >&2
    exit 1
fi
"$TOOLS_DIR/linuxdeploy-$ARCH.AppImage" --appdir AppDir --output appimage

echo "Created $LDAI_OUTPUT"
