#!/usr/bin/env bash
# Build the HarmonyOS NEXT HAP (pure hvigor; the native libraries are staged separately by
# stage-libs.sh). Everything is parameterised through the environment so the script works on any
# machine:
#
#   WORKSPACE     repo root (the directory that contains ohos/)
#   SDK           HarmonyOS SDK root (contains 26.0.0/native and sysroot)
#   BUILD         scratch directory for the hvigor project
#   NODE_MODULES  directory holding @ohos/hvigor and the ohpm packages
#   HVIGOR_USER_HOME, JDK_BIN
#
# Example:
#   WORKSPACE=$PWD SDK=/opt/ohos-sdk BUILD=/tmp/mhgu-hap-build \
#     NODE_MODULES=$PWD/../node_modules JDK_BIN=/opt/jdk/bin bash ohos/scripts/build-hap.sh
set -eo pipefail

WORKSPACE=${WORKSPACE:?need WORKSPACE (repo root)}
SDK=${SDK:?need SDK (HarmonyOS SDK root)}
BUILD=${BUILD:-/tmp/mhgu-hap-build}
NODE_MODULES=${NODE_MODULES:?need NODE_MODULES (hvigor + ohpm packages)}
HVIGOR_USER_HOME=${HVIGOR_USER_HOME:-/root/ohos-sdk-build/hvigor-home}
JDK_BIN=${JDK_BIN:-}
LOG=${LOG:-/tmp/mhgu-hap-build.log}

SRC="$WORKSPACE/ohos/mhgu-hap"
SCRIPTS="$WORKSPACE/ohos/scripts"

rm -rf "$BUILD"
mkdir -p "$BUILD"
rsync -a --exclude node_modules --exclude build --exclude .git --exclude oh_modules \
      --exclude .hvigor --exclude .cxx "$SRC/" "$BUILD/proj/" > /dev/null
ln -sfn "$NODE_MODULES" "$BUILD/proj/node_modules"
# ohpm is not available on this machine: the NAPI module is linked by hand
bash "$SCRIPTS/link-ohmodules.sh" "$BUILD/proj"
printf "sdk.dir=%s\n" "$SDK" > "$BUILD/proj/local.properties"

cd "$BUILD/proj"
echo "[mhgu-hap] build"
if [ -n "$JDK_BIN" ]; then
  export PATH="$JDK_BIN:$PATH"
fi
env -u DEVECO_SDK_HOME HVIGOR_USER_HOME="$HVIGOR_USER_HOME" OHOS_BASE_SDK_HOME="$SDK" \
  node --max-old-space-size=8192 node_modules/@ohos/hvigor/bin/hvigor.js \
  --mode module -p product=default -p module=entry@default assembleHap --no-daemon --no-parallel > "$LOG" 2>&1 || true

HAP_REL=entry/build/default/outputs/default/entry-default-unsigned.hap
if [ -f "$HAP_REL" ]; then
  OUT=${OUT:-$WORKSPACE/build/mhgu/ohos-port/MHGU-Recomp-OHOS-unsigned.hap}
  mkdir -p "$(dirname "$OUT")"
  cp "$HAP_REL" "$OUT"
  echo "[mhgu-hap] OK -> $OUT ($(du -h "$OUT" | cut -f1))"
  md5sum "$OUT"
else
  echo "[mhgu-hap] FAIL (log: $LOG)"
  grep -iE "ERROR" "$LOG" | head -25
  tail -30 "$LOG"
  exit 1
fi
