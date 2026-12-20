#pragma once

#include <JuceHeader.h>
#include "CellComponent.h"

namespace te = tracktion;

/**
    The Live grid: tracks as columns, scenes as rows, a CellComponent at each
    crossing. Scene buttons down the left launch a whole row.

    The grid rebuilds itself when tracks, scenes or slots are added or removed
    in the song, so it always mirrors the Edit.
*/
class GridView : public juce::Component,
                 private juce::ValueTree::Listener,
                 private juce::AsyncUpdater
{
public:
    explicit GridView (te::Edit&);
    ~GridView() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    /** The size the grid wants, for the viewport around it. */
    juce::Rectangle<int> getPreferredBounds() const;

private:
    te::Edit& edit;

    class TrackHeader;
    class SceneButton;

    juce::TextButton stopAllButton { "Stop" };
    juce::TextButton addSceneButton { "+ scene" };
    juce::TextButton addTrackButton { "+ track" };
    juce::OwnedArray<TrackHeader> trackHeaders;
    juce::OwnedArray<SceneButton> sceneButtons;
    juce::OwnedArray<CellComponent> cells;

    int numTracks = 0, numScenes = 0;

    void rebuild();

    void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override;
    void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override;
    void valueTreeChildOrderChanged (juce::ValueTree&, int, int) override;
    void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override;
    void handleAsyncUpdate() override;

    static bool isStructural (const juce::ValueTree&);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GridView)
};
