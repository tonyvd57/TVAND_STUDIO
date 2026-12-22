#pragma once

#include <JuceHeader.h>
#include "BackgroundWork.h"
#include "Library.h"
#include "StemTools.h"

/**
    Listens to cells in the background and files them in the library: how good a
    loop each one is, which instruments play in it, and its genre.

    It works on audio files and not on the song, so it carries on when another
    song is opened.
*/
class LibraryAnalyser : public BackgroundWork,
                        private juce::Thread
{
public:
    explicit LibraryAnalyser (Library&);
    ~LibraryAnalyser() override;

    /** Adds a cell to the queue. Sets the analyser up first if that is still needed. */
    void analyse (te::WaveAudioClip&);

    bool isWaitingOrRunning (const Library::Part&) const;

    /** True if the set-up has been done, or is under way. */
    bool isSetUp() const;

    void cancel() override;
    bool isBusy() const override                { return ! queue.empty() || ! running.empty(); }
    juce::String getStatusText() const override;
    double getProgress() const override         { return progress; }

    /** Recordings longer than this get a note, but no copy of their audio. */
    static constexpr double longestCopySeconds = 60.0;

private:
    JUCE_DECLARE_WEAK_REFERENCEABLE (LibraryAnalyser)

    struct Job
    {
        Library::Entry entry;                   ///< Filled in as far as the song knows it
        Library::Part genreFrom;                ///< For a stem: its master, which says more about the genre
        juce::StringArray instruments;          ///< For a stem: what the stem engine called it
        juce::StringArray without;              ///< What a stem can't be
    };

    Library& library;
    std::vector<Job> queue;                     ///< Added while the thread is busy
    std::vector<Job> running;                   ///< What the thread works on; it only reads this
    int numDone = 0, numFailed = 0;
    juce::String firstError;
    int generation = 0;                         ///< Goes up whenever running work becomes outdated
    juce::WeakReference<LibraryAnalyser> weakThis;  ///< Made up front, for the thread to copy
    juce::String step { "Starting the analysis" };
    double progress = 0.0;

    void startNext();
    void run() override;
    juce::Result doJobs (const juce::File& folder, int startedAs);
    void cellFinished (size_t index, const stemtools::Description&, const juce::File& audioCopy);
    void allFinished (const juce::Result&);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LibraryAnalyser)
};
