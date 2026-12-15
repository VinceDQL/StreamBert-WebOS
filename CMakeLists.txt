# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.22)
project(streambert LANGUAGES C CXX)

# The kit: -DWNK_KIT_DIR=..., else $WNK_KIT_DIR, else the sibling checkout recorded here.
if (DEFINED ENV{WNK_KIT_DIR})
    set(_kit_default "$ENV{WNK_KIT_DIR}")
else ()
    set(_kit_default "/tmp/webos-native-app-kit")
endif ()
set(WNK_KIT_DIR "${_kit_default}" CACHE PATH "The webOS native app kit (absolute, or relative to this folder)")
get_filename_component(_kit "${WNK_KIT_DIR}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
if (NOT EXISTS "${_kit}/cmake/WnkApp.cmake")
    message(FATAL_ERROR "The webOS native app kit is not at ${_kit}: set WNK_KIT_DIR")
endif ()
set(WNK_FFMPEG ON)  # video playback (FfmpegSource)
include("${_kit}/cmake/WnkApp.cmake")

add_executable(streambert
        src/theme.cpp
        src/tmdb.cpp
        src/anilist.cpp
        src/library.cpp
        src/sources.cpp
        src/screens/setup.cpp
        src/screens/home.cpp
        src/screens/details.cpp
        src/screens/library.cpp
        src/screens/settings.cpp
        src/screens/search.cpp
        src/screens/player.cpp
        src/app.cpp
        main.cpp)
target_link_libraries(streambert PRIVATE
        wnk_app
        wnk_media_ffmpeg wnk_media_ndl wnk_media_starfish wnk_media_ui)
target_include_directories(streambert SYSTEM PRIVATE "${WNK_KIT_DIR}/third_party")
target_include_directories(streambert PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")

# Fonts (Atkinson Hyperlegible, OFL) live in fonts/ next to the executable, on the host and in the ipk.
set(WNK_APP_FONT_DIR "${WNK_FONT_DIR}")
add_custom_command(TARGET streambert POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${WNK_APP_FONT_DIR}" "$<TARGET_FILE_DIR:streambert>/fonts"
        VERBATIM)

# Bundle FFmpeg runtime libraries explicitly by name
set(STREAMBERT_BUNDLED_LIBS
    "${CMAKE_BINARY_DIR}/ffmpeg/lib/libavformat-wnk.so.63"
    "${CMAKE_BINARY_DIR}/ffmpeg/lib/libavcodec-wnk.so.63"
    "${CMAKE_BINARY_DIR}/ffmpeg/lib/libavutil-wnk.so.61"
    "${CMAKE_BINARY_DIR}/ffmpeg/lib/libswresample-wnk.so.7"
)

wnk_add_webos_package(
        TARGET streambert
        APPID org.streambert.webos
        TITLE "StreamBert"
        VERSION 1.0.0
        VENDOR "StreamBert"
        ICON "${CMAKE_CURRENT_SOURCE_DIR}/icon.png"
        LARGE_ICON "${CMAKE_CURRENT_SOURCE_DIR}/largeIcon.png"
        ICON_COLOR "#e50914"
        EXPECTED_NEEDED "${CMAKE_CURRENT_SOURCE_DIR}/expected-needed.txt"
        EXTRA_DIRS "${WNK_APP_FONT_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/i18n"
        BUNDLED_LIBS ${STREAMBERT_BUNDLED_LIBS}
        REQUIRED_PERMISSIONS "database.operation" "securitykey.operation")

# Host smoke test: OK, OK, Back twice at the root quits.
wnk_add_app_test(NAME e2e.streambert.starts_and_quits TARGET streambert PREFIX STREAMBERT
        KEYS "Return,Return,Escape,Escape" PASS "setup")
