#pragma once

#include <JuceHeader.h>
#include <vector>

namespace te = tracktion;

/**
    Merging neighbouring cells of a row into one longer loop, and splitting them again.

    A song is chopped into single bars; the ones that belong together are then
    merged into loops of up to 4 bars. The merged cell sits in the first column
    and covers the columns of the cells that went into it. It remembers those
    cells, so splitting puts them back exactly as they were.

    Only cells that follow each other in the same recording can be merged,
    because the merged cell plays that recording straight through.
*/
namespace merge
{
    constexpr int maxBars = 4;

    /** How many columns the clip covers, at least 1. Columns that have been filled
        with something else since don't count. */
    int getSpan (te::Clip&);

    /** The clip that sounds in this slot's column: its own, or a merged one to the
        left that covers it. */
    te::Clip* getClipCovering (te::ClipSlot&);

    /** How long the clip would be if it covered this many columns. */
    struct Size
    {
        int span = 1, bars = 1;
    };

    /** Every size the clip can be given, in order, its present one included.
        Smaller ones split cells off its end and larger ones take in the next cells. */
    std::vector<Size> getPossibleSizes (te::WaveAudioClip&);

    /** Gives the clip one of its possible sizes. If a cell that it takes in is
        playing, the merged one takes over at the next launch point. */
    bool setSpan (te::WaveAudioClip&, int span);

    /** The clip that ends where this one begins, if the two can be merged. */
    te::WaveAudioClip* getMergeablePrevious (te::WaveAudioClip&);

    /** Why the clip can't take in the cell after it. Empty if it can. */
    juce::String getReasonNotToGrow (te::WaveAudioClip&);

    /** Lets a clip cover as many columns as another, for a stem of a merged cell. */
    void copySpan (te::Clip& from, te::Clip& to);

    /** For each column that a merged clip covers, where in the clip it ends, 0 to 1. */
    std::vector<double> getPartEnds (te::WaveAudioClip&);

    /** Changes when a clip is merged or split, for views to listen to. */
    extern const juce::Identifier spanId;
}
