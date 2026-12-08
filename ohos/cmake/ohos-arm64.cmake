# 统一入口：指向本机 OpenHarmony/HarmonyOS native SDK（API 26）的官方工具链
# 用法：cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=ohos/cmake/ohos-arm64.cmake -DOHOS_ARCH=arm64-v8a
set(OHOS_SDK_NATIVE "/root/sdk/native" CACHE PATH "OpenHarmony/HarmonyOS native SDK")
include("${OHOS_SDK_NATIVE}/build/cmake/ohos.toolchain.cmake")
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
