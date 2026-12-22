#include "SongStrip.h"
#include "engine/ClipLoader.h"
#include "ui/Theme.h"

//==============================================================================
/** Runs the beat detector on a file without holding up the window. */
class SongStrip::Analyser : private juce::Thread
{
public:
    Analyser (SongStrip& owner, const juce::File& f)
        : juce::Thread ("Beat detection"), strip (owner), file (f)
    {
        startThread (juce::Thread::Priority::normal);
    }

    ~Analyser() override
    {
        stopThread (4000);
    }

private:
    SongStrip& strip;
    juce::File file;

    void run() override
    {
        auto result = beats::analyseFile (file, 4, [this] { return threadShouldExit(); });

        if (threadShouldExit())
            return;

        auto safeStrip = juce::Component::SafePointer<SongStrip> (&strip);
        auto f = file;

        juce::MessageManager::callAsync ([safeStrip, f, result]
        {
            if (safeStrip != nullptr)
                safeStrip->analysisFinished (f, result);
        });
    }
};

//==============================================================================
SongStrip::SongStrip (te::Edit& e)
    : edit (e)
{
    formatManager.registerBasicFormats();
    thumbnail.addChangeListener (this);

    for (auto* c : std::initializer_list<juce::Component*> { &loadButton, &nameLabel, &infoLabel, &tempoLabel, &tempoSlider,
                                                            &shiftLabel, &shiftSlider, &sliceLabel, &sliceBox,
                                                            &chopRowButton, &chopColumnButton })
        addAndMakeVisible (c);

    loadButton.onClick = [this] { chooseFile(); };

    nameLabel.setFont (juce::FontOptions (13.0f, juce::Font::bold));
    nameLabel.setColour (juce::Label::textColourId, theme::text);
    infoLabel.setFont (juce::FontOptions (11.5f));
    infoLabel.setColour (juce::Label::textColourId, theme::textDim);

    for (auto* l : { &tempoLabel, &shiftLabel, &sliceLabel })
    {
        l->setColour (juce::Label::textColourId, theme::textDim);
        l->setFont (juce::FontOptions (11.5f));
    }

    tempoSlider.setSliderStyle (juce::Slider::IncDecButtons);
    tempoSlider.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 56, 22);
    tempoSlider.setRange (40.0, 240.0, 0.1);
    tempoSlider.setNumDecimalPlacesToDisplay (1);
    tempoSlider.setTooltip ("The recording's tempo. Change it to lay a fixed grid at that tempo instead of the detected beats.");
    tempoSlider.onValueChange = [this]
    {
        plan.useFixedGrid (tempoSlider.getValue(), plan.firstBarSeconds());
        shiftSlider.setValue (0, juce::dontSendNotification);
        updateInfo();
        repaint();
    };

    shiftSlider.setSliderStyle (juce::Slider::IncDecButtons);
    shiftSlider.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 30, 22);
    shiftSlider.setRange (0, 3, 1);
    shiftSlider.setTooltip ("Moves the bar lines by whole beats when the detector picked the wrong beat as the start of the bar");
    shiftSlider.onValueChange = [this]
    {
        plan.setBarShift ((int) shiftSlider.getValue());
        updateInfo();
        repaint();
    };

    for (int bars : { 1, 2, 3, 4, 8, 16 })
        sliceBox.addItem (juce::String (bars) + (bars == 1 ? " bar" : " bars"), bars);

    // Single bars, to be merged into longer loops in the grid
    sliceBox.setSelectedId (1, juce::dontSendNotification);
    sliceBox.onChange = [this] { plan.barsPerSlice = sliceBox.getSelectedId(); updateInfo(); repaint(); };

    chopRowButton.setTooltip ("Put the sections into one track's cells, left to right, so they play one after another");
    chopRowButton.onClick = [this] { showRowMenu(); };
    chopColumnButton.setTooltip ("Put the sections into one column, one per track, so they all play together");
    chopColumnButton.onClick = [this] { showColumnMenu(); };

    updateInfo();
}

SongStrip::~SongStrip()
{
    analyser.reset();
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

    if (openFile (file, bpm))
        startAnalysis();

    updateInfo();
    repaint();
}

void SongStrip::loadCell (te::WaveAudioClip& clip)
{
    if (openFile (clip.getSourceFileReference().getFile(), cliploader::getSourceBpm (clip)))
    {
        const double bpm = cliploader::getSourceBpm (clip);
        plan.useFixedGrid (bpm, clip.getLoopRangeBeats().getStart().inBeats() * 60.0 / juce::jmax (1.0, bpm));

        // A cell is only a few bars long, so start with short sections
        sliceBox.setSelectedId (1, juce::dontSendNotification);
        plan.barsPerSlice = 1;
        nameLabel.setText (clip.getName(), juce::dontSendNotification);
    }

    updateInfo();
    repaint();
}

/** Shows the file with a fixed grid at the tempo. */
bool SongStrip::openFile (const juce::File& file, double bpm)
{
    analyser.reset();
    analysing = false;
    plan = chopper::Plan();
    plan.file = file;
    plan.barsPerSlice = sliceBox.getSelectedId();
    hasSong = chopper::preparePlan (edit.engine, plan);

    if (hasSong)
        plan.useFixedGrid (bpm, 0.0);

    tempoSlider.setValue (bpm, juce::dontSendNotification);
    shiftSlider.setValue (0, juce::dontSendNotification);
    thumbnail.setSource (new juce::FileInputSource (file));
    nameLabel.setText (file.getFileNameWithoutExtension(), juce::dontSendNotification);

    return hasSong;
}

void SongStrip::startAnalysis()
{
    analysing = true;
    analyser = std::make_unique<Analyser> (*this, plan.file);
}

void SongStrip::analysisFinished (const juce::File& file, const beats::Analysis& result)
{
    if (file != plan.file)
        return;   // a different song was loaded meanwhile

    analysing = false;

    if (result.ok())
    {
        plan.useDetectedBeats (result.beatTimes, result.bpm, result.downbeat);
        tempoSlider.setValue (result.bpm, juce::dontSendNotification);
        shiftSlider.setValue (plan.getBarShift(), juce::dontSendNotification);
    }

    updateInfo();
    repaint();
}

void SongStrip::updateInfo()
{
    const bool ready = hasSong && ! analysing && plan.numSlices() > 0;
    chopRowButton.setEnabled (ready);
    chopColumnButton.setEnabled (ready);
    tempoSlider.setEnabled (hasSong && ! analysing);
    shiftSlider.setEnabled (hasSong && ! analysing);
    sliceBox.setEnabled (hasSong);

    if (! hasSong)
    {
        nameLabel.setText ("No song loaded", juce::dontSendNotification);
        infoLabel.setText ("Load a whole recording here, or drop one on the strip, and chop it into cells.",
                           juce::dontSendNotification);
        return;
    }

    if (analysing)
    {
        infoLabel.setText ("Finding the beats...", juce::dontSendNotification);
        return;
    }

    const int n = plan.numSlices();
    const double bars = (plan.lengthSeconds - plan.firstBarSeconds()) * plan.sourceBpm / 60.0 / plan.beatsPerBar;

    infoLabel.setText (juce::String (bars, 1) + " bars at " + juce::String (plan.sourceBpm, 1) + " bpm"
                           + (plan.beatsDetected ? " (beats detected), " : " (fixed grid), ")
                           + juce::String (n) + (n == 1 ? " section of " : " sections of ")
                           + juce::String (plan.barsPerSlice) + (plan.barsPerSlice == 1 ? " bar" : " bars"),
                       juce::dontSendNotification);
}

void SongStrip::showRowMenu()
{
    juce::PopupMenu m;
    auto safeThis = juce::Component::SafePointer<SongStrip> (this);
    auto tracks = te::getAudioTracks (edit);

    for (int i = 0; i < tracks.size(); ++i)
        m.addItem (tracks[i]->getName(), [safeThis, i] { if (safeThis) chopper::chopAlongTrack (safeThis->edit, safeThis->plan, i); });

    m.addSeparator();
    m.addItem ("New track", [safeThis, n = tracks.size()]
    {
        if (safeThis)
            chopper::chopAlongTrack (safeThis->edit, safeThis->plan, n);
    });

    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&chopRowButton));
}

void SongStrip::showColumnMenu()
{
    juce::PopupMenu m;
    auto safeThis = juce::Component::SafePointer<SongStrip> (this);
    auto scenes = edit.getSceneList().getScenes();

    for (int i = 0; i < scenes.size(); ++i)
    {
        auto name = scenes[i]->name.get().isNotEmpty() ? scenes[i]->name.get() : "Column " + juce::String (i + 1);
        m.addItem (name, [safeThis, i] { if (safeThis) chopper::chopIntoScene (safeThis->edit, safeThis->plan, i); });
    }

    m.addSeparator();
    m.addItem ("New column", [safeThis, n = scenes.size()]
    {
        if (safeThis)
            chopper::chopIntoScene (safeThis->edit, safeThis->plan, n);
    });

    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&chopColumnButton));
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
    chopColumnButton.setBounds (top.removeFromRight (136));
    top.removeFromRight (6);
    chopRowButton.setBounds (top.removeFromRight (130));
    top.removeFromRight (12);
    sliceBox.setBounds (top.removeFromRight (84));
    sliceLabel.setBounds (top.removeFromRight (50));
    top.removeFromRight (8);
    shiftSlider.setBounds (top.removeFromRight (92));
    shiftLabel.setBounds (top.removeFromRight (54));
    top.removeFromRight (8);
    tempoSlider.setBounds (top.removeFromRight (120));
    tempoLabel.setBounds (top.removeFromRight (44));
    top.removeFromRight (8);

    nameLabel.setBounds (top.removeFromLeft (juce::jmin (160, top.getWidth() / 2)));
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

    if (analysing)
        return;

    const double total = thumbnail.getTotalLength();
    auto xFor = [&] (double seconds) { return wave.getX() + (float) (seconds / total) * wave.getWidth(); };

    // Beats: faint ticks, bar lines a little stronger
    const auto grid = plan.gridBeats();
    const bool showBeats = grid.size() < (size_t) wave.getWidth() / 3;

    for (int i = plan.firstBeat; i < (int) grid.size(); ++i)
    {
        const bool barLine = ((i - plan.firstBeat) % plan.beatsPerBar) == 0;

        if (! barLine && ! showBeats)
            continue;

        g.setColour (juce::Colours::white.withAlpha (barLine ? 0.22f : 0.08f));
        g.drawVerticalLine (juce::roundToInt (xFor (grid[(size_t) i])),
                            barLine ? wave.getY() : wave.getCentreY(), wave.getBottom());
    }

    // Section boundaries, numbered
    const auto sections = plan.sections();
    g.setFont (10.0f);

    for (int i = 0; i < (int) sections.size(); ++i)
    {
        const float x = xFor (sections[(size_t) i].startSeconds);
        g.setColour (juce::Colours::white.withAlpha (0.6f));
        g.drawVerticalLine (juce::roundToInt (x), wave.getY(), wave.getBottom());
        g.setColour (theme::text);
        g.drawText (juce::String (i + 1), juce::Rectangle<float> (x + 3.0f, wave.getY() + 2.0f, 24.0f, 12.0f),
                    juce::Justification::topLeft);
    }
}
