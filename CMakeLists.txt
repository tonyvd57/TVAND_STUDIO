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
    add_compile_options(/MP)
endif()

# ------------------------------------------------------------------------------
# Tracktion Engine (brings JUCE with it as a submodule).
#
# Pinned to a commit on the develop branch, which has the clip launcher
# (scenes, clip slots, launch quantisation) that the Live grid is built on.
# To build from a local checkout instead of downloading, configure with
#   -DFETCHCONTENT_SOURCE_DIR_TRACKTION_ENGINE=C:/path/to/tracktion_engine
# ------------------------------------------------------------------------------
include(FetchContent)

set(TE_ADD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(JUCE_ENABLE_MODULE_SOURCE_GROUPS ON CACHE BOOL "" FORCE)

FetchContent_Declare(
    tracktion_engine
    GIT_REPOSITORY https://github.com/Tracktion/tracktion_engine.git
    GIT_TAG        f222a3b23ccf4d3ffd4abe1c5eea9ae5e75b76d2  # develop, 2026-12-20, engine 3.5.0 / JUCE 9.0.8
    GIT_SUBMODULES_RECURSE ON
    GIT_PROGRESS   ON)

FetchContent_MakeAvailable(tracktion_engine)

add_subdirectory(app)
