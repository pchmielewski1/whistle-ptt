cmake_minimum_required(VERSION 3.16)
project(whistle-ptt C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

option(WPTT_BUILD_TESTS "Build unit tests" ON)

# Optional vendored sysroot for build-host headers (wayland/evdev/xtst).
set(WPTT_SYSROOT "${CMAKE_SOURCE_DIR}/third_party/sysroot")
if(EXISTS "${WPTT_SYSROOT}/usr/lib/aarch64-linux-gnu/pkgconfig")
  list(PREPEND CMAKE_PREFIX_PATH "${WPTT_SYSROOT}/usr")
  set(ENV{PKG_CONFIG_PATH}
      "${WPTT_SYSROOT}/usr/lib/aarch64-linux-gnu/pkgconfig:${WPTT_SYSROOT}/usr/share/pkgconfig:$ENV{PKG_CONFIG_PATH}")
  include_directories(SYSTEM "${WPTT_SYSROOT}/usr/include")
  link_directories("${WPTT_SYSROOT}/usr/lib/aarch64-linux-gnu")
endif()

set(WPTT_CACTUS_DIR "${CMAKE_SOURCE_DIR}/third_party/cactus/linux-arm64")
set(WHISTLE_CACT "${CMAKE_SOURCE_DIR}/third_party/cactus/models/whistle.cact")

add_library(whistle_ptt_core STATIC
  src/ptt_stub.c
)
target_include_directories(whistle_ptt_core PUBLIC
  "${CMAKE_SOURCE_DIR}/include"
)

add_executable(whistle-ptt src/main.c)
target_link_libraries(whistle-ptt PRIVATE whistle_ptt_core)

if(WPTT_BUILD_TESTS)
  enable_testing()
  add_executable(test_ptt_state tests/test_ptt_state.c)
  target_link_libraries(test_ptt_state PRIVATE whistle_ptt_core)
  add_test(NAME test_ptt_state COMMAND test_ptt_state)
endif()

message(STATUS "WHISTLE_CACT=${WHISTLE_CACT}")
message(STATUS "WPTT_CACTUS_DIR=${WPTT_CACTUS_DIR}")
