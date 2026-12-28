cmake_minimum_required(VERSION 3.22.1)
project(deskflow_bridge_android C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

add_library(deskflow_bridge_android SHARED
    android_bridge_jni.c
    ../../../../../../src/bridge.c
    ../../../../../../src/relative_pointer.c
    ../../../../../../src/android_compat.c
    ../../../../../../src/deskflow_client.c
    ../../../../../../src/keymap.c
    ../../../../../../src/clipboard.c
    ../../../../../../platform/android/android_engine.c
    ../../../../../../platform/android/uhid_local.c
)

target_compile_definitions(deskflow_bridge_android PRIVATE
    OTG_NO_AOA=1
    OTG_ANDROID_NO_TLS=1
)

# Keep every PT_LOAD segment compatible with Android devices using 16 KB
# memory pages. NDK r28 defaults to this layout, while the explicit linker
# option protects local and future toolchain changes.
target_link_options(deskflow_bridge_android PRIVATE
    "-Wl,-z,max-page-size=16384"
)

target_include_directories(deskflow_bridge_android PRIVATE
    ../../../../../../src
    ../../../../../../platform/android
)

find_library(log-lib log)
target_link_libraries(deskflow_bridge_android PRIVATE ${log-lib})
