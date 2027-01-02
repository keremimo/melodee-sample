# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2027 Markus Sunela
# For CMake-based IDEs (CLion and others): Melodee's sources with the include
# paths and defines the Makefile build uses, for indexing and navigation. It
# does not replace the Makefile: with MELODEE_HOST the default target runs
# ./build-host.sh; ./build.sh builds for the MPC. Run either once first for
# build/deps.
cmake_minimum_required(VERSION 3.16)
project(Melodee C CXX)

option(MELODEE_HOST "Index the desktop host build (HOST_BUILD); OFF for the MPC's" ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

file(GLOB_RECURSE sources CONFIGURE_DEPENDS
    src/*.cpp src/*.h
    core/src/*.cpp core/src/*.h
    base/src/surface/*.cpp base/src/dsp/*.cpp base/src/drivers/*.cpp base/src/runtime/*.cpp base/src/*.h
    sdk/sample-plugin-sdk/host/src/*.cpp)

# Compiled only for the index, never linked; EXCLUDE_FROM_ALL keeps it out of a plain build.
add_library(melodee-index OBJECT EXCLUDE_FROM_ALL ${sources})

set(JUCE build/deps/JUCE/modules)
target_include_directories(melodee-index PRIVATE
    src base/src core/src ${JUCE} ${JUCE}/juce_audio_processors_headless/format_types/VST3_SDK
    build/deps/clap/include sdk/sample-plugin-sdk/include sdk/sample-plugin-sdk/host/include)
target_include_directories(melodee-index SYSTEM PRIVATE build/deps/quickjs)
target_compile_definitions(melodee-index PRIVATE
    JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 JUCE_STANDALONE_APPLICATION=1 JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0 NDEBUG
    JUCE_PLUGINHOST_VST3=1 JUCE_PLUGINHOST_LV2=1)
# .incbin paths are relative to the checkout (the MPC 3 template's to core/).
target_compile_options(melodee-index PRIVATE -pthread "-Wa,-I${CMAKE_CURRENT_SOURCE_DIR},-I${CMAKE_CURRENT_SOURCE_DIR}/core")
set_source_files_properties(src/melodee/shell/sample_decode.cpp PROPERTIES
    COMPILE_DEFINITIONS "JUCE_USE_MP3AUDIOFORMAT=1;JUCE_USE_WINDOWS_MEDIA_FORMAT=0;JUCE_USE_OPUS=0")

find_package(PkgConfig REQUIRED)
foreach(package freetype2 fontconfig alsa libdrm libsystemd) # one missing: its headers unindexed
    pkg_check_modules(DEP_${package} ${package})
    target_include_directories(melodee-index SYSTEM PRIVATE ${DEP_${package}_INCLUDE_DIRS})
endforeach()
if(MELODEE_HOST)
    target_compile_definitions(melodee-index PRIVATE HOST_BUILD)
    add_custom_target(melodee-host ALL COMMAND ./build-host.sh WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} USES_TERMINAL)
    pkg_check_modules(QT Qt6Widgets)
    pkg_check_modules(GTK gtk+-3.0)
    if(QT_FOUND)
        target_compile_definitions(melodee-index PRIVATE HOST_GUI HOST_SCREEN_QT)
        target_include_directories(melodee-index SYSTEM PRIVATE ${QT_INCLUDE_DIRS})
        target_compile_options(melodee-index PRIVATE -fPIC)
    endif()
    if(GTK_FOUND)
        target_compile_definitions(melodee-index PRIVATE HOST_GUI HOST_SCREEN_GTK)
        target_include_directories(melodee-index SYSTEM PRIVATE ${GTK_INCLUDE_DIRS})
    endif()
endif()
