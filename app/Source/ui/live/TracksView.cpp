#include "TracksView.h"
#include "engine/Launch.h"
#include "ui/Theme.h"

//==============================================================================
class TracksView::Lane : public juce::Component,
                         private juce::Timer
{
public:
    explicit Lane (te::AudioTrack& t) : track (t)
    {
        if (auto meter = track.getLevelMeterPlugin())
            meter->measurer.addClient (levelClient);

        setRepaintsOnMouseActivity (true);
        startTimerHz (25);
    }

    ~Lane() override
    {
        if (auto meter = track.getLevelMeterPlugin())
            meter->measurer.removeClient (levelClient);
    }

    void timerCallback() override
    {
        for (int ch = 0; ch < 2; ++ch)
        {
            const float dB = levelClient.getAndClearAudioLevel (ch).dB;
            const float level = juce::jlimit (0.0f, 1.0f, juce::jmap (dB, -60.0f, 0.0f, 0.0f, 1.0f));

            // Fast attack, slow release, so the meter reads like a real one.
            displayedLevel[ch] = level > displayedLevel[ch] ? level : displayedLevel[ch] * 0.85f;
        }

        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().reduced (2);

        g.setColour (theme::panel);
        g.fillRoundedRectangle (r.toFloat(), 4.0f);

        // Header: colour strip + name
        auto header = r.removeFromLeft (theme::trackHeaderWidth);
        g.setColour (track.getColour().isTransparent() ? theme::textDim : track.getColour());
        g.fillRoundedRectangle (header.removeFromLeft (5).toFloat(), 2.0f);

        g.setColour (theme::text);
        g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        g.drawFittedText (track.getName(), header.reduced (8, 4), juce::Justification::centredLeft, 1);

        // Meter on the right
        auto meter = r.removeFromRight (18).reduced (4, 8);
        g.setColour (theme::outline);
        g.fillRect (meter);
        auto left = meter.removeFromLeft (meter.getWidth() / 2).reduced (1, 0);
        auto right = meter.reduced (1, 0);

        for (int ch = 0; ch < 2; ++ch)
        {
            auto bar = (ch == 0 ? left : right).toFloat();
            auto filled = bar.removeFromBottom (bar.getHeight() * displayedLevel[ch]);
            g.setColour (displayedLevel[ch] > 0.95f ? juce::Colours::red : theme::playing);
            g.fillRect (filled);
        }

        // Lane body: the active cell and its progress
        auto body = r.reduced (6, 8);
        auto clip = launch::getActiveClip (track);

        if (clip == nullptr)
        {
            g.setColour (theme::textDim);
            g.setFont (12.0f);
            g.drawText (isMouseOver() ? "nothing playing" : "", body, juce::Justification::centredLeft);
            return;
        }

        auto lh = clip->getLaunchHandle();
        const bool queued = lh != nullptr && launch::isPlayQueued (*lh);
        const bool stopping = lh != nullptr && launch::isStopQueued (*lh);

        auto fill = track.getColour().withMultipliedBrightness (queued ? 0.5f : 0.8f);
        g.setColour (fill);
        g.fillRoundedRectangle (body.toFloat(), 4.0f);

        if (auto progress = launch::getProgress (*clip))
        {
            g.setColour (juce::Colours::white.withAlpha (0.18f));
            g.fillRoundedRectangle (body.toFloat().withWidth (body.toFloat().getWidth() * *progress), 4.0f);
        }

        g.setColour (queued ? theme::playQueued : stopping ? theme::stopQueued : theme::playing);
        g.drawRoundedRectangle (body.toFloat(), 4.0f, 2.0f);

        g.setColour (theme::text);
        g.setFont (juce::FontOptions (12.5f, juce::Font::bold));
        auto label = clip->getName() + (queued ? "  (queued)" : stopping ? "  (stopping)" : "");
        g.drawFittedText (label, body.reduced (8, 2), juce::Justification::centredLeft, 1);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu())
            launch::stopTrack (track);
    }

private:
    te::AudioTrack& track;
    te::LevelMeasurer::Client levelClient;
    float displayedLevel[2] { 0.0f, 0.0f };
};

//==============================================================================
TracksView::TracksView (te::Edit& e)
    : edit (e)
{
    edit.state.addListener (this);
    rebuild();
}

TracksView::~TracksView()
{
    edit.state.removeListener (this);
}

void TracksView::valueTreeChildAdded (juce::ValueTree&, juce::ValueTree& child)
{
    if (child.hasType (te::IDs::TRACK))
        triggerAsyncUpdate();
}

void TracksView::valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree& child, int)
{
    if (child.hasType (te::IDs::TRACK))
        triggerAsyncUpdate();
}

void TracksView::valueTreeChildOrderChanged (juce::ValueTree& parent, int, int)
{
    if (parent.hasType (te::IDs::EDIT))
        triggerAsyncUpdate();
}

void TracksView::handleAsyncUpdate()
{
    rebuild();
}

void TracksView::rebuild()
{
    lanes.clear();

    for (auto t : te::getAudioTracks (edit))
        addAndMakeVisible (lanes.add (new Lane (*t)));

    setSize (juce::jmax (getWidth(), 600), getPreferredBounds().getHeight());
    resized();
}

juce::Rectangle<int> TracksView::getPreferredBounds() const
{
    return { 0, 0, 600, lanes.size() * theme::laneHeight + 8 };
}

void TracksView::resized()
{
    auto r = getLocalBounds().reduced (4);

    for (auto lane : lanes)
        lane->setBounds (r.removeFromTop (theme::laneHeight));
}

void TracksView::paint (juce::Graphics& g)
{
    g.fillAll (theme::background);
}
