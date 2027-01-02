#
# Tapes -- the app docs/AUDIO.md builds, chapter by chapter: a soundboard of
# SoundEffects, a music player with audio focus handled, voice memos recorded
# with AudioRecorder and kept as Ogg Opus (shared as MP3), and a tone
# generator that renders on the audio thread.
#
#     .\build.ps1 samples\audioguide                   # Android
#     .\build.ps1 samples\audioguide -Platform windows # Windows
#     .\tools\preview.ps1 -Project samples\audioguide           # the desktop preview
#
# The sounds are samples/audio's (tests/media-audio/make_sample_sounds.py).
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(audioguide VERSION 0.1.0 LANGUAGES CXX C)

include(${DIL_DIR}/CMakeLists.txt)

set(_tapes_cpp src/studio.cpp)
set(_tapes_cpp_abs ${_tapes_cpp})
list(TRANSFORM _tapes_cpp_abs PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")

dil_app(
    # the system's share UI: opt-in on Windows (dil/cmake/dil_windows_optin.cmake).
    SHARE
    # WAV is always there; mp3 ogg flac are the decoders the Music page plays,
    # opus keeps the memos small (and plays them), mp3enc shares them, record
    # is the microphone.
    AUDIO     mp3 ogg flac opus mp3enc record
    # Shared memos go out as content:// URIs on Android.
    FILE_PROVIDER
    SOURCES   main.cpp ${_tapes_cpp}
    DIL       ${CMAKE_CURRENT_SOURCE_DIR}/ui/tapes.dil
              ${CMAKE_CURRENT_SOURCE_DIR}/ui/studio.dil
              ${CMAKE_CURRENT_SOURCE_DIR}/ui/pad.dil
              ${CMAKE_CURRENT_SOURCE_DIR}/ui/pads_page.dil
              ${CMAKE_CURRENT_SOURCE_DIR}/ui/music_page.dil
              ${CMAKE_CURRENT_SOURCE_DIR}/ui/memos_page.dil
              ${CMAKE_CURRENT_SOURCE_DIR}/ui/tone_page.dil
    INCLUDES  ${CMAKE_CURRENT_SOURCE_DIR}
    ASSETS    ${CMAKE_CURRENT_SOURCE_DIR}/ui/sounds
    # The preview compiles the bridge too: the pages bind its model.
    PREVIEW_HARNESS ${_tapes_cpp_abs})
