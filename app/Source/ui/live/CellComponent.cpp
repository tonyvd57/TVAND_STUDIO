#include "CellComponent.h"
#include "engine/ClipLoader.h"
#include "engine/Launch.h"
#include "engine/SliceChain.h"
#include "ui/Theme.h"

CellComponent::CellComponent (te::ClipSlot& s)
    : slot (s)
{
    setRepaintsOnMouseActivity (true);
    startTimerHz (20);
}

CellComponent::~CellComponent() = default;

te::WaveAudioClip* CellComponent::getWaveClip()
{
    return dynamic_cast<te::WaveAudioClip*> (slot.getClip());
}

void CellComponent::timerCallback()
{
    repaint();
}

void CellComponent::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (1.5f);
    auto clip = slot.getClip();

    if (clip == nullptr)
    {
        g.setColour (dragOver ? theme::accent.withAlpha (0.35f) : theme::cellEmpty);
        g.fillRoundedRectangle (r, 4.0f);

        g.setColour (theme::outline);
        g.drawRoundedRectangle (r, 4.0f, 1.0f);

        if (isMouseOver())
        {
            g.setColour (theme::textDim);
            g.setFont (12.0f);
            g.drawText ("+ load", r, juce::Justification::centred);
        }

        return;
    }

    auto trackColour = slot.track.getColour();
    auto fill = trackColour.isTransparent() ? theme::cellStopped : trackColour.withMultipliedBrightness (0.55f);
    juce::Colour edge = theme::outline;
    float edgeWidth = 1.0f;

    if (auto lh = clip->getLaunchHandle())
    {
        if (launch::isPlayQueued (*lh))         { edge = theme::playQueued; edgeWidth = 2.0f; }
        else if (launch::isStopQueued (*lh))    { edge = theme::stopQueued; edgeWidth = 2.0f; }
        else if (launch::isPlaying (*lh))       { edge = theme::playing;    edgeWidth = 2.0f; fill = trackColour.withMultipliedBrightness (0.85f); }
    }

    if (dragOver)
        fill = theme::accent.withAlpha (0.5f);

    g.setColour (fill);
    g.fillRoundedRectangle (r, 4.0f);

    if (auto progress = launch::getProgress (*clip))
    {
        auto bar = r.reduced (3.0f).removeFromBottom (4.0f);
        g.setColour (juce::Colours::black.withAlpha (0.35f));
        g.fillRoundedRectangle (bar, 2.0f);
        g.setColour (juce::Colours::white.withAlpha (0.85f));
        g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * *progress), 2.0f);
    }

    g.setColour (edge);
    g.drawRoundedRectangle (r, 4.0f, edgeWidth);

    // When cells play on, a chained section plays once then hands over to the right, or stops at the end of the chain
    if (chain::playsOn (clip->edit) && chain::playsOnce (*clip))
    {
        auto mark = r.reduced (5.0f).removeFromTop (12.0f).removeFromRight (12.0f);
        g.setColour (theme::text.withAlpha (0.8f));

        if (chain::getNext (*clip).isValid())
        {
            juce::Path arrow;
            arrow.addTriangle (mark.getX() + 2.0f, mark.getY() + 1.0f, mark.getRight() - 1.0f, mark.getCentreY(),
                               mark.getX() + 2.0f, mark.getBottom() - 1.0f);
            g.fillPath (arrow);
        }
        else
        {
            g.fillRect (mark.reduced (3.0f));
        }
    }

    g.setColour (theme::text);
    g.setFont (juce::FontOptions (12.5f, juce::Font::bold));
    g.drawFittedText (clip->getName(), r.reduced (6.0f, 4.0f).toNearestInt().withTrimmedBottom (14).withTrimmedRight (12),
                      juce::Justification::topLeft, 1);

    if (auto wc = dynamic_cast<te::WaveAudioClip*> (clip))
    {
        g.setColour (theme::text.withAlpha (0.7f));
        g.setFont (10.5f);
        auto info = juce::String (cliploader::getLoopBars (*wc)) + " bar"
                    + (cliploader::getLoopBars (*wc) == 1 ? "" : "s")
                    + "  " + juce::String (cliploader::getSourceBpm (*wc), 1) + " bpm";
        g.drawText (info, r.reduced (6.0f, 4.0f).toNearestInt().withTrimmedTop (16).withTrimmedBottom (4),
                    juce::Justification::bottomLeft);
    }
}

void CellComponent::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
    {
        showMenu();
        return;
    }

    auto clip = slot.getClip();

    if (clip == nullptr)
    {
        chooseFile();
        return;
    }

    if (e.mods.isShiftDown())
    {
        launch::launchClipAlone (*clip);
        return;
    }

    if (auto lh = clip->getLaunchHandle())
    {
        if (launch::isPlaying (*lh) || launch::isPlayQueued (*lh))
            launch::stopClip (*clip);
        else
            launch::launchClip (*clip);
    }
}

void CellComponent::showMenu()
{
    juce::PopupMenu m;
    auto safeThis = juce::Component::SafePointer<CellComponent> (this);

    m.addItem ("Load audio file...", [safeThis] { if (safeThis) safeThis->chooseFile(); });
    m.addItem ("Search library...", false, false, [] {});   // phase 2

    if (auto wc = getWaveClip())
    {
        m.addItem ("Play only this cell (Shift+click)", [safeThis]
        {
            if (safeThis)
                if (auto c = safeThis->getWaveClip())
                    launch::launchClipAlone (*c);
        });

        m.addSeparator();
        m.addItem ("Source tempo: " + juce::String (cliploader::getSourceBpm (*wc), 1) + " bpm...",
                   [safeThis] { if (safeThis) safeThis->askForSourceBpm(); });

        juce::PopupMenu loopMenu;
        const int current = cliploader::getLoopBars (*wc);

        for (int bars : { 1, 2, 4, 8, 16 })
            loopMenu.addItem (juce::String (bars) + (bars == 1 ? " bar" : " bars"), true, bars == current,
                              [safeThis, bars]
                              {
                                  if (safeThis)
                                      if (auto c = safeThis->getWaveClip())
                                          cliploader::setLoopBars (*c, bars);
                              });

        m.addSubMenu ("Loop length", loopMenu);
        m.addSeparator();
        m.addItem ("Clear cell", [safeThis] { if (safeThis) safeThis->clearCell(); });
    }

    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this));
}

void CellComponent::chooseFile()
{
    chooser = std::make_unique<juce::FileChooser> ("Load an audio file into this cell",
                                                   juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                   "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");

    auto safeThis = juce::Component::SafePointer<CellComponent> (this);

    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safeThis] (const juce::FileChooser& fc)
                          {
                              if (safeThis == nullptr)
                                  return;

                              auto file = fc.getResult();

                              if (file.existsAsFile())
                                  if (cliploader::loadFileIntoSlot (safeThis->slot, file) == nullptr)
                                      juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                                              "Couldn't load file",
                                                                              file.getFileName() + " could not be read as audio.");
                          });
}

void CellComponent::askForSourceBpm()
{
    auto wc = getWaveClip();

    if (wc == nullptr)
        return;

    auto* w = new juce::AlertWindow ("Source tempo",
                                     "The tempo this file was recorded at. The cell is stretched from this to the song tempo.",
                                     juce::MessageBoxIconType::QuestionIcon);
    w->addTextEditor ("bpm", juce::String (cliploader::getSourceBpm (*wc), 1), "BPM");
    w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    auto safeThis = juce::Component::SafePointer<CellComponent> (this);

    w->enterModalState (true, juce::ModalCallbackFunction::create ([safeThis, w] (int result)
    {
        if (result == 1 && safeThis != nullptr)
            if (auto c = safeThis->getWaveClip())
                cliploader::setSourceBpm (*c, w->getTextEditorContents ("bpm").getDoubleValue());
    }), true);
}

void CellComponent::clearCell()
{
    if (auto clip = slot.getClip())
    {
        launch::stopClip (*clip);
        clip->removeFromParent();
    }
}

bool CellComponent::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (auto& f : files)
        if (cliploader::isAudioFile (juce::File (f)))
            return true;

    return false;
}

void CellComponent::fileDragEnter (const juce::StringArray&, int, int)
{
    dragOver = true;
    repaint();
}

void CellComponent::fileDragExit (const juce::StringArray&)
{
    dragOver = false;
    repaint();
}

void CellComponent::filesDropped (const juce::StringArray& files, int, int)
{
    dragOver = false;

    for (auto& f : files)
    {
        juce::File file (f);

        if (cliploader::isAudioFile (file))
        {
            cliploader::loadFileIntoSlot (slot, file);
            break;
        }
    }

    repaint();
}
