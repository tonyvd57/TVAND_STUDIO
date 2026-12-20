#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

/**
    Cuts a whole recording into bar-length slices and puts them into cells.

    Every slice is a clip on the same source file with its own loop range, so
    nothing is copied or rendered. Slices are cut at fixed bar lengths for
    now; when the analysis service arrives (phase 2) the cut points will come
    from detected beats and sections instead.
*/
namespace chopper
{
    struct Plan
    {
        juce::File file;
        double sourceBpm = 120.0;   ///< Tempo the recording was played at
        double totalBeats = 0.0;    ///< Length of the file in beats at sourceBpm
        int barsPerSlice = 4;
        int beatsPerBar = 4;

        int numSlices() const;
        te::BeatRange sliceRange (int index) const;   ///< In source beats
    };

    /** Reads the file and fills in totalBeats. Returns false if the file can't be read. */
    bool preparePlan (te::Engine&, Plan&);

    /** Puts the slices, in order, into the cells of one scene, one per track
        from left to right. Adds tracks when the song has more slices than
        tracks. Returns how many cells were filled. */
    int chopIntoScene (te::Edit&, const Plan&, int sceneIndex);

    /** Puts the slices, in order, into successive scenes of one track. Adds
        scenes when needed. Returns how many cells were filled. */
    int chopDownTrack (te::Edit&, const Plan&, int trackIndex);

    /** Puts one slice into a slot, replacing what was there. */
    te::WaveAudioClip::Ptr insertSlice (te::ClipSlot&, const Plan&, int sliceIndex);

    /** Makes sure the song has at least this many audio tracks, naming and
        colouring any new ones. */
    void ensureTracks (te::Edit&, int numTracks);

    /** Makes sure the song has at least this many scenes, with a slot on every track. */
    void ensureScenes (te::Edit&, int numScenes);
}
