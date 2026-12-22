#pragma once

#include <JuceHeader.h>
#include <deque>
#include "BackgroundWork.h"
#include "StemTools.h"

namespace te = tracktion;

/**
    Where stems sit in the grid. The original cell stays where it is, as the
    master, and its stems go in the same column on the rows right below it,
    one row per instrument. Other cells of the master's row share those rows.

    The stems together sound like the master, so only one of the two should be
    heard: the master is muted when its stems arrive, and can be swapped back.
*/
namespace stems
{
    /** Puts the stems of a cell into the grid. Returns the new clips. If the cell
        already had stems, those stay but are muted, so nothing sounds twice. */
    std::vector<te::WaveAudioClip::Ptr> placeStems (te::WaveAudioClip& master, const stemtools::Separation&);

    /** The stems of this cell that are still in the grid. */
    std::vector<te::Clip*> getStemsOf (te::Clip& master);

    /** True if the clip was made by placeStems. */
    bool isStem (te::Clip&);

    /** The cell that this stem was split from, if it is still in the grid. */
    te::Clip* getMasterOf (te::Clip& stem);

    /** The instrument on this stem as the engine named it, or nothing when the
        engine only knows that it is none of the others. */
    juce::String getInstrumentOf (te::Clip& stem);

    /** True if this engine has already made stems of the cell. */
    bool hasStemsFrom (te::Clip& master, stemtools::Engine);

    /** Mutes the master and unmutes its latest stems, or the other way round. */
    void hearMaster (te::Clip& master, bool shouldHearMaster);
}

/** Extracts stems from cells in the background, one cell after another, and
    puts them into the grid. Sends a change message when its status changes.
    Belongs to one song: deleting it stops the work. */
class StemExtractor : public BackgroundWork,
                      private juce::Thread
{
public:
    /** Stem files are written into new folders inside stemsFolder. */
    StemExtractor (te::Edit&, const juce::File& stemsFolder);
    ~StemExtractor() override;

    /** Adds a cell to the queue. Sets the engine up first if that is still needed. */
    void extract (te::WaveAudioClip&, stemtools::Engine);

    /** Stops the current cell and forgets the waiting ones. */
    void cancel() override;

    bool isBusy() const override                    { return ! queue.empty(); }
    bool isWaitingOrRunning (te::EditItemID) const;

    /** True if a cell for this engine is in the queue, so its set-up is under way or done. */
    bool isUsing (stemtools::Engine) const;

    juce::String getStatusText() const override;
    double getProgress() const override             { return progress; }

private:
    JUCE_DECLARE_WEAK_REFERENCEABLE (StemExtractor)

    struct Job
    {
        te::EditItemID clipID;
        stemtools::Engine engine = stemtools::Engine::demucs;
        juce::String name;
        juce::File source;
        double startSeconds = 0.0, lengthSeconds = 0.0;
        bool keepSilent = false;
        juce::File folder;
        stemtools::Separation separation;
    };

    te::Edit& edit;
    const juce::File stemsFolder;
    std::deque<Job> queue;                          ///< The first one is being worked on
    Job current;                                    ///< The thread's own copy
    int generation = 0;                             ///< Goes up whenever running work becomes outdated
    juce::WeakReference<StemExtractor> weakThis;    ///< Made up front, for the thread to copy
    juce::String step;
    double progress = 0.0;

    void startNext();
    void run() override;
    juce::Result doJob();
    void jobFinished (const Job&, const juce::Result&);

    JUCE_DECLARE_NON_COPYABLE (StemExtractor)
};
