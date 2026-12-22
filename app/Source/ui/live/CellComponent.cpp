#include "CellComponent.h"
#include "engine/ClipLoader.h"
#include "engine/Launch.h"
#include "engine/LibraryAnalyser.h"
#include "engine/SliceChain.h"
#include "engine/StemExtractor.h"
#include "ui/Theme.h"
#include "LibrarySearch.h"

CellComponent::CellComponent (te::ClipSlot& s, StemExtractor& e, Library& l, LibraryAnalyser& a)
    : slot (s), stemExtractor (e), library (l), analyser (a)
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
    if (--ticksUntilAnnotation < 0)
    {
        ticksUntilAnnotation = 10;
        updateAnnotation();
    }

    repaint();
}

void CellComponent::updateAnnotation()
{
    annotation.clear();
    auto clip = getWaveClip();

    if (clip == nullptr)
        return;

    const auto part = Library::getPart (*clip);

    if (analyser.isWaitingOrRunning (part))
    {
        annotation = "listening...";
    }
    else if (auto entry = library.find (part))
    {
        annotation = juce::String (entry->loopScore) + "/5";

        if (entry->genre.isNotEmpty())
            annotation << "  " << entry->genre;

        if (! entry->instruments.isEmpty())
            annotation << ": " << entry->instruments.joinIntoString (", ");
    }
}

juce::String CellComponent::getTooltip()
{
    auto clip = getWaveClip();
    auto entry = clip != nullptr ? library.find (Library::getPart (*clip)) : nullptr;

    if (entry == nullptr)
        return {};

    juce::StringArray lines;
    lines.add ("Loop score: " + juce::String (entry->loopScore) + " of 5"
                 + (entry->loopNotes.isEmpty() ? juce::String() : " (" + entry->loopNotes.joinIntoString (", ").toLowerCase() + ")"));
    lines.add ("Instruments: " + (entry->instruments.isEmpty() ? juce::String ("not sure") : entry->instruments.joinIntoString (", ")));
    lines.add ("Genre: " + entry->genre + (entry->styles.isEmpty() ? juce::String() : " (" + entry->styles.joinIntoString (", ") + ")"));
    return lines.joinIntoString ("\n");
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

    const bool muted = clip->isMuted();

    if (muted)
        fill = fill.withMultipliedSaturation (0.35f).withMultipliedBrightness (0.6f);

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

    if (auto wc = getWaveClip())
    {
        // Where a merged cell's bars meet
        if (merge::getSpan (*wc) > 1)
        {
            g.setColour (juce::Colours::black.withAlpha (0.35f));

            for (double end : merge::getPartEnds (*wc))
                if (end < 0.999)
                    g.fillRect (r.getX() + r.getWidth() * (float) end - 0.5f, r.getY() + 2.0f, 1.0f, r.getHeight() - 4.0f);
        }

        // The edge to drag
        if (isMouseOver() && canResize (*wc))
        {
            g.setColour (theme::text.withAlpha (dragSizes.empty() ? 0.45f : 0.9f));
            g.fillRoundedRectangle (r.withLeft (r.getRight() - 5.0f).reduced (1.0f, 13.0f), 1.5f);
        }
    }

    if (! dragSizes.empty())
    {
        for (auto& size : dragSizes)
            if (size.span == dragSpan)
            {
                g.setColour (theme::text);
                g.setFont (juce::FontOptions (12.5f, juce::Font::bold));
                g.drawText (juce::String (size.bars) + (size.bars == 1 ? " bar" : " bars"), r, juce::Justification::centred);
            }

        return;
    }

    g.setColour (theme::text);
    g.setFont (juce::FontOptions (12.5f, juce::Font::bold));
    g.drawFittedText (clip->getName(), r.reduced (6.0f, 4.0f).toNearestInt().withTrimmedBottom (14).withTrimmedRight (12),
                      juce::Justification::topLeft, 1);

    if (auto wc = dynamic_cast<te::WaveAudioClip*> (clip))
    {
        g.setColour (theme::text.withAlpha (0.7f));
        g.setFont (10.5f);
        auto info = stemExtractor.isWaitingOrRunning (clip->itemID)
                        ? juce::String ("extracting stems...")
                        : (muted ? "muted  " : "") + juce::String (cliploader::getLoopBars (*wc)) + " bar"
                              + (cliploader::getLoopBars (*wc) == 1 ? "" : "s")
                              + (muted ? juce::String() : "  " + juce::String (cliploader::getSourceBpm (*wc), 1) + " bpm");
        g.drawText (annotation, r.reduced (6.0f, 0.0f).withTop (r.getY() + 19.0f).withHeight (13.0f), juce::Justification::centredLeft);
        g.drawText (info, r.reduced (6.0f, 4.0f).toNearestInt().withTrimmedTop (16).withTrimmedBottom (4),
                    juce::Justification::bottomLeft);
    }
}

/** Whether dragging the cell's edge would do anything. While its stems are being
    extracted a cell keeps its length, because the stems are made to fit it. */
bool CellComponent::canResize (te::WaveAudioClip& clip)
{
    return ! dragSizes.empty()
        || (! stemExtractor.isWaitingOrRunning (clip.itemID) && merge::getPossibleSizes (clip).size() > 1);
}

bool CellComponent::isOnEdge (const juce::MouseEvent& e)
{
    auto wc = getWaveClip();
    return wc != nullptr && e.x >= getWidth() - 10 && canResize (*wc);
}

void CellComponent::mouseMove (const juce::MouseEvent& e)
{
    setMouseCursor (isOnEdge (e) ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
}

void CellComponent::mouseDrag (const juce::MouseEvent& e)
{
    if (dragSizes.empty())
        return;

    // The possible size whose edge is nearest to the mouse
    const double wanted = e.x / (double) theme::cellWidth;
    auto nearest = dragSizes.front();

    for (auto& size : dragSizes)
        if (std::abs (size.span - wanted) < std::abs (nearest.span - wanted))
            nearest = size;

    if (nearest.span == dragSpan)
        return;

    dragSpan = nearest.span;

    if (onSpanPreview)
        onSpanPreview (dragSpan);
}

void CellComponent::mouseUp (const juce::MouseEvent&)
{
    if (dragSizes.empty())
        return;

    dragSizes.clear();

    if (auto wc = getWaveClip())
        merge::setSpan (*wc, dragSpan);

    if (onSpanPreview)
        onSpanPreview (0);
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

    if (isOnEdge (e))
    {
        dragSizes = merge::getPossibleSizes (*getWaveClip());
        dragSpan = merge::getSpan (*clip);
        repaint();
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
    m.addItem ("Search library...", [safeThis] { if (safeThis) safeThis->searchLibrary(); });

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

        for (int bars : { 1, 2, 3, 4, 8, 16 })
            loopMenu.addItem (juce::String (bars) + (bars == 1 ? " bar" : " bars"), true, bars == current,
                              [safeThis, bars]
                              {
                                  if (safeThis)
                                      if (auto c = safeThis->getWaveClip())
                                          cliploader::setLoopBars (*c, bars);
                              });

        m.addSubMenu ("Loop length", loopMenu);
        m.addSeparator();
        addMergeItems (m, *wc);
        m.addSeparator();
        addStemItems (m, *wc);
        m.addSeparator();
        addLibraryItems (m);
        m.addSeparator();
        m.addItem ("Clear cell", [safeThis] { if (safeThis) safeThis->clearCell(); });
    }

    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this));
}

void CellComponent::addMergeItems (juce::PopupMenu& m, te::WaveAudioClip& clip)
{
    auto safeThis = juce::Component::SafePointer<CellComponent> (this);

    if (stemExtractor.isWaitingOrRunning (clip.itemID))
    {
        m.addItem ("Merge (after the stems are done)", false, false, nullptr);
        return;
    }

    const int span = merge::getSpan (clip);
    const auto sizes = merge::getPossibleSizes (clip);

    for (auto& size : sizes)
        if (size.span > span)
            m.addItem ("Merge with the next " + (size.span - span == 1 ? juce::String ("cell") : juce::String (size.span - span) + " cells")
                           + " (" + juce::String (size.bars) + " bars)",
                       [safeThis, wanted = size.span]
                       {
                           if (safeThis)
                               if (auto c = safeThis->getWaveClip())
                                   merge::setSpan (*c, wanted);
                       });

    if (sizes.back().span == span)
        m.addItem ("Merge with the next cell (" + merge::getReasonNotToGrow (clip) + ")", false, false, nullptr);

    if (auto previous = merge::getMergeablePrevious (clip); previous != nullptr && ! stemExtractor.isWaitingOrRunning (previous->itemID))
        m.addItem ("Merge with the cell before it", [safeThis]
        {
            if (safeThis)
                if (auto c = safeThis->getWaveClip())
                    if (auto p = merge::getMergeablePrevious (*c))
                        merge::setSpan (*p, merge::getSpan (*p) + merge::getSpan (*c));
        });

    if (sizes.front().span < span)
        m.addItem ("Split into separate cells again", [safeThis]
        {
            if (safeThis)
                if (auto c = safeThis->getWaveClip())
                    merge::setSpan (*c, 1);
        });
}

void CellComponent::addLibraryItems (juce::PopupMenu& m)
{
    auto safeThis = juce::Component::SafePointer<CellComponent> (this);
    const auto part = Library::getPart (*getWaveClip());

    m.addItem (library.find (part) != nullptr ? "Analyse this cell again" : "Analyse this cell (loop score, instruments, genre)",
               ! analyser.isWaitingOrRunning (part), false, [safeThis] { if (safeThis) safeThis->analyse (false); });
    m.addItem ("Analyse every new cell in the song", [safeThis] { if (safeThis) safeThis->analyse (true); });
}

void CellComponent::searchLibrary()
{
    LibrarySearch::show (library, [safeThis = juce::Component::SafePointer<CellComponent> (this)] (const Library::Entry& entry)
    {
        if (safeThis != nullptr && Library::load (entry, safeThis->slot) == nullptr)
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Couldn't load \"" + entry.name + "\"",
                                                    "Its audio is no longer at " + entry.source.file.getFullPathName()
                                                        + (entry.audio != juce::File() ? " or in the library." : "."));
    });
}

void CellComponent::analyse (bool wholeSong)
{
    auto safeThis = juce::Component::SafePointer<CellComponent> (this);

    auto start = [safeThis, wholeSong]
    {
        if (safeThis == nullptr)
            return;

        auto& a = safeThis->analyser;

        if (! wholeSong)
        {
            if (auto c = safeThis->getWaveClip())
                a.analyse (*c);

            return;
        }

        for (auto track : te::getAudioTracks (safeThis->slot.edit))
            for (auto s : track->getClipSlotList().getClipSlots())
                if (auto c = dynamic_cast<te::WaveAudioClip*> (s->getClip()))
                    if (safeThis->library.find (Library::getPart (*c)) == nullptr)
                        a.analyse (*c);
    };

    if (analyser.isSetUp())
    {
        start();
        return;
    }

    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Set up the analysis?",
                                        "The first time, TVAND Studio has to download the program that listens to your cells. "
                                        "It is about 90 MB and takes about 250 MB on your C: drive. This happens once, and "
                                        "you can keep working meanwhile. Your audio stays on this PC.\n\n"
                                        "Your cells are analysed automatically when it's ready.",
                                        "Set up", "Not now", this,
                                        juce::ModalCallbackFunction::create ([start] (int result) { if (result != 0) start(); }));
}

void CellComponent::addStemItems (juce::PopupMenu& m, te::WaveAudioClip& clip)
{
    auto safeThis = juce::Component::SafePointer<CellComponent> (this);

    if (! stems::isStem (clip))
    {
        using stemtools::Engine;
        const bool idle = ! stemExtractor.isWaitingOrRunning (clip.itemID);

        auto addExtract = [&] (juce::PopupMenu& menu, const juce::String& text, Engine engine, bool wholeRow)
        {
            menu.addItem (text, wholeRow || idle, false,
                          [safeThis, engine, wholeRow] { if (safeThis) safeThis->extractStems (engine, wholeRow); });
        };

        addExtract (m, "Extract stems (drums, bass, melodic, vocals)", Engine::demucs, false);
        addExtract (m, "Extract stems from every cell in this row", Engine::demucs, true);

        juce::PopupMenu detailed;
        addExtract (detailed, "This cell", Engine::deformer, false);
        addExtract (detailed, "Every cell in this row", Engine::deformer, true);
        m.addSubMenu ("Extract every instrument (DeFormer, slower)", detailed);
    }

    if (! stems::getStemsOf (clip).empty())
    {
        const bool muted = clip.isMuted();
        m.addItem (muted ? "Hear this master instead of its stems" : "Hear the stems instead of this master",
                   [safeThis, muted]
                   {
                       if (safeThis)
                           if (auto c = safeThis->getWaveClip())
                               stems::hearMaster (*c, muted);
                   });
    }

    m.addItem ("Mute", true, clip.isMuted(), [safeThis]
    {
        if (safeThis)
            if (auto c = safeThis->getWaveClip())
                c->setMuted (! c->isMuted());
    });

    // The strip cuts up whole files, so a cell that plays part of a longer recording doesn't
    // fit it. A stem's file is only a fraction of a second longer than its cell.
    const double fileSeconds = te::AudioFile (clip.edit.engine, clip.getSourceFileReference().getFile()).getInfo().getLengthInSeconds();
    const double cellSeconds = clip.getLoopRangeBeats().getLength().inBeats() * 60.0 / juce::jmax (1.0, cliploader::getSourceBpm (clip));

    if (std::abs (fileSeconds - cellSeconds) < 0.75)
        m.addItem ("Chop this cell...", [safeThis]
        {
            if (safeThis && safeThis->onChop)
                if (auto c = safeThis->getWaveClip())
                    safeThis->onChop (*c);
        });
}

void CellComponent::extractStems (stemtools::Engine engine, bool wholeRow)
{
    // The song may change or the grid may be rebuilt before the question is answered
    auto safeThis = juce::Component::SafePointer<CellComponent> (this);

    auto start = [safeThis, engine, wholeRow]
    {
        if (safeThis == nullptr)
            return;

        if (! wholeRow)
        {
            if (auto c = safeThis->getWaveClip())
                safeThis->stemExtractor.extract (*c, engine);

            return;
        }

        if (auto track = dynamic_cast<te::AudioTrack*> (&safeThis->slot.track))
            for (auto s : track->getClipSlotList().getClipSlots())
                if (auto c = dynamic_cast<te::WaveAudioClip*> (s->getClip()))
                    if (! stems::isStem (*c) && ! stems::hasStemsFrom (*c, engine))
                        safeThis->stemExtractor.extract (*c, engine);
    };

    if (stemtools::isReady (engine) || stemExtractor.isUsing (engine))
    {
        start();
        return;
    }

    if (engine == stemtools::Engine::deformer)
    {
        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Set up DeFormer?",
                                            "DeFormer looks for 12 different instruments. It needs an NVIDIA graphics card, and it is "
                                            "a big download: about 2.3 GB, which takes about 3.5 GB on your C: drive. This happens once, and you can keep working meanwhile. "
                                            "Your audio stays on this PC.\n\n"
                                            "Your stems follow automatically when it's ready.",
                                            "Set up", "Not now", this,
                                            juce::ModalCallbackFunction::create ([start] (int result) { if (result != 0) start(); }));
        return;
    }

    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Set up stem extraction?",
                                        "The first time, TVAND Studio has to download the program that splits audio "
                                        "into stems. It is about 350 MB and takes about 1 GB on your C: drive. This "
                                        "happens once, and you can keep working meanwhile. Your audio stays on this PC.\n\n"
                                        "Your stems follow automatically when it's ready.",
                                        "Set up", "Not now", this,
                                        juce::ModalCallbackFunction::create ([start] (int result) { if (result != 0) start(); }));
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
