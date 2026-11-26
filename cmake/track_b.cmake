# Track B (overlay + paste). Include from CMakeLists.txt:
#   include(${CMAKE_SOURCE_DIR}/cmake/track_b.cmake)

find_package(PkgConfig REQUIRED)

set(WPTT_SCANNER "${CMAKE_SOURCE_DIR}/third_party/sysroot/usr/bin/wayland-scanner")
if(NOT EXISTS "${WPTT_SCANNER}")
  find_program(WPTT_SCANNER wayland-scanner)
endif()

set(WPTT_PROTO_DIR "${CMAKE_SOURCE_DIR}/third_party/protocols")
set(WPTT_XDG_SHELL_XML
    "${CMAKE_SOURCE_DIR}/third_party/sysroot/usr/share/wayland-protocols/stable/xdg-shell/xdg-shell.xml")
set(WPTT_LAYER_SHELL_XML
    "${WPTT_PROTO_DIR}/wlr-layer-shell-unstable-v1.xml")

set(WPTT_GEN_DIR "${CMAKE_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${WPTT_GEN_DIR}")

set(WPTT_XDG_CLIENT_H "${WPTT_GEN_DIR}/xdg-shell-client-protocol.h")
set(WPTT_XDG_CLIENT_C "${WPTT_GEN_DIR}/xdg-shell-protocol.c")
set(WPTT_LAYER_CLIENT_H "${WPTT_GEN_DIR}/wlr-layer-shell-unstable-v1-client-protocol.h")
set(WPTT_LAYER_CLIENT_C "${WPTT_GEN_DIR}/wlr-layer-shell-unstable-v1-protocol.c")

# Truncation helper — no Wayland/cairo deps (unit-tested alone).
add_library(whistle_ptt_overlay_text STATIC src/overlay_text.c)
target_include_directories(whistle_ptt_overlay_text PUBLIC
  "${CMAKE_SOURCE_DIR}/include"
)

if(WPTT_SCANNER AND EXISTS "${WPTT_XDG_SHELL_XML}" AND EXISTS "${WPTT_LAYER_SHELL_XML}")
  add_custom_command(
    OUTPUT "${WPTT_XDG_CLIENT_H}"
    COMMAND "${WPTT_SCANNER}" client-header "${WPTT_XDG_SHELL_XML}" "${WPTT_XDG_CLIENT_H}"
    DEPENDS "${WPTT_XDG_SHELL_XML}"
    VERBATIM)
  add_custom_command(
    OUTPUT "${WPTT_XDG_CLIENT_C}"
    COMMAND "${WPTT_SCANNER}" private-code "${WPTT_XDG_SHELL_XML}" "${WPTT_XDG_CLIENT_C}"
    DEPENDS "${WPTT_XDG_SHELL_XML}"
    VERBATIM)
  add_custom_command(
    OUTPUT "${WPTT_LAYER_CLIENT_H}"
    COMMAND "${WPTT_SCANNER}" client-header "${WPTT_LAYER_SHELL_XML}" "${WPTT_LAYER_CLIENT_H}"
    DEPENDS "${WPTT_LAYER_SHELL_XML}"
    VERBATIM)
  add_custom_command(
    OUTPUT "${WPTT_LAYER_CLIENT_C}"
    COMMAND "${WPTT_SCANNER}" private-code "${WPTT_LAYER_SHELL_XML}" "${WPTT_LAYER_CLIENT_C}"
    DEPENDS "${WPTT_LAYER_SHELL_XML}"
    VERBATIM)

  pkg_check_modules(WPTT_WAYLAND REQUIRED wayland-client)
  pkg_check_modules(WPTT_CAIRO cairo)
  pkg_check_modules(WPTT_PANGO pangocairo pango)

  add_library(whistle_ptt_overlay STATIC
    src/overlay_wayland.c
    "${WPTT_XDG_CLIENT_C}"
    "${WPTT_LAYER_CLIENT_C}"
    "${WPTT_XDG_CLIENT_H}"
    "${WPTT_LAYER_CLIENT_H}"
  )
  target_include_directories(whistle_ptt_overlay PUBLIC
    "${CMAKE_SOURCE_DIR}/include"
    "${WPTT_GEN_DIR}"
  )
  target_include_directories(whistle_ptt_overlay PRIVATE
    ${WPTT_WAYLAND_INCLUDE_DIRS}
    ${WPTT_CAIRO_INCLUDE_DIRS}
    ${WPTT_PANGO_INCLUDE_DIRS}
  )
  # Absolute shared libs only — avoid sysroot .a and build-host RUNPATH.
  set(_WPTT_LIBDIR /usr/lib/aarch64-linux-gnu)
  set(_WPTT_SYSROOT_LIB
      "${CMAKE_SOURCE_DIR}/third_party/sysroot/usr/lib/aarch64-linux-gnu")
  find_library(WPTT_LIB_WAYLAND NAMES libwayland-client.so wayland-client
    PATHS "${_WPTT_SYSROOT_LIB}" "${_WPTT_LIBDIR}" NO_DEFAULT_PATH)
  find_library(WPTT_LIB_CAIRO NAMES libcairo.so cairo
    PATHS "${_WPTT_LIBDIR}" NO_DEFAULT_PATH)
  find_library(WPTT_LIB_PANGOCAIRO NAMES libpangocairo-1.0.so pangocairo-1.0
    PATHS "${_WPTT_LIBDIR}" NO_DEFAULT_PATH)
  find_library(WPTT_LIB_PANGO NAMES libpango-1.0.so pango-1.0
    PATHS "${_WPTT_LIBDIR}" NO_DEFAULT_PATH)
  find_library(WPTT_LIB_GOBJECT NAMES libgobject-2.0.so gobject-2.0
    PATHS "${_WPTT_LIBDIR}" NO_DEFAULT_PATH)
  find_library(WPTT_LIB_GLIB NAMES libglib-2.0.so glib-2.0
    PATHS "${_WPTT_LIBDIR}" NO_DEFAULT_PATH)
  find_library(WPTT_LIB_HARFBUZZ NAMES libharfbuzz.so harfbuzz
    PATHS "${_WPTT_LIBDIR}" NO_DEFAULT_PATH)
  find_library(WPTT_LIB_PCRE2 NAMES libpcre2-8.so pcre2-8
    PATHS "${_WPTT_LIBDIR}" NO_DEFAULT_PATH)
  find_library(WPTT_LIB_FFI NAMES libffi.so ffi
    PATHS "${_WPTT_LIBDIR}" NO_DEFAULT_PATH)
  if(NOT WPTT_LIB_WAYLAND)
    find_library(WPTT_LIB_WAYLAND wayland-client)
  endif()
  if(NOT WPTT_LIB_CAIRO)
    find_library(WPTT_LIB_CAIRO cairo)
  endif()
  target_link_libraries(whistle_ptt_overlay PUBLIC
    whistle_ptt_overlay_text
    ${WPTT_LIB_WAYLAND}
    ${WPTT_LIB_PANGOCAIRO}
    ${WPTT_LIB_PANGO}
    ${WPTT_LIB_CAIRO}
    ${WPTT_LIB_GOBJECT}
    ${WPTT_LIB_GLIB}
    ${WPTT_LIB_HARFBUZZ}
    ${WPTT_LIB_PCRE2}
    ${WPTT_LIB_FFI}
  )
  target_compile_options(whistle_ptt_overlay PRIVATE
    ${WPTT_WAYLAND_CFLAGS_OTHER}
    ${WPTT_CAIRO_CFLAGS_OTHER}
    ${WPTT_PANGO_CFLAGS_OTHER}
  )
  set(WPTT_HAVE_OVERLAY 1)
else()
  message(WARNING "wayland-scanner or protocol XML missing; overlay library skipped")
  set(WPTT_HAVE_OVERLAY 0)
endif()

# Paste (Task 5): enabled when src/paste_xtest.c exists
if(EXISTS "${CMAKE_SOURCE_DIR}/src/paste_xtest.c")
  pkg_check_modules(WPTT_XTST xtst x11)
  if(WPTT_XTST_FOUND)
    add_library(whistle_ptt_paste STATIC src/paste_xtest.c)
    target_include_directories(whistle_ptt_paste PUBLIC
      "${CMAKE_SOURCE_DIR}/include"
    )
    target_include_directories(whistle_ptt_paste PRIVATE ${WPTT_XTST_INCLUDE_DIRS})
    # Force system shared libs — never sysroot .a (bloat + host RUNPATH).
    # Host may lack unversioned libXtst.so; use the SONAME symlink.
    set(WPTT_LIB_XTST /usr/lib/aarch64-linux-gnu/libXtst.so.6 CACHE FILEPATH "" FORCE)
    set(WPTT_LIB_X11 /usr/lib/aarch64-linux-gnu/libX11.so CACHE FILEPATH "" FORCE)
    set(WPTT_LIB_XEXT /usr/lib/aarch64-linux-gnu/libXext.so CACHE FILEPATH "" FORCE)
    set(WPTT_LIB_XCB /usr/lib/aarch64-linux-gnu/libxcb.so CACHE FILEPATH "" FORCE)
    target_link_libraries(whistle_ptt_paste PUBLIC
      ${WPTT_LIB_XTST}
      ${WPTT_LIB_X11}
      ${WPTT_LIB_XEXT}
      ${WPTT_LIB_XCB}
    )
    target_compile_options(whistle_ptt_paste PRIVATE ${WPTT_XTST_CFLAGS_OTHER})
    set(WPTT_HAVE_PASTE 1)
  else()
    message(WARNING "libXtst/X11 not found; paste library skipped")
    set(WPTT_HAVE_PASTE 0)
  endif()
else()
  set(WPTT_HAVE_PASTE 0)
endif()

if(TARGET whistle_ptt_core)
  if(WPTT_HAVE_OVERLAY)
    target_link_libraries(whistle_ptt_core PUBLIC whistle_ptt_overlay)
  else()
    target_link_libraries(whistle_ptt_core PUBLIC whistle_ptt_overlay_text)
  endif()
  if(WPTT_HAVE_PASTE)
    target_link_libraries(whistle_ptt_core PUBLIC whistle_ptt_paste)
  endif()
endif()

if(WPTT_BUILD_TESTS)
  add_executable(test_overlay_text_trunc tests/test_overlay_text_trunc.c)
  target_link_libraries(test_overlay_text_trunc PRIVATE whistle_ptt_overlay_text)
  add_test(NAME test_overlay_text_trunc COMMAND test_overlay_text_trunc)

  if(WPTT_HAVE_PASTE AND EXISTS "${CMAKE_SOURCE_DIR}/tests/test_paste_empty_noop.c")
    add_executable(test_paste_empty_noop tests/test_paste_empty_noop.c)
    target_link_libraries(test_paste_empty_noop PRIVATE whistle_ptt_paste)
    add_test(NAME test_paste_empty_noop COMMAND test_paste_empty_noop)
  endif()
endif()
