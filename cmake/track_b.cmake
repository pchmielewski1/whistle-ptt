# Track B — CardputerZero native UI path:
#   overlay → /dev/fb0 (APPLaunch owns the LCD; Wayland layer-shell is invisible)
#   paste   → keyboard evdev inject (ZClaw/libinput shares the device)

add_library(whistle_ptt_overlay_text STATIC src/overlay_text.c)
target_include_directories(whistle_ptt_overlay_text PUBLIC
  "${CMAKE_SOURCE_DIR}/include"
)

add_library(whistle_ptt_overlay STATIC src/overlay_fbdev.c)
target_include_directories(whistle_ptt_overlay PUBLIC
  "${CMAKE_SOURCE_DIR}/include"
)
target_link_libraries(whistle_ptt_overlay PUBLIC whistle_ptt_overlay_text pthread)
set(WPTT_HAVE_OVERLAY 1)

add_library(whistle_ptt_paste STATIC src/paste_evdev.c)
target_include_directories(whistle_ptt_paste PUBLIC
  "${CMAKE_SOURCE_DIR}/include"
)
target_link_libraries(whistle_ptt_paste PUBLIC whistle_ptt_overlay_text)
set(WPTT_HAVE_PASTE 1)

# LD_PRELOAD helper for ZClaw: official cp0_keyboard_inject_text over Unix socket
add_library(wptt_zclaw_paste SHARED src/zclaw_paste_preload.c)
set_target_properties(wptt_zclaw_paste PROPERTIES
  OUTPUT_NAME "wptt_zclaw_paste"
  BUILD_RPATH ""
  INSTALL_RPATH ""
  SKIP_BUILD_RPATH TRUE
)
target_link_libraries(wptt_zclaw_paste PRIVATE pthread dl)

if(TARGET whistle_ptt_core)
  target_link_libraries(whistle_ptt_core PUBLIC whistle_ptt_overlay)
  target_link_libraries(whistle_ptt_core PUBLIC whistle_ptt_paste)
endif()

if(WPTT_BUILD_TESTS)
  add_executable(test_overlay_text_trunc tests/test_overlay_text_trunc.c)
  target_link_libraries(test_overlay_text_trunc PRIVATE whistle_ptt_overlay_text)
  add_test(NAME test_overlay_text_trunc COMMAND test_overlay_text_trunc)

  add_executable(test_paste_empty_noop tests/test_paste_empty_noop.c)
  target_link_libraries(test_paste_empty_noop PRIVATE whistle_ptt_paste)
  add_test(NAME test_paste_empty_noop COMMAND test_paste_empty_noop)
endif()

message(STATUS "Track B: fbdev overlay + evdev paste (CardputerZero LCD path)")
