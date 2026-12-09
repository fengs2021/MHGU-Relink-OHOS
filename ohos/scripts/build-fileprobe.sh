#!/usr/bin/env bash
# Build the tiny file-access capability probe (pure ArkTS, no native libs): ~116 KB, a few seconds.
#
# The probe exists because the main HAP is 158 MB and takes minutes to build: permission and
# file-access questions are answered here instead. See ohos/docs/fileprobe.md.
set -eo pipefail
WORKSPACE=${WORKSPACE:?need WORKSPACE (repo root)}
SDK=${SDK:?need SDK (HarmonyOS SDK root)}
BUILD=${BUILD:-/tmp/fileprobe-build}
NODE_MODULES=${NODE_MODULES:?need NODE_MODULES (hvigor + ohpm packages)}
HVIGOR_USER_HOME=${HVIGOR_USER_HOME:-/root/ohos-sdk-build/hvigor-home}
JDK_BIN=${JDK_BIN:-}
LOG=${LOG:-/tmp/fileprobe-build.log}

SRC="$WORKSPACE/ohos/fileprobe"

rm -rf "$BUILD"
mkdir -p "$BUILD"
rsync -a --exclude node_modules --exclude build --exclude .git --exclude oh_modules \
      --exclude .hvigor --exclude .cxx "$SRC/" "$BUILD/proj/" > /dev/null
ln -sfn "$NODE_MODULES" "$BUILD/proj/node_modules"
printf "sdk.dir=%s\n" "$SDK" > "$BUILD/proj/local.properties"

cd "$BUILD/proj"
echo "[fileprobe] build"
if [ -n "$JDK_BIN" ]; then
  export PATH="$JDK_BIN:$PATH"
fi
env -u DEVECO_SDK_HOME HVIGOR_USER_HOME="$HVIGOR_USER_HOME" OHOS_BASE_SDK_HOME="$SDK" \
  node --max-old-space-size=4096 node_modules/@ohos/hvigor/bin/hvigor.js \
  --mode module -p product=default -p module=entry@default assembleHap --no-daemon --no-parallel > "$LOG" 2>&1 || true

HAP_REL=entry/build/default/outputs/default/entry-default-unsigned.hap
if [ -f "$HAP_REL" ]; then
  OUT=${OUT:-$WORKSPACE/hap-build/fileprobe-unsigned.hap}
  mkdir -p "$(dirname "$OUT")"
  cp "$HAP_REL" "$OUT"
  echo "[fileprobe] OK -> $OUT ($(du -h "$OUT" | cut -f1))"
  md5sum "$OUT"
else
  echo "[fileprobe] FAIL (log: $LOG)"
  grep -iE "ERROR" "$LOG" | head -20
  exit 1
fi
