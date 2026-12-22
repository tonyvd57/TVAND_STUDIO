#pragma once

#include <JuceHeader.h>
#include "engine/StemExtractor.h"

/** A line above the song strip that shows how the stem extraction is going,
    with a button to cancel it. Hidden while there is nothing to do. */
class StemStatusBar : public juce::Component,
                      private juce::ChangeListener
{
public:
    explicit StemStatusBar (StemExtractor&);
    ~StemStatusBar() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    /** Called when the bar appears or disappears, so the window can make room. */
    std::function<void()> onShowOrHide;

    static constexpr int preferredHeight = 28;

private:
    StemExtractor& extractor;
    juce::TextButton cancelButton { "Cancel" };

    void changeListenerCallback (juce::ChangeBroadcaster*) override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StemStatusBar)
};
