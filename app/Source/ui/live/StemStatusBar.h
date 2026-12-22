#pragma once

#include <JuceHeader.h>
#include "engine/BackgroundWork.h"

/** A line above the song strip that shows how work in the background is going,
    with a button to cancel it. Hidden while there is nothing to do. */
class StemStatusBar : public juce::Component,
                      private juce::ChangeListener
{
public:
    /** errorTitle is the heading of the message when something couldn't be done. */
    StemStatusBar (BackgroundWork&, const juce::String& errorTitle);
    ~StemStatusBar() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    /** Called when the bar appears or disappears, so the window can make room. */
    std::function<void()> onShowOrHide;

    static constexpr int preferredHeight = 28;

private:
    BackgroundWork& work;
    juce::TextButton cancelButton { "Cancel" };

    void changeListenerCallback (juce::ChangeBroadcaster*) override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StemStatusBar)
};
