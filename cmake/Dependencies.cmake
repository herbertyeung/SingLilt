# Pinned desktop library discovery and imported runtime targets.
# Copyright (c) 2026 Herbert Yeung
# Author: Herbert Yeung
# SPDX-License-Identifier: MIT

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    if(EXISTS "${CMAKE_BINARY_DIR}/_deps/Qt/6.8.3/gcc_64")
        list(PREPEND CMAKE_PREFIX_PATH "${CMAKE_BINARY_DIR}/_deps/Qt/6.8.3/gcc_64")
    endif()
    find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets PrintSupport Network Concurrent Multimedia)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(FluidSynth REQUIRED IMPORTED_TARGET fluidsynth>=2.3)
    pkg_check_modules(Tesseract REQUIRED IMPORTED_TARGET tesseract>=5)
    find_package(ALSA REQUIRED)
    add_library(FluidSynthRuntime INTERFACE)
    target_link_libraries(FluidSynthRuntime INTERFACE PkgConfig::FluidSynth)
    return()
endif()

if(EXISTS "${CMAKE_BINARY_DIR}/_deps/Qt/6.8.3/msvc2022_64")
    list(PREPEND CMAKE_PREFIX_PATH "${CMAKE_BINARY_DIR}/_deps/Qt/6.8.3/msvc2022_64")
endif()
find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets PrintSupport Network Concurrent)
if(APPLE)
    find_package(Qt6 6.8 REQUIRED COMPONENTS Multimedia CorePrivate Svg)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(FLUIDSYNTH REQUIRED fluidsynth)
    find_library(SINGLILT_FLUIDSYNTH_DYLIB NAMES fluidsynth HINTS ${FLUIDSYNTH_LIBRARY_DIRS} REQUIRED)
    add_library(FluidSynthRuntime SHARED IMPORTED)
    set_target_properties(FluidSynthRuntime PROPERTIES
        IMPORTED_LOCATION "${SINGLILT_FLUIDSYNTH_DYLIB}"
        INTERFACE_INCLUDE_DIRECTORIES "${FLUIDSYNTH_INCLUDE_DIRS}")
    set(SALAMANDER_SF2 "${CMAKE_BINARY_DIR}/_deps/SoundFonts/Salamander.sf2" CACHE FILEPATH "Salamander SF2")
    set(GENERALUSER_SF2 "${CMAKE_BINARY_DIR}/_deps/SoundFonts/GeneralUser-GS.sf2" CACHE FILEPATH "General MIDI SF2")
else()
set(FLUIDSYNTH_ROOT "${CMAKE_BINARY_DIR}/_deps/FluidSynth/fluidsynth-v2.6.1-win10-x64-cpp11" CACHE PATH "FluidSynth runtime")
set(SALAMANDER_SF2 "${CMAKE_BINARY_DIR}/_deps/SoundFonts/SalamanderGrandPiano-SF2-V3+20200602/SalamanderGrandPiano-V3+20200602.sf2" CACHE FILEPATH "Salamander SF2")
if(NOT EXISTS "${FLUIDSYNTH_ROOT}/lib/libfluidsynth-3.lib" OR NOT EXISTS "${SALAMANDER_SF2}")
    message(FATAL_ERROR "Run pwsh -File scripts/setup-soundfonts.ps1 to fetch the verified runtime and piano.")
endif()
add_library(FluidSynthRuntime SHARED IMPORTED)
set_target_properties(FluidSynthRuntime PROPERTIES
    IMPORTED_IMPLIB "${FLUIDSYNTH_ROOT}/lib/libfluidsynth-3.lib"
    IMPORTED_LOCATION "${FLUIDSYNTH_ROOT}/bin/libfluidsynth-3.dll"
    INTERFACE_INCLUDE_DIRECTORIES "${FLUIDSYNTH_ROOT}/include")

endif()
