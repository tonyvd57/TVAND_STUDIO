#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

/**
    Puts audio files into cells.

    Phase 1 has no fragment library yet, so a cell is filled from a file on
    disk. The file's tempo comes from its loop metadata when it has any
    (ACID / Apple Loops), otherwise it is guessed from the length, and it can
    be corrected by hand. The clip is then time-stretched to the song tempo.
*/
namespace cliploader
{
    /** True for a file the engine can read as audio. */
    bool isAudioFile (const juce::File&);

    /** Loads the file into the slot, replacing whatever was there.
        Returns nullptr if the file couldn't be read. */
    te::WaveAudioClip::Ptr loadFileIntoSlot (te::ClipSlot&, const juce::File&);

    /** Guesses the tempo of a file from its length. A file that fits 1, 2, 4,
        8 or 16 bars within 25% of the song tempo is taken as a loop at that
        tempo; anything else is taken as a recording at the song tempo. */
    double guessBpmFromLength (double lengthInSeconds, double songBpm);

    /** Sets the tempo the file was recorded at, and re-fits the clip to the song. */
    void setSourceBpm (te::WaveAudioClip&, double bpm);

    /** The tempo the clip's source is taken to be at. */
    double getSourceBpm (te::WaveAudioClip&);

    /** Sets how many bars of the source the cell loops. */
    void setLoopBars (te::WaveAudioClip&, int bars);

    int getLoopBars (te::WaveAudioClip&);
}
