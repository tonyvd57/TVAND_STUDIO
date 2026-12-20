#include "SongStrip.h"
#include "engine/ClipLoader.h"
#include "ui/Theme.h"

SongStrip::SongStrip (te::Edit& e)
    : edit (e)
{
    formatManager.registerBasicFormats();
    thumbnail.addChangeListener (this);

    for (auto* c : std::initializer_list<juce::Component*> { &loadButton, &nameLabel, &infoLabel, &tempoLabel, &tempoSlider,
                                                            &sliceLabel, &sliceBox, &chopSceneButton, &chopTrackButton })
        addAndMakeVisible (c);

    loadButton.onClick = [this] { chooseFile(); };

    nameLabel.setFont (juce::FontOptions (13.0f, juce::Font::bold));
    nameLabel.setColour (juce::Label::textColourId, theme::text);
    infoLabel.setFont (juce::FontOptions (11.5f));
    infoLabel.setColour (juce::Label::textColourId, theme::textDim);

    tempoLabel.setColour (juce::Label::textColourId, theme::textDim);
    tempoLabel.setFont (juce::FontOptions (11.5f));
    tempoSlider.setSliderStyle (juce::Slider::IncDecButtons);
    tempoSlider.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 56, 22);
    tempoSlider.setRange (40.0, 240.0, 0.1);
    tempoSlider.setNumDecimalPlacesToDisplay (1);
    tempoSlider.onValueChange = [this] { plan.sourceBpm = tempoSlider.getValue(); replan(); };

    sliceLabel.setColour (juce::Label::textColourId, theme::textDim);
    sliceLabel.setFont (juce::FontOptions (11.5f));

    for (int bars : { 1, 2, 4, 8, 16 })
        sliceBox.addItem (juce::String (bars) + (bars == 1 ? " bar" : " bars"), bars);

    sliceBox.setSelectedId (4, juce::dontSendNotification);
    sliceBox.onChange = [this] { plan.barsPerSlice = sliceBox.getSelectedId(); replan(); };

    chopSceneButton.onClick = [this] { showSceneMenu(); };
    chopTrackButton.onClick = [this] { showTrackMenu(); };

    updateInfo();
}

SongStrip::~SongStrip()
{
    thumbnail.removeChangeListener (this);
}

void SongStrip::changeListenerCallback (juce::ChangeBroadcaster*)
{
    repaint();
}

void SongStrip::chooseFile()
{
    chooser = std::make_unique<juce::FileChooser> ("Load a song to chop into cells",
                                                   juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                   "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
    auto safeThis = juce::Component::SafePointer<SongStrip> (this);

    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safeThis] (const juce::FileChooser& fc)
                          {
                              if (safeThis != nullptr && fc.getResult().existsAsFile())
                                  safeThis->loadSong (fc.getResult());
                          });
}

void SongStrip::loadSong (const juce::File& file)
{
    if (! cliploader::isAudioFile (file))
        return;

    const te::AudioFile audioFile (edit.engine, file);
    const auto info = audioFile.getInfo();

    if (! info.wasParsedOk || info.sampleRate <= 0.0 || info.lengthInSamples <= 0)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Couldn't load file",
                                                file.getFileName() + " could not be read as audio.");
        return;
    }

    double songBpm = 120.0;

    if (auto tempo = edit.tempoSequence.getTempo (0))
        songBpm = tempo->getBpm();

    double bpm = info.loopInfo.getBpm (info);

    if (bpm <= 0.0 || bpm > songBpm * 2.0 || bpm < songBpm * 0.5)
        bpm = cliploader::guessBpmFromLength (info.getLengthInSeconds(), songBpm);

    plan.file = file;
    plan.sourceBpm = bpm;
    hasSong = chopper::preparePlan (edit.engine, plan);

    tempoSlider.setValue (bpm, juce::dontSendNotification);
    thumbnail.setSource (new juce::FileInputSource (file));
    nameLabel.setText (file.getFileNameWithoutExtension(), juce::dontSendNotification);

    updateInfo();
    repaint();
}

void SongStrip::replan()
{
    if (hasSong)
        hasSong = chopper::preparePlan (edit.engine, plan);

    updateInfo();
    repaint();
}

void SongStrip::updateInfo()
{
    const bool enabled = hasSong && plan.numSlices() > 0;
    chopSceneButton.setEnabled (enabled);
    chopTrackButton.setEnabled (enabled);
    tempoSlider.setEnabled (hasSong);
    sliceBox.setEnabled (hasSong);

    if (! hasSong)
    {
        nameLabel.setText ("No song loaded", juce::dontSendNotification);
        infoLabel.setText ("Load a whole recording here, or drop one on the strip, and chop it into cells.",
                           juce::dontSendNotification);
        return;
    }

    const double bars = plan.totalBeats / plan.beatsPerBar;
    infoLabel.setText (juce::String (bars, 1) + " bars at " + juce::String (plan.sourceBpm, 1) + " bpm, "
                           + juce::String (plan.numSlices()) + " slices of " + juce::String (plan.barsPerSlice)
                           + (plan.barsPerSlice == 1 ? " bar" : " bars"),
                       juce::dontSendNotification);
}

void SongStrip::showSceneMenu()
{
    juce::PopupMenu m;
    auto safeThis = juce::Component::SafePointer<SongStrip> (this);
    auto scenes = edit.getSceneList().getScenes();

    for (int i = 0; i < scenes.size(); ++i)
    {
        auto name = scenes[i]->name.get().isNotEmpty() ? scenes[i]->name.get() : "Scene " + juce::String (i + 1);
        m.addItem (name, [safeThis, i] { if (safeThis) chopper::chopIntoScene (safeThis->edit, safeThis->plan, i); });
    }

    m.addSeparator();
    m.addItem ("New scene", [safeThis, n = scenes.size()]
    {
        if (safeThis)
            chopper::chopIntoScene (safeThis->edit, safeThis->plan, n);
    });

    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&chopSceneButton));
}

void SongStrip::showTrackMenu()
{
    juce::PopupMenu m;
    auto safeThis = juce::Component::SafePointer<SongStrip> (this);
    auto tracks = te::getAudioTracks (edit);

    for (int i = 0; i < tracks.size(); ++i)
        m.addItem (tracks[i]->getName(), [safeThis, i] { if (safeThis) chopper::chopDownTrack (safeThis->edit, safeThis->plan, i); });

    m.addSeparator();
    m.addItem ("New track", [safeThis, n = tracks.size()]
    {
        if (safeThis)
            chopper::chopDownTrack (safeThis->edit, safeThis->plan, n);
    });

    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&chopTrackButton));
}

bool SongStrip::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (auto& f : files)
        if (cliploader::isAudioFile (juce::File (f)))
            return true;

    return false;
}

void SongStrip::filesDropped (const juce::StringArray& files, int, int)
{
    for (auto& f : files)
        if (cliploader::isAudioFile (juce::File (f)))
            return loadSong (juce::File (f));
}

void SongStrip::resized()
{
    auto r = getLocalBounds().reduced (8, 6);
    auto top = r.removeFromTop (26);

    loadButton.setBounds (top.removeFromLeft (100));
    top.removeFromLeft (10);
    chopTrackButton.setBounds (top.removeFromRight (130));
    top.removeFromRight (6);
    chopSceneButton.setBounds (top.removeFromRight (130));
    top.removeFromRight (12);
    sliceBox.setBounds (top.removeFromRight (84));
    sliceLabel.setBounds (top.removeFromRight (36));
    top.removeFromRight (8);
    tempoSlider.setBounds (top.removeFromRight (120));
    tempoLabel.setBounds (top.removeFromRight (74));
    top.removeFromRight (8);

    nameLabel.setBounds (top.removeFromLeft (juce::jmin (180, top.getWidth() / 2)));
    infoLabel.setBounds (top);

    r.removeFromTop (6);
    waveformArea = r;
}

void SongStrip::paint (juce::Graphics& g)
{
    g.fillAll (theme::panel);
    g.setColour (theme::outline);
    g.fillRect (getLocalBounds().removeFromTop (1));

    auto wave = waveformArea.toFloat();
    g.setColour (theme::outline);
    g.fillRoundedRectangle (wave, 4.0f);

    if (! hasSong || thumbnail.getTotalLength() <= 0.0)
        return;

    g.setColour (theme::accent.withAlpha (0.85f));
    thumbnail.drawChannels (g, waveformArea.reduced (2), 0.0, thumbnail.getTotalLength(), 0.9f);

    // Slice boundaries
    const int n = plan.numSlices();
    const double secondsPerSlice = plan.barsPerSlice * plan.beatsPerBar * 60.0 / plan.sourceBpm;
    const double total = thumbnail.getTotalLength();

    g.setFont (10.0f);

    for (int i = 1; i < n; ++i)
    {
        const float x = wave.getX() + (float) (i * secondsPerSlice / total) * wave.getWidth();
        g.setColour (juce::Colours::white.withAlpha (0.5f));
        g.drawVerticalLine (juce::roundToInt (x), wave.getY(), wave.getBottom());
    }

    for (int i = 0; i < n; ++i)
    {
        const float x = wave.getX() + (float) (i * secondsPerSlice / total) * wave.getWidth();
        g.setColour (theme::text);
        g.drawText (juce::String (i + 1), juce::Rectangle<float> (x + 3.0f, wave.getY() + 2.0f, 24.0f, 12.0f),
                    juce::Justification::topLeft);
    }
}
