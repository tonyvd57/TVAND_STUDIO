#pragma once

#include <JuceHeader.h>
#include "engine/SongChopper.h"

namespace te = tracktion;

/**
    The strip along the bottom of the Live view: load a whole song, see its
    waveform with the slice boundaries, set its tempo and the slice length,
    and chop it into the cells of a scene or down a track.
*/
class SongStrip : public juce::Component,
                  public juce::FileDragAndDropTarget,
                  private juce::ChangeListener
{
public:
    explicit SongStrip (te::Edit&);
    ~SongStrip() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int, int) override;

    void loadSong (const juce::File&);

    static constexpr int preferredHeight = 118;

private:
    te::Edit& edit;
    chopper::Plan plan;
    bool hasSong = false;

    juce::TextButton loadButton { "Load song..." };
    juce::Label nameLabel, infoLabel;
    juce::Label tempoLabel { {}, "Song tempo" };
    juce::Slider tempoSlider;
    juce::Label sliceLabel { {}, "Slice" };
    juce::ComboBox sliceBox;
    juce::TextButton chopSceneButton { "Chop into scene..." };
    juce::TextButton chopTrackButton { "Chop down track..." };
    std::unique_ptr<juce::FileChooser> chooser;

    juce::AudioFormatManager formatManager;
    juce::AudioThumbnailCache thumbnailCache { 4 };
    juce::AudioThumbnail thumbnail { 512, formatManager, thumbnailCache };

    juce::Rectangle<int> waveformArea;

    void chooseFile();
    void replan();
    void updateInfo();
    void showSceneMenu();
    void showTrackMenu();
    void changeListenerCallback (juce::ChangeBroadcaster*) override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SongStrip)
};
