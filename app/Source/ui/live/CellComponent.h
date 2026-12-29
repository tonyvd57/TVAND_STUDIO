#pragma once

#include <JuceHeader.h>
#include "engine/CellMerge.h"
#include "engine/Library.h"
#include "engine/StemTools.h"

class LibraryAnalyser;
class StemExtractor;

namespace te = tracktion;

/**
    One cell of the Live grid: a clip slot at track (row) x scene (column).

    Click a filled cell to loop it (or stop it if it is playing), Shift+click
    it to stop the other rows and hear it by itself, click an empty cell to
    load an audio file into it, drag its right edge over its neighbours to
    merge them into a longer loop (or back to split them), drop a file on it, or right-click for
    tempo, loop-length and stem settings and for the library. When the library
    knows the audio in the cell, its score, instruments and genre are shown.
*/
class CellComponent : public juce::Component,
                      public juce::FileDragAndDropTarget,
                      public juce::TooltipClient,
                      private juce::Timer
{
public:
    CellComponent (te::ClipSlot&, StemExtractor&, Library&, LibraryAnalyser&);
    ~CellComponent() override;

    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void fileDragEnter (const juce::StringArray&, int, int) override;
    void fileDragExit (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray& files, int, int) override;

    juce::String getTooltip() override;

    te::ClipSlot& getSlot()     { return slot; }

    /** Called when the user wants to cut this cell up in the song strip. */
    std::function<void (te::WaveAudioClip&)> onChop;

    /** Called while the cell's right edge is dragged, with the number of columns it
        would cover, and with 0 when the drag has ended. */
    std::function<void (int span)> onSpanPreview;

private:
    te::ClipSlot& slot;
    StemExtractor& stemExtractor;
    Library& library;
    LibraryAnalyser& analyser;
    juce::String annotation;            ///< What the library knows about the cell, in short
    int ticksUntilAnnotation = 0;
    bool dragOver = false;
    std::vector<merge::Size> dragSizes;     ///< What the edge can be dragged to. Empty when it isn't being dragged.
    int dragSpan = 0;
    std::unique_ptr<juce::FileChooser> chooser;

    te::WaveAudioClip* getWaveClip();

    void timerCallback() override;
    void showMenu();
    void chooseFile();
    void askForSourceBpm();
    void clearCell();
    bool canResize (te::WaveAudioClip&);
    bool isOnEdge (const juce::MouseEvent&);
    void addMergeItems (juce::PopupMenu&, te::WaveAudioClip&);
    void addStemItems (juce::PopupMenu&, te::WaveAudioClip&);
    void updateAnnotation();
    void addLibraryItems (juce::PopupMenu&);
    void searchLibrary();
    void analyse (bool wholeSong);
    void extractStems (stemtools::Engine, bool wholeRow);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CellComponent)
};
