#!/usr/bin/env bash
# Copy the three native libraries into the HAP's libs folder.
#
#   libmhgu.so     NAPI stub (ArkTS entry points: start/setSurface/setTouch/gamepad/...)
#   libmhgucore.so the recompiled runtime (~59 MB)
#   libmhgugame.so the translated game library (~122 MB, exports mhgugame_tables)
#
# See ohos/README.md for how the three are built.
set -e
WORKSPACE=${WORKSPACE:?need WORKSPACE (repo root)}
BUILD_DIR=${BUILD_DIR:-/root/build/mhgu-ohos}
LIB="$WORKSPACE/ohos/mhgu-hap/entry/libs/arm64-v8a"
mkdir -p "$LIB"
cp -L "$BUILD_DIR/libmhgu.so"     "$LIB/libmhgu.so"
cp -L "$BUILD_DIR/libmhgucore.so" "$LIB/libmhgucore.so"
cp -L "$BUILD_DIR/libmhgugame.so" "$LIB/libmhgugame.so"
rm -f "$LIB"/libSDL3.so.0 "$LIB"/libSDL3.so
ls -la "$LIB"
