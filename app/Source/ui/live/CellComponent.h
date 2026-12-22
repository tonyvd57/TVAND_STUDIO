#pragma once

#include <JuceHeader.h>
#include "engine/StemTools.h"

class StemExtractor;

namespace te = tracktion;

/**
    One cell of the Live grid: a clip slot at track (row) x scene (column).

    Click a filled cell to loop it (or stop it if it is playing), Shift+click
    it to stop the other rows and hear it by itself, click an empty cell to
    load an audio file into it, drop a file on it, or right-click for
    tempo, loop-length and stem settings. Phase 2 adds "search the library"
    to the same menu.
*/
class CellComponent : public juce::Component,
                      public juce::FileDragAndDropTarget,
                      private juce::Timer
{
public:
    CellComponent (te::ClipSlot&, StemExtractor&);
    ~CellComponent() override;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;

    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void fileDragEnter (const juce::StringArray&, int, int) override;
    void fileDragExit (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray& files, int, int) override;

    te::ClipSlot& getSlot()     { return slot; }

    /** Called when the user wants to cut this cell up in the song strip. */
    std::function<void (te::WaveAudioClip&)> onChop;

private:
    te::ClipSlot& slot;
    StemExtractor& stemExtractor;
    bool dragOver = false;
    std::unique_ptr<juce::FileChooser> chooser;

    te::WaveAudioClip* getWaveClip();

    void timerCallback() override;
    void showMenu();
    void chooseFile();
    void askForSourceBpm();
    void clearCell();
    void addStemItems (juce::PopupMenu&, te::WaveAudioClip&);
    void extractStems (stemtools::Engine, bool wholeRow);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CellComponent)
};
