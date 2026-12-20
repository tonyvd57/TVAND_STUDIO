#pragma once

#include <JuceHeader.h>
#include <map>

namespace te = tracktion;

/**
    Plays chopped sections of a song one after another.

    A cell normally loops until it is stopped. A cell that is part of a
    chain instead plays once and then hands over, exactly on its last beat,
    to the next cell in the chain, usually the cell to its right on the same
    row. The last cell of a chain just stops. The chain is stored on the
    clips themselves, so it survives saving the song.
*/
namespace chain
{
    struct Next
    {
        int track = -1, scene = -1;
        bool isValid() const    { return track >= 0 && scene >= 0; }
    };

    /** Marks the clip as a chain member: play once, then stop or move on. */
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
    std::map<te::EditItemID, double> handled;   ///< clip -> start beat of the play already queued

    void timerCallback() override;

    JUCE_DECLARE_NON_COPYABLE (SliceSequencer)
};
