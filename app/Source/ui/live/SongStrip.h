#pragma once

#include <JuceHeader.h>
#include "engine/SongChopper.h"
#include "engine/BeatDetector.h"

namespace te = tracktion;

/**
    The strip along the bottom of the Live view: load a whole song, see its
    waveform with the detected beats and the section boundaries, adjust the
    tempo, the bar lines and the section length, and chop it into the cells
    of a row (sections one after another) or a column (parts together).

    Beat detection runs on a background thread when a song is loaded; until
    it finishes the strip shows a fixed grid at the guessed tempo.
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

    /** Loads a cell that plays (nearly) its whole file, a stem for example. Its tempo is
        known, so its bar lines come from that and not from beat detection. */
    void loadCell (te::WaveAudioClip&);

    static constexpr int preferredHeight = 118;

private:
    te::Edit& edit;
    chopper::Plan plan;
    bool hasSong = false;
    bool analysing = false;

    juce::TextButton loadButton { "Load song..." };
    juce::Label nameLabel, infoLabel;
    juce::Label tempoLabel { {}, "Tempo" };
    juce::Slider tempoSlider;
    juce::Label shiftLabel { {}, "Bar start" };
    juce::Slider shiftSlider;
    juce::Label sliceLabel { {}, "Section" };
    juce::ComboBox sliceBox;
    juce::TextButton chopRowButton { "Chop along row..." };
    juce::TextButton chopColumnButton { "Chop into column..." };
    std::unique_ptr<juce::FileChooser> chooser;

    juce::AudioFormatManager formatManager;
    juce::AudioThumbnailCache thumbnailCache { 4 };
    juce::AudioThumbnail thumbnail { 512, formatManager, thumbnailCache };

    juce::Rectangle<int> waveformArea;

    class Analyser;
    std::unique_ptr<Analyser> analyser;

    void chooseFile();
    bool openFile (const juce::File&, double bpm);
    void startAnalysis();
    void analysisFinished (const juce::File&, const beats::Analysis&);
    void updateInfo();
    void showRowMenu();
    void showColumnMenu();
    void changeListenerCallback (juce::ChangeBroadcaster*) override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SongStrip)
};
