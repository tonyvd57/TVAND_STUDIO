# Adds engine_patch/LoopSeam.h to the downloaded Tracktion Engine, so that cells
# loop without a click. The engine has no setting or hook for this.
#
# It runs on every configure and changes nothing the second time. Each edit
# replaces one line that must be there exactly once, so after moving to another
# version of the engine this either still fits or stops with a message.

function(tvand_patch_tracktion engine_dir)
    set(file "${engine_dir}/modules/tracktion_engine/playback/graph/tracktion_WaveNode.cpp")
    set(marker "// Patched by TVAND Studio (cmake/PatchTracktion.cmake)")
    file(READ "${file}" text)
    string(FIND "${text}" "${marker}" at)

    if(NOT at EQUAL -1)
        return()
    endif()

    macro(replace_line old new)
        string(FIND "${text}" "${old}" first)
        string(FIND "${text}" "${old}" last REVERSE)

        if(first EQUAL -1 OR NOT first EQUAL last)
            message(FATAL_ERROR "The loop fix doesn't fit this version of Tracktion Engine. "
                                "Expected this line once in ${file}:\n${old}")
        endif()

        string(REPLACE "${old}" "${new}" text "${text}")
    endmacro()

    replace_line("class BeatRangeReader final : public AudioReader"
                 "${marker}\n#include \"${CMAKE_CURRENT_SOURCE_DIR}/engine_patch/LoopSeam.h\"\n\nclass BeatRangeReader final : public AudioReader")

    replace_line("        return readLoopedBeatRange (beatRangeToRead, destBuffer, editDuration, isContiguous, playbackSpeedRatio);"
                 "        return loopSeam.read (*source, beatRangeToRead, loopRange, destBuffer,
                              [&] (BeatRange part, choc::buffer::ChannelArrayView<float>& dest, double proportion)
                              {
                                  return readLoopedBeatRange (part, dest, editDuration * proportion, isContiguous, playbackSpeedRatio);
                              });")

    replace_line("    tempo::Sequence::Position sourceSequencePosition;"
                 "    tempo::Sequence::Position sourceSequencePosition;\n    LoopSeam loopSeam { *source };")

    replace_line("        loopReader = std::move (audioFileCacheReader);"
                 "        loopReader = std::move (audioFileCacheReader);

        if (syncTempo == SyncTempo::yes && fileTempoSequence && ! loopSectionBeats.isEmpty())
        {
            const TimeRange loop (fileTempoSequence->toTime (loopSectionBeats.getStart()), fileTempoSequence->toTime (loopSectionBeats.getEnd()));
            const auto loopSamples = toSamples (loop, loopReader->getSampleRate());
            loopReader = std::make_unique<PastEndOfFileReader> (std::move (loopReader), audioFile.getLengthInSamples(), loopSamples);
        }")

    file(WRITE "${file}" "${text}")
    message(STATUS "Tracktion Engine: added the loop fix")
endfunction()
