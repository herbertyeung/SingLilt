# Optional SDK dependency and local build deployment.
# Copyright (c) 2026 Herbert Yeung
# SPDX-License-Identifier: MIT

set(SINGLILT_PIANO_NATIVE_ROOT "" CACHE PATH "PianoNative SDK checkout with a built dist directory")
set(SINGLILT_PIANO_NATIVE_LICENSE "" CACHE FILEPATH "Optional PianoNative library redistribution license")
if(WIN32)
    # Bind the package check to the last linked executable, even when an old piano directory remains.
    set(piano_backend "sampled")
    if(SINGLILT_PIANO_NATIVE_ROOT)
        set(piano_backend "native")
    endif()
    file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/generated/piano-backend.txt" CONTENT "${piano_backend}\n")
    add_custom_command(TARGET SingLilt POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_BINARY_DIR}/generated/piano-backend.txt"
            "$<TARGET_FILE_DIR:SingLilt>/piano-backend.txt"
        VERBATIM)
endif()
if(NOT SINGLILT_PIANO_NATIVE_ROOT)
    return()
endif()

if(APPLE)
    message(FATAL_ERROR "PianoNative is available for Windows and Linux x64 only. Clear SINGLILT_PIANO_NATIVE_ROOT to use the sampled piano on macOS.")
elseif(WIN32)
    set(piano_library "windows-x64/htpiano.dll")
    find_package(Qt6 6.8 REQUIRED COMPONENTS Multimedia)
else()
    set(piano_library "linux-x64/libhtpiano.so.1")
endif()
set(piano_sdk "${SINGLILT_PIANO_NATIVE_ROOT}")
foreach(asset IN ITEMS "include/htpiano.h" "dist/${piano_library}" "dist/data/instruments.htbank"
                       "dist/data/licenses/BANK-NOTICE.txt")
    if(NOT EXISTS "${piano_sdk}/${asset}")
        message(FATAL_ERROR "PianoNative SDK file not found: ${piano_sdk}/${asset}")
    endif()
endforeach()
if(SINGLILT_PIANO_NATIVE_LICENSE AND NOT EXISTS "${SINGLILT_PIANO_NATIVE_LICENSE}")
    message(FATAL_ERROR "PianoNative library license not found: ${SINGLILT_PIANO_NATIVE_LICENSE}")
endif()

target_compile_definitions(SingLilt PRIVATE SINGLILT_PIANO_NATIVE=1)
target_include_directories(SingLilt PRIVATE "${piano_sdk}/include")
if(WIN32)
    target_link_libraries(SingLilt PRIVATE Qt6::Multimedia)
endif()
set(piano_runtime "$<TARGET_FILE_DIR:SingLilt>/piano")
add_custom_command(TARGET SingLilt POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${piano_runtime}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${piano_sdk}/dist/${piano_library}"
        "${piano_sdk}/dist/data/instruments.htbank" "${piano_runtime}"
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${piano_sdk}/dist/data/licenses"
        "${piano_runtime}/licenses"
    COMMENT "Deploy local PianoNative runtime"
    VERBATIM)
if(SINGLILT_PIANO_NATIVE_LICENSE)
    add_custom_command(TARGET SingLilt POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SINGLILT_PIANO_NATIVE_LICENSE}"
            "${piano_runtime}/DLL-LICENSE.txt"
        VERBATIM)
endif()
