#!/usr/bin/env bash
# 快速 HAP 构建：全部中间产物放 ext4（444MB/s），避开 /mnt/d 的 9p（51MB/s）。
# 用法：bash /root/build/mhgu-ohos/build_hap_fast.sh
set -eo pipefail
WS=/mnt/d/Users/liqih/Documents/deepseek-harness/default-workspace
SRC=$WS/MHGU-Relink/ohos/mhgu-hap
SDK=/root/ohos-hms/sdk-hms-4052b12129c566db2033
BUILD=/root/mhgu-hap-fast
LOG=/root/mhgu-hap-fast.log
NODE_MODULES=/root/mhgu-hap-cache/node_modules   # ext4 缓存的 17855 个文件

[ -f /root/mhgu-hap-cache/copy.done ] || { echo "node_modules ext4 cache not ready"; exit 1; }
rm -rf $BUILD && mkdir -p $BUILD
rsync -a --exclude node_modules --exclude build --exclude .git --exclude oh_modules --exclude .hvigor --exclude .cxx "$SRC/" "$BUILD/proj/" >/dev/null

# MHGU_HAP_TEST=1: a second, co-installable build (bundleName ...test, launcher label "MHGU Test").
if [ "$MHGU_HAP_TEST" = "1" ]; then
  # the test build needs the test mode back in the core: the last normal build compiled it out
  echo "[hap-fast] test variant: recompiling core with the test mode ON"
  MHGU_NO_TESTMODE=0 bash /root/build/mhgu-ohos/relink_core_sync.sh 2>&1 | tail -2
  cp /root/build/mhgu-ohos/libmhgucore.so "$BUILD/proj/entry/libs/arm64-v8a/libmhgucore.so"
  sed -i 's/com.mhgu.relink.ohos/com.mhgu.relink.ohos.test/' "$BUILD/proj/AppScope/app.json5"
  sed -i 's/"value": "MHGU OM"/"value": "MHGU Test"/' "$BUILD/proj/entry/src/main/resources/base/element/string.json"
  echo "[hap-fast] test variant: com.mhgu.relink.ohos.test / MHGU Test"
fi

ln -sfn "$NODE_MODULES" "$BUILD/proj/node_modules"
bash /root/build/mhgu-ohos/link_ohmodules.sh "$BUILD/proj"
printf 'sdk.dir=%s\n' "$SDK" > "$BUILD/proj/local.properties"
cd "$BUILD/proj"
echo "[hap-fast] build (ext4 only)"
env -u DEVECO_SDK_HOME HVIGOR_USER_HOME=/root/ohos-sdk-build/hvigor-home OHOS_BASE_SDK_HOME="$SDK" PATH="/mnt/e/tools/ohbuild/jdk/bin:$PATH" \
  node --max-old-space-size=8192 node_modules/@ohos/hvigor/bin/hvigor.js \
  --mode module -p product=default -p module=entry@default assembleHap --no-daemon --no-parallel > "$LOG" 2>&1 || true
HAP_REL=entry/build/default/outputs/default/entry-default-unsigned.hap
if [ -f "$HAP_REL" ]; then
  OUT=$WS/build/mhgu/ohos-port/MHGU-Recomp-OHOS-unsigned.hap
  [ "$MHGU_HAP_TEST" = "1" ] && OUT=$WS/build/mhgu/ohos-port/MHGU-Recomp-OHOS-test-unsigned.hap
  cp "$HAP_REL" "$OUT"
  echo "[hap-fast] OK -> $OUT ($(du -h "$OUT" | cut -f1))"
  md5sum "$OUT"
else
  echo "[hap-fast] FAIL"; grep -iE "ERROR" "$LOG" | head -20
fi
