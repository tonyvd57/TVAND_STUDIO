#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <functional>
#include <vector>

/**
    Finds the beats and bar lines of a recording, so a song can be chopped
    at real bar lines instead of at a fixed number of seconds.

    The method is the classic onset-envelope beat tracker (Ellis 2007, the
    same idea as librosa's beat_track): spectral flux gives an onset
    strength curve, its autocorrelation gives the tempo, and dynamic
    programming picks the beat sequence that follows that tempo while
    landing on onsets. The bar line is then the beat phase with the
    strongest onsets, weighted towards the low end where kick and bass
    live. Tempo drift is followed, so each slice is cut at its own beats.

    It runs in C++ inside the app so no Python service is needed for this
    step; the analysis service (later in phase 2) can replace it with
    better section and chord detection.
*/
namespace beats
{
    struct Analysis
    {
        double bpm = 0.0;                   ///< Median tempo over the recording
        std::vector<double> beatTimes;      ///< Every detected beat, in seconds
        int downbeat = 0;                   ///< Index of the first beat that starts a bar (0..beatsPerBar-1)
        int beatsPerBar = 4;

        bool ok() const                     { return bpm > 0.0 && beatTimes.size() >= 2; }
    };

    /** Analyses mono audio. shouldAbort is polled now and then; when it
        returns true the result is empty. */
    Analysis analyse (const float* mono, int numSamples, double sampleRate, int beatsPerBar = 4,
                      const std::function<bool()>& shouldAbort = {});

    /** Reads the file, mixes it to mono and analyses it. */
    Analysis analyseFile (const juce::File&, int beatsPerBar = 4,
                          const std::function<bool()>& shouldAbort = {});
}
