#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

/**
    The Live tracks view: the same tracks as the grid, as horizontal lanes.
    Each lane shows the cell that is playing or queued on that track, its
    progress through the loop, and an output level meter.
*/
class TracksView : public juce::Component,
                   private juce::ValueTree::Listener,
                   private juce::AsyncUpdater
{
public:
    explicit TracksView (te::Edit&);
    ~TracksView() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    juce::Rectangle<int> getPreferredBounds() const;

private:
    te::Edit& edit;

    class Lane;
    juce::OwnedArray<Lane> lanes;

    void rebuild();

    void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override;
    void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override;
    void valueTreeChildOrderChanged (juce::ValueTree&, int, int) override;
    void handleAsyncUpdate() override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TracksView)
};
