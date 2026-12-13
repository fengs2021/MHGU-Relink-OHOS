#!/usr/bin/env bash
# MHGU-Relink OHOS 统一构建入口（v1，2026-12-11）
#
# 把混乱的历史脚本收敛成一条可信构建链，固化踩过的坑：
#   1) 单一来源：所有源码从仓库 rsync 到构建树（runtime/ 和 native-bridge/ 都要）
#   2) native-bridge（core_entry/ohos_gamepad/...）不在 rebuild-safe.sh 的 rsync 范围，必须单独同步+重编
#   3) 逐级验证：源码 mtime <= .o、undefined 对照 baseline、特征值检查
#   4) 任一步失败立即停，绝不产出"看着新、里面旧"的包
#
# 用法：
#   bash scripts/mhgu-build.sh                     编译+重链+验证+打 unsigned HAP
#   bash scripts/mhgu-build.sh --check-only        只同步+编译+验证，不打 HAP
#   bash scripts/mhgu-build.sh --expect STR        额外要求 core 含特征串 STR（可多次）
#   bash scripts/mhgu-build.sh --absent STR        额外要求 core 不含 STR（可多次，如 ART-DIAG）
#   bash scripts/mhgu-build.sh --skip-bridge       不改 native-bridge 时跳过其重编
#   bash scripts/mhgu-build.sh --ship --name X     签名+装机（需设备在线）
# 环境变量 MHGU_DEVICE 覆盖设备地址，默认 192.168.2.247:45957
set -euo pipefail

WS=/mnt/d/Users/liqih/Documents/deepseek-harness/default-workspace
REPO=$WS/MHGU-Relink
B=/root/build/relink
OUT=/root/build/mhgu-ohos
SDK=/root/ohos-hms/sdk-hms-4052b12129c566db2033/26.0.0/native
SB=$SDK/llvm/bin
PS='/mnt/c/Program Files/PowerShell/7/pwsh.exe'
SIGN_PS1="D:/Users/liqih/Documents/deepseek-harness/default-workspace/hapsign-sign.ps1"
DEVICE=${MHGU_DEVICE:-192.168.2.247:45957}
HDC=$WS/tools/hdc-oh/hdc.exe
UNSIGNED=$WS/build/mhgu/ohos-port/MHGU-Recomp-OHOS-unsigned.hap
BASELINE=$OUT/undefined-baseline.txt

CHECK_ONLY=0; SKIP_BRIDGE=0; SHIP=0; NAME=''
EXPECT=(); ABSENT=()
while [ $# -gt 0 ]; do
  case "$1" in
    --check-only) CHECK_ONLY=1; shift;;
    --skip-bridge) SKIP_BRIDGE=1; shift;;
    --ship) SHIP=1; shift;;
    --name) NAME=${2:?--name needs a file name}; shift 2;;
    --expect) EXPECT+=("$2"); shift 2;;
    --absent) ABSENT+=("$2"); shift 2;;
    *) echo "unknown arg: $1" >&2; exit 2;;
  esac
done
[ "$SHIP" = 1 ] && [ -z "$NAME" ] && { echo "--ship needs --name"; exit 2; }

step() { echo; echo "===== $* ====="; }
fail() { echo "BUILD FAIL: $*" >&2; exit 1; }

step "1/7 sync sources repo -> build tree"
rsync -a "$REPO/runtime/" "$B/runtime/"
if [ "$SKIP_BRIDGE" = 0 ]; then
  for f in core_entry.cpp ohos_gamepad.cpp ohos_inputmethod.cpp mhgu_stub.cpp; do
    src="$REPO/ohos/native-bridge/$f"
    [ -f "$src" ] || fail "repo missing native-bridge/$f"
    if ! cmp -s "$src" "$OUT/$f"; then
      echo "  sync native-bridge/$f -> $OUT/$f"
      cp -f "$src" "$OUT/$f"
    fi
  done
else
  echo "  --skip-bridge: native-bridge sync skipped"
fi

step "2/7 compile runtime (rebuild-safe.sh)"
if [ "${MHGU_INCREMENTAL:-0}" != 1 ]; then
  # FULL REBUILD (2026-12-13, after a stale-lib install shipped old code twice): wipe every object
  # cache so rebuild-safe recompiles the whole runtime. MHGU_INCREMENTAL=1 keeps the old fast path.
  # extra-obj holds hand-built third-party objects (cimgui and friends) - it is NOT a cache, keep it.
  rm -rf "$OUT/rt-all-obj" "$OUT/cpp-obj"
  mkdir -p "$OUT/rt-all-obj" "$OUT/cpp-obj"                # clang will not create output dirs
  echo "  full rebuild: object caches wiped"
fi
bash "$OUT/rebuild-safe.sh" || true   # set +u inside; verify core + undefined below instead of exit code
[ -f "$OUT/libmhgucore.so" ] || fail "rebuild-safe.sh produced no core"
$SB/llvm-nm -D --undefined-only "$OUT/libmhgucore.so" | awk '{print $2}' > /tmp/u-now.txt
bad=$(grep -cE '^(act_|settings_panel|touch_|core_|input_view_|overlay_)' /tmp/u-now.txt || true)
[ "$bad" = 0 ] || fail "core has $bad suspicious undefined symbols"

if [ "$SKIP_BRIDGE" = 0 ]; then
  step "3/7 recompile native-bridge (not covered by rebuild-safe)"
  INC="-I$SDK/sysroot/usr/include -I$B/runtime -I$B/deps/out/arm64-v8a/sdl3/include"
  for pair in "core_entry.cpp:core_entry.o" "ohos_gamepad.cpp:ohos_gamepad.o" "ohos_inputmethod.cpp:ohos_inputmethod.o"; do
    cpp=${pair%%:*}; obj=${pair##*:}
    $SB/clang++ --target=aarch64-linux-ohos --sysroot=$SDK/sysroot -std=c++17 -fPIC -O2 -w $INC \
      -c "$OUT/$cpp" -o "$OUT/$obj" || fail "compile native-bridge/$cpp failed"
  done
  step "4/7 relink core with fresh bridge objects"
  MHGU_NO_TESTMODE=1 bash "$OUT/relink_core_sync.sh" > /tmp/mhgu-relink.log 2>&1; tail -3 /tmp/mhgu-relink.log; grep -q "relink rc=0" /tmp/mhgu-relink.log || fail "relink_core_sync.sh failed"
else
  step "3-4/7 skipped (--skip-bridge)"
fi

step "5/7 verify (mtime, undefined baseline, markers)"
for pair in "runtime/touch.cpp:cpp-obj/runtime_touch.o" "runtime/host_input.c:rt-all-obj/runtime_host_input.o" \
            "core_entry.cpp:core_entry.o" "ohos_gamepad.cpp:ohos_gamepad.o"; do
  srcp=${pair%%:*}; objp=${pair##*:}
  [ -f "$B/$srcp" ] || srcp="$OUT/$srcp"
  [ -f "$B/$objp" ] || objp="$OUT/$objp"
  if [ "$srcp" -nt "$objp" ]; then fail "object older than source: $objp < $srcp"; fi
done
$SB/llvm-nm -D --undefined-only "$OUT/libmhgucore.so" | awk '{print $2}' | sort -u > /tmp/u-now-sorted.txt
extra=$(comm -13 "$BASELINE" /tmp/u-now-sorted.txt | wc -l)
[ "$extra" = 0 ] || { echo "new undefined vs baseline:"; comm -13 "$BASELINE" /tmp/u-now-sorted.txt | head -20; fail "undefined beyond baseline"; }
echo "  undefined vs baseline: 0 new"
for s in "${EXPECT[@]}"; do
  # no grep -q here: with pipefail, -q's early exit SIGPIPE-kills strings and the pipeline fails on a match
  strings -a "$OUT/libmhgucore.so" | grep -- "$s" > /dev/null || fail "core missing expected marker: $s"
done
for s in "${ABSENT[@]}"; do
  strings -a "$OUT/libmhgucore.so" | grep -- "$s" > /dev/null && fail "core still has removed marker: $s"
done
echo "  markers verified"

[ "$CHECK_ONLY" = 1 ] && { echo "--check-only: stop here"; exit 0; }

step "6/7 stage + build unsigned HAP"
# Stage the freshly relinked core into the hap project. build_hap_fast.sh packages the copy in the
# repo tree and does not take it from $OUT, so skipping this step shipped a stale libmhgucore.so.
cp -f "$OUT/libmhgucore.so" "$REPO/ohos/mhgu-hap/entry/libs/arm64-v8a/libmhgucore.so"
echo "  staged fresh core: $(md5sum "$OUT/libmhgucore.so" | cut -c1-12) -> hap project"bash "$OUT/stage_split2.sh" >/dev/null || fail "stage_split2.sh failed"
bash "$OUT/build_hap_fast.sh" | grep -E 'OK ->|FAIL' || fail "build_hap_fast.sh failed"
[ -f "$UNSIGNED" ] || fail "missing $UNSIGNED"

step "7/7 deliver"
echo "unsigned HAP: $UNSIGNED"
md5sum "$UNSIGNED"
python3 - "$UNSIGNED" <<'PYEOF'
import zipfile, json, sys
z = zipfile.ZipFile(sys.argv[1])
a = json.loads(z.read("module.json").decode())["app"]
print("package: %s versionName=%s versionCode=%s (raise versionCode when install -r keeps the old lib)" % (a["bundleName"], a["versionName"], a["versionCode"]))
PYEOF
if [ "$SHIP" = 1 ]; then
  echo "sign (HapSigner) and install to $DEVICE ..."
  HAPSIGNER='D:/Users/liqih/Documents/deepseek-harness/default-workspace/tools/HapSigner-bin/HapSigner.exe'
  TMPWIN='D:/Users/liqih/Documents/deepseek-harness/default-workspace/build/tmp'
  "$PS" -NoProfile -Command "\$env:TEMP = 'D:/Users/liqih/Documents/deepseek-harness/default-workspace/build/tmp'; \$env:TMP = \$env:TEMP; & '$HAPSIGNER' --sign 'D:/Users/liqih/Documents/deepseek-harness/default-workspace/build/mhgu/ohos-port/MHGU-Recomp-OHOS-unsigned.hap' --out 'D:/Users/liqih/Documents/deepseek-harness/default-workspace/build/tmp'" 2>&1 | grep -q "verify-app success" || fail "HapSigner sign failed"
  SIGNED_SRC="$WS/build/tmp/MHGU-Recomp-OHOS-unsigned-signed.hap"
  DEST="$WS/hap-build/${NAME}-signed.hap"
  cp -f "$SIGNED_SRC" "$DEST"
  "$HDC" tconn "$DEVICE" >/dev/null 2>&1 || fail "device unreachable $DEVICE"
  "$HDC" -t "$DEVICE" shell 'aa force-stop com.mhgu.relink.ohos' >/dev/null 2>&1 || true
  WINHAP="D:\\Users\\liqih\\Documents\\deepseek-harness\\default-workspace\\hap-build\\${NAME}-signed.hap"
  timeout 300 "$HDC" -t "$DEVICE" install -r "$WINHAP" 2>&1 | grep -i successfully || fail "install failed"
  "$HDC" -t "$DEVICE" shell 'aa start -a EntryAbility -b com.mhgu.relink.ohos' 2>&1 | tail -1
  echo "installed: $DEST"
  md5sum "$DEST"
fi
echo "DONE"
