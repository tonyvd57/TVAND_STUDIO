#pragma once

#include <JuceHeader.h>
#include "CellComponent.h"

class LibraryAnalyser;
class StemExtractor;
class Library;

namespace te = tracktion;

/**
    The Live grid, laid out like GarageBand's Live Loops: every row is a
    track, every column is a scene (a section of the song), with a
    CellComponent at each crossing. The play button above a column starts
    every cell in that column together; cells along a row belong to one
    track, so only one of them plays at a time and a song is built by moving
    left to right. A merged cell covers the columns of the cells that went into it.

    The grid rebuilds itself when tracks, scenes or slots are added or removed
    in the song, so it always mirrors the Edit.
*/
class GridView : public juce::Component,
                 private juce::ValueTree::Listener,
                 private juce::AsyncUpdater
{
public:
    GridView (te::Edit&, StemExtractor&, Library&, LibraryAnalyser&);
    ~GridView() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    /** The size the grid wants, for the viewport around it. */
    juce::Rectangle<int> getPreferredBounds() const;

    /** Called when the user wants to cut a cell up in the song strip. */
    std::function<void (te::WaveAudioClip&)> onChopCell;

private:
    te::Edit& edit;
    StemExtractor& stemExtractor;
    Library& library;
    LibraryAnalyser& analyser;

    class TrackHeader;
    class SceneButton;

    juce::TextButton stopAllButton { "Stop" };
    juce::TextButton addSceneButton { "+ column" };
    juce::TextButton addTrackButton { "+ track" };
    juce::OwnedArray<TrackHeader> trackHeaders;
    juce::OwnedArray<SceneButton> sceneButtons;
    juce::OwnedArray<CellComponent> cells;

    int numTracks = 0, numScenes = 0;

    bool needsRebuild = false;
    CellComponent* resizing = nullptr;  ///< The cell whose edge is being dragged
    int resizingTo = 1;

    void rebuild();
    void layOutCells();

    void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override;
    void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override;
    void valueTreeChildOrderChanged (juce::ValueTree&, int, int) override;
    void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override;
    void handleAsyncUpdate() override;

    static bool isStructural (const juce::ValueTree&);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GridView)
};
