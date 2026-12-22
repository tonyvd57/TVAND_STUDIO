#pragma once

#include <JuceHeader.h>
#include <functional>

/**
    The helper programs: a private copy of Python with Demucs or DeFormer to split
    audio into stems, or with the library's analyser to listen to cells, kept in the app's own folder and set up by the app
    itself. Nothing is installed system-wide, and deleting the folder removes
    it all.

    The functions that do work block, so call them from a background thread.
*/
namespace stemtools
{
    enum class Engine
    {
        demucs,         ///< Drums, bass, vocals and the rest. Runs on any PC.
        deformer,       ///< Up to 12 instruments. Needs an NVIDIA graphics card.
        analyser        ///< Makes no stems: listens to cells for the library. Runs on any PC.
    };

    using ShouldStop = std::function<bool()>;
    using OnProgress = std::function<void (const juce::String& what, double fraction)>;

    /** Where the helpers live: %LOCALAPPDATA%\TVAND Studio\stems on Windows. */
    juce::File getHomeFolder();

    /** True once the set-up of this engine has finished on this PC. */
    bool isReady (Engine);

    /** Downloads and installs everything the engine needs, once. Can be run again
        after a failure or a cancel, and picks up what is already there. The two
        engines are installed next to each other and don't touch each other. */
    juce::Result setUp (Engine, const OnProgress&, const ShouldStop&);

    /** What the analyser heard in a cell. */
    struct Description
    {
        bool done = false;
        juce::String error;             ///< Why it isn't done
        int loopScore = 0;              ///< 1 to 5
        juce::StringArray loopNotes;    ///< What took points off, the worst first
        juce::StringArray instruments;
        juce::String genre;
        juce::StringArray styles;       ///< Finer than the genre: "Deep House"
    };

    /** Listens to cells. cellsFile is the list that analyse.py reads; onDescription
        gets the number of a cell in it with what was heard. */
    juce::Result describe (const juce::File& cellsFile, const std::function<void (int, const Description&)>& onDescription,
                           const OnProgress&, const ShouldStop&);

    struct Stem
    {
        juce::String role;      ///< "drums", "bass", "vocals", "other", or one of DeFormer's (see StemExtractor.cpp)
        juce::File file;
    };

    struct Separation
    {
        Engine engine = Engine::demucs;
        std::vector<Stem> stems;
        juce::String melodicGuess { "Melodic" };    ///< What the "other" stem sounds like

        /** Where the cell's audio sits in the files. A little of what comes
            before and after it is kept too, because the time-stretcher needs
            that to start cleanly. */
        double startSeconds = 0.0, lengthSeconds = 0.0;
    };

    /** Splits part of a WAV file. The wanted part is given in samples; audio
        around it only helps the separation. keepSilent makes Demucs also return
        the stems that turn out to have no sound in them. */
    juce::Result separate (Engine, const juce::File& wav, juce::int64 start, juce::int64 length, bool keepSilent,
                           const juce::File& outputFolder, Separation& result,
                           const OnProgress&, const ShouldStop&);
}
