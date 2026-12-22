#include "TransportBar.h"
#include "engine/StudioEngine.h"
#include "engine/Launch.h"
#include "engine/SliceChain.h"
#include "ui/Theme.h"

TransportBar::TransportBar (StudioEngine& s)
    : studio (s)
{
    for (auto* b : { &newButton, &openButton, &saveButton, &playButton, &stopClipsButton,
                     &gridButton, &tracksButton, &audioButton })
        addAndMakeVisible (b);

    addAndMakeVisible (positionLabel);
    addAndMakeVisible (songLabel);
    addAndMakeVisible (tempoSlider);
    addAndMakeVisible (tempoLabel);
    addAndMakeVisible (quantiseBox);
    addAndMakeVisible (metronomeButton);
    addAndMakeVisible (loopCellsButton);

    newButton.onClick  = [this] { newSong(); };
    openButton.onClick = [this] { openSong(); };
    saveButton.onClick = [this] { saveSong(); };

    playButton.onClick = [this] { togglePlay(); };
    stopClipsButton.onClick = [this] { launch::stopAllClips (getEdit()); };

    positionLabel.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 16.0f, juce::Font::plain));
    positionLabel.setJustificationType (juce::Justification::centred);
    positionLabel.setColour (juce::Label::backgroundColourId, theme::outline);
    positionLabel.setColour (juce::Label::textColourId, theme::text);

    songLabel.setFont (juce::FontOptions (12.0f));
    songLabel.setColour (juce::Label::textColourId, theme::textDim);
    songLabel.setJustificationType (juce::Justification::centredLeft);

    tempoSlider.setSliderStyle (juce::Slider::IncDecButtons);
    tempoSlider.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 56, 24);
    tempoSlider.setRange (40.0, 240.0, 0.1);
    tempoSlider.setNumDecimalPlacesToDisplay (1);
    tempoSlider.onValueChange = [this]
    {
        if (auto tempo = getEdit().tempoSequence.getTempo (0))
            tempo->setBpm (tempoSlider.getValue());
    };

    tempoLabel.setColour (juce::Label::textColourId, theme::textDim);

    quantiseBox.addItemList (te::getLaunchQTypeChoices(), 1);
    quantiseBox.onChange = [this]
    {
        if (auto type = te::launchQTypeFromName (quantiseBox.getText()))
            getEdit().getLaunchQuantisation().type = *type;
    };

    loopCellsButton.setTooltip ("On: every cell repeats until you stop it. Off: sections made with \"Chop along row\" "
                                "play once and carry on into the next one.");
    loopCellsButton.onClick = [this] { chain::setPlaysOn (getEdit(), ! loopCellsButton.getToggleState()); };

    gridButton.setClickingTogglesState (false);
    tracksButton.setClickingTogglesState (false);
    gridButton.setConnectedEdges (juce::Button::ConnectedOnRight);
    tracksButton.setConnectedEdges (juce::Button::ConnectedOnLeft);
    gridButton.onClick   = [this] { setView (View::grid);   if (onViewChanged) onViewChanged (view); };
    tracksButton.onClick = [this] { setView (View::tracks); if (onViewChanged) onViewChanged (view); };
    setView (View::grid);

    audioButton.onClick = [this] { showAudioSettings(); };

    songChanged();
    startTimerHz (20);
}

TransportBar::~TransportBar()
{
    getEdit().getTransport().removeChangeListener (this);
}

te::Edit& TransportBar::getEdit()
{
    return studio.getEdit();
}

void TransportBar::songChanged()
{
    auto& edit = getEdit();
    edit.getTransport().addChangeListener (this);

    if (auto tempo = edit.tempoSequence.getTempo (0))
        tempoSlider.setValue (tempo->getBpm(), juce::dontSendNotification);

    quantiseBox.setText (te::getName (edit.getLaunchQuantisation().type), juce::dontSendNotification);
    metronomeButton.getToggleStateValue().referTo (edit.clickTrackEnabled.getPropertyAsValue());
    loopCellsButton.setToggleState (! chain::playsOn (edit), juce::dontSendNotification);
    songLabel.setText (studio.getSongFile().getFileNameWithoutExtension(), juce::dontSendNotification);
    changeListenerCallback (nullptr);
}

void TransportBar::setView (View v)
{
    view = v;
    gridButton.setToggleState (view == View::grid, juce::dontSendNotification);
    tracksButton.setToggleState (view == View::tracks, juce::dontSendNotification);
    gridButton.setColour (juce::TextButton::buttonColourId, view == View::grid ? theme::accent : theme::panelLight);
    tracksButton.setColour (juce::TextButton::buttonColourId, view == View::tracks ? theme::accent : theme::panelLight);
}

void TransportBar::togglePlay()
{
    auto& transport = getEdit().getTransport();

    if (transport.isPlaying())
    {
        transport.stop (false, false);
        transport.setPosition (te::TimePosition());
    }
    else
    {
        transport.play (false);
    }
}

void TransportBar::changeListenerCallback (juce::ChangeBroadcaster*)
{
    const bool playing = getEdit().getTransport().isPlaying();
    playButton.setButtonText (playing ? "Stop" : "Play");
    playButton.setColour (juce::TextButton::buttonColourId, playing ? theme::playing.withMultipliedBrightness (0.7f) : theme::panelLight);
}

void TransportBar::timerCallback()
{
    auto& edit = getEdit();
    auto text = te::TimecodeDisplayFormat (te::TimecodeType::barsBeats)
                    .getString (edit.tempoSequence, edit.getTransport().getPosition(), false);
    positionLabel.setText (text, juce::dontSendNotification);

    if (auto tempo = edit.tempoSequence.getTempo (0))
        if (! tempoSlider.isMouseButtonDown() && std::abs (tempoSlider.getValue() - tempo->getBpm()) > 0.05)
            tempoSlider.setValue (tempo->getBpm(), juce::dontSendNotification);
}

void TransportBar::newSong()
{
    studio.newSong();
    songChanged();
}

void TransportBar::openSong()
{
    chooser = std::make_unique<juce::FileChooser> ("Open song", studio.getSongsFolder(),
                                                   "*" + juce::String (StudioEngine::songExtension));
    auto safeThis = juce::Component::SafePointer<TransportBar> (this);

    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safeThis] (const juce::FileChooser& fc)
                          {
                              if (safeThis == nullptr || ! fc.getResult().existsAsFile())
                                  return;

                              if (safeThis->studio.loadSong (fc.getResult()))
                                  safeThis->songChanged();
                              else
                                  juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                                          "Couldn't open song", fc.getResult().getFullPathName());
                          });
}

void TransportBar::saveSong()
{
    studio.saveSong();
    songLabel.setText (studio.getSongFile().getFileNameWithoutExtension(), juce::dontSendNotification);
}

void TransportBar::showAudioSettings()
{
    auto& deviceManager = studio.getEngine().getDeviceManager().deviceManager;

    auto selector = std::make_unique<juce::AudioDeviceSelectorComponent> (deviceManager, 0, 256, 0, 256,
                                                                          true, true, true, false);
    selector->setSize (520, 480);

    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (selector.release());
    o.dialogTitle = "Audio and MIDI settings";
    o.dialogBackgroundColour = theme::panel;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.launchAsync();
}

void TransportBar::resized()
{
    auto r = getLocalBounds().reduced (8, 7);
    const int gap = 6;

    newButton.setBounds (r.removeFromLeft (52));   r.removeFromLeft (gap);
    openButton.setBounds (r.removeFromLeft (52));  r.removeFromLeft (gap);
    saveButton.setBounds (r.removeFromLeft (52));  r.removeFromLeft (gap * 3);

    playButton.setBounds (r.removeFromLeft (64));  r.removeFromLeft (gap);
    stopClipsButton.setBounds (r.removeFromLeft (80)); r.removeFromLeft (gap);
    positionLabel.setBounds (r.removeFromLeft (120)); r.removeFromLeft (gap * 3);

    tempoLabel.setBounds (r.removeFromLeft (32));
    tempoSlider.setBounds (r.removeFromLeft (108)); r.removeFromLeft (gap * 2);
    quantiseBox.setBounds (r.removeFromLeft (110)); r.removeFromLeft (gap);
    metronomeButton.setBounds (r.removeFromLeft (64)); r.removeFromLeft (gap);
    loopCellsButton.setBounds (r.removeFromLeft (100)); r.removeFromLeft (gap * 2);

    audioButton.setBounds (r.removeFromRight (70)); r.removeFromRight (gap * 2);
    tracksButton.setBounds (r.removeFromRight (64));
    gridButton.setBounds (r.removeFromRight (64)); r.removeFromRight (gap * 2);

    songLabel.setBounds (r);
}

void TransportBar::paint (juce::Graphics& g)
{
    g.fillAll (theme::panel);
    g.setColour (theme::outline);
    g.fillRect (getLocalBounds().removeFromBottom (1));
}
