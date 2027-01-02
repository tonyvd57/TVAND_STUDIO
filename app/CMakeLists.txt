set(TARGET_NAME TVANDStudio)

juce_add_gui_app(${TARGET_NAME}
    PRODUCT_NAME "TVAND Studio"
    COMPANY_NAME "tvand"
    BUNDLE_ID "com.tvand.studio"
    VERSION ${PROJECT_VERSION}
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "Audio recording"
    NEEDS_CURL FALSE
    NEEDS_WEB_BROWSER FALSE)

juce_generate_juce_header(${TARGET_NAME})

set(SourceFiles
    Source/Main.cpp
    Source/MainComponent.h
    Source/MainComponent.cpp
    Source/engine/StudioEngine.h
    Source/engine/StudioEngine.cpp
    Source/engine/Launch.h
    Source/engine/Launch.cpp
    Source/engine/ClipLoader.h
    Source/engine/ClipLoader.cpp
    Source/engine/SongChopper.h
    Source/engine/SongChopper.cpp
    Source/engine/SliceChain.h
    Source/engine/SliceChain.cpp
    Source/engine/CellMerge.h
    Source/engine/CellMerge.cpp
    Source/engine/BeatDetector.h
    Source/engine/BeatDetector.cpp
    Source/engine/BackgroundWork.h
    Source/engine/StemTools.h
    Source/engine/StemTools.cpp
    Source/engine/StemExtractor.h
    Source/engine/StemExtractor.cpp
    Source/engine/Library.h
    Source/engine/Library.cpp
    Source/engine/LibraryAnalyser.h
    Source/engine/LibraryAnalyser.cpp
    Source/ui/Theme.h
    Source/ui/TransportBar.h
    Source/ui/TransportBar.cpp
    Source/ui/live/CellComponent.h
    Source/ui/live/CellComponent.cpp
    Source/ui/live/GridView.h
    Source/ui/live/GridView.cpp
    Source/ui/live/TracksView.h
    Source/ui/live/TracksView.cpp
    Source/ui/live/SongStrip.h
    Source/ui/live/SongStrip.cpp
    Source/ui/live/StemStatusBar.h
    Source/ui/live/StemStatusBar.cpp
    Source/ui/live/LibrarySearch.h
    Source/ui/live/LibrarySearch.cpp)

target_sources(${TARGET_NAME} PRIVATE ${SourceFiles})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} PREFIX Source FILES ${SourceFiles})

target_include_directories(${TARGET_NAME} PRIVATE Source)

# The Python helpers, for stems and for the library, travel inside the .exe
juce_add_binary_data(TVANDStemFiles
    HEADER_NAME StemFiles.h
    NAMESPACE StemFiles
    SOURCES ../stems/stems.py ../stems/deformer_stems.py ../stems/requirements.txt ../stems/requirements_deformer.txt
            ../library/analyse.py ../library/instruments.npz ../library/requirements_library.txt)
target_link_libraries(${TARGET_NAME} PRIVATE TVANDStemFiles)

target_compile_definitions(${TARGET_NAME} PRIVATE
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:${TARGET_NAME},JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:${TARGET_NAME},JUCE_VERSION>"
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_AU=0
    JUCE_PLUGINHOST_LADSPA=0
    JUCE_ASIO=0            # set to 1 after dropping the Steinberg ASIO SDK into app/asio_sdk (see README)
    JUCE_WASAPI=1
    JUCE_DIRECTSOUND=1
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_STRICT_REFCOUNTEDPOINTER=1
    JUCE_USE_CURL=0
    JUCE_WEB_BROWSER=0
    TRACKTION_ENABLE_TIMESTRETCH_SOUNDTOUCH=1)

# Optional ASIO support: JUCE needs Steinberg's ASIO SDK headers, which can't be
# redistributed. Unzip the SDK so that app/asio_sdk/common/iasiodrv.h exists and
# the define above is flipped automatically.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/asio_sdk/common/iasiodrv.h")
    message(STATUS "ASIO SDK found: enabling JUCE_ASIO")
    target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/asio_sdk/common")
    target_compile_definitions(${TARGET_NAME} PRIVATE JUCE_ASIO=1)
endif()

target_link_libraries(${TARGET_NAME} PRIVATE
    tracktion::tracktion_core
    tracktion::tracktion_engine
    tracktion::tracktion_graph
    juce::juce_audio_devices
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_cryptography
    juce::juce_dsp
    juce::juce_gui_extra
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

# Link-time optimisation (juce_recommended_lto_flags) is left out on purpose:
# it adds several GB of memory use to the compile and link of the engine and
# brought MSVC to "compiler is out of heap space" on a modest PC.

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(${TARGET_NAME} PRIVATE "-latomic")
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU")
    target_compile_options(${TARGET_NAME} PRIVATE -Wno-unknown-pragmas)
endif()

# A small console program that checks the beat detector on generated audio.
# Off by default so the Visual Studio build stays as it was.
option(TVAND_BUILD_TESTS "Build the beat detector test program" OFF)

if(TVAND_BUILD_TESTS)
    juce_add_console_app(TVANDBeatTest PRODUCT_NAME "TVAND Beat Test")
    target_sources(TVANDBeatTest PRIVATE
        Tests/BeatDetectorTest.cpp
        Source/engine/BeatDetector.cpp)
    target_include_directories(TVANDBeatTest PRIVATE Source)
    target_compile_definitions(TVANDBeatTest PRIVATE
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
        JUCE_MODAL_LOOPS_PERMITTED=0)
    target_link_libraries(TVANDBeatTest PRIVATE
        juce::juce_audio_formats
        juce::juce_dsp
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

    # Plays a chopped song through the engine offline and checks that the
    # sections hand over to each other on the beat.
    juce_add_console_app(TVANDChainTest PRODUCT_NAME "TVAND Chain Test")
    juce_generate_juce_header(TVANDChainTest)
    target_sources(TVANDChainTest PRIVATE
        Tests/ChainTest.cpp
        Tests/LoopSeamTest.cpp
        Source/engine/SongChopper.cpp
        Source/engine/SliceChain.cpp
        Source/engine/CellMerge.cpp
        Source/engine/StemExtractor.cpp
        Source/engine/StemTools.cpp
        Source/engine/Launch.cpp
        Source/engine/ClipLoader.cpp
        Source/engine/BeatDetector.cpp)
    target_include_directories(TVANDChainTest PRIVATE Source)
    target_compile_definitions(TVANDChainTest PRIVATE
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
        JUCE_MODAL_LOOPS_PERMITTED=1
        JUCE_PLUGINHOST_VST3=0
        TRACKTION_ENABLE_TIMESTRETCH_SOUNDTOUCH=1)
    target_link_libraries(TVANDChainTest PRIVATE
        TVANDStemFiles
        tracktion::tracktion_core
        tracktion::tracktion_engine
        tracktion::tracktion_graph
        juce::juce_audio_devices
        juce::juce_audio_processors
        juce::juce_audio_utils
        juce::juce_cryptography
        juce::juce_dsp
        juce::juce_gui_extra
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

    if(UNIX AND NOT APPLE)
        target_link_libraries(TVANDChainTest PRIVATE atomic)
    endif()

    # Puts stems into the grid and plays them offline. With a Python that has
    # the engines (TVAND_STEMS_PYTHON) it also runs the extraction itself.
    juce_add_console_app(TVANDStemTest PRODUCT_NAME "TVAND Stem Test")
    juce_generate_juce_header(TVANDStemTest)
    target_sources(TVANDStemTest PRIVATE
        Tests/StemTest.cpp
        Source/engine/StemExtractor.cpp
        Source/engine/StemTools.cpp
        Source/engine/SongChopper.cpp
        Source/engine/SliceChain.cpp
        Source/engine/CellMerge.cpp
        Source/engine/Launch.cpp
        Source/engine/ClipLoader.cpp)
    target_include_directories(TVANDStemTest PRIVATE Source)
    target_compile_definitions(TVANDStemTest PRIVATE
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
        JUCE_MODAL_LOOPS_PERMITTED=1
        JUCE_PLUGINHOST_VST3=0
        TRACKTION_ENABLE_TIMESTRETCH_SOUNDTOUCH=1)
    target_link_libraries(TVANDStemTest PRIVATE
        TVANDStemFiles
        tracktion::tracktion_core
        tracktion::tracktion_engine
        tracktion::tracktion_graph
        juce::juce_audio_devices
        juce::juce_audio_processors
        juce::juce_audio_utils
        juce::juce_cryptography
        juce::juce_dsp
        juce::juce_gui_extra
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

    if(UNIX AND NOT APPLE)
        target_link_libraries(TVANDStemTest PRIVATE atomic)
    endif()

    # Files cells in a library and loads them back. With a Python that has the
    # analyser's packages (TVAND_STEMS_PYTHON) it also runs the analysis itself.
    juce_add_console_app(TVANDLibraryTest PRODUCT_NAME "TVAND Library Test")
    juce_generate_juce_header(TVANDLibraryTest)
    target_sources(TVANDLibraryTest PRIVATE
        Tests/LibraryTest.cpp
        Source/engine/Library.cpp
        Source/engine/LibraryAnalyser.cpp
        Source/engine/StemExtractor.cpp
        Source/engine/StemTools.cpp
        Source/engine/SongChopper.cpp
        Source/engine/SliceChain.cpp
        Source/engine/CellMerge.cpp
        Source/engine/Launch.cpp
        Source/engine/ClipLoader.cpp)
    target_include_directories(TVANDLibraryTest PRIVATE Source)
    target_compile_definitions(TVANDLibraryTest PRIVATE
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
        JUCE_MODAL_LOOPS_PERMITTED=1
        JUCE_PLUGINHOST_VST3=0
        TRACKTION_ENABLE_TIMESTRETCH_SOUNDTOUCH=1)
    target_link_libraries(TVANDLibraryTest PRIVATE
        TVANDStemFiles
        tracktion::tracktion_core
        tracktion::tracktion_engine
        tracktion::tracktion_graph
        juce::juce_audio_devices
        juce::juce_audio_processors
        juce::juce_audio_utils
        juce::juce_cryptography
        juce::juce_dsp
        juce::juce_gui_extra
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

    if(UNIX AND NOT APPLE)
        target_link_libraries(TVANDLibraryTest PRIVATE atomic)
    endif()
endif()
