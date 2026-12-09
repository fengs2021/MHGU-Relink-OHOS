#!/usr/bin/env bash
# Rebuild runtime/touch.cpp into cpp-obj/runtime_touch.o, then relink libmhgucore.so.
set -e
SDK=/root/ohos-hms/sdk-hms-4052b12129c566db2033/26.0.0/native
CXX=$SDK/llvm/bin/clang++
B=/root/build/relink
D=$B/deps/out/arm64-v8a
SDLINC=$D/sdl3/include
CPPO=/root/build/mhgu-ohos/cpp-obj
FFX=$B/third_party/fsr-vulkan/upstream/ffx-1.1.4/sdk
INC="-I/root/build/mhgu-ohos/compat-include -I$B/runtime -I$SDLINC -I$B/third_party/volk -I$B/third_party/vk_mem_alloc -I$B/third_party -I$B -I$D/shaderc/include -I$D/ffmpeg/include -I$B/crates/mhgu-link-ffi/include -I$B/third_party/cimgui -I$B/third_party/cimgui/imgui -I$FFX/include -I$B/third_party/fsr-vulkan/include"
DEFS='-DGAMELIB_ID="4dbb66b724c00bf3" -DSHADER_ID="0000000000000000" -DMHGU_VERSION="0.4.0"'

echo "[touch] recompiling touch.cpp"
$CXX --target=aarch64-linux-ohos --sysroot=$SDK/sysroot -std=c++17 -fPIC -O2 \
  -fno-strict-aliasing -w -fvisibility=hidden $INC $DEFS \
  -c $B/runtime/touch.cpp -o $CPPO/runtime_touch.o 2>/root/build/mhgu-ohos/touch-compile.log || {
    echo "[touch] COMPILE FAILED"; grep 'error:' /root/build/mhgu-ohos/touch-compile.log | head -20; exit 1;
  }
echo "[touch] compiled OK: $(stat -c%s $CPPO/runtime_touch.o) bytes"
python3 -c "d=open('$CPPO/runtime_touch.o','rb').read(); print('[touch] combo string in .o:', b'combo fallback active' in d)"

echo "[touch] relinking core"
cd /root/build/mhgu-ohos
bash relink_core_sync.sh 2>&1 | tail -2
python3 -c "d=open('/root/build/mhgu-ohos/libmhgucore.so','rb').read(); print('[touch] combo string in core:', b'combo fallback active' in d, 'size', len(d))"
