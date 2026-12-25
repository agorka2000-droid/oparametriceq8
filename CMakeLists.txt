# OParametricEQ8: an eight-band parametric equalizer, a port of the Delphi VST2 plug-in of 2006-2011.
# Native CLAP; VST3 (and AUv2 on macOS) through clap-wrapper.
#
# Targets:
#   OParametricEQ8-impl   static library with the whole plugin (CLAP API)
#   OParametricEQ8_clap   OParametricEQ8.clap
#   OParametricEQ8_vst3   OParametricEQ8.vst3
#   OParametricEQ8_auv2   OParametricEQ8.component (macOS)
#   opeq_sound_test       the equalizer against the recorded responses of the original (ctest)
#   opeq_test_host        runs the built .clap like a DAW would and checks it (ctest)
#
# Windows and macOS have the editor; Linux builds without one. On macOS build a universal binary with
# -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64". Packaging: packaging/windows, packaging/macos.

cmake_minimum_required(VERSION 3.21)
# std::filesystem needs macOS 10.15.
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.15" CACHE STRING "Minimum macOS version")
project(OParametricEQ8 VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# The static libraries end up inside a shared plugin module.
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)
# Static MSVC runtime: the plugin needs no VC++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
if(APPLE)
    enable_language(OBJC OBJCXX)
    set(CMAKE_OBJCXX_STANDARD 17)
    set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
endif()

include(cmake/Dependencies.cmake)

set(OPEQ_VERSION ${PROJECT_VERSION})
set(OPEQ_NAME "OParametricEQ8")
set(OPEQ_ID "com.olegsharonov.oparametriceq8")
set(OPEQ_VENDOR "Oleg Sharonov")
set(OPEQ_URL "https://sample.cloud/oparametriceq8")
string(TIMESTAMP OPEQ_YEAR "%Y")

configure_file(src/plugin_info.h.in ${CMAKE_CURRENT_BINARY_DIR}/generated/plugin_info.h @ONLY)
include(cmake/EmbedFiles.cmake)
set(OPEQ_FONT_DIR ${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts)
opeq_embed_files(${CMAKE_CURRENT_BINARY_DIR}/generated/embedded_files.cpp
    FontRegular ${OPEQ_FONT_DIR}/IBMPlexSansCondensed-Regular.ttf
    FontMedium ${OPEQ_FONT_DIR}/IBMPlexSansCondensed-Medium.ttf
    FontSemiBold ${OPEQ_FONT_DIR}/IBMPlexSansCondensed-SemiBold.ttf)

function(opeq_set_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8 /wd4100)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wno-unused-parameter)
    endif()
endfunction()

set(OPEQ_SOURCES
    src/analyzer.h
    src/clap_host_requests.h
    src/editor_platform.h
    src/editor_window.h
    src/eq_dsp.cpp
    src/eq_dsp.h
    src/eq_plugin.cpp
    src/eq_plugin.h
    src/params.cpp
    src/params.h
    src/plugin_entry.cpp
    src/plugin_entry.h
    src/plugin_info.h.in
    src/preset_file.cpp
    src/preset_file.h
)

if(WIN32 OR APPLE)
    list(APPEND OPEQ_SOURCES
        src/editor_ui.cpp
        src/editor_ui.h
        src/embedded_files.h
        ${CMAKE_CURRENT_BINARY_DIR}/generated/embedded_files.cpp)
endif()
if(WIN32)
    list(APPEND OPEQ_SOURCES src/win32/editor_platform_win32.cpp src/win32/editor_window_win32.cpp)
elseif(APPLE)
    list(APPEND OPEQ_SOURCES src/mac/editor_platform_mac.mm src/mac/editor_window_mac.mm)
else()
    # Linux: no editor window yet (the UI itself is portable ImGui).
    message(STATUS "OParametricEQ8: building without a GUI on this platform")
    list(APPEND OPEQ_SOURCES src/editor_none.cpp)
endif()

add_library(OParametricEQ8-impl STATIC ${OPEQ_SOURCES})
target_include_directories(OParametricEQ8-impl PRIVATE src ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_link_libraries(OParametricEQ8-impl
    PUBLIC clap clap-wrapper-extensions)
if(WIN32)
    target_link_libraries(OParametricEQ8-impl PRIVATE opeq_imgui ole32 shell32 uuid)
    target_compile_definitions(OParametricEQ8-impl PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
elseif(APPLE)
    find_package(Threads REQUIRED)
    target_link_libraries(OParametricEQ8-impl PRIVATE opeq_imgui Threads::Threads
        "-framework Cocoa" "-framework Metal" "-framework QuartzCore")
    target_compile_options(OParametricEQ8-impl PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
    # Objective-C class names are process-wide: suffix them with the version (editor_window_mac.mm).
    target_compile_definitions(OParametricEQ8-impl PRIVATE OPEQ_OBJC_SUFFIX=_${OPEQ_OBJC_SUFFIX})
else()
    find_package(Threads REQUIRED)
    target_link_libraries(OParametricEQ8-impl PRIVATE Threads::Threads)
endif()
if(NOT WIN32 AND NOT APPLE)
    set_target_properties(OParametricEQ8-impl PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
endif()
opeq_set_warnings(OParametricEQ8-impl)
set_target_properties(OParametricEQ8-impl PROPERTIES FOLDER plugin)
set(OPEQ_FORMATS CLAP VST3)
if(APPLE)
    list(APPEND OPEQ_FORMATS AUV2)
endif()

make_clapfirst_plugins(
    TARGET_NAME OParametricEQ8
    IMPL_TARGET OParametricEQ8-impl
    OUTPUT_NAME "${OPEQ_NAME}"
    ENTRY_SOURCE src/clap_entry.cpp
    BUNDLE_IDENTIFIER "${OPEQ_ID}"
    BUNDLE_VERSION "${OPEQ_VERSION}"
    COPY_AFTER_BUILD FALSE
    WINDOWS_FOLDER_VST3 TRUE # VST3 3.7 bundle layout; the Steinberg validator rejects single-file .vst3
    PLUGIN_FORMATS ${OPEQ_FORMATS}
    ASSET_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins"
    AUV2_MANUFACTURER_NAME "${OPEQ_VENDOR}"
    AUV2_MANUFACTURER_CODE "Olsh"
    AUV2_SUBTYPE_CODE "Opq8"
    AUV2_INSTRUMENT_TYPE "aufx"
)
foreach(t OParametricEQ8_clap OParametricEQ8_vst3 OParametricEQ8_auv2 OParametricEQ8_all)
    if(TARGET ${t})
        set_target_properties(${t} PROPERTIES FOLDER plugin)
    endif()
endforeach()
if(MSVC)
    set_property(DIRECTORY ${PROJECT_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT opeq_test_host)
endif()

# --- tests ---
option(OPEQ_BUILD_TESTS "Build the tests and register them with ctest" ON)
if(OPEQ_BUILD_TESTS)
    enable_testing()
    add_executable(opeq_sound_test tests/sound_test.cpp tests/check.h)
    target_link_libraries(opeq_sound_test PRIVATE OParametricEQ8-impl)
    add_test(NAME opeq_sound COMMAND opeq_sound_test "${CMAKE_CURRENT_SOURCE_DIR}/tests/original_responses.txt")

    add_executable(opeq_test_host tests/test_host.cpp tests/check.h)
    target_link_libraries(opeq_test_host PRIVATE OParametricEQ8-impl clap)
    if(NOT WIN32)
        target_link_libraries(opeq_test_host PRIVATE ${CMAKE_DL_LIBS})
    endif()
    add_dependencies(opeq_test_host OParametricEQ8_clap)
    if(APPLE)
        set(OPEQ_CLAP_PATH "$<TARGET_BUNDLE_DIR:OParametricEQ8_clap>")
    else()
        set(OPEQ_CLAP_PATH "$<TARGET_FILE:OParametricEQ8_clap>")
    endif()
    add_test(NAME opeq_host COMMAND opeq_test_host "${OPEQ_CLAP_PATH}" WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

    if(WIN32) # works the editor with posted mouse messages
        add_test(NAME opeq_editor COMMAND opeq_test_host "${OPEQ_CLAP_PATH}" --editor WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    endif()

    foreach(t opeq_sound_test opeq_test_host)
        target_include_directories(${t} PRIVATE src)
        opeq_set_warnings(${t})
        if(WIN32)
            target_compile_definitions(${t} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
        endif()
        set_target_properties(${t} PROPERTIES FOLDER tests)
    endforeach()
endif()
