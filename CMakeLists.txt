cmake_minimum_required(VERSION 3.22)

project(TVAND_STUDIO VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

if(MSVC)
    # Static runtime so the .exe runs without the VC++ redistributable.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# ------------------------------------------------------------------------------
# JUCE and Tracktion Engine.
#
# Tracktion Engine is pinned to a commit on its develop branch, which has the
# clip launcher (scenes, clip slots, launch quantisation) that the Live grid is
# built on. JUCE is fetched separately, at the exact commit that Tracktion's
# own modules/juce submodule points to, because the submodule uses an SSH
# address that fails on a machine without GitHub SSH keys. Tracktion's CMake
# skips its submodule when a juce::juce_core target already exists.
#
# To build from local checkouts instead of downloading, configure with
#   -DFETCHCONTENT_SOURCE_DIR_JUCE=C:/path/to/JUCE
#   -DFETCHCONTENT_SOURCE_DIR_TRACKTION_ENGINE=C:/path/to/tracktion_engine
# ------------------------------------------------------------------------------
include(FetchContent)

set(TE_ADD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(JUCE_ENABLE_MODULE_SOURCE_GROUPS ON CACHE BOOL "" FORCE)

FetchContent_Declare(
    juce
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        f01dd340875e9858201327f703ea0ecea26a1623  # JUCE 9.0.8, as pinned by Tracktion below
    GIT_SUBMODULES ""
    GIT_PROGRESS   ON)

FetchContent_Declare(
    tracktion_engine
    GIT_REPOSITORY https://github.com/Tracktion/tracktion_engine.git
    GIT_TAG        f222a3b23ccf4d3ffd4abe1c5eea9ae5e75b76d2  # develop, 2026-12-20, engine 3.5.0
    GIT_SUBMODULES ""                                        # JUCE comes from the declaration above
    GIT_PROGRESS   ON)

FetchContent_MakeAvailable(juce tracktion_engine)

# One fix to the engine itself, see engine_patch/LoopSeam.h
include(cmake/PatchTracktion.cmake)
tvand_patch_tracktion("${tracktion_engine_SOURCE_DIR}")

add_subdirectory(app)
