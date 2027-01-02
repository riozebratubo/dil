#
# Audio -- a sample, and the device check for dil::audio:
# Audio and MediaPlayer over Ogg, MP3, FLAC and WAV; SoundEffect; a metronome
# rendered on the audio thread with the device's latency beside it; and
# AudioRecorder into a WAV.
#
#     .\build.ps1 samples\audio -Install
#     .\build.ps1 samples\audio -Platform windows -Run
#     .\tools\preview.ps1 -Project samples\audio
#
# The sounds are synthesized by tests/media-audio/make_sample_sounds.py.
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(audiosample VERSION 0.1.0 LANGUAGES CXX C)

include(${DIL_DIR}/CMakeLists.txt)

dil_app(
    SOURCES  main.cpp
    DIL      ${CMAKE_CURRENT_SOURCE_DIR}/audio_sample.dil
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}
    ASSETS   ${CMAKE_CURRENT_SOURCE_DIR}/sounds
    AUDIO    mp3 ogg flac record)
