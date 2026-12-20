#pragma once

#include <JuceHeader.h>
#include <vector>

namespace te = tracktion;

/**
    Cuts a whole recording into sections of a few bars and puts them into cells.

    The cut points come from the recording's beats: detected by the beat
    detector when it can, or a fixed grid at a tempo the user sets. Every
    section is a clip on the same source file with its own range, so nothing
    is copied or rendered. A section is stretched from its own measured
    tempo to the song tempo, so a recording that drifts still lands on the
    bar lines.
*/
namespace chopper
{
    struct Section
    {
        double startSeconds = 0.0, endSeconds = 0.0;
        double beats = 0.0;                 ///< How many beats of music the section holds
        double bpm() const                  { return beats * 60.0 / (endSeconds - startSeconds); }
    };

    struct Plan
    {
        juce::File file;
        double lengthSeconds = 0.0;
        double sourceBpm = 120.0;           ///< The recording's overall tempo
        std::vector<double> beatTimes;      ///< Every beat of the recording, in seconds
        int firstBeat = 0;                  ///< Index in beatTimes of the first bar line
        bool beatsDetected = false;         ///< Beats came from analysis rather than a fixed grid
        int barsPerSlice = 4;
        int beatsPerBar = 4;

        /** Lays a fixed beat grid at the tempo over the recording, from startSeconds. */
        void useFixedGrid (double bpm, double startSeconds);

        /** Takes the detected beats; keeps the bar-line shift the user set if any. */
        void useDetectedBeats (const std::vector<double>& beats, double bpm, int downbeat);

        /** Moves the bar lines by whole beats, 0..beatsPerBar-1. */
        void setBarShift (int beats);
        int getBarShift() const             { return barShift; }

        /** The time of the first bar line, if the grid has one. */
        double firstBarSeconds() const;

        /** The sections the recording cuts into, in order. */
        std::vector<Section> sections() const;
        int numSlices() const               { return (int) sections().size(); }

        /** The beats as used for cutting: the detected ones, extended at
            sourceBpm past the last one to the end of the recording. */
        std::vector<double> gridBeats() const;

    private:
        int downbeat = 0;
        int barShift = 0;
    };

    /** Reads the file's length into the plan. Returns false if the file can't be read. */
    bool preparePlan (te::Engine&, Plan&);

    /** Puts the sections, in order, into the cells of one track from left to
        right, one per column, and chains them so they play one after another.
        Adds columns when needed. Returns how many cells were filled. */
    int chopAlongTrack (te::Edit&, const Plan&, int trackIndex);

    /** Puts the sections, in order, into the cells of one column, one per
        track from the top down, so they all play together. Adds tracks when
        needed. Returns how many cells were filled. */
    int chopIntoScene (te::Edit&, const Plan&, int sceneIndex);

    /** Puts one section into a slot, replacing what was there. */
    te::WaveAudioClip::Ptr insertSection (te::ClipSlot&, const Plan&, const Section&, int sliceIndex);

    /** Makes sure the song has at least this many audio tracks, naming and
        colouring any new ones. */
    void ensureTracks (te::Edit&, int numTracks);

    /** Makes sure the song has at least this many scenes, with a slot on every track. */
    void ensureScenes (te::Edit&, int numScenes);
}
