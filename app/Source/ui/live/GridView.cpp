#include "GridView.h"
#include "engine/CellMerge.h"
#include "engine/Launch.h"
#include "ui/Theme.h"

//==============================================================================
class GridView::TrackHeader : public juce::Component
{
public:
    explicit TrackHeader (te::AudioTrack& t) : track (t)
    {
        addAndMakeVisible (stopButton);
        stopButton.setButtonText (juce::String::charToString (0x25A0));   // filled square
        stopButton.setTooltip ("Stop this track");
        stopButton.onClick = [this] { launch::stopTrack (track); };

        addAndMakeVisible (muteButton);
        muteButton.setTooltip ("Mute this track");
        muteButton.setColour (juce::TextButton::buttonOnColourId, theme::playQueued);
        muteButton.setColour (juce::TextButton::textColourOnId, theme::outline);
        muteButton.setToggleState (track.isMuted (false), juce::dontSendNotification);
        muteButton.onClick = [this]
        {
            track.setMute (! track.isMuted (false));
            muteButton.setToggleState (track.isMuted (false), juce::dontSendNotification);
        };
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().reduced (1);
        g.setColour (theme::panel);
        g.fillRect (r);

        g.setColour (track.getColour().isTransparent() ? theme::textDim : track.getColour());
        g.fillRect (r.removeFromLeft (4));

        g.setColour (theme::text);
        g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        g.drawFittedText (track.getName(), r.reduced (6, 2).withTrimmedRight (50), juce::Justification::centredLeft, 2);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (4);
        stopButton.setBounds (r.removeFromRight (22).withSizeKeepingCentre (22, 22));
        r.removeFromRight (2);
        muteButton.setBounds (r.removeFromRight (22).withSizeKeepingCentre (22, 22));
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu())
            return;

        juce::PopupMenu m;
        auto safe = te::SafeSelectable<te::AudioTrack> (track);

        m.addItem ("Rename...", [safe]
        {
            if (safe == nullptr)
                return;

            auto* w = new juce::AlertWindow ("Rename track", {}, juce::MessageBoxIconType::NoIcon);
            w->addTextEditor ("name", safe->getName(), "Name");
            w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
            w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w] (int r)
            {
                if (r == 1 && safe != nullptr)
                    safe->setName (w->getTextEditorContents ("name"));
            }), true);
        });

        m.addItem ("Delete track", [safe]
        {
            if (safe != nullptr)
                safe->edit.deleteTrack (safe.get());
        });

        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this));
    }

private:
    te::AudioTrack& track;
    juce::TextButton stopButton;
    juce::TextButton muteButton { "M" };
};

//==============================================================================
class GridView::SceneButton : public juce::Component
{
public:
    explicit SceneButton (te::Scene& s) : scene (s)
    {
        setRepaintsOnMouseActivity (true);
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (1.5f);
        g.setColour (isMouseOver() ? theme::panelLight : theme::panel);
        g.fillRoundedRectangle (r, 4.0f);

        auto play = r.removeFromLeft (r.getHeight()).reduced (10.0f);
        juce::Path tri;
        tri.addTriangle (play.getX(), play.getY(), play.getRight(), play.getCentreY(), play.getX(), play.getBottom());
        g.setColour (scene.colour.get().isTransparent() ? theme::text : scene.colour.get());
        g.fillPath (tri);

        g.setColour (theme::text);
        g.setFont (12.5f);
        auto name = scene.name.get().isNotEmpty() ? scene.name.get()
                                                  : juce::String (scene.getIndex() + 1);
        g.drawFittedText (name, r.toNearestInt().reduced (2), juce::Justification::centredLeft, 1);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu())
        {
            launch::launchScene (scene);
            return;
        }

        juce::PopupMenu m;
        auto safe = te::SafeSelectable<te::Scene> (scene);

        m.addItem ("Rename...", [safe]
        {
            if (safe == nullptr)
                return;

            auto* w = new juce::AlertWindow ("Rename column", {}, juce::MessageBoxIconType::NoIcon);
            w->addTextEditor ("name", safe->name.get(), "Name");
            w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
            w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w] (int r)
            {
                if (r == 1 && safe != nullptr)
                    safe->name = w->getTextEditorContents ("name");
            }), true);
        });

        m.addItem ("Delete column", [safe]
        {
            if (safe != nullptr)
                safe->sceneList.deleteScene (*safe);
        });

        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this));
    }

private:
    te::Scene& scene;
};

//==============================================================================
GridView::GridView (te::Edit& e, StemExtractor& s, Library& l, LibraryAnalyser& a)
    : edit (e), stemExtractor (s), library (l), analyser (a)
{
    addAndMakeVisible (stopAllButton);
    stopAllButton.setTooltip ("Stop all cells");
    stopAllButton.onClick = [this] { launch::stopAllClips (edit); };

    addAndMakeVisible (addSceneButton);
    addSceneButton.onClick = [this]
    {
        auto& scenes = edit.getSceneList();
        scenes.ensureNumberOfScenes (scenes.getScenes().size() + 1);
    };

    addAndMakeVisible (addTrackButton);
    addTrackButton.onClick = [this]
    {
        const int n = te::getAudioTracks (edit).size();
        edit.ensureNumberOfAudioTracks (n + 1);

        if (auto t = te::getAudioTracks (edit).getLast())
        {
            t->setName ("Track " + juce::String (n + 1));
            t->setColour (theme::trackColour (n));
        }
    };

    edit.state.addListener (this);
    rebuild();
}

GridView::~GridView()
{
    edit.state.removeListener (this);
}

bool GridView::isStructural (const juce::ValueTree& v)
{
    return v.hasType (te::IDs::TRACK) || v.hasType (te::IDs::SCENE)
        || v.hasType (te::IDs::CLIPSLOT) || v.hasType (te::IDs::SCENES);
}

void GridView::valueTreeChildAdded (juce::ValueTree& parent, juce::ValueTree& child)
{
    if (isStructural (child))
        needsRebuild = true;

    // A clip that comes or goes can change how many columns a merged cell covers
    if (needsRebuild || parent.hasType (te::IDs::CLIPSLOT))
        triggerAsyncUpdate();
}

void GridView::valueTreeChildRemoved (juce::ValueTree& parent, juce::ValueTree& child, int)
{
    valueTreeChildAdded (parent, child);
}

void GridView::valueTreeChildOrderChanged (juce::ValueTree& parent, int, int)
{
    if (parent.hasType (te::IDs::EDIT) || parent.hasType (te::IDs::SCENES))
    {
        needsRebuild = true;
        triggerAsyncUpdate();
    }
}

void GridView::valueTreePropertyChanged (juce::ValueTree& v, const juce::Identifier& id)
{
    if ((v.hasType (te::IDs::TRACK) || v.hasType (te::IDs::SCENE))
         && (id == te::IDs::name || id == te::IDs::colour))
        repaint();

    if (id == merge::spanId)
        triggerAsyncUpdate();
}

void GridView::handleAsyncUpdate()
{
    if (std::exchange (needsRebuild, false))
        rebuild();
    else
        layOutCells();
}

void GridView::rebuild()
{
    resizing = nullptr;
    trackHeaders.clear();
    sceneButtons.clear();
    cells.clear();

    auto tracks = te::getAudioTracks (edit);
    auto scenes = edit.getSceneList().getScenes();

    numTracks = tracks.size();
    numScenes = scenes.size();

    // Every track needs a slot for every scene; the engine's scene list
    // normally keeps this in step, but a loaded song might be short.
    for (auto t : tracks)
        t->getClipSlotList().ensureNumberOfSlots (numScenes);

    for (auto t : tracks)
        addAndMakeVisible (trackHeaders.add (new TrackHeader (*t)));

    for (auto s : scenes)
        addAndMakeVisible (sceneButtons.add (new SceneButton (*s)));

    for (auto t : tracks)
    {
        auto slots = t->getClipSlotList().getClipSlots();

        for (int col = 0; col < numScenes; ++col)
            if (auto slot = slots[col])
            {
                auto cell = cells.add (new CellComponent (*slot, stemExtractor, library, analyser));
                cell->onChop = [this] (te::WaveAudioClip& clip) { if (onChopCell) onChopCell (clip); };
                cell->onSpanPreview = [this, cell] (int span)
                {
                    resizing = span > 0 ? cell : nullptr;
                    resizingTo = span;
                    layOutCells();
                };
                addAndMakeVisible (cell);
            }
    }

    setSize (getPreferredBounds().getWidth(), getPreferredBounds().getHeight());
    resized();
    repaint();
}

juce::Rectangle<int> GridView::getPreferredBounds() const
{
    return { 0, 0,
             theme::trackHeaderWidth + (numScenes + 1) * theme::cellWidth,
             theme::columnHeaderHeight + (numTracks + 1) * theme::cellHeight };
}

void GridView::resized()
{
    const int left = theme::trackHeaderWidth;
    const int top = theme::columnHeaderHeight;

    stopAllButton.setBounds (juce::Rectangle<int> (0, 0, left, top).reduced (6, 6));

    for (int col = 0; col < sceneButtons.size(); ++col)
        sceneButtons[col]->setBounds (left + col * theme::cellWidth, 0, theme::cellWidth, top);

    addSceneButton.setBounds (juce::Rectangle<int> (left + numScenes * theme::cellWidth, 0,
                                                    theme::cellWidth, top).reduced (10, 6));

    for (int row = 0; row < trackHeaders.size(); ++row)
        trackHeaders[row]->setBounds (0, top + row * theme::cellHeight, left, theme::cellHeight);

    addTrackButton.setBounds (juce::Rectangle<int> (0, top + numTracks * theme::cellHeight,
                                                    left, theme::cellHeight).reduced (8, 12));

    layOutCells();
}

void GridView::layOutCells()
{
    int i = 0;

    for (int row = 0; row < numTracks; ++row)
    {
        int covered = 0;    // columns that the last merged cell still covers

        for (int col = 0; col < numScenes; ++col)
        {
            auto cell = cells[i++];

            if (cell == nullptr)
                continue;

            auto clip = cell->getSlot().getClip();
            int span = clip != nullptr ? merge::getSpan (*clip) : 1;

            if (cell == resizing)
                span = resizingTo;

            cell->setBounds (theme::trackHeaderWidth + col * theme::cellWidth, theme::columnHeaderHeight + row * theme::cellHeight,
                             span * theme::cellWidth, theme::cellHeight);
            cell->setVisible (covered <= 0);
            covered = juce::jmax (covered, span) - 1;
        }
    }
}

void GridView::paint (juce::Graphics& g)
{
    g.fillAll (theme::background);
}
