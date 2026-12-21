#pragma once

#include <JuceHeader.h>
#include <functional>

/**
    The helper programs that split audio into stems: a private copy of Python
    with Demucs, kept in the app's own folder and set up by the app itself.
    Nothing is installed system-wide, and deleting the folder removes it all.

    The functions that do work block, so call them from a background thread.
*/
namespace stemtools
{
    using ShouldStop = std::function<bool()>;
    using OnProgress = std::function<void (const juce::String& what, double fraction)>;

    /** Where the helpers live: %LOCALAPPDATA%\TVAND Studio\stems on Windows. */
    juce::File getHomeFolder();

    /** True once the set-up has finished on this PC. */
    bool isReady();

    /** Downloads and installs everything (once, about 350 MB). Can be run again
        after a failure or a cancel, and picks up what is already there. */
    juce::Result setUp (const OnProgress&, const ShouldStop&);

    struct Stem
    {
        juce::String role;      ///< "drums", "bass", "vocals" or "other"
        juce::File file;
    };

    struct Separation
    {
        std::vector<Stem> stems;
        juce::String melodicGuess { "Melodic" };    ///< What the "other" stem sounds like

        /** Where the cell's audio sits in the files. A little of what comes
            before and after it is kept too, because the time-stretcher needs
            that to start cleanly. */
        double startSeconds = 0.0, lengthSeconds = 0.0;
    };

    /** Splits part of a WAV file. The wanted part is given in samples; audio
        around it only helps the separation. keepSilent also returns the
        stems that turn out to have no sound in them. */
    juce::Result separate (const juce::File& wav, juce::int64 start, juce::int64 length, bool keepSilent,
                           const juce::File& outputFolder, Separation& result,
                           const OnProgress&, const ShouldStop&);
}
