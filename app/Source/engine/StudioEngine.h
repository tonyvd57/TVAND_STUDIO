#pragma once

#include <JuceHeader.h>
#include "LibraryAnalyser.h"
#include "SliceChain.h"
#include "StemExtractor.h"

namespace te = tracktion;

/**
    Owns the Tracktion Engine and the one song (te::Edit) that is open.

    Both the Live grid and the tracks view read and write this Edit, so a
    switch between them is only a change of view. The multitrack timeline
    (phase 3) will be another view of the same Edit.
*/
class StudioEngine
{
public:
    StudioEngine();
    ~StudioEngine();

    te::Engine& getEngine()         { return engine; }
    te::Edit& getEdit()             { return *edit; }
    StemExtractor& getStems()       { return *stemExtractor; }
    Library& getLibrary()           { return library; }
    LibraryAnalyser& getAnalyser()  { return analyser; }

    /** Starts a fresh song: 8 tracks, 8 scenes, 120 BPM, saved under Documents/TVAND Studio. */
    void newSong();

    /** Opens a saved song. Returns false if the file could not be loaded. */
    bool loadSong (const juce::File&);

    bool saveSong();
    bool saveSongAs (const juce::File&);

    juce::File getSongFile() const;
    juce::File getSongsFolder() const;

    static constexpr const char* songExtension = ".tvand";

    /** Called after a new Edit has been created or loaded, so views can rebuild. */
    std::function<void()> onSongChanged;

    static constexpr int defaultNumTracks = 8;
    static constexpr int defaultNumScenes = 8;

private:
    te::Engine engine { "TVAND Studio" };
    std::unique_ptr<te::Edit> edit;
    std::unique_ptr<SliceSequencer> sequencer;   ///< Plays chained sections one after another
    std::unique_ptr<StemExtractor> stemExtractor;

    // Shared by all songs
    Library library { getSongsFolder().getChildFile ("Library") };
    LibraryAnalyser analyser { library };

    void setUpDefaultSong();
    void installEdit (std::unique_ptr<te::Edit>);

    JUCE_DECLARE_NON_COPYABLE (StudioEngine)
};
