#pragma once

#include <JuceHeader.h>

namespace te = tracktion;
class StudioEngine;

/**
    The bar along the top: song file buttons, play/stop, position, tempo,
    launch quantisation, metronome, whether cells loop, the Grid/Tracks switch and audio settings.
*/
class TransportBar : public juce::Component,
                     private juce::ChangeListener,
                     private juce::Timer
{
public:
    enum class View { grid, tracks };

    explicit TransportBar (StudioEngine&);
    ~TransportBar() override;

    void resized() override;
    void paint (juce::Graphics&) override;

    /** Called when the user picks the other view. */
    std::function<void (View)> onViewChanged;

    void setView (View);
    View getView() const        { return view; }

    void togglePlay();

private:
    StudioEngine& studio;
    View view = View::grid;

    juce::TextButton newButton { "New" }, openButton { "Open" }, saveButton { "Save" };
    juce::TextButton playButton { "Play" }, stopClipsButton { "Stop cells" };
    juce::Label positionLabel, songLabel;
    juce::Slider tempoSlider;
    juce::Label tempoLabel { {}, "BPM" };
    juce::ComboBox quantiseBox;
    juce::ToggleButton metronomeButton { "Click" };
    juce::ToggleButton loopCellsButton { "Loop cells" };
    juce::TextButton gridButton { "Grid" }, tracksButton { "Tracks" };
    juce::TextButton audioButton { "Audio..." };
    std::unique_ptr<juce::FileChooser> chooser;

    te::Edit& getEdit();

    void songChanged();
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;

    void newSong();
    void openSong();
    void saveSong();
    void showAudioSettings();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TransportBar)
};
