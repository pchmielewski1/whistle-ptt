cmake_minimum_required(VERSION 3.16)
project(whistle-ptt C CXX)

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
  # Do NOT link_directories(sysroot): ld prefers .a over .so there and embeds a
  # RUNPATH to the build host. Runtime libs come from the system (or Track B
  # find_library paths under /usr/lib/aarch64-linux-gnu).
endif()

set(WPTT_CACTUS_DIR "${CMAKE_SOURCE_DIR}/third_party/cactus/linux-arm64")
# Overridable via -DWHISTLE_CACT=… (packaging uses the install path).
# Runtime WPTT_MODEL still wins over the baked-in default.
set(WHISTLE_CACT "${CMAKE_SOURCE_DIR}/third_party/cactus/models/whistle.cact"
    CACHE FILEPATH "Default path to whistle.cact (override with WPTT_MODEL)")
set(WHISTLE_SILENCE_WAV "${CMAKE_SOURCE_DIR}/third_party/cactus/models/silence_1s.wav")

find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
  pkg_check_modules(ALSA QUIET alsa)
endif()

add_library(whistle_ptt_core STATIC
  src/ptt.c
  src/hotkey_evdev.c
  src/stt_cactus.c
  src/audio_alsa.c
)
target_include_directories(whistle_ptt_core PUBLIC
  "${CMAKE_SOURCE_DIR}/include"
  "${WPTT_CACTUS_DIR}"
)
target_compile_definitions(whistle_ptt_core PUBLIC
  "WHISTLE_CACT=\"${WHISTLE_CACT}\""
)
# libcactus.a is built against libc++; final links need c++/c++abi.
target_link_libraries(whistle_ptt_core PUBLIC
  "${WPTT_CACTUS_DIR}/libcactus.a"
  c++
  c++abi
  pthread
  m
  dl
  asound
)
if(ALSA_FOUND)
  target_include_directories(whistle_ptt_core PRIVATE ${ALSA_INCLUDE_DIRS})
  target_compile_options(whistle_ptt_core PRIVATE ${ALSA_CFLAGS_OTHER})
endif()


add_executable(whistle-ptt src/main.c)
target_link_libraries(whistle-ptt PRIVATE whistle_ptt_core)
# Packaged binary must not embed build-host sysroot RUNPATH.
set_target_properties(whistle-ptt PROPERTIES
  BUILD_RPATH ""
  INSTALL_RPATH ""
  SKIP_BUILD_RPATH TRUE
)

if(WPTT_BUILD_TESTS)
  enable_testing()
  # PTT unit tests ship fakes for stt/audio/overlay/paste — link ptt.c only.
  add_executable(test_ptt_state tests/test_ptt_state.c src/ptt.c)
  target_include_directories(test_ptt_state PRIVATE "${CMAKE_SOURCE_DIR}/include")
  add_test(NAME test_ptt_state COMMAND test_ptt_state)

  add_executable(test_stt_silence tests/test_stt_silence.c)
  target_link_libraries(test_stt_silence PRIVATE whistle_ptt_core)
  set(WPTT_TREE_CACT
      "${CMAKE_SOURCE_DIR}/third_party/cactus/models/whistle.cact")
  target_compile_definitions(test_stt_silence PRIVATE
    "WHISTLE_SILENCE_WAV=\"${WHISTLE_SILENCE_WAV}\""
    "WPTT_TEST_MODEL=\"${WPTT_TREE_CACT}\""
  )
  add_test(NAME test_stt_silence COMMAND test_stt_silence)

  add_executable(test_audio_format tests/test_audio_format.c)
  target_link_libraries(test_audio_format PRIVATE whistle_ptt_core)
  add_test(NAME test_audio_format COMMAND test_audio_format)
endif()

message(STATUS "WHISTLE_CACT=${WHISTLE_CACT}")
message(STATUS "WPTT_CACTUS_DIR=${WPTT_CACTUS_DIR}")

# Subagent B overlay/paste (optional). Disable with -DWPTT_ENABLE_TRACK_B=OFF
# when Track B sources are mid-edit and would block core/audio/stt builds.
option(WPTT_ENABLE_TRACK_B "Include cmake/track_b.cmake (overlay/paste)" ON)
if(WPTT_ENABLE_TRACK_B AND EXISTS "${CMAKE_SOURCE_DIR}/cmake/track_b.cmake")
  include("${CMAKE_SOURCE_DIR}/cmake/track_b.cmake")
endif()

