#pragma once

#include <JuceHeader.h>
#include <map>

namespace te = tracktion;

/**
    Plays chopped sections of a song one after another.

    Every cell loops until it is stopped, like in GarageBand. When the song's
    cells are set to play on instead, a cell that is part of a chain plays
    once and then hands over, exactly on its last beat, to the next cell in
    the chain, usually the cell to its right on the same row. The last cell of
    a chain just stops. The chain is stored on the clips themselves and the
    setting on the song, so both survive saving.
*/
namespace chain
{
    /** Whether chained cells play once and hand over (true) or loop like every
        other cell (false, the default). Can be changed while cells play. */
    void setPlaysOn (te::Edit&, bool);
    bool playsOn (te::Edit&);

    struct Next
    {
        int track = -1, scene = -1;
        bool isValid() const    { return track >= 0 && scene >= 0; }
    };

    /** Marks the clip as a chain member: when the song's cells play on, it
        plays once, then stops or hands over. */
    void setPlaysOnce (te::Clip&, bool);
    bool playsOnce (te::Clip&);

    /** The cell this clip hands over to when it ends. */
    void setNext (te::Clip&, Next);
    Next getNext (te::Clip&);

    /** The clip in the cell this clip hands over to, if there is one. */
    te::Clip* getNextClip (te::Clip&);

    /** True if some clip in the scene hands over to this slot, so launching
        the scene should leave the slot to the chain. */
    bool isFollowerInScene (te::ClipSlot&);
}

/** Watches the playing cells and queues each hand-over a beat ahead, at the
    exact beat the current cell ends, so the join is seamless. */
class SliceSequencer : private juce::Timer
{
public:
    explicit SliceSequencer (te::Edit&);
    ~SliceSequencer() override;

    /** Queues any hand-over that is due. Runs on a timer; tests call it directly. */
    void checkNow();

private:
    te::Edit& edit;
    std::map<te::EditItemID, double> handled;   ///< clip -> end beat of the hand-over already queued

    void timerCallback() override;

    JUCE_DECLARE_NON_COPYABLE (SliceSequencer)
};
