cmake_minimum_required(VERSION 3.22)
project(mhguprobe C CXX)
add_library(mhguprobe SHARED probe.cpp)
target_link_libraries(mhguprobe PRIVATE vulkan native_window ace_napi.z hilog_ndk.z)
