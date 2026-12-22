cmake_minimum_required(VERSION 3.10)

if(NOT DEFINED ENV{VITASDK})
  message(FATAL_ERROR "Please define VITASDK to point to your SDK path!")
endif()

set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "Toolchain file")
project(PocketVideo C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -O3 -Wall -Wno-unused-variable -Wl,--allow-multiple-definition -Wl,--defsym=__sce_headroom=0x10000 -Wl,--wrap=socket -Wl,--wrap=_close_r -Wl,--wrap=setsockopt -Wl,--wrap=_fcntl_r -Wl,--wrap=connect -Wl,--wrap=recv -Wl,--wrap=_read_r -Wl,--wrap=send -Wl,--wrap=_write_r")

include_directories(
  include
  ${VITASDK}/arm-vita-eabi/include
  ${VITASDK}/arm-vita-eabi/include/SDL2
  ${VITASDK}/arm-vita-eabi/include/freetype2
)

set(SOURCES
  src/main.c
  src/network.c
  src/invidious.c
  src/ui.c
  src/emoji_colr.c
  src/cJSON.c
  src/compat.c
)

add_executable(pocketvideo ${SOURCES})

target_link_libraries(pocketvideo
  SDL2
  freetype
  bz2
  png
  jpeg
  z
  curl
  ssl
  crypto
  zstd
  pthread
  SceLibKernel_stub
  SceDisplay_stub
  SceGxm_stub
  SceCtrl_stub
  SceTouch_stub
  SceHid_stub
  SceMotion_stub
  ScePower_stub
  ScePgf_stub
  ScePvf_stub
  SceCommonDialog_stub
  SceIme_stub
  SceNet_stub
  SceNetCtl_stub
  SceAudio_stub
  SceAudioIn_stub
  SceSysmodule_stub
  SceAppMgr_stub
  SceAppUtil_stub
  SceProcessmgr_stub
  SceAvPlayer_stub
  m
)

vita_create_self(eboot.bin pocketvideo UNSAFE)

vita_create_vpk(PocketVideo.vpk "PKTV00001" eboot.bin
  VERSION "01.00"
  NAME "PocketVideo"
  FILE sce_sys/icon0.png sce_sys/icon0.png
  FILE sce_sys/livearea/contents/bg.png sce_sys/livearea/contents/bg.png
  FILE sce_sys/livearea/contents/startup.png sce_sys/livearea/contents/startup.png
  FILE sce_sys/livearea/contents/template.xml sce_sys/livearea/contents/template.xml
  FILE assets/fonts/NotoSans-Regular.ttf assets/fonts/NotoSans-Regular.ttf
  FILE assets/fonts/NotoColorEmoji-Regular.ttf assets/fonts/NotoColorEmoji-Regular.ttf
  FILE assets/fonts/NotoSansJP-Regular.ttf assets/fonts/NotoSansJP-Regular.ttf
  FILE assets/textures/bg.png assets/textures/bg.png
  FILE assets/textures/bubble_glass.png assets/textures/bubble_glass.png
  FILE assets/sounds/bubble_pop.wav assets/sounds/bubble_pop.wav
  FILE assets/sounds/peel.wav assets/sounds/peel.wav
  FILE assets/openssl.cnf assets/openssl.cnf
  FILE assets/cacert.pem assets/cacert.pem
)
