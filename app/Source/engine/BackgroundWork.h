#pragma once

#include <JuceHeader.h>
#include <functional>

/** Work with a queue that goes on in the background, as the status bar sees it.
    Sends a change message when its status changes. */
class BackgroundWork : public juce::ChangeBroadcaster
{
public:
    virtual bool isBusy() const = 0;

    /** A line for the status bar, and how far the current step is (0..1). */
    virtual juce::String getStatusText() const = 0;
    virtual double getProgress() const = 0;

    /** Stops the current step and forgets what is waiting. */
    virtual void cancel() = 0;

    /** Called with a message when something couldn't be done. */
    std::function<void (const juce::String&)> onError;
};
